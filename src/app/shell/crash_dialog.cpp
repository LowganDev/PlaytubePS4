#include "app/shell/crash_dialog.hpp"

#include <memory>
#include <string>
#include <utility>

#include "ui/application.hpp"
#include "ui/box.hpp"
#include "ui/i18n.hpp"
#include "ui/label.hpp"
#include "ui/qr_view.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

namespace playtube::app {

namespace {

constexpr float kCardWidth = 1180;
constexpr float kCodeSide = 420;  // 85 modules and the quiet zone: about 4.5 px a module

std::unique_ptr<ui::View> makeCrashDialog(AppSession& session, const CrashOfferInfo& offer) {
    const ui::Theme& t = ui::theme();
    auto overlay = std::make_unique<ui::Stack>();
    overlay->width = ui::SizeSpec::fill();
    overlay->height = ui::SizeSpec::fill();
    overlay->background = t.scrim;
    overlay->horizontal = ui::CrossAlign::Center;
    overlay->vertical = ui::CrossAlign::Center;
    overlay->name = "crash dialog";
    auto* card = overlay->add<ui::Box>(ui::Axis::Row);
    card->width = ui::SizeSpec::fixed(kCardWidth);
    card->padding = ui::Insets::all(t.spacingXl);
    card->gap = t.spacingXl;
    card->background = t.surfaceRaised;
    card->cornerRadius = t.radius;
    card->crossAlign = ui::CrossAlign::Center;
    auto* words = card->add<ui::Box>(ui::Axis::Column);
    words->width = ui::SizeSpec::fill();
    words->gap = t.spacingL;
    auto* heading = words->add<ui::Label>(ui::tr("crash.title"), ui::FontStyle{t.fontHeading, ui::FontWeight::SemiBold});
    heading->width = ui::SizeSpec::fill();
    heading->maxLines = 2;
    auto* body = words->add<ui::Label>(ui::tr("crash.body"), ui::FontStyle{t.fontBody, ui::FontWeight::Regular});
    body->width = ui::SizeSpec::fill();
    body->maxLines = 0;
    body->color = t.textSecondary;
    auto* buttons = words->add<ui::Box>(ui::Axis::Column);
    buttons->width = ui::SizeSpec::fill();
    buttons->gap = t.spacingM;
    const auto close = [] {
        if (ui::Application* app = ui::Application::current()) {
            app->closeModal();
        }
    };
    // A crash is offered once: shown, it is passed, whatever the answer and even if the app is closed on the
    // dialog. "Not now" only closes it (the next crash will be offered); nobody is reminded of an old crash.
    AppSession* shared = &session;
    session.settings().crashSeen = offer.end;
    session.saveSettings();
    buttons->add<ui::Button>(ui::tr("crash.done"), close)->width = ui::SizeSpec::fill();
    buttons->add<ui::Button>(ui::tr("crash.later"), close)->width = ui::SizeSpec::fill();
    buttons->add<ui::Button>(ui::tr("crash.never"), [shared, close] {
        close();
        shared->settings().crashReports = false;
        shared->saveSettings();
    })->width = ui::SizeSpec::fill();
    card->add<ui::QrView>(offer.link, kCodeSide);
    return overlay;
}

}  // namespace

std::optional<CrashOfferInfo> newCrashReport(AppSession& session, std::string_view crashText, const ConsoleInfo& console) {
    bool changed = false;
    auto offer = takeCrashReport(session.settings(), crashText, console, changed);
    if (changed) {
        session.saveSettings();
    }
    return offer;
}

void showCrashDialog(AppSession& session, const CrashOfferInfo& offer) {
    if (ui::Application* app = ui::Application::current()) {
        app->showModal(makeCrashDialog(session, offer));
    }
}

bool offerCrashReport(AppSession& session, std::string_view crashText, const ConsoleInfo& console) {
    const auto offer = newCrashReport(session, crashText, console);
    if (!offer || ui::Application::current() == nullptr) {
        return false;
    }
    showCrashDialog(session, *offer);
    return true;
}

bool CrashOffer::tick(ui::Application& application, AppSession& session) {
    if (!offer_) {
        return false;
    }
    const ui::Screen* top = application.top();
    if (top != screen_ || top == nullptr || application.hasModal() || application.videoSource() != nullptr) {
        screen_ = top;
        frames_ = 0;
        return false;
    }
    if (++frames_ < kSettledFrames) {
        return false;
    }
    application.showModal(makeCrashDialog(session, *offer_));
    offer_.reset();
    return true;
}

}  // namespace playtube::app
