#ifndef TEST_STUB_RTC_VIDEO_FRAME_H_
#define TEST_STUB_RTC_VIDEO_FRAME_H_

#include <cstdint>

#include "rtc_types.h"

// An I420 frame; a test that makes frames defines Create.
namespace libwebrtc {
class RTCVideoFrame {
 public:
  static scoped_refptr<RTCVideoFrame> Create(int width, int height,
                                             const uint8_t* data_y,
                                             int stride_y,
                                             const uint8_t* data_u,
                                             int stride_u,
                                             const uint8_t* data_v,
                                             int stride_v);
  virtual ~RTCVideoFrame() = default;
  virtual int width() const = 0;
  virtual int height() const = 0;
  virtual const uint8_t* DataY() const = 0;
  virtual const uint8_t* DataU() const = 0;
  virtual const uint8_t* DataV() const = 0;
  virtual int StrideY() const = 0;
  virtual int StrideU() const = 0;
  virtual int StrideV() const = 0;
};
}  // namespace libwebrtc

#endif  // TEST_STUB_RTC_VIDEO_FRAME_H_
