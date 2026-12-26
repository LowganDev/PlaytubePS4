#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "app/settings.hpp"
#include "app/shell/chrome.hpp"
#include "app/shell/screen.hpp"
#include "app/shell/screens.hpp"
#include "core/utf.hpp"
#include "ui/draw.hpp"
#include "ui/i18n.hpp"
#include "ui/widgets.hpp"

namespace playtube::app {

namespace {

constexpr int kSteps = 4;
const int kHeights[] = {360, 480, 720, 1080};

std::string onOff(bool on) { return ui::tr(on ? "settings.on" : "settings.off"); }

std::string languageName(const std::string& tag) {
    for (const auto& language : uiLanguages()) {
        if (language.first == tag) {
            return language.second;
        }
    }
    return ui::tr("settings.language.system");
}

std::string joined(const std::vector<std::string>& parts) {
    std::string out;
    for (const std::string& part : parts) {
        out += (out.empty() ? "" : ", ") + part;
    }
    return out;
}

constexpr float kColumn = 1040;     // the page's width, in the middle of the screen
constexpr float kRow = 860;         // a setting's row
constexpr float kCardWidth = 470;   // a choice of the account page
constexpr float kCardHeight = 360;
constexpr float kCardIcon = 120;    // its drawing: a 24-unit box at this size
constexpr float kHintsBar = 96;     // the bottom of the screen, where the buttons' hints are
constexpr std::size_t kTopicsShown = 3;

// Where the setup is: a dot for each page, the current one a longer bar.
class StepDots : public ui::View {
public:
    explicit StepDots(int step) : step_(step) {
        width = ui::SizeSpec::fixed(kBar + (kSteps - 1) * (kDot + kGap));
        height = ui::SizeSpec::fixed(kDot);
    }

    void draw(NVGcontext* vg) const override {
        float x = 0;
        for (int i = 0; i < kSteps; ++i) {
            const float w = i == step_ ? kBar : kDot;
            nvgBeginPath(vg);
            nvgRoundedRect(vg, x, 0, w, kDot, kDot / 2);
            const ui::Color color = i == step_  ? ui::theme().accent
                                    : i < step_ ? ui::withAlpha(ui::theme().accent, 0x80)
                                                : ui::theme().surfaceFocused;
            nvgFillColor(vg, ui::nvgColor(color));
            nvgFill(vg);
            x += w + kGap;
        }
    }

private:
    static constexpr float kDot = 12;
    static constexpr float kBar = 56;
    static constexpr float kGap = 14;
    int step_;
};

enum class CardIcon { Account, Console, Tick };

// A line drawing in a round patch (a 24-unit box, as the player's icons).
class CardPicture : public ui::View {
public:
    explicit CardPicture(CardIcon icon) : icon_(icon) {
        width = ui::SizeSpec::fixed(kCardIcon);
        height = ui::SizeSpec::fixed(kCardIcon);
    }

    bool lit = false;  // its card has the focus

    void draw(NVGcontext* vg) const override {
        const ui::Color ink = lit ? ui::theme().onAccent : ui::theme().text;
        nvgBeginPath(vg);
        nvgCircle(vg, kCardIcon / 2, kCardIcon / 2, kCardIcon / 2);
        nvgFillColor(vg, ui::nvgColor(lit ? ui::theme().accent : ui::theme().surfaceFocused));
        nvgFill(vg);
        const float size = kCardIcon * 0.56f;
        const float scale = size / 24;
        nvgSave(vg);
        nvgTranslate(vg, (kCardIcon - size) / 2, (kCardIcon - size) / 2);
        nvgScale(vg, scale, scale);
        nvgStrokeWidth(vg, 1.7f);
        nvgLineCap(vg, NVG_ROUND);
        nvgLineJoin(vg, NVG_ROUND);
        nvgStrokeColor(vg, ui::nvgColor(ink));
        nvgFillColor(vg, ui::nvgColor(ink));
        switch (icon_) {
        case CardIcon::Account:  // a head and shoulders
            nvgBeginPath(vg);
            nvgCircle(vg, 12, 8, 4.2f);
            nvgStroke(vg);
            nvgBeginPath(vg);
            nvgMoveTo(vg, 3.5f, 21);
            nvgBezierTo(vg, 3.5f, 15, 20.5f, 15, 20.5f, 21);
            nvgStroke(vg);
            break;
        case CardIcon::Console:  // a controller: its cross on the left, two buttons on the right
            nvgBeginPath(vg);
            nvgRoundedRect(vg, 1.5f, 6.5f, 21, 11, 5.5f);
            nvgStroke(vg);
            nvgBeginPath(vg);
            nvgMoveTo(vg, 5.5f, 12);
            nvgLineTo(vg, 9.5f, 12);
            nvgMoveTo(vg, 7.5f, 10);
            nvgLineTo(vg, 7.5f, 14);
            nvgStroke(vg);
            nvgBeginPath(vg);
            nvgCircle(vg, 15.2f, 13.3f, 1.1f);
            nvgCircle(vg, 18.2f, 10.7f, 1.1f);
            nvgFill(vg);
            break;
        case CardIcon::Tick:
            nvgBeginPath(vg);
            nvgMoveTo(vg, 5, 12.5f);
            nvgLineTo(vg, 10, 17.5f);
            nvgLineTo(vg, 19, 7);
            nvgStroke(vg);
            break;
        }
        nvgRestore(vg);
    }

private:
    CardIcon icon_;
};

// One of the choices of a page, as a card: a drawing, a name, a few words. Focused: lit, with the accent around it.
class ChoiceCard : public ui::Box {
public:
    ChoiceCard(CardIcon icon, const std::string& title, const std::string& words, std::function<void()> press)
        : ui::Box(ui::Axis::Column) {
        focusable = static_cast<bool>(press);
        drawsOwnFocus = true;
        name = "choice card";
        width = ui::SizeSpec::fixed(kCardWidth);
        height = ui::SizeSpec::fixed(kCardHeight);
        // from the top, so that two cards' drawings and names line up whatever the length of their words
        padding = {ui::theme().spacingXxl, ui::theme().spacingXl, ui::theme().spacingXl, ui::theme().spacingXl};
        gap = ui::theme().spacingM;
        crossAlign = ui::CrossAlign::Center;
        cornerRadius = 2 * ui::theme().radius;
        picture_ = add<CardPicture>(icon);
        picture_->margin = {0, 0, ui::theme().spacingS, 0};
        title_ = add<ui::Label>(title, ui::FontStyle{ui::theme().fontTitle, ui::FontWeight::SemiBold});
        title_->width = ui::SizeSpec::fill();
        title_->align = ui::TextAlign::Center;
        title_->maxLines = 2;
        words_ = add<ui::Label>(words, ui::FontStyle{ui::theme().fontSmall, ui::FontWeight::Regular});
        words_->width = ui::SizeSpec::fill();
        words_->align = ui::TextAlign::Center;
        words_->maxLines = 4;
        if (press) {
            bind(platform::Action::Confirm, ui::tr("ui.select"), [press = std::move(press)] {
                press();
                return true;
            });
        }
        refresh();
    }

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
        const float inset = focused_ ? 2 : 1;
        nvgBeginPath(vg);
        nvgRoundedRect(vg, inset, inset, frame.width - 2 * inset, frame.height - 2 * inset, cornerRadius - inset);
        nvgStrokeWidth(vg, 2 * inset);
        nvgStrokeColor(vg, ui::nvgColor(focused_ ? ui::theme().accent : ui::theme().surfaceFocused));
        nvgStroke(vg);
    }

private:
    void refresh() {
        background = focused_ ? ui::theme().surfaceFocused : ui::theme().surface;
        picture_->lit = focused_;
        title_->color = ui::theme().text;
        words_->color = ui::theme().textSecondary;
        markDirty();
    }

    CardPicture* picture_;
    ui::Label* title_;
    ui::Label* words_;
    bool focused_ = false;
};

// The setup's buttons. The one that goes on is outlined with the accent while the focus is elsewhere, so that it
// never looks like the focused one; the focused one is filled.
class SetupButton : public ui::Button {
public:
    SetupButton(const std::string& text, bool main, std::function<void()> press)
        : ui::Button(text, std::move(press)), main_(main) {
        padding = {ui::theme().spacingM, ui::theme().spacingXl, ui::theme().spacingM, ui::theme().spacingXl};
        label_ = static_cast<ui::Label*>(children().front().get());  // the button's one child
        refresh();
    }

    void onFocusChanged(bool focused) override {
        focused_ = focused;
        refresh();
    }

    void onThemeChanged() override {
        ui::Button::onThemeChanged();
        refresh();
    }

    void draw(NVGcontext* vg) const override {
        ui::Button::draw(vg);
        if (main_ && !focused_) {
            nvgBeginPath(vg);
            nvgRoundedRect(vg, 1.5f, 1.5f, frame.width - 3, frame.height - 3, cornerRadius - 1.5f);
            nvgStrokeWidth(vg, 3);
            nvgStrokeColor(vg, ui::nvgColor(ui::theme().accent));
            nvgStroke(vg);
        }
    }

private:
    void refresh() {
        background = focused_ ? ui::theme().controlFocused : main_ ? ui::Color{0, 0, 0, 0} : ui::theme().control;
        label_->color = focused_ ? ui::theme().onAccent : main_ ? ui::theme().text : ui::theme().textSecondary;
        label_->style.weight = focused_ || main_ ? ui::FontWeight::SemiBold : ui::FontWeight::Regular;
        label_->markDirty();
    }

    ui::Label* label_;
    bool main_;
    bool focused_ = false;
};

// Four pages, one at a time, in the middle of the screen: where the setup is, the page's name, a few words, its
// choices, then "Continue" (the last: "Finish"), "Back" and "Skip the setup". The account page's two cards are its
// choice: no "Continue" there while signed out.
class SetupScreen : public ShellScreen {
public:
    SetupScreen(AppSession& session, int step) : ShellScreen(session), step_(step) {
        noSearchShortcut();
        horizontal = ui::CrossAlign::Center;
        vertical = ui::CrossAlign::Center;
        padding = {ui::theme().spacingXl, 0, kHintsBar, 0};  // in the middle of what the hints bar leaves
        column_ = add<ui::Box>(ui::Axis::Column);
        column_->width = ui::SizeSpec::fixed(kColumn);
        column_->crossAlign = ui::CrossAlign::Center;
        column_->gap = ui::theme().spacingL;
        auto* heading = column_->add<ui::Label>(ui::tr("setup.title"), ui::FontStyle{ui::theme().fontLogo, ui::FontWeight::Bold});
        heading->name = "setup title";
        auto* dots = column_->add<StepDots>(step_);
        dots->margin = {ui::theme().spacingS, 0, ui::theme().spacingM, 0};
        auto* progress = column_->add<ui::Label>(
            ui::tr("setup.step", {std::to_string(step_ + 1), std::to_string(kSteps)}) + " \xC2\xB7 " + stepName(),
            ui::FontStyle{ui::theme().fontHeading, ui::FontWeight::SemiBold});
        progress->color = ui::theme().textSecondary;
        switch (step_) {
        case 0:
            languageStep();
            break;
        case 1:
            accountStep();
            break;
        case 2:
            topicsStep();
            break;
        default:
            choicesStep();
            break;
        }
        auto* buttons = column_->add<ui::Box>(ui::Axis::Row);
        buttons->gap = ui::theme().spacingM;
        buttons->margin = {ui::theme().spacingL, 0, 0, 0};
        ui::View* next = nullptr;
        if (!choosesByCard_) {
            next = buttons->add<SetupButton>(ui::tr(step_ + 1 < kSteps ? "setup.continue" : "setup.finish"), true,
                                             [this] { go(step_ + 1); });
        }
        ui::View* other = nullptr;
        if (step_ > 0) {
            other = buttons->add<SetupButton>(ui::tr("setup.back"), false, [this] { go(step_ - 1); });
        }
        if (step_ + 1 < kSteps) {
            ui::View* skip = buttons->add<SetupButton>(ui::tr("setup.skip"), false, [this] { go(kSteps); });
            other = other != nullptr ? other : skip;
        }
        // ↓ from the page's choices goes to the first button, not to whichever one is nearest
        ui::View* below = next != nullptr ? next : other;
        for (ui::View* choice : choices_) {
            if (below != nullptr && (choice == last_ || choosesByCard_)) {
                choice->setNextFocus(ui::Direction::Down, below);
            }
        }
        remembered = first_ != nullptr ? first_ : next;
    }

    // back from the sign-in or the topics: the page again, with what changed
    void onShow() override {
        ShellScreen::onShow();
        if (left_) {
            left_ = false;
            go(step_);
        }
    }

private:
    std::string stepName() const {
        static const char* const kNames[] = {"settings.language", "settings.account", "settings.topics", "setup.choices"};
        return ui::tr(kNames[step_ < kSteps ? step_ : kSteps - 1]);
    }

    void text(const std::string& words) {
        auto* label = column_->add<ui::Label>(words, ui::FontStyle{ui::theme().fontBody, ui::FontWeight::Regular});
        label->width = ui::SizeSpec::fill();
        label->align = ui::TextAlign::Center;
        label->maxLines = 0;
        label->color = ui::theme().textSecondary;
        label->margin = {0, 0, ui::theme().spacingM, 0};
    }

    ui::ValueRow* row(const std::string& label, const std::string& value, std::function<void()> press) {
        if (rows_ == nullptr) {  // the page's rows, close together
            rows_ = column_->add<ui::Box>(ui::Axis::Column);
            rows_->gap = ui::theme().spacingS;
        }
        auto* added = rows_->add<ui::ValueRow>(label, value, std::move(press));
        added->width = ui::SizeSpec::fixed(kRow);
        if (first_ == nullptr) {
            first_ = added;
        }
        last_ = added;
        choices_.push_back(added);
        return added;
    }

    // the page `step` (this screen is replaced); past the last one the setup is over
    void go(int step) {
        AppSession* shared = &session_;
        later([shared, step] {
            ui::Application* app = ui::Application::current();
            if (app == nullptr) {
                return;
            }
            if (step >= kSteps) {
                shared->settings().setupDone = true;
                shared->saveSettings();
                openTab(*shared, Tab::Home);
                return;
            }
            app->replace(std::make_unique<SetupScreen>(*shared, step < 0 ? 0 : step));
        });
    }

    // ---- 1. the language (applied at once when the app can)

    void languageStep() {
        text(ui::tr("setup.language.text"));
        row(ui::tr("settings.language"), languageName(session_.settings().language), [this] {
            std::vector<std::string> names{ui::tr("settings.language.system")};
            std::vector<std::string> tags{""};
            int selected = 0;
            for (const auto& language : uiLanguages()) {
                if (session_.settings().language == language.first) {
                    selected = static_cast<int>(tags.size());
                }
                names.push_back(language.second);
                tags.push_back(language.first);
            }
            ui::Application::current()->showModal(
                ui::makeChoiceDialog(ui::tr("settings.language"), names, selected, [this, tags](int index) {
                    const std::string tag = tags[static_cast<std::size_t>(index)];
                    session_.settings().language = tag;
                    session_.saveSettings();
                    session_.dropKeptHome();
                    if (session_.applyLanguage) {
                        session_.applyLanguage(tag);
                    }
                    go(step_);  // the page again, in that language
                }));
        });
    }

    // ---- 2. a Google account, or none

    void accountStep() {
        if (session_.account().signedIn()) {  // nothing to choose: one card says who, "Continue" goes on
            text(ui::tr("setup.account.signed_in"));
            column_->add<ChoiceCard>(CardIcon::Tick, core::withoutEmoji(session_.account().name()),
                                     ui::tr("setup.account.google.text"), nullptr);
            return;
        }
        text(ui::tr("setup.account.text"));
        choosesByCard_ = true;
        auto* cards = column_->add<ui::Box>(ui::Axis::Row);
        cards->gap = ui::theme().spacingXl;
        AppSession* shared = &session_;
        auto* google = cards->add<ChoiceCard>(CardIcon::Account, ui::tr("setup.account.google"),
                                              ui::tr("setup.account.google.text"), [shared] {
            // signed in: this page again (it says so), at once, so that what the sign-in asks next shows over it
            openSignIn(*shared, [shared] {
                if (ui::Application* app = ui::Application::current()) {
                    app->replace(std::make_unique<SetupScreen>(*shared, 1));
                }
            });
        });
        auto* local = cards->add<ChoiceCard>(CardIcon::Console, ui::tr("setup.account.local"),
                                             ui::tr("setup.account.local.text"), [this] { go(step_ + 1); });
        first_ = google;
        last_ = local;
        choices_ = {google, local};
    }

    // ---- 3. what the home shows

    void topicsStep() {
        text(ui::tr("setup.topics.text"));
        AppSession* shared = &session_;
        // the first few: the whole list would leave no room for the row's name
        std::vector<std::string> topics = homeTopics(session_);
        const std::size_t more = topics.size() > kTopicsShown ? topics.size() - kTopicsShown : 0;
        topics.resize(topics.size() - more);
        row(ui::tr("settings.topics"), joined(topics) + (more > 0 ? " +" + std::to_string(more) : ""), [this, shared] {
            left_ = true;
            auto topics = makeTopics(*shared);
            static_cast<ShellScreen&>(*topics).noSearchShortcut();  // still the setup
            ui::Application::current()->push(std::move(topics));
        });
        toggleRow(ui::tr("settings.shorts"), [](Settings& settings) -> bool& { return settings.shorts; }, true);
    }

    // ---- 4. the other choices, at their defaults

    void choicesStep() {
        text(ui::tr("setup.choices.text"));
        quality_ = row(ui::tr("settings.quality"), std::to_string(session_.settings().maxHeight) + "p", [this] {
            Settings& settings = session_.settings();
            std::size_t at = 0;
            for (std::size_t i = 0; i < std::size(kHeights); ++i) {
                at = kHeights[i] == settings.maxHeight ? i : at;
            }
            settings.maxHeight = kHeights[(at + 1) % std::size(kHeights)];
            session_.saveSettings();
            quality_->setValue(std::to_string(settings.maxHeight) + "p");
        });
        toggleRow("SponsorBlock", [](Settings& settings) -> bool& { return settings.sponsorBlock; });
        toggleRow(ui::tr("settings.autoplay"), [](Settings& settings) -> bool& { return settings.autoplay; });
        toggleRow(ui::tr("settings.dislikes"), [](Settings& settings) -> bool& { return settings.dislikes; });
        toggleRow(ui::tr("settings.dearrow"), [](Settings& settings) -> bool& { return settings.dearrow; });
        if (session_.account().signedIn()) {
            toggleRow(ui::tr("settings.watch_history"), [](Settings& settings) -> bool& { return settings.watchHistory; });
        } else {
            toggleRow(ui::tr("settings.local_history"), [](Settings& settings) -> bool& { return settings.localHistory; });
        }
        accent_ = row(ui::tr("settings.accent"), ui::tr("settings.accent." + session_.settings().accent), [this] {
            const auto& palette = ui::accentPalette();
            std::size_t at = 0;
            for (std::size_t i = 0; i < palette.size(); ++i) {
                at = session_.settings().accent == palette[i].id ? i : at;
            }
            const ui::AccentChoice& choice = palette[(at + 1) % palette.size()];
            session_.settings().accent = choice.id;
            session_.saveSettings();
            ui::applyAccent(choice);
            accent_->setValue(ui::tr(std::string("settings.accent.") + choice.id));
            markDirty();
        });
    }

    // an on / off row of a setting
    // `changesHome`: the home's rows differ with it, so the pages it kept go
    void toggleRow(const std::string& label, bool& (*field)(Settings&), bool changesHome = false) {
        auto holder = std::make_shared<ui::ValueRow*>(nullptr);
        *holder = row(label, onOff(field(session_.settings())), [this, holder, field, changesHome] {
            bool& value = field(session_.settings());
            value = !value;
            session_.saveSettings();
            if (changesHome) {
                session_.dropKeptHome();
            }
            (*holder)->setValue(onOff(value));
        });
    }

    int step_;
    bool left_ = false;  // another screen was pushed over this page
    ui::Box* column_ = nullptr;
    ui::Box* rows_ = nullptr;
    ui::View* first_ = nullptr;
    ui::View* last_ = nullptr;
    std::vector<ui::View*> choices_;  // the page's rows or cards, in order
    bool choosesByCard_ = false;      // the account page signed out: a card is the answer
    ui::ValueRow* quality_ = nullptr;
    ui::ValueRow* accent_ = nullptr;
};

}  // namespace

std::unique_ptr<ui::Screen> makeSetup(AppSession& session) { return std::make_unique<SetupScreen>(session, 0); }

}  // namespace playtube::app
