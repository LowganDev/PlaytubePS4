#include <cctype>
#include "youtube/playback.hpp"
#include "app/settings.hpp"

#include <algorithm>
#include <cstdio>

#include "core/file_io.hpp"
#include "core/log.hpp"
#include "core/strings.hpp"
#include "core/utf.hpp"
#include "core/json.hpp"

namespace playtube::app {

namespace {

constexpr std::size_t kMaxFileBytes = 64 * 1024;
constexpr std::size_t kMaxRecent = 8;
constexpr std::size_t kMaxTermBytes = 200;
constexpr std::size_t kMaxTopics = 12;
constexpr std::size_t kMaxTopicBytes = 60;

bool knownAccent(const std::string& id) {
    const auto& palette = ui::accentPalette();
    return std::any_of(palette.begin(), palette.end(), [&](const ui::AccentChoice& c) { return id == c.id; });
}

bool builtIn(const HomeRow& row) { return row.kind != HomeRowKind::Topic; }

bool defaultOn(HomeRowKind kind) { return kind != HomeRowKind::History; }

const char* kindName(HomeRowKind kind) {
    switch (kind) {
        case HomeRowKind::ForYou: return "forYou";
        case HomeRowKind::History: return "history";
        case HomeRowKind::Subscriptions: return "subscriptions";
        case HomeRowKind::Topic: break;
    }
    return "";
}

}  // namespace

// A built-in row that the saved rows lack goes back after the built-in row that precedes it in the default order
// (the front for the first one).
void restoreBuiltIns(std::vector<HomeRow>& rows) {
    const HomeRowKind order[] = {HomeRowKind::ForYou, HomeRowKind::History, HomeRowKind::Subscriptions};
    std::size_t after = 0;  // where the previous built-in row of the default order ended up, plus one
    for (const HomeRowKind kind : order) {
        const auto found = std::find_if(rows.begin(), rows.end(), [kind](const HomeRow& r) { return r.kind == kind; });
        if (found != rows.end()) {
            after = static_cast<std::size_t>(found - rows.begin()) + 1;
            continue;
        }
        rows.insert(rows.begin() + static_cast<std::ptrdiff_t>(after), HomeRow{kind, "", defaultOn(kind)});
        ++after;
    }
}

Settings loadSettings(const std::string& path) {
    Settings settings;
    std::string text;
    switch (core::readSmallFile(path, kMaxFileBytes, text)) {
    case core::ReadStatus::Missing:
        return settings;
    case core::ReadStatus::Failed:
        PF_LOG_WARN("cannot read %s: default settings", path.c_str());
        return settings;
    case core::ReadStatus::Ok:
        break;
    }
    const auto doc = core::json::Document::parse(text);
    if (!doc || !yyjson_is_obj(doc->root())) {
        PF_LOG_WARN("%s is damaged: kept as .bad, default settings", path.c_str());
        std::rename(path.c_str(), (path + ".bad").c_str());
        return settings;
    }
    yyjson_val* root = doc->root();
    // an install from before the first-launch setup has its settings already: it is not shown one
    settings.setupDone = core::json::boolean(root, "setupDone", true);
    const std::string accent = core::json::string(root, "accent");
    if (knownAccent(accent)) {
        settings.accent = accent;
    }
    settings.language = core::json::string(root, "language");
    for (const std::string& term : core::json::strings(root, "recentSearches")) {
        if (settings.recentSearches.size() < kMaxRecent && !core::trimmed(term).empty()) {
            settings.recentSearches.emplace_back(core::utf8Prefix(term, kMaxTermBytes));
        }
    }
    const std::int64_t height = core::json::integer(root, "maxHeight", settings.maxHeight);
    if (height == 360 || height == 480 || height == 720 || height == 1080) {
        settings.maxHeight = static_cast<int>(height);
    }
    settings.sponsorBlock = core::json::boolean(root, "sponsorBlock", settings.sponsorBlock);
    if (core::json::array(root, "sponsorCategories") != nullptr) {
        settings.sponsorCategories.clear();
        for (const std::string& id : sponsorCategoryIds()) {
            const auto chosen = core::json::strings(root, "sponsorCategories");
            if (std::find(chosen.begin(), chosen.end(), id) != chosen.end()) {
                settings.sponsorCategories.push_back(id);
            }
        }
    }
    if (yyjson_val* rows = core::json::array(root, "homeRows")) {
        settings.customTopics = true;
        std::size_t at = 0;
        std::size_t most = 0;
        yyjson_val* entry = nullptr;
        yyjson_arr_foreach(rows, at, most, entry) {
            const std::string name = core::json::string(entry, "row");
            if (name.empty()) {
                addTopic(settings, core::json::string(entry, "topic"));
                continue;
            }
            for (const HomeRowKind kind : {HomeRowKind::ForYou, HomeRowKind::History, HomeRowKind::Subscriptions}) {
                const bool seen = std::any_of(settings.homeRows.begin(), settings.homeRows.end(),
                                              [kind](const HomeRow& r) { return r.kind == kind; });
                if (name == kindName(kind) && !seen) {  // a repeated or unknown one is dropped
                    settings.homeRows.push_back(HomeRow{kind, "", core::json::boolean(entry, "on", defaultOn(kind))});
                }
            }
        }
        restoreBuiltIns(settings.homeRows);
    } else if (core::json::array(root, "homeTopics") != nullptr) {  // before 1.8
        settings.customTopics = true;
        settings.homeRows = defaultHomeRows({});
        for (const std::string& topic : core::json::strings(root, "homeTopics")) {
            addTopic(settings, topic);
        }
    }
    settings.invidious = cleanInvidious(core::json::string(root, "invidious"));
    settings.autoplay = core::json::boolean(root, "autoplay", settings.autoplay);
    const std::int64_t volume = core::json::integer(root, "volume", 100);
    settings.volume = volume >= 0 && volume <= 100 ? static_cast<int>(volume) : 100;
    const std::string fit = core::json::string(root, "pictureFit");
    if (fit == "fit" || fit == "fill" || fit == "stretch") {
        settings.pictureFit = fit;
    }
    const std::int64_t size = core::json::integer(root, "pictureSize", 100);
    settings.pictureSize = size >= 80 && size <= 100 ? static_cast<int>(size) : 100;
    const std::string subtitleSize = core::json::string(root, "subtitleSize");
    if (subtitleSize == "small" || subtitleSize == "normal" || subtitleSize == "large" || subtitleSize == "larger") {
        settings.subtitleSize = subtitleSize;
    }
    settings.subtitleBackground = core::json::boolean(root, "subtitleBackground", false);
    settings.dislikes = core::json::boolean(root, "dislikes", true);
    settings.watchHistory = core::json::boolean(root, "watchHistory", true);
    settings.localHistory = core::json::boolean(root, "localHistory", true);
    settings.crashReports = core::json::boolean(root, "crashReports", true);
    settings.crashSeen = std::max<std::int64_t>(0, core::json::integer(root, "crashSeen", 0));
    settings.shorts = core::json::boolean(root, "shorts", true);
    settings.dearrow = core::json::boolean(root, "dearrow", false);
    const std::int64_t preload = core::json::integer(root, "preloadMinutes", 0);
    settings.preloadMinutes = preload == 10 || preload == 30 || preload == kPreloadWhole ? static_cast<int>(preload) : 0;
    settings.largeInterface = core::json::boolean(root, "largeInterface", true);
    const int speed = static_cast<int>(core::json::integer(root, "speedPercent", 100));
    for (const double known : youtube::playbackSpeeds()) {  // only a speed the player offers
        if (static_cast<int>(known * 100 + 0.5) == speed) {
            settings.speedPercent = speed;
        }
    }
    const std::string caption = core::json::string(root, "captionLanguage");
    const bool plain = std::all_of(caption.begin(), caption.end(), [](unsigned char c) {
        return std::isalnum(c) != 0 || c == '-' || c == '_';
    });
    if (caption.size() <= 24 && plain) {  // a language tag, nothing else
        settings.captionLanguage = caption;
    }
    if (core::json::string(root, "logo") == "youtube") {
        settings.logo = "youtube";
    }
    return settings;
}

bool saveSettings(const std::string& path, const Settings& settings) {
    core::json::Writer writer;
    writer.object();
    writer.key("version").value(1);
    writer.key("accent").value(settings.accent);
    writer.key("language").value(settings.language);
    writer.key("recentSearches").array();
    for (const std::string& term : settings.recentSearches) {
        writer.value(term);
    }
    writer.end();
    writer.key("maxHeight").value(settings.maxHeight);
    writer.key("sponsorBlock").value(settings.sponsorBlock);
    writer.key("sponsorCategories").array();
    for (const std::string& id : settings.sponsorCategories) {
        writer.value(id);
    }
    writer.end();
    if (settings.customTopics) {
        writer.key("homeRows").array();
        for (const HomeRow& row : settings.homeRows) {
            writer.object();
            if (builtIn(row)) {
                writer.key("row").value(kindName(row.kind));
                writer.key("on").value(row.on);
            } else {
                writer.key("topic").value(row.topic);
            }
            writer.end();
        }
        writer.end();
        writer.key("homeTopics").array();  // what a Playtube before 1.8 reads
        for (const std::string& topic : topicsOf(settings.homeRows)) {
            writer.value(topic);
        }
        writer.end();
    }
    writer.key("invidious").value(settings.invidious);
    writer.key("autoplay").value(settings.autoplay);
    writer.key("volume").value(settings.volume);
    writer.key("pictureFit").value(settings.pictureFit);
    writer.key("pictureSize").value(settings.pictureSize);
    writer.key("subtitleSize").value(settings.subtitleSize);
    writer.key("subtitleBackground").value(settings.subtitleBackground);
    writer.key("dislikes").value(settings.dislikes);
    writer.key("watchHistory").value(settings.watchHistory);
    writer.key("setupDone").value(settings.setupDone);
    writer.key("localHistory").value(settings.localHistory);
    writer.key("crashReports").value(settings.crashReports);
    writer.key("crashSeen").value(settings.crashSeen);
    writer.key("shorts").value(settings.shorts);
    writer.key("dearrow").value(settings.dearrow);
    writer.key("preloadMinutes").value(static_cast<std::int64_t>(settings.preloadMinutes));
    writer.key("largeInterface").value(settings.largeInterface);
    writer.key("speedPercent").value(settings.speedPercent);
    writer.key("captionLanguage").value(settings.captionLanguage);
    writer.key("logo").value(settings.logo);
    writer.end();
    return core::writeFileAtomic(path, writer.str());
}

void addRecentSearch(Settings& settings, std::string term) {
    term = std::string(core::utf8Prefix(core::trimmed(term), kMaxTermBytes));
    if (term.empty()) {
        return;
    }
    auto& list = settings.recentSearches;
    list.erase(std::remove(list.begin(), list.end(), term), list.end());
    list.insert(list.begin(), std::move(term));
    if (list.size() > kMaxRecent) {
        list.resize(kMaxRecent);
    }
}

const std::vector<std::string>& sponsorCategoryIds() {
    static const std::vector<std::string> ids = {"sponsor", "selfpromo", "interaction",
                                                 "intro",   "outro",     "music_offtopic"};
    return ids;
}

std::string cleanInvidious(std::string address) {
    address = std::string(core::trimmed(address));
    while (!address.empty() && address.back() == '/') {
        address.pop_back();
    }
    const std::string scheme = "https://";
    if (address.size() <= scheme.size() || address.size() > 200 || core::asciiLower(address.substr(0, 8)) != scheme ||
        address.find_first_of(" \t\r\n\"?#@\\") != std::string::npos || address[scheme.size()] == '/') {
        return {};
    }
    return scheme + address.substr(scheme.size());  // the requests join "/api/v1/…" to it
}

std::vector<HomeRow> defaultHomeRows(const std::vector<std::string>& topics) {
    std::vector<HomeRow> rows = {{HomeRowKind::ForYou, "", true},
                                 {HomeRowKind::History, "", false},
                                 {HomeRowKind::Subscriptions, "", true}};
    for (const std::string& topic : topics) {
        rows.push_back(HomeRow{HomeRowKind::Topic, topic, true});
    }
    return rows;
}

std::vector<std::string> topicsOf(const std::vector<HomeRow>& rows) {
    std::vector<std::string> topics;
    for (const HomeRow& row : rows) {
        if (!builtIn(row)) {
            topics.push_back(row.topic);
        }
    }
    return topics;
}

bool topicsFull(const Settings& settings) { return topicsOf(settings.homeRows).size() >= kMaxTopics; }

bool addTopic(Settings& settings, std::string topic) {
    topic = std::string(core::utf8Prefix(core::trimmed(topic), kMaxTopicBytes));
    const auto topics = topicsOf(settings.homeRows);
    if (topic.empty() || topics.size() >= kMaxTopics ||
        std::find(topics.begin(), topics.end(), topic) != topics.end()) {
        return false;
    }
    settings.homeRows.push_back(HomeRow{HomeRowKind::Topic, std::move(topic), true});
    settings.customTopics = true;
    return true;
}

const ui::AccentChoice& accentById(const std::string& id) {
    for (const ui::AccentChoice& choice : ui::accentPalette()) {
        if (id == choice.id) {
            return choice;
        }
    }
    return ui::accentPalette().front();
}

const std::vector<std::pair<std::string, std::string>>& uiLanguages() {
    static const std::vector<std::pair<std::string, std::string>> languages = {
        {"en", "English"},
        {"fr", "Fran\xC3\xA7" "ais"},
        {"de", "Deutsch"},
        {"es", "Espa\xC3\xB1ol"},
        {"pt", "Portugu\xC3\xAAs"},
        {"cs", "\xC4\x8C" "e\xC5\xA1tina"},
        {"tr", "T\xC3\xBCrk\xC3\xA7" "e"},
        {"ru", "\xD0\xA0\xD1\x83\xD1\x81\xD1\x81\xD0\xBA\xD0\xB8\xD0\xB9"},
        {"uk", "\xD0\xA3\xD0\xBA\xD1\x80\xD0\xB0\xD1\x97\xD0\xBD\xD1\x81\xD1\x8C\xD0\xBA\xD0\xB0"},
        {"vi", "Ti\xE1\xBA\xBFng Vi\xE1\xBB\x87t"},
        {"ar", "\xD8\xA7\xD9\x84\xD8\xB9\xD8\xB1\xD8\xA8\xD9\x8A\xD8\xA9"},
        {"ja", "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E"},
        {"ko", "\xED\x95\x9C\xEA\xB5\xAD\xEC\x96\xB4"},
        {"zh-Hans", "\xE7\xAE\x80\xE4\xBD\x93\xE4\xB8\xAD\xE6\x96\x87"},
        {"zh-Hant", "\xE7\xB9\x81\xE9\xAB\x94\xE4\xB8\xAD\xE6\x96\x87"},
    };
    return languages;
}

double subtitleScale(const std::string& size) {
    return size == "small" ? 0.75 : size == "large" ? 1.25 : size == "larger" ? 1.5 : 1.0;
}

}  // namespace playtube::app
