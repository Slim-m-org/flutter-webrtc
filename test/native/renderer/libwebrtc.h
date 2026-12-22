#ifndef TEST_RENDERER_LIBWEBRTC_H_
#define TEST_RENDERER_LIBWEBRTC_H_

#include <atomic>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// What flutter_webrtc_base.h and the video renderer use of libwebrtc, with its
// intrusive reference count, so the renderer tests build without downloading
// it. The rtc_*.h files beside this one only include it.
namespace libwebrtc {

class RefCountInterface {
 public:
  virtual int AddRef() const = 0;
  virtual int Release() const = 0;

 protected:
  virtual ~RefCountInterface() = default;
};

template <class T>
class RefCountedObject : public T {
 public:
  template <class... Args>
  explicit RefCountedObject(Args&&... args) : T(std::forward<Args>(args)...) {}

  int AddRef() const override { return ++count_; }
  int Release() const override {
    const int count = --count_;
    if (count == 0) delete this;
    return count;
  }

 private:
  mutable std::atomic<int> count_{0};
};

template <class T>
class scoped_refptr {
 public:
  scoped_refptr(T* p = nullptr) : ptr_(p) {
    if (ptr_) ptr_->AddRef();
  }
  scoped_refptr(const scoped_refptr& other) : scoped_refptr(other.ptr_) {}
  ~scoped_refptr() {
    if (ptr_) ptr_->Release();
  }
  scoped_refptr& operator=(scoped_refptr other) {
    std::swap(ptr_, other.ptr_);
    return *this;
  }
  T* get() const { return ptr_; }
  operator T*() const { return ptr_; }
  T* operator->() const { return ptr_; }

 private:
  T* ptr_;
};

class string {
 public:
  string(std::string value = "") : value_(std::move(value)) {}
  std::string std_string() const { return value_; }

 private:
  std::string value_;
};

template <class T>
class vector {
 public:
  vector(std::vector<T> items = {}) : items_(std::move(items)) {}
  std::vector<T> std_vector() const { return items_; }

 private:
  std::vector<T> items_;
};

class RTCVideoFrame : public RefCountInterface {
 public:
  enum class Type { kARGB, kBGRA, kABGR, kRGBA };
  enum VideoRotation {
    kVideoRotation_0 = 0,
    kVideoRotation_90 = 90,
    kVideoRotation_180 = 180,
    kVideoRotation_270 = 270
  };
  virtual int width() const = 0;
  virtual int height() const = 0;
  virtual VideoRotation rotation() = 0;
  virtual int ConvertToARGB(Type type,
                            uint8_t* dst_argb,
                            int dst_stride_argb,
                            int dest_width,
                            int dest_height) = 0;
};

template <typename VideoFrameT>
class RTCVideoRenderer {
 public:
  virtual ~RTCVideoRenderer() = default;
  virtual void OnFrame(VideoFrameT frame) = 0;
};

class RTCMediaTrack : public RefCountInterface {
 public:
  virtual const string id() const = 0;
};

class RTCVideoTrack : public RTCMediaTrack {
 public:
  virtual void AddRenderer(
      RTCVideoRenderer<scoped_refptr<RTCVideoFrame>>* renderer) = 0;
  virtual void RemoveRenderer(
      RTCVideoRenderer<scoped_refptr<RTCVideoFrame>>* renderer) = 0;
};

class RTCMediaStream : public RefCountInterface {
 public:
  virtual vector<scoped_refptr<RTCVideoTrack>> video_tracks() = 0;
};

// Only held or named by the base class, never called by these tests.
class RTCAudioDevice : public RefCountInterface {};
class RTCAudioProcessing : public RefCountInterface {};
class RTCDesktopDevice : public RefCountInterface {};
class RTCMediaConstraints : public RefCountInterface {};
class RTCPeerConnection : public RefCountInterface {};
class RTCPeerConnectionFactory : public RefCountInterface {};
class RTCRtpReceiver : public RefCountInterface {};
class RTCRtpSender : public RefCountInterface {};
class RTCVideoCapturer : public RefCountInterface {};
class RTCVideoDevice : public RefCountInterface {};
class KeyProvider : public RefCountInterface {};
struct IceServer {};
struct RTCConfiguration {};

}  // namespace libwebrtc

#endif  // TEST_RENDERER_LIBWEBRTC_H_
