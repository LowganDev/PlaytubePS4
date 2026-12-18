#include <memory>
#include <set>
#include <string>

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
#include "ui/widgets.hpp"
#include "ui/i18n.hpp"
#include "ui/reveal.hpp"

namespace playtube::app {

namespace {

// Abonnements: the latest videos of the subscribed channels, with more pages; an invitation when signed out.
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
        if (local_) {  // the channels followed on the console: their list, and the way to an account
            auto* buttons = column_->add<ui::Box>(ui::Axis::Row);
            buttons->gap = ui::theme().spacingM;
            const std::size_t count = session_.library().channels().size();
            buttons->add<ui::Button>(ui::tr("subscriptions.channels", {std::to_string(count)}), [this] { chooseChannel(); });
            AppSession* shared = &session_;
            buttons->add<ui::Button>(ui::tr("shell.signin"), [shared] {
                openSignIn(*shared, [shared] { openTab(*shared, Tab::Subscriptions); });
            });
        }
        grid_ = addVideoGrid(*column_);
        VideoPages::Fetch more = signedInFeedMore(session_);
        if (local_) {  // one page: the feeds have no next one
            more = [](const std::string&, const core::CancelToken&) { return core::Result<youtube::VideoPage>(youtube::VideoPage{}); };
        }
        pages_ = std::make_unique<VideoPages>(*this, *grid_, std::move(more), playAction(session_),
                                              channelAction(*this));
        pages_->hideShorts = !session_.settings().shorts;
        load();
    }

private:
    void load() {
        showLoading(*this, *messages_);
        if (local_) {
            session_.stopLocalNews();  // the tab reads the followed channels itself (not twice at once)
        }
        const First first = local_ ? localSubscriptionsFeed(session_) : signedInFeed(session_, "FEsubscriptions");
        const core::CancelToken cancel = token_;
        run<core::Result<youtube::VideoPage>>([first, cancel] { return first(cancel); },
                                              [this](core::Result<youtube::VideoPage> page) { show(std::move(page)); });
    }

    void show(core::Result<youtube::VideoPage> page) {
        if (!page.ok()) {
            PF_LOG_WARN("subscriptions: %s", page.error().message.c_str());
            if (page.error().kind == core::ErrorKind::Unauthorized && !session_.account().signedIn()) {
                AppSession* session = &session_;
                later([session] { openTab(*session, Tab::Subscriptions); });  // revoked: the tab, signed out
                return;
            }
            showFailure(*this, *messages_, page.error(), [this] { load(); });
            return;
        }
        if (page.value().items.empty()) {
            showText(*this, *messages_, ui::tr("subscriptions.empty"));
            return;
        }
        clearMessages(*this, *messages_);
        // what is new at this visit gets its dot; from now on it is seen
        youtube::VideoPage shown = std::move(page.value());
        session_.noteSubscriptionsFeed(shown, !local_);
        const std::set<std::string> fresh = session_.news().visitSubscriptions();
        for (youtube::Video& video : shown.items) {
            video.isNew = fresh.count(video.id) > 0;
        }
        if (ui::Application* app = ui::Application::current()) {
            app->root().markDirty();  // the tab's dot goes
        }
        pages_->show(std::move(shown));
        ui::revealChildren(*column_, 2);
        focusContent(grid_);
    }

    // the channels followed on the console, by name: the one chosen opens (to stop following it there)
    void chooseChannel() {
        std::vector<std::string> names;
        std::vector<std::string> ids;
        for (const LocalChannel& channel : session_.library().channels()) {
            names.push_back(channel.name.empty() ? channel.id : core::withoutEmoji(channel.name));
            ids.push_back(channel.id);
        }
        AppSession* shared = &session_;
        ui::Application::current()->showModal(
            ui::makeChoiceDialog(ui::tr("shell.tab.subscriptions"), std::move(names), 0, [shared, ids](int index) {
                if (index >= 0 && static_cast<std::size_t>(index) < ids.size()) {
                    openChannel(*shared, ids[static_cast<std::size_t>(index)]);
                }
            }));
    }

    // back from a channel's page: the list followed may have changed there
    void onShow() override {
        ShellScreen::onShow();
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

    ui::Box* column_;
    ui::Box* messages_;
    ui::Grid* grid_ = nullptr;
    std::unique_ptr<VideoPages> pages_;
};

}  // namespace

std::unique_ptr<ui::Screen> makeSubscriptions(AppSession& session) {
    return std::make_unique<SubscriptionsScreen>(session);
}

}  // namespace playtube::app
