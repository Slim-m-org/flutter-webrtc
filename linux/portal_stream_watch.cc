#include "portal_stream_watch.h"

#include <gio/gio.h>

#include <cstdio>
#include <mutex>

namespace flutter_webrtc_plugin {
namespace {

constexpr char kRequestInterface[] = "org.freedesktop.portal.Request";
constexpr char kScreenCastInterface[] = "org.freedesktop.portal.ScreenCast";
constexpr char kCreateSession[] = "CreateSession";
constexpr char kSelectSources[] = "SelectSources";
constexpr char kResponse[] = "Response";
constexpr char kSourceTypes[] = "AvailableSourceTypes";
// xdg-desktop-portal's SourceType bits.
constexpr guint32 kMonitorSource = 1;
constexpr guint32 kWindowSource = 2;

std::mutex g_mutex;
bool g_installed = false;
std::optional<PortalStreamGeometry> g_last;
PortalChoice g_choice = PortalChoice::kNotAsked;
// What the portal can share; monitors only until it says more.
guint32 g_source_types = kMonitorSource;

bool Is(GDBusMessage* message, GDBusMessageType type, const char* interface,
        const char* member) {
  return g_dbus_message_get_message_type(message) == type &&
         g_strcmp0(g_dbus_message_get_interface(message), interface) == 0 &&
         g_strcmp0(g_dbus_message_get_member(message), member) == 0;
}

// libwebrtc's proxy reads every property of the portal before its first call,
// so the answer passes here in time and nothing has to be asked for again.
void RememberSourceTypes(GDBusMessage* message) {
  GVariant* body = g_dbus_message_get_body(message);
  if (g_dbus_message_get_message_type(message) !=
          G_DBUS_MESSAGE_TYPE_METHOD_RETURN ||
      body == nullptr || !g_variant_is_of_type(body, G_VARIANT_TYPE("(a{sv})"))) {
    return;
  }
  GVariant* properties = g_variant_get_child_value(body, 0);
  guint32 types = 0;
  if (g_variant_lookup(properties, kSourceTypes, "u", &types)) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_source_types = types;
  }
  g_variant_unref(properties);
}

// The same request for monitors and windows, with nothing that could answer it
// in the user's place. Takes over `message`.
GDBusMessage* WidenRequest(GDBusMessage* message) {
  GVariant* body = g_dbus_message_get_body(message);
  if (body == nullptr ||
      !g_variant_is_of_type(body, G_VARIANT_TYPE("(oa{sv})"))) {
    return message;
  }
  // A message on its way out is locked, so the change goes into a copy.
  GDBusMessage* widened = g_dbus_message_copy(message, nullptr);
  if (widened == nullptr) {
    return message;
  }
  const char* session = nullptr;
  GVariant* asked = nullptr;
  g_variant_get(body, "(&o@a{sv})", &session, &asked);
  GVariantDict options;
  g_variant_dict_init(&options, asked);
  guint32 types = 0;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    types = g_source_types & (kMonitorSource | kWindowSource);
  }
  if (types != 0) {
    g_variant_dict_insert(&options, "types", "u", types);
  }
  g_variant_dict_remove(&options, "restore_token");
  g_variant_dict_remove(&options, "persist_mode");
  g_dbus_message_set_body(
      widened,
      g_variant_new("(o@a{sv})", session, g_variant_dict_end(&options)));
  g_variant_unref(asked);
  g_object_unref(message);
  return widened;
}

void Remember(GVariant* results) {
  GVariant* streams = g_variant_lookup_value(results, "streams",
                                             G_VARIANT_TYPE("a(ua{sv})"));
  if (streams == nullptr) {
    return;
  }
  if (g_variant_n_children(streams) > 0) {
    guint32 node = 0;
    GVariant* props = nullptr;
    g_variant_get_child(streams, 0, "(u@a{sv})", &node, &props);
    guint32 source_type = kMonitorSource;
    g_variant_lookup(props, "source_type", "u", &source_type);
    gint32 x = 0, y = 0, width = 0, height = 0;
    const bool placed = g_variant_lookup(props, "position", "(ii)", &x, &y);
    g_variant_lookup(props, "size", "(ii)", &width, &height);
    std::lock_guard<std::mutex> lock(g_mutex);
    g_choice = source_type == kWindowSource ? PortalChoice::kWindow
                                            : PortalChoice::kMonitor;
    if (placed && source_type == kMonitorSource) {
      g_last = PortalStreamGeometry{x, y, width, height};
    }
    g_variant_unref(props);
  }
  g_variant_unref(streams);
}

GDBusMessage* Watch(GDBusConnection*,
                    GDBusMessage* message,
                    gboolean incoming,
                    gpointer) {
  if (!incoming) {
    if (Is(message, G_DBUS_MESSAGE_TYPE_METHOD_CALL, kScreenCastInterface,
           kCreateSession)) {
      std::lock_guard<std::mutex> lock(g_mutex);
      g_last.reset();
    } else if (Is(message, G_DBUS_MESSAGE_TYPE_METHOD_CALL,
                  kScreenCastInterface, kSelectSources)) {
      return WidenRequest(message);
    }
    return message;
  }
  if (!Is(message, G_DBUS_MESSAGE_TYPE_SIGNAL, kRequestInterface, kResponse)) {
    RememberSourceTypes(message);
    return message;
  }
  GVariant* body = g_dbus_message_get_body(message);
  if (body == nullptr ||
      !g_variant_is_of_type(body, G_VARIANT_TYPE("(ua{sv})"))) {
    return message;
  }
  guint32 response = 1;
  GVariant* results = nullptr;
  g_variant_get(body, "(u@a{sv})", &response, &results);
  if (response == 0) {
    Remember(results);
  }
  g_variant_unref(results);
  return message;
}

}  // namespace

void PortalStreamWatch::Arm() {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_installed) {
    return;
  }
  GError* error = nullptr;
  // The shared connection libwebrtc's portal calls go over; held for the
  // life of the process, like the filter on it.
  GDBusConnection* connection =
      g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
  if (connection == nullptr) {
    fprintf(stderr, "flutter_webrtc: no session bus for the portal watch: %s\n",
            error != nullptr ? error->message : "unknown error");
    g_clear_error(&error);
    return;
  }
  g_dbus_connection_add_filter(connection, Watch, nullptr, nullptr);
  g_installed = true;
}

void PortalStreamWatch::Expect() {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_last.reset();
  // Without the watch no answer would ever end the wait.
  g_choice = g_installed ? PortalChoice::kWaiting : PortalChoice::kNotAsked;
}

PortalChoice PortalStreamWatch::Choice() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_choice;
}

std::optional<PortalStreamGeometry> PortalStreamWatch::Last() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_last;
}

}  // namespace flutter_webrtc_plugin
