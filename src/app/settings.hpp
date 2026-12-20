#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "ui/theme.hpp"

namespace playtube::app {

// The user's choices, kept in settings.json in the data folder.
constexpr int kPreloadWhole = -1;

// A row of the home: one of the three built-in ones (shown or not), or a search by topic.
enum class HomeRowKind { ForYou, History, Subscriptions, Topic };

struct HomeRow {
    HomeRowKind kind = HomeRowKind::Topic;
    std::string topic;  // a Topic's search, else empty
    bool on = true;     // a built-in row shown or not (a Topic is always on)
};

struct Settings {
    std::string accent = "white";  // id in ui::accentPalette()
    std::string language;                // UI language tag, "" = the console's
    std::vector<std::string> recentSearches;  // newest first, at most 8
    int maxHeight = 1080;                     // 360, 480, 720 or 1080
    bool sponsorBlock = true;
    std::vector<std::string> sponsorCategories = {"sponsor", "selfpromo", "interaction"};
    bool customTopics = false;            // false: the home shows the default topics of the UI language
    std::vector<HomeRow> homeRows;        // the user's rows of the home, in order (used when customTopics); at most
                                          // 12 topics
    std::string invidious;                // https address of an Invidious instance, "" = not used
    bool autoplay = true;                 // "Lecture automatique": the next video after a countdown
    int volume = 100;                     // the player's, 0 to 100
    std::string pictureFit = "fit";       // "fit", "fill" or "stretch"
    int pictureSize = 100;                // percent of the screen the picture may take, 80 to 100
    std::string subtitleSize = "normal";  // "small", "normal", "large" or "larger"
    bool subtitleBackground = false;      // a dark box behind the subtitles
    bool dislikes = true;                 // Return YouTube Dislike's counts in the player (it gets the video's id)
    // Pre-load: how far ahead the player reads, kept on the disk (minutes; 0: off, as before, a few minutes in
    // memory; kPreloadWhole: the whole video)
    int preloadMinutes = 0;
    bool dearrow = false;                 // DeArrow's titles and thumbnails on cards (it gets each video's id)
    bool shorts = true;                   // Shorts on the home, channels, feeds and suggestions (search keeps them)
    bool crashReports = true;             // after a crash, offer to report it (a QR code to a GitHub issue)
    std::int64_t crashSeen = 0;           // crash.txt up to here was already looked at
    bool setupDone = false;               // the first-launch setup was passed (or the install is older than it)
    bool localHistory = true;             // signed out: videos watched are listed on the console (Library)
    bool watchHistory = true;             // signed in: videos watched go into the account's YouTube history
    int speedPercent = 100;               // the playback speed last chosen in the player (50 to 200): kept for the next videos
    std::string captionLanguage;          // the subtitles last chosen in the player ("fr", "en"), "" none: kept too
    bool largeInterface = true;           // the cards' size: large (three across) or normal (four across)
    std::string logo = "playtube";        // the header's logo: "playtube", or "youtube" (fetched from YouTube)
};

// The player's scale of a subtitle size (1 for an unknown one).
double subtitleScale(const std::string& size);

// The SponsorBlock categories the settings offer, in their order.
const std::vector<std::string>& sponsorCategoryIds();
// "https://host[/path]" without trailing slash; "" for anything else.
std::string cleanInvidious(std::string address);
// For you (on), History (off), Subscriptions (on), then the topics.
std::vector<HomeRow> defaultHomeRows(const std::vector<std::string>& topics);
// A built-in row that the rows lack goes back after the built-in row that precedes it in the default order
// (the front for the first one).
void restoreBuiltIns(std::vector<HomeRow>& rows);
// The topics among the rows, in order.
std::vector<std::string> topicsOf(const std::vector<HomeRow>& rows);
// True when the rows already hold 12 topics (the built-in rows are not counted).
bool topicsFull(const Settings& settings);
// Adds a Topic row at the end (trimmed, not twice, at most 12 topics); true when added.
bool addTopic(Settings& settings, std::string topic);

// Missing file: defaults. Damaged file: renamed .bad, defaults. Unknown or invalid values: their defaults.
Settings loadSettings(const std::string& path);
bool saveSettings(const std::string& path, const Settings& settings);

// Trimmed; empty terms are ignored; a term already listed moves to the front; at most 8 are kept.
void addRecentSearch(Settings& settings, std::string term);

// The palette entry with this id, else the default (YouTube red).
const ui::AccentChoice& accentById(const std::string& id);

// The UI languages (tag of resources/i18n, name in that language), English first.
const std::vector<std::pair<std::string, std::string>>& uiLanguages();

}  // namespace playtube::app
