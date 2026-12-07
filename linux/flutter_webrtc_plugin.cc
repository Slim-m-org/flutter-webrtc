#include "flutter_webrtc/flutter_web_r_t_c_plugin.h"

#include "flutter_common.h"
#include "libwebrtc.h"
#include "flutter_webrtc.h"
#include "task_runner_linux.h"

const char* kChannelName = "FlutterWebRTC.Method";
static flutter_webrtc_plugin::FlutterWebRTC* g_shared_instance = nullptr;
//#if defined(_WINDOWS)

namespace flutter_webrtc_plugin {

// A webrtc plugin for windows/linux.
class FlutterWebRTCPluginImpl : public FlutterWebRTCPlugin {
 public:
  static void RegisterWithRegistrar(PluginRegistrar* registrar) {
    auto channel = std::make_unique<MethodChannel>(
        registrar->messenger(), kChannelName,
        &flutter::StandardMethodCodec::GetInstance());

    auto* channel_pointer = channel.get();

    // Uses new instead of make_unique due to private constructor.
    std::unique_ptr<FlutterWebRTCPluginImpl> plugin(
        new FlutterWebRTCPluginImpl(registrar, std::move(channel)));

    channel_pointer->SetMethodCallHandler(
        [plugin_pointer = plugin.get()](const auto& call, auto result) {
          plugin_pointer->HandleMethodCall(call, std::move(result));
        });

    plugin_hw_channel(registrar, plugin.get());

    registrar->AddPlugin(std::move(plugin));
  }

  // Answers 'probe' with whether a GPU H.264 encoder can really open a session.
  static void plugin_hw_channel(PluginRegistrar* registrar,
                                FlutterWebRTCPluginImpl* plugin) {
    plugin->hw_channel_ = std::make_unique<MethodChannel>(
        registrar->messenger(), "slimm/hardware_encoder",
        &flutter::StandardMethodCodec::GetInstance());
    plugin->hw_channel_->SetMethodCallHandler([](const auto& call,
                                                 auto result) {
      if (call.method_name() != "probe") {
        result->NotImplemented();
        return;
      }
      char name[32] = {0};
      const bool available =
          libwebrtc::LibWebRTC::ProbeHardwareH264Encoder(name, sizeof(name));
      flutter::EncodableMap reply;
      reply[flutter::EncodableValue("available")] =
          flutter::EncodableValue(available);
      reply[flutter::EncodableValue("name")] =
          flutter::EncodableValue(std::string(available ? name : ""));
      result->Success(flutter::EncodableValue(reply));
    });
  }

  virtual ~FlutterWebRTCPluginImpl() {
    // Members are destroyed in reverse order, which would free task_runner_
    // before webrtc_. FlutterWebRTC posts events through the task runner
    // while it is torn down, so destroy it first.
    webrtc_.reset();
  }

  BinaryMessenger* messenger() { return messenger_; }

  TextureRegistrar* textures() { return textures_; }

  TaskRunner* task_runner() { return task_runner_.get(); }

 private:
  // Creates a plugin that communicates on the given channel.
  FlutterWebRTCPluginImpl(PluginRegistrar* registrar,
                          std::unique_ptr<MethodChannel> channel)
      : channel_(std::move(channel)),
        messenger_(registrar->messenger()),
        textures_(registrar->texture_registrar()),
        task_runner_(std::make_unique<TaskRunnerLinux>()) {
    webrtc_ = std::make_unique<FlutterWebRTC>(this);
    g_shared_instance = webrtc_.get();
  }

  // Called when a method is called on |channel_|;
  void HandleMethodCall(const MethodCall& method_call,
                        std::unique_ptr<MethodResult> result) {
    // handle method call and forward to webrtc native sdk.
    auto method_call_proxy = MethodCallProxy::Create(method_call);
    webrtc_->HandleMethodCall(
        *method_call_proxy.get(),
        MethodResultProxy::Create(std::move(result), task_runner()));
  }

 private:
  std::unique_ptr<MethodChannel> channel_;
  std::unique_ptr<MethodChannel> hw_channel_;
  std::unique_ptr<FlutterWebRTC> webrtc_;
  BinaryMessenger* messenger_;
  TextureRegistrar* textures_;
  std::unique_ptr<TaskRunner> task_runner_;
};

}  // namespace flutter_webrtc_plugin

void flutter_web_r_t_c_plugin_register_with_registrar(
    FlPluginRegistrar* registrar) {
  static auto* plugin_registrar = new flutter::PluginRegistrar(registrar);
  flutter_webrtc_plugin::FlutterWebRTCPluginImpl::RegisterWithRegistrar(
      plugin_registrar);
}

flutter_webrtc_plugin::FlutterWebRTC* flutter_webrtc_plugin_get_shared_instance() {
  return g_shared_instance;
} 