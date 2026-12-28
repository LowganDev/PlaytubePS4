#pragma once

#include <initializer_list>
#include <functional>
#include <map>
#include <condition_variable>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "support/fake_server.hpp"

namespace playtube::test {

// YouTube, SponsorBlock, suggestions and Invidious stand-ins over TLS (test CA), answering from the recorded
// fixtures. The player refuses every client unless given a reply for it.
class FakeYouTube {
public:
    struct Request {
        std::string method;
        std::string path;
        std::string target;  // the path with its query
        std::string clientName;  // context.client.clientName of an InnerTube body
        std::string clientHeader;  // X-YouTube-Client-Name
        std::string userAgent;
        std::string visitorId;
        std::string authorization;
        std::string range;
        std::string body;
    };

    FakeYouTube();
    std::string baseUrl() const { return server_.baseUrl(); }

    void setPlayer(const std::string& clientName, std::string reply);
    // A player reply offering these itags (137/136/135/134/133 H.264, 140 AAC, 18 muxed 360p), served by /media.
    std::string playerReply(std::initializer_list<int> itags) const;
    void serveMedia(const std::string& fixture);  // the same with another fixture ("media/long.mp4")
    void serveMediaBytes(std::string bytes);      // the same with a file made by the test
    void refuseMedia(int itag);           // its file answers 403
    void delayPlayer(int milliseconds);   // the player endpoint answers this late
    void servePlayableMedia();            // /media/* answers the test clip (a real video with sound)
    void refuseDeepRanges(int itag);      // its first bytes answer, a range further on answers 403
    // /media/* answers `size` bytes of generatedMedia, ranges included, sent in 64 KiB pieces `pieceDelayMs` apart.
    void serveGeneratedMedia(std::size_t size, int pieceDelayMs = 0);
    // The bytes generated media holds: each 4-byte word is its own index, so a piece out of place never matches.
    static std::string generatedMedia(std::size_t size);
    void refuseMediaAfter(int itag, int requests);  // answered that many times, then 403
    // Generated media: a request whose range holds byte `offset` answers `status`, `delayMs` late.
    void refuseRangeAt(long long offset, int status = 403, int delayMs = 0);
    // Called (on the server's thread) just before a refusal of refuseRangeAt goes out.
    void onRefusal(std::function<void()> hook);
    // Generated media: the first request whose range holds byte `offset` sends the bytes before it, then its
    // connection closes (a connection lost on the way).
    void cutRangeAt(long long offset);
    // The first request whose range holds byte `offset` waits `delayMs` before it answers (`itag`: of that file only).
    void holdRangeAt(long long offset, int delayMs, int itag = 0);
    void ignoreRanges();           // generated media: every request answers 200 with the whole file
    int maxMediaInFlight() const;  // generated media: the most requests answered at the same time
    // The visitor id given last goes stale, as YouTube's do after hours: with it, VISIONOS's files answer 403 and
    // ANDROID_VR is refused ("not a robot"). Each /sw.js_data gives a new id.
    void expireVisitor();
    // the next `times` requests to `path` answer `status`
    void failNext(const std::string& path, int status, int times = 1);
    void setPendingPolls(int count);                     // sign-in: polls answered "pending" before the tokens
    void revokeRefreshToken(const std::string& token);   // renewing with it is refused
    void failNextRefresh(const std::string& error);      // the next renewal answers 400 with this error
    void setTokenDelay(int milliseconds);                // the token endpoint answers this late
    // GitHub's latest release at /github/latest: `version`, its package (`package`, digest included) at
    // /github/Playtube.pkg; an empty version answers 404.
    // the latest release GitHub answers; `notes`: its text (what is new in it)
    void publishRelease(std::string version, std::string package, std::string notes = {});
    // true: the release's package is not answered until released with false (a download in progress)
    void holdPackage(bool hold);
    // true: the channels' public feeds (/feeds/videos.xml) are not answered until released with false
    void holdFeeds(bool hold);
    // The video page (WEB next) gets these chapters: (start in ms, title) pairs.
    void setChapters(std::vector<std::pair<int, std::string>> chapters);
    // SponsorBlock's answer for dQw4w9WgXcQ: sponsors (start, end) in place of the fixture's 0-5 s.
    void setSegments(const std::vector<std::pair<int, int>>& segments);
    void delaySegments(int milliseconds);  // that answer comes this late
    // Every playlist answers these TV tiles: `page`, then `next` for its continuation (signed out).
    void setPlaylist(std::string page, std::string next = {});
    // The signed-in video state (TV next) without its like count, as YouTube sometimes answers.
    void hideLikeCount();
    // README screenshots: the signed-in home's feeds from `dir` (recommended.json, subscriptions.json: TV tiles)
    // and their pictures from dir/img/<path> (else the generated ones).
    void setShowcase(std::string dir);
    std::vector<Request> requests() const;
    std::vector<Request> requestsTo(const std::string& path) const;

private:
    void record(const httplib::Request& req);
    void answerGenerated(const httplib::Request& req, httplib::Response& res);  // /media/* of generated media
    int takeHold(int itag, long long first, long long last);  // holdRangeAt's delay for this range, used up
    std::string servedHere(std::string reply) const;  // pictures of the reply fetched from this server
    bool failed(const std::string& path, httplib::Response& res);
    std::string showcaseFeed(const std::string& browseId) const;  // "" outside the showcase
    static std::string visitorId(int n);  // the id the n-th /sw.js_data gives (the fixture's first)

    mutable std::mutex mutex_;
    std::vector<Request> requests_;
    std::string showcase_;
    std::map<std::string, std::string> players_;
    std::set<int> refused_;
    std::map<int, int> refusedAfter_;  // itag: requests still answered
    std::set<int> refusedDeep_;
    int visitorsGiven_ = 0;
    std::set<std::string> expiredVisitors_;
    std::string media_;
    std::size_t generated_ = 0;  // > 0: /media/* answers that many generated bytes
    int pieceDelayMs_ = 0;
    std::map<long long, std::pair<int, int>> refusedAt_;  // byte -> status, delay
    std::function<void()> onRefusal_;
    std::set<long long> cutAt_;
    std::map<long long, std::pair<int, int>> heldAt_;  // byte -> delay, itag (0: any)
    bool ignoreRanges_ = false;
    int mediaInFlight_ = 0;
    int maxMediaInFlight_ = 0;
    std::map<std::string, std::pair<int, int>> failures_;  // status, times left
    int pendingPolls_ = 0;
    int refreshed_ = 0;
    std::set<std::string> revoked_;
    std::string refreshError_;
    int tokenDelayMs_ = 0;
    int playerDelayMs_ = 0;
    int segmentsDelayMs_ = 0;
    std::vector<std::pair<int, std::string>> chapters_;
    bool likeCountHidden_ = false;
    std::string segments_;      // "": the fixture
    std::string playlistPage_;  // "": the fixture
    std::string playlistNext_;
    std::string releaseVersion_;
    std::string releasePackage_;
    std::string releaseNotes_;
    bool holdPackage_ = false;
    bool holdFeeds_ = false;
    std::condition_variable packageReleased_;
    FakeServer server_{TlsMode::CaSigned};  // the last: it stops first, once its late answers have used the others
};

}  // namespace playtube::test
