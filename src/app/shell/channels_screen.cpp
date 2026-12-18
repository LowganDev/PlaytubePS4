// Chaînes: the channels the account is subscribed to (or, signed out, those followed on the console), each as a
// round picture with its name and its subscribers; ✕ opens the channel's page.
#include <nanovg.h>

#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "app/shell/cards.hpp"
#include "app/shell/chrome.hpp"
#include "app/shell/nav_bar.hpp"
#include "app/shell/screen.hpp"
#include "app/shell/screens.hpp"
#include "app/shell/states.hpp"
#include "core/log.hpp"
#include "core/utf.hpp"
#include "ui/draw.hpp"
#include "ui/i18n.hpp"
#include "ui/image_view.hpp"
#include "ui/label.hpp"
#include "ui/list.hpp"
#include "ui/reveal.hpp"
#include "youtube/parse.hpp"

namespace playtube::app {

namespace {

constexpr float kPicture = 176;  // YouTube's largest round picture
constexpr float kCardWidth = 264;
constexpr float kCardHeight = 286;
constexpr int kColumns = 6;

// A channel: its round picture, its name, its subscribers. Focused, a ring of the accent around the picture and
// the name in the text's full colour.
class ChannelCard : public ui::Box {
public:
    ChannelCard() : ui::Box(ui::Axis::Column) {
        focusable = true;
        drawsOwnFocus = true;
        crossAlign = ui::CrossAlign::Center;
        gap = ui::theme().spacingS;
        padding = {ui::theme().spacingM, 0, 0, 0};
        auto* round = add<ui::Stack>();
        round->width = ui::SizeSpec::fixed(kPicture);
        round->height = ui::SizeSpec::fixed(kPicture);
        round->horizontal = ui::CrossAlign::Center;
        round->vertical = ui::CrossAlign::Center;
        round->margin = {0, 0, ui::theme().spacingS, 0};
        picture_ = round->add<ui::ImageView>();
        picture_->width = ui::SizeSpec::fill();
        picture_->height = ui::SizeSpec::fill();
        picture_->cornerRadius = kPicture / 2;
        picture_->clip = true;
        picture_->background = ui::theme().surface;
        // a channel followed on the console has no picture: its initial in the circle
        initial_ = round->add<ui::Label>("", ui::FontStyle{72, ui::FontWeight::SemiBold});
        initial_->color = ui::theme().textSecondary;
        // something new since the last visit: a dot at the circle's top right (the margins leave it that corner)
        newDot_ = round->add<NewDot>();
        newDot_->margin = {0, 4, kPicture - 4 - NewDot::kSize, kPicture - 4 - NewDot::kSize};
        name_ = add<ui::Label>("", ui::FontStyle{ui::theme().fontBody, ui::FontWeight::SemiBold});
        name_->width = ui::SizeSpec::fixed(kCardWidth - 2 * ui::theme().spacingS);
        name_->align = ui::TextAlign::Center;
        subscribers_ = add<ui::Label>("", ui::FontStyle{ui::theme().fontSmall, ui::FontWeight::Regular});
        subscribers_->width = ui::SizeSpec::fixed(kCardWidth - 2 * ui::theme().spacingS);
        subscribers_->align = ui::TextAlign::Center;
        refresh();
        bind(platform::Action::Confirm, ui::tr("ui.select"), [this] {
            if (onPress) {
                onPress();
            }
            return true;
        });
    }

    void show(const youtube::Channel& channel) {
        picture_->setUrl(channel.avatar);
        initial_->setText(channel.avatar.empty() ? initialOf(core::withoutEmoji(channel.name)) : std::string());
        initial_->visible = channel.avatar.empty();
        newDot_->visible = channel.hasNew;
        name_->setText(core::withoutEmoji(channel.name.empty() ? channel.id : channel.name));
        subscribers_->setText(channel.subscribersText);
    }

    std::function<void()> onPress;

    void onFocusChanged(bool focused) override {
        focused_ = focused;
        refresh();
    }
    void onThemeChanged() override {
        refresh();
        ui::Box::onThemeChanged();
    }

    void draw(NVGcontext* vg) const override {
        ui::Box::draw(vg);
        if (!focused_) {
            return;
        }
        const float ring = ui::theme().focusRingWidth;
        const float cx = std::roundf(frame.width / 2);
        const float cy = padding.top + kPicture / 2;
        nvgBeginPath(vg);
        nvgCircle(vg, cx, cy, kPicture / 2 + ring / 2 + 3);
        nvgStrokeColor(vg, ui::nvgColor(ui::theme().focusRing));
        nvgStrokeWidth(vg, ring);
        nvgStroke(vg);
    }

private:
    void refresh() {
        name_->color = focused_ ? ui::theme().text : ui::theme().textSecondary;
        subscribers_->color = ui::theme().textSecondary;
        name_->markDirty();
        markDirty();
    }
    bool focused_ = false;
    ui::ImageView* picture_;
    ui::Label* initial_;
    NewDot* newDot_;
    ui::Label* name_;
    ui::Label* subscribers_;
};

class ChannelsSource : public ui::DataSource {
public:
    explicit ChannelsSource(std::function<void(const youtube::Channel&)> open) : open_(std::move(open)) {}
    int count() const override { return static_cast<int>(channels.size()); }
    std::unique_ptr<ui::View> create() override { return std::make_unique<ChannelCard>(); }
    void bind(ui::View& view, int index) override {
        auto& card = static_cast<ChannelCard&>(view);
        const youtube::Channel channel = channels[static_cast<std::size_t>(index)];
        card.show(channel);
        card.onPress = [open = open_, channel] { open(channel); };
    }
    std::vector<youtube::Channel> channels;

private:
    std::function<void(const youtube::Channel&)> open_;
};

class ChannelsScreen : public ShellScreen {
public:
    explicit ChannelsScreen(AppSession& session) : ShellScreen(session) {
        column_ = add<ui::Box>(ui::Axis::Column);
        column_->width = ui::SizeSpec::fill();
        column_->height = ui::SizeSpec::fill();
        column_->padding = pagePadding();
        column_->padding.bottom = 0;
        column_->gap = ui::theme().spacingL;
        auto* bar = column_->add<NavBar>(session_, Tab::Channels);
        setStart(bar->currentTab());
        bindTabKeys(*this, session_, Tab::Channels);
        messages_ = column_->add<ui::Box>(ui::Axis::Column);
        local_ = !session_.account().signedIn();
        if (local_ && session_.library().channels().empty()) {
            addSignInInvitation(*this, *messages_, ui::tr("channels.local_empty"), Tab::Channels);
            return;
        }
        grid_ = column_->add<ui::Grid>(ui::Size{kCardWidth, kCardHeight}, ui::theme().spacingM, kColumns);
        grid_->width = ui::SizeSpec::fill();
        grid_->height = ui::SizeSpec::fill();
        grid_->padding = ui::Insets::all(24);
        grid_->margin = ui::Insets::all(-24);
        grid_->margin.top = -column_->gap;
        grid_->padding.top = 24 - column_->gap + ui::theme().spacingS;
        grid_->clip = true;
        AppSession* shared = &session_;
        auto source = std::make_unique<ChannelsSource>([this, shared](const youtube::Channel& channel) {
            const std::string id = channel.id;
            later([shared, id] { openChannel(*shared, id); });
        });
        source_ = source.get();
        grid_->setSource(std::move(source));
        if (local_) {
            showChannels(localChannels());
        } else {
            load();
        }
    }

private:
    std::vector<youtube::Channel> localChannels() const {
        std::vector<youtube::Channel> channels;
        for (const LocalChannel& followed : session_.library().channels()) {
            youtube::Channel channel;
            channel.id = followed.id;
            channel.name = followed.name;
            channel.avatar = followed.avatar;
            channel.hasNew = session_.news().channelHasNew(channel.id, channel.name);
            channels.push_back(std::move(channel));
        }
        return channels;
    }

    // the account's channels (one request), those with the newest videos of the subscriptions feed first (a second
    // request; without it the channels keep YouTube's order)
    void load() {
        showLoading(*this, *messages_);
        AppSession* shared = &session_;
        const core::CancelToken cancel = token_;
        auto feedRead = std::make_shared<std::optional<youtube::VideoPage>>();  // for what is new
        run<core::Result<std::vector<youtube::Channel>>>(
            [shared, cancel, feedRead] {
                auto channels = shared->signedIn<std::vector<youtube::Channel>>(
                    [&](const std::string& token) { return shared->youtube().subscribedChannels(token, cancel); },
                    cancel);
                if (!channels.ok() || channels.value().empty()) {
                    return channels;
                }
                const auto feed = shared->signedIn<youtube::VideoPage>(
                    [&](const std::string& token) { return shared->youtube().feed("FEsubscriptions", token, cancel); },
                    cancel);
                if (feed.ok()) {
                    youtube::orderByNewestVideo(channels.value(), feed.value().items);
                    *feedRead = feed.value();
                }
                return channels;
            },
            [this, feedRead](core::Result<std::vector<youtube::Channel>> channels) {
                if (!channels.ok()) {
                    PF_LOG_WARN("channels: %s", channels.error().message.c_str());
                    if (channels.error().kind == core::ErrorKind::Unauthorized && !session_.account().signedIn()) {
                        AppSession* session = &session_;
                        later([session] { openTab(*session, Tab::Channels); });  // revoked: the tab, signed out
                        return;
                    }
                    showFailure(*this, *messages_, channels.error(), [this] { load(); });
                    return;
                }
                if (channels.value().empty()) {
                    showText(*this, *messages_, ui::tr("channels.empty"));
                    return;
                }
                clearMessages(*this, *messages_);
                if (*feedRead) {
                    session_.noteSubscriptionsFeed(**feedRead, true);
                }
                for (youtube::Channel& channel : channels.value()) {
                    channel.hasNew = session_.news().channelHasNew(channel.id, channel.name);
                }
                showChannels(std::move(channels.value()));
                ui::revealChildren(*column_, 2);
            });
    }

    void showChannels(std::vector<youtube::Channel> channels) {
        source_->channels = std::move(channels);
        grid_->reload();
        later([this] { focusContent(grid_); });
    }

    // back from a channel's page: the list followed on the console may have changed there
    void onShow() override {
        ShellScreen::onShow();
        std::string followed;
        for (const LocalChannel& channel : session_.library().channels()) {
            followed += channel.id + " ";
        }
        if (local_ && shownOnce_ && followed != shownChannels_) {
            AppSession* shared = &session_;
            later([shared] { openTab(*shared, Tab::Channels); });
        }
        shownChannels_ = followed;
        shownOnce_ = true;
    }

    bool local_ = false;
    std::string shownChannels_;
    bool shownOnce_ = false;
    ui::Box* column_ = nullptr;
    ui::Box* messages_ = nullptr;
    ui::Grid* grid_ = nullptr;
    ChannelsSource* source_ = nullptr;
};

}  // namespace

std::unique_ptr<ui::Screen> makeChannels(AppSession& session) { return std::make_unique<ChannelsScreen>(session); }

}  // namespace playtube::app
