#include <doctest/doctest.h>

#include <stdlib.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "app/downloads.hpp"
#include "net/http.hpp"
#include "support/fake_youtube.hpp"
#include "support/files.hpp"

using namespace playtube;

namespace {

struct Dir {
    std::string path;
    Dir() {
        char tmpl[] = "/tmp/playtube-downloads-XXXXXX";
        REQUIRE(mkdtemp(tmpl) != nullptr);
        path = tmpl;
    }
    ~Dir() { std::filesystem::remove_all(path); }
};

net::HttpConfig http() {
    net::HttpConfig config;
    config.caFile = test::fixturePath("tls/ca.crt");
    return config;
}

std::string fileText(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream out;
    out << in.rdbuf();  // in large blocks: some files are tens of MiB
    return out.str();
}

void writeText(const std::string& path, const std::string& text) {
    std::ofstream out(path, std::ios::binary);
    out << text;
}

// the streams the fake offers: H.264 1080p (137) and AAC (140) as separate files, each the test clip
youtube::Streams streamsOf(const test::FakeYouTube& yt, bool separateAudio = true) {
    const std::string size = std::to_string(test::readFixture("media/clip.mp4").size());
    youtube::Streams s;
    s.video = yt.baseUrl() + "/media/137?clen=" + size + "&itag=137";
    s.audio = separateAudio ? yt.baseUrl() + "/media/140?clen=" + size + "&itag=140" : std::string();
    s.userAgent = "test-agent";
    s.client = "VISIONOS";
    s.height = 1080;
    s.title = "Demo";
    s.durationSeconds = 4;
    return s;
}

constexpr long long kMiB = 1024 * 1024;

// A range asked ("bytes=a-b"): its first and last byte; the last is -1 when the range was left open.
std::pair<long long, long long> rangeOf(const std::string& header) {
    const std::size_t dash = header.find('-');
    if (header.rfind("bytes=", 0) != 0 || dash == std::string::npos) {
        return {-1, -1};
    }
    const std::string end = header.substr(dash + 1);
    return {std::stoll(header.substr(6, dash - 6)), end.empty() ? -1 : std::stoll(end)};
}

// The ranges asked, in file order.
std::vector<std::pair<long long, long long>> rangesAsked(const test::FakeYouTube& yt, const std::string& path) {
    std::vector<std::pair<long long, long long>> out;
    for (const auto& request : yt.requestsTo(path)) {
        out.push_back(rangeOf(request.range));
    }
    std::sort(out.begin(), out.end());
    return out;
}

}  // namespace

TEST_CASE("a file is read a bounded range at a time, from what its part already holds, then renamed") {
    test::FakeYouTube yt;
    yt.servePlayableMedia();
    const net::HttpClient client(http());
    Dir dir;
    const std::string clip = test::readFixture("media/clip.mp4");
    const std::string path = dir.path + "/video.mp4";
    writeText(path + ".part", clip.substr(0, 1000));  // a download stopped earlier
    long long last = 0;
    const auto done = app::downloadByRanges(client, yt.baseUrl() + "/media/137?clen=" + std::to_string(clip.size()),
                                            "test-agent", path, static_cast<long long>(clip.size()),
                                            [&last](long long have) { last = have; }, {});
    REQUIRE(done.ok());
    CHECK(done.value() == static_cast<long long>(clip.size()));
    CHECK(fileText(path) == clip);
    CHECK_FALSE(std::filesystem::exists(path + ".part"));
    CHECK(last == static_cast<long long>(clip.size()));
    const auto asked = yt.requestsTo("/media/137");
    REQUIRE(asked.size() == 1);  // the rest is shorter than a first range (256 KiB)
    CHECK(asked.front().range == "bytes=1000-165304");  // from the part's end to the file's end, bounded
    for (const auto& request : asked) {
        CHECK(request.range.rfind("bytes=", 0) == 0);
        CHECK(request.range.back() != '-');  // always bounded
        CHECK(request.userAgent == "test-agent");
    }
}

TEST_CASE("a file whose size is not known is read until a range comes short") {
    test::FakeYouTube yt;
    yt.servePlayableMedia();
    const net::HttpClient client(http());
    Dir dir;
    const std::string clip = test::readFixture("media/clip.mp4");
    const auto done = app::downloadByRanges(client, yt.baseUrl() + "/media/137", "test-agent", dir.path + "/v.mp4", 0,
                                            {}, {});
    REQUIRE(done.ok());
    CHECK(fileText(dir.path + "/v.mp4") == clip);
}

TEST_CASE("a refused file stops the download, its part kept; an error page is never written") {
    test::FakeYouTube yt;
    yt.servePlayableMedia();
    yt.refuseMedia(137);
    const net::HttpClient client(http());
    Dir dir;
    writeText(dir.path + "/v.mp4.part", "12345");
    const auto done =
        app::downloadByRanges(client, yt.baseUrl() + "/media/137?clen=165305", "a", dir.path + "/v.mp4", 165305, {}, {});
    REQUIRE_FALSE(done.ok());
    CHECK(done.error().kind == core::ErrorKind::Blocked);
    CHECK(fileText(dir.path + "/v.mp4.part") == "12345");
    CHECK_FALSE(std::filesystem::exists(dir.path + "/v.mp4"));
}

TEST_CASE("a cancelled download keeps its part") {
    test::FakeYouTube yt;
    yt.servePlayableMedia();
    const net::HttpClient client(http());
    Dir dir;
    core::CancelToken cancel;
    cancel.cancel();
    const auto done =
        app::downloadByRanges(client, yt.baseUrl() + "/media/137?clen=165305", "a", dir.path + "/v.mp4", 165305, {}, cancel);
    REQUIRE_FALSE(done.ok());
    CHECK(done.error().kind == core::ErrorKind::Cancelled);
    CHECK(std::filesystem::exists(dir.path + "/v.mp4.part"));
}

TEST_CASE("a larger file is read several ranges at once, each request bounded, and comes out whole") {
    test::FakeYouTube yt;
    const long long size = 6 * kMiB + 12345;
    yt.serveGeneratedMedia(static_cast<std::size_t>(size), 1);
    const net::HttpClient client(http());
    Dir dir;
    const std::string path = dir.path + "/v.mp4";
    long long last = 0;
    bool backwards = false;
    const auto done = app::downloadByRanges(client, yt.baseUrl() + "/media/137", "test-agent", path, size,
                                            [&](long long have) {
                                                backwards = backwards || have < last;
                                                last = have;
                                            },
                                            {});
    REQUIRE(done.ok());
    CHECK(done.value() == size);
    CHECK(fileText(path) == test::FakeYouTube::generatedMedia(static_cast<std::size_t>(size)));
    CHECK_FALSE(std::filesystem::exists(path + ".part"));
    CHECK(last == size);
    CHECK_FALSE(backwards);
    CHECK(yt.maxMediaInFlight() > 1);  // several requests were answered at the same time
    const auto asked = yt.requestsTo("/media/137");
    REQUIRE(asked.size() > 4);
    CHECK(asked.front().range == "bytes=0-262143");  // the first range alone, as before
    for (const auto& request : asked) {
        CHECK(request.userAgent == "test-agent");
    }
    // every byte asked once, every range bounded
    long long next = 0;
    for (const auto& [first, end] : rangesAsked(yt, "/media/137")) {
        CHECK(first == next);
        CHECK(end >= first);
        CHECK(end - first + 1 <= 8 * kMiB);
        next = end + 1;
    }
    CHECK(next == size);
}

TEST_CASE("never more than four ranges are asked at once, none longer than 8 MiB") {
    test::FakeYouTube yt;
    const long long size = 40 * kMiB;
    yt.serveGeneratedMedia(static_cast<std::size_t>(size), 1);
    const net::HttpClient client(http());
    Dir dir;
    const auto done =
        app::downloadByRanges(client, yt.baseUrl() + "/media/137", "a", dir.path + "/v.mp4", size, {}, {});
    REQUIRE(done.ok());
    CHECK(fileText(dir.path + "/v.mp4") == test::FakeYouTube::generatedMedia(static_cast<std::size_t>(size)));
    CHECK(yt.maxMediaInFlight() <= 4);
    CHECK(yt.maxMediaInFlight() > 1);
    const auto ranges = rangesAsked(yt, "/media/137");
    CHECK(ranges.size() > 8);
    for (const auto& [first, end] : ranges) {
        CHECK(end >= first);
        CHECK(end - first + 1 <= 8 * kMiB);
    }
}

TEST_CASE("several ranges at once go on from what the part already holds") {
    test::FakeYouTube yt;
    const long long size = 3 * kMiB + 7;
    yt.serveGeneratedMedia(static_cast<std::size_t>(size), 1);
    const std::string source = test::FakeYouTube::generatedMedia(static_cast<std::size_t>(size));
    const net::HttpClient client(http());
    Dir dir;
    const std::string path = dir.path + "/v.mp4";
    writeText(path + ".part", source.substr(0, 300000));  // a download stopped earlier
    const auto done = app::downloadByRanges(client, yt.baseUrl() + "/media/137", "a", path, size, {}, {});
    REQUIRE(done.ok());
    CHECK(fileText(path) == source);
    const auto asked = yt.requestsTo("/media/137");
    REQUIRE_FALSE(asked.empty());
    CHECK(asked.front().range == "bytes=300000-562143");  // a first range from the part's end
    CHECK(rangesAsked(yt, "/media/137").front().first == 300000);  // nothing before it asked again
    CHECK(yt.maxMediaInFlight() > 1);
}

TEST_CASE("a range refused in the middle stops them all: the part keeps only the start that came whole") {
    test::FakeYouTube yt;
    const long long size = 6 * kMiB;
    const long long refused = 3 * kMiB + 100;
    yt.serveGeneratedMedia(static_cast<std::size_t>(size), 1);
    // answered late: the ranges before it come whole, those after it come first and wait
    yt.refuseRangeAt(refused, 403, 500);
    const std::string source = test::FakeYouTube::generatedMedia(static_cast<std::size_t>(size));
    const net::HttpClient client(http());
    Dir dir;
    const std::string path = dir.path + "/v.mp4";
    const auto done = app::downloadByRanges(client, yt.baseUrl() + "/media/137", "a", path, size, {}, {});
    REQUIRE_FALSE(done.ok());
    CHECK(done.error().kind == core::ErrorKind::Blocked);
    CHECK_FALSE(std::filesystem::exists(path));
    long long refusedFirst = -1;
    int refusals = 0;
    bool later = false;
    for (const auto& [first, end] : rangesAsked(yt, "/media/137")) {
        if (first <= refused && refused <= end) {
            refusedFirst = refusedFirst < 0 ? first : refusedFirst;
            ++refusals;
        }
        later = later || first > refused;
    }
    REQUIRE(refusedFirst >= 0);
    CHECK(refusals == 1);  // refused: not asked again
    CHECK(later);          // ranges past it were asked meanwhile
    // the part keeps exactly the bytes before the refused range: all of them, and nothing past the first missing one
    const std::string part = fileText(path + ".part");
    CHECK(static_cast<long long>(part.size()) == refusedFirst);
    CHECK(part == source.substr(0, static_cast<std::size_t>(refusedFirst)));
}

TEST_CASE("cancelled just as a range is refused: the result is Cancelled (a pause), not Blocked") {
    test::FakeYouTube yt;
    const long long size = 6 * kMiB;
    const long long refused = 3 * kMiB + 100;
    yt.serveGeneratedMedia(static_cast<std::size_t>(size), 1);
    yt.refuseRangeAt(refused, 403, 300);
    core::CancelToken cancel;
    yt.onRefusal([cancel] { cancel.cancel(); });  // the user pauses as the refusal goes out
    const std::string source = test::FakeYouTube::generatedMedia(static_cast<std::size_t>(size));
    const net::HttpClient client(http());
    Dir dir;
    const std::string path = dir.path + "/v.mp4";
    const auto done = app::downloadByRanges(client, yt.baseUrl() + "/media/137", "a", path, size, {}, cancel);
    REQUIRE_FALSE(done.ok());
    CHECK(done.error().kind == core::ErrorKind::Cancelled);
    const std::string part = fileText(path + ".part");
    CHECK(static_cast<long long>(part.size()) <= refused);
    CHECK(part == source.substr(0, part.size()));
}

TEST_CASE("at most 4 ranges of 8 MiB are claimed and not yet written, even while the first one is held back") {
    test::FakeYouTube yt;
    const long long size = 100 * kMiB;
    yt.serveGeneratedMedia(static_cast<std::size_t>(size));
    yt.holdRangeAt(40 * kMiB, 500);  // the ranges after it come whole and wait, then it comes all at once
    const net::HttpClient client(http());
    Dir dir;
    const std::string path = dir.path + "/v.mp4";
    // roomFor is asked before each range is claimed, one call at a time; `progress` reports what was written
    std::atomic<long long> written{0};
    long long claimed = 0;
    long long most = 0;
    const auto done = app::downloadByRanges(
        client, yt.baseUrl() + "/media/137", "a", path, size, [&written](long long have) { written = have; }, {},
        [&](long long length) {
            claimed += length;
            most = std::max(most, claimed - written.load());  // what is reported lags: never less than the truth
            return true;
        });
    REQUIRE(done.ok());
    CHECK(fileText(path) == test::FakeYouTube::generatedMedia(static_cast<std::size_t>(size)));
    CHECK(most <= 4 * 8 * kMiB);
    CHECK(most > 3 * 8 * kMiB);  // the held range did make the others wait
}

TEST_CASE("cancelled while several ranges are on their way: they all stop, the part is a correct start") {
    test::FakeYouTube yt;
    const long long size = 8 * kMiB;
    yt.serveGeneratedMedia(static_cast<std::size_t>(size), 2);
    const std::string source = test::FakeYouTube::generatedMedia(static_cast<std::size_t>(size));
    const net::HttpClient client(http());
    Dir dir;
    const std::string path = dir.path + "/v.mp4";
    core::CancelToken cancel;
    const auto done = app::downloadByRanges(client, yt.baseUrl() + "/media/137", "a", path, size,
                                            [&cancel](long long have) {
                                                if (have >= kMiB) {
                                                    cancel.cancel();
                                                }
                                            },
                                            cancel);
    REQUIRE_FALSE(done.ok());
    CHECK(done.error().kind == core::ErrorKind::Cancelled);
    CHECK(yt.maxMediaInFlight() > 1);
    const std::string part = fileText(path + ".part");
    CHECK(static_cast<long long>(part.size()) >= kMiB);
    CHECK(static_cast<long long>(part.size()) < size);
    CHECK(part == source.substr(0, part.size()));
    // returned: nothing goes on behind it (no request, no byte written)
    const std::size_t asked = yt.requestsTo("/media/137").size();
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK(yt.requestsTo("/media/137").size() == asked);
    CHECK(fileText(path + ".part") == part);
}

TEST_CASE("a server that answers the first range with the whole file: that answer is the file") {
    test::FakeYouTube yt;
    const long long size = kMiB + 3;
    yt.serveGeneratedMedia(static_cast<std::size_t>(size));
    yt.ignoreRanges();
    const net::HttpClient client(http());
    Dir dir;
    const auto done =
        app::downloadByRanges(client, yt.baseUrl() + "/media/137", "a", dir.path + "/v.mp4", size, {}, {});
    REQUIRE(done.ok());
    CHECK(fileText(dir.path + "/v.mp4") == test::FakeYouTube::generatedMedia(static_cast<std::size_t>(size)));
    const auto asked = yt.requestsTo("/media/137");
    REQUIRE(asked.size() == 1);
    CHECK(asked.front().range == "bytes=0-262143");
}

TEST_CASE("a range cut on its way is asked again from where it stopped, half as long; the file comes whole") {
    test::FakeYouTube yt;
    const long long size = 6 * kMiB;
    const long long cut = 2 * kMiB + 12345;
    yt.serveGeneratedMedia(static_cast<std::size_t>(size), 1);
    yt.cutRangeAt(cut);
    const net::HttpClient client(http());
    Dir dir;
    const auto done =
        app::downloadByRanges(client, yt.baseUrl() + "/media/137", "a", dir.path + "/v.mp4", size, {}, {});
    REQUIRE(done.ok());
    CHECK(fileText(dir.path + "/v.mp4") == test::FakeYouTube::generatedMedia(static_cast<std::size_t>(size)));
    std::pair<long long, long long> lost{-1, -1};
    std::pair<long long, long long> again{-1, -1};
    for (const auto& request : yt.requestsTo("/media/137")) {
        const auto range = rangeOf(request.range);
        if (lost.first < 0 && range.first <= cut && cut <= range.second) {
            lost = range;
        } else if (range.first == cut) {
            again = range;
        }
    }
    REQUIRE(lost.first >= 0);
    REQUIRE(again.first == cut);  // the rest asked from the first byte that did not come
    CHECK(again.second <= lost.second);
    CHECK(again.second - again.first + 1 <= std::max(256 * 1024LL, (lost.second - lost.first + 1) / 2));
}

TEST_CASE("downloads: a video's picture and sound files, its thumbnail, kept in the list across a restart") {
    test::FakeYouTube yt;
    yt.servePlayableMedia();
    const net::HttpClient client(http());
    Dir dir;
    const std::string folder = dir.path + "/downloads";
    const std::string clip = test::readFixture("media/clip.mp4");
    std::string finished;
    {
        app::Downloads downloads(folder);
        CHECK(downloads.available());
        downloads.fetchImage = [](const std::string& url, const core::CancelToken&) -> core::Result<std::string> {
            CHECK(url.find("/vi/dQw4w9WgXcQ/") != std::string::npos);
            return std::string("jpeg");
        };
        downloads.onFinished = [&finished](const app::Download& d) { finished = d.videoId; };
        downloads.start([&yt](const std::string& id, const core::CancelToken&) -> core::Result<youtube::Streams> {
            CHECK(id == "dQw4w9WgXcQ");
            return streamsOf(yt);
        }, client, true);
        app::Download details;
        details.videoId = "dQw4w9WgXcQ";
        details.title = "Never";
        details.channelName = "Rick";
        CHECK(downloads.add(details));
        CHECK_FALSE(downloads.add(details));  // not twice
        CHECK(finished == "dQw4w9WgXcQ");
        const auto d = downloads.find("dQw4w9WgXcQ");
        REQUIRE(d.has_value());
        CHECK(d->state == app::DownloadState::Done);
        CHECK(d->percent() == 100);
        CHECK(d->separateAudio);
        CHECK(d->height == 1080);
        CHECK(d->videoFormat == "137");
        CHECK(d->bytes == static_cast<long long>(clip.size() * 2));
        const auto files = downloads.files("dQw4w9WgXcQ");
        REQUIRE(files.has_value());
        CHECK(fileText(files->video) == clip);
        CHECK(fileText(files->audio) == clip);
        CHECK(fileText(files->thumbnail) == "jpeg");
        CHECK(files->video == folder + "/dQw4w9WgXcQ/video.mp4");
    }
    app::Downloads again(folder);
    const auto list = again.list();
    REQUIRE(list.size() == 1);
    CHECK(list[0].title == "Never");
    CHECK(list[0].channelName == "Rick");
    CHECK(list[0].state == app::DownloadState::Done);
    CHECK(list[0].hasThumbnail);
    REQUIRE(again.files("dQw4w9WgXcQ").has_value());
    again.remove("dQw4w9WgXcQ");
    CHECK(again.list().empty());
    CHECK_FALSE(std::filesystem::exists(folder + "/dQw4w9WgXcQ"));
    CHECK(app::Downloads(folder).list().empty());
}

TEST_CASE("downloads: a file that fails has its addresses forgotten, whatever the failure") {
    test::FakeYouTube yt;
    yt.servePlayableMedia();
    const net::HttpClient client(http());
    Dir dir;
    app::Downloads downloads(dir.path + "/downloads");
    std::vector<std::string> forgotten;
    downloads.forgetStreams = [&forgotten](const std::string& id) { forgotten.push_back(id); };
    downloads.start([&](const std::string& id, const core::CancelToken&) -> core::Result<youtube::Streams> {
        youtube::Streams s = streamsOf(yt, false);
        if (id == "aaaaaaaaaaa") {
            s.video = yt.baseUrl() + "/nowhere/137?clen=165305&itag=137";  // 404
        }
        return s;
    }, client, true);
    app::Download d;
    d.videoId = "aaaaaaaaaaa";
    REQUIRE(downloads.add(d));
    CHECK(downloads.find("aaaaaaaaaaa")->state == app::DownloadState::Failed);
    CHECK(forgotten == std::vector<std::string>{"aaaaaaaaaaa"});
    d.videoId = "bbbbbbbbbbb";
    REQUIRE(downloads.add(d));
    CHECK(downloads.find("bbbbbbbbbbb")->state == app::DownloadState::Done);
    CHECK(forgotten.size() == 1);
}

TEST_CASE("downloads: one muxed file; a live is not a file; a refused address is asked for again once") {
    test::FakeYouTube yt;
    yt.servePlayableMedia();
    const net::HttpClient client(http());
    Dir dir;
    app::Downloads downloads(dir.path + "/downloads");
    int asked = 0;
    downloads.start([&](const std::string& id, const core::CancelToken&) -> core::Result<youtube::Streams> {
        ++asked;
        youtube::Streams s = streamsOf(yt, id != "aaaaaaaaaaa");
        if (id == "bbbbbbbbbbb") {
            s.hls = yt.baseUrl() + "/hls/live.m3u8";
            s.live = true;
        }
        if (id == "ccccccccccc" && asked == 3) {
            s.video = yt.baseUrl() + "/stale/137?clen=165305&itag=137";  // refused: new addresses are asked for
        }
        return s;
    }, client, true);
    app::Download one;
    one.videoId = "aaaaaaaaaaa";
    REQUIRE(downloads.add(one));
    REQUIRE(downloads.find("aaaaaaaaaaa").has_value());
    CHECK(downloads.find("aaaaaaaaaaa")->state == app::DownloadState::Done);
    CHECK_FALSE(downloads.find("aaaaaaaaaaa")->separateAudio);
    CHECK(downloads.find("aaaaaaaaaaa")->title == "Demo");  // from the streams when the card had none
    CHECK(downloads.files("aaaaaaaaaaa")->audio.empty());
    app::Download live;
    live.videoId = "bbbbbbbbbbb";
    REQUIRE(downloads.add(live));
    CHECK(downloads.find("bbbbbbbbbbb")->state == app::DownloadState::Failed);
    CHECK(downloads.find("bbbbbbbbbbb")->error == core::ErrorKind::UnsupportedServer);
    CHECK_FALSE(downloads.files("bbbbbbbbbbb").has_value());
    app::Download stale;
    stale.videoId = "ccccccccccc";
    REQUIRE(downloads.add(stale));
    CHECK(asked == 4);
    CHECK(downloads.find("ccccccccccc")->state == app::DownloadState::Done);
    // the newest first
    const auto list = downloads.list();
    REQUIRE(list.size() == 3);
    CHECK(list[0].videoId == "ccccccccccc");
    CHECK(list[2].videoId == "aaaaaaaaaaa");
}

TEST_CASE("downloads: a paused one waits, resumed it goes on from its part; a removed one leaves nothing") {
    test::FakeYouTube yt;
    yt.servePlayableMedia();
    yt.refuseMedia(140);  // the sound refused: the video file is whole, the sound waits
    const net::HttpClient client(http());
    Dir dir;
    const std::string folder = dir.path + "/downloads";
    app::Downloads downloads(folder);
    downloads.start([&yt](const std::string&, const core::CancelToken&) { return core::Result<youtube::Streams>(streamsOf(yt)); },
                    client, true);
    app::Download d;
    d.videoId = "ddddddddddd";
    REQUIRE(downloads.add(d));
    CHECK(downloads.find("ddddddddddd")->state == app::DownloadState::Failed);
    CHECK(downloads.find("ddddddddddd")->error == core::ErrorKind::Blocked);
    CHECK(std::filesystem::exists(folder + "/ddddddddddd/video.mp4"));
    CHECK_FALSE(std::filesystem::exists(folder + "/ddddddddddd/audio.m4a"));
    // the list read again: the failed one keeps what it has, and can go on
    app::Downloads later(folder);
    CHECK(later.find("ddddddddddd")->state == app::DownloadState::Failed);
    CHECK(later.find("ddddddddddd")->bytes == static_cast<long long>(test::readFixture("media/clip.mp4").size()));
    downloads.remove("ddddddddddd");
    CHECK_FALSE(std::filesystem::exists(folder + "/ddddddddddd"));
    // pause and resume of one that waits (no thread: it waits until resumed)
    app::Downloads queued(folder);
    app::Download e;
    e.videoId = "eeeeeeeeeee";
    REQUIRE(queued.add(e));  // not started: it waits
    CHECK(queued.find("eeeeeeeeeee")->state == app::DownloadState::Queued);
    queued.pause("eeeeeeeeeee");
    CHECK(queued.find("eeeeeeeeeee")->state == app::DownloadState::Paused);
    CHECK(app::Downloads(folder).find("eeeeeeeeeee")->state == app::DownloadState::Paused);
    queued.resume("eeeeeeeeeee");
    CHECK(queued.find("eeeeeeeeeee")->state == app::DownloadState::Queued);
}

TEST_CASE("downloads: only video ids, nothing without a folder") {
    CHECK(app::isVideoId("dQw4w9WgXcQ"));
    CHECK_FALSE(app::isVideoId("../../etc/x"));
    CHECK_FALSE(app::isVideoId("dQw4w9WgXc"));
    CHECK_FALSE(app::isVideoId("dQw4w9WgXc/"));
    app::Downloads none;
    CHECK_FALSE(none.available());
    app::Download d;
    d.videoId = "dQw4w9WgXcQ";
    CHECK_FALSE(none.add(d));
    Dir dir;
    app::Downloads downloads(dir.path + "/downloads");
    app::Download bad;
    bad.videoId = "../escape..";
    CHECK_FALSE(downloads.add(bad));
}

TEST_CASE("downloads: on their own thread, one after the other; stopped, the one waiting stays for the next start") {
    test::FakeYouTube yt;
    yt.servePlayableMedia();
    const net::HttpClient client(http());
    Dir dir;
    const std::string folder = dir.path + "/downloads";
    {
        app::Downloads downloads(folder);
        std::atomic<int> finished{0};
        downloads.onFinished = [&finished](const app::Download&) { ++finished; };
        downloads.start([&yt](const std::string&, const core::CancelToken&) { return core::Result<youtube::Streams>(streamsOf(yt)); },
                        client);
        for (const char* id : {"fffffffffff", "ggggggggggg"}) {
            app::Download d;
            d.videoId = id;
            REQUIRE(downloads.add(d));
        }
        for (int i = 0; i < 200 && finished < 2; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        CHECK(finished == 2);
        CHECK(downloads.find("fffffffffff")->state == app::DownloadState::Done);
        CHECK(downloads.find("ggggggggggg")->state == app::DownloadState::Done);
        downloads.stop();
        app::Download later;
        later.videoId = "hhhhhhhhhhh";
        REQUIRE(downloads.add(later));  // the thread is stopped: it waits
    }
    app::Downloads again(folder);
    CHECK(again.find("hhhhhhhhhhh")->state == app::DownloadState::Queued);
    CHECK(again.list().size() == 3);
}

TEST_CASE("downloads: not enough space before it starts, or during it: stopped, the console's spare left free") {
    test::FakeYouTube yt;
    yt.servePlayableMedia();
    const net::HttpClient client(http());
    Dir dir;
    const std::string folder = dir.path + "/downloads";
    const long long clip = static_cast<long long>(test::readFixture("media/clip.mp4").size());
    long long free = app::kSpareBytes + clip;  // room for one of the two files only
    app::Downloads downloads(folder);
    downloads.freeSpace = [&free] { return free; };
    std::string failed;
    downloads.onFinished = [&failed](const app::Download& d) {
        if (d.state == app::DownloadState::Failed) {
            failed = d.videoId;
        }
    };
    downloads.start([&yt](const std::string&, const core::CancelToken&) { return core::Result<youtube::Streams>(streamsOf(yt)); },
                    client, true);
    app::Download d;
    d.videoId = "iiiiiiiiiii";
    REQUIRE(downloads.add(d));
    CHECK(failed == "iiiiiiiiiii");
    CHECK(downloads.find("iiiiiiiiiii")->state == app::DownloadState::Failed);
    CHECK(downloads.find("iiiiiiiiiii")->error == core::ErrorKind::Storage);
    CHECK(yt.requestsTo("/media/137").empty());  // nothing asked: it would not fit
    // room again: it goes on; then the space runs out after the picture's file (another app filled the disk)
    free = app::kSpareBytes + 3 * clip;
    int asked = 0;
    downloads.freeSpace = [&free, &asked, clip] {
        ++asked;
        return asked <= 2 ? free : app::kSpareBytes + clip / 4;
    };
    downloads.resume("iiiiiiiiiii");
    CHECK(downloads.find("iiiiiiiiiii")->state == app::DownloadState::Failed);
    CHECK(downloads.find("iiiiiiiiiii")->error == core::ErrorKind::Storage);
    CHECK(std::filesystem::exists(folder + "/iiiiiiiiiii/video.mp4"));       // the first file whole
    CHECK_FALSE(std::filesystem::exists(folder + "/iiiiiiiiiii/audio.m4a"));  // the second one stopped
    // the space unknown (0): nothing checked, it finishes
    downloads.freeSpace = [] { return 0LL; };
    downloads.resume("iiiiiiiiiii");
    CHECK(downloads.find("iiiiiiiiiii")->state == app::DownloadState::Done);
}

TEST_CASE("downloads: removed while it downloads, it stops and leaves nothing") {
    test::FakeYouTube yt;
    yt.servePlayableMedia();
    const net::HttpClient client(http());
    Dir dir;
    const std::string folder = dir.path + "/downloads";
    app::Downloads downloads(folder);
    bool finished = false;
    downloads.onFinished = [&finished](const app::Download&) { finished = true; };
    // the thumbnail is fetched first: removed right then, while it is the download running
    downloads.fetchImage = [&downloads](const std::string&, const core::CancelToken&) -> core::Result<std::string> {
        downloads.remove("jjjjjjjjjjj");
        return std::string("jpeg");
    };
    downloads.start([&yt](const std::string&, const core::CancelToken&) { return core::Result<youtube::Streams>(streamsOf(yt)); },
                    client, true);
    app::Download d;
    d.videoId = "jjjjjjjjjjj";
    REQUIRE(downloads.add(d));
    CHECK_FALSE(downloads.find("jjjjjjjjjjj").has_value());
    CHECK(downloads.list().empty());
    CHECK_FALSE(finished);  // removed is not "failed"
    CHECK_FALSE(std::filesystem::exists(folder + "/jjjjjjjjjjj"));
    CHECK(app::Downloads(folder).list().empty());
}

TEST_CASE("downloads: a group's name is trimmed, cleaned and cut at 120 characters") {
    CHECK(app::groupName("  Musique  ") == "Musique");
    CHECK(app::groupName("\n\t ") == "");
    CHECK(app::groupName("a\x01" "b\nc") == "abc");
    std::string longName;
    for (int i = 0; i < 130; ++i) {
        longName += "\xC3\xA9";  // é
    }
    CHECK(app::groupName(longName).size() == 240);  // 120 characters of two bytes
}

TEST_CASE("downloads: videos go into groups, kept across a restart; a group is renamed or dissolved") {
    Dir dir;
    writeText(dir.path + "/downloads.json",
              R"({"version":1,"downloads":[)"
              R"({"id":"aaaaaaaaaaa","title":"A","state":"paused","added":1},)"
              R"({"id":"bbbbbbbbbbb","title":"B","state":"paused","added":2},)"
              R"({"id":"ccccccccccc","title":"C","state":"paused","added":3,"group":"  Old\n  "}]})");
    {
        app::Downloads downloads(dir.path);
        CHECK(downloads.find("ccccccccccc")->group == "Old");  // read cleaned
        CHECK(downloads.groups() == std::vector<std::string>{"Old"});
        CHECK(downloads.setGroup("aaaaaaaaaaa", " Musique "));
        CHECK(downloads.setGroup("ccccccccccc", "Cours"));
        CHECK_FALSE(downloads.setGroup("zzzzzzzzzzz", "Cours"));  // not a download
        CHECK(downloads.find("aaaaaaaaaaa")->group == "Musique");
        // the group whose newest video is the most recent comes first
        CHECK(downloads.groups() == std::vector<std::string>{"Cours", "Musique"});
    }
    {
        app::Downloads downloads(dir.path);  // started again
        CHECK(downloads.find("aaaaaaaaaaa")->group == "Musique");
        CHECK(downloads.find("bbbbbbbbbbb")->group.empty());
        const unsigned before = downloads.generation();
        CHECK(downloads.renameGroup("Musique", "Sons"));
        CHECK(downloads.generation() != before);  // the screens draw again
        CHECK(downloads.find("aaaaaaaaaaa")->group == "Sons");
        CHECK_FALSE(downloads.renameGroup("Sons", "Cours"));  // that name is another group's
        CHECK_FALSE(downloads.renameGroup("Sons", "  "));
        CHECK_FALSE(downloads.renameGroup("Nothing", "Else"));
        downloads.dissolveGroup("Cours");  // its videos stay, in no group
        CHECK(downloads.find("ccccccccccc").has_value());
        CHECK(downloads.find("ccccccccccc")->group.empty());
        CHECK(downloads.groups() == std::vector<std::string>{"Sons"});
        CHECK(downloads.setGroup("aaaaaaaaaaa", ""));  // out of its group
        CHECK(downloads.groups().empty());
    }
    app::Downloads downloads(dir.path);
    CHECK(downloads.groups().empty());
}

TEST_CASE("downloads: the search finds a title or a channel, whatever the case and the accents") {
    app::Download d;
    d.title = "Les \xC3\x89toiles de l'\xC3\xA9t\xC3\xA9";  // Les Étoiles de l'été
    d.channelName = "Science \xC3\x89tonnante";
    CHECK(app::matchesSearch(d, "etoiles"));
    CHECK(app::matchesSearch(d, "\xC3\x89T\xC3\x89"));  // ÉTÉ
    CHECK(app::matchesSearch(d, "  science eton "));
    CHECK(app::matchesSearch(d, ""));
    CHECK_FALSE(app::matchesSearch(d, "lune"));
    d.title = "\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82 \xD0\x9C\xD0\xB8\xD1\x80";  // Привет Мир
    CHECK(app::matchesSearch(d, "\xD0\xBF\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82"));  // привет
    CHECK(app::matchesSearch(d, "\xD0\x9C\xD0\x98\xD0\xA0"));                              // МИР
}

TEST_CASE("downloads: the search ignores Vietnamese accents and case, and any kind of space") {
    app::Download d;
    d.title = "VIỆT NAM: Phở và Bún";
    d.channelName = "Ơn Trời";
    CHECK(app::matchesSearch(d, "viet nam"));
    CHECK(app::matchesSearch(d, "việt"));
    CHECK(app::matchesSearch(d, "pho va bun"));
    CHECK(app::matchesSearch(d, "on troi"));
    CHECK(app::matchesSearch(d, "ƠN TRỜI"));
    d.title = "Lofi Girl";
    CHECK(app::matchesSearch(d, "lofi\xE3\x80\x80girl"));  // the ideographic space of CJK keyboards
}

TEST_CASE("downloads: a group's name made only of spaces or emoji is no name") {
    CHECK(app::groupName("\xE3\x80\x80").empty());          // U+3000
    CHECK(app::groupName("\xC2\xA0\xC2\xA0").empty());      // U+00A0
    CHECK(app::groupName("\xF0\x9F\x8E\xB5").empty());      // 🎵 alone: shown as nothing
    CHECK(app::groupName("\xE9\x9F\xB3\xE6\xA5\xBD\xE3\x80\x80") == "\xE9\x9F\xB3\xE6\xA5\xBD");  // 音楽 + U+3000
    CHECK(app::groupName("\xC2\xA0Musique\xC2\xA0") == "Musique");
    CHECK(app::groupName("Musique \xF0\x9F\x8E\xB5") == "Musique \xF0\x9F\x8E\xB5");  // with words: kept as typed
}
