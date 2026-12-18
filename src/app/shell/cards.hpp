#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "app/shell/session.hpp"
#include "ui/box.hpp"
#include "ui/image_view.hpp"
#include "ui/label.hpp"
#include "ui/list.hpp"
#include "youtube/models.hpp"

namespace playtube::app {

// A video card: the 400x225 thumbnail with its duration (or "EN DIRECT") in the corner, the title on two lines,
// the channel, then the views and the date.
// `compact`: the normal size whatever the setting.
ui::Size videoCardSize(bool compact = false);
// The cards' size, the "interface size" setting: large (the default: three cards across the screen, one row and the
// top of the next, as on a TV) or normal (four across). Screens built afterwards use it.
void setLargeCards(bool large);
bool largeCards();

// "1,2 M de vues · il y a 3 jours" (either part may be missing).
std::string videoMeta(const youtube::Video& video);

// How much of a video was watched here (0 to 100, -1 never): the session's progress store, set once by the app.
using ProgressLookup = std::function<int(const std::string& videoId)>;
void setProgressLookup(ProgressLookup lookup);

// What pressing a Short does: the Shorts player on that Short, with the other Shorts of the same list around it
// (set once by the app).
using ShortsOpener = std::function<void(std::vector<youtube::Video> shorts, std::size_t index)>;
void setShortsOpener(ShortsOpener opener);

// DeArrow on a card (set once by the app): `ready` gets the video's title and thumbnail address when DeArrow has
// them (on the main thread, at once or later); nothing when the setting is off.
using BrandingSource = std::function<void(const std::string& videoId,
                                          std::function<void(const std::string& title, const std::string& thumbnail)>)>;
void setBrandingSource(BrandingSource source);

// △ on a video card: adds the video to the queue (set once by the app; none: △ does nothing).
using QueueAdder = std::function<void(const youtube::Video& video)>;
void setQueueAdder(QueueAdder adder);

// A dot of the accent with a dark ring: something new since the last visit (a video, a channel). Named "new dot".
class NewDot : public ui::View {
public:
    static constexpr float kSize = 20;
    NewDot();
    void draw(NVGcontext* vg) const override;
};

// The red bar along the bottom of a thumbnail: the part watched (YouTube's or Playtube's own, the larger).
class WatchedBar : public ui::View {
public:
    WatchedBar();
    void set(int percent);  // -1 hides it
    void draw(NVGcontext* vg) const override;

private:
    int percent_ = -1;
};

// Focused, the card steps into the light: it grows to 1.07 and rises 6 px around its picture's centre, with a
// glow of the accent under it and an outline.
class VideoCard : public ui::Box {
public:
    // channelButton false: □ does nothing (on the channel's own page); compact: the normal size whatever the setting;
    // optionsLabel: what △ is called when it does something else than queue the video (onQueue is then its action)
    explicit VideoCard(bool channelButton = true, bool compact = false, std::string optionsLabel = {});
    ~VideoCard() override;
    void show(const youtube::Video& video);
    // A group of downloads in place of a video: its first three videos' pictures and a folder mark in four squares,
    // its name, and `meta` under it ("3 vidéos · 1,2 Go"). △ is then always onQueue.
    void showGroup(const std::string& name, const std::vector<std::string>& pictures, const std::string& meta);
    // the line under the channel, in place of the views and the date (a download's progress)
    void setMeta(const std::string& text);
    // A dialog opened from this card (its options): the card keeps its focused look while the dialog has the
    // focus, instead of stepping back and forth; the look follows the focus again once it comes back.
    void keepFocusLook() { keepLook_ = true; }
    float focusLook() const { return focus_; }  // 0 at rest to 1 focused (for tests)
    std::function<void()> onPress;
    std::function<void()> onChannel;  // □
    std::function<void()> onQueue;    // △
    void onFocusChanged(bool focused) override;
    void draw(NVGcontext* vg) const override;

private:
    float focus_ = 0;
    bool keepLook_ = false;
    void refreshWatched() const;
    void askBranding(const youtube::Video& video);
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);  // DeArrow's answers come after a card may be gone
    bool group_ = false;      // it shows a group of downloads (showGroup)
    bool queueable_ = false;  // a video (not a live, a playlist or a channel): △ queues it
    std::string videoId_;     // a watchable video's id: its bar follows Playtube's progress
    int youtubePercent_ = -1;
    mutable int watchedPercent_ = -2;
    ui::ImageView* image_;
    NewDot* newDot_;  // top left of the picture: new in the subscriptions
    ui::Box* squares_;                // a group's four squares, over the picture
    ui::ImageView* squareImages_[3];  // its first three videos
    WatchedBar* watched_;
    ui::Label* badge_;
    ui::Label* title_;
    ui::Label* channel_;
    ui::Label* meta_;
};

class VideosSource : public ui::DataSource {
public:
    using Action = std::function<void(const youtube::Video&)>;
    VideosSource(std::vector<youtube::Video> videos, Action onPress, Action onChannel, bool compact = false);
    int count() const override { return static_cast<int>(videos_.size()); }
    std::unique_ptr<ui::View> create() override;
    void bind(ui::View& view, int index) override;
    std::vector<youtube::Video>& videos() { return videos_; }

private:
    std::vector<youtube::Video> videos_;
    Action onPress_;
    Action onChannel_;
    bool compact_;
};

// Takes the channels and the playlists out of a list: a search for a topic answers them among its videos, and a
// row of videos to watch is no place for them.
void keepVideos(std::vector<youtube::Video>& videos);

// A titled horizontal row of video cards appended to `column`; the row is returned.
ui::HList* addVideoRow(ui::Box& column, const std::string& title);
// A grid of video cards, four per line, appended to `column`.
ui::Grid* addVideoGrid(ui::Box& column);

}  // namespace playtube::app
