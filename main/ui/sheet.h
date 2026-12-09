// Modal presentation. A ModalHost covers its parent and stacks Modals; only the
// top one receives touches. Sheet is the standard bottom sheet; alerts and action
// sheets derive from Modal the same way.
#pragma once

#include <functional>
#include <memory>
#include <vector>

#include "ui/animation.h"
#include "ui/metrics.h"
#include "ui/view.h"

namespace ui {

class ModalHost;

// ORs an ordered-dither tone over what is already drawn (unlike Paint::tone, which
// replaces it), so content under a modal stays readable. level 0..16 sixteenths;
// metrics::kBackdropTone is the standard dim.
void drawDim(gfx::Canvas& c, core::Rect area, int level);
// Dark appearance presents the frame inverted, where added ink would lighten what
// is behind a modal: there drawDim takes ink away instead, so a dim always darkens.
// Set by whoever inverts the frame (sys::setDarkMode).
void setDimForDarkAppearance(bool dark);

// Base of everything presented by a ModalHost. The modal's frame is the host's
// bounds; it draws the dimmed backdrop and swallows every touch. Subclasses draw
// their panel and add content as children.
class Modal : public View {
public:
    // Called once, after the modal has left the screen, for any reason.
    std::function<void()> onDismiss;
    bool dismissOnBackdropTap = true;

    // Animates out, then the host destroys the modal. Safe to call from a callback
    // of the modal's own content, and more than once.
    void dismiss();
    bool dismissing() const { return dismissing_; }
    ModalHost* host() const { return host_; }

    void draw(gfx::Canvas& c) override;
    View* hitTest(core::Point local) override;
    bool wantsTouch() const override { return true; }
    void touch(const TouchEvent& e) override;

protected:
    // The opaque part, in own coordinates. Touches outside it are backdrop taps.
    virtual core::Rect panelRect() const = 0;
    // Backdrop strength 0..1 for the current state of the transition.
    virtual float dimAmount() const { return 1.0f; }
    // Start the entrance; called once the modal is attached and sized.
    virtual void animateIn() {}
    // Start the exit and call finishDismiss() when it is over.
    virtual void animateOut() { finishDismiss(); }
    void finishDismiss();

private:
    friend class ModalHost;
    ModalHost* host_ = nullptr;
    bool dismissing_ = false;
};

class Sheet : public Modal {
public:
    // `height` is the sheet's full height including the grabber strip; the content
    // view fills the rest (metrics::kSheetHeaderHeight below the sheet's top). A
    // sheet is never taller than its host less the host's topInset and
    // metrics::kSheetTopGap (metrics::kSheetMaxHeight on the screen).
    Sheet(std::unique_ptr<View> content, int height);

    View* contentView() const { return content_; }
    bool showsGrabber = true;
    bool draggable = true;  // drag down to dismiss

    void layout() override;
    void draw(gfx::Canvas& c) override;
    void touch(const TouchEvent& e) override;
    bool locksTouch() const override { return dragging_; }

protected:
    core::Rect panelRect() const override;
    float dimAmount() const override;
    void animateIn() override;
    void animateOut() override;

private:
    View* content_;
    int height_;
    Animated drop_;       // how far the sheet sits below its open position, px
    float dragBase_ = 0;
    float exitVelocity_ = 0;  // downward speed of the flick that dismissed it
    bool dragging_ = false;
};

// Add one as the last child of a root view, covering it. Transparent to touches
// and drawing while empty.
class ModalHost : public View {
public:
    ~ModalHost() override;

    // Takes ownership and shows the modal above any already presented.
    Modal* present(std::unique_ptr<Modal> modal);
    template <typename T>
    T* present(std::unique_ptr<T> modal) {
        T* raw = modal.get();
        present(std::unique_ptr<Modal>(std::move(modal)));
        return raw;
    }
    Sheet* presentSheet(std::unique_ptr<View> content, int height);
    // Dismisses the top modal (animated). Returns false when there is none: the
    // shell uses this for Back.
    bool dismissTop();
    void dismissAll();

    Modal* top() const { return modals_.empty() ? nullptr : modals_.back(); }
    size_t count() const { return modals_.size(); }

    // The host that app code presents on: the one most recently made current (the
    // shell's). Null if none exists.
    static ModalHost* current();
    void makeCurrent();

    // Height of the status bar drawn over the top of this host: full-height modals
    // start below it and sheets stop short of it. 0 where there is none (Setup).
    int topInset = metrics::kStatusBarHeight;

    void layout() override;
    void tick(uint32_t nowMs) override;
    View* hitTest(core::Point local) override;

private:
    friend class Modal;
    std::vector<Modal*> modals_;                  // bottom to top, owned as children
    std::vector<std::unique_ptr<View>> trash_;    // dismissed, destroyed on the next tick

    void finished(Modal* modal);
};

}  // namespace ui
