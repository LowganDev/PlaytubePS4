#pragma once

#include <functional>
#include <memory>
#include <vector>

#include "ui/box.hpp"
#include "ui/image_view.hpp"
#include "ui/label.hpp"
#include "ui/list.hpp"
#include "youtube/models.hpp"

namespace playtube::app {

class NewDot;

// The sizes of the round channels of a list.
struct RoundStyle {
    float picture;      // the circle's diameter
    float top;          // above the picture: room for the focus ring
    float under;        // from the picture to the name
    float textWidth;    // the name and the subscribers: one line each, cut there
    float nameSize;     // the name's text
    float initialSize;  // the initial's text, in the circle
    float dotTop;       // the dot's place, from the picture's top right corner
    float dotRight;
    bool subscribers;   // a line under the name
};

// A channel: its round picture (its initial when the console has none), its name under it, and a dot while it has
// videos new since it was last opened. Focused, a ring of the accent around the picture and the name in the text's
// full colour. Also the round "All": a grid mark in the circle, no dot.
class ChannelRound : public ui::Box {
public:
    explicit ChannelRound(const RoundStyle& style);
    void show(const youtube::Channel& channel);
    void showAll();
    std::function<void()> onPress;
    void onFocusChanged(bool focused) override;
    void onThemeChanged() override;
    void draw(NVGcontext* vg) const override;

private:
    void refresh();
    float picturePx_;
    bool focused_ = false;
    ui::ImageView* picture_;
    ui::View* allMark_;
    ui::Label* initial_;
    NewDot* newDot_;
    ui::Label* name_;
    ui::Label* subscribers_ = nullptr;
};

// The channels as a list's rounds, after a round "All" when there is an `openAll` (and a channel to show).
class ChannelsSource : public ui::DataSource {
public:
    using Open = std::function<void(const youtube::Channel&)>;
    ChannelsSource(const RoundStyle& style, Open open, std::function<void()> openAll = {});
    int count() const override;
    std::unique_ptr<ui::View> create() override;
    void bind(ui::View& view, int index) override;
    std::vector<youtube::Channel> channels;

private:
    RoundStyle style_;
    Open open_;
    std::function<void()> openAll_;
};

}  // namespace playtube::app
