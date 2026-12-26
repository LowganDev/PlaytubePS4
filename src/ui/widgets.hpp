#pragma once

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "platform/text_input.hpp"
#include "ui/box.hpp"
#include "ui/label.hpp"

namespace playtube::ui {

// Surface fill; focused: accent fill, text in onAccent, SemiBold.
class Button : public Box {
public:
    Button(std::string text, std::function<void()> onPress);
    void setText(std::string text);
    // an action that deletes something: red while it has the focus
    void setDestructive(bool destructive);
    void onFocusChanged(bool focused) override;
    void onThemeChanged() override;

private:
    void refresh();
    Label* label_;
    bool focused_ = false;
    bool destructive_ = false;
};

class ProgressBar : public View {
public:
    ProgressBar();
    float value = 0;  // 0..1
    void draw(NVGcontext* vg) const override;
};

class Spinner : public View {
public:
    Spinner();
    void draw(NVGcontext* vg) const override;
};

// Shows its value (dots for passwords) and opens the text input on Confirm.
class TextField : public Box {
public:
    TextField(std::string placeholder, platform::TextInputRequest request,
              std::function<void(const std::string&)> onChange);
    const std::string& value() const { return value_; }
    void setValue(std::string value);
    // Opens the keyboard on the current value, as ✕ on the field does; false without an application.
    bool edit();
    void onFocusChanged(bool focused) override;
    void onThemeChanged() override;

private:
    void refresh();
    bool focused_ = false;

    std::string placeholder_;
    platform::TextInputRequest request_;
    std::function<void(const std::string&)> onChange_;
    std::string value_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);  // the keyboard may answer after we are gone
    Label* label_;
};

// A settings line: its label on the left, its current value on the right; surface fill, accent fill when focused.
class ValueRow : public Box {
public:
    ValueRow(std::string label, std::string value, std::function<void()> onPress);
    void setValue(std::string value);
    const std::string& value() const;
    void onFocusChanged(bool focused) override;
    void onThemeChanged() override;
    // Picked up to be moved: an accent outline and an up-and-down mark before the label (the row keeps its plain
    // fill, so the outline shows whatever the accent).
    void setGrabbed(bool grabbed);
    bool grabbed() const { return grabbed_; }
    void draw(NVGcontext* vg) const override;
    // What the setting does, in a sentence or two: the settings page shows it while the row has the focus.
    void setHelp(std::string text) { help_ = std::move(text); }
    const std::string& help() const { return help_; }
    // Called when the row takes the focus.
    std::function<void(const ValueRow&)> onFocus;

private:
    void refresh();
    bool focused_ = false;
    bool grabbed_ = false;
    std::string help_;
    float basePaddingLeft_ = 0;
    Label* label_;
    Label* value_;
};

// Modal card listing `choices` (scrolling when long), the focus on `selected`; choosing one closes the dialog,
// then calls `chosen` with its index. ○ closes it without a choice.
std::unique_ptr<View> makeChoiceDialog(std::string title, std::vector<std::string> choices, int selected,
                                       std::function<void(int)> chosen);

// Modal card: title, message, one button per entry (pressing one closes the dialog, then runs its action).
// `destructive`: the index of the button that deletes something (red while focused), -1 for none.
// `details`: lines between the title and the message, in a scrolling area the pad goes up into (a version's notes);
// the focus starts on the first button all the same.
std::unique_ptr<View> makeDialog(std::string title, std::string message,
                                 std::vector<std::pair<std::string, std::function<void()>>> buttons,
                                 int destructive = -1, std::vector<std::string> details = {});

}  // namespace playtube::ui
