#include "flutter_webrtc_base.h"

#include "receiving_receiver.h"

#include "flutter_data_channel.h"
#include "flutter_capture_chain.h"
#include "flutter_render_limiter.h"
#include "audio_device_lookup.h"
#include "audio_ducking_opt_out.h"
#include "audio_server_probe.h"
#include "probe_memo.h"
#ifdef _WIN32
#include "default_audio_endpoint.h"
#endif
#include "flutter_peerconnection.h"

#include <vector>

#include "helper.h"
#include "rtc_field_trials.h"

namespace flutter_webrtc_plugin {

const char* kEventChannelName = "FlutterWebRTC.Event";

// `WebRTC-ForcePlayoutDelay` renders every frame as soon as it is decoded
// instead of holding it back for the jitter buffer target delay. Opted into
// through the `zeroPlayoutDelay` initialize() option, and read at the same
// moment as `WebRTC-IceHandshakeDtls` below.
const char kFieldTrialForcePlayoutDelayKey[] = "WebRTC-ForcePlayoutDelay";

// `WebRTC-ForcePlayoutDelay` is parametrized rather than a plain "Enabled"
// flag: pin both ends of the playout delay to 0 ms.
const char kFieldTrialZeroPlayoutDelayValue[] = "min_ms:0,max_ms:0";

// Builds a "Key/Value/" field trial entry.
static std::string FieldTrial(const std::string& key,
                              const std::string& value) {
  return key + "/" + value + "/";
}

// Builds a "Key/Enabled/" field trial entry.
static std::string EnabledFieldTrial(const std::string& key) {
  return FieldTrial(key, kRTCFieldTrialEnabledValue);
}

FlutterWebRTCBase::FlutterWebRTCBase(BinaryMessenger* messenger,
                                     TextureRegistrar* textures,
                                     TaskRunner *task_runner)
    : messenger_(messenger), task_runner_(task_runner), textures_(textures) {
  event_channel_ = EventChannelProxy::Create(messenger_, task_runner_, kEventChannelName);
}

FlutterWebRTCBase::~FlutterWebRTCBase() {
  while (!track_releases_.empty()) {
    ReleaseTrackResources(track_releases_.begin()->first);
  }
  if (webrtc_initialized_) {
    LibWebRTC::Terminate();
  }
}

bool FlutterWebRTCBase::EnsureWebRTCInitialized(bool enable_warp,
                                                bool zero_playout_delay) {
  if (webrtc_initialized_) {
    return true;
  }
  if (!audio_probe_memo_.Run(AudioServerReachable)) {
    return false;
  }
  webrtc_initialized_ = true;
  warp_enabled_ = enable_warp;

  // WARP (WebRTC Abridged Roundtrip Protocol, draft-uberti-tsvwg-warp) is
  // opted into through the `enableWARP` initialize() option. The part of it
  // that libwebrtc implements is `WebRTC-IceHandshakeDtls`, the DTLS handshake
  // piggybacked on the ICE STUN binding exchange. Field trials are process
  // global and are read when the peer connection factory builds its
  // environment, which is why the factory is created here instead of in the
  // constructor: the options only arrive with the initialize() call.
  std::vector<libwebrtc::string> field_trials;
  if (enable_warp) {
    field_trials.push_back(
        EnabledFieldTrial(kRTCFieldTrialIceHandshakeDtlsKey));
  }
  if (zero_playout_delay) {
    field_trials.push_back(FieldTrial(kFieldTrialForcePlayoutDelayKey,
                                      kFieldTrialZeroPlayoutDelayValue));
  }

  if (field_trials.empty()) {
    LibWebRTC::Initialize();
  } else {
    LibWebRTC::InitializeWithFieldTrials(
        libwebrtc::vector<libwebrtc::string>(field_trials));
  }

  factory_ = LibWebRTC::CreateRTCPeerConnectionFactory();
  factory_->Initialize();
  audio_device_ = factory_->GetAudioDevice();
  video_device_ = factory_->GetVideoDevice();
  desktop_device_ = factory_->GetDesktopDevice();
  const int playout = DefaultAudioDeviceIndex(false);
  if (playout >= 0) {
    SelectPlayoutDevice(static_cast<uint16_t>(playout));
  }
  const int recording = DefaultAudioDeviceIndex(true);
  if (recording >= 0) {
    SelectRecordingDevice(static_cast<uint16_t>(recording));
  }
  OptOutOfAudioDucking();
  audio_processing_ = factory_->GetAudioProcessing();
  if (audio_processing_) {
    audio_processing_->SetCapturePostProcessing(CaptureChain::Instance());
    audio_processing_->SetRenderPreProcessing(RenderLimiter::Instance());
  }

  audio_device_->OnDeviceChange([&] {
    OptOutOfAudioDucking();
    EncodableMap info;
    info[EncodableValue("event")] = "onDeviceChange";
    event_channel()->Success(EncodableValue(info), false);
  });
  return true;
}

EventChannelProxy* FlutterWebRTCBase::event_channel() {
  return event_channel_ ? event_channel_.get() : nullptr;
}

void FlutterWebRTCBase::SelectPlayoutDevice(uint16_t index) {
  if (!audio_device_) return;
  char name[256] = {0};
  char guid[256] = {0};
  audio_device_->PlayoutDeviceName(index, name, guid);
  // The same device at a different index is a real change: the module reads
  // the list by index each time playout starts.
  if (!playout_guid_.empty() && playout_guid_ == guid &&
      playout_index_ == index) {
    return;
  }
  audio_device_->SetPlayoutDevice(index);
  playout_guid_ = guid;
  playout_index_ = index;
#ifdef _WIN32
  ReselectRecordingDevice();
#endif
}

void FlutterWebRTCBase::SelectRecordingDevice(uint16_t index) {
  if (!audio_device_) return;
  char name[256] = {0};
  char guid[256] = {0};
  audio_device_->RecordingDeviceName(index, name, guid);
  audio_device_->SetRecordingDevice(index);
  recording_guid_ = guid;
}

bool FlutterWebRTCBase::SelectDefaultPlayoutDevice() {
  const int index = DefaultAudioDeviceIndex(false);
  if (index < 0) return false;
  SelectPlayoutDevice(static_cast<uint16_t>(index));
  return true;
}

void FlutterWebRTCBase::ReselectRecordingDevice() {
  if (recording_guid_.empty()) return;
  const int index = IndexOfDeviceGuid(
      audio_device_->RecordingDevices(), recording_guid_,
      [this](int i, std::string* guid) {
        char name[256] = {0};
        char current[256] = {0};
        if (audio_device_->RecordingDeviceName(static_cast<uint16_t>(i), name,
                                               current) != 0) {
          return false;
        }
        *guid = current;
        return true;
      });
  if (index < 0) return;
  audio_device_->SetRecordingDevice(static_cast<uint16_t>(index));
}

int FlutterWebRTCBase::DefaultAudioDeviceIndex(bool capture) {
#ifdef _WIN32
  if (!audio_device_) return -1;
  const std::string id = DefaultCallEndpointId(capture);
  if (id.empty()) return -1;
  char name[256];
  char guid[256];
  const int16_t count = capture ? audio_device_->RecordingDevices()
                                : audio_device_->PlayoutDevices();
  for (int16_t i = 0; i < count; i++) {
    const uint16_t index = static_cast<uint16_t>(i);
    const int32_t got =
        capture ? audio_device_->RecordingDeviceName(index, name, guid)
                : audio_device_->PlayoutDeviceName(index, name, guid);
    if (got == 0 && id == guid) return i;
  }
#else
  (void)capture;
#endif
  return -1;
}

std::string FlutterWebRTCBase::GenerateUUID() {
  return libwebrtc::Helper::CreateRandomUuid().std_string();
}

RTCPeerConnection* FlutterWebRTCBase::PeerConnectionForId(
    const std::string& id) {
  auto it = peerconnections_.find(id);

  if (it != peerconnections_.end())
    return (*it).second.get();

  return nullptr;
}

void FlutterWebRTCBase::RemovePeerConnectionForId(const std::string& id) {
  auto it = peerconnections_.find(id);
  if (it != peerconnections_.end())
    peerconnections_.erase(it);
}

scoped_refptr<RTCMediaTrack> FlutterWebRTCBase ::MediaTrackForId(const std::string& id) {
  auto it = local_tracks_.find(id);

  if (it != local_tracks_.end())
    return (*it).second;

  for (auto kv : peerconnection_observers_) {
    auto pco = kv.second.get();
    auto track = pco->MediaTrackForId(id);
    if (track != nullptr)
      return track;
  }

  return nullptr;
}

scoped_refptr<RTCMediaTrack> FlutterWebRTCBase::MediaTrackForCall(
    const EncodableMap& params) {
  const std::string mid = findString(params, "mid");
  if (mid.empty()) {
    return MediaTrackForId(findString(params, "trackId"));
  }
  // Not by id when the section has ended: that could be somebody else's track.
  auto pco =
      PeerConnectionObserversForId(findString(params, "peerConnectionId"));
  return pco ? pco->TrackForSection(mid) : nullptr;
}

void FlutterWebRTCBase::RemoveMediaTrackForId(const std::string& id) {
  auto it = local_tracks_.find(id);
  if (it != local_tracks_.end())
    local_tracks_.erase(it);
  ReleaseTrackResources(id);
}

void FlutterWebRTCBase::ReleaseTrackResources(const std::string& id) {
  screen_track_ids_.erase(id);
  auto it = track_releases_.find(id);
  if (it == track_releases_.end())
    return;
  auto release = std::move(it->second);
  track_releases_.erase(it);
  release();
}

FlutterPeerConnectionObserver* FlutterWebRTCBase::PeerConnectionObserversForId(
    const std::string& id) {
  auto it = peerconnection_observers_.find(id);

  if (it != peerconnection_observers_.end())
    return (*it).second.get();

  return nullptr;
}

void FlutterWebRTCBase::RemovePeerConnectionObserversForId(
    const std::string& id) {
  auto it = peerconnection_observers_.find(id);
  if (it != peerconnection_observers_.end())
    peerconnection_observers_.erase(it);
}

scoped_refptr<RTCMediaStream> FlutterWebRTCBase::MediaStreamForId(
    const std::string& id, std::string ownerTag) {
  if (!ownerTag.empty()) {
    if (ownerTag == "local") {
      auto it = local_streams_.find(id);
      if (it != local_streams_.end()) {
        return (*it).second;
      }
    } else {
      auto pco = peerconnection_observers_.find(ownerTag);
      if (peerconnection_observers_.end() != pco) {
        auto stream = pco->second->MediaStreamForId(id);
        if (stream != nullptr) {
          return stream;
        }
      }
    }
  }

  auto it = local_streams_.find(id);
  if (it != local_streams_.end()) {
    return (*it).second;
  }

  return nullptr;
}

void FlutterWebRTCBase::RemoveStreamForId(const std::string& id) {
  auto it = local_streams_.find(id);
  if (it != local_streams_.end())
    local_streams_.erase(it);
}

bool FlutterWebRTCBase::ParseConstraints(const EncodableMap& constraints,
                                         RTCConfiguration* configuration) {
  memset(&configuration->ice_servers, 0, sizeof(configuration->ice_servers));
  return false;
}

void FlutterWebRTCBase::ParseConstraints(
    const EncodableMap& src,
    scoped_refptr<RTCMediaConstraints> mediaConstraints,
    ParseConstraintType type /*= kMandatory*/) {
  for (auto kv : src) {
    EncodableValue k = kv.first;
    EncodableValue v = kv.second;
    std::string key = GetValue<std::string>(k);
    std::string value;
    if (TypeIs<EncodableList>(v) || TypeIs<EncodableMap>(v)) {
    } else if (TypeIs<std::string>(v)) {
      value = GetValue<std::string>(v);
    } else if (TypeIs<double>(v)) {
      value = std::to_string(GetValue<double>(v));
    } else if (TypeIs<int>(v)) {
      value = std::to_string(GetValue<int>(v));
    } else if (TypeIs<bool>(v)) {
      value = GetValue<bool>(v) ? RTCMediaConstraints::kValueTrue
                                : RTCMediaConstraints::kValueFalse;
    } else {
      continue;
    }
    if (type == kMandatory) {
      mediaConstraints->AddMandatoryConstraint(key.c_str(), value.c_str());
    } else {
      mediaConstraints->AddOptionalConstraint(key.c_str(), value.c_str());
      if (key == "DtlsSrtpKeyAgreement") {
        configuration_.srtp_type = GetValue<bool>(v)
                                       ? MediaSecurityType::kDTLS_SRTP
                                       : MediaSecurityType::kSDES_SRTP;
      }
    }
  }
}

scoped_refptr<RTCMediaConstraints> FlutterWebRTCBase::ParseMediaConstraints(
    const EncodableMap& constraints) {
  scoped_refptr<RTCMediaConstraints> media_constraints =
      RTCMediaConstraints::Create();

  if (constraints.find(EncodableValue("mandatory")) != constraints.end()) {
    auto it = constraints.find(EncodableValue("mandatory"));
    const EncodableMap mandatory = GetValue<EncodableMap>(it->second);
    ParseConstraints(mandatory, media_constraints, kMandatory);
  } else {
    // Log.d(TAG, "mandatory constraints are not a map");
  }

  auto it = constraints.find(EncodableValue("optional"));
  if (it != constraints.end()) {
    const EncodableValue optional = it->second;
    if (TypeIs<EncodableMap>(optional)) {
      ParseConstraints(GetValue<EncodableMap>(optional), media_constraints,
                       kOptional);
    } else if (TypeIs<EncodableList>(optional)) {
      const EncodableList list = GetValue<EncodableList>(optional);
      for (size_t i = 0; i < list.size(); i++) {
        ParseConstraints(GetValue<EncodableMap>(list[i]), media_constraints,
                         kOptional);
      }
    }
  } else {
    // Log.d(TAG, "optional constraints are not an array");
  }

  return media_constraints;
}

bool FlutterWebRTCBase::CreateIceServers(const EncodableList& iceServersArray,
                                         IceServer* ice_servers) {
  size_t size = iceServersArray.size();
  for (size_t i = 0; i < size; i++) {
    IceServer& ice_server = ice_servers[i];
    EncodableMap iceServerMap = GetValue<EncodableMap>(iceServersArray[i]);

    if (iceServerMap.find(EncodableValue("username")) != iceServerMap.end()) {
      ice_server.username = GetValue<std::string>(
          iceServerMap.find(EncodableValue("username"))->second);
    }
    if (iceServerMap.find(EncodableValue("credential")) != iceServerMap.end()) {
      ice_server.password = GetValue<std::string>(
          iceServerMap.find(EncodableValue("credential"))->second);
    }

    auto it = iceServerMap.find(EncodableValue("url"));
    if (it != iceServerMap.end() && TypeIs<std::string>(it->second)) {
      ice_server.uri = GetValue<std::string>(it->second);
    }
    it = iceServerMap.find(EncodableValue("urls"));
    if (it != iceServerMap.end()) {
      if (TypeIs<std::string>(it->second)) {
        ice_server.uri = GetValue<std::string>(it->second);
      }
      if (TypeIs<EncodableList>(it->second)) {
        const EncodableList urls = GetValue<EncodableList>(it->second);
        for (auto url : urls) {
          if (TypeIs<EncodableMap>(url)) {
            const EncodableMap map = GetValue<EncodableMap>(url);
            std::string value;
            auto it2 = map.find(EncodableValue("url"));
            if (it2 != map.end()) {
              ice_server.uri = GetValue<std::string>(it2->second);
            }
          } else if (TypeIs<std::string>(url)) {
            ice_server.uri = GetValue<std::string>(url);
          }
        }
      }
    }
  }
  return size > 0;
}

bool FlutterWebRTCBase::ParseRTCConfiguration(const EncodableMap& map,
                                              RTCConfiguration& conf) {
  // Enable SNAP (SCTP INIT in SDP), part of WARP.
  // see https://www.ietf.org/archive/id/draft-hancke-tsvwg-snap-00.html
  if (warp_enabled_) {
    conf.enable_sctp_snap = true;
  }

  auto it = map.find(EncodableValue("iceServers"));
  if (it != map.end()) {
    const EncodableList iceServersArray = GetValue<EncodableList>(it->second);
    CreateIceServers(iceServersArray, conf.ice_servers);
  }
  // iceTransportPolicy (public API)
  it = map.find(EncodableValue("iceTransportPolicy"));
  if (it != map.end() && TypeIs<std::string>(it->second)) {
    std::string v = GetValue<std::string>(it->second);
    if (v == "all")  // public
      conf.type = IceTransportsType::kAll;
    else if (v == "relay")
      conf.type = IceTransportsType::kRelay;
    else if (v == "nohost")
      conf.type = IceTransportsType::kNoHost;
    else if (v == "none")
      conf.type = IceTransportsType::kNone;
  }

  // bundlePolicy (public api)
  it = map.find(EncodableValue("bundlePolicy"));
  if (it != map.end() && TypeIs<std::string>(it->second)) {
    std::string v = GetValue<std::string>(it->second);
    if (v == "balanced")  // public
      conf.bundle_policy = kBundlePolicyBalanced;
    else if (v == "max-compat")  // public
      conf.bundle_policy = kBundlePolicyMaxCompat;
    else if (v == "max-bundle")  // public
      conf.bundle_policy = kBundlePolicyMaxBundle;
  }

  // rtcpMuxPolicy (public api)
  it = map.find(EncodableValue("rtcpMuxPolicy"));
  if (it != map.end() && TypeIs<std::string>(it->second)) {
    std::string v = GetValue<std::string>(it->second);
    if (v == "negotiate")  // public
      conf.rtcp_mux_policy = RtcpMuxPolicy::kRtcpMuxPolicyNegotiate;
    else if (v == "require")  // public
      conf.rtcp_mux_policy = RtcpMuxPolicy::kRtcpMuxPolicyRequire;
  }

  // tcpCandidatePolicy (private api, the same keys Android and Darwin read)
  it = map.find(EncodableValue("tcpCandidatePolicy"));
  if (it != map.end() && TypeIs<std::string>(it->second)) {
    std::string v = GetValue<std::string>(it->second);
    if (v == "enabled")
      conf.tcp_candidate_policy =
          TcpCandidatePolicy::kTcpCandidatePolicyEnabled;
    else if (v == "disabled")
      conf.tcp_candidate_policy =
          TcpCandidatePolicy::kTcpCandidatePolicyDisabled;
  }

  // FIXME: peerIdentity of type DOMString (public API)
  // FIXME: certificates of type sequence<RTCCertificate> (public API)
  // iceCandidatePoolSize of type unsigned short, defaulting to 0
  it = map.find(EncodableValue("iceCandidatePoolSize"));
  if (it != map.end()) {
    conf.ice_candidate_pool_size = GetValue<int>(it->second);
  }

  // sdpSemantics (public api)
  it = map.find(EncodableValue("sdpSemantics"));
  if (it != map.end() && TypeIs<std::string>(it->second)) {
    std::string v = GetValue<std::string>(it->second);
    if (v == "plan-b")  // public
      conf.sdp_semantics = SdpSemantics::kPlanB;
    else if (v == "unified-plan")  // public
      conf.sdp_semantics = SdpSemantics::kUnifiedPlan;
  } else {
    conf.sdp_semantics = SdpSemantics::kUnifiedPlan;
  }

  it = map.find(EncodableValue("enableDscp"));
  if (it != map.end() && TypeIs<bool>(it->second)) {
    conf.enable_dscp = GetValue<bool>(it->second);
  }

  // maxIPv6Networks
  it = map.find(EncodableValue("maxIPv6Networks"));
  if (it != map.end()) {
    conf.max_ipv6_networks = GetValue<int>(it->second);
  }
  return true;
}

scoped_refptr<RTCMediaTrack> FlutterWebRTCBase::MediaTracksForId(
    const std::string& id) {
  auto it = local_tracks_.find(id);
  if (it != local_tracks_.end()) {
    return (*it).second;
  }

  for (auto it2 : peerconnection_observers_) {
    auto pco = it2.second;
    auto t = pco->MediaTrackForId(id);
    if (t != nullptr) {
      return t;
    }
  }

  return nullptr;
}

void FlutterWebRTCBase::RemoveTracksForId(const std::string& id) {
  auto it = local_tracks_.find(id);
  if (it != local_tracks_.end())
    local_tracks_.erase(it);
  ReleaseTrackResources(id);
}

libwebrtc::scoped_refptr<libwebrtc::RTCRtpSender>
FlutterWebRTCBase::GetRtpSenderById(RTCPeerConnection* pc, std::string id) {
  libwebrtc::scoped_refptr<libwebrtc::RTCRtpSender> result;
  auto senders = pc->senders();
  for (scoped_refptr<RTCRtpSender> item : senders.std_vector()) {
    std::string itemId = item->id().std_string();
    if (nullptr == result.get() && 0 == id.compare(itemId)) {
      result = item;
    }
  }
  return result;
}

libwebrtc::scoped_refptr<libwebrtc::RTCRtpReceiver> ReceiverForSection(
    RTCPeerConnection* pc,
    const std::string& mid,
    const std::string& id) {
  return ReceiverForSection(*pc, mid, id);
}

libwebrtc::scoped_refptr<libwebrtc::KeyProvider> FlutterWebRTCBase::GetKeyProviderForId(
      const std::string& keyProviderId) {
  auto it = key_providers_.find(keyProviderId);
  if (it != key_providers_.end()) {
    return it->second;
  }
  return nullptr;
}

}  // namespace flutter_webrtc_plugin
