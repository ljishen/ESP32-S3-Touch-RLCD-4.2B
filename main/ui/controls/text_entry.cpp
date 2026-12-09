#include "ui/controls/text_entry.h"

#include <cmath>

#include "core/l10n.h"
#include "gfx/typography.h"
#include "ui/controls/button.h"
#include "ui/controls/draw_util.h"
#include "ui/controls/keyboard.h"
#include "ui/controls/label.h"
#include "ui/controls/text_field.h"
#include "ui/motion.h"

namespace ui {

namespace {

namespace m = metrics;

class TextEntry : public Modal {
public:
    TextEntry(TextEntryOptions options, std::function<void(const std::string&)> onDone)
        : minLength_(options.minLength),
          onDone_(std::move(onDone)),
          title_(std::move(options.title), gfx::type::headline, gfx::Align::Center),
          cancel_(L("取消", "Cancel"), Button::Style::Plain) {
        dismissOnBackdropTap = false;
        field_.placeholder = std::move(options.placeholder);
        field_.secure = options.secure;
        field_.maxLength = options.maxLength;
        field_.setText(std::move(options.text));
        field_.attach(keyboard_);
        field_.onChange = [this](const std::string&) { updateReturn(); };
        field_.onSubmit = [this](const std::string& text) {
            // Dismiss first: the callback may present something else.
            dismiss();
            if (auto done = onDone_) done(text);
        };
        if (!options.returnLabel.empty()) keyboard_.returnLabel = std::move(options.returnLabel);
        cancel_.onTap = [this] { dismiss(); };
        for (View* v : {static_cast<View*>(&title_), static_cast<View*>(&cancel_),
                        static_cast<View*>(&field_), static_cast<View*>(&keyboard_)}) {
            add(v);
        }
        updateReturn();
    }

    void layout() override {
        int drop = static_cast<int>(std::lround(drop_.value()));
        // The status bar's strip stays free where the host has one.
        int top = drop + (host() != nullptr ? host()->topInset : 0);
        int margin = m::kScreenMargin;
        cancel_.frame = {margin, top + (m::kNavBarHeight - m::kButtonHeight) / 2,
                         cancel_.preferredWidth() - 2 * m::kButtonPadding + 12, m::kButtonHeight};
        int side = cancel_.frame.right() + 8;
        title_.frame = {side, top, frame.w - 2 * side, m::kNavBarHeight};
        field_.frame = {margin, top + m::kNavBarHeight + 4, frame.w - 2 * margin,
                        m::kTextFieldHeight};
        keyboard_.frame = {0, drop + frame.h - m::kKeyboardHeight, frame.w, m::kKeyboardHeight};
    }

    void draw(gfx::Canvas& c) override {
        Modal::draw(c);
        c.fillRect(panelRect(), gfx::kPaper);
    }

protected:
    core::Rect panelRect() const override {
        return bounds().offset(0, static_cast<int>(std::lround(drop_.value())));
    }
    float dimAmount() const override { return 1.0f - drop_.value() / std::max(1, frame.h); }
    void animateIn() override {
        drop_.onUpdate = [this](float) { setNeedsLayout(); };
        drop_.set(static_cast<float>(frame.h));
        drop_.springTo(0, motion::kSheetSpring, 0);
    }
    void animateOut() override {
        drop_.onFinish = [this] { finishDismiss(); };
        drop_.springTo(static_cast<float>(frame.h), motion::kSheetSpring);
    }

private:
    size_t minLength_;
    std::function<void(const std::string&)> onDone_;
    Label title_;
    Button cancel_;
    TextField field_;
    Keyboard keyboard_;
    Animated drop_;  // how far the panel sits below its place, px

    void updateReturn() {
        keyboard_.setReturnEnabled(draw::charCount(field_.text()) >= minLength_);
    }
};

}  // namespace

Modal* presentTextEntry(TextEntryOptions options, std::function<void(const std::string&)> onDone,
                        ModalHost* host) {
    if (host == nullptr) host = ModalHost::current();
    if (host == nullptr) return nullptr;
    return host->present(std::make_unique<TextEntry>(std::move(options), std::move(onDone)));
}

}  // namespace ui
