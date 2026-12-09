#include "ui/view.h"

#include <algorithm>

namespace ui {

namespace {

bool gInvalid = true;  // the first frame always draws

// Every live ViewRef, so a dying view can clear the ones that point at it. There
// are only a handful (touch target, dispatcher root), so a flat list is enough.
std::vector<ViewRef*>& refs() {
    static std::vector<ViewRef*> list;
    return list;
}

}  // namespace

namespace {
void (*gFeedback)(Feedback) = nullptr;
}  // namespace

void setFeedbackHandler(void (*handler)(Feedback)) { gFeedback = handler; }

void feedback(Feedback kind) {
    if (gFeedback) gFeedback(kind);
}

void invalidateScreen() {
    gInvalid = true;
}

bool screenInvalid() {
    return gInvalid;
}

void clearScreenInvalid() {
    gInvalid = false;
}

View::~View() {
    for (ViewRef* ref : refs()) {
        if (ref->view_ == this) ref->view_ = nullptr;
    }
    removeFromParent();
    // Owned children are destroyed with owned_ after this body; make sure neither
    // they nor the unowned ones reach back into a half-destroyed parent.
    for (View* child : children_) child->parent_ = nullptr;
    children_.clear();
}

void View::add(View* child) {
    if (child == nullptr || child == this || child->parent_ == this) return;
    if (child->parent_ != nullptr) child->parent_->detach(child);
    child->parent_ = this;
    children_.push_back(child);
    invalidate();
}

View* View::addOwned(std::unique_ptr<View> child) {
    View* raw = child.get();
    if (raw == nullptr) return nullptr;
    add(raw);
    owned_.push_back(std::move(child));
    return raw;
}

void View::detach(View* child) {
    auto it = std::find(children_.begin(), children_.end(), child);
    if (it == children_.end()) return;
    children_.erase(it);
    child->parent_ = nullptr;
    invalidate();
}

std::unique_ptr<View> View::release(View* child) {
    detach(child);
    auto it = std::find_if(owned_.begin(), owned_.end(),
                           [child](const std::unique_ptr<View>& p) { return p.get() == child; });
    if (it == owned_.end()) return nullptr;
    std::unique_ptr<View> out = std::move(*it);
    owned_.erase(it);
    return out;
}

void View::remove(View* child) {
    release(child);  // an owned child dies with the returned pointer
}

void View::removeFromParent() {
    if (parent_ != nullptr) parent_->detach(this);
}

void View::bringToFront(View* child) {
    auto it = std::find(children_.begin(), children_.end(), child);
    if (it == children_.end()) return;
    std::rotate(it, it + 1, children_.end());
    invalidate();
}

void View::setNeedsLayout() {
    needsLayout_ = true;
    invalidate();
}

void View::layoutIfNeeded() {
    if (needsLayout_ || laidOut_ != frame.size()) {
        needsLayout_ = false;
        laidOut_ = frame.size();
        layout();
    }
    // By index: layout() of a child may add or remove siblings.
    for (size_t i = 0; i < children_.size(); ++i) {
        if (!children_[i]->hidden) children_[i]->layoutIfNeeded();
    }
}

core::Point View::toScreen(core::Point local) const {
    for (const View* v = this; v != nullptr; v = v->parent_) local = local + v->frame.origin();
    return local;
}

core::Point View::fromScreen(core::Point screen) const {
    for (const View* v = this; v != nullptr; v = v->parent_) screen = screen - v->frame.origin();
    return screen;
}

core::Rect View::screenFrame() const {
    core::Point origin = toScreen({0, 0});
    return {origin.x, origin.y, frame.w, frame.h};
}

bool View::isDescendantOf(const View* ancestor) const {
    for (const View* v = this; v != nullptr; v = v->parent_) {
        if (v == ancestor) return true;
    }
    return false;
}

View* View::hitTest(core::Point local) {
    if (hidden || !enabled || !bounds().contains(local)) return nullptr;
    for (size_t i = children_.size(); i-- > 0;) {
        View* child = children_[i];
        if (View* hit = child->hitTest(local - child->frame.origin())) return hit;
    }
    return wantsTouch() ? this : nullptr;
}

void View::render(gfx::Canvas& c) {
    if (hidden || frame.intersect(c.clipBounds()).empty()) return;
    if (needsLayout_ || laidOut_ != frame.size()) {
        needsLayout_ = false;
        laidOut_ = frame.size();
        layout();
    }
    // Only clipping views take a slot of the canvas's small state stack; the
    // others undo their translation, so deep trees cannot exhaust it.
    if (clips) {
        c.save();
        c.translate(frame.x, frame.y);
        c.clip(bounds());
    } else {
        c.translate(frame.x, frame.y);
    }
    draw(c);
    for (size_t i = 0; i < children_.size(); ++i) children_[i]->render(c);
    drawOverlay(c);
    if (clips) {
        c.restore();
    } else {
        c.translate(-frame.x, -frame.y);
    }
}

void View::tickTree(uint32_t nowMs) {
    if (hidden) return;
    tick(nowMs);
    for (size_t i = 0; i < children_.size(); ++i) children_[i]->tickTree(nowMs);
}

ViewRef::ViewRef() {
    refs().push_back(this);
}

ViewRef::ViewRef(View* view) : view_(view) {
    refs().push_back(this);
}

ViewRef::~ViewRef() {
    auto& list = refs();
    list.erase(std::find(list.begin(), list.end(), this));
}

}  // namespace ui
