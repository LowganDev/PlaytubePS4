#include <doctest/doctest.h>

#include <stdlib.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "app/news.hpp"
#include "support/files.hpp"

using namespace playtube;

namespace {

struct Dir {
    std::string path;
    Dir() {
        char tmpl[] = "/tmp/playtube-news-XXXXXX";
        REQUIRE(mkdtemp(tmpl) != nullptr);
        path = tmpl;
    }
    ~Dir() { std::filesystem::remove_all(path); }
};

youtube::Video video(const std::string& id, const std::string& channelId, const std::string& channelName) {
    youtube::Video v;
    v.id = id;
    v.channelId = channelId;
    v.channelName = channelName;
    return v;
}

const std::vector<youtube::Video> kFirst{video("aaaaaaaaaaa", "UC1", "Lofi Girl"), video("bbbbbbbbbbb", "UC2", "Chaîne 2")};
const std::vector<youtube::Video> kLater{video("ccccccccccc", "UC2", "Chaîne 2"), video("aaaaaaaaaaa", "UC1", "Lofi Girl"),
                                         video("bbbbbbbbbbb", "UC2", "Chaîne 2")};

}  // namespace

TEST_CASE("news: nothing is new at the first run; a later video is, until the Subscriptions tab is visited") {
    Dir dir;
    app::NewsTracker news(dir.path + "/news.json");
    const unsigned start = news.generation();
    news.noteFeed(kFirst);  // first run: what is there is seen
    CHECK_FALSE(news.subscriptionsHaveNew());
    CHECK_FALSE(news.channelHasNew("UC2", "Chaîne 2"));
    news.noteFeed(kLater);
    CHECK(news.subscriptionsHaveNew());
    CHECK(news.channelHasNew("UC2", "Chaîne 2"));
    CHECK_FALSE(news.channelHasNew("UC1", "Lofi Girl"));
    CHECK(news.generation() != start);
    const std::set<std::string> fresh = news.visitSubscriptions();
    CHECK(fresh == std::set<std::string>{"ccccccccccc"});
    CHECK_FALSE(news.subscriptionsHaveNew());
    CHECK(news.visitSubscriptions().empty());
}

TEST_CASE("news: what was seen is kept across a restart, 500 videos at most; a damaged file is no news") {
    Dir dir;
    {
        app::NewsTracker news(dir.path + "/news.json");
        news.noteFeed(kFirst);
    }
    {
        app::NewsTracker news(dir.path + "/news.json");  // not a first run any more
        news.noteFeed(kLater);
        CHECK(news.subscriptionsHaveNew());
        news.visitSubscriptions();
    }
    {
        app::NewsTracker news(dir.path + "/news.json");
        news.noteFeed(kLater);
        CHECK_FALSE(news.subscriptionsHaveNew());
        std::vector<youtube::Video> many;
        for (int i = 0; i < 600; ++i) {
            char id[16];
            std::snprintf(id, sizeof id, "v%010d", i);
            many.push_back(video(id, "UC1", "Lofi Girl"));
        }
        news.noteFeed(many);
        news.visitSubscriptions();
    }
    const std::string text = test::readFile(dir.path + "/news.json");
    std::size_t ids = 0;
    for (std::size_t at = text.find("\"v0"); at != std::string::npos; at = text.find("\"v0", at + 1)) {
        ++ids;
    }
    CHECK(ids == 500);
    std::ofstream(dir.path + "/news.json", std::ios::trunc) << "{\"version\":1,\"seen\":[1,2,";
    app::NewsTracker damaged(dir.path + "/news.json");
    damaged.noteFeed(kLater);
    CHECK_FALSE(damaged.subscriptionsHaveNew());  // read as a first run
}

TEST_CASE("news: a video opened counts as seen and as opened, and is saved") {
    Dir dir;
    std::ofstream(dir.path + "/news.json") << "{\"version\":1,\"seen\":[]}";
    const std::vector<youtube::Video> feed{video("aaaaaaaaaaa", "UC1", "One"), video("bbbbbbbbbbb", "UC2", "Two")};
    {
        app::NewsTracker news(dir.path + "/news.json");
        news.noteFeed(feed);
        CHECK(news.subscriptionsHaveNew());
        const unsigned before = news.generation();
        news.opened("aaaaaaaaaaa");
        CHECK(news.generation() != before);
        CHECK(news.wasOpened("aaaaaaaaaaa"));
        CHECK_FALSE(news.wasOpened("bbbbbbbbbbb"));
    }
    app::NewsTracker again(dir.path + "/news.json");
    again.noteFeed(feed);
    CHECK_FALSE(again.wasOpened("aaaaaaaaaaa"));  // not saved
    CHECK(again.visitSubscriptions() == std::set<std::string>{"bbbbbbbbbbb"});
}

TEST_CASE("news: a channel's videos are new for it until the channel is opened") {
    Dir dir;
    std::ofstream(dir.path + "/news.json") << "{\"version\":1,\"seen\":[],\"channelSeen\":[]}";
    app::NewsTracker news(dir.path + "/news.json");
    news.noteFeed({video("aaaaaaaaaaa", "C1", "One"), video("bbbbbbbbbbb", "C2", "Two")});
    CHECK(news.channelHasNew("C1", "One"));
    const unsigned before = news.generation();
    news.channelOpened("C1", "One");
    CHECK(news.generation() != before);
    CHECK_FALSE(news.channelHasNew("C1", "One"));
    CHECK(news.channelHasNew("C2", "Two"));
    news.channelOpened("", "Two");
    CHECK_FALSE(news.channelHasNew("C2", "Two"));
    app::NewsTracker again(dir.path + "/news.json");  // saved
    again.noteFeed({video("aaaaaaaaaaa", "C1", "One"), video("bbbbbbbbbbb", "C2", "Two")});
    CHECK_FALSE(again.channelHasNew("C1", "One"));
    CHECK_FALSE(again.channelHasNew("C2", "Two"));
}

TEST_CASE("news: visiting the Subscriptions tab leaves the channels' news as they are") {
    Dir dir;
    std::ofstream(dir.path + "/news.json") << "{\"version\":1,\"seen\":[],\"channelSeen\":[]}";
    app::NewsTracker news(dir.path + "/news.json");
    news.noteFeed({video("aaaaaaaaaaa", "C1", "One"), video("bbbbbbbbbbb", "C2", "Two")});
    news.visitSubscriptions();
    CHECK(news.channelHasNew("C1", "One"));
}

TEST_CASE("news: a news.json of 1.7 lights no channel at the first feed") {
    Dir dir;
    std::ofstream(dir.path + "/news.json") << "{\"version\":1,\"seen\":[\"old\"]}";
    app::NewsTracker news(dir.path + "/news.json");
    news.noteFeed({video("aaaaaaaaaaa", "C1", "One")});
    CHECK_FALSE(news.channelHasNew("C1", "One"));
    news.noteFeed({video("aaaaaaaaaaa", "C1", "One"), video("ccccccccccc", "C1", "One")});
    CHECK(news.channelHasNew("C1", "One"));
}

TEST_CASE("news: a video opened before the first feed keeps a 1.7 profile's channels unlit after a restart") {
    Dir dir;
    std::ofstream(dir.path + "/news.json") << "{\"version\":1,\"seen\":[\"old\"]}";
    {
        app::NewsTracker news(dir.path + "/news.json");
        news.opened("xxxxxxxxxxx");
    }
    app::NewsTracker again(dir.path + "/news.json");
    again.noteFeed({video("aaaaaaaaaaa", "C1", "One")});
    CHECK_FALSE(again.channelHasNew("C1", "One"));
}

TEST_CASE("news: a channel opened before the first feed keeps a 1.7 profile's channels unlit after a restart") {
    Dir dir;
    std::ofstream(dir.path + "/news.json") << "{\"version\":1,\"seen\":[\"old\"]}";
    {
        app::NewsTracker news(dir.path + "/news.json");
        news.channelOpened("C1", "One");  // nothing noted yet
    }
    app::NewsTracker again(dir.path + "/news.json");
    again.noteFeed({video("aaaaaaaaaaa", "C1", "One")});
    CHECK_FALSE(again.channelHasNew("C1", "One"));
}

TEST_CASE("news: a video opened before a new profile's first feed leaves that first feed quiet after a restart") {
    Dir dir;
    {
        app::NewsTracker news(dir.path + "/news.json");  // no file yet: a new profile
        news.opened("xxxxxxxxxxx");
    }
    app::NewsTracker again(dir.path + "/news.json");
    again.noteFeed(kFirst);
    CHECK_FALSE(again.subscriptionsHaveNew());
    CHECK_FALSE(again.channelHasNew("UC1", "Lofi Girl"));
    CHECK_FALSE(again.channelHasNew("UC2", "Chaîne 2"));
}

TEST_CASE("news: marking the channels as seen takes every channel's news, not the tab's, and is kept in the file") {
    Dir dir;
    std::ofstream(dir.path + "/news.json") << "{\"version\":1,\"seen\":[],\"channelSeen\":[\"older\"]}";
    const std::vector<youtube::Video> feed{video("aaaaaaaaaaa", "C1", "One"), video("bbbbbbbbbbb", "C2", "Two"),
                                           video("ccccccccccc", "", "Three")};
    {
        app::NewsTracker news(dir.path + "/news.json");
        news.noteFeed(feed);
        REQUIRE(news.channelHasNew("C1", "One"));
        REQUIRE(news.channelHasNew("C3", "Three"));
        const unsigned before = news.generation();
        news.markChannelsSeen();
        CHECK(news.generation() != before);
        CHECK_FALSE(news.channelHasNew("C1", "One"));
        CHECK_FALSE(news.channelHasNew("C2", "Two"));
        CHECK_FALSE(news.channelHasNew("C3", "Three"));
        CHECK(news.subscriptionsHaveNew());  // the tab was not visited
    }
    CHECK(test::readFile(dir.path + "/news.json").find("\"older\"") != std::string::npos);  // what was seen stays
    app::NewsTracker again(dir.path + "/news.json");
    std::vector<youtube::Video> later = feed;
    later.insert(later.begin(), video("ddddddddddd", "C2", "Two"));
    again.noteFeed(later);
    CHECK_FALSE(again.channelHasNew("C1", "One"));
    CHECK_FALSE(again.channelHasNew("C3", "Three"));
    CHECK(again.channelHasNew("C2", "Two"));  // a video that came since
}

TEST_CASE("news: marking the channels as seen without a feed changes nothing") {
    Dir dir;
    const std::string old = "{\"version\":1,\"seen\":[\"old\"]}";  // a file of 1.7
    std::ofstream(dir.path + "/news.json") << old;
    {
        app::NewsTracker news(dir.path + "/news.json");
        const unsigned before = news.generation();
        news.markChannelsSeen();
        CHECK(news.generation() == before);
    }
    CHECK(test::readFile(dir.path + "/news.json") == old);
    app::NewsTracker again(dir.path + "/news.json");
    again.noteFeed(kFirst);
    CHECK_FALSE(again.channelHasNew("UC1", "Lofi Girl"));  // its first feed is still taken as seen
    again.noteFeed(kLater);
    CHECK(again.channelHasNew("UC2", "Chaîne 2"));
}
