// The retained view tree. Views are redrawn in full whenever anything is invalid:
// there is no per-view dirty tracking, so invalidate() is a single global flag.
// Everything here is UI-thread only.
#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "core/geom.h"
#include "gfx/canvas.h"

namespace ui {

// One step of a single-finger gesture, delivered to the view that tracks it.
struct TouchEvent {
    enum class Phase : uint8_t { Down, Move, Up, Cancel };
    Phase phase = Phase::Down;
    core::Point pos;          // in the receiving view's coordinates
    core::Point start;        // where the finger went down, same coordinates
    float vx = 0;             // smoothed velocity, px/s
    float vy = 0;
    uint32_t timeMs = 0;      // time of this sample
    uint32_t downTimeMs = 0;  // time of the Down

    core::Point delta() const { return pos - start; }
};

// A control acting on a touch, for the system to answer with a click (the touch
// sounds setting). The shell installs the handler; ui knows nothing of sounds.
enum class Feedback : uint8_t { Tap, Toggle };
void setFeedbackHandler(void (*handler)(Feedback));
void feedback(Feedback kind);

// Whole-screen redraw request shared by every view. The UI loop draws when it is
// set and clears it; a running animation sets it on every step.
void invalidateScreen();
bool screenInvalid();
void clearScreenInvalid();

class View {
public:
    View() = default;
    explicit View(core::Rect frame) : frame(frame) {}
    // Detaches from the parent and orphans (or destroys, if owned) the children.
    virtual ~View();
    View(const View&) = delete;
    View& operator=(const View&) = delete;

    // Position and size in the parent's coordinates. May be assigned directly; a
    // size change is noticed at the next layout pass. Call invalidate() after
    // changing it outside layout().
    core::Rect frame;
    bool hidden = false;   // not drawn, not hit, not ticked
    bool enabled = true;   // a disabled view and its subtree receive no touches
    bool clips = false;    // clip own drawing and children to bounds()

    core::Rect bounds() const { return {0, 0, frame.w, frame.h}; }
    View* parent() const { return parent_; }
    const std::vector<View*>& children() const { return children_; }

    // Children draw in insertion order (last on top) and are hit-tested in reverse.
    // A view has one parent: adding moves it. add() does not take ownership, which
    // suits widgets that are members of their parent; addOwned() does.
    void add(View* child);
    View* addOwned(std::unique_ptr<View> child);
    template <typename T>
    T* addOwned(std::unique_ptr<T> child) {
        T* raw = child.get();
        addOwned(std::unique_ptr<View>(std::move(child)));
        return raw;
    }
    // Detaches the child; an owned child is destroyed.
    void remove(View* child);
    // Detaches an owned child and hands it back (null if it is not owned here).
    std::unique_ptr<View> release(View* child);
    void removeFromParent();
    void bringToFront(View* child);

    void invalidate() { invalidateScreen(); }
    // layout() runs before the next draw. Also triggered by a size change.
    void setNeedsLayout();
    // Lays out this view and its visible descendants now, where needed. Use before
    // hit testing or measuring a tree that has not been drawn yet.
    void layoutIfNeeded();

    core::Point toScreen(core::Point local) const;
    core::Point fromScreen(core::Point screen) const;
    core::Rect screenFrame() const;
    bool isDescendantOf(const View* ancestor) const;  // true for the view itself

    // Position and size the children. Called with the final frame.size().
    virtual void layout() {}
    // Own content, origin at the view's top-left. Always draw ink on paper.
    virtual void draw(gfx::Canvas&) {}
    // Drawn after the children (scroll indicators, bars above content).
    virtual void drawOverlay(gfx::Canvas&) {}
    // Called once per frame while the view is in a visible tree, before drawing.
    // Compare service versions here and invalidate().
    virtual void tick(uint32_t /*nowMs*/) {}

    // The deepest visible, enabled view under `local` (own coordinates) for which
    // wantsTouch() is true, or null. Only points inside bounds() are considered.
    virtual View* hitTest(core::Point local);
    virtual bool wantsTouch() const { return false; }
    // Asked of each ancestor of the tracking view, innermost first: on Down before
    // the target sees it, and on each Move after the target has handled it (the
    // event is in the ancestor's coordinates). Returning true takes the gesture:
    // the old target gets Cancel, and this view then receives the same event
    // through touch() followed by the rest of the gesture (no Down unless it stole
    // on Down).
    virtual bool shouldSteal(const TouchEvent&) { return false; }
    // True once this view has committed to the gesture it is tracking (a slider or
    // scroll view that is dragging): ancestors are no longer asked to steal.
    virtual bool locksTouch() const { return false; }
    virtual void touch(const TouchEvent&) {}

    // Draws the subtree: layout if needed, translate, clip, draw, children, overlay.
    // A view whose frame is wholly outside the current clip is skipped with its
    // children, so off-screen rows of a long scroll content cost nothing.
    void render(gfx::Canvas& c);
    // tick() on this view and its visible descendants.
    void tickTree(uint32_t nowMs);

private:
    View* parent_ = nullptr;
    std::vector<View*> children_;
    std::vector<std::unique_ptr<View>> owned_;
    core::Size laidOut_{-1, -1};
    bool needsLayout_ = true;

    void detach(View* child);
};

// A pointer to a view that becomes null when the view is destroyed. For code that
// must remember a view across callbacks which may delete it (the touch target).
class ViewRef {
public:
    ViewRef();
    explicit ViewRef(View* view);
    ~ViewRef();
    ViewRef(const ViewRef&) = delete;
    ViewRef& operator=(const ViewRef&) = delete;
    ViewRef& operator=(View* view) {
        view_ = view;
        return *this;
    }
    View* get() const { return view_; }
    View* operator->() const { return view_; }
    explicit operator bool() const { return view_ != nullptr; }

private:
    friend class View;
    View* view_ = nullptr;
};

}  // namespace ui
