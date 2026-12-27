#include <cassert>
#include <iostream>
#include <map>
#include "noise_backlog.h"

struct MemoryStore {
  std::map<uint32_t, std::vector<uint8_t>> files;
  bool failWrites = false;
  std::vector<uint32_t> list() const {
    std::vector<uint32_t> ids;
    for (const auto& file : files) ids.push_back(file.first);
    return ids;
  }
  bool write(uint32_t id, const uint8_t* data, size_t length) {
    if (failWrites) return false;
    files[id].assign(data, data + length);
    return true;
  }
  size_t read(uint32_t id, uint8_t* data, size_t capacity) const {
    const auto found = files.find(id);
    if (found == files.end()) return 0;
    const size_t length = std::min(capacity, found->second.size());
    std::copy_n(found->second.begin(), length, data);
    return length;
  }
  void remove(uint32_t id) { files.erase(id); }
};

static noise::StoredBatch packet(uint64_t sequence) {
  noise::StoredBatch stored;
  std::strcpy(stored.bootId, "123e4567-e89b-42d3-a456-426614174000");
  stored.batch.sequence = sequence;
  stored.batch.alertThreshold = 4095;
  stored.batch.measuredMs = 5000000000ULL + sequence * 10000;
  stored.batch.measuredEpochSec = 1767225600 + static_cast<int64_t>(sequence) * 10;
  const char* flags[] = {"ok", "clipping", "out_of_range", "missing"};
  for (unsigned i = 0; i < noise::kBatchSeconds; ++i) {
    stored.batch.features[i].median = i == 3 ? 0 : 40 + i;
    stored.batch.features[i].peak = i == 3 ? 0 : 4095;
    stored.batch.features[i].flag = flags[i < 4 ? i : 0];
  }
  return stored;
}

// Drain everything and check the order starts at `first` without gaps.
template <typename Queue>
static uint64_t drain(Queue& queue, uint64_t first) {
  noise::StoredBatch stored;
  uint64_t expected = first;
  while (queue.front(stored)) {
    assert(stored.batch.sequence == expected++);
    queue.pop();
  }
  assert(queue.empty());
  return expected - first;
}

int main() {
  using noise::kChunkRecords;
  // Encoding keeps every transmitted field; damage is detected.
  noise::Record record;
  const auto original = packet(5000000000ULL);
  assert(noise::encodeRecord(original, record));
  noise::StoredBatch decoded;
  assert(noise::decodeRecord(record.data(), decoded));
  assert(std::strcmp(decoded.bootId, original.bootId) == 0);
  assert(decoded.batch.sequence == original.batch.sequence);
  assert(decoded.batch.measuredMs == original.batch.measuredMs);
  assert(decoded.batch.measuredEpochSec == original.batch.measuredEpochSec);
  assert(decoded.batch.alertThreshold == 4095);
  for (unsigned i = 0; i < noise::kBatchSeconds; ++i) {
    assert(decoded.batch.features[i].median == original.batch.features[i].median);
    assert(decoded.batch.features[i].peak == original.batch.features[i].peak);
    assert(std::strcmp(decoded.batch.features[i].flag, original.batch.features[i].flag) == 0);
  }
  for (size_t i = 0; i < noise::kRecordSize; ++i) {
    auto damaged = record;
    damaged[i] ^= 1;
    assert(!noise::decodeRecord(damaged.data(), decoded));
  }
  // Older firmware stored an 8-byte sequence, so its upper bytes are zero.
  auto older = original;
  older.batch.alertThreshold = 0;
  assert(noise::encodeRecord(older, record) && noise::decodeRecord(record.data(), decoded));
  assert(decoded.batch.alertThreshold == 0 && decoded.batch.sequence == original.batch.sequence);
  auto invalid = original;
  std::strcpy(invalid.bootId, "not-a-uuid");
  assert(!noise::encodeRecord(invalid, record));

  // Short outages stay in RAM and never touch flash.
  MemoryStore store;
  noise::Backlog<MemoryStore> queue(store);
  queue.begin();
  for (uint64_t i = 0; i < kChunkRecords - 1; ++i) assert(queue.push(packet(i)));
  assert(store.files.empty());
  assert(drain(queue, 0) == kChunkRecords - 1);

  // A one-hour outage (360 packets) is returned completely and in order.
  for (uint64_t i = 0; i < 360; ++i) queue.push(packet(i));
  assert(store.files.size() == 9);
  assert(drain(queue, 0) == 360 && store.files.empty());

  // An unconfirmed packet stays at the front.
  queue.push(packet(7));
  noise::StoredBatch stored;
  assert(queue.front(stored) && queue.front(stored) && stored.batch.sequence == 7);
  queue.pop();
  assert(queue.empty());

  // After a restart, saved chunks are resent; only packets still in RAM are lost.
  for (uint64_t i = 0; i < 100; ++i) queue.push(packet(i));
  for (int i = 0; i < 10; ++i) { assert(queue.front(stored)); queue.pop(); }
  noise::Backlog<MemoryStore> restarted(store);
  restarted.begin();
  for (uint64_t i = 80; i < 120; ++i) restarted.push(packet(i));
  assert(drain(restarted, 0) == 120);

  // Truncated and damaged records are skipped without blocking later ones.
  MemoryStore damagedStore;
  noise::Backlog<MemoryStore> damaged(damagedStore);
  damaged.begin();
  for (uint64_t i = 0; i < 2 * kChunkRecords; ++i) damaged.push(packet(i));
  damagedStore.files[0].resize(noise::kRecordSize + 10);
  damagedStore.files[1][5] ^= 1;
  unsigned count = 0;
  while (damaged.front(stored)) { ++count; damaged.pop(); }
  assert(count == 1 + kChunkRecords - 1 && damaged.corrupt() == 1);
  assert(damagedStore.files.empty());

  // Flash failure keeps memory bounded and preserves the newest packets.
  MemoryStore broken;
  broken.failWrites = true;
  noise::Backlog<MemoryStore> limited(broken);
  limited.begin();
  for (uint64_t i = 0; i < 1000; ++i) limited.push(packet(i));
  assert(limited.inRam() == 2 * kChunkRecords);
  assert(limited.dropped() == 1000 - 2 * kChunkRecords);
  broken.failWrites = false;
  assert(drain(limited, 1000 - 2 * kChunkRecords) == 2 * kChunkRecords);

  // A full backlog drops its oldest chunk, also while that chunk is being sent.
  MemoryStore fullStore;
  noise::Backlog<MemoryStore> full(fullStore);
  full.begin();
  const uint64_t capacity = noise::kMaxChunks * kChunkRecords;
  for (uint64_t i = 0; i < capacity; ++i) full.push(packet(i));
  for (int i = 0; i < 5; ++i) { assert(full.front(stored)); full.pop(); }
  for (uint64_t i = 0; i < kChunkRecords; ++i) full.push(packet(capacity + i));
  assert(fullStore.files.size() == noise::kMaxChunks);
  assert(full.dropped() == kChunkRecords - 5);
  assert(drain(full, kChunkRecords) == capacity);

  // Packets measured before the first clock synchronization get their real time.
  assert(noise::resolveEpochSec(10000, 70000, 1767225660000LL) == 1767225600);
  assert(noise::resolveEpochSec(10000, 70400, 1767225660000LL) == 1767225600);
  assert(noise::resolveEpochSec(10000, 5000, 1767225660000LL) == 0);
  std::cout << "Backlog tests passed\n";
}
