#ifndef TEST_RENDERER_FLUTTER_LINUX_H_
#define TEST_RENDERER_FLUTTER_LINUX_H_

#include <gio/gio.h>
#include <glib-object.h>

#include <cstdint>

// Just what linux/flutter/ uses of the Flutter Linux C API, so the renderer
// tests build without the Flutter SDK. renderer/fake_engine.cc defines it.

G_BEGIN_DECLS

typedef struct _FlBinaryMessenger FlBinaryMessenger;
typedef struct _FlBinaryMessengerResponseHandle FlBinaryMessengerResponseHandle;
typedef struct _FlPluginRegistrar FlPluginRegistrar;
typedef struct _FlTexture FlTexture;
typedef struct _FlTextureRegistrar FlTextureRegistrar;

#define FL_BINARY_MESSENGER(obj) (reinterpret_cast<FlBinaryMessenger*>(obj))
#define FL_TEXTURE(obj) (reinterpret_cast<FlTexture*>(obj))

G_DECLARE_DERIVABLE_TYPE(FlPixelBufferTexture,
                         fl_pixel_buffer_texture,
                         FL,
                         PIXEL_BUFFER_TEXTURE,
                         GObject)

struct _FlPixelBufferTextureClass {
  GObjectClass parent_class;
  gboolean (*copy_pixels)(FlPixelBufferTexture* texture,
                          const uint8_t** buffer,
                          uint32_t* width,
                          uint32_t* height,
                          GError** error);
};

gboolean fl_texture_registrar_register_texture(FlTextureRegistrar* registrar,
                                               FlTexture* texture);
gboolean fl_texture_registrar_mark_texture_frame_available(
    FlTextureRegistrar* registrar,
    FlTexture* texture);
gboolean fl_texture_registrar_unregister_texture(FlTextureRegistrar* registrar,
                                                 FlTexture* texture);

typedef void (*FlBinaryMessengerMessageHandler)(
    FlBinaryMessenger* messenger,
    const gchar* channel,
    GBytes* message,
    FlBinaryMessengerResponseHandle* response_handle,
    gpointer user_data);

void fl_binary_messenger_set_message_handler_on_channel(
    FlBinaryMessenger* messenger,
    const gchar* channel,
    FlBinaryMessengerMessageHandler handler,
    gpointer user_data,
    GDestroyNotify destroy_notify);
gboolean fl_binary_messenger_send_response(
    FlBinaryMessenger* messenger,
    FlBinaryMessengerResponseHandle* response_handle,
    GBytes* response,
    GError** error);
void fl_binary_messenger_send_on_channel(FlBinaryMessenger* messenger,
                                         const gchar* channel,
                                         GBytes* message,
                                         GCancellable* cancellable,
                                         GAsyncReadyCallback callback,
                                         gpointer user_data);
GBytes* fl_binary_messenger_send_on_channel_finish(FlBinaryMessenger* messenger,
                                                   GAsyncResult* result,
                                                   GError** error);

G_END_DECLS

#endif  // TEST_RENDERER_FLUTTER_LINUX_H_
