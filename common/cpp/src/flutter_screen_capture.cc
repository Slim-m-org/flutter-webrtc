#include "flutter_screen_capture.h"
#include "flutter_share_frame_limit.h"
#include "flutter_utf8_sanitize.h"
#include "portal_session_guard.h"
#include "portal_stream_watch.h"

#include "task_runner.h"
#include "window_capture_options.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <optional>
#include <stdexcept>

#ifdef __linux__
#include "screen_session_env.h"
#endif

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <objbase.h>
#include <windows.h>
#endif

#include "com_scope.h"

namespace flutter_webrtc_plugin {

namespace {

#ifdef _WIN32
// The loopback capture talks to the audio service through COM, and the worker
// runs it off the platform thread, so the worker joins the multithreaded apartment.
struct WorkerComApi {
  static bool Enter() {
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    return SUCCEEDED(hr);
  }
  static void Leave() { CoUninitialize(); }
};
using WorkerComScope = ComScope<WorkerComApi>;
#else
struct NoComApi {
  static bool Enter() { return false; }
  static void Leave() {}
};
using WorkerComScope = ComScope<NoComApi>;
#endif

libwebrtc::RTCDesktopCapturerOptions CapturerOptionsFor(
    const scoped_refptr<MediaSource>& source,
    bool show_cursor) {
#ifdef _WIN32
  constexpr bool kOnWindows = true;
#else
  constexpr bool kOnWindows = false;
#endif
  return ShareCapturerOptions(kOnWindows && source->type() == kWindow,
                              show_cursor);
}

// Waits, for a bounded time, until `capturer` holds the only reference left,
// so that the capturer is destroyed on the calling thread when this returns
// rather than on whichever thread happens to let go of it last. Callers move
// their reference in, so that `capturer` is the caller's only one.
void ReleaseOnCurrentThread(scoped_refptr<RTCDesktopCapturer> capturer) {
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(2);
  while (std::chrono::steady_clock::now() < deadline) {
    // AddRef returns the new count, so 2 means `capturer` is the only owner.
    const int count = capturer->AddRef();
    capturer->Release();
    if (count <= 2) {
      break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
}

}  // namespace

// libwebrtc keeps raw pointers to its media list and capturer observers. It
// checks them on one thread and calls them on the signaling thread, without
// synchronization, and it can still call them while the plugin is torn down
// (for example, a thumbnail finishing, or a capturer stopping when the
// factory is released). Clearing the pointer with DeRegister...Observer() is
// not safe for the same reason. So libwebrtc is given this proxy instead of
// the FlutterScreenCapture itself. Detach() turns every later call into a
// no-op, and the proxy is intentionally never freed.
class FlutterScreenCapture::ObserverProxy : public MediaListObserver,
                                            public DesktopCapturerObserver {
 public:
  explicit ObserverProxy(FlutterScreenCapture* target) : target_(target) {}

  // Waits for a call in progress to return.
  void Detach() {
    std::lock_guard<std::mutex> lock(mutex_);
    target_ = nullptr;
  }

  void OnMediaSourceAdded(scoped_refptr<MediaSource> source) override {
    std::lock_guard<std::mutex> lock(mutex_);
    if (target_) {
      target_->OnMediaSourceAdded(source);
    }
  }

  void OnMediaSourceRemoved(scoped_refptr<MediaSource> source) override {
    std::lock_guard<std::mutex> lock(mutex_);
    if (target_) {
      target_->OnMediaSourceRemoved(source);
    }
  }

  void OnMediaSourceNameChanged(scoped_refptr<MediaSource> source) override {
    std::lock_guard<std::mutex> lock(mutex_);
    if (target_) {
      target_->OnMediaSourceNameChanged(source);
    }
  }

  void OnMediaSourceThumbnailChanged(
      scoped_refptr<MediaSource> source) override {
    std::lock_guard<std::mutex> lock(mutex_);
    if (target_) {
      target_->OnMediaSourceThumbnailChanged(source);
    }
  }

  void OnStart(scoped_refptr<RTCDesktopCapturer> capturer) override {
    std::lock_guard<std::mutex> lock(mutex_);
    if (target_) {
      target_->OnStart(capturer);
    }
  }

  void OnPaused(scoped_refptr<RTCDesktopCapturer> capturer) override {
    std::lock_guard<std::mutex> lock(mutex_);
    if (target_) {
      target_->OnPaused(capturer);
    }
  }

  void OnStop(scoped_refptr<RTCDesktopCapturer> capturer) override {
    std::lock_guard<std::mutex> lock(mutex_);
    if (target_) {
      target_->OnStop(capturer);
    }
  }

  void OnError(scoped_refptr<RTCDesktopCapturer> capturer) override {
    std::lock_guard<std::mutex> lock(mutex_);
    if (target_) {
      target_->OnError(capturer);
    }
  }

 private:
  std::mutex mutex_;
  FlutterScreenCapture* target_;
};

FlutterScreenCapture::FlutterScreenCapture(FlutterWebRTCBase* base)
    : base_(base), observer_proxy_(new ObserverProxy(this)) {
  // Started here rather than in the initializer list, so that every member
  // the loop uses is constructed first.
  worker_thread_ = std::thread([this] { WorkerLoop(); });
}

FlutterScreenCapture::~FlutterScreenCapture() {
  closing_ = true;
  alive_->store(false);

  // Before the observer goes, so each window capturer's stop still hands its
  // last reference to the worker.
  StopApplicationShares();

  // From here on libwebrtc callbacks no longer reach this object.
  observer_proxy_->Detach();

  // A capture thread reports errors through this object, so it ends first.
  loopback_.TakeAny().Stop();

  // Stop the capturers that are still running, so that their capture loops
  // end now. They are destroyed later, when the factory is released, and
  // that joins each capture thread.
  std::vector<scoped_refptr<RTCDesktopCapturer>> capturers;
  {
    std::lock_guard<std::mutex> lock(capturers_mutex_);
    capturers.swap(active_capturers_);
  }
  for (auto& capturer : capturers) {
    capturer->Stop();
  }

  StopWorker();
}

void FlutterScreenCapture::StopWorker() {
  {
    std::lock_guard<std::mutex> lock(worker_mutex_);
    worker_stopping_ = true;
  }
  worker_cv_.notify_all();
  // The task in progress may be enumerating or capturing windows of this
  // process.
  WaitAnsweringSentMessages([this] { return worker_exited_.load(); });
  if (worker_thread_.joinable()) {
    worker_thread_.join();
  }
}

void FlutterScreenCapture::WaitAnsweringSentMessages(
    const std::function<bool()>& done) {
  // Posted messages are left in the queue.
  while (!done()) {
#ifdef _WIN32
    MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_SENDMESSAGE);
    MSG msg;
    PeekMessage(&msg, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
#else
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
#endif
  }
}

void FlutterScreenCapture::StopApplicationShares() {
  std::vector<std::shared_ptr<AppShare>> shares;
  {
    std::lock_guard<std::mutex> lock(app_shares_mutex_);
    for (const std::weak_ptr<AppShare>& weak : app_shares_) {
      if (std::shared_ptr<AppShare> share = weak.lock()) {
        shares.push_back(std::move(share));
      }
    }
    app_shares_.clear();
  }
  if (shares.empty()) {
    return;
  }
  auto stopped = std::make_shared<std::atomic<bool>>(false);
  PostToWorker([shares, stopped]() {
    for (const std::shared_ptr<AppShare>& share : shares) {
      share->Stop();
    }
    stopped->store(true);
  });
  WaitAnsweringSentMessages([&stopped] { return stopped->load(); });
}

void FlutterScreenCapture::PostToWorker(std::function<void()> task) {
  {
    std::lock_guard<std::mutex> lock(worker_mutex_);
    if (worker_stopping_) {
      return;
    }
    worker_tasks_.push_back(std::move(task));
  }
  worker_cv_.notify_one();
}

void FlutterScreenCapture::WorkerLoop() {
  WorkerComScope com;
  for (;;) {
    std::function<void()> task;
    {
      std::unique_lock<std::mutex> lock(worker_mutex_);
      worker_cv_.wait(
          lock, [this] { return worker_stopping_ || !worker_tasks_.empty(); });
      if (worker_stopping_) {
        break;
      }
      task = std::move(worker_tasks_.front());
      worker_tasks_.pop_front();
    }
    task();
  }
  // Drop the tasks still queued on this thread rather than the destructor's.
  // A queued task may hold the last reference to a stopped capturer, and
  // releasing that reference joins the capturer's thread.
  std::deque<std::function<void()>> dropped;
  {
    std::lock_guard<std::mutex> lock(worker_mutex_);
    dropped.swap(worker_tasks_);
  }
  dropped.clear();
  worker_exited_ = true;
}

void FlutterScreenCapture::PostResult(std::function<void()> reply) {
  if (closing_) {
    return;
  }
  if (base_->task_runner_) {
    base_->task_runner_->EnqueueTask(RunWhileAlive(alive_, std::move(reply)));
  } else {
    reply();
  }
}

std::vector<scoped_refptr<MediaSource>>
FlutterScreenCapture::SourcesSnapshot() {
  std::lock_guard<std::mutex> lock(sources_mutex_);
  return sources_;
}

scoped_refptr<MediaSource> FlutterScreenCapture::FindSource(
    const std::string& source_id) {
  std::lock_guard<std::mutex> lock(sources_mutex_);
  scoped_refptr<MediaSource> source;
  for (auto src : sources_) {
    if (src->id().std_string() == source_id) {
      source = src;
    }
  }
  return source;
}

bool FlutterScreenCapture::BuildDesktopSourcesList(const EncodableList& types,
                                                   bool force_reload,
                                                   bool swallow_list_session) {
  std::lock_guard<std::mutex> build_lock(build_mutex_);
  size_t size = types.size();
  std::vector<scoped_refptr<MediaSource>> sources;
  std::optional<std::vector<ApplicationInfo>> applications;
  // Publishes whatever was built so far, also when an unknown type stops the
  // build early, as the list was always left that way before.
  auto publish = [this, &sources, &applications]() {
    std::lock_guard<std::mutex> lock(sources_mutex_);
    sources_ = std::move(sources);
    if (applications) {
      applications_ = std::move(*applications);
    }
  };
  for (size_t i = 0; i < size; i++) {
    std::string type_str = GetValue<std::string>(types[i]);
    DesktopType desktop_type = DesktopType::kScreen;
    if (type_str == "screen") {
      desktop_type = DesktopType::kScreen;
    } else if (type_str == "window") {
      desktop_type = DesktopType::kWindow;
    } else if (type_str == "application") {
#ifdef _WIN32
      applications = ListApplications();
#endif
      continue;
    } else {
      publish();
      return false;
    }
#ifdef __linux__
    if (desktop_type == DesktopType::kWindow && !CanListWindows()) {
      continue;
    }
    // Without X or a Wayland display there is nothing to capture; libwebrtc
    // would segfault building the list.
    if (desktop_type == DesktopType::kScreen &&
        !flutter_webrtc_plugin::PrepareScreenSession()) {
      continue;
    }
#endif
    scoped_refptr<RTCDesktopMediaList> source_list;
    auto it = medialist_.find(desktop_type);
    if (it != medialist_.end()) {
      source_list = (*it).second;
    } else {
      if (desktop_type == DesktopType::kScreen) {
        PortalStreamWatch::Arm();
        PortalSessionGuard::Begin(swallow_list_session);
      }
      source_list = base_->desktop_device_->GetDesktopMediaList(desktop_type);
      source_list->RegisterMediaListObserver(observer_proxy_);
      medialist_[desktop_type] = source_list;
    }
#ifdef __linux__
    try {
      source_list->UpdateSourceList(force_reload, false);
    } catch (...) {
      continue;
    }
#else
    source_list->UpdateSourceList(force_reload, false);
#endif
    int count = source_list->GetSourceCount();
    for (int j = 0; j < count; j++) {
      sources.push_back(source_list->GetSource(j));
    }
  }
  publish();
  return true;
}

EncodableValue FlutterScreenCapture::SourcesReply() {
  EncodableList sources;
  for (auto source : SourcesSnapshot()) {
    EncodableMap info;
    info[EncodableValue("id")] = EncodableValue(source->id().std_string());
    info[EncodableValue("name")] =
        EncodableValue(SanitizeUtf8ForFlutter(source->name().std_string()));
    info[EncodableValue("type")] =
        EncodableValue(source->type() == kWindow ? "window" : "screen");
    // TODO "thumbnailSize"
    info[EncodableValue("thumbnailSize")] = EncodableMap{
        {EncodableValue("width"), EncodableValue(0)},
        {EncodableValue("height"), EncodableValue(0)},
    };
    sources.push_back(EncodableValue(info));
  }
  std::vector<ApplicationInfo> applications;
  {
    std::lock_guard<std::mutex> lock(sources_mutex_);
    applications = applications_;
  }
  for (const ApplicationInfo& app : applications) {
    EncodableMap info;
    info[EncodableValue("id")] =
        EncodableValue(kApplicationSourcePrefix + std::to_string(app.pid));
    info[EncodableValue("name")] =
        EncodableValue(SanitizeUtf8ForFlutter(app.name));
    info[EncodableValue("type")] = EncodableValue("application");
    info[EncodableValue("thumbnailSize")] = EncodableMap{
        {EncodableValue("width"), EncodableValue(0)},
        {EncodableValue("height"), EncodableValue(0)},
    };
    sources.push_back(EncodableValue(info));
  }
  auto map = EncodableMap();
  map[EncodableValue("sources")] = sources;
  return EncodableValue(map);
}

void FlutterScreenCapture::GetDesktopSources(
    const EncodableList& types,
    std::unique_ptr<MethodResultProxy> result) {
  std::shared_ptr<MethodResultProxy> shared_result(std::move(result));
#ifdef __linux__
  // The portal session guard is armed and settled around the platform
  // thread's call, so Linux keeps enumerating here.
  if (!BuildDesktopSourcesList(types, true, true)) {
    PortalSessionGuard::Disarm();
    shared_result->Error("Bad Arguments", "Failed to get desktop sources");
    return;
  }
  PortalSessionGuard::WhenSettled(
      [shared_result, response = SourcesReply()]() {
        shared_result->Success(response);
      });
#else
  PostToWorker([this, types, shared_result]() {
    if (!BuildDesktopSourcesList(types, true)) {
      PostResult([shared_result]() {
        shared_result->Error("Bad Arguments", "Failed to get desktop sources");
      });
      return;
    }
    PostResult([shared_result, response = SourcesReply()]() {
      shared_result->Success(response);
    });
  });
#endif
}

void FlutterScreenCapture::ResetDesktopSources(
    std::unique_ptr<MethodResultProxy> result) {
  // Dropping the cached lists makes the next enumeration open a fresh
  // capture session (on Linux/Wayland, a new xdg-desktop-portal prompt).
  std::shared_ptr<MethodResultProxy> shared_result(std::move(result));
  PostToWorker([this, shared_result]() {
    {
      std::lock_guard<std::mutex> build_lock(build_mutex_);
      medialist_.clear();
      std::lock_guard<std::mutex> lock(sources_mutex_);
      sources_.clear();
    }
    auto map = EncodableMap();
    map[EncodableValue("result")] = true;
    PostResult([shared_result, map]() {
      shared_result->Success(EncodableValue(map));
    });
  });
}

void FlutterScreenCapture::UpdateDesktopSources(
    const EncodableList& types,
    std::unique_ptr<MethodResultProxy> result) {
  std::shared_ptr<MethodResultProxy> shared_result(std::move(result));
  PostToWorker([this, types, shared_result]() {
    if (!BuildDesktopSourcesList(types, false)) {
      PostResult([shared_result]() {
        shared_result->Error("Bad Arguments",
                             "Failed to update desktop sources");
      });
      return;
    }
    auto map = EncodableMap();
    map[EncodableValue("result")] = true;
    PostResult([shared_result, map]() {
      shared_result->Success(EncodableValue(map));
    });
  });
}

void FlutterScreenCapture::OnMediaSourceAdded(
    scoped_refptr<MediaSource> source) {
  EncodableMap info;
  info[EncodableValue("event")] = "desktopSourceAdded";
  info[EncodableValue("id")] = EncodableValue(source->id().std_string());
  info[EncodableValue("name")] =
      EncodableValue(SanitizeUtf8ForFlutter(source->name().std_string()));
  info[EncodableValue("type")] =
      EncodableValue(source->type() == kWindow ? "window" : "screen");
  // TODO "thumbnailSize"
  info[EncodableValue("thumbnailSize")] = EncodableMap{
      {EncodableValue("width"), EncodableValue(0)},
      {EncodableValue("height"), EncodableValue(0)},
  };
  base_->event_channel()->Success(EncodableValue(info));
}

void FlutterScreenCapture::OnMediaSourceRemoved(
    scoped_refptr<MediaSource> source) {
  EncodableMap info;
  info[EncodableValue("event")] = "desktopSourceRemoved";
  info[EncodableValue("id")] = EncodableValue(source->id().std_string());
  base_->event_channel()->Success(EncodableValue(info));
}

void FlutterScreenCapture::OnMediaSourceNameChanged(
    scoped_refptr<MediaSource> source) {
  EncodableMap info;
  info[EncodableValue("event")] = "desktopSourceNameChanged";
  info[EncodableValue("id")] = EncodableValue(source->id().std_string());
  info[EncodableValue("name")] =
      EncodableValue(SanitizeUtf8ForFlutter(source->name().std_string()));
  base_->event_channel()->Success(EncodableValue(info));
}

void FlutterScreenCapture::OnMediaSourceThumbnailChanged(
    scoped_refptr<MediaSource> source) {
  EncodableMap info;
  info[EncodableValue("event")] = "desktopSourceThumbnailChanged";
  info[EncodableValue("id")] = EncodableValue(source->id().std_string());
  info[EncodableValue("thumbnail")] =
      EncodableValue(source->thumbnail().std_vector());
  base_->event_channel()->Success(EncodableValue(info));
}

void FlutterScreenCapture::OnStart(scoped_refptr<RTCDesktopCapturer> capturer) {
  if (screen_pauses_.OnStarted(capturer.get())) {
    SendCapturerEvent("desktopCapturerResumed", capturer);
  }
}

void FlutterScreenCapture::OnPaused(
    scoped_refptr<RTCDesktopCapturer> capturer) {
  if (screen_pauses_.OnPaused(capturer.get())) {
    SendCapturerEvent("desktopCapturerPaused", capturer);
  }
}

void FlutterScreenCapture::OnStop(scoped_refptr<RTCDesktopCapturer> capturer) {
  screen_pauses_.Remove(capturer.get());

  Loopback loopback = loopback_.TakeFor(capturer.get());
  if (loopback) {
    // The stop joins the capture thread, so it runs on the worker.
    auto retired = std::make_shared<Loopback>(std::move(loopback));
    PostToWorker([retired]() { retired->Stop(); });
  }

  // The capturer is stopping, typically from its track source's destructor,
  // which is about to drop its own reference. Hand ours to the worker thread
  // so the final release, which joins the capturer's thread, happens there.
  scoped_refptr<RTCDesktopCapturer> retired;
  {
    std::lock_guard<std::mutex> lock(capturers_mutex_);
    for (auto it = active_capturers_.begin(); it != active_capturers_.end();
         ++it) {
      if (it->get() == capturer.get()) {
        retired = *it;
        active_capturers_.erase(it);
        break;
      }
    }
  }
  if (retired.get()) {
    PostToWorker([retired]() mutable {
      ReleaseOnCurrentThread(std::move(retired));
    });
  }
}

void FlutterScreenCapture::OnLoopbackError(const std::string& source_id) {
  // Tells Dart the share's system audio stopped while its video goes on.
  EncodableMap info;
  info[EncodableValue("event")] = "loopbackError";
  info[EncodableValue("id")] = EncodableValue(source_id);
  base_->event_channel()->Success(EncodableValue(info));
}

void FlutterScreenCapture::OnApplicationLost(const std::string& source_id) {
  EncodableMap info;
  info[EncodableValue("event")] = "desktopCapturerError";
  info[EncodableValue("id")] = EncodableValue(source_id);
  base_->event_channel()->Success(EncodableValue(info));
}

AppShareHost FlutterScreenCapture::ApplicationShareHost(
    unsigned pid,
    const std::string& source_id,
    bool show_cursor) {
  AppShareHost host;
#ifdef _WIN32
  host.list_windows = [pid]() { return WindowsOfApplication(pid); };
#else
  host.list_windows = []() { return std::vector<ApplicationWindow>(); };
#endif
  host.open_window = [this, show_cursor](const std::string& id) {
    // A window that opened after the list was built is not in it yet.
    scoped_refptr<MediaSource> source = FindSource(id);
    if (!source.get()) {
      BuildDesktopSourcesList({EncodableValue("window")}, true);
      source = FindSource(id);
    }
    scoped_refptr<RTCDesktopCapturer> capturer;
    if (source.get() && !closing_) {
      capturer =
          base_->desktop_device_->CreateDesktopCapturerWithOptions(
              source, CapturerOptionsFor(source, show_cursor));
    }
    if (capturer.get()) {
      capturer->RegisterDesktopCapturerObserver(observer_proxy_);
      std::lock_guard<std::mutex> lock(capturers_mutex_);
      active_capturers_.push_back(capturer);
    }
    return capturer;
  };
  host.close_window = [](scoped_refptr<RTCDesktopCapturer> capturer) {
    // OnStop hands the last reference to the worker.
    capturer->Stop();
  };
  host.on_lost = [this, source_id]() { OnApplicationLost(source_id); };
  return host;
}

void FlutterScreenCapture::OnError(scoped_refptr<RTCDesktopCapturer> capturer) {
  // Tells Dart the share's source is gone, e.g. its window was closed.
  SendCapturerEvent("desktopCapturerError", capturer);
}

void FlutterScreenCapture::SendCapturerEvent(
    const char* event,
    const scoped_refptr<RTCDesktopCapturer>& capturer) {
  EncodableMap info;
  info[EncodableValue("event")] = EncodableValue(event);
  scoped_refptr<MediaSource> source = capturer->source();
  info[EncodableValue("id")] =
      EncodableValue(source.get() ? source->id().std_string() : std::string());
  base_->event_channel()->Success(EncodableValue(info));
}

void FlutterScreenCapture::GetDesktopSourceThumbnail(
    std::string source_id,
    int width,
    int height,
    std::unique_ptr<MethodResultProxy> result) {
  (void)width;
  (void)height;
  std::shared_ptr<MethodResultProxy> shared_result(std::move(result));
  PostToWorker([this, source_id, shared_result]() {
    scoped_refptr<MediaSource> source = FindSource(source_id);
    if (source.get() == nullptr) {
      PostResult([shared_result]() {
        shared_result->Error("Bad Arguments",
                             "Failed to get desktop source thumbnail");
      });
      return;
    }
    source->UpdateThumbnail();
    EncodableValue thumbnail(source->thumbnail().std_vector());
    PostResult(
        [shared_result, thumbnail]() { shared_result->Success(thumbnail); });
  });
}

void FlutterScreenCapture::GetDisplayMedia(
    const EncodableMap& constraints,
    std::unique_ptr<MethodResultProxy> result) {
  PortalSessionGuard::Disarm();
  PortalStreamWatch::Arm();
#ifdef __linux__
  if (PrepareScreenSession() && CapturesThroughPortal()) {
    PortalStreamWatch::Expect();
  }
#endif
  std::string source_id = "0";
  // DesktopType source_type = kScreen;
  double fps = 30.0;
  // Whether the OS cursor is composited into the captured frames, driven by the
  // getDisplayMedia "cursor" video constraint. Defaults to true so behaviour is
  // unchanged when the constraint is absent — that is libwebrtc's own default.
  bool show_cursor = true;
  // The size the caller wants to publish at; the screen is never delivered
  // larger. Without it the screen goes out at its own size.
  std::optional<FrameSize> size_limit;

  const EncodableMap video = findMap(constraints, "video");
  if (video != EncodableMap()) {
    size_limit = RequestedFrameSize(video);
    const EncodableMap deviceId = findMap(video, "deviceId");
    if (deviceId != EncodableMap()) {
      source_id = findString(deviceId, "exact");
      if (source_id.empty()) {
        result->Error("Bad Arguments", "Incorrect video->deviceId->exact");
        return;
      }
      if (source_id != "0") {
        // source_type = DesktopType::kWindow;
      }
    }
    const EncodableMap mandatory = findMap(video, "mandatory");
    if (mandatory != EncodableMap()) {
      double frameRate = findDouble(mandatory, "frameRate");
      if (frameRate != 0.0) {
        fps = frameRate;
      }
    }
    // Accept both the spec's string form ("always"/"never") and a plain bool.
    // Only an explicitly supplied constraint moves off the default, so callers
    // that pass no "cursor" key keep exactly the behaviour they have today.
    const std::string cursor = findString(video, "cursor");
    if (!cursor.empty()) {
      show_cursor = (cursor == "always");
    } else if (video.find(EncodableValue("cursor")) != video.end()) {
      show_cursor = findBoolean(video, "cursor");
    }
  }

  std::string uuid = base_->GenerateUUID();

  scoped_refptr<RTCMediaStream> stream =
      base_->factory_->CreateStream(uuid.c_str());

  EncodableMap params;
  params[EncodableValue("streamId")] = EncodableValue(uuid);

  // An application share has no source of its own: it opens one per window.
  const unsigned app_pid = ApplicationPidFromSourceId(source_id);

  // Checked before any audio starts, so a failed share leaves no capture behind.
  scoped_refptr<MediaSource> source =
      app_pid ? scoped_refptr<MediaSource>() : FindSource(source_id);

#ifdef __linux__
  // If the caller didn't specify a source (source_id == "0"), fall back to
  // the first available screen. When a specific source_id was requested but
  // isn't in the (possibly stale) cached list, rebuild the list and retry
  // the match instead of silently capturing the wrong source.
  // This fallback builds the list on the platform thread. That is safe on
  // Linux, where enumerating windows does not wait on their message loops.
  {
    auto sources = SourcesSnapshot();
    if (!source.get() && !sources.empty() && source_id == "0") {
      source = sources.front();
    }
  }
  if (!source.get()) {
    EncodableList types;
    types.push_back(EncodableValue(std::string("screen")));
    BuildDesktopSourcesList(types, true);
    source = FindSource(source_id);
    auto sources = SourcesSnapshot();
    if (!source.get() && !sources.empty() && source_id == "0") {
      source = sources.front();
    }
  }
#endif

  if (!source.get() && !app_pid) {
    result->Error("Bad Arguments", "source not found!");
    return;
  }

  scoped_refptr<RTCDesktopCapturer> desktop_capturer;
  std::shared_ptr<AppShare> app_share;
  if (app_pid) {
    app_share = std::make_shared<AppShare>(
        ApplicationShareHost(app_pid, source_id, show_cursor),
        size_limit.value_or(FrameSize{}), fps);
  } else {
    desktop_capturer =
        base_->desktop_device_->CreateDesktopCapturerWithOptions(
            source, CapturerOptionsFor(source, show_cursor));
    if (!desktop_capturer.get()) {
      result->Error("Bad Arguments", "CreateDesktopCapturer failed!");
      return;
    }
  }
  // Names what the share's audio belongs to, so it stops with the share.
  const void* const share_owner =
      app_share ? static_cast<const void*>(app_share.get())
                : static_cast<const void*>(desktop_capturer.get());

  // AUDIO

  bool capture_audio = false;
  {
    auto audio_it = constraints.find(EncodableValue("audio"));
    if (audio_it != constraints.end()) {
      if (TypeIs<bool>(audio_it->second)) {
        capture_audio = GetValue<bool>(audio_it->second);
      } else if (TypeIs<EncodableMap>(audio_it->second)) {
        capture_audio = true;
      }
    }
  }

  // A loopback that fails to start leaves the share without audio. It is
  // handed over with the track that carries it.
  using AudioStart = std::pair<std::shared_ptr<Loopback>,
                               scoped_refptr<RTCAudioTrack>>;
  std::shared_ptr<MethodResultProxy> shared_result(std::move(result));
  const EncodableMap constraints_copy = constraints;

  auto finish = [this, shared_result, stream, params, uuid, desktop_capturer,
                 app_share, share_owner, constraints_copy, fps,
                 size_limit](AudioStart audio) mutable {
    if (audio.first) {
      EncodableMap audio_info;
      audio_info[EncodableValue("id")] =
          EncodableValue(audio.second->id().std_string());
      audio_info[EncodableValue("label")] =
          EncodableValue(audio.second->id().std_string());
      audio_info[EncodableValue("kind")] =
          EncodableValue(audio.second->kind().std_string());
      audio_info[EncodableValue("enabled")] =
          EncodableValue(audio.second->enabled());

      EncodableList audioTracks;
      audioTracks.push_back(EncodableValue(audio_info));
      params[EncodableValue("audioTracks")] = EncodableValue(audioTracks);

      audio.first->owner = share_owner;
      auto replaced = std::make_shared<Loopback>(
          loopback_.Replace(std::move(*audio.first)));
      PostToWorker([replaced]() { replaced->Stop(); });

      stream->AddTrack(audio.second);
      base_->local_tracks_[audio.second->id().std_string()] = audio.second;
    } else {
      params[EncodableValue("audioTracks")] = EncodableValue(EncodableList());
    }

  // VIDEO

  EncodableMap video_constraints;
  auto video_it = constraints_copy.find(EncodableValue("video"));
  if (video_it != constraints_copy.end() &&
      TypeIs<EncodableMap>(video_it->second)) {
    video_constraints = GetValue<EncodableMap>(video_it->second);
  }

  scoped_refptr<RTCVideoTrack> track;
  if (app_share) {
    track = app_share->Start(base_->factory_, uuid);
    {
      std::lock_guard<std::mutex> lock(app_shares_mutex_);
      app_shares_.push_back(app_share);
    }
    base_->track_releases_[uuid] = [this, alive = alive_, app_share,
                                    share_owner]() {
      // Released after this object is gone, the share was stopped with it.
      if (!alive->load()) {
        return;
      }
      Loopback retired = loopback_.TakeFor(share_owner);
      if (retired) {
        auto retiring = std::make_shared<Loopback>(std::move(retired));
        PostToWorker([retiring]() { retiring->Stop(); });
      }
      // Not on the platform thread: see `app_shares_`.
      PostToWorker([app_share]() { app_share->Stop(); });
      std::lock_guard<std::mutex> lock(app_shares_mutex_);
      app_shares_.erase(
          std::remove_if(app_shares_.begin(), app_shares_.end(),
                         [&app_share](const std::weak_ptr<AppShare>& weak) {
                           return weak.expired() ||
                                  weak.lock() == app_share;
                         }),
          app_shares_.end());
    };
  } else {
    scoped_refptr<MediaSource> shared = desktop_capturer->source();
    std::function<void(bool)> on_hidden;
#ifdef __linux__
    const bool pauses = shared.get() != nullptr;
    if (pauses && shared->type() == kWindow) {
      on_hidden = [observer = observer_proxy_, desktop_capturer](bool hidden) {
        hidden ? observer->OnPaused(desktop_capturer)
               : observer->OnStart(desktop_capturer);
      };
    }
#else
    const bool pauses = shared.get() && shared->type() == kScreen;
#endif
    if (pauses) {
      screen_pauses_.Add(desktop_capturer.get());
    }
    desktop_capturer->RegisterDesktopCapturerObserver(observer_proxy_);
    {
      std::lock_guard<std::mutex> lock(capturers_mutex_);
      active_capturers_.push_back(desktop_capturer);
    }

    const char* video_source_label = "screen_capture_input";

    scoped_refptr<RTCVideoSource> video_source =
        base_->factory_->CreateDesktopSource(
            desktop_capturer, video_source_label,
            base_->ParseMediaConstraints(video_constraints));

    // The capturer can be asked for neither a size nor an even rate, so the
    // track that is published reads the capture track through a limiter that
    // drops the frames above the rate and scales the rest down.
    scoped_refptr<RTCVideoTrack> capture_track =
        base_->factory_->CreateVideoTrack(video_source,
                                          (uuid + "-capture").c_str());
    auto limiter = std::make_shared<ShareFrameLimiter>(
        size_limit.value_or(FrameSize{}), fps, std::move(on_hidden));
    track = limiter->Start(base_->factory_, capture_track, uuid);
    base_->track_releases_[uuid] = [limiter]() { limiter->Stop(); };
  }

  EncodableList videoTracks;
  EncodableMap info;
  info[EncodableValue("id")] = EncodableValue(track->id().std_string());
  info[EncodableValue("label")] = EncodableValue(track->id().std_string());
  info[EncodableValue("kind")] = EncodableValue(track->kind().std_string());
  info[EncodableValue("enabled")] = EncodableValue(track->enabled());
  videoTracks.push_back(EncodableValue(info));
  params[EncodableValue("videoTracks")] = EncodableValue(videoTracks);

  stream->AddTrack(track);

  base_->local_tracks_[track->id().std_string()] = track;
  base_->screen_track_ids_.insert(track->id().std_string());

  base_->local_streams_[uuid] = stream;

  const bool failed = desktop_capturer.get() &&
                      desktop_capturer->Start(CapturerRate(fps)) ==
                          RTCDesktopCapturer::CS_FAILED;

  shared_result->Success(EncodableValue(params));
  if (failed) {
    // After the answer, so Dart knows the share that this ends.
    SendCapturerEvent("desktopCapturerError", desktop_capturer);
  }
  };

  if (!capture_audio) {
    finish({});
    return;
  }

  // Disable all audio processing for loopback capture.  Echo cancellation,
  // AGC, and noise suppression are designed for microphone input; applied to
  // system audio they treat the captured content as echo/noise and destroy it.
  RTCAudioOptions loopback_opts;
  loopback_opts.echo_cancellation = false;
  loopback_opts.auto_gain_control = false;
  loopback_opts.noise_suppression = false;
  const std::string loopback_source_label =
      "screen_loopback_input_" + base_->GenerateUUID();
  scoped_refptr<RTCAudioSource> loopback_source =
      base_->factory_->CreateAudioSource(loopback_source_label.c_str(),
                                         RTCAudioSource::SourceType::kCustom,
                                         loopback_opts);

  const std::string audio_uuid = base_->GenerateUUID();
  scoped_refptr<RTCAudioTrack> audio_track =
      base_->factory_->CreateAudioTrack(loopback_source, audio_uuid.c_str());

  // Starting the capture waits on the audio service, so it runs on the
  // worker and the platform thread answers once it is done.
  PostToWorker([this, source_id, loopback_source, audio_track,
                start_finish = std::move(finish)]() mutable {
    loopback_.TakeAny().Stop();
    auto loopback = std::make_shared<Loopback>();
    loopback->capturer = CreateLoopbackCapturer(source_id);
    if (loopback->capturer) {
      loopback->capturer->SetOnError(
          [this, source_id]() { OnLoopbackError(source_id); });
    }
    loopback->source = loopback_source;
    const bool started =
        loopback->capturer && loopback->capturer->Start(loopback_source);
    PostResult([reply_finish = std::move(start_finish), loopback, audio_track,
                started]() mutable {
      reply_finish(started ? AudioStart{loopback, audio_track} : AudioStart{});
    });
  });
}

}  // namespace flutter_webrtc_plugin
