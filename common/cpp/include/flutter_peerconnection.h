#ifndef FLUTTER_WEBRTC_RTC_PEER_CONNECTION_HXX
#define FLUTTER_WEBRTC_RTC_PEER_CONNECTION_HXX

#include <functional>
#include <memory>
#include <mutex>
#include <tuple>
#include <vector>

#include "flutter_common.h"
#include "flutter_webrtc_base.h"
#include "closing_gate.h"
#include "locked_map.h"
#include "pending_answer.h"
#include "remote_tracks.h"
#include "request_coalescer.h"
#include "serial_executor.h"

namespace flutter_webrtc_plugin {

class FlutterPeerConnectionObserver : public RTCPeerConnectionObserver {
 public:
  ~FlutterPeerConnectionObserver();
  FlutterPeerConnectionObserver(FlutterWebRTCBase* base,
                                scoped_refptr<RTCPeerConnection> peerconnection,
                                BinaryMessenger* messenger,
                                TaskRunner* task_runner,
                                const std::string& channel_name,
                                std::string& peerConnectionId);

  virtual void OnSignalingState(RTCSignalingState state) override;
  virtual void OnPeerConnectionState(RTCPeerConnectionState state) override;
  virtual void OnIceGatheringState(RTCIceGatheringState state) override;
  virtual void OnIceConnectionState(RTCIceConnectionState state) override;
  virtual void OnIceCandidate(
      scoped_refptr<RTCIceCandidate> candidate) override;
  virtual void OnAddStream(scoped_refptr<RTCMediaStream> stream) override;
  virtual void OnRemoveStream(scoped_refptr<RTCMediaStream> stream) override;

  virtual void OnTrack(scoped_refptr<RTCRtpTransceiver> transceiver) override;
  virtual void OnAddTrack(vector<scoped_refptr<RTCMediaStream>> streams,
                          scoped_refptr<RTCRtpReceiver> receiver) override;
  virtual void OnRemoveTrack(scoped_refptr<RTCRtpReceiver> receiver) override;
  virtual void OnDataChannel(
      scoped_refptr<RTCDataChannel> data_channel) override;
  virtual void OnRenegotiationNeeded() override;

  scoped_refptr<RTCMediaStream> MediaStreamForId(const std::string& id);

  scoped_refptr<RTCMediaTrack> MediaTrackForId(const std::string& id);

  /// Sets the volume of the section [mid], or of [track_id] without a section.
  /// False when there is no such remote audio track.
  bool SetVolume(const std::string& mid,
                 const std::string& track_id,
                 double volume);

  /// The remote track of the section [mid], or null when it has ended.
  scoped_refptr<RTCMediaTrack> TrackForSection(const std::string& mid);

  void RemoveStreamForId(const std::string& id);

  /// Ends the callbacks of the connection, which may outlive this observer.
  void StopListening();

 private:
  using RemoteTrack = RemoteTracks<scoped_refptr<RTCMediaTrack>>::Entry;
  void RememberRemoteTrack(scoped_refptr<RTCRtpTransceiver> transceiver,
                           scoped_refptr<RTCMediaTrack> track);
  void ForgetRemoteTrack(const std::string& id);
  /// The name RenderMix knows [track] by.
  std::string MixKey(const RemoteTrack& track) const;

  std::unique_ptr<EventChannelProxy> event_channel_;
  scoped_refptr<RTCPeerConnection> peerconnection_;
  // Written on libwebrtc's signaling thread, read on the platform thread.
  LockedMap<std::string, scoped_refptr<RTCMediaStream>> remote_streams_;
  // `remote_streams_` is only populated by
  // OnAddStream, which never fires under Unified Plan, so it cannot be used to
  // resolve receiver tracks. Entries are dropped in OnRemoveTrack and, at the
  // latest, when this observer is destroyed with the peer connection.
  RemoteTracks<scoped_refptr<RTCMediaTrack>> remote_tracks_;
  FlutterWebRTCBase* base_;
  std::string id_;
};

class FlutterPeerConnection {
 public:
  FlutterPeerConnection(FlutterWebRTCBase* base) : base_(base) {}
  ~FlutterPeerConnection();

  void CreateRTCPeerConnection(const EncodableMap& configuration,
                               const EncodableMap& constraints,
                               std::unique_ptr<MethodResultProxy> result);

  void RTCPeerConnectionClose(RTCPeerConnection* pc,
                              const std::string& uuid,
                              std::unique_ptr<MethodResultProxy> result);

  /// [pc] is null when the connection was closed before.
  void RTCPeerConnectionDispose(RTCPeerConnection* pc,
                                const std::string& uuid,
                                std::unique_ptr<MethodResultProxy> result);

  void CreateOffer(const EncodableMap& constraints,
                   RTCPeerConnection* pc,
                   std::unique_ptr<MethodResultProxy> result);

  void CreateAnswer(const EncodableMap& constraints,
                    RTCPeerConnection* pc,
                    std::unique_ptr<MethodResultProxy> result);

  void SetLocalDescription(RTCSessionDescription* sdp,
                           RTCPeerConnection* pc,
                           std::unique_ptr<MethodResultProxy> result);

  void SetRemoteDescription(RTCSessionDescription* sdp,
                            RTCPeerConnection* pc,
                            std::unique_ptr<MethodResultProxy> result);

  void GetLocalDescription(RTCPeerConnection* pc,
                           std::unique_ptr<MethodResultProxy> result);

  void GetRemoteDescription(RTCPeerConnection* pc,
                            std::unique_ptr<MethodResultProxy> result);

  scoped_refptr<RTCRtpTransceiverInit> mapToRtpTransceiverInit(
      const EncodableMap& transceiverInit);

  RTCRtpTransceiverDirection stringToTransceiverDirection(
      std::string direction);

  libwebrtc::scoped_refptr<libwebrtc::RTCRtpEncodingParameters> mapToEncoding(
      const EncodableMap& parameters);

  void AddTransceiver(RTCPeerConnection* pc,
                      const std::string& trackId,
                      const std::string& mediaType,
                      const EncodableMap& transceiverInit,
                      std::unique_ptr<MethodResultProxy> result);

  void GetTransceivers(RTCPeerConnection* pc,
                       std::unique_ptr<MethodResultProxy> result);

  void GetReceivers(RTCPeerConnection* pc,
                    std::unique_ptr<MethodResultProxy> result);

  void RtpSenderSetTrack(RTCPeerConnection* pc,
                         RTCMediaTrack* track,
                         std::string rtpSenderId,
                         std::unique_ptr<MethodResultProxy> result);

  void RtpSenderSetStream(RTCPeerConnection* pc,
                          std::vector<std::string> streamIds,
                          std::string rtpSenderId,
                          std::unique_ptr<MethodResultProxy> result);

  void RtpSenderReplaceTrack(RTCPeerConnection* pc,
                             RTCMediaTrack* track,
                             std::string rtpSenderId,
                             std::unique_ptr<MethodResultProxy> result);

  scoped_refptr<RTCRtpParameters> updateRtpParameters(
      EncodableMap newParameters,
      scoped_refptr<RTCRtpParameters> parameters);

  void RtpSenderSetParameters(RTCPeerConnection* pc,
                              std::string rtpSenderId,
                              const EncodableMap& parameters,
                              std::unique_ptr<MethodResultProxy> result);

  void RtpTransceiverStop(RTCPeerConnection* pc,
                          std::string transceiverId,
                          std::unique_ptr<MethodResultProxy> result);

  void RtpTransceiverGetCurrentDirection(
      RTCPeerConnection* pc,
      std::string transceiverId,
      std::unique_ptr<MethodResultProxy> result);

  void SetConfiguration(RTCPeerConnection* pc,
                        const EncodableMap& configuration,
                        std::unique_ptr<MethodResultProxy> result);

  void CaptureFrame(RTCVideoTrack* track,
                    std::string path,
                    std::unique_ptr<MethodResultProxy> result);

  scoped_refptr<RTCRtpTransceiver> getRtpTransceiverById(RTCPeerConnection* pc,
                                                         std::string id);

  void RtpTransceiverSetDirection(RTCPeerConnection* pc,
                                  std::string transceiverId,
                                  std::string direction,
                                  std::unique_ptr<MethodResultProxy> result);

  void RtpTransceiverSetCodecPreferences(
      RTCPeerConnection* pc,
      std::string transceiverId,
      const EncodableList codecs,
      std::unique_ptr<MethodResultProxy> result);

  void GetSenders(RTCPeerConnection* pc,
                  std::unique_ptr<MethodResultProxy> result);

  void AddIceCandidate(RTCIceCandidate* candidate,
                       RTCPeerConnection* pc,
                       std::unique_ptr<MethodResultProxy> result);

  void GetStats(const std::string& track_id,
                const std::string& mid,
                RTCPeerConnection* pc,
                std::unique_ptr<MethodResultProxy> result);

  void MediaStreamAddTrack(scoped_refptr<RTCMediaStream> stream,
                           scoped_refptr<RTCMediaTrack> track,
                           std::unique_ptr<MethodResultProxy> result);

  void MediaStreamRemoveTrack(scoped_refptr<RTCMediaStream> stream,
                              scoped_refptr<RTCMediaTrack> track,
                              std::unique_ptr<MethodResultProxy> result);

  void AddTrack(RTCPeerConnection* pc,
                scoped_refptr<RTCMediaTrack> track,
                std::vector<std::string> streamIds,
                std::unique_ptr<MethodResultProxy> result);

  void RemoveTrack(RTCPeerConnection* pc,
                   std::string senderId,
                   std::unique_ptr<MethodResultProxy> result);

 private:
  using Answer = PendingAnswer<MethodResultProxy>;
  std::shared_ptr<Answer> AnswerFor(
      const std::string& call,
      std::vector<std::shared_ptr<MethodResultProxy>> waiters) const;

  /// Runs [add], which publishes something on [pc] and can block for long.
  /// Where the platform thread draws the windows it runs on a worker, and is
  /// dropped when [pc] closes first.
  void RunAdding(RTCPeerConnection* pc, std::function<void()> add);

  /// Closes [pc] once no other thread is using it.
  void CloseConnection(RTCPeerConnection* pc);

  FlutterWebRTCBase* base_;
  // One per connection in `base_->peerconnections_`, on the platform thread.
  std::map<RTCPeerConnection*, std::shared_ptr<ClosingGate>> gates_;
#ifdef _WIN32
  // An answer goes straight to the engine, which is gone when WebRTC drops the
  // last collections. Shared, as this object is gone by then as well.
  const std::shared_ptr<ClosingGate> answering_ =
      std::make_shared<ClosingGate>();
#else
  // An answer goes through the task runner, which runs waiting tasks at once;
  // one that waits for the signaling thread would freeze the app under a lock.
  const std::shared_ptr<ClosingGate> answering_;
#endif

  using StatsKey = std::tuple<RTCPeerConnection*, std::string, std::string>;
  RequestCoalescer<StatsKey, std::shared_ptr<MethodResultProxy>> stats_requests_;
  // Last members, so their workers are joined before what they use goes.
  SerialExecutor adding_executor_;
  SerialExecutor stats_executor_;
};

std::string RTCMediaTypeToString(RTCMediaType type);

std::string transceiverDirectionString(RTCRtpTransceiverDirection direction);

const char* iceConnectionStateString(RTCIceConnectionState state);

const char* signalingStateString(RTCSignalingState state);

const char* peerConnectionStateString(RTCPeerConnectionState state);

const char* iceGatheringStateString(RTCIceGatheringState state);

}  // namespace flutter_webrtc_plugin

#endif  // !FLUTTER_WEBRTC_RTC_PEER_CONNECTION_HXX