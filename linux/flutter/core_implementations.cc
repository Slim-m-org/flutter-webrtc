// Copyright 2013 The Flutter Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// This file contains the implementations of any class in the wrapper that
// - is not fully inline, and
// - is necessary for all clients of the wrapper (either app or plugin).
// It exists instead of the usual structure of having some_class_name.cc files
// so that changes to the set of things that need non-header implementations
// are not breaking changes for the template.
//
// If https://github.com/flutter/flutter/issues/57146 is fixed, this can be
// removed in favor of the normal structure since templates will no longer
// manually include files.

#include <cassert>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <new>
#include <utility>
#include <variant>
#include <vector>

#include "binary_messenger_impl.h"
#include "include/flutter/engine_method_result.h"
#include "include/flutter/texture_registrar.h"
#include "texture_registrar_impl.h"

namespace flutter {

// The closed textures of one engine, waiting for its raster thread. The engine
// deletes a texture's GL name in whatever context is current when the last
// reference goes, and only the raster thread has the one that owns it.
//
// They wait for the next copy of any texture of this plugin's registrar. That
// copy takes all of them, so only pictures drawn since the copy before it are
// ever held. When the engine goes away its context takes what is left, and the
// small objects stay. Under the software renderer the engine never copies, so
// there they stay until the process ends.
class ClosedTextures {
 public:
  void Add(FlTextureProxy* texture) {
    std::lock_guard<std::mutex> lock(mutex_);
    textures_.push_back(texture);
  }

  // Must run on the raster thread, inside a copy.
  void Release() {
    std::vector<FlTextureProxy*> textures;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      textures.swap(textures_);
    }
    for (FlTextureProxy* texture : textures) {
      g_object_unref(texture);
    }
  }

 private:
  std::mutex mutex_;
  std::vector<FlTextureProxy*> textures_;
};

}  // namespace flutter

struct FlTextureProxy {
  FlPixelBufferTexture parent_instance;
  flutter::TextureVariant* texture = nullptr;
  std::shared_ptr<flutter::ClosedTextures> closed_textures;
  // Goes up when a copy starts and again when it ends, so it is odd during one.
  gint copy_steps = 0;
};

// What copy_steps holds once the renderer may be freed. No copy starts from an
// odd count, so it cannot be mistaken for one.
static constexpr gint kNoMoreCopies = -1;

struct FlTextureProxyClass {
  FlPixelBufferTextureClass parent_class;
};

G_DEFINE_TYPE(FlTextureProxy,
              fl_texture_proxy,
              fl_pixel_buffer_texture_get_type())

#define FL_TEXTURE_PROXY(obj)                                     \
  (G_TYPE_CHECK_INSTANCE_CAST((obj), fl_texture_proxy_get_type(), \
                              FlTextureProxy))

static gboolean fl_texture_proxy_copy_pixels(FlPixelBufferTexture* texture,
                                             const uint8_t** out_buffer,
                                             uint32_t* width,
                                             uint32_t* height,
                                             GError** error) {
  FlTextureProxy* proxy = FL_TEXTURE_PROXY(texture);
  // The engine can look a texture up, stall past the release of its renderer
  // and only then ask for the copy. It gets no picture, and since |texture| is
  // itself one of the closed ones then, those wait for another copy.
  const gint steps = g_atomic_int_get(&proxy->copy_steps);
  if (steps == kNoMoreCopies ||
      !g_atomic_int_compare_and_exchange(&proxy->copy_steps, steps,
                                         steps + 1)) {
    return TRUE;
  }
  proxy->closed_textures->Release();
  flutter::PixelBufferTexture& pixel_buffer =
      std::get<flutter::PixelBufferTexture>(*proxy->texture);
  const FlutterDesktopPixelBuffer* copy =
      pixel_buffer.CopyPixelBuffer(*width, *height);
  g_atomic_int_inc(&proxy->copy_steps);
  if (copy == nullptr) {
    return TRUE;
  }
  *out_buffer = copy->buffer;
  *width = copy->width;
  *height = copy->height;
  return TRUE;
}

static FlTextureProxy* fl_texture_proxy_new(
    flutter::TextureVariant* texture,
    std::shared_ptr<flutter::ClosedTextures> closed_textures) {
  FlTextureProxy* proxy =
      FL_TEXTURE_PROXY(g_object_new(fl_texture_proxy_get_type(), nullptr));
  proxy->texture = texture;
  proxy->closed_textures = std::move(closed_textures);
  return proxy;
}

static void fl_texture_proxy_finalize(GObject* object) {
  std::destroy_at(&FL_TEXTURE_PROXY(object)->closed_textures);
  G_OBJECT_CLASS(fl_texture_proxy_parent_class)->finalize(object);
}

static void fl_texture_proxy_class_init(FlTextureProxyClass* klass) {
  G_OBJECT_CLASS(klass)->finalize = fl_texture_proxy_finalize;
  FL_PIXEL_BUFFER_TEXTURE_CLASS(klass)->copy_pixels =
      fl_texture_proxy_copy_pixels;
}

// GObject allocates the instance and runs no C++ constructor.
static void fl_texture_proxy_init(FlTextureProxy* self) {
  new (&self->closed_textures) std::shared_ptr<flutter::ClosedTextures>();
}

namespace flutter {

// ========== binary_messenger_impl.h ==========

namespace {
// Passes |message| to |user_data|, which must be a BinaryMessageHandler, along
// with a BinaryReply that will send a response on |message|'s response handle.
//
// This serves as an adaptor between the function-pointer-based message callback
// interface provided by the C API and the std::function-based message handler
// interface of BinaryMessenger.
static void ForwardToHandler(FlBinaryMessenger* messenger,
                             const gchar* channel,
                             GBytes* message,
                             FlBinaryMessengerResponseHandle* response_handle,
                             gpointer user_data) {
  auto handler = g_object_ref(response_handle);
  BinaryReply reply_handler = [messenger, handler](const uint8_t* reply,
                                                   size_t reply_size) mutable {
    if (!handler) {
      std::cerr << "Error: Response can be set only once. Ignoring "
                   "duplicate response."
                << std::endl;
      return;
    }

    g_autoptr(GBytes) response = g_bytes_new(reply, reply_size);
    GError* error = nullptr;
    if (!fl_binary_messenger_send_response(
            messenger, (FlBinaryMessengerResponseHandle*)handler, response,
            &error)) {
      g_warning("Failed to send binary response: %s", error->message);
    }
  };

  const BinaryMessageHandler& message_handler =
      *static_cast<BinaryMessageHandler*>(user_data);

  if (user_data == nullptr) {
    std::cerr << "Error: user_data is null" << std::endl;
    return;
  }

  message_handler(
      static_cast<const uint8_t*>(g_bytes_get_data(message, nullptr)),
      g_bytes_get_size(message), std::move(reply_handler));
}
}  // namespace

BinaryMessengerImpl::BinaryMessengerImpl(FlBinaryMessenger* core_messenger)
    : messenger_(core_messenger) {}

BinaryMessengerImpl::~BinaryMessengerImpl() = default;

struct Captures {
  BinaryReply reply;
};

static void message_reply_cb(GObject* object,
                             GAsyncResult* result,
                             gpointer user_data) {
  g_autoptr(GError) error = nullptr;
  auto captures = reinterpret_cast<Captures*>(user_data);
  g_autoptr(GBytes) message = fl_binary_messenger_send_on_channel_finish(
      FL_BINARY_MESSENGER(object), result, &error);
  captures->reply(
      static_cast<const uint8_t*>(g_bytes_get_data(message, nullptr)),
      g_bytes_get_size(message));
  delete captures;
};

void BinaryMessengerImpl::Send(const std::string& channel,
                               const uint8_t* message,
                               size_t message_size,
                               BinaryReply reply) const {
  if (reply == nullptr) {
    g_autoptr(GBytes) data = g_bytes_new(message, message_size);
    fl_binary_messenger_send_on_channel(messenger_, channel.c_str(), data,
                                        nullptr, nullptr, nullptr);
    return;
  }

  auto captures = new Captures();
  captures->reply = reply;

  g_autoptr(GBytes) data = g_bytes_new(message, message_size);
  fl_binary_messenger_send_on_channel(messenger_, channel.c_str(), data,
                                      nullptr, message_reply_cb, captures);
}

void BinaryMessengerImpl::SetMessageHandler(const std::string& channel,
                                            BinaryMessageHandler handler) {
  if (!handler) {
    handlers_.erase(channel);
    fl_binary_messenger_set_message_handler_on_channel(
        messenger_, channel.c_str(), nullptr, nullptr, nullptr);
    return;
  }
  // Save the handler, to keep it alive.
  handlers_[channel] = std::move(handler);
  BinaryMessageHandler* message_handler = &handlers_[channel];
  // Set an adaptor callback that will invoke the handler.
  fl_binary_messenger_set_message_handler_on_channel(
      messenger_, channel.c_str(), ForwardToHandler, message_handler, nullptr);
}

// ========== engine_method_result.h ==========

namespace internal {

ReplyManager::ReplyManager(BinaryReply reply_handler)
    : reply_handler_(std::move(reply_handler)) {
  assert(reply_handler_);
}

ReplyManager::~ReplyManager() {
  if (reply_handler_) {
    // Warn, rather than send a not-implemented response, since the engine may
    // no longer be valid at this point.
    std::cerr
        << "Warning: Failed to respond to a message. This is a memory leak."
        << std::endl;
  }
}

void ReplyManager::SendResponseData(const std::vector<uint8_t>* data) {
  if (!reply_handler_) {
    std::cerr
        << "Error: Only one of Success, Error, or NotImplemented can be "
           "called,"
        << " and it can be called exactly once. Ignoring duplicate result."
        << std::endl;
    return;
  }

  const uint8_t* message = data && !data->empty() ? data->data() : nullptr;
  size_t message_size = data ? data->size() : 0;
  reply_handler_(message, message_size);
  reply_handler_ = nullptr;
}

}  // namespace internal

// ========== texture_registrar_impl.h ==========

namespace {

// An unregistered texture the raster thread may still be drawing. It belongs to
// its timer and to nothing else, so it can outlive the registrar.
struct RetiredTexture {
  FlTextureProxy* proxy;
  std::function<void()> on_released;
  gint seen_copy_steps;
};

// Ends the wait after a whole delay in which no copy ran, and lets none start.
gboolean CheckRetiredTexture(gpointer user_data) {
  auto* retired = static_cast<RetiredTexture*>(user_data);
  const gint steps = g_atomic_int_get(&retired->proxy->copy_steps);
  const bool idle = steps == retired->seen_copy_steps && steps % 2 == 0;
  retired->seen_copy_steps = steps;
  const bool closed =
      idle && g_atomic_int_compare_and_exchange(&retired->proxy->copy_steps,
                                                steps, kNoMoreCopies);
  return closed ? G_SOURCE_REMOVE : G_SOURCE_CONTINUE;
}

void ReleaseRetiredTexture(gpointer user_data) {
  std::unique_ptr<RetiredTexture> retired(
      static_cast<RetiredTexture*>(user_data));
  retired->proxy->closed_textures->Add(retired->proxy);
  if (retired->on_released) {
    retired->on_released();
  }
}

}  // namespace

TextureRegistrarImpl::TextureRegistrarImpl(
    FlTextureRegistrar* texture_registrar_ref,
    unsigned release_delay_ms)
    : texture_registrar_ref_(texture_registrar_ref),
      release_delay_ms_(release_delay_ms),
      closed_textures_(std::make_shared<ClosedTextures>()) {}

TextureRegistrarImpl::~TextureRegistrarImpl() = default;

int64_t TextureRegistrarImpl::RegisterTexture(TextureVariant* texture) {
  auto texture_proxy = fl_texture_proxy_new(texture, closed_textures_);
  fl_texture_registrar_register_texture(texture_registrar_ref_,
                                        FL_TEXTURE(texture_proxy));
  int64_t texture_id = reinterpret_cast<int64_t>(texture_proxy);
  std::lock_guard<std::mutex> lock(textures_mutex_);
  textures_[texture_id] = texture_proxy;
  return texture_id;
}

bool TextureRegistrarImpl::MarkTextureFrameAvailable(int64_t texture_id) {
  // Held over the engine call, so the texture is not unregistered during it.
  std::lock_guard<std::mutex> lock(textures_mutex_);
  auto it = textures_.find(texture_id);
  if (it != textures_.end()) {
    return fl_texture_registrar_mark_texture_frame_available(
        texture_registrar_ref_, FL_TEXTURE(it->second));
  }
  return false;
}

void TextureRegistrarImpl::UnregisterTexture(int64_t texture_id,
                                             std::function<void()> callback) {
  FlTextureProxy* texture = nullptr;
  {
    std::lock_guard<std::mutex> lock(textures_mutex_);
    auto it = textures_.find(texture_id);
    if (it != textures_.end()) {
      texture = it->second;
      textures_.erase(it);
    }
  }
  if (!texture) {
    if (callback) {
      callback();
    }
    return;
  }
  fl_texture_registrar_unregister_texture(texture_registrar_ref_,
                                          FL_TEXTURE(texture));
  auto* retired = new RetiredTexture{texture, std::move(callback),
                                     g_atomic_int_get(&texture->copy_steps)};
  g_timeout_add_full(G_PRIORITY_DEFAULT, release_delay_ms_, CheckRetiredTexture,
                     retired, ReleaseRetiredTexture);
}

}  // namespace flutter
