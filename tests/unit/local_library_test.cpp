#include <doctest/doctest.h>

#include <fstream>
#include <string>

#include "app/local_library.hpp"
#include "support/files.hpp"
#include "support/shell_harness.hpp"
#include "youtube/feed.hpp"

using namespace playtube;
using app::LocalLibrary;

namespace {
youtube::Video video(const std::string& id, const std::string& title) {
    youtube::Video v;
    v.id = id;
    v.title = title;
    v.channelName = "A channel";
    v.channelId = "UCaaaaaaaaaaaaaaaaaaaaaa";
    v.thumbnail = "https://i.ytimg.com/vi/" + id + "/hqdefault.jpg";
    v.durationText = "12:34";
    v.durationSeconds = 754;
    return v;
}
}  // namespace

TEST_CASE("local library: channels followed and videos watched are kept across a restart") {
    test::ShellDir dir;
    const std::string path = dir.path + "/library.json";
    {
        LocalLibrary library(path);
        CHECK(library.channels().empty());
        CHECK(library.follow({"UCaaaaaaaaaaaaaaaaaaaaaa", "First \"channel\"", "https://yt3.example/a.jpg"}));
        CHECK(library.follow({"UCbbbbbbbbbbbbbbbbbbbbbb", "Second", ""}));
        CHECK(library.follow({"UCaaaaaaaaaaaaaaaaaaaaaa", "First renamed", ""}));  // again: brought up to date
        CHECK_FALSE(library.follow({"not an id!", "x", ""}));
        CHECK_FALSE(library.follow({"", "x", ""}));
        library.addWatched(video("aaaaaaaaaaa", "One"), 100);
        library.addWatched(video("bbbbbbbbbbb", "Two"), 200);
        library.addWatched(video("aaaaaaaaaaa", ""), 300);  // watched again: to the front, its title kept
        youtube::Video playlist = video("PLxxxxxxxxx", "A playlist");
        playlist.playlist = true;
        library.addWatched(playlist, 400);
        REQUIRE(library.save());
    }
    LocalLibrary again(path);
    REQUIRE(again.channels().size() == 2);
    CHECK(again.channels()[0].id == "UCbbbbbbbbbbbbbbbbbbbbbb");  // the last one followed first
    CHECK(again.channels()[1].name == "First renamed");
    CHECK(again.channels()[1].avatar == "https://yt3.example/a.jpg");
    CHECK(again.follows("UCaaaaaaaaaaaaaaaaaaaaaa"));
    REQUIRE(again.watched().size() == 2);
    CHECK(again.watched()[0].video.id == "aaaaaaaaaaa");
    CHECK(again.watched()[0].video.title == "One");
    CHECK(again.watched()[0].watched == 300);
    CHECK(again.watched()[0].video.durationSeconds == 754);
    CHECK(again.watched()[1].video.id == "bbbbbbbbbbb");
    again.forgetWatched("bbbbbbbbbbb");  // it could not be played after all
    again.forgetWatched("ccccccccccc");  // never there: nothing happens
    REQUIRE(again.watched().size() == 1);
    CHECK(again.watched()[0].video.id == "aaaaaaaaaaa");
    REQUIRE(again.save());
    CHECK(LocalLibrary(path).watched().size() == 1);
    again.unfollow("UCaaaaaaaaaaaaaaaaaaaaaa");
    again.clearWatched();
    REQUIRE(again.save());
    LocalLibrary last(path);
    CHECK(last.channels().size() == 1);
    CHECK(last.watched().empty());
}

TEST_CASE("local library: the lists are bounded, a damaged or hostile file gives what is sound in it") {
    LocalLibrary memory;  // no file
    for (int i = 0; i < 320; ++i) {
        char id[16];
        std::snprintf(id, sizeof(id), "v%010d", i);
        memory.addWatched(video(id, "t"), i);
    }
    CHECK(memory.watched().size() == LocalLibrary::kMaxWatched);
    CHECK(memory.watched().front().video.id == "v0000000319");
    for (int i = 0; i < 210; ++i) {
        char id[32];
        std::snprintf(id, sizeof(id), "UC%022d", i);
        memory.follow({id, "c", ""});
    }
    CHECK(memory.channels().size() == LocalLibrary::kMaxChannels);
    CHECK(memory.save());  // nothing to write to

    test::ShellDir dir;
    const std::string path = dir.path + "/library.json";
    {
        std::ofstream out(path);
        out << R"({"channels":[{"id":"UCok","name":"ok","avatar":"http://not-https/x.jpg"},{"id":"../../etc","name":"x"},
                  {"id":"UCok","name":"twice"},7,null],
                  "watched":[{"id":"good0000000","title":"t","thumbnail":"file:///etc/passwd","seconds":-5},
                  {"id":"bad id"},{"title":"no id"},"x"]})";
    }
    LocalLibrary library(path);
    REQUIRE(library.channels().size() == 1);
    CHECK(library.channels()[0].avatar.empty());
    REQUIRE(library.watched().size() == 1);
    CHECK(library.watched()[0].video.thumbnail.empty());
    CHECK(library.watched()[0].video.durationSeconds == 0);
    {
        std::ofstream out(path);
        out << "{ not json";
    }
    CHECK(LocalLibrary(path).channels().empty());
}

TEST_CASE("channel feed: the latest videos with when they were published; what is not a feed is refused") {
    const auto videos = youtube::parseChannelFeed(test::readFixture("youtube/channel_feed.xml"));
    REQUIRE(videos.ok());
    REQUIRE(videos.value().size() == 3);
    const youtube::FeedVideo& first = videos.value()[0];
    CHECK(first.video.id == "suoo5_h3KWU");
    CHECK(first.video.title.rfind("christmas lofi", 0) == 0);
    CHECK(first.video.channelName == "Lofi Girl");
    CHECK(first.video.channelId == "UCSJ4gkVC6NrvII8umztf0Ow");
    CHECK(first.video.thumbnail == "https://i.ytimg.com/vi/suoo5_h3KWU/hqdefault.jpg");
    CHECK(first.published == 1796144407);  // 2026-12-01T17:00:07Z
    CHECK(videos.value()[1].published < first.published);

    CHECK_FALSE(youtube::parseChannelFeed("<html>Not found</html>").ok());
    CHECK_FALSE(youtube::parseChannelFeed("").ok());
    const auto odd = youtube::parseChannelFeed(
        "<feed><entry><yt:videoId>abc&lt;def</yt:videoId></entry>"
        "<entry><yt:videoId>goodid00001</yt:videoId><title>A &amp; B &#233;&#x1F384; &unknown; &lt;b&gt;</title>"
        "<published>nonsense</published></entry><entry><yt:videoId>cutshort00</yt:videoId>");
    REQUIRE(odd.ok());
    REQUIRE(odd.value().size() == 1);
    CHECK(odd.value()[0].video.title == "A & B \xC3\xA9\xF0\x9F\x8E\x84 &unknown; <b>");
    CHECK(odd.value()[0].published == 0);
    CHECK(odd.value()[0].video.channelId.empty());
}

TEST_CASE("channel feed: dates") {
    CHECK(youtube::parseFeedTime("1970-01-01T00:00:00Z") == 0);
    CHECK(youtube::parseFeedTime("2000-03-01T00:00:00+00:00") == 951868800);
    CHECK(youtube::parseFeedTime("2026-12-01T17:00:07+00:00") == 1796144407);
    CHECK(youtube::parseFeedTime("2026-12-01T19:00:07+02:00") == 1796144407);
    CHECK(youtube::parseFeedTime("2026-12-01T12:00:07-05:00") == 1796144407);
    CHECK(youtube::parseFeedTime("2026-13-01T00:00:00Z") == 0);
    CHECK(youtube::parseFeedTime("2026-12-01 17:00:07Z") == 0);
    CHECK(youtube::parseFeedTime("2026-12-01T17:00:07") == 0);
    CHECK(youtube::parseFeedTime("") == 0);
}

TEST_CASE("a title cut at the limit or that is not UTF-8 never keeps the library from being saved") {
    // 100 three-byte characters: exactly the 300-byte limit, then one more
    std::string cjk;
    for (int i = 0; i < 101; ++i) {
        cjk += "\xE6\x97\xA5";
    }
    const auto feed = youtube::parseChannelFeed("<feed><entry><yt:videoId>cjk00000001</yt:videoId><title>" + cjk +
                                                "</title></entry><entry><yt:videoId>bad00000001</yt:videoId><title>ok \xE6\x97 \xFF end</title></entry></feed>");
    REQUIRE(feed.ok());
    REQUIRE(feed.value().size() == 2);
    CHECK(feed.value()[0].video.title.size() == 300);
    CHECK(feed.value()[0].video.title == cjk.substr(0, 300));
    test::ShellDir dir;
    const std::string path = dir.path + "/library.json";
    {
        LocalLibrary library(path);
        library.follow({"UCaaaaaaaaaaaaaaaaaaaaaa", "kept", ""});
        REQUIRE(library.save());
        library.addWatched(feed.value()[0].video, 1);
        library.addWatched(feed.value()[1].video, 2);
        youtube::Video raw = video("raw00000001", "caf\xE9 \xC3");  // Latin-1 and a cut sequence, straight in
        library.addWatched(raw, 3);
        REQUIRE(library.save());
    }
    LocalLibrary again(path);
    CHECK(again.channels().size() == 1);
    REQUIRE(again.watched().size() == 3);
    CHECK(again.watched()[2].video.title == cjk.substr(0, 300));
}
