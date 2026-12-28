#ifndef FLUTTER_WEBRTC_BASE_HXX
#define FLUTTER_WEBRTC_BASE_HXX

#include "probe_memo.h"
#include "flutter_common.h"

#include <string.h>
#include <list>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <mutex>

#include "libwebrtc.h"

#include "rtc_audio_device.h"
#include "rtc_audio_processing.h"
#include "rtc_desktop_device.h"
#include "rtc_dtmf_sender.h"
#include "rtc_frame_cryptor.h"
#include "rtc_media_stream.h"
#include "rtc_media_track.h"
#include "rtc_mediaconstraints.h"
#include "rtc_peerconnection.h"
#include "rtc_peerconnection_factory.h"
#include "rtc_video_device.h"

namespace flutter_webrtc_plugin {

using namespace libwebrtc;

class FlutterVideoRenderer;
class FlutterRTCDataChannelObserver;
class FlutterPeerConnectionObserver;

/// The receiver of the section [mid], by [id] only where that is not known; see
/// receiving_receiver.h.
libwebrtc::scoped_refptr<libwebrtc::RTCRtpReceiver> ReceiverForSection(
    RTCPeerConnection* pc,
    const std::string& mid,
    const std::string& id);

class FlutterWebRTCBase {
 public:
  friend class FlutterMediaStream;
  friend class FlutterPeerConnection;
  friend class FlutterVideoRendererManager;
  friend class FlutterDataChannel;
  friend class FlutterPeerConnectionObserver;
  friend class FlutterScreenCapture;
  friend class FlutterFrameCryptor;
  friend class FlutterDataPacketCryptor;
  enum ParseConstraintType { kMandatory, kOptional };

 public:
  FlutterWebRTCBase(BinaryMessenger* messenger,
                    TextureRegistrar* textures,
                    TaskRunner* task_runner);
  ~FlutterWebRTCBase();

  // Initializes WebRTC and creates the peer connection factory the first time
  // it is needed, applying the process global field trials that the
  // `initialize()` options ask for. Field trials are read when the factory is
  // created, so only the first call decides them; later calls are no-ops.
  // Returns false, leaving WebRTC uninitialized, when the platform audio
  // server is not running; a later call tries again.
  bool EnsureWebRTCInitialized(bool enable_warp = false,
                               bool zero_playout_delay = false);

  // The options a Dart initialize() asked for, used by the later calls that
  // only need the factory to exist.
  void RememberInitializeOptions(bool enable_warp, bool zero_playout_delay) {
    requested_warp_ = enable_warp;
    requested_zero_playout_delay_ = zero_playout_delay;
  }

  virtual scoped_refptr<RTCAudioProcessing> audio_processing() {
    EnsureWebRTCInitialized(requested_warp_, requested_zero_playout_delay_);
    return audio_processing_;
  }

  virtual scoped_refptr<RTCMediaTrack> MediaTrackForId(const std::string& id);

  /// The track that a call with these [params] is about: by `mid` where Dart
  /// knows the section of a remote track, else by `trackId` as before.
  scoped_refptr<RTCMediaTrack> MediaTrackForCall(const EncodableMap& params);

  std::string GenerateUUID();

  // Windows: the index of the default call device (console for playout,
  // communications for capture), which callers select when nothing was
  // chosen; see DefaultCallEndpointId. -1 elsewhere, or when it cannot be
  // found.
  int DefaultAudioDeviceIndex(bool capture);

  // Selects a speaker; choosing the one already selected does nothing.
  // Windows' built-in echo canceller ends a running capture whenever playout
  // restarts, so a real change there restarts the microphone after it, found
  // again by its GUID because list indexes shift when a device is plugged or
  // removed. A microphone that is no longer listed is left alone.
  void SelectPlayoutDevice(uint16_t index);

  // Selects a microphone and remembers it for SelectPlayoutDevice.
  void SelectRecordingDevice(uint16_t index);

  // Windows: moves playout to the current default speaker, which the plugin
  // otherwise resolves only at start. False when no default could be found.
  bool SelectDefaultPlayoutDevice();

  RTCPeerConnection* PeerConnectionForId(const std::string& id);

  void RemovePeerConnectionForId(const std::string& id);

  void RemoveMediaTrackForId(const std::string& id);
  void ReleaseTrackResources(const std::string& id);

  FlutterPeerConnectionObserver* PeerConnectionObserversForId(
      const std::string& id);

  void RemovePeerConnectionObserversForId(const std::string& id);

  scoped_refptr<RTCMediaStream> MediaStreamForId(
      const std::string& id,
      std::string ownerTag = std::string());

  void RemoveStreamForId(const std::string& id);

  bool ParseConstraints(const EncodableMap& constraints,
                        RTCConfiguration* configuration);

  scoped_refptr<RTCMediaConstraints> ParseMediaConstraints(
      const EncodableMap& constraints);

  bool ParseRTCConfiguration(const EncodableMap& map,
                             RTCConfiguration& configuration);

  scoped_refptr<RTCMediaTrack> MediaTracksForId(const std::string& id);

  void RemoveTracksForId(const std::string& id);

  EventChannelProxy* event_channel();

  libwebrtc::scoped_refptr<libwebrtc::RTCRtpSender> GetRtpSenderById(
      RTCPeerConnection* pc,
      std::string id);

  libwebrtc::scoped_refptr<libwebrtc::KeyProvider> GetKeyProviderForId(
      const std::string& keyProviderId);

 private:
  void ParseConstraints(const EncodableMap& src,
                        scoped_refptr<RTCMediaConstraints> mediaConstraints,
                        ParseConstraintType type = kMandatory);

  bool CreateIceServers(const EncodableList& iceServersArray,
                        IceServer* ice_servers);

 protected:
  void ReselectRecordingDevice();
  bool webrtc_initialized_ = false;
  // A failed audio server probe is remembered briefly so repeated calls fail fast.
  ProbeMemo audio_probe_memo_{std::chrono::seconds(5)};
  // Whether `enableWARP` was requested; peer connections created afterwards
  // default to DSCP marking. See EnsureWebRTCInitialized().
  bool warp_enabled_ = false;
  bool requested_warp_ = false;
  bool requested_zero_playout_delay_ = false;
  scoped_refptr<RTCPeerConnectionFactory> factory_;
  scoped_refptr<RTCAudioDevice> audio_device_;
  std::string playout_guid_;
  int playout_index_ = -1;
  std::string recording_guid_;
  scoped_refptr<RTCVideoDevice> video_device_;
  scoped_refptr<RTCDesktopDevice> desktop_device_;
  scoped_refptr<RTCAudioProcessing> audio_processing_;
  RTCConfiguration configuration_;

  std::map<std::string, scoped_refptr<libwebrtc::KeyProvider>> key_providers_;
  std::map<std::string, scoped_refptr<RTCPeerConnection>> peerconnections_;
  std::map<std::string, scoped_refptr<RTCMediaStream>> local_streams_;
  std::map<std::string, scoped_refptr<RTCMediaTrack>> local_tracks_;
  // Ids of screen-capture video tracks, whose own previews are drawn slower.
  std::set<std::string> screen_track_ids_;
  std::map<std::string, scoped_refptr<RTCVideoCapturer>> video_capturers_;
  // Cleanup for a local track that owns more than libwebrtc's refcount
  // releases by itself, run when the track is disposed. Keyed by track id.
  std::map<std::string, std::function<void()>> track_releases_;
  std::map<std::string, std::shared_ptr<FlutterRTCDataChannelObserver>>
      data_channel_observers_;
  std::map<std::string, std::shared_ptr<FlutterPeerConnectionObserver>>
      peerconnection_observers_;
  mutable std::mutex mutex_;

  void lock() { mutex_.lock(); }
  void unlock() { mutex_.unlock(); }

 protected:
  BinaryMessenger* messenger_;
  TaskRunner* task_runner_;
  TextureRegistrar* textures_;
  std::unique_ptr<EventChannelProxy> event_channel_;
};

}  // namespace flutter_webrtc_plugin

#endif  // !FLUTTER_WEBRTC_BASE_HXX
