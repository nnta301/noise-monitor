#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <deque>
#include <vector>
#include "noise_features.h"

namespace noise {
// One undelivered packet. The boot ID is stored too, so data measured before a
// restart keeps its original identity.
struct StoredBatch {
  Batch batch;
  char bootId[37] = "";
};

constexpr size_t kRecordSize = 96;
constexpr uint8_t kRecordVersion = 1;
using Record = std::array<uint8_t, kRecordSize>;

inline uint32_t crc32(const uint8_t* data, size_t length) {
  uint32_t crc = 0xffffffffU;
  while (length--) {
    crc ^= *data++;
    for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xedb88320U & (0U - (crc & 1U)));
  }
  return ~crc;
}

namespace detail {
constexpr const char* kFlags[] = {"ok", "clipping", "out_of_range", "missing"};

inline void put(uint8_t*& out, uint64_t value, unsigned bytes) {
  while (bytes--) { *out++ = static_cast<uint8_t>(value); value >>= 8; }
}
inline uint64_t get(const uint8_t*& in, unsigned bytes) {
  uint64_t value = 0;
  for (unsigned i = 0; i < bytes; ++i) value |= static_cast<uint64_t>(*in++) << (8 * i);
  return value;
}
inline int hexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}
}  // namespace detail

inline bool encodeRecord(const StoredBatch& stored, Record& record) {
  record.fill(0);
  uint8_t* out = record.data();
  *out++ = kRecordVersion;
  const char* id = stored.bootId;
  for (unsigned i = 0; i < 16; ++i) {
    if (*id == '-') ++id;
    const int high = detail::hexValue(id[0]);
    const int low = high < 0 ? -1 : detail::hexValue(id[1]);
    if (low < 0) return false;
    *out++ = static_cast<uint8_t>(high << 4 | low);
    id += 2;
  }
  // Records from older firmware hold zero here, which means unknown.
  detail::put(out, stored.batch.sequence, 6);
  detail::put(out, static_cast<uint64_t>(stored.batch.alertThreshold), 2);
  detail::put(out, stored.batch.measuredMs, 8);
  detail::put(out, static_cast<uint64_t>(stored.batch.measuredEpochSec), 8);
  for (const auto& feature : stored.batch.features) {
    uint8_t flag = 0;
    while (flag < 4 && std::strcmp(feature.flag, detail::kFlags[flag]) != 0) ++flag;
    if (flag == 4) return false;
    detail::put(out, static_cast<uint64_t>(feature.median), 2);
    detail::put(out, static_cast<uint64_t>(feature.peak), 2);
    *out++ = flag;
  }
  uint8_t* checksum = record.data() + kRecordSize - 4;
  detail::put(checksum, crc32(record.data(), kRecordSize - 4), 4);
  return true;
}

inline bool decodeRecord(const uint8_t* data, StoredBatch& stored) {
  const uint8_t* checksum = data + kRecordSize - 4;
  if (data[0] != kRecordVersion ||
      detail::get(checksum, 4) != crc32(data, kRecordSize - 4)) return false;
  const uint8_t* in = data + 1;
  char* id = stored.bootId;
  for (unsigned i = 0; i < 16; ++i) {
    if (i == 4 || i == 6 || i == 8 || i == 10) *id++ = '-';
    *id++ = "0123456789abcdef"[*in >> 4];
    *id++ = "0123456789abcdef"[*in++ & 15];
  }
  *id = '\0';
  stored.batch.sequence = detail::get(in, 6);
  stored.batch.alertThreshold = static_cast<int>(detail::get(in, 2));
  stored.batch.measuredMs = detail::get(in, 8);
  stored.batch.measuredEpochSec = static_cast<int64_t>(detail::get(in, 8));
  for (auto& feature : stored.batch.features) {
    feature = Feature{};
    feature.median = static_cast<int>(detail::get(in, 2));
    feature.peak = static_cast<int>(detail::get(in, 2));
    const uint8_t flag = *in++;
    if (flag > 3) return false;
    feature.flag = detail::kFlags[flag];
  }
  return true;
}

// Give a packet measured before the first clock synchronization its real time.
// Only valid within one boot, because it relies on the same monotonic clock.
inline int64_t resolveEpochSec(uint64_t measuredMs, uint64_t uptimeMs, int64_t epochNowMs) {
  if (uptimeMs < measuredMs) return 0;
  return (epochNowMs - static_cast<int64_t>(uptimeMs - measuredMs) + 500) / 1000;
}

// Undelivered packets wait in RAM and move to flash one full chunk at a time.
// Flash writes pause code on both cores, so writing every packet would cost
// microphone samples. A chunk fits one 4 KiB flash block.
//
// Store needs: std::vector<uint32_t> list() in ascending order,
// bool write(id, data, length), size_t read(id, data, capacity), void remove(id).
constexpr size_t kChunkRecords = 40;
constexpr size_t kMaxChunks = 240;  // 9,600 packets, about 26 hours.

template <typename Store>
class Backlog {
 public:
  explicit Backlog(Store& store) : store_(store) {}

  void begin() {
    chunks_.clear();
    for (uint32_t id : store_.list()) chunks_.push_back(id);
    nextId_ = chunks_.empty() ? 0 : chunks_.back() + 1;
  }

  bool push(const StoredBatch& stored) {
    Record record;
    if (!encodeRecord(stored, record)) return false;
    ram_.push_back(record);
    if (ram_.size() >= kChunkRecords && !spill()) {
      // Flash is unavailable: keep the newest packets in bounded RAM.
      while (ram_.size() > 2 * kChunkRecords) { ram_.pop_front(); ++dropped_; }
    }
    return true;
  }

  // Oldest packet first. It stays queued until pop() confirms delivery.
  bool front(StoredBatch& stored) {
    while (!chunks_.empty()) {
      if (loaded_.empty()) load();
      while (position_ < loaded_.size() / kRecordSize) {
        if (decodeRecord(loaded_.data() + position_ * kRecordSize, stored)) return true;
        ++position_;
        ++corrupt_;
      }
      finishChunk();
    }
    while (!ram_.empty()) {
      if (decodeRecord(ram_.front().data(), stored)) return true;
      ram_.pop_front();
      ++corrupt_;
    }
    return false;
  }

  void pop() {
    if (!chunks_.empty()) {
      // A restart resends this chunk from its start; the API deduplicates.
      if (++position_ >= loaded_.size() / kRecordSize) finishChunk();
    } else if (!ram_.empty()) {
      ram_.pop_front();
    }
  }

  bool empty() const { return chunks_.empty() && ram_.empty(); }
  size_t chunks() const { return chunks_.size(); }
  size_t inRam() const { return ram_.size(); }
  uint32_t dropped() const { return dropped_; }
  uint32_t corrupt() const { return corrupt_; }

 private:
  bool spill() {
    if (chunks_.size() >= kMaxChunks) {
      dropped_ += static_cast<uint32_t>(kChunkRecords - position_);
      finishChunk();
    }
    std::vector<uint8_t> data;
    data.reserve(kChunkRecords * kRecordSize);
    for (size_t i = 0; i < kChunkRecords; ++i)
      data.insert(data.end(), ram_[i].begin(), ram_[i].end());
    const uint32_t id = nextId_++;
    if (!store_.write(id, data.data(), data.size())) {
      store_.remove(id);
      return false;
    }
    ram_.erase(ram_.begin(), ram_.begin() + kChunkRecords);
    chunks_.push_back(id);
    return true;
  }

  void load() {
    loaded_.assign(kChunkRecords * kRecordSize, 0);
    loaded_.resize(store_.read(chunks_.front(), loaded_.data(), loaded_.size()));
    position_ = 0;
  }

  void finishChunk() {
    store_.remove(chunks_.front());
    chunks_.pop_front();
    loaded_.clear();
    position_ = 0;
  }

  Store& store_;
  std::deque<uint32_t> chunks_;
  std::deque<Record> ram_;
  std::vector<uint8_t> loaded_;
  size_t position_ = 0;
  uint32_t nextId_ = 0, dropped_ = 0, corrupt_ = 0;
};
}  // namespace noise
