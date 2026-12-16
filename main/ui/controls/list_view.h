// ListView: the inset grouped table. Sections are outlined cards of rows, with
// optional header and footer text; rows are described declaratively and rebuilt
// from a builder function by reload(), so a screen can refresh from a service
// snapshot at any time without losing the scroll position, a running switch
// animation or the touch in progress.
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "ui/controls/control_metrics.h"
#include "ui/scroll_view.h"
#include "ui/view.h"

namespace ui {

// What sits at the trailing end of a row.
struct Accessory {
    enum class Kind : uint8_t { None, Chevron, Switch, Checkmark, Spinner, Button, Progress, Custom };
    Kind kind = Kind::None;
    bool on = false;                     // Switch state; Checkmark shown; Button filled
    bool* bound = nullptr;               // Switch: also written on change
    std::function<void(bool)> onChange;  // Switch
    std::string title;                   // Button
    std::function<void()> onTap;         // Button (none shows it disabled), Progress
    float value = 0;                     // Progress, 0..1
    std::unique_ptr<View> view;          // Custom: sized by the caller, centred vertically

    static Accessory chevron();
    static Accessory toggle(bool on, std::function<void(bool)> onChange);
    // Reads the state from *value and writes it back before calling onChange.
    static Accessory toggle(bool* value, std::function<void(bool)> onChange = {});
    static Accessory checkmark(bool checked);
    static Accessory spinner();
    // A small capsule that acts by itself (the Store's Get), while a tap on the
    // rest of the row runs the row's onTap.
    static Accessory button(std::string title, bool filled, std::function<void()> onTap);
    // A StopRing showing `value`; onTap stops what it shows (the Store's download).
    static Accessory progress(float value, std::function<void()> onTap);
    static Accessory custom(std::unique_ptr<View> view);
};

// Every member has an initializer so that designated initialization of a few
// fields compiles without missing-field warnings.
struct Row {
    // Drawn as a paper glyph on a 26 px ink rounded square, like a settings icon.
    const gfx::Bitmap* icon = nullptr;
    // The icon is an app's 30 px glyph: drawn on a 40 px square in a 56 px row.
    // Without an icon (one still being fetched) the square is outlined.
    bool appIcon = false;
    std::string title{};
    std::string subtitle{};  // second line; makes the row taller
    std::string value{};     // trailing text before the accessory
    Accessory accessory{};
    bool destructive = false;  // a lone action: the title is centred
    // A row with onTap highlights when pressed.
    std::function<void()> onTap{};
    // Set to let the row be swiped left to delete. Called after the row has slid
    // away; remove the item and reload().
    std::function<void()> onDelete{};
};

class ListBuilder {
public:
    // Starts a new card. Rows added before any section go into an untitled one.
    void section(std::string header = {}, std::string footer = {});
    Row& row(Row row);

private:
    friend class ListView;
    struct Section {
        std::string header;
        std::string footer;
        std::vector<Row> rows;
    };
    std::vector<Section> sections_;
};

class ListRowView;

class ListView : public View {
public:
    ListView();
    ~ListView() override;

    // Describes the list. Called by reload().
    std::function<void(ListBuilder&)> builder;
    // Makes the list the content of `scroll` and keeps its content length in step.
    void attach(ScrollView& scroll);
    // Rebuilds the rows from the builder. Row views are reused in order, so a
    // handler may call this from inside its own row's callback.
    void reload();

    // A view above the first section, as wide as the list and as tall as
    // `heightFor(width)` says, asked at every reload (after the builder ran).
    // It sets its own margins. Not owned; null removes it.
    void setHeader(View* header, std::function<int(int width)> heightFor = {});
    View* header() const { return header_; }

    // Extra space below the last section (a floating tab bar).
    void setBottomPadding(int padding);
    int bottomPadding() const { return bottomPadding_; }
    int contentHeight() const { return height_; }

    size_t rowCount() const { return rowCount_; }
    // By position in the whole list, counting across sections.
    const Row& row(size_t index) const;
    core::Rect rowFrame(size_t index) const;
    // Closes a row left open by a swipe.
    void closeSwipe(const ListRowView* except = nullptr);

    void layout() override;
    void draw(gfx::Canvas& c) override;
    void drawOverlay(gfx::Canvas& c) override;

private:
    struct Card {
        core::Rect rect;
        std::string header;
        std::string footer;
        int footerHeight = 0;
        size_t firstRow = 0;
        size_t rows = 0;
    };

    ScrollView* scroll_ = nullptr;
    View* header_ = nullptr;
    std::function<int(int)> headerHeight_;
    std::vector<std::unique_ptr<ListRowView>> rows_;  // may hold spares beyond rowCount_
    std::vector<Card> cards_;
    size_t rowCount_ = 0;
    int width_ = 0;
    int height_ = 0;
    int bottomPadding_ = metrics::kListBottomPadding;

    void arrange();
};

}  // namespace ui
