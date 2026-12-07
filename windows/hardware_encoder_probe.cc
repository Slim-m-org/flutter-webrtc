#include "hardware_encoder_probe.h"

#include <flutter/method_channel.h>
#include <flutter/standard_method_codec.h>

#include <cstddef>
#include <memory>
#include <string>

// Exported by the pinned libwebrtc build.
extern "C" __declspec(dllimport) bool libwebrtc_probe_hardware_h264(
    char* name, size_t capacity);

namespace {

flutter::EncodableValue Probe() {
  char name[256] = {0};
  bool available = false;
  try {
    available = libwebrtc_probe_hardware_h264(name, sizeof(name));
  } catch (...) {
    available = false;
  }
  return flutter::EncodableValue(flutter::EncodableMap{
      {flutter::EncodableValue("available"), flutter::EncodableValue(available)},
      {flutter::EncodableValue("name"),
       flutter::EncodableValue(std::string(available ? name : ""))},
  });
}

}  // namespace

void RegisterHardwareEncoderProbe(flutter::BinaryMessenger* messenger) {
  // The channel lives as long as the engine, which owns the messenger.
  static std::unique_ptr<flutter::MethodChannel<flutter::EncodableValue>>
      channel;
  channel = std::make_unique<flutter::MethodChannel<flutter::EncodableValue>>(
      messenger, "slimm/hardware_encoder",
      &flutter::StandardMethodCodec::GetInstance());
  channel->SetMethodCallHandler([](const auto& call, auto result) {
    if (call.method_name() == "probe") {
      result->Success(Probe());
    } else {
      result->NotImplemented();
    }
  });
}
