#include "ui/controls/list_view.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "core/l10n.h"
#include "gfx/typography.h"
#include "ui/animation.h"
#include "ui/controls/button.h"
#include "ui/controls/draw_util.h"
#include "ui/controls/progress.h"
#include "ui/controls/switch.h"
#include "ui/motion.h"

namespace ui {

namespace m = metrics;

Accessory Accessory::chevron() {
    Accessory a;
    a.kind = Kind::Chevron;
    return a;
}

Accessory Accessory::toggle(bool on, std::function<void(bool)> onChange) {
    Accessory a;
    a.kind = Kind::Switch;
    a.on = on;
    a.onChange = std::move(onChange);
    return a;
}

Accessory Accessory::toggle(bool* value, std::function<void(bool)> onChange) {
    Accessory a = toggle(*value, std::move(onChange));
    a.bound = value;
    return a;
}

Accessory Accessory::checkmark(bool checked) {
    Accessory a;
    a.kind = Kind::Checkmark;
    a.on = checked;
    return a;
}

Accessory Accessory::spinner() {
    Accessory a;
    a.kind = Kind::Spinner;
    return a;
}

Accessory Accessory::button(std::string title, bool filled, std::function<void()> onTap) {
    Accessory a;
    a.kind = Kind::Button;
    a.on = filled;
    a.title = std::move(title);
    a.onTap = std::move(onTap);
    return a;
}

Accessory Accessory::progress(float value, std::function<void()> onTap) {
    Accessory a;
    a.kind = Kind::Progress;
    a.value = value;
    a.onTap = std::move(onTap);
    return a;
}

Accessory Accessory::custom(std::unique_ptr<View> view) {
    Accessory a;
    a.kind = Kind::Custom;
    a.view = std::move(view);
    return a;
}

void ListBuilder::section(std::string header, std::string footer) {
    sections_.push_back({std::move(header), std::move(footer), {}});
}

Row& ListBuilder::row(Row row) {
    if (sections_.empty()) section();
    sections_.back().rows.push_back(std::move(row));
    return sections_.back().rows.back();
}

// One row of a card. It draws its own content so that a swipe can slide the
// content aside, and clips to its frame; the card's outline and the separators are
// drawn over all rows by the ListView.
class ListRowView : public View {
public:
    explicit ListRowView(ListView& list) : list_(list) {
        clips = true;
        swipe_.onUpdate = [this](float) { placeAccessory(); };
    }

    const Row& row() const { return row_; }
    static int heightFor(const Row& row) {
        if (row.appIcon) return m::kRowHeightApp;
        return row.subtitle.empty() ? m::kRowHeight : m::kRowHeightSubtitle;
    }
    // Where the separator above the row starts: under the text of an app's row,
    // as the icons read as one column.
    static int separatorLeft(const Row& row) {
        return row.appIcon ? m::kRowInset + m::kRowAppIconBox + m::kRowAppIconGap : m::kRowInset;
    }

    // Takes over a (new) row description. `card` is the card's rectangle in this
    // view's coordinates: the shape that highlights and the sliding content follow.
    void assign(Row row, core::Rect card) {
        Accessory::Kind before = row_.accessory.kind;
        // Rows go to views by position: a row moved here from elsewhere gets a
        // new button, so a press on the old one does not run the new row's action.
        // A press or a swipe on the row itself ends, for the same reason.
        bool sameRow = row.title == row_.title;
        if (!sameRow) {
            press_.cancel();
            swiping_ = wasOpen_ = false;
        }
        row_ = std::move(row);
        card_ = card;
        swipe_.set(0);
        Accessory& acc = row_.accessory;
        if (acc.kind == Accessory::Kind::Switch && before == Accessory::Kind::Switch) {
            // Keeping the switch keeps its knob animation when the toggle itself
            // caused the reload.
            if (toggle_->on() != acc.on) toggle_->setOn(acc.on, true);
        } else if ((acc.kind == Accessory::Kind::Button || acc.kind == Accessory::Kind::Progress) &&
                   before == acc.kind && sameRow) {
            // Kept, so a press survives a reload (the Store reloads as a download moves).
            setPressable();
        } else {
            if (accessory_ != nullptr) remove(accessory_);
            accessory_ = toggle_ = nullptr;
            button_ = nullptr;
            ring_ = nullptr;
            if (acc.kind == Accessory::Kind::Switch) {
                accessory_ = toggle_ = addOwned(std::make_unique<Switch>(acc.on));
            } else if (acc.kind == Accessory::Kind::Button) {
                accessory_ = button_ = addOwned(std::make_unique<Button>(std::string{}));
                setPressable();
            } else if (acc.kind == Accessory::Kind::Progress) {
                accessory_ = ring_ = addOwned(std::make_unique<StopRing>());
                setPressable();
            } else if (acc.kind == Accessory::Kind::Spinner) {
                accessory_ = addOwned(std::make_unique<Spinner>());
            } else if (acc.kind == Accessory::Kind::Custom && acc.view != nullptr) {
                accessory_ = addOwned(std::move(acc.view));
            }
        }
        if (toggle_ != nullptr) {
            toggle_->onChange = [this](bool on) {
                if (row_.accessory.bound != nullptr) *row_.accessory.bound = on;
                row_.accessory.on = on;
                if (auto changed = row_.accessory.onChange) changed(on);
            };
        }
        placeAccessory();
        invalidate();
    }

    // Made a spare by a reload. A touch it is tracking still reaches it, so it
    // forgets the row's actions: a press that began on the row it was ends
    // without running what that row did (or what the row now in its place does).
    void retire() {
        row_ = {};
        press_.cancel();
    }

    bool wantsTouch() const override { return row_.onTap || row_.onDelete; }
    bool locksTouch() const override { return swiping_; }
    bool open() const { return swipe_.target() > 0; }
    void close() { settle(0); }

    void touch(const TouchEvent& e) override {
        using Phase = TouchEvent::Phase;
        switch (e.phase) {
            case Phase::Down:
                list_.closeSwipe(this);
                swiping_ = false;
                wasOpen_ = swipe_.value() > 0;
                swipeBase_ = swipe_.value();
                if (row_.onTap && !wasOpen_) press_.press();
                break;
            case Phase::Move: {
                core::Point d = e.delta();
                if (!swiping_ && row_.onDelete && std::abs(d.x) > motion::kTouchSlop &&
                    std::abs(d.x) > std::abs(d.y)) {
                    swiping_ = true;
                    press_.cancel();
                }
                if (swiping_) {
                    swipe_.set(std::clamp(swipeBase_ - static_cast<float>(d.x), 0.0f,
                                          static_cast<float>(frame.w)));
                } else if (press_.active() && !bounds().inset(-m::kPressSlop).contains(e.pos)) {
                    press_.cancel();
                }
                break;
            }
            case Phase::Cancel:
                press_.cancel();
                if (swiping_) settle(swipe_.value() > m::kRowDeleteWidth / 2 ? m::kRowDeleteWidth : 0);
                swiping_ = false;
                break;
            case Phase::Up:
                if (swiping_) {
                    swiping_ = false;
                    float shown = swipe_.value();
                    if (shown > frame.w * 0.55f) {
                        slideAway();
                    } else {
                        bool opening = shown > m::kRowDeleteWidth / 2 && e.vx < 200.0f;
                        settle(opening ? m::kRowDeleteWidth : 0);
                    }
                } else if (wasOpen_) {
                    // Open: the capsule deletes, a tap anywhere else closes.
                    if (e.pos.x >= frame.w - m::kRowDeleteWidth) {
                        slideAway();
                    } else {
                        close();
                    }
                } else if (press_.active()) {
                    press_.release();
                    invalidate();
                    feedback(Feedback::Tap);
                    if (auto tap = row_.onTap) tap();
                    return;
                }
                break;
        }
        invalidate();
    }

    void draw(gfx::Canvas& c) override {
        int shift = static_cast<int>(std::lround(swipe_.value()));
        if (shift > 0) drawDelete(c, shift);
        c.save();
        c.translate(-shift, 0);
        // The content is a sheet shaped like the card, so what slides keeps the
        // card's corners and covers the capsule behind it.
        if (shift > 0) c.fillRoundRect(card_.inset(1), m::kSectionRadius - 1, gfx::kPaper);
        drawContent(c);
        c.restore();
    }

    void drawOverlay(gfx::Canvas& c) override {
        // Inverting the card's own shape, clipped to this row, gives the highlight
        // the card's corners on the first and last rows.
        if (press_.active()) {
            c.fillRoundRect(card_.inset(1), m::kSectionRadius - 1, gfx::Paint::invert());
        }
    }

private:
    ListView& list_;
    Row row_;
    core::Rect card_;
    View* accessory_ = nullptr;
    Switch* toggle_ = nullptr;
    Button* button_ = nullptr;
    StopRing* ring_ = nullptr;
    PressHighlight press_;
    Animated swipe_;  // how far the content has slid left, px
    float swipeBase_ = 0;
    bool swiping_ = false;
    bool wasOpen_ = false;

    // The Button or StopRing from row_.accessory.
    void setPressable() {
        const Accessory& acc = row_.accessory;
        Control* control = button_;
        if (button_ != nullptr) {
            button_->title = acc.title;
            button_->style = acc.on ? Button::Style::Filled : Button::Style::Outlined;
            button_->frame.w = std::max(button_->preferredWidth(), m::kRowButtonMinWidth);
            button_->frame.h = m::kRowButtonHeight;
        } else {
            ring_->setValue(acc.value);
            control = ring_;
        }
        control->enabled = static_cast<bool>(acc.onTap);
        control->onTap = [this] {
            if (auto tap = row_.accessory.onTap) tap();
        };
        control->invalidate();
    }

    void settle(int target) {
        swipe_.onFinish = nullptr;
        swipe_.animateTo(static_cast<float>(target), motion::kSelectCurve, motion::kSelectMs);
    }

    void slideAway() {
        swipe_.onFinish = [this] {
            if (auto gone = row_.onDelete) gone();
        };
        swipe_.animateTo(static_cast<float>(frame.w), Curve::EaseOut, motion::kSelectMs);
    }

    void placeAccessory() {
        if (accessory_ == nullptr) return;
        int shift = static_cast<int>(std::lround(swipe_.value()));
        accessory_->frame.x = frame.w - m::kRowInset - accessory_->frame.w - shift;
        accessory_->frame.y = (frame.h - accessory_->frame.h) / 2;
        invalidate();
    }

    void drawDelete(gfx::Canvas& c, int shift) {
        int inset = m::kRowDeleteInset;
        core::Rect capsule{frame.w - shift + inset, inset, shift - 2 * inset, frame.h - 2 * inset};
        if (capsule.w < capsule.h) return;
        c.fillRoundRect(capsule, std::min(capsule.h / 2, m::kSectionRadius - inset), gfx::kInk);
        const char* label = L("删除", "Delete");
        const gfx::Font& font = gfx::type::headline;
        if (font.width(label) + 12 <= capsule.w) {
            draw::text(c, capsule, label, font, gfx::Align::Center, gfx::kPaper);
        }
    }

    void drawContent(gfx::Canvas& c) {
        int left = m::kRowInset, right = frame.w - m::kRowInset;
        if (row_.destructive) {
            draw::text(c, {left, 0, right - left, frame.h}, row_.title, gfx::type::body,
                       gfx::Align::Center);
            return;
        }
        if (row_.appIcon) {
            core::Rect box{left, (frame.h - m::kRowAppIconBox) / 2, m::kRowAppIconBox, m::kRowAppIconBox};
            if (row_.icon != nullptr) {
                c.fillRoundRect(box, m::kRowAppIconRadius, gfx::kInk);
                draw::bitmapCentered(c, *row_.icon, box, gfx::kPaper);
            } else {
                c.strokeRoundRect(box, m::kRowAppIconRadius, gfx::kInk);
            }
            left = box.right() + m::kRowAppIconGap;
        } else if (row_.icon != nullptr) {
            core::Rect box{left, (frame.h - m::kRowIconBox) / 2, m::kRowIconBox, m::kRowIconBox};
            c.fillRoundRect(box, m::kRowIconRadius, gfx::kInk);
            draw::bitmapCentered(c, *row_.icon, box, gfx::kPaper);
            left = box.right() + m::kRowIconGap;
        }

        const Accessory& acc = row_.accessory;
        if (acc.kind == Accessory::Kind::Chevron) {
            draw::chevron(c, right - 3, frame.h / 2, m::kChevronSize + 2, draw::Direction::Right);
            right -= 6 + m::kRowAccessoryGap;
        } else if (acc.kind == Accessory::Kind::Checkmark) {
            if (acc.on) draw::checkmark(c, {right - 14, (frame.h - 14) / 2, 14, 14});
            right -= 14 + m::kRowAccessoryGap;
        } else if (accessory_ != nullptr) {
            right -= accessory_->frame.w + m::kRowAccessoryGap;
        }

        if (!row_.value.empty()) {
            // The value may take up to half the row; the title keeps the rest.
            const gfx::Font& font = gfx::type::footnote;
            int room = std::min(font.width(row_.value), (right - left) / 2);
            draw::text(c, {right - room, 0, room, frame.h}, row_.value, font, gfx::Align::Right);
            right -= room + m::kRowAccessoryGap;
        }

        if (row_.subtitle.empty()) {
            draw::text(c, {left, 0, right - left, frame.h}, row_.title, gfx::type::body);
        } else {
            // The two lines are laid out for kRowHeightSubtitle and centred in a taller row.
            int top = (frame.h - m::kRowHeightSubtitle) / 2;
            draw::text(c, {left, top + 7, right - left, 20}, row_.title, gfx::type::body);
            draw::text(c, {left, top + 28, right - left, 17}, row_.subtitle, gfx::type::footnote);
        }
    }
};

ListView::ListView() = default;
ListView::~ListView() = default;

void ListView::attach(ScrollView& scroll) {
    scroll_ = &scroll;
    scroll.content().add(this);
    // A list bounces even when short, so it always answers a drag.
    scroll.alwaysBounces = true;
}

void ListView::setHeader(View* header, std::function<int(int)> heightFor) {
    if (header_ != nullptr) remove(header_);
    header_ = header;
    headerHeight_ = std::move(heightFor);
    if (header_ != nullptr) add(header_);
    reload();
}

void ListView::setBottomPadding(int padding) {
    if (padding == bottomPadding_) return;
    bottomPadding_ = padding;
    arrange();
}

const Row& ListView::row(size_t index) const {
    return rows_[index]->row();
}

core::Rect ListView::rowFrame(size_t index) const {
    return rows_[index]->frame;
}

void ListView::closeSwipe(const ListRowView* except) {
    for (size_t i = 0; i < rowCount_; ++i) {
        if (rows_[i].get() != except && rows_[i]->open()) rows_[i]->close();
    }
}

void ListView::layout() {
    int width = parent() != nullptr ? parent()->frame.w : frame.w;
    if (width == width_) return;
    width_ = width;
    arrange();
}

void ListView::reload() {
    // Before the first layout there is no width to arrange for; layout() reloads.
    if (width_ > 0) arrange();
}

void ListView::arrange() {
    ListBuilder b;
    if (builder) builder(b);

    const gfx::Font& note = gfx::type::footnote;
    int textX = m::kSectionInset + m::kRowInset;
    int textW = width_ - 2 * textX;
    cards_.clear();
    size_t index = 0;
    int y = m::kListTopPadding;
    if (header_ != nullptr) {
        header_->frame = {0, 0, width_, headerHeight_ ? headerHeight_(width_) : header_->frame.h};
        header_->invalidate();
        y = header_->frame.h;
    }
    for (auto& section : b.sections_) {
        if (!cards_.empty()) y += m::kSectionGap;
        Card card;
        card.header = std::move(section.header);
        card.footer = std::move(section.footer);
        card.firstRow = index;
        card.rows = section.rows.size();
        if (!card.header.empty()) y += note.lineHeight + m::kSectionHeaderGap;
        int height = 0;
        for (const Row& row : section.rows) height += ListRowView::heightFor(row);
        card.rect = {m::kSectionInset, y, width_ - 2 * m::kSectionInset, height};

        int rowY = y;
        for (Row& row : section.rows) {
            if (index == rows_.size()) {
                rows_.push_back(std::make_unique<ListRowView>(*this));
                add(rows_.back().get());
            }
            ListRowView& view = *rows_[index++];
            int h = ListRowView::heightFor(row);
            view.frame = {card.rect.x, rowY, card.rect.w, h};
            view.hidden = false;
            view.assign(std::move(row), {0, y - rowY, card.rect.w, height});
            rowY += h;
        }
        y += height;
        if (!card.footer.empty()) {
            card.footerHeight = gfx::Canvas::measureTextBox(textW, card.footer, note);
            y += m::kSectionHeaderGap + card.footerHeight;
        }
        cards_.push_back(std::move(card));
    }
    // Spare row views are kept hidden, not destroyed: one of them may be the row
    // whose callback asked for this reload.
    rowCount_ = index;
    for (; index < rows_.size(); ++index) {
        if (!rows_[index]->hidden) rows_[index]->retire();
        rows_[index]->hidden = true;
    }

    height_ = y + bottomPadding_;
    frame = {0, 0, width_, height_};
    if (scroll_ != nullptr) scroll_->setContentLength(height_);
    invalidate();
}

void ListView::draw(gfx::Canvas& c) {
    const gfx::Font& note = gfx::type::footnote;
    int textX = m::kSectionInset + m::kRowInset;
    int textW = width_ - 2 * textX;
    for (const Card& card : cards_) {
        if (!card.header.empty()) {
            int top = card.rect.y - m::kSectionHeaderGap - note.lineHeight;
            draw::text(c, {textX, top, textW, note.lineHeight}, card.header, note);
        }
        if (!card.footer.empty()) {
            c.drawTextBox({textX, card.rect.bottom() + m::kSectionHeaderGap, textW, card.footerHeight},
                          card.footer, note, gfx::Align::Left, gfx::kInk, 0, false);
        }
    }
}

void ListView::drawOverlay(gfx::Canvas& c) {
    for (const Card& card : cards_) {
        for (size_t i = 1; i < card.rows; ++i) {
            const ListRowView& view = *rows_[card.firstRow + i];
            const core::Rect& row = view.frame;
            int left = ListRowView::separatorLeft(view.row());
            c.hline(row.x + left, row.y, row.w - left - m::kRowInset, gfx::Paint::tone(m::kHairlineTone));
        }
        c.strokeRoundRect(card.rect, m::kSectionRadius, gfx::kInk);
    }
}

}  // namespace ui
