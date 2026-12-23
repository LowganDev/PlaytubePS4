#include "app/shell/session.hpp"

#include "app/shell/local_feed.hpp"

#include <algorithm>
#include <ctime>
#include <iterator>
#include <utility>

#include "app/shell/chrome.hpp"
#include "core/file_io.hpp"
#include "core/json.hpp"
#include "core/log.hpp"
#include "core/version.hpp"
#include "platform/platform.hpp"
#include "ui/application.hpp"

namespace playtube::app {

namespace {

constexpr std::size_t kMaxImageBytes = 8u * 1024u * 1024u;

}  // namespace

YoutubeLocale youtubeLocale(const std::string& uiLanguage) {
    static const std::pair<const char*, YoutubeLocale> table[] = {
        {"fr", {"fr", "FR"}}, {"de", {"de", "DE"}}, {"es", {"es", "ES"}}, {"pt", {"pt", "BR"}},
        {"cs", {"cs", "CZ"}}, {"tr", {"tr", "TR"}}, {"ru", {"ru", "RU"}}, {"uk", {"uk", "UA"}},
        {"vi", {"vi", "VN"}}, {"ar", {"ar", "SA"}}, {"ja", {"ja", "JP"}}, {"ko", {"ko", "KR"}}, {"zh-Hans", {"zh-CN", "SG"}},
        {"zh-Hant", {"zh-TW", "TW"}},
    };
    for (const auto& entry : table) {
        if (uiLanguage == entry.first) {
            return entry.second;
        }
    }
    // a system tag: "fr-FR", "fr_CA", "zh-TW"
    std::string tag = uiLanguage;
    std::replace(tag.begin(), tag.end(), '_', '-');
    const std::size_t dash = tag.find('-');
    const std::string language = tag.substr(0, dash);
    const std::string region = dash == std::string::npos ? std::string() : tag.substr(dash + 1);
    if (language == "zh") {
        if (region == "TW" || region == "HK" || region == "MO") {
            return {"zh-TW", region};
        }
        return {"zh-CN", region.empty() ? "SG" : region};
    }
    for (const auto& entry : table) {
        if (language == entry.first) {
            return {entry.second.hl, region.size() == 2 ? region : entry.second.gl};
        }
    }
    return {"en", region.size() == 2 ? region : "US"};
}

AppSession::AppSession(net::HttpConfig http, std::string settingsPath, std::string accountPath)
    : caFile_(http.caFile),
      http_(std::move(http)),
      settingsPath_(std::move(settingsPath)),
      account_(std::move(accountPath)) {
    if (!settingsPath_.empty()) {
        settings_ = loadSettings(settingsPath_);
    }
    account_.load();
    languageAtStart = settings_.language;
}

void AppSession::startYoutube(const std::string& uiLanguage, youtube::Endpoints endpoints) {
    const YoutubeLocale locale = youtubeLocale(uiLanguage);
    if (youtube_) {  // another language (the setup): worker threads may be inside the client, it is kept
        youtube_->setLocale(locale.hl, locale.gl);
        return;
    }
    youtube_ = std::make_unique<youtube::Client>(http_, endpoints, locale.hl, locale.gl);
    auth_ = std::make_unique<youtube::Auth>(http_, std::move(endpoints));
}

void AppSession::importPrevious(const std::string& oldConfigPath) {
    if (account_.lookedForOld()) {
        return;
    }
    account_.importFromOld(oldConfigPath);
    std::string text;
    if (core::readSmallFile(oldConfigPath, 1024 * 1024, text) != core::ReadStatus::Ok) {
        return;
    }
    const auto doc = core::json::Document::parse(text);
    if (!doc) {
        return;
    }
    const auto terms = core::json::strings(core::json::object(doc->root(), "setting"), "yt_search_history");
    Settings imported = settings_;
    for (const std::string& term : terms) {  // after the searches made here, in their order
        if (imported.recentSearches.size() >= 8) {
            break;
        }
        if (std::find(imported.recentSearches.begin(), imported.recentSearches.end(), term) ==
            imported.recentSearches.end()) {
            imported.recentSearches.push_back(term);
        }
    }
    if (imported.recentSearches != settings_.recentSearches) {
        settings_.recentSearches = std::move(imported.recentSearches);
        saveSettings();
    }
}

void AppSession::completeAccount() {
    if (!account_.signedIn() || !account_.name().empty()) {
        return;
    }
    submit([this] {
        const auto name =
            signedIn<std::string>([this](const std::string& token) { return youtube_->accountName(token); });
        if (name.ok()) {
            account_.setName(name.value());
        }
    });
}

std::int64_t AppSession::now() const { return static_cast<std::int64_t>(std::time(nullptr)); }

int AppSession::utcOffsetMinutes(std::int64_t utc) const {
    return fixedClock ? fixedUtcOffset : platform::utcOffsetMinutes(utc);
}

bool AppSession::saveSettings() {
    copyDownloadSettings();
    return !settingsPath_.empty() && app::saveSettings(settingsPath_, settings_);
}

void AppSession::submit(std::function<void()> job) {
    ui::Application* app = ui::Application::current();
    if (synchronous || app == nullptr) {
        job();
    } else {
        app->pool().submit(std::move(job));
    }
}

core::Result<std::string> AppSession::fetchImage(const std::string& url, const core::CancelToken& token) const {
    // a download's thumbnail, kept with it: read from the downloads' folder only
    constexpr char kLocal[] = "file://";
    if (url.rfind(kLocal, 0) == 0) {
        const std::string path = url.substr(sizeof(kLocal) - 1);
        const std::string folder = downloads_->available() ? downloads_->folder() + "/" : std::string();
        std::string bytes;
        if (folder.empty() || path.rfind(folder, 0) != 0 || path.find("..") != std::string::npos ||
            core::readSmallFile(path, kMaxImageBytes, bytes) != core::ReadStatus::Ok) {
            return core::makeError(core::ErrorKind::NotFound, "no such picture");
        }
        return bytes;
    }
    if (url.rfind("https://", 0) != 0) {
        return core::makeError(core::ErrorKind::BadResponse, "pictures are fetched over https only");
    }
    net::HttpRequest request;
    request.url = url;
    request.maxBodyBytes = kMaxImageBytes;
    auto response = http_.send(request, {}, token);
    if (!response.ok()) {
        return response.error();
    }
    if (response.value().status != 200) {
        return core::makeError(core::ErrorKind::BadResponse, "HTTP " + std::to_string(response.value().status));
    }
    return std::move(response.value().body);
}

AppSession::~AppSession() {
    downloads_->stop();
    stopTransfers();
}

void AppSession::copyDownloadSettings() {
    std::lock_guard<std::mutex> lock(downloadSettingsMutex_);
    downloadHeight_ = settings_.maxHeight;
    downloadInvidious_ = settings_.invidious;
}

void AppSession::setDownloadsFolder(const std::string& folder, std::function<void(const Download&)> finished) {
    downloads_->stop();
    copyDownloadSettings();
    downloads_ = std::make_unique<Downloads>(folder);
    downloads_->onFinished = std::move(finished);
    // the space free on the disk that holds the folder (the folder itself once made, its parent before)
    const std::string parent = folder.substr(0, folder.rfind('/'));
    downloads_->freeSpace = [folder, parent] {
        const long long free = core::freeBytes(folder);
        return free > 0 ? free : core::freeBytes(parent);
    };
    PF_LOG_INFO("downloads: %lld MB free", downloads_->freeSpace() / (1024 * 1024));
    downloads_->fetchImage = [this](const std::string& url, const core::CancelToken& cancel) {
        return fetchImage(url, cancel);
    };
    downloads_->forgetStreams = [this](const std::string& videoId) { youtube().forgetStreams(videoId); };
    downloads_->start(
        [this](const std::string& videoId, const core::CancelToken& cancel) {
            // the settings and YouTube read on the downloads' thread: the quality and the Invidious address are
            // copied when a download starts (a change applies to the next one)
            int height = 1080;
            std::string invidious;
            {
                std::lock_guard<std::mutex> lock(downloadSettingsMutex_);
                height = downloadHeight_;
                invidious = downloadInvidious_;
            }
            return youtube().streams(videoId, height, invidious, cancel);
        },
        http_, synchronous);
}

core::WorkerPool& AppSession::transfers() {
    if (!transfers_) {
        transfers_ = std::make_unique<core::WorkerPool>(1);
    }
    return *transfers_;
}

void AppSession::stopTransfers() {
    closing_.cancel();
    if (!transfers_) {
        return;
    }
    if (!transfers_->finish(std::chrono::seconds(3))) {
        // a transfer that does not hear its cancel: left running rather than waited for (the app is closing)
        PF_LOG_WARN("exit: a transfer still running after 3 s, left behind");
        static_cast<void>(transfers_.release());
        return;
    }
    transfers_.reset();
}

void AppSession::branding(const std::string& videoId, std::function<void(const Branding&)> ready) {
    if (!settings_.dearrow || videoId.empty() || !youtube_) {
        return;
    }
    const auto known = brandings_.find(videoId);
    if (known != brandings_.end()) {
        ready(known->second);
        return;
    }
    auto& waiting = brandingWaiting_[videoId];
    waiting.push_back(std::move(ready));
    if (waiting.size() > 1) {
        return;  // already asked
    }
    const youtube::Client* client = youtube_.get();
    const std::string id = videoId;
    const auto job = [client, id] {
        Branding out;
        auto answer = client->branding(id);
        if (answer.ok()) {
            out.title = answer.value().title;
            if (answer.value().thumbnailTime >= 0) {
                out.thumbnail = client->brandingThumbnail(id, answer.value().thumbnailTime);
            }
        } else {
            PF_LOG_DEBUG("dearrow: %s: %s", id.c_str(), answer.error().message.c_str());
        }
        return out;
    };
    const auto apply = [this, id](Branding found) {
        if (brandings_.size() >= kMaxBrandings) {
            brandings_.clear();
        }
        brandings_[id] = found;
        auto callbacks = std::move(brandingWaiting_[id]);
        brandingWaiting_.erase(id);
        for (const auto& callback : callbacks) {
            callback(found);
        }
    };
    ui::Application* app = ui::Application::current();
    if (synchronous || app == nullptr) {
        apply(job());
        return;
    }
    core::runAsync<Branding>(app->pool(), app->mainQueue(), job, apply, core::CancelToken{});
}

void AppSession::checkForUpdate(std::function<void()> done) {
    if (updateChecked || updateUrl.empty()) {
        if (done) {
            done();
        }
        return;
    }
    updateChecked = true;
    const net::HttpClient* http = &http_;
    const std::string url = updateUrl;
    const auto apply = [this, done](core::Result<Release> release) {
        if (release.ok() && newerVersion(release.value().version, core::version())) {
            PF_LOG_INFO("update: %s is available", release.value().version.c_str());
            update = release.value();
        } else if (!release.ok()) {
            PF_LOG_INFO("update: not checked: %s", release.error().message.c_str());
            updateChecked = false;  // asked again from the settings
        }
        if (ui::Application* current = ui::Application::current()) {
            current->requestRedraw();  // the settings tab's dot
        }
        if (done) {
            done();
        }
    };
    ui::Application* app = ui::Application::current();
    if (synchronous || app == nullptr) {
        apply(fetchLatestRelease(*http, url));
        return;
    }
    core::runAsync<core::Result<Release>>(app->pool(), app->mainQueue(),
                                          [http, url] { return fetchLatestRelease(*http, url); }, apply,
                                          core::CancelToken{});
}

void AppSession::applyLogo() {
    ++logoGeneration_;
    if (settings_.logo != "youtube" || youtubeLogoUrl.empty()) {
        setLogoPicture(nullptr);
        return;
    }
    const unsigned generation = logoGeneration_;
    const net::HttpClient* http = &http_;
    const std::string url = youtubeLogoUrl;
    const int height = static_cast<int>(ui::theme().fontLogo);  // read here: the theme belongs to the main thread
    const auto job = [http, url, height]() -> std::shared_ptr<const ui::SvgPicture> {
        if (url.rfind("https://", 0) != 0) {
            return nullptr;
        }
        net::HttpRequest request;
        request.url = url;
        request.maxBodyBytes = 64 * 1024;
        const auto response = http->send(request);
        if (!response.ok() || response.value().status != 200) {
            PF_LOG_INFO("logo: not fetched: %s",
                        response.ok() ? ("HTTP " + std::to_string(response.value().status)).c_str()
                                      : response.error().message.c_str());
            return nullptr;
        }
        auto picture = ui::rasterizeSvg(response.value().body, height);
        if (!picture) {
            PF_LOG_INFO("logo: not drawn (its file changed?)");
            return nullptr;
        }
        return std::make_shared<const ui::SvgPicture>(std::move(*picture));
    };
    const auto apply = [this, generation](std::shared_ptr<const ui::SvgPicture> picture) {
        if (generation == logoGeneration_ && settings_.logo == "youtube") {
            setLogoPicture(std::move(picture));
            if (ui::Application* app = ui::Application::current()) {
                app->requestRedraw();
            }
        }
    };
    ui::Application* app = ui::Application::current();
    if (synchronous || app == nullptr) {
        apply(job());
        return;
    }
    core::runAsync<std::shared_ptr<const ui::SvgPicture>>(app->pool(), app->mainQueue(), job, apply,
                                                          core::CancelToken{});
}

bool AppSession::followLocally(const LocalChannel& channel, bool follow) {
    bool done = true;
    if (follow) {
        done = library_.follow(channel);
    } else {
        library_.unfollow(channel.id);
    }
    library_.save();
    return done;
}

void AppSession::rememberWatched(const youtube::Video& video) {
    if (account_.signedIn() || !settings_.localHistory) {
        return;
    }
    library_.addWatched(video, now());
    library_.save();
}

void AppSession::forgetWatched(const std::string& videoId) {
    library_.forgetWatched(videoId);
    library_.save();
}

std::optional<AppSession::ChannelFeed> AppSession::channelFeed(const std::string& channelId) const {
    std::lock_guard<std::mutex> lock(feedMutex_);
    const auto found = channelFeeds_.find(channelId);
    return found == channelFeeds_.end() ? std::nullopt : std::optional<ChannelFeed>(found->second);
}

void AppSession::setChannelFeed(const std::string& channelId, std::vector<youtube::FeedVideo> videos, std::int64_t now) {
    std::lock_guard<std::mutex> lock(feedMutex_);
    if (channelFeeds_.size() >= 2 * LocalLibrary::kMaxChannels) {
        channelFeeds_.clear();  // (channels followed and dropped over a long session)
    }
    channelFeeds_[channelId] = {std::move(videos), now};
}

void AppSession::checkKeptAccount() const {
    const bool signedIn = account_.signedIn();
    if (keptSignedIn_ && *keptSignedIn_ != signedIn) {
        kept_.clear();
        keptChannels_.reset();
        ++keptEpoch_;
    }
    keptSignedIn_ = signedIn;
}

unsigned AppSession::keptEpoch() const {
    std::lock_guard<std::mutex> lock(keptMutex_);
    checkKeptAccount();
    return keptEpoch_;
}

std::optional<youtube::VideoPage> AppSession::keptPage(const std::string& key) const {
    std::lock_guard<std::mutex> lock(keptMutex_);
    checkKeptAccount();
    const auto found = kept_.find(key);
    if (found == kept_.end()) {
        return std::nullopt;
    }
    const std::int64_t age = clockNow() - found->second.at;
    return age >= 0 && age < kKeptSeconds ? std::optional<youtube::VideoPage>(found->second.page) : std::nullopt;
}

bool AppSession::isKept(const std::string& key) const {
    std::lock_guard<std::mutex> lock(keptMutex_);
    checkKeptAccount();
    const auto found = kept_.find(key);
    if (found == kept_.end()) {
        return false;
    }
    const std::int64_t age = clockNow() - found->second.at;
    return age >= 0 && age < kKeptSeconds;
}

void AppSession::keepPage(const std::string& key, youtube::VideoPage page, std::optional<unsigned> epoch) {
    std::lock_guard<std::mutex> lock(keptMutex_);
    checkKeptAccount();
    if (epoch && *epoch != keptEpoch_) {
        return;  // asked before a sign-in, a sign-out or a drop: not for what is shown now
    }
    kept_[key] = {std::move(page), clockNow()};
}

std::optional<std::vector<youtube::Channel>> AppSession::keptChannels() const {
    std::lock_guard<std::mutex> lock(keptMutex_);
    checkKeptAccount();
    const std::int64_t age = clockNow() - keptChannelsAt_;
    return keptChannels_ && age >= 0 && age < kKeptSeconds ? keptChannels_ : std::nullopt;
}

void AppSession::keepChannels(std::vector<youtube::Channel> channels, std::optional<unsigned> epoch) {
    std::lock_guard<std::mutex> lock(keptMutex_);
    checkKeptAccount();
    if (epoch && *epoch != keptEpoch_) {
        return;
    }
    keptChannels_ = std::move(channels);
    keptChannelsAt_ = clockNow();
}

void AppSession::dropKept(const std::string& prefix) {
    std::lock_guard<std::mutex> lock(keptMutex_);
    checkKeptAccount();
    ++keptEpoch_;
    for (auto it = kept_.begin(); it != kept_.end();) {
        it = it->first.compare(0, prefix.size(), prefix) == 0 ? kept_.erase(it) : std::next(it);
    }
    if (prefix.empty() || prefix.rfind("channels", 0) == 0) {  // the Subscriptions tab's channels are kept apart
        keptChannels_.reset();
    }
}

void AppSession::dropKeptHome() {
    dropKept("home/");
    dropKept(kSubscriptionsKey);
}

void AppSession::dropKeptSubscriptions() {
    dropKept(kSubscriptionsKey);
    dropKept("channels");
}

NewsTracker& AppSession::news() {
    const bool signedIn = account_.signedIn();
    if (newsSignedIn_ && *newsSignedIn_ != signedIn) {
        news_.forgetFeed();
    }
    newsSignedIn_ = signedIn;
    return news_;
}

void AppSession::stopLocalNews() { localNewsToken_.cancel(); }

void AppSession::noteSubscriptionsFeed(const youtube::VideoPage& page, bool signedIn) {
    if (signedIn != account_.signedIn()) {
        return;  // read for an account that left meanwhile
    }
    // Shorts hidden: no card of theirs shows, so none of them is new
    std::vector<youtube::Video> shown;
    for (const youtube::Video& video : page.items) {
        if (!video.isShort || settings_.shorts) {
            shown.push_back(video);
        }
    }
    const unsigned before = news().generation();
    news().noteFeed(shown);
    if (news().generation() != before) {
        if (ui::Application* app = ui::Application::current()) {
            app->root().markDirty();  // the tabs' dots, wherever they are
            app->requestRedraw();
        }
    }
}

void AppSession::refreshLocalNews() {
    if (account_.signedIn() || library_.channels().empty()) {
        return;
    }
    const First first = localSubscriptionsFeed(*this);
    localNewsToken_.cancel();  // one reading at a time
    localNewsToken_ = core::CancelToken{};
    const core::CancelToken cancel = localNewsToken_;
    const auto done = [this](core::Result<youtube::VideoPage> page) {
        if (page.ok()) {
            noteSubscriptionsFeed(page.value(), false);
        }
    };
    ui::Application* app = ui::Application::current();
    if (synchronous || app == nullptr) {
        done(first(cancel));
        return;
    }
    core::runAsync<core::Result<youtube::VideoPage>>(app->pool(), app->mainQueue(),
                                                    [first, cancel] { return first(cancel); }, done, cancel);
}

}  // namespace playtube::app
