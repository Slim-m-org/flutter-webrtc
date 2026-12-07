#include "hardware_encoder_probe.h"

#include <flutter/method_channel.h>
#include <flutter/standard_method_codec.h>

#include "libwebrtc.h"

#include <cstddef>
#include <memory>
#include <string>

namespace {

flutter::EncodableValue Probe() {
  char name[256] = {0};
  bool available = false;
  try {
    available = libwebrtc::LibWebRTC::ProbeHardwareH264Encoder(
        name, static_cast<int>(sizeof(name)));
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
