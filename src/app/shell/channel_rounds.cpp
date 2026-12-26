#include "app/shell/channel_rounds.hpp"

#include <nanovg.h>

#include <cmath>
#include <string>
#include <utility>

#include "app/shell/cards.hpp"
#include "app/shell/chrome.hpp"
#include "core/utf.hpp"
#include "ui/draw.hpp"
#include "ui/i18n.hpp"
#include "ui/icon_button.hpp"

namespace playtube::app {

namespace {

constexpr float kMark = 48;  // the grid mark of "All" in its circle
constexpr float kMarkStroke = 3;

class GridMark : public ui::View {
public:
    GridMark() {
        width = ui::SizeSpec::fixed(kMark);
        height = ui::SizeSpec::fixed(kMark);
    }
    void draw(NVGcontext* vg) const override {
        ui::drawIconShape(vg, ui::Icon::Grid, kMark, kMarkStroke, ui::theme().textSecondary);
    }
};

}  // namespace

ChannelRound::ChannelRound(const RoundStyle& style) : ui::Box(ui::Axis::Column), picturePx_(style.picture) {
    focusable = true;
    drawsOwnFocus = true;
    crossAlign = ui::CrossAlign::Center;
    gap = ui::theme().spacingS;
    padding = {style.top, 0, 0, 0};
    auto* round = add<ui::Stack>();
    round->width = ui::SizeSpec::fixed(style.picture);
    round->height = ui::SizeSpec::fixed(style.picture);
    round->horizontal = ui::CrossAlign::Center;
    round->vertical = ui::CrossAlign::Center;
    round->margin = {0, 0, style.under - gap, 0};
    picture_ = round->add<ui::ImageView>();
    picture_->width = ui::SizeSpec::fill();
    picture_->height = ui::SizeSpec::fill();
    picture_->cornerRadius = style.picture / 2;
    picture_->clip = true;
    picture_->background = ui::theme().surface;
    allMark_ = round->add<GridMark>();
    allMark_->visible = false;
    initial_ = round->add<ui::Label>("", ui::FontStyle{style.initialSize, ui::FontWeight::SemiBold});
    initial_->color = ui::theme().textSecondary;
    // the margins leave the dot the circle's top right
    newDot_ = round->add<NewDot>();
    newDot_->margin = {style.dotTop, style.dotRight, style.picture - style.dotTop - NewDot::kSize,
                       style.picture - style.dotRight - NewDot::kSize};
    name_ = add<ui::Label>("", ui::FontStyle{style.nameSize, ui::FontWeight::SemiBold});
    name_->name = "channel name";
    name_->width = ui::SizeSpec::fixed(style.textWidth);
    name_->align = ui::TextAlign::Center;
    if (style.subscribers) {
        subscribers_ = add<ui::Label>("", ui::FontStyle{ui::theme().fontSmall, ui::FontWeight::Regular});
        subscribers_->color = ui::theme().textSecondary;
        subscribers_->width = ui::SizeSpec::fixed(style.textWidth);
        subscribers_->align = ui::TextAlign::Center;
    }
    refresh();
    bind(platform::Action::Confirm, ui::tr("ui.select"), [this] {
        if (onPress) {
            onPress();
        }
        return true;
    });
}

void ChannelRound::show(const youtube::Channel& channel) {
    picture_->setUrl(channel.avatar);
    allMark_->visible = false;
    initial_->setText(channel.avatar.empty() ? initialOf(core::withoutEmoji(channel.name)) : std::string());
    initial_->visible = channel.avatar.empty();
    newDot_->visible = channel.hasNew;
    name_->setText(core::withoutEmoji(channel.name.empty() ? channel.id : channel.name));
    if (subscribers_ != nullptr) {
        subscribers_->setText(channel.subscribersText);
    }
}

void ChannelRound::showAll() {
    picture_->setUrl({});
    allMark_->visible = true;
    initial_->visible = false;
    newDot_->visible = false;
    name_->setText(ui::tr("subscriptions.all"));
}

void ChannelRound::onFocusChanged(bool focused) {
    focused_ = focused;
    refresh();
}

void ChannelRound::onThemeChanged() {
    refresh();
    ui::Box::onThemeChanged();
}

// the ring first: the dot stays over it
void ChannelRound::draw(NVGcontext* vg) const {
    if (focused_) {
        const float ring = ui::theme().focusRingWidth;
        nvgBeginPath(vg);
        nvgCircle(vg, std::roundf(frame.width / 2), padding.top + picturePx_ / 2, picturePx_ / 2 + ring / 2 + 3);
        nvgStrokeColor(vg, ui::nvgColor(ui::theme().focusRing));
        nvgStrokeWidth(vg, ring);
        nvgStroke(vg);
    }
    ui::Box::draw(vg);
}

void ChannelRound::refresh() {
    name_->color = focused_ ? ui::theme().text : ui::theme().textSecondary;
    name_->markDirty();
    markDirty();
}

ChannelsSource::ChannelsSource(const RoundStyle& style, Open open, std::function<void()> openAll)
    : style_(style), open_(std::move(open)), openAll_(std::move(openAll)) {}

int ChannelsSource::count() const {
    const int rounds = static_cast<int>(channels.size());
    return openAll_ && rounds > 0 ? rounds + 1 : rounds;
}

std::unique_ptr<ui::View> ChannelsSource::create() { return std::make_unique<ChannelRound>(style_); }

void ChannelsSource::bind(ui::View& view, int index) {
    auto& round = static_cast<ChannelRound&>(view);
    if (openAll_ && index == 0) {
        round.showAll();
        round.onPress = openAll_;
        return;
    }
    const youtube::Channel channel = channels[static_cast<std::size_t>(openAll_ ? index - 1 : index)];
    round.show(channel);
    round.onPress = [open = open_, channel] { open(channel); };
}

}  // namespace playtube::app
