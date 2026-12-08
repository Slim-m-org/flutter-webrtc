#ifndef TEST_STUB_RTC_MEDIACONSTRAINTS_H_
#define TEST_STUB_RTC_MEDIACONSTRAINTS_H_

#include "rtc_types.h"

// Empty constraints; a test that needs them defines Create.
namespace libwebrtc {
class RTCMediaConstraints {
 public:
  static scoped_refptr<RTCMediaConstraints> Create();
  virtual ~RTCMediaConstraints() = default;
};
}  // namespace libwebrtc

#endif  // TEST_STUB_RTC_MEDIACONSTRAINTS_H_
