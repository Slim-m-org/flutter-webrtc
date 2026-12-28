#ifndef FLUTTER_WEBRTC_REMOTE_TRACKS_H_
#define FLUTTER_WEBRTC_REMOTE_TRACKS_H_

#include <algorithm>
#include <functional>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace flutter_webrtc_plugin {

/// The remote tracks of a peer connection, oldest first. Two can share an id,
/// see ReceiverForSection; their media sections, the mids, are their own.
/// Written on libwebrtc's signaling thread and read on the platform thread;
/// nothing runs under the lock.
template <typename Track>
class RemoteTracks {
 public:
  struct Entry {
    /// Empty on a Plan B connection, which has no sections of its own.
    std::string mid;
    std::string id;
    Track track{};
    /// Whether media still arrives in the section; only asked where ids clash.
    std::function<bool()> is_receiving;
  };

  void Add(Entry entry) {
    std::lock_guard<std::mutex> lock(mutex_);
    Drop(entry.mid, entry.id);
    entries_.push_back(std::move(entry));
  }

  /// Drops the tracks with [id] that ended and returns them. libwebrtc names
  /// only the id, so where two share it each is asked whether it receives.
  std::vector<Entry> RemoveEnded(const std::string& id) {
    auto ended = WithId(id);
    if (ended.size() > 1) {
      ended.erase(std::remove_if(ended.begin(), ended.end(),
                                 [](const Entry& entry) {
                                   return entry.is_receiving();
                                 }),
                  ended.end());
    }
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& entry : ended) {
      Drop(entry.mid, entry.id);
    }
    return ended;
  }

  /// The track of the section [mid]; where the caller does not know it, the
  /// newest with [id]. An entry without a track when there is none.
  Entry Find(const std::string& mid, const std::string& id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    Entry found;
    for (const auto& entry : entries_) {
      if (mid.empty() ? entry.id == id : entry.mid == mid) {
        found = entry;
      }
    }
    return found;
  }

  std::vector<Entry> WithId(const std::string& id) const {
    auto entries = All();
    entries.erase(std::remove_if(entries.begin(), entries.end(),
                                 [&](const Entry& entry) {
                                   return entry.id != id;
                                 }),
                  entries.end());
    return entries;
  }

  std::vector<Entry> All() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return entries_;
  }

 private:
  void Drop(const std::string& mid, const std::string& id) {
    entries_.erase(std::remove_if(entries_.begin(), entries_.end(),
                                  [&](const Entry& entry) {
                                    return entry.mid == mid &&
                                           (!mid.empty() || entry.id == id);
                                  }),
                   entries_.end());
  }

  mutable std::mutex mutex_;
  std::vector<Entry> entries_;
};

}  // namespace flutter_webrtc_plugin

#endif  // FLUTTER_WEBRTC_REMOTE_TRACKS_H_
