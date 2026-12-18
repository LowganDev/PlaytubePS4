#include "app/shell/nav_bar.hpp"

#include <nanovg.h>

#include <algorithm>
#include <cmath>
#include <vector>

#include "app/shell/chrome.hpp"
#include "app/shell/clock.hpp"
#include "app/shell/screens.hpp"
#include "core/utf.hpp"
#include "ui/application.hpp"
#include "ui/draw.hpp"
#include "ui/i18n.hpp"
#include "ui/theme.hpp"

namespace playtube::app {

namespace {

constexpr float kUnderline = 3;

}  // namespace

NavTab::NavTab(std::string text, bool current, std::function<void()> onPress)
    : ui::Box(ui::Axis::Row), current_(current) {
    focusable = true;
    drawsOwnFocus = true;
    // five tabs, the clock, the gear and the account on one line: the French "Téléchargements" needs the room
    padding = {ui::theme().spacingS, ui::theme().spacingM, ui::theme().spacingS, ui::theme().spacingM};
    cornerRadius = ui::theme().radius;
    crossAlign = ui::CrossAlign::Center;
    label_ = add<ui::Label>(std::move(text), ui::FontStyle{ui::theme().fontBody, ui::FontWeight::SemiBold});
    bind(platform::Action::Confirm, ui::tr("ui.select"), [onPress = std::move(onPress)] {
        if (onPress) {
            onPress();
        }
        return true;
    });
    refresh();
}

void NavTab::setCompact() {
    padding.left = ui::theme().spacingS;
    padding.right = ui::theme().spacingS;
    markDirty();
}

void NavTab::onFocusChanged(bool focused) {
    focused_ = focused;
    refresh();
}

void NavTab::onThemeChanged() {
    refresh();
    ui::Box::onThemeChanged();
}

void NavTab::refresh() {
    background = focused_ ? ui::theme().controlFocused : ui::Color{0, 0, 0, 0};
    label_->color = focused_ ? ui::theme().onAccent : current_ ? ui::theme().text : ui::theme().textSecondary;
    label_->markDirty();
}

void NavTab::draw(NVGcontext* vg) const {
    ui::Box::draw(vg);
    if (badge && badge()) {
        nvgBeginPath(vg);
        nvgCircle(vg, frame.width - 8, 8, 6);
        nvgFillColor(vg, ui::nvgColor(focused_ ? ui::theme().onAccent : ui::theme().accent));
        nvgFill(vg);
    }
    if (current_ && !focused_) {
        const float inset = ui::theme().spacingM;
        nvgBeginPath(vg);
        nvgRoundedRect(vg, inset, frame.height - kUnderline, frame.width - 2 * inset, kUnderline, kUnderline / 2);
        nvgFillColor(vg, ui::nvgColor(ui::theme().accent));
        nvgFill(vg);
    }
}

NavBar::NavBar(AppSession& session, Tab current) : ui::Box(ui::Axis::Row), tab_(current) {
    width = ui::SizeSpec::fill();
    crossAlign = ui::CrossAlign::Center;
    gap = ui::theme().spacingS;
    addChild(makeLogo());
    auto* spacer = add<ui::View>();
    spacer->width = ui::SizeSpec::fixed(ui::theme().spacingL);
    spacer_ = spacer;
    AppSession* shared = &session;
    const std::pair<Tab, const char*> tabs[] = {{Tab::Home, "shell.tab.home"},
                                                {Tab::Search, "shell.tab.search"},
                                                {Tab::Subscriptions, "shell.tab.subscriptions"},
                                                {Tab::Channels, "shell.tab.channels"},
                                                {Tab::Library, "shell.tab.library"},
                                                {Tab::Downloads, "shell.tab.downloads"}};
    for (const auto& tab : tabs) {
        const Tab which = tab.first;
        std::function<void()> press;
        if (which != current) {  // the current tab is already shown
            press = [shared, which] { openTab(*shared, which); };
        }
        auto* view = add<NavTab>(ui::tr(tab.second), which == current, std::move(press));
        if (which == Tab::Subscriptions) {  // a dot while something is new since the last visit
            view->badge = [shared] { return shared->news().subscriptionsHaveNew(); };
        } else if (which == Tab::Channels) {
            view->badge = [shared] { return shared->news().channelsHaveNew(); };
        }
        if (which == current) {
            current_ = view;
        }
    }
    rememberFocus = true;  // the focus search enters the bar as a whole: focusEntry() gives the current tab
    // on the right: the account's initial, or "Se connecter"
    auto* rest = add<ui::View>();
    rest->width = ui::SizeSpec::fill();
    auto* clock = add<ClockLabel>(session);
    clock->margin = {0, ui::theme().spacingL, 0, 0};
    clock->align = ui::TextAlign::Right;  // its width is that of the widest time: the time stays by the gear
    clock_ = clock;
    std::function<void()> settings;
    if (current != Tab::Settings) {
        settings = [shared] { openTab(*shared, Tab::Settings); };
    }
    auto* gear = add<SettingsGear>(current == Tab::Settings, std::move(settings));
    gear->badge = [shared] { return shared->update.has_value(); };
    gear->margin = {0, ui::theme().spacingS, 0, 0};
    if (current == Tab::Settings) {
        current_ = gear;
    }
    if (session.account().signedIn()) {
        addChild(makeAvatar(core::withoutEmoji(session.account().name())));
    } else {
        add<NavTab>(ui::tr("shell.signin"), false, [shared, current] {
            openSignIn(*shared, [shared, current] { openTab(*shared, current); });
        });
    }
}

void NavBar::layout(ui::TextMetrics& metrics) {
    const auto tooLong = [&] { return ui::Box::measure({100000.0f, frame.height}, metrics).width > frame.width + 0.5f; };
    while (roomStep_ < 4 && tooLong()) {
        ++roomStep_;
        if (roomStep_ == 1) {
            clock_->setShowsDate(false);
        } else if (roomStep_ == 2) {  // less space after the logo and between the clock and the gear
            spacer_->width = ui::SizeSpec::fixed(ui::theme().spacingS);
            clock_->margin.right = ui::theme().spacingS;
        } else if (roomStep_ == 3) {
            gap = 0;
            for (const auto& child : children()) {
                if (auto* tab = dynamic_cast<NavTab*>(child.get())) {
                    tab->setCompact();
                }
            }
        } else {
            clock_->visible = false;
        }
    }
    ui::Box::layout(metrics);
}

SettingsGear::SettingsGear(bool current, std::function<void()> onPress) : current_(current) {
    name = "settings";
    focusable = true;
    drawsOwnFocus = true;
    width = ui::SizeSpec::fixed(52);
    height = ui::SizeSpec::fixed(52);
    bind(platform::Action::Confirm, ui::tr("shell.tab.settings"), [onPress = std::move(onPress)] {
        if (onPress) {
            onPress();
        }
        return true;
    });
}

void SettingsGear::draw(NVGcontext* vg) const {
    const ui::Theme& t = ui::theme();
    const float cx = frame.width / 2;
    const float cy = frame.height / 2;
    if (focused_) {
        nvgBeginPath(vg);
        nvgCircle(vg, cx, cy, frame.width / 2);
        nvgFillColor(vg, ui::nvgColor(t.controlFocused));
        nvgFill(vg);
    }
    const ui::Color ink = focused_ ? t.onAccent : current_ ? t.text : t.textSecondary;
    // eight teeth around a ring; the hole in the colour behind it
    constexpr int kTeeth = 8;
    constexpr float kPi = 3.14159265f;
    const float outer = 15;
    const float root = 11;
    nvgBeginPath(vg);
    for (int i = 0; i < kTeeth * 4; ++i) {
        const float a = (static_cast<float>(i) - 0.5f) * 2 * kPi / (kTeeth * 4);
        const float r = (i % 4 == 1 || i % 4 == 2) ? outer : root;
        const float x = cx + r * static_cast<float>(std::cos(static_cast<double>(a)));
        const float y = cy + r * static_cast<float>(std::sin(static_cast<double>(a)));
        if (i == 0) {
            nvgMoveTo(vg, x, y);
        } else {
            nvgLineTo(vg, x, y);
        }
    }
    nvgClosePath(vg);
    nvgFillColor(vg, ui::nvgColor(ink));
    nvgFill(vg);
    nvgBeginPath(vg);
    nvgCircle(vg, cx, cy, 5);
    nvgFillColor(vg, ui::nvgColor(focused_ ? t.controlFocused : t.background));
    nvgFill(vg);
    if (badge && badge()) {
        nvgBeginPath(vg);
        nvgCircle(vg, frame.width - 7, 7, 6);
        nvgFillColor(vg, ui::nvgColor(focused_ ? t.onAccent : t.accent));
        nvgFill(vg);
    }
    if (current_ && !focused_) {  // as the current tab: a line of the accent under it
        nvgBeginPath(vg);
        nvgRoundedRect(vg, cx - 12, frame.height - 3, 24, 3, 1.5f);
        nvgFillColor(vg, ui::nvgColor(t.accent));
        nvgFill(vg);
    }
}

void openTab(AppSession& session, Tab tab) {
    if (ui::Application* app = ui::Application::current()) {
        app->replace(makeTab(session, tab));
    }
}

void bindTabKeys(ui::View& screen, AppSession& session, Tab current) {
    static constexpr Tab kOrder[] = {Tab::Home,    Tab::Search,    Tab::Subscriptions, Tab::Channels,
                                     Tab::Library, Tab::Downloads, Tab::Settings};
    static constexpr int kCount = 7;
    int index = 0;
    for (int i = 0; i < kCount; ++i) {
        if (kOrder[i] == current) {
            index = i;
        }
    }
    AppSession* shared = &session;
    const auto go = [shared, index](int step) {
        if (ui::Application* app = ui::Application::current(); app != nullptr && app->repeating()) {
            return true;  // held: one tab per press (L1 / R1 repeat for the player's jumps)
        }
        const int next = index + step;
        if (next < 0 || next >= kCount) {
            return true;  // the first or the last tab: the key is still the tabs'
        }
        openTab(*shared, kOrder[next]);
        return true;
    };
    // one hint for the pair (the label on R1 only)
    screen.bind(platform::Action::L1, "", [go] { return go(-1); });
    screen.bind(platform::Action::R1, ui::tr("shell.tabs_hint"), [go] { return go(1); });
}

namespace {
std::vector<ClockLabel*>& clocks() {
    static std::vector<ClockLabel*> all;
    return all;
}
std::int64_t gMinute = -1;
}  // namespace

ClockLabel::ClockLabel(const AppSession& session)
    : ui::Label("", ui::FontStyle{ui::theme().fontBody, ui::FontWeight::SemiBold}), session_(session) {
    clocks().push_back(this);
    refresh();
}

ClockLabel::~ClockLabel() {
    auto& all = clocks();
    all.erase(std::remove(all.begin(), all.end(), this), all.end());
}

void ClockLabel::setShowsDate(bool shows) {
    if (showsDate_ != shows) {
        showsDate_ = shows;
        refresh();
    }
}

ui::Size ClockLabel::measure(ui::Size available, ui::TextMetrics& metrics) {
    ui::Size size = ui::Label::measure(available, metrics);
    std::string widest = text();
    if (widest.size() < 5) {
        return size;
    }
    std::string digit = "0";  // the widest digit of the font
    float digitWidth = metrics.measure(digit, style);
    for (char c = '1'; c <= '9'; ++c) {
        const float w = metrics.measure(std::string(1, c), style);
        if (w > digitWidth) {
            digitWidth = w;
            digit = std::string(1, c);
        }
    }
    // the time ends the text ("Vendredi 16 · 21:45", "21:45"): its four digits at their widest
    for (const std::size_t at : {widest.size() - 5, widest.size() - 4, widest.size() - 2, widest.size() - 1}) {
        widest[at] = digit[0];
    }
    size.width = std::max(size.width, metrics.measure(widest, style) + padding.horizontal());
    return size;
}

void ClockLabel::refresh() {
    const std::int64_t now = session_.clockNow();
    const int offset = session_.utcOffsetMinutes(now);
    const std::string text = showsDate_ ? headerClock(now, offset) : clock24(now, offset);
    if (text != this->text()) {
        setText(text);
    }
}

void ClockLabel::tick(const AppSession& session) {
    const std::int64_t minute = session.clockNow() / 60;
    if (minute == gMinute) {
        return;
    }
    gMinute = minute;
    for (ClockLabel* clock : clocks()) {
        clock->refresh();
    }
}

}  // namespace playtube::app
