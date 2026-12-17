// Music's two tabs: the songs on the card and the radio stations.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "svc/audio.h"
#include "ui/controls/empty_state.h"
#include "ui/controls/list_screen.h"

namespace app::music {

// What of the player a list shows: its rows are rebuilt only when this changes.
struct Current {
    svc::audio::Source source = svc::audio::Source::None;
    svc::audio::PlayState state = svc::audio::PlayState::Stopped;
    int index = -1;
    std::string error;

    bool operator==(const Current&) const = default;
    static Current of(const svc::audio::NowPlaying& now) { return {now.source, now.state, now.index, now.error}; }
};

class LibraryTab : public ui::ListScreen {
public:
    LibraryTab();

    // Space the floating bars take at the bottom.
    void setBottomClearance(int clearance);
    // Called when the navigation bar configuration changed (the large title is
    // dropped while there is nothing to list).
    std::function<void()> onBarChanged;
    // "" while there are songs, else "nocard" or "nosongs".
    const char* emptyKind() const;

    void build(ui::ListBuilder& b) override;
    void onAppear() override;
    void layout() override;
    void tick(uint32_t nowMs) override;

private:
    ui::EmptyState empty_;
    std::shared_ptr<const svc::audio::Library> library_ = svc::audio::library();
    // Lengths learned as songs are played: the service knows a file's duration
    // only once it has been opened.
    std::map<std::string, uint32_t> durations_;
    svc::audio::NowPlaying now_;
    bool card_ = false;
    bool synced_ = false;
    int clearance_ = 0;
    uint32_t version_ = 0;

    void sync();
};

class RadioTab : public ui::ListScreen {
public:
    RadioTab();

    void setBottomClearance(int clearance) { list().setBottomPadding(clearance); }

    void build(ui::ListBuilder& b) override;
    void onAppear() override;
    void tick(uint32_t nowMs) override;

private:
    svc::audio::NowPlaying now_;
    bool online_ = false;
    uint32_t version_ = 0;
    uint32_t networkVersion_ = 0;

    void sync();
    void tune(int index);
};

}  // namespace app::music
