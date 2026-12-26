#pragma once

#include <functional>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "app/shell/nav_bar.hpp"
#include "app/shell/screen.hpp"
#include "app/shell/session.hpp"
#include "ui/application.hpp"
#include "youtube/models.hpp"

namespace playtube::app {

// The screen of a tab of the navigation bar (it replaces the whole stack).
std::unique_ptr<ui::Screen> makeTab(AppSession& session, Tab tab);
// Accueil: the signed-in feeds, then a row per home topic.
std::unique_ptr<ui::Screen> makeHome(AppSession& session);
// Recherche: the field, recent searches, results with more pages; a pasted link plays the video.
std::unique_ptr<ui::Screen> makeSearch(AppSession& session);

// Abonnements: a row of the subscribed channels (signed out, those followed on the console), then their videos.
std::unique_ptr<ui::Screen> makeSubscriptions(AppSession& session);
// Bibliothèque: history and "watch later" (signed in).
std::unique_ptr<ui::Screen> makeLibrary(AppSession& session);
// Téléchargements: the videos kept on the console, with how far each got.
std::unique_ptr<ui::Screen> makeDownloads(AppSession& session);
// The message shown when a download ends: done, short of room, or failed (the title without its emoji, which the
// fonts do not draw).
std::string downloadEndedText(const Download& d);
// "Connectez-vous pour …" and a "Se connecter" button that comes back to `tab` once signed in (the focus stays on
// the tab).
void addSignInInvitation(ShellScreen& screen, ui::Box& column, const std::string& text, Tab tab);

// The default home topics in the UI language.
std::vector<std::string> defaultTopics();
// The rows of the home (the user's, else the defaults).
std::vector<HomeRow> homeRows(const AppSession& session);
// The topics among them.
std::vector<std::string> homeTopics(const AppSession& session);

// A channel's page (pushed).
// channelName: what the opener knows of it (the dot of a channel followed by name), else the page tells it
void openChannel(AppSession& session, const std::string& channelId, const std::string& channelName = {});
// Every channel of the Subscriptions tab's row on one page (pushed), in the order given; it asks YouTube nothing.
// `local`: they are those followed on the console (one no longer followed leaves the page), not the account's.
void openChannels(AppSession& session, std::vector<youtube::Channel> channels, bool local);
// The channel of a video (□ on a card); asks YouTube for it when the card does not carry it.
void openChannelOf(ShellScreen& screen, const youtube::Video& video);

// Sign-in by code (pushed); `done` runs once signed in, after the screen closed.
void openSignIn(AppSession& session, std::function<void()> done);

// Just signed in, with channels followed on the console: asks whether to add them to the account's subscriptions
// or to keep them on the console only (they stay there either way, found again after signing out). The console's
// own history is never sent. Nothing shows when no channel is followed.
void offerLocalSubscriptions(AppSession& session);
// Subscribes the account to `channels`, one after the other (`pauseMs` apart); answers how many were added.
// Blocking; stops at the first refusal that is not about one channel (signed out, no network).
int addSubscriptions(AppSession& session, const std::vector<std::string>& channels, int pauseMs,
                     const core::CancelToken& cancel = {});

// Plays a video: the player screen is pushed.
void openVideo(AppSession& session, const std::string& videoId);
// The videos of a playlist, in order: plays queue[index], then the ones after it ("À suivre").
using Queue = std::shared_ptr<const std::vector<youtube::Video>>;
void openQueue(AppSession& session, Queue queue, std::size_t index);
// What a list plays by itself (its next video, where the repeat goes, what Shuffle mixes): not a live, nor a video
// with no id, nor a Short when they are hidden.
bool playsInList(const youtube::Video& video, bool shortsShown);
// The same videos in an order drawn from `random`.
std::vector<youtube::Video> shuffled(std::vector<youtube::Video> videos, std::mt19937& random);
std::unique_ptr<ui::Screen> makePlayer(AppSession& session, const std::string& videoId, Queue queue = nullptr,
                                       std::size_t index = 0, bool shorts = false);
// Adds a video to the watch queue (not twice) and says so.
void addToQueue(AppSession& session, const youtube::Video& video);
// Shorts: plays queue[index] upright; ↑ / ↓ the previous / next Short of the queue, △ the menu; a Short loops.
void openShorts(AppSession& session, Queue queue, std::size_t index);

// A playlist's page (pushed): its title and size, "Tout lire", its videos with more pages.
void openPlaylist(AppSession& session, const youtube::Video& playlist);
// A channel's playlists (pushed).
void openChannelPlaylists(AppSession& session, const std::string& channelId, const std::string& channelName);

// The first-launch setup (also from the settings): language, account or none, home topics, a page of choices;
// every step can be skipped. Finished or skipped: settings.setupDone is saved and the home replaces it.
std::unique_ptr<ui::Screen> makeSetup(AppSession& session);

// The Settings tab: the six categories' cards (makeSettingsPage(session, SettingsPage::Cards)).
std::unique_ptr<ui::Screen> makeSettings(AppSession& session);
// The settings' pages: the tab with the six categories' cards, or one category's rows (pushed over the tab).
enum class SettingsPage { Cards, Display, Playback, HomeVideos, SponsorBlock, Account, About };
std::unique_ptr<ui::Screen> makeSettingsPage(AppSession& session, SettingsPage page);
// A category card's name: its style, and the width it has on its card (two lines at most).
ui::FontStyle categoryNameStyle();
constexpr float kCategoryNameWidth = 512;
// The SponsorBlock categories to skip (pushed from the settings).
std::unique_ptr<ui::Screen> makeSponsorCategories(AppSession& session);
// The home topics: add, remove, reorder (pushed from the settings).
std::unique_ptr<ui::Screen> makeTopics(AppSession& session);
// The third-party licences (session.licensesDir), scrolling.
std::unique_ptr<ui::Screen> makeLicenses(AppSession& session);
// Nouveautés: what each version brought, from the changelog shipped with Playtube.
std::unique_ptr<ui::Screen> makeWhatsNew(AppSession& session);

}  // namespace playtube::app
