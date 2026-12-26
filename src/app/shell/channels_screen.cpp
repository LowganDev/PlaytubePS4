// Chaînes: every channel of the Subscriptions tab's row on one page, in the row's order, each as a round picture with
// its name and its subscribers; a button takes all their dots at once.
#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "app/shell/channel_rounds.hpp"
#include "app/shell/chrome.hpp"
#include "app/shell/screen.hpp"
#include "app/shell/screens.hpp"
#include "ui/hints.hpp"
#include "ui/i18n.hpp"
#include "ui/label.hpp"
#include "ui/list.hpp"
#include "ui/widgets.hpp"

namespace playtube::app {

namespace {

constexpr float kPicture = 176;  // YouTube's largest round picture
constexpr int kColumns = 6;      // six pictures from one margin of the page to the other
constexpr float kCardWidth = 294;
constexpr float kNameHeight = 32;
constexpr float kSubscribersHeight = 34;  // with the space above it
constexpr float kUnderHints = 66;         // the grid stops where the hints' shade is full: no name shows behind them

RoundStyle cardStyle(bool subscribers) {
    RoundStyle style{};
    style.picture = kPicture;
    style.top = ui::theme().spacingM;
    style.under = ui::theme().spacingM;
    style.textWidth = 248;
    style.nameSize = ui::theme().fontBody;
    style.initialSize = 72;
    style.dotTop = 12;  // on the ring
    style.dotRight = 12;
    style.subscribers = subscribers;
    return style;
}

float cardHeight(const RoundStyle& style) {
    return style.top + kPicture + style.under + kNameHeight + (style.subscribers ? kSubscribersHeight : 0);
}

class ChannelsScreen : public ShellScreen {
public:
    ChannelsScreen(AppSession& session, std::vector<youtube::Channel> channels, bool local)
        : ShellScreen(session), local_(local) {
        auto* column = add<ui::Box>(ui::Axis::Column);
        column->width = ui::SizeSpec::fill();
        column->height = ui::SizeSpec::fill();
        column->padding = pagePadding();
        column->padding.bottom = 0;
        column->gap = ui::theme().spacingL;
        column->add<ui::Label>(ui::tr("channels.title"), ui::FontStyle{56, ui::FontWeight::Bold});
        markSeen_ = column->add<ui::Button>(ui::tr("channels.mark_seen"), [this] { markAllSeen(); });
        // the channels followed on the console come without their subscribers: no empty line under their names
        const RoundStyle style = cardStyle(std::any_of(
            channels.begin(), channels.end(), [](const youtube::Channel& c) { return !c.subscribersText.empty(); }));
        grid_ = column->add<ui::Grid>(ui::Size{kCardWidth, cardHeight(style)}, ui::theme().spacingM, kColumns);
        grid_->name = "channels grid";
        // the first and the last pictures at the page's edges, their names' room taken from the margins, and the
        // ring's from the space above
        const float side = -(kCardWidth - kPicture) / 2;
        grid_->margin = {ui::theme().cardGap - column->gap - style.top, side, kUnderHints, side};
        grid_->padding.bottom = ui::kHintsReach - kUnderHints;  // the last line ends above the hints
        AppSession* shared = &session_;
        auto source = std::make_unique<ChannelsSource>(style, [this, shared](const youtube::Channel& channel) {
            const std::string id = channel.id;
            const std::string name = channel.name;
            later([shared, id, name] { openChannel(*shared, id, name); });
        });
        source_ = source.get();
        source_->channels = std::move(channels);
        grid_->setSource(std::move(source));
    }

private:
    // also back from a channel's page: its dot went, and one followed on the console may have been dropped there
    void onShow() override {
        ShellScreen::onShow();
        std::vector<youtube::Channel>& channels = source_->channels;
        if (local_) {
            const LocalLibrary& library = session_.library();
            channels.erase(std::remove_if(channels.begin(), channels.end(),
                                          [&library](const youtube::Channel& c) { return !library.follows(c.id); }),
                           channels.end());
        }
        showDots();
        remembered = grid_->focusEntry();  // a channel, never the button: the first one, then the one left
        if (channels.empty()) {
            later([this] {
                if (ui::Application* app = ui::Application::current(); app != nullptr && app->top() == this) {
                    app->pop();
                }
            });
        }
    }

    // each channel with its dot as it is now, and the button while there is one
    void showDots() {
        bool any = false;
        for (youtube::Channel& channel : source_->channels) {
            channel.hasNew = session_.news().channelHasNew(channel.id, channel.name);
            any = any || channel.hasNew;
        }
        markSeen_->visible = any;
        grid_->reload();
    }

    void markAllSeen() {
        session_.news().markChannelsSeen();
        if (ui::Application* app = ui::Application::current()) {
            app->focus().focus(grid_);  // the button goes
        }
        showDots();
    }

    const bool local_;  // told by the tab: the account may have been signed out since it was opened
    ui::Button* markSeen_ = nullptr;
    ui::Grid* grid_ = nullptr;
    ChannelsSource* source_ = nullptr;
};

}  // namespace

void openChannels(AppSession& session, std::vector<youtube::Channel> channels, bool local) {
    if (ui::Application* app = ui::Application::current(); app != nullptr && !channels.empty()) {
        app->push(std::make_unique<ChannelsScreen>(session, std::move(channels), local));
    }
}

}  // namespace playtube::app
