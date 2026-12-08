#ifndef FLUTTER_WEBRTC_WINDOWS_HARDWARE_ENCODER_PROBE_H_
#define FLUTTER_WEBRTC_WINDOWS_HARDWARE_ENCODER_PROBE_H_

#include <flutter/binary_messenger.h>

// Answers slimm/hardware_encoder.probe with {available, name}.
void RegisterHardwareEncoderProbe(flutter::BinaryMessenger* messenger);

#endif  // FLUTTER_WEBRTC_WINDOWS_HARDWARE_ENCODER_PROBE_H_
