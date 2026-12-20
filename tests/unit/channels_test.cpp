#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "support/files.hpp"
#include "youtube/parse.hpp"

using namespace playtube;
using namespace playtube::youtube;

TEST_CASE("channels: the TV client's list of subscribed channels, with their subscribers") {
    const auto channels = parseChannelTiles(test::readFixture("youtube/tv_channels.json"));
    REQUIRE(channels.ok());
    REQUIRE(channels.value().size() == 5);
    const Channel& first = channels.value()[0];
    CHECK(first.id == "UCSJ4gkVC6NrvII8umztf0Ow");
    CHECK(first.name == "Lofi Girl");
    CHECK(first.handle == "@LofiGirl");
    CHECK(first.subscribersText == "15,8 M d'abonn\xC3\xA9s");
    CHECK(first.avatar == "https://yt3.googleusercontent.com/demo-avatar=s176-c-k-c0x00ffffff-no-rj-mo");
    CHECK(channels.value()[3].subscribersText == "87 abonn\xC3\xA9s");
    CHECK(channels.value()[4].name == "\xD9\x82\xD9\x86\xD8\xA7\xD8\xA9 5");
}

TEST_CASE("channels: a reply without channels is an empty list; what is not a reply is refused; no id, no channel") {
    CHECK(parseChannelTiles("{}").value().empty());
    CHECK_FALSE(parseChannelTiles("not json").ok());
    // a video tile, and a channel tile whose id is not a channel's
    const auto odd = parseChannelTiles(
        R"({"a":[{"tileRenderer":{"contentType":"TILE_CONTENT_TYPE_VIDEO","contentId":"dQw4w9WgXcQ"}},)"
        R"({"tileRenderer":{"contentType":"TILE_CONTENT_TYPE_CHANNEL","contentId":"../etc"}}]})");
    REQUIRE(odd.ok());
    CHECK(odd.value().empty());
}

TEST_CASE("channels: those with the newest videos of the subscriptions feed come first, the others keep their order") {
    std::vector<Channel> channels(4);
    channels[0].name = "Alpha";
    channels[1].name = "Beta";
    channels[2].name = "Gamma";
    channels[3].name = "Delta";
    std::vector<Video> feed(4);
    feed[0].channelName = "Gamma";  // the newest video
    feed[1].channelName = "Someone else";
    feed[2].channelName = "Beta";
    feed[3].channelName = "Gamma";
    orderByNewestVideo(channels, feed);
    REQUIRE(channels.size() == 4);
    CHECK(channels[0].name == "Gamma");
    CHECK(channels[1].name == "Beta");
    CHECK(channels[2].name == "Alpha");
    CHECK(channels[3].name == "Delta");
}

TEST_CASE("channels: a video is its channel's by the channel's id when both carry one (a channel renamed since)") {
    std::vector<Channel> channels(2);
    channels[0].id = "UCaaaaaaaaaaaaaaaaaaaaa1";
    channels[0].name = "Alpha";
    channels[1].id = "UCaaaaaaaaaaaaaaaaaaaaa2";
    channels[1].name = "Beta (old name)";
    std::vector<Video> feed(2);
    feed[0].channelId = "UCaaaaaaaaaaaaaaaaaaaaa2";
    feed[0].channelName = "Beta";
    feed[1].channelId = "UCaaaaaaaaaaaaaaaaaaaaa9";  // another channel of the same name
    feed[1].channelName = "Alpha";
    orderByNewestVideo(channels, feed);
    REQUIRE(channels.size() == 2);
    CHECK(channels[0].name == "Beta (old name)");
    CHECK(channels[1].name == "Alpha");
}
