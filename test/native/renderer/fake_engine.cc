#include "fake_engine.h"

// Mirrors the engine's private data: the id the raster thread reads.
typedef struct {
  int64_t id;
} FlPixelBufferTexturePrivate;

G_DEFINE_TYPE_WITH_PRIVATE(FlPixelBufferTexture,
                           fl_pixel_buffer_texture,
                           G_TYPE_OBJECT)

static void fl_pixel_buffer_texture_class_init(FlPixelBufferTextureClass*) {}
static void fl_pixel_buffer_texture_init(FlPixelBufferTexture*) {}

static int64_t& TextureId(FlTexture* texture) {
  return static_cast<FlPixelBufferTexturePrivate*>(
             fl_pixel_buffer_texture_get_instance_private(
                 reinterpret_cast<FlPixelBufferTexture*>(texture)))
      ->id;
}

FakeEngine::~FakeEngine() {
  for (auto& entry : textures_) g_object_unref(entry.second);
}

std::vector<uint8_t> FakeEngine::Paint(int64_t id,
                                       uint32_t width,
                                       uint32_t height) {
  FlTexture* texture = nullptr;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = textures_.find(id);
    if (it == textures_.end()) return {};
    texture = it->second;
  }
  if (on_looked_up) on_looked_up();
  auto* pixels = reinterpret_cast<FlPixelBufferTexture*>(texture);
  const uint8_t* buffer = nullptr;
  if (!FL_PIXEL_BUFFER_TEXTURE_GET_CLASS(pixels)->copy_pixels(
          pixels, &buffer, &width, &height, nullptr) ||
      !buffer) {
    return {};
  }
  if (on_copied) on_copied();
  // glTexImage2D reads the whole buffer, and the engine reads its private data.
  std::vector<uint8_t> uploaded(buffer, buffer + size_t(width) * height * 4);
  if (TextureId(texture) != id) return {};
  return uploaded;
}

void FakeEngine::Register(FlTexture* texture) {
  const auto id = reinterpret_cast<int64_t>(texture);
  TextureId(texture) = id;
  g_object_ref(texture);
  std::lock_guard<std::mutex> lock(mutex_);
  textures_[id] = texture;
}

bool FakeEngine::MarkFrameAvailable(FlTexture* texture) {
  const int64_t id = TextureId(texture);
  std::lock_guard<std::mutex> lock(mutex_);
  return textures_.count(id) != 0;
}

bool FakeEngine::Unregister(FlTexture* texture) {
  const int64_t id = TextureId(texture);
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!textures_.erase(id)) return false;
  }
  g_object_unref(texture);
  return true;
}

size_t FakeEngine::registered() {
  std::lock_guard<std::mutex> lock(mutex_);
  return textures_.size();
}

static FakeEngine* Engine(FlTextureRegistrar* registrar) {
  return reinterpret_cast<FakeEngine*>(registrar);
}

gboolean fl_texture_registrar_register_texture(FlTextureRegistrar* registrar,
                                               FlTexture* texture) {
  Engine(registrar)->Register(texture);
  return TRUE;
}

gboolean fl_texture_registrar_mark_texture_frame_available(
    FlTextureRegistrar* registrar,
    FlTexture* texture) {
  return Engine(registrar)->MarkFrameAvailable(texture);
}

gboolean fl_texture_registrar_unregister_texture(FlTextureRegistrar* registrar,
                                                 FlTexture* texture) {
  return Engine(registrar)->Unregister(texture);
}

// The tests hand the plugin its own BinaryMessenger, so these only link.
void fl_binary_messenger_set_message_handler_on_channel(
    FlBinaryMessenger*,
    const gchar*,
    FlBinaryMessengerMessageHandler,
    gpointer,
    GDestroyNotify) {}

gboolean fl_binary_messenger_send_response(FlBinaryMessenger*,
                                           FlBinaryMessengerResponseHandle*,
                                           GBytes*,
                                           GError**) {
  return FALSE;
}

void fl_binary_messenger_send_on_channel(FlBinaryMessenger*,
                                         const gchar*,
                                         GBytes*,
                                         GCancellable*,
                                         GAsyncReadyCallback,
                                         gpointer) {}

GBytes* fl_binary_messenger_send_on_channel_finish(FlBinaryMessenger*,
                                                   GAsyncResult*,
                                                   GError**) {
  return nullptr;
}
