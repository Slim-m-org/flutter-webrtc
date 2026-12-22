#ifndef TEST_RENDERER_FAKE_ENGINE_H_
#define TEST_RENDERER_FAKE_ENGINE_H_

#include <flutter_linux/flutter_linux.h>

#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <vector>

// The texture side of the Flutter Linux engine, with the lifetimes of its
// fl_texture_registrar.cc and fl_engine.cc: the registry holds one reference,
// and a paint uses the texture it looked up without taking another.
class FakeEngine {
 public:
  FakeEngine() = default;
  ~FakeEngine();

  FlTextureRegistrar* registrar() {
    return reinterpret_cast<FlTextureRegistrar*>(this);
  }

  // Draws a texture as the raster thread does and returns the bytes it
  // uploaded, or nothing once the texture is unregistered.
  std::vector<uint8_t> Paint(int64_t id, uint32_t width, uint32_t height);

  // Run by Paint after its lookup, and between the copy and the upload.
  std::function<void()> on_looked_up;
  std::function<void()> on_copied;

  void Register(FlTexture* texture);
  bool MarkFrameAvailable(FlTexture* texture);
  bool Unregister(FlTexture* texture);

  size_t registered();

 private:
  std::mutex mutex_;
  std::map<int64_t, FlTexture*> textures_;
};

#endif  // TEST_RENDERER_FAKE_ENGINE_H_
