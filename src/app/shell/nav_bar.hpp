#pragma once

#include <functional>
#include <string>

#include "app/shell/session.hpp"
#include "ui/box.hpp"
#include "ui/label.hpp"

namespace playtube::app {

enum class Tab { Home, Search, Subscriptions, Library, Downloads, Settings };

// A tab of the navigation bar: focused, it fills with the accent; the current tab is underlined with it.
class NavTab : public ui::Box {
public:
    NavTab(std::string text, bool current, std::function<void()> onPress);
    // a dot of the accent at the top right while it answers true (Paramètres: an update is available)
    std::function<bool()> badge;
    void onFocusChanged(bool focused) override;
    void onThemeChanged() override;
    void setCompact();  // less room on its sides (a crowded bar)
    void draw(NVGcontext* vg) const override;

private:
    void refresh();
    bool current_;
    bool focused_ = false;
    ui::Label* label_;
};

// Paramètres, as a gear beside the account (top right): filled with the accent when focused, underlined when it is
// the screen shown, a dot while an update is published.
class SettingsGear : public ui::View {
public:
    SettingsGear(bool current, std::function<void()> onPress);
    std::function<bool()> badge;
    void onFocusChanged(bool focused) override {
        focused_ = focused;
        markDirty();
    }
    void draw(NVGcontext* vg) const override;

private:
    bool current_;
    bool focused_ = false;
};

// ↻ beside the gear on the tabs that keep their first page: ✕ loads the tab again at once.
class ReloadButton : public ui::View {
public:
    explicit ReloadButton(std::function<void()> onPress);
    void onFocusChanged(bool focused) override {
        focused_ = focused;
        markDirty();
    }
    void draw(NVGcontext* vg) const override;

private:
    bool focused_ = false;
};

// The top line of the tab screens: the logo, then the five tabs, the clock, the ↻ (on the tabs that keep their pages),
// the settings' gear and the account. ✕ on a tab replaces the screen stack with that tab's screen.
class ClockLabel;

class NavBar : public ui::Box {
public:
    NavBar(AppSession& session, Tab current);
    Tab tab() const { return tab_; }
    ui::View* currentTab() const { return current_; }
    // coming into the bar (Up from the content), the focus lands on the current tab
    ui::View* focusEntry() override { return current_ != nullptr ? current_ : ui::Box::focusEntry(); }
    int roomStep() const { return roomStep_; }  // how many of layout()'s steps were taken to make room

protected:
    // When the line is too long for the screen (a language's long tab names, "Se connecter"), it makes room
    // step by step: the clock loses its date, the spaces after the logo and after the clock narrow, the tabs stand
    // closer, then the clock goes.
    void layout(ui::TextMetrics& metrics) override;

private:
    Tab tab_;
    ui::View* current_ = nullptr;
    ClockLabel* clock_ = nullptr;
    ui::View* spacer_ = nullptr;
    ui::View* reload_ = nullptr;
    int roomStep_ = 0;  // how many of those steps were taken
};

// The header's date and time ("Vendredi 16 · 21:45"); every one shown is set again when the minute changes.
class ClockLabel : public ui::Label {
public:
    explicit ClockLabel(const AppSession& session);
    ~ClockLabel() override;
    void refresh();
    void setShowsDate(bool shows);  // false: the time alone ("21:45")
    // As wide as its text with the widest digits in the time: the bar's room does not change with the minute.
    ui::Size measure(ui::Size available, ui::TextMetrics& metrics) override;
    // once per frame from the app's loop: when the minute changed, every clock shown takes the new time
    static void tick(const AppSession& session);

private:
    const AppSession& session_;
    bool showsDate_ = true;
};

// The tab's screen replaces the whole stack.
void openTab(AppSession& session, Tab tab);

// L1 / R1 on a tab screen: the previous / the next tab, from anywhere on it (no further at the ends). Bound on the
// screen itself, so a view of it that has its own L1 / R1 keeps them.
void bindTabKeys(ui::View& screen, AppSession& session, Tab current);

}  // namespace playtube::app
