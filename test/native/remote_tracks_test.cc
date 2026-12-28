#include <memory>
#include <string>
#include <vector>

#include "check.h"
#include "remote_tracks.h"

namespace {

using Tracks = flutter_webrtc_plugin::RemoteTracks<std::shared_ptr<int>>;

std::shared_ptr<int> Person(int number) {
  return std::make_shared<int>(number);
}

std::vector<std::string> NotAsked() {
  CHECK(false);
  return {};
}

}  // namespace

TEST(RemoteTracks_ASectionTellsTwoWithOneIdApart) {
  Tracks tracks;
  tracks.Add({"0", "ann", Person(1)});
  tracks.Add({"1", "ann", Person(2)});
  CHECK(*tracks.Find("0", "ann").track == 1);
  CHECK(*tracks.Find("1", "ann").track == 2);
  CHECK(*tracks.Find("", "ann").track == 2);
  CHECK(!tracks.Find("2", "ann").track);
  CHECK(!tracks.Find("", "ben").track);
}

TEST(RemoteTracks_OnlyTheEndedOneOfTwoWithOneIdGoes) {
  Tracks tracks;
  tracks.Add({"0", "ann", Person(1)});
  tracks.Add({"1", "ann", Person(2)});
  const auto ended = tracks.RemoveEnded(
      "ann", [] { return std::vector<std::string>{"0", "7"}; });
  CHECK(ended.size() == 1 && ended[0].mid == "1");
  CHECK(!tracks.Find("1", "ann").track);
  CHECK(*tracks.Find("0", "ann").track == 1);
  CHECK(tracks.RemoveEnded("ann", NotAsked).size() == 1);
  CHECK(tracks.All().empty());
}

TEST(RemoteTracks_ASectionHoldsOneTrack) {
  Tracks tracks;
  tracks.Add({"0", "ann", Person(1)});
  tracks.Add({"0", "ann", Person(2)});
  CHECK(tracks.All().size() == 1);
  CHECK(*tracks.Find("0", "ann").track == 2);
}

TEST(RemoteTracks_WithoutSectionsTheIdDecides) {
  Tracks tracks;
  tracks.Add({"", "ann", Person(1)});
  tracks.Add({"", "ben", Person(2)});
  tracks.Add({"", "ann", Person(3)});
  CHECK(tracks.All().size() == 2);
  CHECK(*tracks.Find("", "ann").track == 3);
  CHECK(tracks.RemoveEnded("ann", NotAsked).size() == 1);
  CHECK(*tracks.Find("", "ben").track == 2);
}
