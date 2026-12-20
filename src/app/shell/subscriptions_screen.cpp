// Abonnements, as YouTube's own Subscriptions page: a row of the subscribed channels' round pictures (signed out, the
// channels followed on the console), those with the newest videos first, then their latest videos with more pages;
// an invitation when signed out and nothing is followed.
#include <nanovg.h>

#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "app/shell/cards.hpp"
#include "app/shell/chrome.hpp"
#include "app/shell/local_feed.hpp"
#include "app/shell/nav_bar.hpp"
#include "app/shell/screen.hpp"
#include "app/shell/screens.hpp"
#include "app/shell/states.hpp"
#include "app/shell/video_pages.hpp"
#include "core/log.hpp"
#include "core/utf.hpp"
#include "ui/draw.hpp"
#include "ui/i18n.hpp"
#include "ui/image_view.hpp"
#include "ui/label.hpp"
#include "ui/list.hpp"
#include "ui/reveal.hpp"
#include "ui/widgets.hpp"
#include "youtube/parse.hpp"

namespace playtube::app {

namespace {

constexpr float kPicture = 104;       // a channel's round picture in the row
constexpr float kRoundWidth = 168;    // room for its name under it
constexpr float kRingRoom = 8;        // above the picture: the focus ring
constexpr float kNameHeight = 32;     // one line of small text
constexpr float kRoundHeight = kRingRoom + kPicture + 8 + kNameHeight;

// A channel of the row: its round picture (its initial when the console has none), its name under it, and a dot while
// it has videos new since it was last opened. Focused, a ring of the accent around the picture and the name in the
// text's full colour.
class ChannelRound : public ui::Box {
public:
    ChannelRound() : ui::Box(ui::Axis::Column) {
        focusable = true;
        drawsOwnFocus = true;
        crossAlign = ui::CrossAlign::Center;
        gap = 8;
        padding = {kRingRoom, 0, 0, 0};
        auto* round = add<ui::Stack>();
        round->width = ui::SizeSpec::fixed(kPicture);
        round->height = ui::SizeSpec::fixed(kPicture);
        round->horizontal = ui::CrossAlign::Center;
        round->vertical = ui::CrossAlign::Center;
        picture_ = round->add<ui::ImageView>();
        picture_->width = ui::SizeSpec::fill();
        picture_->height = ui::SizeSpec::fill();
        picture_->cornerRadius = kPicture / 2;
        picture_->clip = true;
        picture_->background = ui::theme().surface;
        initial_ = round->add<ui::Label>("", ui::FontStyle{44, ui::FontWeight::SemiBold});
        initial_->color = ui::theme().textSecondary;
        // something new since the channel was last opened: a dot at the circle's top right
        newDot_ = round->add<NewDot>();
        newDot_->margin = {0, 2, kPicture - NewDot::kSize, kPicture - 2 - NewDot::kSize};
        name_ = add<ui::Label>("", ui::FontStyle{ui::theme().fontSmall, ui::FontWeight::SemiBold});
        name_->width = ui::SizeSpec::fixed(kRoundWidth - 2 * ui::theme().spacingS);
        name_->align = ui::TextAlign::Center;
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

    // the ring first: the dot stays over it
    void draw(NVGcontext* vg) const override {
        if (focused_) {
            const float ring = ui::theme().focusRingWidth;
            nvgBeginPath(vg);
            nvgCircle(vg, std::roundf(frame.width / 2), padding.top + kPicture / 2, kPicture / 2 + ring / 2 + 3);
            nvgStrokeColor(vg, ui::nvgColor(ui::theme().focusRing));
            nvgStrokeWidth(vg, ring);
            nvgStroke(vg);
        }
        ui::Box::draw(vg);
    }

private:
    void refresh() {
        name_->color = focused_ ? ui::theme().text : ui::theme().textSecondary;
        name_->markDirty();
        markDirty();
    }
    bool focused_ = false;
    ui::ImageView* picture_;
    ui::Label* initial_;
    NewDot* newDot_;
    ui::Label* name_;
};

class ChannelsSource : public ui::DataSource {
public:
    explicit ChannelsSource(std::function<void(const youtube::Channel&)> open) : open_(std::move(open)) {}
    int count() const override { return static_cast<int>(channels.size()); }
    std::unique_ptr<ui::View> create() override { return std::make_unique<ChannelRound>(); }
    void bind(ui::View& view, int index) override {
        auto& round = static_cast<ChannelRound&>(view);
        const youtube::Channel channel = channels[static_cast<std::size_t>(index)];
        round.show(channel);
        round.onPress = [open = open_, channel] { open(channel); };
    }
    std::vector<youtube::Channel> channels;

private:
    std::function<void(const youtube::Channel&)> open_;
};

// The account's channels for the row, those with the newest videos of `feed` first: the kept ones while fresh, else
// asked (and kept kKeptSeconds). None when they cannot be had: the videos show without the row. Any thread.
std::optional<std::vector<youtube::Channel>> accountChannels(AppSession& session, const youtube::VideoPage& feed,
                                                             const core::CancelToken& cancel) {
    if (auto channels = session.keptChannels()) {
        youtube::orderByNewestVideo(*channels, feed.items);  // a newer feed may have come since they were kept
        return channels;
    }
    const unsigned epoch = session.keptEpoch();
    auto channels = session.signedIn<std::vector<youtube::Channel>>(
        [&](const std::string& token) { return session.youtube().subscribedChannels(token, cancel); }, cancel);
    if (!channels.ok()) {
        PF_LOG_WARN("subscriptions: channels: %s", channels.error().message.c_str());
        return std::nullopt;
    }
    youtube::orderByNewestVideo(channels.value(), feed.items);
    if (!channels.value().empty()) {  // none is not kept: asked again at the next visit
        session.keepChannels(channels.value(), epoch);
    }
    return std::move(channels.value());
}

// What one visit loads: the videos, and (signed in) the channels of the row.
struct Loaded {
    core::Result<youtube::VideoPage> page;
    std::optional<std::vector<youtube::Channel>> channels;
};

class SubscriptionsScreen : public ShellScreen {
public:
    explicit SubscriptionsScreen(AppSession& session) : ShellScreen(session) {
        column_ = add<ui::Box>(ui::Axis::Column);
        column_->width = ui::SizeSpec::fill();
        column_->height = ui::SizeSpec::fill();
        column_->padding = pagePadding();
        column_->padding.bottom = 0;
        column_->gap = ui::theme().spacingL;
        auto* bar = column_->add<NavBar>(session_, Tab::Subscriptions);
        setStart(bar->currentTab());
        bindTabKeys(*this, session_, Tab::Subscriptions);
        messages_ = column_->add<ui::Box>(ui::Axis::Column);
        local_ = !session_.account().signedIn();
        if (local_ && session_.library().channels().empty()) {
            addSignInInvitation(*this, *messages_, ui::tr("subscriptions.local_empty"), Tab::Subscriptions);
            return;
        }
        AppSession* shared = &session_;
        if (local_) {  // the channels followed on the console are in the row: here, the way to an account
            auto* buttons = column_->add<ui::Box>(ui::Axis::Row);
            buttons->add<ui::Button>(ui::tr("shell.signin"), [shared] {
                openSignIn(*shared, [shared] { openTab(*shared, Tab::Subscriptions); });
            });
        }
        row_ = column_->add<ui::HList>(ui::Size{kRoundWidth, kRoundHeight}, ui::theme().spacingS);
        row_->name = "channels row";
        // the first picture at the page's edge, its name's room taken from the margin
        row_->margin = {0, -(kRoundWidth - kPicture) / 2, 0, -(kRoundWidth - kPicture) / 2};
        row_->rememberFocus = true;  // Up from the videos comes back to the channel it left
        row_->visible = false;       // until there are channels to show
        auto source = std::make_unique<ChannelsSource>([this, shared](const youtube::Channel& channel) {
            const std::string id = channel.id;
            const std::string name = channel.name;
            later([shared, id, name] { openChannel(*shared, id, name); });
        });
        channels_ = source.get();
        row_->setSource(std::move(source));
        grid_ = addVideoGrid(*column_);
        grid_->rememberFocus = true;  // and Down from the channels to the video it left
        VideoPages::Fetch more = signedInFeedMore(session_);
        if (local_) {  // one page: the feeds have no next one
            more = [](const std::string&, const core::CancelToken&) {
                return core::Result<youtube::VideoPage>(youtube::VideoPage{});
            };
        }
        pages_ = std::make_unique<VideoPages>(*this, *grid_, std::move(more), playAction(session_),
                                              channelAction(*this));
        pages_->hideShorts = !session_.settings().shorts;
        load();
    }

private:
    // The videos and, signed in, the account's channels in one job: the row and the videos show together (each kept
    // 10 minutes, so an early visit again asks nothing).
    void load() {
        showLoading(*this, *messages_);
        if (local_) {
            session_.stopLocalNews();  // the tab reads the followed channels itself (not twice at once)
        }
        const First first = local_ ? localSubscriptionsFeed(session_)
                                   : kept(session_, AppSession::kSubscriptionsKey,
                                          signedInFeed(session_, "FEsubscriptions"));
        AppSession* shared = &session_;
        const bool local = local_;
        const core::CancelToken cancel = token_;
        run<Loaded>(
            [first, shared, local, cancel] {
                Loaded loaded{first(cancel), std::nullopt};
                if (!local && loaded.page.ok()) {
                    loaded.channels = accountChannels(*shared, loaded.page.value(), cancel);
                }
                return loaded;
            },
            [this](Loaded loaded) { show(std::move(loaded)); });
    }

    void show(Loaded loaded) {
        if (!loaded.page.ok()) {
            const core::Error& error = loaded.page.error();
            PF_LOG_WARN("subscriptions: %s", error.message.c_str());
            if (error.kind == core::ErrorKind::Unauthorized && !session_.account().signedIn()) {
                AppSession* session = &session_;
                later([session] { openTab(*session, Tab::Subscriptions); });  // revoked: the tab, signed out
                return;
            }
            showFailure(*this, *messages_, error, [this] { load(); });
            if (local_) {  // the console's own list: its channels still open
                showChannels(localChannels());
            }
            return;
        }
        youtube::VideoPage shown = std::move(loaded.page.value());
        const bool any = !shown.items.empty();
        if (any) {
            clearMessages(*this, *messages_);
            // what is new at this visit gets its dot; from now on it is seen
            session_.noteSubscriptionsFeed(shown, !local_);
            const std::set<std::string> fresh = session_.news().visitSubscriptions();
            for (youtube::Video& video : shown.items) {
                video.isNew = fresh.count(video.id) > 0;
            }
            if (ui::Application* app = ui::Application::current()) {
                app->root().markDirty();  // the tab's dot goes
            }
        } else {
            showText(*this, *messages_, ui::tr("subscriptions.empty"));
        }
        std::vector<youtube::Channel> channels;
        if (local_) {  // those with the newest videos first, as the account's
            channels = localChannels();
            youtube::orderByNewestVideo(channels, shown.items);
        } else if (loaded.channels) {
            channels = std::move(*loaded.channels);
        }
        showChannels(std::move(channels));
        if (any) {
            pages_->show(std::move(shown));
        }
        ui::revealChildren(*column_, 2);
        // the videos take the focus (else the channels), once the screen is shown
        ui::View* content = any ? static_cast<ui::View*>(grid_) : row_->visible ? row_ : nullptr;
        if (content != nullptr) {
            later([this, content] { focusContent(content); });
        }
    }

    std::vector<youtube::Channel> localChannels() const {
        std::vector<youtube::Channel> channels;
        for (const LocalChannel& followed : session_.library().channels()) {
            youtube::Channel channel;
            channel.id = followed.id;
            channel.name = followed.name;
            channel.avatar = followed.avatar;
            channels.push_back(std::move(channel));
        }
        return channels;
    }

    // the row, each channel with its dot (new videos since it was last opened); hidden without channels
    void showChannels(std::vector<youtube::Channel> channels) {
        for (youtube::Channel& channel : channels) {
            channel.hasNew = session_.news().channelHasNew(channel.id, channel.name);
        }
        channels_->channels = std::move(channels);
        row_->visible = !channels_->channels.empty();
        row_->reload();
    }

    void onShow() override {
        ShellScreen::onShow();
        // back from a video: the ones opened lose their dot; from a channel's page: its round (nothing asked)
        if (pages_ != nullptr && pages_->count() > 0) {
            const NewsTracker& news = session_.news();
            pages_->update([&news](youtube::Video& video) {
                if (video.isNew && news.wasOpened(video.id)) {
                    video.isNew = false;
                }
            });
        }
        if (channels_ != nullptr && !channels_->channels.empty()) {
            for (youtube::Channel& channel : channels_->channels) {
                channel.hasNew = session_.news().channelHasNew(channel.id, channel.name);
            }
            row_->reload();
        }
        // back from a channel's page: the list followed on the console may have changed there
        std::string followed;
        for (const LocalChannel& channel : session_.library().channels()) {
            followed += channel.id + " ";
        }
        if (local_ && shownOnce_ && followed != shownChannels_) {
            AppSession* shared = &session_;
            later([shared] { openTab(*shared, Tab::Subscriptions); });
        }
        shownChannels_ = followed;
        shownOnce_ = true;
    }

    bool local_ = false;
    std::string shownChannels_;
    bool shownOnce_ = false;

    ui::Box* column_ = nullptr;
    ui::Box* messages_ = nullptr;
    ui::HList* row_ = nullptr;
    ChannelsSource* channels_ = nullptr;
    ui::Grid* grid_ = nullptr;
    std::unique_ptr<VideoPages> pages_;
};

}  // namespace

std::unique_ptr<ui::Screen> makeSubscriptions(AppSession& session) {
    return std::make_unique<SubscriptionsScreen>(session);
}

}  // namespace playtube::app
