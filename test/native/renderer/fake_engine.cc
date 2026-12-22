#include "fake_engine.h"

// Mirrors the engine's private data, which the raster thread reads.
typedef struct {
  int64_t id;
  uint32_t gl_texture;
} FlPixelBufferTexturePrivate;

G_DEFINE_TYPE_WITH_PRIVATE(FlPixelBufferTexture,
                           fl_pixel_buffer_texture,
                           G_TYPE_OBJECT)

// The engine whose GL context is current on this thread.
static thread_local FakeEngine* current_context = nullptr;

static FlPixelBufferTexturePrivate* Private(gpointer texture) {
  return static_cast<FlPixelBufferTexturePrivate*>(
      fl_pixel_buffer_texture_get_instance_private(
          static_cast<FlPixelBufferTexture*>(texture)));
}

static int64_t& TextureId(FlTexture* texture) {
  return Private(texture)->id;
}

static void fl_pixel_buffer_texture_dispose(GObject* object) {
  uint32_t& name = Private(object)->gl_texture;
  if (name != 0 && current_context) current_context->DeleteTexture(name);
  name = 0;
  G_OBJECT_CLASS(fl_pixel_buffer_texture_parent_class)->dispose(object);
}

static void fl_pixel_buffer_texture_class_init(
    FlPixelBufferTextureClass* klass) {
  G_OBJECT_CLASS(klass)->dispose = fl_pixel_buffer_texture_dispose;
}
static void fl_pixel_buffer_texture_init(FlPixelBufferTexture*) {}

namespace {
class ScopedContext {
 public:
  explicit ScopedContext(FakeEngine* engine) { current_context = engine; }
  ~ScopedContext() { current_context = nullptr; }
};
}  // namespace

FakeEngine::~FakeEngine() {
  for (auto& entry : textures_) g_object_unref(entry.second);
}

std::vector<uint8_t> FakeEngine::Paint(int64_t id,
                                       uint32_t width,
                                       uint32_t height) {
  ScopedContext context(this);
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
          pixels, &buffer, &width, &height, nullptr)) {
    return {};
  }
  uint32_t& name = Private(texture)->gl_texture;
  if (name == 0) name = GenTexture();
  if (!buffer) return {};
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

size_t FakeEngine::gl_textures() {
  std::lock_guard<std::mutex> lock(mutex_);
  return gl_textures_.size();
}

uint32_t FakeEngine::GenTexture() {
  std::lock_guard<std::mutex> lock(mutex_);
  gl_textures_.insert(++last_gl_texture_);
  return last_gl_texture_;
}

void FakeEngine::DeleteTexture(uint32_t name) {
  std::lock_guard<std::mutex> lock(mutex_);
  gl_textures_.erase(name);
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
