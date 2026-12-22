#ifndef TEST_RENDERER_FAKE_ENGINE_H_
#define TEST_RENDERER_FAKE_ENGINE_H_

#include <flutter_linux/flutter_linux.h>

#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <vector>

// The texture side of the Flutter Linux engine, with the lifetimes of its
// fl_texture_registrar.cc and fl_engine.cc: the registry holds one reference,
// and a paint uses the texture it looked up without taking another. As in its
// fl_pixel_buffer_texture.cc the first paint makes a GL texture in the engine's
// context, and disposing deletes that name in whatever context is current.
class FakeEngine {
 public:
  FakeEngine() = default;
  ~FakeEngine();

  FlTextureRegistrar* registrar() {
    return reinterpret_cast<FlTextureRegistrar*>(this);
  }

  // Draws a texture as the raster thread does, with the engine's GL context
  // current on the calling thread meanwhile, and returns the bytes it
  // uploaded, or nothing once the texture is unregistered.
  std::vector<uint8_t> Paint(int64_t id, uint32_t width, uint32_t height);

  // Run by Paint after its lookup, and between the copy and the upload.
  std::function<void()> on_looked_up;
  std::function<void()> on_copied;

  void Register(FlTexture* texture);
  bool MarkFrameAvailable(FlTexture* texture);
  bool Unregister(FlTexture* texture);

  size_t registered();

  // How many GL textures exist in the engine's context.
  size_t gl_textures();
  uint32_t GenTexture();
  void DeleteTexture(uint32_t name);

 private:
  std::mutex mutex_;
  std::map<int64_t, FlTexture*> textures_;
  std::set<uint32_t> gl_textures_;
  uint32_t last_gl_texture_ = 0;
};

#endif  // TEST_RENDERER_FAKE_ENGINE_H_
