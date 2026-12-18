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
    CHECK_FALSE(news.channelsHaveNew());
    news.noteFeed(kLater);
    CHECK(news.subscriptionsHaveNew());
    CHECK(news.channelsHaveNew());
    CHECK(news.channelHasNew("UC2", "Chaîne 2"));
    CHECK_FALSE(news.channelHasNew("UC1", "Lofi Girl"));
    CHECK(news.generation() != start);
    const std::set<std::string> fresh = news.visitSubscriptions();
    CHECK(fresh == std::set<std::string>{"ccccccccccc"});
    CHECK_FALSE(news.subscriptionsHaveNew());
    CHECK_FALSE(news.channelHasNew("UC2", "Chaîne 2"));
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

TEST_CASE("news: signed in, a channel has news when YouTube marks it") {
    Dir dir;
    app::NewsTracker news(dir.path + "/news.json");
    news.noteFeed(kFirst, std::vector<std::string>{});
    CHECK_FALSE(news.channelsHaveNew());
    news.noteFeed(kFirst, std::vector<std::string>{"Lofi Girl"});
    CHECK(news.channelsHaveNew());
    CHECK(news.channelHasNew("", "Lofi Girl"));
    CHECK_FALSE(news.channelHasNew("UC2", "Chaîne 2"));
    CHECK_FALSE(news.subscriptionsHaveNew());  // no video it has not seen
}
