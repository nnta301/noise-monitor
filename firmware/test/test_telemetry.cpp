#include <cassert>
#include <iostream>
#include "noise_telemetry.h"

static void testDeliveryPolicy() {
  using noise::Delivery;
  assert(noise::classifyDelivery(202, true) == Delivery::kDone);
  // Lost or unreadable acknowledgements are safe to resend: the API deduplicates.
  for (int status : {-11, -1, 202, 408, 429, 500, 503})
    assert(noise::classifyDelivery(status, false) == Delivery::kRetry);
  // The API would refuse the same packet again.
  for (int status : {301, 400, 401, 404, 409, 413})
    assert(noise::classifyDelivery(status, false) == Delivery::kReject);

  noise::Batch batch;
  batch.measuredMs = 5000000000ULL;
  const uint64_t completed = batch.measuredMs + 10000;
  assert(!noise::uploadExpired(batch, batch.measuredMs));
  assert(!noise::uploadExpired(batch, completed + noise::kMaxUploadAgeMs - 1));
  assert(noise::uploadExpired(batch, completed + noise::kMaxUploadAgeMs));
}

int main() {
  testDeliveryPolicy();
  const char* device = "synthetic-firmware-contract-test";
  const char* boot = "123e4567-e89b-42d3-a456-426614174000";
  noise::Batch batch;
  // Exercise values beyond 32-bit millis/sequence, including all quality flags.
  batch.measuredMs = 5000000000ULL;
  batch.sequence = 5000000000ULL;
  for (unsigned i = 0; i < noise::kBatchSeconds; ++i) {
    noise::Second second;
    for (unsigned window = 0; window < noise::kWindows; ++window) {
      if (i != 3) {
        second.sample(i == 1 ? 0 : 100, 0, 4095);
        second.sample(200, 0, 4095);
        if (i == 2) second.sample(-1, 0, 4095);
      }
      second.finishWindow();
    }
    batch.features[i] = second.finish();
  }
  StaticJsonDocument<2048> json;
  for (unsigned i = 0; i < 2; ++i) {
    noise::fillTelemetry(json, batch, device, boot, "Asia/Ho_Chi_Minh");
    assert(!json.overflowed());
    assert(json["measured_at"].as<uint64_t>() == batch.measuredMs);
    assert(json["sequence"].as<uint64_t>() == batch.sequence);
    assert(json["median_p2p"][3].isNull());
    serializeJson(json, std::cout);
    std::cout << '\n';
    batch.measuredMs += 10000;
    ++batch.sequence;
  }
  // An empty timestamp must keep the monotonic representation.
  noise::fillTelemetry(json, batch, device, boot, "Asia/Ho_Chi_Minh", "");
  assert(json["time_sync_status"] == "monotonic");
  assert(json["measured_at"].as<uint64_t>() == batch.measuredMs);
  // Clock-synchronized batches carry a UTC timestamp instead of elapsed time.
  for (const char* iso : {"2026-01-01T00:00:00Z", "2026-01-01T00:00:10Z"}) {
    noise::fillTelemetry(json, batch, device, boot, "Asia/Ho_Chi_Minh", iso);
    assert(!json.overflowed());
    assert(json["time_sync_status"] == "synced");
    assert(json["measured_at"] == iso);
    serializeJson(json, std::cout);
    std::cout << '\n';
    batch.measuredMs += 10000;
    ++batch.sequence;
  }
  StaticJsonDocument<512> response;
  response["outcome"] = "accepted";
  response["packet_key"]["device_id"] = device;
  response["packet_key"]["boot_id"] = boot;
  response["packet_key"]["sequence"] = batch.sequence;
  auto valid = [&]() {
    return noise::matchesAcknowledgement(response.as<JsonVariantConst>(), batch, device, boot);
  };
  assert(valid());
  response["outcome"] = "duplicate";
  assert(valid());
  response["packet_key"]["sequence"] = batch.sequence - 1;
  assert(!valid());
  response["packet_key"]["sequence"] = "5000000004";
  assert(!valid());
  response["packet_key"]["sequence"] = batch.sequence;
  response["packet_key"]["boot_id"] = "wrong-boot";
  assert(!valid());
  response["packet_key"]["boot_id"] = boot;
  response["outcome"] = "unknown";
  assert(!valid());
  response["outcome"] = "accepted";
  response["unexpected"] = true;
  assert(!valid());
}
