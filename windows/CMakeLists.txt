cmake_minimum_required(VERSION 3.15)
set(PROJECT_NAME "flutter_webrtc")
project(${PROJECT_NAME} LANGUAGES CXX)

if (CMAKE_VERSION VERSION_GREATER_EQUAL "3.24.0")
  cmake_policy(SET CMP0135 NEW)
endif()

# Add the libwebrtc dependency
include("${CMAKE_CURRENT_SOURCE_DIR}/../third_party/CMakeLists.txt")
include("${CMAKE_CURRENT_SOURCE_DIR}/../third_party/rnnoise/CMakeLists.txt")
include("${CMAKE_CURRENT_SOURCE_DIR}/../third_party/dfn/CMakeLists.txt")

# This value is used when generating builds using this plugin, so it must
# not be changed
set(PLUGIN_NAME "flutter_webrtc_plugin")

add_definitions(-DLIB_WEBRTC_API_DLL)
add_definitions(-DRTC_DESKTOP_DEVICE)

add_library(${PLUGIN_NAME} SHARED
  "../common/cpp/src/flutter_common.cc"
  "../common/cpp/src/flutter_data_channel.cc"
  "../common/cpp/src/flutter_data_packet_cryptor.cc"
  "../common/cpp/src/flutter_frame_cryptor.cc"
  "../common/cpp/src/flutter_capture_chain.cc"
  "../common/cpp/src/flutter_mic_sample_tap.cc"
  "../common/cpp/src/flutter_input_gate.cc"
  "../common/cpp/src/flutter_noise_suppressor.cc"
  "../common/cpp/src/flutter_deep_filter.cc"
  "../common/cpp/src/flutter_onset_cover.cc"
  "../common/cpp/src/flutter_rate_converter.cc"
  "../common/cpp/src/flutter_voice_dynamics.cc"
  "../common/cpp/src/flutter_render_limiter.cc"
  "../common/cpp/src/flutter_render_gains.cc"
  "../common/cpp/src/flutter_render_mix.cc"
  "../common/cpp/src/flutter_media_stream.cc"
  "../common/cpp/src/flutter_utf8_sanitize.cc"
  "../common/cpp/src/flutter_peerconnection.cc"
  "../common/cpp/src/flutter_frame_capturer.cc"
  "../common/cpp/src/flutter_video_renderer.cc"
  "../common/cpp/src/flutter_screen_capture.cc"
  "../common/cpp/src/flutter_share_frame_limit.cc"
  "../common/cpp/src/flutter_frame_rate_gate.cc"
  "../common/cpp/src/flutter_frame_fit.cc"
  "../common/cpp/src/flutter_app_canvas.cc"
  "../common/cpp/src/flutter_app_output_size.cc"
  "../common/cpp/src/flutter_app_share.cc"
  "../common/cpp/src/application_source_id.cc"
  "../common/cpp/src/flutter_webrtc.cc"
  "../common/cpp/src/flutter_webrtc_base.cc"
  "application_loopback_capturer.cc"
  "application_windows.cc"
  "audio_ducking_opt_out.cc"
  "default_audio_endpoint.cc"
  "loopback_capturer_factory.cc"
  "flutter_webrtc_plugin.cc"
  "hardware_encoder_probe.cc"
  "task_runner_windows.cc"
)

include_directories(
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${CMAKE_CURRENT_SOURCE_DIR}/../common/cpp/include"
  "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/svpng"
  "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/libwebrtc/include"
)

apply_standard_settings(${PLUGIN_NAME})
set_target_properties(${PLUGIN_NAME} PROPERTIES
  CXX_VISIBILITY_PRESET hidden)
target_compile_definitions(${PLUGIN_NAME} PRIVATE FLUTTER_PLUGIN_IMPL)
target_include_directories(${PLUGIN_NAME} INTERFACE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${CMAKE_CURRENT_SOURCE_DIR}/../common/cpp/include"
  "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/libwebrtc/include"
)
target_link_libraries(${PLUGIN_NAME} PRIVATE 
  flutter
  flutter_wrapper_plugin
  slimm_rnnoise
  "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/libwebrtc/lib/libwebrtc.dll.lib"
  avrt.lib
  dwmapi.lib
  ksuser.lib
  mmdevapi.lib
  ole32.lib
  runtimeobject.lib
  uuid.lib
  winmm.lib
)
if(TARGET slimm_dfn)
  target_link_libraries(${PLUGIN_NAME} PRIVATE slimm_dfn)
endif()

# List of absolute paths to libraries that should be bundled with the plugin
set(flutter_webrtc_bundled_libraries
  "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/libwebrtc/lib/libwebrtc.dll"
  PARENT_SCOPE
)
