#include <glib.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "check.h"
#include "fake_engine.h"
#include "flutter_video_renderer.h"
#include "task_runner.h"
#include "texture_registrar_impl.h"

namespace flutter_webrtc_plugin {

namespace {
std::map<std::string, scoped_refptr<RTCMediaStream>>& Streams() {
  static std::map<std::string, scoped_refptr<RTCMediaStream>> streams;
  return streams;
}
}  // namespace

// The base class without WebRTC: only the stream lookup the renderer asks for.
FlutterWebRTCBase::FlutterWebRTCBase(BinaryMessenger* messenger,
                                     TextureRegistrar* textures,
                                     TaskRunner* task_runner)
    : messenger_(messenger), task_runner_(task_runner), textures_(textures) {}
FlutterWebRTCBase::~FlutterWebRTCBase() = default;
bool FlutterWebRTCBase::EnsureWebRTCInitialized(bool, bool) {
  return true;
}
scoped_refptr<RTCMediaTrack> FlutterWebRTCBase::MediaTrackForId(
    const std::string&) {
  return nullptr;
}
scoped_refptr<RTCMediaStream> FlutterWebRTCBase::MediaStreamForId(
    const std::string& id,
    std::string) {
  return Streams()[id];
}

}  // namespace flutter_webrtc_plugin

namespace {

using namespace flutter_webrtc_plugin;
using std::chrono::milliseconds;

constexpr int kSide = 64;
constexpr uint8_t kPixel = 0x5a;

// Stops a thread at a point of its work until the test lets it go on.
class Gate {
 public:
  void Pass() {
    std::unique_lock<std::mutex> lock(mutex_);
    reached_ = true;
    changed_.notify_all();
    changed_.wait(lock, [this] { return open_; });
  }
  void WaitReached() {
    std::unique_lock<std::mutex> lock(mutex_);
    changed_.wait(lock, [this] { return reached_; });
  }
  void Open() {
    std::lock_guard<std::mutex> lock(mutex_);
    open_ = true;
    changed_.notify_all();
  }

 private:
  std::mutex mutex_;
  std::condition_variable changed_;
  bool reached_ = false;
  bool open_ = false;
};

// Counts its own release, which is the renderer's: the renderer keeps its last frame.
class FakeFrame : public RTCVideoFrame {
 public:
  FakeFrame(std::atomic<int>* released, Gate* halfway)
      : released_(released), halfway_(halfway) {}
  ~FakeFrame() override { ++*released_; }
  int width() const override { return kSide; }
  int height() const override { return kSide; }
  VideoRotation rotation() override { return kVideoRotation_0; }
  int ConvertToARGB(Type, uint8_t* out, int, int width, int height) override {
    const size_t half = size_t(width) * height * 2;
    std::memset(out, kPixel, half);
    if (halfway_) halfway_->Pass();
    std::memset(out + half, kPixel, half);
    return 0;
  }

 private:
  std::atomic<int>* released_;
  Gate* halfway_;
};

// Hands a frame to its renderers under a lock, as libwebrtc's broadcaster does.
class FakeTrack : public RTCVideoTrack {
 public:
  using Sink = RTCVideoRenderer<scoped_refptr<RTCVideoFrame>>;
  const string id() const override { return string("track"); }
  void AddRenderer(Sink* sink) override {
    std::lock_guard<std::mutex> lock(mutex_);
    sinks_.push_back(sink);
  }
  void RemoveRenderer(Sink* sink) override {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto it = sinks_.begin(); it != sinks_.end(); ++it) {
      if (*it == sink) {
        sinks_.erase(it);
        return;
      }
    }
  }
  void Deliver(scoped_refptr<RTCVideoFrame> frame) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto* sink : sinks_) sink->OnFrame(frame);
  }

 private:
  std::mutex mutex_;
  std::vector<Sink*> sinks_;
};

class FakeStream : public RTCMediaStream {
 public:
  explicit FakeStream(RTCVideoTrack* track) : track_(track) {}
  libwebrtc::vector<scoped_refptr<RTCVideoTrack>> video_tracks() override {
    return std::vector<scoped_refptr<RTCVideoTrack>>{track_};
  }

 private:
  scoped_refptr<RTCVideoTrack> track_;
};

class FakeMessenger : public flutter::BinaryMessenger {
 public:
  void Send(const std::string&,
            const uint8_t*,
            size_t,
            flutter::BinaryReply) const override {}
  void SetMessageHandler(const std::string& channel,
                         flutter::BinaryMessageHandler handler) override {
    if (handler) {
      handlers_[channel] = std::move(handler);
    } else {
      handlers_.erase(channel);
    }
  }
  size_t handlers() const { return handlers_.size(); }

 private:
  std::map<std::string, flutter::BinaryMessageHandler> handlers_;
};

class InlineTaskRunner : public TaskRunner {
 public:
  void EnqueueTask(TaskClosure task) override { task(); }
};

struct Reply {
  EncodableValue value;
  bool failed = false;
};

class FakeResult : public MethodResultProxy {
 public:
  explicit FakeResult(Reply* reply) : reply_(reply) {}
  void Success() override {}
  void Success(const EncodableValue& value) override { reply_->value = value; }
  void Error(const std::string&,
             const std::string&,
             const EncodableValue&) override {
    reply_->failed = true;
  }
  void Error(const std::string&, const std::string&) override {
    reply_->failed = true;
  }
  void NotImplemented() override { reply_->failed = true; }

 private:
  Reply* reply_;
};

// Runs the platform thread's main loop until `done` or the time is up.
template <typename Done>
bool PumpUntil(Done done, milliseconds limit = milliseconds(10000)) {
  const auto end = std::chrono::steady_clock::now() + limit;
  while (!done()) {
    if (std::chrono::steady_clock::now() >= end) return false;
    if (!g_main_context_iteration(nullptr, FALSE)) {
      std::this_thread::sleep_for(milliseconds(1));
    }
  }
  return true;
}

void Pump(milliseconds time) {
  PumpUntil([] { return false; }, time);
}

// The plugin's renderers as the app drives them, over the fake engine.
struct Plugin {
  explicit Plugin(unsigned release_delay_ms)
      : textures(std::make_unique<flutter::TextureRegistrarImpl>(
            engine.registrar(),
            release_delay_ms)),
        base(std::make_unique<FlutterWebRTCBase>(messenger.get(),
                                                 textures.get(),
                                                 &tasks)),
        renderers(std::make_unique<FlutterVideoRendererManager>(base.get())) {}
  ~Plugin() { Streams().clear(); }

  // Opens a renderer showing the shared track.
  int64_t Open() {
    Reply reply;
    renderers->CreateVideoRendererTexture(std::make_unique<FakeResult>(&reply));
    const int64_t id =
        std::get<EncodableMap>(reply.value)[EncodableValue("textureId")]
            .LongValue();
    CHECK(Show(id) == SetSrcObjectStatus::kOk);
    return id;
  }
  SetSrcObjectStatus Show(int64_t id) {
    Streams()["stream"] = stream;
    return renderers->VideoRendererSetSrcObject(id, "stream", "", "");
  }
  void Deliver(Gate* halfway = nullptr) {
    track->Deliver(new RefCountedObject<FakeFrame>(&released, halfway));
  }
  // False when the plugin answered with an error.
  bool Close(int64_t id) {
    Reply reply;
    renderers->VideoRendererDispose(id, std::make_unique<FakeResult>(&reply));
    return !reply.failed;
  }

  FakeEngine engine;
  std::unique_ptr<FakeMessenger> messenger = std::make_unique<FakeMessenger>();
  InlineTaskRunner tasks;
  std::atomic<int> released{0};
  scoped_refptr<FakeTrack> track = new RefCountedObject<FakeTrack>();
  scoped_refptr<RTCMediaStream> stream =
      new RefCountedObject<FakeStream>(track);
  std::unique_ptr<flutter::TextureRegistrarImpl> textures;
  std::unique_ptr<FlutterWebRTCBase> base;
  std::unique_ptr<FlutterVideoRendererManager> renderers;
};

std::future<std::vector<uint8_t>> PaintOnRasterThread(Plugin& plugin,
                                                      int64_t id) {
  return std::async(std::launch::async, [&plugin, id] {
    return plugin.engine.Paint(id, kSide, kSide);
  });
}

bool IsWholePicture(const std::vector<uint8_t>& pixels) {
  return pixels == std::vector<uint8_t>(kSide * kSide * 4, kPixel);
}

constexpr unsigned kShortDelayMs = 30;
// Leaves a slow machine room between a check and the release after it.
constexpr unsigned kLongDelayMs = 1000;

// A conversion that outlasts the delay still keeps the renderer it writes to.
TEST(VideoRenderer_ClosedWhileTheRasterThreadConverts) {
  Plugin plugin(kShortDelayMs);
  Gate halfway;
  const int64_t id = plugin.Open();
  plugin.Deliver(&halfway);
  auto paint = PaintOnRasterThread(plugin, id);
  halfway.WaitReached();

  CHECK(plugin.Close(id));
  Pump(milliseconds(kShortDelayMs * 5));
  CHECK(plugin.released == 0);

  halfway.Open();
  CHECK(IsWholePicture(paint.get()));
  CHECK(PumpUntil([&] { return plugin.released == 1; }));
}

// The engine uploads the returned buffer after the plugin's callback is over.
TEST(VideoRenderer_ClosedWhileTheRasterThreadUploads) {
  Plugin plugin(kLongDelayMs);
  Gate copied;
  plugin.engine.on_copied = [&] { copied.Pass(); };
  const int64_t id = plugin.Open();
  plugin.Deliver();
  auto paint = PaintOnRasterThread(plugin, id);
  copied.WaitReached();

  CHECK(plugin.Close(id));
  Pump(milliseconds(kLongDelayMs / 5));
  CHECK(plugin.released == 0);
  copied.Open();
  CHECK(IsWholePicture(paint.get()));
  CHECK(PumpUntil([&] { return plugin.released == 1; }));
}

// The engine holds no reference between its lookup and the plugin's callback.
TEST(VideoRenderer_ClosedAfterTheRasterThreadLooksTheTextureUp) {
  Plugin plugin(kLongDelayMs);
  Gate looked_up;
  plugin.engine.on_looked_up = [&] { looked_up.Pass(); };
  const int64_t id = plugin.Open();
  plugin.Deliver();
  auto paint = PaintOnRasterThread(plugin, id);
  looked_up.WaitReached();

  CHECK(plugin.Close(id));
  Pump(milliseconds(kLongDelayMs / 5));
  CHECK(plugin.released == 0);
  looked_up.Open();
  CHECK(IsWholePicture(paint.get()));
  CHECK(PumpUntil([&] { return plugin.released == 1; }));
}

// A copy that starts and ends after the close still gets a whole delay for its
// upload, so the release comes later than one delay after the close.
TEST(VideoRenderer_CopiedAfterTheCloseAndStillUploading) {
  Plugin plugin(kLongDelayMs);
  Gate looked_up;
  Gate copied;
  plugin.engine.on_looked_up = [&] { looked_up.Pass(); };
  plugin.engine.on_copied = [&] { copied.Pass(); };
  const int64_t id = plugin.Open();
  plugin.Deliver();
  auto paint = PaintOnRasterThread(plugin, id);
  looked_up.WaitReached();

  CHECK(plugin.Close(id));
  looked_up.Open();
  copied.WaitReached();
  Pump(milliseconds(kLongDelayMs + kLongDelayMs / 5));
  CHECK(plugin.released == 0);

  copied.Open();
  CHECK(IsWholePicture(paint.get()));
  CHECK(PumpUntil([&] { return plugin.released == 1; }));
}

// Closing takes effect at once, and only the memory waits, for a bounded time.
TEST(VideoRenderer_ClosedRenderersAreAllReleased) {
  constexpr int kCount = 20;
  Plugin plugin(kShortDelayMs);
  std::vector<int64_t> ids;
  for (int i = 0; i < kCount; ++i) {
    ids.push_back(plugin.Open());
    plugin.Deliver();
  }
  const int already = plugin.released;
  for (int64_t id : ids) {
    CHECK(plugin.Close(id));
    CHECK(plugin.Show(id) == SetSrcObjectStatus::kUnknownTexture);
    CHECK(!plugin.Close(id));
  }
  CHECK(plugin.engine.registered() == 0);
  CHECK(plugin.messenger->handlers() == 0);
  // The renderers all hold the last frame, so it goes with the last of them.
  CHECK(PumpUntil([&] { return plugin.released == already + 1; }));
}

// Opens and closes renderers that were all drawn, until their memory is gone.
void OpenPaintAndClose(Plugin& plugin, int count) {
  std::vector<int64_t> ids;
  for (int i = 0; i < count; ++i) ids.push_back(plugin.Open());
  plugin.Deliver();
  for (int64_t id : ids) {
    CHECK(IsWholePicture(PaintOnRasterThread(plugin, id).get()));
  }
  const int before = plugin.released;
  for (int64_t id : ids) CHECK(plugin.Close(id));
  // They share the last frame, so it goes with the last of them.
  CHECK(PumpUntil([&] { return plugin.released == before + 1; }));
}

// Only the engine's own GL context can delete the texture a paint made.
TEST(VideoRenderer_ClosedTexturesGoWithTheNextPaint) {
  constexpr int kCount = 20;
  Plugin plugin(kShortDelayMs);
  OpenPaintAndClose(plugin, kCount);
  const int64_t next = plugin.Open();
  plugin.Deliver();
  CHECK(IsWholePicture(PaintOnRasterThread(plugin, next).get()));
  CHECK(plugin.engine.gl_textures() == 1);
}

// Each engine has its own context, where the other's names mean nothing.
TEST(VideoRenderer_ClosedTexturesWaitForTheirOwnEngine) {
  Plugin plugin(kShortDelayMs);
  Plugin other(kShortDelayMs);
  OpenPaintAndClose(plugin, 1);
  CHECK(plugin.engine.gl_textures() == 1);

  const int64_t theirs = other.Open();
  other.Deliver();
  CHECK(IsWholePicture(PaintOnRasterThread(other, theirs).get()));
  CHECK(other.engine.gl_textures() == 1);
  CHECK(plugin.engine.gl_textures() == 1);

  const int64_t mine = plugin.Open();
  plugin.Deliver();
  CHECK(IsWholePicture(PaintOnRasterThread(plugin, mine).get()));
  CHECK(plugin.engine.gl_textures() == 1);
}

// A view that never drew has no GL texture, and its object still goes.
TEST(VideoRenderer_ClosedBeforeItsFirstPaintGoesWithTheNextPaint) {
  Plugin plugin(kShortDelayMs);
  const int64_t id = plugin.Open();
  plugin.Deliver();
  auto* texture = reinterpret_cast<gpointer>(id);
  g_object_add_weak_pointer(G_OBJECT(texture), &texture);
  CHECK(plugin.Close(id));
  CHECK(PumpUntil([&] { return plugin.released == 1; }));

  const int64_t next = plugin.Open();
  plugin.Deliver();
  CHECK(IsWholePicture(PaintOnRasterThread(plugin, next).get()));
  CHECK(texture == nullptr);
}

// However long the raster thread stalls after its lookup, the texture it holds
// is still there and no longer reaches the freed renderer.
TEST(VideoRenderer_CopiedAfterTheRendererIsReleased) {
  Plugin plugin(kShortDelayMs);
  Gate looked_up;
  plugin.engine.on_looked_up = [&] { looked_up.Pass(); };
  const int64_t id = plugin.Open();
  plugin.Deliver();
  auto paint = PaintOnRasterThread(plugin, id);
  looked_up.WaitReached();

  CHECK(plugin.Close(id));
  CHECK(PumpUntil([&] { return plugin.released == 1; }));
  looked_up.Open();
  CHECK(paint.get().empty());

  const int64_t next = plugin.Open();
  plugin.Deliver();
  CHECK(IsWholePicture(PaintOnRasterThread(plugin, next).get()));
  CHECK(plugin.engine.gl_textures() == 1);
}

// Shutdown can take the registrar and the messenger before a held renderer goes.
TEST(VideoRenderer_ReleasedAfterThePluginIsGone) {
  Plugin plugin(kShortDelayMs);
  const int64_t id = plugin.Open();
  plugin.Deliver();
  CHECK(plugin.Close(id));
  plugin.renderers.reset();
  plugin.base.reset();
  plugin.messenger.reset();
  plugin.textures.reset();
  CHECK(plugin.released == 0);
  CHECK(PumpUntil([&] { return plugin.released == 1; }));
}

// A stream still being watched reports its frames from the decoder's thread
// while the platform thread opens and closes other renderers.
TEST(VideoRenderer_OthersOpenAndCloseWhileFramesArrive) {
  Plugin plugin(kShortDelayMs);
  const int64_t watched = plugin.Open();
  FlutterDesktopPixelBuffer pixels{};
  flutter::TextureVariant texture(flutter::PixelBufferTexture(
      [&pixels](size_t, size_t) { return &pixels; }));
  std::atomic<bool> stop{false};
  std::atomic<int> missed{0};
  std::atomic<int> marks{0};
  std::thread decoder([&] {
    while (!stop) {
      if (!plugin.textures->MarkTextureFrameAvailable(watched)) ++missed;
      ++marks;
    }
  });
  CHECK(PumpUntil([&] { return marks > 0; }));
  int released = 0;
  // Many at once, so the decoder's lookup walks past textures that come and go.
  constexpr int kRounds = 20;
  constexpr int kPerRound = 64;
  for (int round = 0; round < kRounds; ++round) {
    std::vector<int64_t> ids;
    for (int i = 0; i < kPerRound; ++i) {
      ids.push_back(plugin.textures->RegisterTexture(&texture));
    }
    for (int64_t id : ids) {
      plugin.textures->UnregisterTexture(id, [&released] { ++released; });
    }
  }
  stop = true;
  decoder.join();
  CHECK(missed == 0);
  CHECK(PumpUntil([&] { return released == kRounds * kPerRound; }));
}

// What a copy callback writes to, freed when its texture is released.
struct Drawn {
  uint64_t copies = 0;
  uint64_t pixels = 0;
};

// A copy may start at any moment around the release, which has to wait for it
// or turn it away.
TEST(TextureRegistrar_CopiesRacingTheReleaseKeepOffFreedMemory) {
  // The moments that matter are a few instructions wide, hence so many rounds.
  constexpr int kRounds = 20000;
  FakeEngine engine;
  flutter::TextureRegistrarImpl textures(engine.registrar(), 0);
  std::atomic<FlPixelBufferTexture*> current{nullptr};
  std::atomic<bool> stop{false};
  std::thread raster([&] {
    std::minstd_rand random(1);
    while (!stop) {
      if (FlPixelBufferTexture* texture = current) {
        const uint8_t* buffer = nullptr;
        uint32_t width = kSide;
        uint32_t height = kSide;
        FL_PIXEL_BUFFER_TEXTURE_GET_CLASS(texture)->copy_pixels(
            texture, &buffer, &width, &height, nullptr);
      }
      for (auto spins = random() % 3000; spins > 0; --spins) {
        std::atomic_signal_fence(std::memory_order_seq_cst);
      }
    }
  });

  // Keeps every texture callable after the registrar is through with it.
  std::vector<gpointer> kept;
  int released = 0;
  for (int round = 0; round < kRounds; ++round) {
    auto* drawn = new Drawn;
    auto* variant = new flutter::TextureVariant(flutter::PixelBufferTexture(
        [drawn](size_t width,
                size_t height) -> const FlutterDesktopPixelBuffer* {
          ++drawn->copies;
          drawn->pixels += width * height;
          return nullptr;
        }));
    const int64_t id = textures.RegisterTexture(variant);
    kept.push_back(g_object_ref(reinterpret_cast<gpointer>(id)));
    current = static_cast<FlPixelBufferTexture*>(kept.back());
    textures.UnregisterTexture(id, [&released, drawn, variant] {
      delete drawn;
      delete variant;
      ++released;
    });
    if (!PumpUntil([&] { return released == round + 1; })) break;
  }
  stop = true;
  raster.join();
  CHECK(released == kRounds);
  for (gpointer texture : kept) g_object_unref(texture);
}

void CountFinalized(gpointer count, GObject*) {
  ++*static_cast<std::atomic<int>*>(count);
}

// The raster thread keeps drawing a watched view, and so releasing closed
// textures, while the platform thread retires more of them.
TEST(VideoRenderer_OthersAreFreedBesideAWatchedView) {
  constexpr int kRounds = 60;
  constexpr int kPerRound = 8;
  std::atomic<int> finalized{0};
  Plugin plugin(1);
  const int64_t watched = plugin.Open();
  plugin.Deliver();

  std::mutex mutex;
  std::vector<int64_t> opened;
  std::atomic<int> painted{0};
  std::atomic<int> broken{0};
  std::atomic<bool> stop{false};
  std::thread raster([&] {
    const auto paint = [&](int64_t id) {
      if (!IsWholePicture(plugin.engine.Paint(id, kSide, kSide))) ++broken;
    };
    while (!stop) {
      std::vector<int64_t> ids;
      {
        std::lock_guard<std::mutex> lock(mutex);
        ids.swap(opened);
      }
      for (int64_t id : ids) {
        paint(id);
        ++painted;
      }
      paint(watched);
    }
  });

  for (int round = 0; round < kRounds; ++round) {
    std::vector<int64_t> ids;
    for (int i = 0; i < kPerRound; ++i) {
      ids.push_back(plugin.Open());
      g_object_weak_ref(G_OBJECT(reinterpret_cast<gpointer>(ids.back())),
                        CountFinalized, &finalized);
    }
    plugin.Deliver();
    {
      std::lock_guard<std::mutex> lock(mutex);
      opened = ids;
    }
    if (!PumpUntil([&] { return painted == (round + 1) * kPerRound; })) break;
    for (int64_t id : ids) CHECK(plugin.Close(id));
  }
  CHECK(PumpUntil([&] { return finalized == kRounds * kPerRound; }));
  stop = true;
  raster.join();
  CHECK(broken == 0);
  CHECK(plugin.engine.gl_textures() == 1);
}

}  // namespace
