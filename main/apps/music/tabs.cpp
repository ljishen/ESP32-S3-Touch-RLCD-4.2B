#include "apps/music/tabs.h"

#include <algorithm>

#include "apps/music/format.h"
#include "apps/music/now_playing.h"
#include "apps/music/widgets.h"
#include "core/l10n.h"
#include "gfx/icons.h"
#include "svc/network.h"
#include "sys/app.h"
#include "ui/controls/alert.h"

namespace app::music {

namespace {

namespace audio = svc::audio;
using audio::PlayState;
using audio::Source;

// The icon is dropped when the mini player leaves too little room for it.
constexpr int kEmptyStateWithIcon = 128;

// A tap on a row. The one that is on already opens Now Playing; a paused one
// carries on from where it was.
void activate(Source source, int index) {
    audio::NowPlaying now = audio::snapshot();
    bool current = now.source == source && now.index == index;
    if (current && offersPause(now.state)) {
        presentNowPlaying();
    } else if (current && now.state == PlayState::Paused) {
        audio::play();
    } else if (source == Source::Library) {
        audio::playTrack(index);
    } else {
        audio::playStation(index);
    }
}

bool sameTracks(const std::vector<audio::Track>& a, const std::vector<audio::Track>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(),
                      [](const audio::Track& x, const audio::Track& y) { return x.path == y.path; });
}

}  // namespace

// ---- Library ---------------------------------------------------------------

LibraryTab::LibraryTab()
    : ui::ListScreen(L("资料库", "Library")), empty_(&gfx::icon::music_note_2_56, "") {
    empty_.hidden = true;
    add(&empty_);
    sync();
}

const char* LibraryTab::emptyKind() const {
    return !library_->tracks.empty() ? "" : card_ ? "nosongs" : "nocard";
}

void LibraryTab::setBottomClearance(int clearance) {
    clearance_ = clearance;
    list().setBottomPadding(clearance);
    setNeedsLayout();
}

void LibraryTab::onAppear() {
    // Songs copied to the card since the last look show up when the app is opened.
    audio::rescan();
    sync();
}

void LibraryTab::tick(uint32_t) {
    if (audio::version() != version_) sync();
}

void LibraryTab::sync() {
    version_ = audio::version();
    audio::NowPlaying now = audio::snapshot();
    const std::shared_ptr<const audio::Library> library = audio::library();
    const std::vector<audio::Track>& tracks = library->tracks;
    bool card = audio::cardPresent();

    bool learned = false;
    if (now.source == Source::Library && now.durationMs > 0 && now.index < static_cast<int>(tracks.size())) {
        uint32_t& known = durations_[tracks[static_cast<size_t>(now.index)].path];
        learned = known != now.durationMs;
        known = now.durationMs;
    }
    bool listChanged = !sameTracks(tracks, library_->tracks) || library->cut != library_->cut || card != card_;
    if (synced_ && !learned && !listChanged && Current::of(now) == Current::of(now_)) return;
    synced_ = true;
    now_ = std::move(now);
    library_ = library;
    card_ = card;

    bool empty = tracks.empty();
    empty_.title = card_ ? L("没有歌曲", "No Songs") : L("未插入存储卡", "No SD Card");
    empty_.message = L("将 MP3 文件放入存储卡的 music 文件夹。", "Put MP3 files in the music folder on the SD card.");
    if (largeTitle == empty) {
        empty_.hidden = !empty;
        scroll().hidden = empty;
        // The large title would push the explanation off a screen this small.
        largeTitle = !empty;
        if (onBarChanged) onBarChanged();
    }
    setNeedsLayout();
    reload();
    invalidate();
}

void LibraryTab::layout() {
    ui::ListScreen::layout();
    core::Rect content = contentRect();
    empty_.frame = {content.x, content.y, content.w, content.h - clearance_};
    empty_.icon = empty_.frame.h >= kEmptyStateWithIcon ? &gfx::icon::music_note_2_56 : nullptr;
    empty_.setNeedsLayout();
}

void LibraryTab::build(ui::ListBuilder& b) {
    const std::vector<Section> sections = sectionsOf(library_->tracks);
    const std::string limit = std::to_string(audio::kMaxTracks);
    for (const Section& section : sections) {
        const bool cut = &section == &sections.back() && library_->cut;
        b.section(section.album, !cut ? ""
                                      : L("歌曲太多，只列出前 ", "Too many songs: only the first ") + limit +
                                            L(" 首。", " are listed."));
        for (int index = section.first; index < section.first + section.count; ++index) {
            const audio::Track& track = library_->tracks[static_cast<size_t>(index)];
            bool current = now_.source == Source::Library && now_.index == index;
            ui::Row row{.title = track.title, .subtitle = track.artist, .onTap = [index] { activate(Source::Library, index); }};
            if (auto known = durations_.find(track.path); known != durations_.end()) row.value = clockText(known->second);
            if (current) {
                row.accessory = currentMark(now_);
                if (!now_.error.empty()) row.subtitle = now_.error;
            }
            b.row(std::move(row));
        }
    }
}

// ---- Radio -----------------------------------------------------------------

RadioTab::RadioTab() : ui::ListScreen(L("电台", "Radio")) {
    sync();
}

void RadioTab::onAppear() {
    sync();
}

void RadioTab::tick(uint32_t) {
    if (audio::version() == version_ && svc::network::version() == networkVersion_) return;
    audio::NowPlaying now = audio::snapshot();
    bool online = svc::network::connected();
    bool changed = !(Current::of(now) == Current::of(now_)) || online != online_;
    version_ = audio::version();
    networkVersion_ = svc::network::version();
    if (changed) sync();
}

void RadioTab::sync() {
    version_ = audio::version();
    networkVersion_ = svc::network::version();
    now_ = audio::snapshot();
    online_ = svc::network::connected();
    reload();
    invalidate();
}

void RadioTab::tune(int index) {
    if (svc::network::connected()) {
        activate(Source::Radio, index);
        return;
    }
    ui::Alert::show(L("未连接网络", "No Network"), L("收听电台需要连接 Wi-Fi。", "Radio needs a Wi-Fi connection."),
                    {{L("取消", "Cancel"), ui::AlertButton::Role::Cancel, {}},
                     {L("设置", "Settings"), ui::AlertButton::Role::Default, [] { sys::openApp("settings", "wifi"); }}},
                    &sys::modals());
}

void RadioTab::build(ui::ListBuilder& b) {
    b.section({}, online_ ? "" : L("未连接 Wi-Fi，暂时无法收听电台。", "Not connected to Wi-Fi. Stations cannot play."));
    std::vector<audio::Station> stations = audio::stations();
    for (int index = 0; index < static_cast<int>(stations.size()); ++index) {
        const audio::Station& station = stations[static_cast<size_t>(index)];
        ui::Row row{.title = station.name, .subtitle = station.description, .onTap = [this, index] { tune(index); }};
        if (now_.source == Source::Radio && now_.index == index) {
            row.accessory = currentMark(now_);
            if (!now_.error.empty()) row.subtitle = now_.error;
        }
        b.row(std::move(row));
    }
}

}  // namespace app::music
