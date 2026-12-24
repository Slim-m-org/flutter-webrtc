#include <gio/gio.h>

#include <functional>
#include <string>

#include "check.h"
#include "portal_stream_watch.h"

namespace {

using flutter_webrtc_plugin::PortalChoice;
using flutter_webrtc_plugin::PortalStreamWatch;

constexpr char kName[] = "org.freedesktop.portal.Desktop";
constexpr char kPath[] = "/org/freedesktop/portal/desktop";
constexpr char kScreenCast[] = "org.freedesktop.portal.ScreenCast";
constexpr char kRequestPath[] =
    "/org/freedesktop/portal/desktop/request/1_1/webrtc1";
constexpr char kXml[] =
    "<node><interface name='org.freedesktop.portal.ScreenCast'>"
    "<method name='CreateSession'><arg type='a{sv}' direction='in'/>"
    "<arg type='o' direction='out'/></method>"
    "<method name='SelectSources'><arg type='o' direction='in'/>"
    "<arg type='a{sv}' direction='in'/><arg type='o' direction='out'/></method>"
    "<property name='AvailableSourceTypes' type='u' access='read'/>"
    "</interface></node>";

// A portal on a connection of its own, so its messages cross the bus.
struct FakePortal {
  GDBusConnection* bus = nullptr;
  guint32 source_types = 0;
  GVariant* asked = nullptr;
};
FakePortal g_portal;
// Read before the first Arm(), which lasts for the life of the process.
PortalChoice g_choice_unwatched = PortalChoice::kWaiting;

void Until(const std::function<bool()>& done) {
  const gint64 end = g_get_monotonic_time() + 5 * G_USEC_PER_SEC;
  while (!done() && g_get_monotonic_time() < end) {
    g_main_context_iteration(nullptr, FALSE);
    g_usleep(500);
  }
}

void OnCall(GDBusConnection*, const char*, const char*, const char*,
            const char* method, GVariant* args, GDBusMethodInvocation* call,
            gpointer) {
  if (g_strcmp0(method, "SelectSources") == 0) {
    g_clear_pointer(&g_portal.asked, g_variant_unref);
    g_portal.asked = g_variant_get_child_value(args, 1);
  }
  g_dbus_method_invocation_return_value(call,
                                        g_variant_new("(o)", kRequestPath));
}

GVariant* OnGet(GDBusConnection*, const char*, const char*, const char*,
                const char*, GError**, gpointer) {
  return g_variant_new_uint32(g_portal.source_types);
}

void StartPortal() {
  if (g_portal.bus) return;
  const char* address = g_getenv("DBUS_SESSION_BUS_ADDRESS");
  g_portal.bus = g_dbus_connection_new_for_address_sync(
      address,
      static_cast<GDBusConnectionFlags>(
          G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
          G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION),
      nullptr, nullptr, nullptr);
  static const GDBusInterfaceVTable vtable = {OnCall, OnGet, nullptr, {}};
  GDBusNodeInfo* node = g_dbus_node_info_new_for_xml(kXml, nullptr);
  g_dbus_connection_register_object(g_portal.bus, kPath, node->interfaces[0],
                                    &vtable, nullptr, nullptr, nullptr);
  bool owned = false;
  g_bus_own_name_on_connection(
      g_portal.bus, kName, G_BUS_NAME_OWNER_FLAGS_NONE,
      [](GDBusConnection*, const char*, gpointer data) {
        *static_cast<bool*>(data) = true;
      },
      nullptr, &owned, nullptr);
  Until([&] { return owned; });
}

void Call(GDBusProxy* proxy, const char* method, GVariant* args) {
  bool done = false;
  g_dbus_proxy_call(
      proxy, method, args, G_DBUS_CALL_FLAGS_NONE, -1, nullptr,
      [](GObject* source, GAsyncResult* result, gpointer data) {
        GVariant* reply =
            g_dbus_proxy_call_finish(G_DBUS_PROXY(source), result, nullptr);
        if (reply) g_variant_unref(reply);
        *static_cast<bool*>(data) = true;
      },
      &done);
  Until([&] { return done; });
}

// The calls libwebrtc makes for one share, up to the chooser. Returns the
// options the portal was given.
GVariantDict* AskPortal(guint32 available, const char* restore_token) {
  StartPortal();
  g_portal.source_types = available;
  GDBusProxy* proxy = nullptr;
  g_dbus_proxy_new_for_bus(
      G_BUS_TYPE_SESSION, G_DBUS_PROXY_FLAGS_NONE, nullptr, kName, kPath,
      kScreenCast, nullptr,
      [](GObject*, GAsyncResult* result, gpointer data) {
        *static_cast<GDBusProxy**>(data) =
            g_dbus_proxy_new_for_bus_finish(result, nullptr);
      },
      &proxy);
  Until([&] { return proxy != nullptr; });

  Call(proxy, "CreateSession", g_variant_new("(a{sv})", nullptr));
  GVariantBuilder options;
  g_variant_builder_init(&options, G_VARIANT_TYPE_VARDICT);
  g_variant_builder_add(&options, "{sv}", "types", g_variant_new_uint32(1));
  g_variant_builder_add(&options, "{sv}", "multiple",
                        g_variant_new_boolean(FALSE));
  g_variant_builder_add(&options, "{sv}", "cursor_mode",
                        g_variant_new_uint32(4));
  g_variant_builder_add(&options, "{sv}", "persist_mode",
                        g_variant_new_uint32(1));
  if (restore_token) {
    g_variant_builder_add(&options, "{sv}", "restore_token",
                          g_variant_new_string(restore_token));
  }
  g_variant_builder_add(&options, "{sv}", "handle_token",
                        g_variant_new_string("webrtc1"));
  Call(proxy, "SelectSources", g_variant_new("(oa{sv})", kPath, &options));
  g_object_unref(proxy);
  return g_variant_dict_new(g_portal.asked);
}

guint32 Number(GVariantDict* dict, const char* key) {
  guint32 value = 0;
  g_variant_dict_lookup(dict, key, "u", &value);
  return value;
}

// The portal's answer to Start.
void Answer(guint32 response, const char* streams) {
  StartPortal();
  GVariantBuilder results;
  g_variant_builder_init(&results, G_VARIANT_TYPE_VARDICT);
  if (streams) {
    g_variant_builder_add(
        &results, "{sv}", "streams",
        g_variant_new_parsed(streams));
  }
  bool seen = false;
  GDBusConnection* client = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
  const guint id = g_dbus_connection_signal_subscribe(
      client, nullptr, "org.freedesktop.portal.Request", "Response", nullptr,
      nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
      [](GDBusConnection*, const char*, const char*, const char*, const char*,
         GVariant*, gpointer data) { *static_cast<bool*>(data) = true; },
      &seen, nullptr);
  g_dbus_connection_flush_sync(client, nullptr, nullptr);
  g_dbus_connection_emit_signal(
      g_portal.bus, g_dbus_connection_get_unique_name(client), kRequestPath,
      "org.freedesktop.portal.Request", "Response",
      g_variant_new("(ua{sv})", response, &results), nullptr);
  Until([&] { return seen; });
  g_dbus_connection_signal_unsubscribe(client, id);
  g_object_unref(client);
}

TEST(PortalStreamWatch_WithoutTheWatchNoAnswerIsWaitedFor) {
  CHECK(g_choice_unwatched == PortalChoice::kNotAsked);
}

TEST(PortalStreamWatch_AsksForWindowsWhereThePortalHasThem) {
  PortalStreamWatch::Arm();
  GVariantDict* asked = AskPortal(1 | 2 | 4, nullptr);
  CHECK(Number(asked, "types") == (1 | 2));
  g_variant_dict_unref(asked);
}

TEST(PortalStreamWatch_APortalWithoutWindowsIsAskedForMonitorsOnly) {
  PortalStreamWatch::Arm();
  GVariantDict* asked = AskPortal(1, nullptr);
  CHECK(Number(asked, "types") == 1);
  g_variant_dict_unref(asked);
}

TEST(PortalStreamWatch_NoTokenAnswersTheChooserForTheUser) {
  PortalStreamWatch::Arm();
  GVariantDict* asked = AskPortal(1 | 2, "what-the-last-share-showed");
  CHECK(!g_variant_dict_contains(asked, "restore_token"));
  CHECK(Number(asked, "persist_mode") == 0);
  g_variant_dict_unref(asked);
}

TEST(PortalStreamWatch_TheRestOfTheRequestStaysAsItWas) {
  PortalStreamWatch::Arm();
  GVariantDict* asked = AskPortal(1 | 2, nullptr);
  gboolean multiple = TRUE;
  const char* handle = nullptr;
  CHECK(g_variant_dict_lookup(asked, "multiple", "b", &multiple) && !multiple);
  CHECK(Number(asked, "cursor_mode") == 4);
  CHECK(g_variant_dict_lookup(asked, "handle_token", "&s", &handle) &&
        std::string(handle) == "webrtc1");
  g_variant_dict_unref(asked);
}

TEST(PortalStreamWatch_SaysWhetherAWindowOrAMonitorWasPicked) {
  PortalStreamWatch::Arm();
  PortalStreamWatch::Expect();
  CHECK(PortalStreamWatch::Choice() == PortalChoice::kWaiting);
  g_variant_dict_unref(AskPortal(1 | 2, nullptr));
  CHECK(PortalStreamWatch::Choice() == PortalChoice::kWaiting);
  Answer(0, "[(uint32 7, {'source_type': <uint32 2>, 'size': <(640, 480)>})]");
  CHECK(PortalStreamWatch::Choice() == PortalChoice::kWindow);
  CHECK(!PortalStreamWatch::Last());

  PortalStreamWatch::Expect();
  CHECK(PortalStreamWatch::Choice() == PortalChoice::kWaiting);
  g_variant_dict_unref(AskPortal(1 | 2, nullptr));
  Answer(0,
         "[(uint32 8, {'source_type': <uint32 1>, 'position': <(1920, 0)>, "
         "'size': <(1280, 720)>})]");
  CHECK(PortalStreamWatch::Choice() == PortalChoice::kMonitor);
  CHECK(PortalStreamWatch::Last() && PortalStreamWatch::Last()->x == 1920);
}

TEST(PortalStreamWatch_AnAnswerWithoutAStreamDecidesNothing) {
  PortalStreamWatch::Arm();
  PortalStreamWatch::Expect();
  Answer(0, nullptr);
  CHECK(PortalStreamWatch::Choice() == PortalChoice::kWaiting);
  Answer(1, nullptr);
  CHECK(PortalStreamWatch::Choice() == PortalChoice::kWaiting);
}

}  // namespace

// Runs the tests on a private session bus, the one the watch's filter sits on.
int main(int argc, char** argv) {
  ParseArgs(argc, argv);
  if (g_find_program_in_path("dbus-daemon") == nullptr) {
    return SuiteSkipped("no dbus-daemon to start a private session bus");
  }
  GTestDBus* bus = g_test_dbus_new(G_TEST_DBUS_NONE);
  PortalStreamWatch::Expect();
  g_choice_unwatched = PortalStreamWatch::Choice();
  g_test_dbus_up(bus);
  RunRegistry();
  return Finish();
}
