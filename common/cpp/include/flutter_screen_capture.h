#ifndef FLUTTER_SCRREN_CAPTURE_HXX
#define FLUTTER_SCRREN_CAPTURE_HXX

#include "flutter_common.h"
#include "flutter_webrtc_base.h"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

#include "alive_guard.h"

#include "application_windows.h"
#include "flutter_app_share.h"
#include "loopback_capturer.h"
#include "loopback_session.h"
#include "rtc_audio_source.h"
#include "rtc_audio_track.h"
#include "rtc_desktop_capturer.h"
#include "rtc_desktop_media_list.h"

namespace flutter_webrtc_plugin {

class FlutterScreenCapture : public MediaListObserver,
                             public DesktopCapturerObserver {
 public:
  FlutterScreenCapture(FlutterWebRTCBase* base);
  virtual ~FlutterScreenCapture();

  void GetDisplayMedia(const EncodableMap& constraints,
                       std::unique_ptr<MethodResultProxy> result);

  void GetDesktopSources(const EncodableList& types,
                         std::unique_ptr<MethodResultProxy> result);

  void ResetDesktopSources(std::unique_ptr<MethodResultProxy> result);

  void UpdateDesktopSources(const EncodableList& types,
                            std::unique_ptr<MethodResultProxy> result);

  void GetDesktopSourceThumbnail(std::string source_id,
                                 int width,
                                 int height,
                                 std::unique_ptr<MethodResultProxy> result);

 protected:
  void OnMediaSourceAdded(scoped_refptr<MediaSource> source) override;

  void OnMediaSourceRemoved(scoped_refptr<MediaSource> source) override;

  void OnMediaSourceNameChanged(scoped_refptr<MediaSource> source) override;

  void OnMediaSourceThumbnailChanged(
      scoped_refptr<MediaSource> source) override;

  void OnStart(scoped_refptr<RTCDesktopCapturer> capturer) override;

  void OnPaused(scoped_refptr<RTCDesktopCapturer> capturer) override;

  void OnStop(scoped_refptr<RTCDesktopCapturer> capturer) override;

  void OnError(scoped_refptr<RTCDesktopCapturer> capturer) override;

  void OnLoopbackError(const std::string& source_id);

  // Sends `event` with the source id of `capturer` to Dart.
  void SendCapturerEvent(const char* event,
                         const scoped_refptr<RTCDesktopCapturer>& capturer);

  // Tells Dart the application share `source_id` has no window left.
  void OnApplicationLost(const std::string& source_id);

 private:
  class ObserverProxy;

  bool BuildDesktopSourcesList(const EncodableList& types,
                               bool force_reload,
                               bool swallow_list_session = false);

  // The `sources` reply for the current list.
  EncodableValue SourcesReply();

  // Copies of `sources_` and a lookup in it, taken under `sources_mutex_`.
  std::vector<scoped_refptr<MediaSource>> SourcesSnapshot();
  scoped_refptr<MediaSource> FindSource(const std::string& source_id);

  // What an application share needs to capture one of its windows.
  AppShareHost ApplicationShareHost(unsigned pid,
                                    const std::string& source_id,
                                    bool show_cursor);

  // Runs `task` on `worker_thread_`, in order with the other queued tasks.
  void PostToWorker(std::function<void()> task);
  void WorkerLoop();
  void StopWorker();

  // Waits for `done` while answering the messages other threads send to this
  // thread's windows, so a thread listing or capturing them is not stuck.
  void WaitAnsweringSentMessages(const std::function<bool()>& done);

  // Stops every application share still running, on the worker, and waits.
  void StopApplicationShares();

  // Answers a method call on the platform thread. The Windows plugin hands
  // over results without a task runner, so a result must not be completed
  // from the worker thread directly.
  void PostResult(std::function<void()> reply);

 private:
  FlutterWebRTCBase* base_;

  // Set when teardown starts. Worker tasks no longer reply after that.
  std::atomic<bool> closing_{false};

  // Cleared first in the destructor, so replies already queued on the task
  // runner do nothing instead of touching a destroyed object.
  AliveToken alive_ = MakeAliveToken();

  // What libwebrtc holds as the media list and capturer observer, in place of
  // `this`. libwebrtc keeps raw observer pointers and may call them after
  // this object is gone, so the proxy is never freed. See ObserverProxy.
  ObserverProxy* observer_proxy_;

  // Building the source list blocks the calling thread until libwebrtc has
  // enumerated every window. On Windows that enumeration skips windows whose
  // message loop does not answer within 50 ms, and reads window titles with
  // GetWindowText, which waits on the owning thread. If the calling thread
  // were the platform thread, which runs the message loop of the host app's
  // own windows, those windows would always be skipped (or the call would
  // deadlock). So getDesktopSources, updateDesktopSources and
  // getDesktopSourceThumbnail run on this worker thread instead, one at a
  // time, and the platform thread never waits on it.
  std::thread worker_thread_;
  std::mutex worker_mutex_;
  std::condition_variable worker_cv_;
  std::deque<std::function<void()>> worker_tasks_;
  bool worker_stopping_ = false;
  std::atomic<bool> worker_exited_{false};

  // Serializes BuildDesktopSourcesList, which owns `medialist_` and the
  // libwebrtc media lists. Never taken on the platform thread on Windows.
  std::mutex build_mutex_;
  std::map<DesktopType, scoped_refptr<RTCDesktopMediaList>> medialist_;

  // The applications the last listing found, as source ids and names.
  std::vector<ApplicationInfo> applications_;

  // The last built source list. Held only briefly, never while enumerating,
  // so the platform thread can take it without waiting on the enumeration.
  std::mutex sources_mutex_;
  std::vector<scoped_refptr<MediaSource>> sources_;

  // Capturers started by GetDisplayMedia, kept so the last reference to each
  // one is dropped on the worker thread. Dropping it joins the capturer's
  // thread, which may be inside PrintWindow on a window owned by this
  // process. If that join ran on the platform thread, or on a thread the
  // platform thread is blocked on, it could deadlock.
  std::mutex capturers_mutex_;
  std::vector<scoped_refptr<RTCDesktopCapturer>> active_capturers_;

  // The active screen capturers that have no picture for now. OnStart also
  // comes when a share begins, which is no resume. Never dereferenced.
  std::set<const RTCDesktopCapturer*> paused_screens_;

  // The application shares started here. Their poll threads list windows
  // through this object, so the destructor stops the ones still running. An
  // application share is only ever stopped on the worker thread: stopping
  // joins its poll thread, which may be building the window list, and that
  // waits on the platform thread's windows.
  std::mutex app_shares_mutex_;
  std::vector<std::weak_ptr<AppShare>> app_shares_;

  // The system audio of the share in progress, empty without loopback support.
  // Keyed to its capturer, because a capturer's stop event can arrive after a
  // newer share has replaced it.
  LoopbackSession loopback_;
};

}  // namespace flutter_webrtc_plugin

#endif  // FLUTTER_SCRREN_CAPTURE_HXX