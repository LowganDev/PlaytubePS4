#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

#include "app/downloads.hpp"
#include "app/local_library.hpp"
#include "app/news.hpp"
#include "app/progress.hpp"
#include "app/repeat.hpp"
#include "app/settings.hpp"
#include "app/update.hpp"
#include "core/result.hpp"
#include "core/task.hpp"
#include "net/http.hpp"
#include "youtube/account.hpp"
#include "youtube/auth.hpp"
#include "youtube/client.hpp"

namespace playtube::app {

// YouTube's `hl` (language) and `gl` (region) for a UI language tag.
struct YoutubeLocale {
    std::string hl;
    std::string gl;
};
YoutubeLocale youtubeLocale(const std::string& uiLanguage);

// An update's package being downloaded from the settings: its progress, then ready to install.
struct UpdateProgress {
    bool downloading = false;
    int percent = 0;
    bool ready = false;  // the package is in /data/pkg
};

// What the screens share: the HTTP client, settings.json, YouTube and the account. Main thread, except
// fetchImage(), youtube(), auth() and signedIn() (any thread).
class AppSession {
public:
    // settings.json and account.json are read here (without a path: defaults, nothing written).
    AppSession(net::HttpConfig http, std::string settingsPath = {}, std::string accountPath = {});
    ~AppSession();
    AppSession(const AppSession&) = delete;
    AppSession& operator=(const AppSession&) = delete;

    const net::HttpClient& http() const { return http_; }
    const std::string& caFile() const { return caFile_; }  // the certificates trusted (also for the player)
    Settings& settings() { return settings_; }
    const Settings& settings() const { return settings_; }
    bool saveSettings();

    // Work for the worker pool that nothing waits for; inline in test mode.
    void submit(std::function<void()> job);

    // At the first start: the previous Playtube's sign-in and recent searches, from its config.json (only read),
    // once ever.
    void importPrevious(const std::string& oldConfigPath);

    // Signed in without the account's name (an imported sign-in): asks for it in the background.
    void completeAccount();

    // Once the UI language is known (YouTube answers in it).
    void startYoutube(const std::string& uiLanguage, youtube::Endpoints endpoints = {});
    const youtube::Client& youtube() const { return *youtube_; }
    const youtube::Auth& auth() const { return *auth_; }
    youtube::Account& account() { return account_; }
    std::int64_t now() const;  // seconds since 1970
    // The time shown (the player's "Se termine à", the header clock): now(), or fixedClock in tests so that
    // screenshots do not change with the time; the local time's distance to UTC the same way.
    std::int64_t clockNow() const { return fixedClock ? *fixedClock : now(); }
    int utcOffsetMinutes(std::int64_t utc) const;
    std::optional<std::int64_t> fixedClock;
    int fixedUtcOffset = 0;

    // `call(accessToken)` signed in, the token renewed when needed; ErrorKind::Unauthorized when signed out.
    template <typename T, typename F>
    core::Result<T> signedIn(F call, const core::CancelToken& cancel = {}) {
        return account_.withToken(*auth_, now(), call, cancel);
    }

    // A picture by its absolute URL (thumbnails, avatars).
    core::Result<std::string> fetchImage(const std::string& url, const core::CancelToken& token) const;

    // Applies a UI language at once (fonts, texts, YouTube's answers); set by the app, absent in tests. The
    // first-launch setup uses it; the settings keep "at next start".
    std::function<void(const std::string& tag)> applyLanguage;
    std::string languageAtStart;  // settings().language when the app started (the UI's language until a restart)
    std::string noticesFile;      // THIRD_PARTY_LICENSES: copyright lines, credits, where the sources are
    std::string changelogFile;    // CHANGELOG.md: what each version brought (Nouveautés)
    std::string licensesDir;      // resources/licenses: the manifest and the licence texts

    bool synchronous = false;  // test mode: network jobs run inline (deterministic screenshots)

    // One thread of its own for the long transfers (the update package), so that they never hold the pool the
    // pages and pictures need. stopTransfers() (when the app closes) waits up to 3 s for its job to end.
    core::WorkerPool& transfers();
    void stopTransfers();
    // Cancelled when the app closes (stopTransfers): for the long jobs of the transfer thread.
    const core::CancelToken& closing() const { return closing_; }

    // The videos the user queued (△ "Ajouter à la file" on a card): they play next, before "À suivre"; not kept
    // across a restart.
    std::vector<youtube::Video>& watchQueue() { return watchQueue_; }

    // The player's repeat button. Here and not in a player: each video of a list is a player of its own, and the
    // choice goes with the user from one to the next. Off again when the player is left; not kept across a restart.
    RepeatMode repeat = RepeatMode::Off;
    std::mt19937 random{std::random_device{}()};  // Shuffle's order (a test seeds it)
    bool repeatReplaying = false;  // Once: what plays is on its second time round
    void stopRepeat() {
        repeat = RepeatMode::Off;
        repeatReplaying = false;
    }

    // The ids of the videos played since Playtube started (rememberPlayed): what plays next by itself is not one
    // of them. Not kept across a restart.
    std::vector<std::string>& played() { return played_; }

    // DeArrow (setting `dearrow`, off by default): `ready` gets the video's title and thumbnail address on the main
    // thread, at once when known, else once asked (a video DeArrow has nothing for gets empty ones). Nothing is
    // asked while the setting is off. The last kMaxBrandings are kept in memory.
    struct Branding {
        std::string title;
        std::string thumbnail;
    };
    static constexpr std::size_t kMaxBrandings = 2000;
    void branding(const std::string& videoId, std::function<void(const Branding&)> ready);

    // Where videos were left (the profile's progress.json; in memory until setProgressFile)
    ProgressStore& progress() { return progress_; }
    void setProgressFile(const std::string& path) { progress_ = ProgressStore(path); }

    // Without a Google account: the channels followed and the videos watched, kept on the console (the profile's
    // library.json; in memory until setLibraryFile).
    LocalLibrary& library() { return library_; }
    void setLibraryFile(const std::string& path) { library_ = LocalLibrary(path); }
    // What is new in the subscriptions since the last visit of their tab (the dots), per profile (its news.json).
    // (main thread; what was noted for an account that is no longer the one signed in is forgotten first)
    NewsTracker& news();
    void setNewsFile(const std::string& path) {
        news_ = NewsTracker(path);
        newsSignedIn_.reset();
    }
    // The subscriptions' videos as just read, on the main thread: noted, and the tabs' dots drawn again.
    void noteSubscriptionsFeed(const youtube::VideoPage& page, bool signedIn);
    // Signed out, at start: the followed channels' feeds read in the background (kept as when the tab reads them).
    void refreshLocalNews();
    // Stops that reading (a video opens, the Subscriptions tab reads the feeds itself, the app closes).
    void stopLocalNews();
    // Follows or stops following a channel on the console, saved; the feed made of the channels is asked anew.
    bool followLocally(const LocalChannel& channel, bool follow);
    // A video that starts playing, signed out: it goes into the console's own history (setting localHistory).
    void rememberWatched(const youtube::Video& video);
    // A video YouTube refused leaves that history.
    void forgetWatched(const std::string& videoId);
    // Each followed channel's feed as it was last read, with when (any thread, under a lock): a channel is asked
    // again after kLocalFeedSeconds; until then, and when it does not answer, what was read stays.
    static constexpr std::int64_t kLocalFeedSeconds = 900;
    struct ChannelFeed {
        std::vector<youtube::FeedVideo> videos;
        std::int64_t at = 0;  // seconds since 1970
    };
    std::optional<ChannelFeed> channelFeed(const std::string& channelId) const;
    void setChannelFeed(const std::string& channelId, std::vector<youtube::FeedVideo> videos, std::int64_t now);

    // The first pages the tabs loaded, for kKeptSeconds: a tab opened again within that time shows them at once,
    // without asking YouTube (any thread, under a lock). Nothing is asked while nobody looks: no timer. Keys
    // are "home/...", kSubscriptionsKey, "library/<browseId>". What was kept for an account never shows for
    // another: a sign-in or a sign-out (noticed here, wherever it was done) drops everything.
    static constexpr std::int64_t kKeptSeconds = 600;
    // The subscriptions' first page, kept once for the home's row and the Subscriptions tab: they show the same
    // videos and note the same feed for the dots. The tab's channels (keptChannels) are ordered by it.
    static constexpr const char* kSubscriptionsKey = "subscriptions";
    std::optional<youtube::VideoPage> keptPage(const std::string& key) const;
    bool isKept(const std::string& key) const;  // keptPage() without the copy
    // `epoch` (keptEpoch() read before asking YouTube): a page that came back after a drop is not kept.
    void keepPage(const std::string& key, youtube::VideoPage page, std::optional<unsigned> epoch = {});
    std::optional<std::vector<youtube::Channel>> keptChannels() const;
    void keepChannels(std::vector<youtube::Channel> channels, std::optional<unsigned> epoch = {});
    // The keys starting with `prefix` ("" = all, the channels too; a "channels" prefix also clears the channels list).
    void dropKept(const std::string& prefix = {});
    // The home's rows, the subscriptions' page among them (a setting that changes the home, its ↻).
    void dropKeptHome();
    // A subscription the user changed, or the Subscriptions tab's ↻: its videos and its channels are asked again.
    void dropKeptSubscriptions();
    unsigned keptEpoch() const;

    // The header's logo of the settings: the YouTube logo fetched (YouTube's own file, never shipped with Playtube)
    // and drawn, or Playtube's; the text logo stays while it comes or when it cannot.
    std::string youtubeLogoUrl =
        "https://www.gstatic.com/youtube/img/branding/youtubelogo/svg/youtubelogo_dark.svg";
    void applyLogo();

    // The videos kept on the console (the Téléchargements tab): none until setDownloadsFolder.
    Downloads& downloads() { return *downloads_; }
    // <data>/downloads; the downloads' thread starts (inline in test mode), each file asked for with the quality
    // setting; `finished` on that thread when one ends. Once YouTube is started.
    void setDownloadsFolder(const std::string& folder, std::function<void(const Download&)> finished = {});

    // Software update: where the latest release is asked for, and the newer one found (checked at start).
    std::string updateUrl = kLatestReleaseUrl;
    std::optional<Release> update;
    // Its package on its way to /data/pkg (the banner on the cards and the row of À propos show the same).
    UpdateProgress updateProgress;
    bool updateChecked = false;
    // Asks GitHub once (again after a failure); `done` on the main thread afterwards.
    void checkForUpdate(std::function<void()> done = {});

private:
    std::string caFile_;
    net::HttpClient http_;
    std::string settingsPath_;
    Settings settings_;
    youtube::Account account_;
    std::unique_ptr<youtube::Client> youtube_;
    std::unique_ptr<youtube::Auth> auth_;
    std::unique_ptr<core::WorkerPool> transfers_;
    core::CancelToken closing_;
    ProgressStore progress_;
    LocalLibrary library_;
    NewsTracker news_;
    std::optional<bool> newsSignedIn_;    // the account state the noted feed belongs to (none: not asked yet)
    core::CancelToken localNewsToken_;    // the reading of refreshLocalNews
    mutable std::mutex feedMutex_;
    std::unordered_map<std::string, ChannelFeed> channelFeeds_;
    struct KeptPage {
        youtube::VideoPage page;
        std::int64_t at = 0;
    };
    // drops everything when the account changed since the last look (keptMutex_ held)
    void checkKeptAccount() const;
    mutable std::mutex keptMutex_;
    mutable std::unordered_map<std::string, KeptPage> kept_;
    mutable std::optional<std::vector<youtube::Channel>> keptChannels_;
    mutable std::int64_t keptChannelsAt_ = 0;
    mutable std::optional<bool> keptSignedIn_;
    mutable unsigned keptEpoch_ = 0;
    unsigned logoGeneration_ = 0;
    std::vector<youtube::Video> watchQueue_;
    std::vector<std::string> played_;
    std::unordered_map<std::string, Branding> brandings_;
    std::unordered_map<std::string, std::vector<std::function<void(const Branding&)>>> brandingWaiting_;
    // what the downloads' thread reads of the settings (copied on the main thread when they are saved)
    mutable std::mutex downloadSettingsMutex_;
    int downloadHeight_ = 1080;
    std::string downloadInvidious_;
    void copyDownloadSettings();
    // last: it goes first, its thread stopped before YouTube and the HTTP client it uses
    std::unique_ptr<Downloads> downloads_ = std::make_unique<Downloads>();
};

}  // namespace playtube::app
