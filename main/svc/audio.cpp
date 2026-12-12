#include "svc/audio.h"

#include <algorithm>
#include <cctype>
#include <mutex>
#include <numeric>

#include "core/l10n.h"
#include "hal/audio.h"
#include "hal/device.h"
#include "hal/hal.h"
#include "hal/storage.h"
#include "svc/notify.h"
#include "svc/settings.h"
#include "sys/runtime.h"

namespace svc::audio {
namespace {

namespace key = svc::settings::key;

constexpr const char* kMusicDir = "/sd/music";
constexpr uint32_t kMonitorMs = 250;      // while something is playing
constexpr uint32_t kCardPollMs = 10000;
constexpr uint32_t kRestartAfterMs = 3000;

struct StationDef {
    const char* nameZh;
    const char* nameEn;
    const char* aboutZh;
    const char* aboutEn;
    const char* url;
};
// Each played for a minute on the board, from a network in mainland China
// without a proxy, with the queue never running dry and the position keeping
// pace with the clock. The national broadcasters (CNR, CRI) send HLS with AAC,
// AsiaFM AAC or MP3 over Icecast. Stations abroad that a Chinese network
// reaches slowly (SomaFM, Radio France, Radio Paradise, Classic FM) were left
// out, and so were the Qingting FM relays, which send a 64 kbps stream at about
// 40 kbps.
constexpr StationDef kStations[] = {
    {"中国之声", "CNR Voice of China", "央广 · 新闻综合", "CNR · news", "http://ngcdn001.cnr.cn/live/zgzs/index.m3u8"},
    {"经济之声", "CNR Business Radio", "央广 · 财经", "CNR · business", "http://ngcdn001.cnr.cn/live/jjzs/index.m3u8"},
    {"音乐之声", "CNR Music Radio", "央广 · 流行音乐", "CNR · pop music", "http://ngcdn001.cnr.cn/live/yyzs/index.m3u8"},
    {"文艺之声", "CNR Arts Radio", "央广 · 文艺", "CNR · arts and culture", "http://ngcdn001.cnr.cn/live/wyzs/index.m3u8"},
    {"老年之声", "CNR Seniors Radio", "央广 · 中老年", "CNR · for older listeners",
     "http://ngcdn001.cnr.cn/live/lnzs/index.m3u8"},
    {"环球资讯", "CRI News Radio", "国际台 · 国际新闻", "CRI · world news", "http://sk.cri.cn/905.m3u8"},
    {"亚洲热歌台", "AsiaFM Hot Hits", "AsiaFM · 华语流行", "AsiaFM · Chinese pop",
     "http://hot.asiafm.net:8000/asiafm"},
    {"亚洲经典台", "AsiaFM Classics", "AsiaFM · 经典金曲", "AsiaFM · golden oldies", "http://goldfm.cn:8000/goldfm"},
    {"亚洲粤语台", "AsiaFM Cantonese", "AsiaFM · 粤语歌曲", "AsiaFM · Cantonese songs",
     "http://yyt.asiafm.net:8000/asiafm"},
    {"BBC World Service", "BBC World Service", "英国 · 国际新闻", "BBC · world news",
     "http://stream.live.vc.bbcmedia.co.uk/bbc_world_service"},
};
constexpr int kStationCount = static_cast<int>(std::size(kStations));

struct State {
    std::vector<Track> tracks;
    bool card = false;
    bool scanning = false;

    Source source = Source::None;
    int index = -1;
    bool loaded = false;        // hal::media holds our source (playing, paused or loading)
    bool waiting = false;       // start or resume once the interruptions end
    bool skipped = false;       // library: the previous track failed too
    std::string error;
    Repeat repeat = Repeat::Off;
    bool shuffle = false;
    std::vector<int> order;     // play order over tracks; a permutation when shuffling
    int interruptions = 0;
    int volumeFloor = 0;
    int adjusting = -1;         // the volume a slider is moving, not yet stored
    hal::media::State seen = hal::media::State::Stopped;
    std::string seenTitle;
    std::string activity;       // title in the live activity, empty when there is none
};

std::mutex gMutex;
State g;
uint32_t gVersion = 0;
// UI thread only.
sys::TimerId gMonitor = 0, gCardPoll = 0;

void bumpLocked() {
    ++gVersion;
    hal::wakeUi();
}

std::string lower(std::string_view text) {
    std::string out(text);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool isMp3(const std::string& name) { return name.size() > 4 && lower(name).ends_with(".mp3"); }

std::string_view trim(std::string_view text) {
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
    return text;
}

// ---- Queue ---------------------------------------------------------------

int orderPositionLocked() {
    const auto it = std::find(g.order.begin(), g.order.end(), g.index);
    return it == g.order.end() ? -1 : static_cast<int>(it - g.order.begin());
}

// Rebuilds the play order. When shuffling, `first` leads so that the track being
// played is not repeated before every other one has had its turn.
void buildOrderLocked(int first) {
    g.order.resize(g.tracks.size());
    std::iota(g.order.begin(), g.order.end(), 0);
    if (!g.shuffle || g.order.empty()) return;
    for (size_t i = g.order.size() - 1; i > 0; --i) {
        uint32_t r = 0;
        hal::sys::random(&r, sizeof r);
        std::swap(g.order[i], g.order[r % (i + 1)]);
    }
    const auto it = std::find(g.order.begin(), g.order.end(), first);
    if (it != g.order.end()) std::iter_swap(g.order.begin(), it);
}

std::string sourceLocked() {
    if (g.source == Source::Library) return g.tracks[static_cast<size_t>(g.index)].path;
    return kStations[g.index].url;
}

std::string titleLocked() {
    if (g.source == Source::Radio) return L(kStations[g.index].nameZh, kStations[g.index].nameEn);
    return g.source == Source::Library ? g.tracks[static_cast<size_t>(g.index)].title : "";
}

void ensureMonitor();

void resumeLocked() {
    hal::media::resume();
    bumpLocked();
    sys::post(ensureMonitor);
}

// Starts the current item, or leaves it waiting while the speaker is taken.
void startLocked() {
    g.error.clear();
    g.waiting = g.interruptions > 0;
    g.loaded = !g.waiting;
    if (g.loaded) hal::media::play(sourceLocked());
    else hal::media::stop();
    g.seen = hal::media::State::Loading;
    bumpLocked();
    sys::post(ensureMonitor);
}

void stopLocked(const std::string& error) {
    hal::media::stop();
    g.loaded = g.waiting = false;
    g.error = error;
    bumpLocked();
}

void selectLocked(Source source, int index) {
    g.source = source;
    g.index = index;
    if (source == Source::Radio) settings::setInt(key::kLastStation, index);
    startLocked();
}

void playLocked() {
    if (g.waiting) return;
    if (g.loaded) {
        if (hal::media::status().state != hal::media::State::Paused) return;
        // Asked for during an alarm or a conversation: it starts when that ends.
        if (g.interruptions > 0) {
            g.waiting = true;
            bumpLocked();
        } else {
            resumeLocked();
        }
    } else if (g.source != Source::None) {
        startLocked();
    } else if (!g.tracks.empty()) {
        selectLocked(Source::Library, g.order.front());
    } else {
        selectLocked(Source::Radio, std::clamp(settings::getInt(key::kLastStation), 0, kStationCount - 1));
    }
}

void pauseLocked() {
    if (g.waiting) {
        g.waiting = false;  // paused while interrupted: do not come back afterwards
        bumpLocked();
    } else if (g.loaded && g.source == Source::Radio) {
        stopLocked("");  // a live stream cannot be held: it is joined again on play
    } else if (g.loaded) {
        hal::media::pause();
        bumpLocked();
    }
}

// Moves through the play order. Returns false at either end when not wrapping.
bool stepLocked(int delta, bool wrap) {
    if (g.source == Source::Radio) {
        selectLocked(Source::Radio, (g.index + delta + kStationCount) % kStationCount);
        return true;
    }
    const int count = static_cast<int>(g.order.size());
    if (g.source != Source::Library || count == 0) return false;
    int position = orderPositionLocked() + delta;
    if (position < 0 || position >= count) {
        if (!wrap) return false;
        if (delta > 0) buildOrderLocked(-1);  // a new round is a new shuffle
        position = (position + count) % count;
    }
    selectLocked(Source::Library, g.order[static_cast<size_t>(position)]);
    return true;
}

// ---- Monitor (UI thread) -------------------------------------------------

// Shows the title in the status bar while music plays; reposts only on change.
void publishActivityLocked(const std::string& title) {
    if (title == g.activity) return;
    g.activity = title;
    if (title.empty()) notify::clearActivity(notify::Activity::Music);
    else notify::setActivity(notify::Activity::Music, "music_note", title);
}

// Follows the platform's player while it has something to do; stops itself when
// playback is paused or over, so an idle device is not woken.
void monitor() {
    std::lock_guard lock(gMutex);
    const hal::media::Status status = g.loaded ? hal::media::status() : hal::media::Status{};
    if (status.state == hal::media::State::Playing) g.skipped = false;
    if (status.state == hal::media::State::Ended) {
        if (g.repeat == Repeat::One) startLocked();
        else if (!stepLocked(+1, g.repeat == Repeat::All)) stopLocked("");
    } else if (status.state == hal::media::State::Failed) {
        if (g.source == Source::Library && !g.skipped && g.tracks.size() > 1) {
            // One unreadable file should not end the music; two in a row probably
            // means the card is gone.
            g.skipped = true;
            stepLocked(+1, true);
        } else {
            stopLocked(status.error.empty() ? L("无法播放", "Cannot play") : status.error);
        }
    } else if (status.state != g.seen || status.title != g.seenTitle) {
        g.seen = status.state;
        g.seenTitle = status.title;
        bumpLocked();
    }
    const bool active = g.loaded && hal::media::status().state != hal::media::State::Paused;
    if (!active) {
        sys::cancel(gMonitor);
        gMonitor = 0;
    }
    const bool playing = active && status.state == hal::media::State::Playing;
    publishActivityLocked(!playing ? "" : !status.title.empty() ? status.title : titleLocked());
}

void ensureMonitor() {
    if (gMonitor == 0) gMonitor = sys::every(kMonitorMs, monitor);
}

// ---- Library -------------------------------------------------------------

void addFolder(const std::string& dir, const std::string& album, std::vector<Track>& out,
               std::vector<std::string>* subfolders) {
    std::vector<hal::fs::Entry> entries;
    if (!hal::fs::list(dir, entries)) return;
    std::sort(entries.begin(), entries.end(),
              [](const hal::fs::Entry& a, const hal::fs::Entry& b) { return naturalLess(a.name, b.name); });
    for (const hal::fs::Entry& entry : entries) {
        if (entry.directory) {
            if (subfolders != nullptr && !entry.name.starts_with(".")) subfolders->push_back(entry.name);
        } else if (isMp3(entry.name)) {
            Track track = trackFromFileName(entry.name);
            track.path = dir + "/" + entry.name;
            track.album = album;
            out.push_back(std::move(track));
        }
    }
}

// Blocking: reads the card.
void scan() {
    std::vector<Track> tracks;
    const bool card = hal::fs::mountSd();
    if (card) {
        std::vector<std::string> albums;
        addFolder(kMusicDir, "", tracks, &albums);
        for (const std::string& album : albums) addFolder(std::string(kMusicDir) + "/" + album, album, tracks, nullptr);
    }
    std::lock_guard lock(gMutex);
    g.scanning = false;
    g.card = card;
    const std::string playing = g.source == Source::Library && g.index >= 0 ? g.tracks[static_cast<size_t>(g.index)].path : "";
    g.tracks = std::move(tracks);
    if (g.source == Source::Library) {
        // Keep following the song being played if it is still there.
        const auto it = std::find_if(g.tracks.begin(), g.tracks.end(), [&](const Track& t) { return t.path == playing; });
        if (it == g.tracks.end()) {
            stopLocked("");
            g.source = Source::None;
            g.index = -1;
        } else {
            g.index = static_cast<int>(it - g.tracks.begin());
        }
    }
    buildOrderLocked(g.index);
    bumpLocked();
}

// Notices a card being inserted or removed.
void pollCard() {
    sys::async([] {
        const bool card = hal::fs::mountSd();
        bool changed = false;
        {
            std::lock_guard lock(gMutex);
            changed = card != g.card && !g.scanning;
        }
        if (changed) rescan();
    });
}

}  // namespace

bool naturalLess(std::string_view a, std::string_view b) {
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        const auto digit = [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; };
        if (digit(a[i]) && digit(b[j])) {
            size_t ie = i, je = j;
            while (ie < a.size() && digit(a[ie])) ++ie;
            while (je < b.size() && digit(b[je])) ++je;
            // Compare the runs as numbers: without leading zeros, longer is larger.
            std::string_view na = a.substr(i, ie - i), nb = b.substr(j, je - j);
            while (na.size() > 1 && na.front() == '0') na.remove_prefix(1);
            while (nb.size() > 1 && nb.front() == '0') nb.remove_prefix(1);
            if (na.size() != nb.size()) return na.size() < nb.size();
            if (na != nb) return na < nb;
            i = ie;
            j = je;
            continue;
        }
        const int ca = std::tolower(static_cast<unsigned char>(a[i]));
        const int cb = std::tolower(static_cast<unsigned char>(b[j]));
        if (ca != cb) return ca < cb;
        ++i;
        ++j;
    }
    return a.size() - i < b.size() - j;
}

Track trackFromFileName(const std::string& fileName) {
    std::string base = isMp3(fileName) ? fileName.substr(0, fileName.size() - 4) : fileName;
    // Names without spaces usually use underscores for them.
    if (base.find(' ') == std::string::npos) std::replace(base.begin(), base.end(), '_', ' ');
    std::string_view rest = trim(base);

    // A leading track number: "01 - ", "1. ", "03_"; a bare "07 " only with a
    // leading zero, so that "99 Luftballons" keeps its name.
    size_t digits = 0;
    while (digits < rest.size() && std::isdigit(static_cast<unsigned char>(rest[digits]))) ++digits;
    if (digits >= 1 && digits <= 3) {
        std::string_view after = trim(rest.substr(digits));
        const bool separated = !after.empty() && (after[0] == '.' || after[0] == '-' || after[0] == '_');
        if (separated) after = trim(after.substr(1));
        const bool spaced = rest[0] == '0' && rest.size() > digits && rest[digits] == ' ';
        if (!after.empty() && (separated || spaced)) rest = after;
    }

    Track track;
    const size_t dash = rest.find(" - ");
    if (dash != std::string_view::npos && dash > 0 && dash + 3 < rest.size()) {
        track.artist = trim(rest.substr(0, dash));
        track.title = trim(rest.substr(dash + 3));
    } else {
        track.title = rest;
    }
    return track;
}

void begin() {
    sys::cancel(gMonitor);
    sys::cancel(gCardPoll);
    gMonitor = 0;
    {
        std::lock_guard lock(gMutex);
        g = State{};
        bumpLocked();
    }
    hal::media::stop();
    hal::audio::setVolume(volume());
    gCardPoll = sys::every(kCardPollMs, pollCard);
    rescan();
}

uint32_t version() {
    std::lock_guard lock(gMutex);
    return gVersion;
}

NowPlaying snapshot() {
    std::lock_guard lock(gMutex);
    NowPlaying now;
    now.source = g.source;
    now.index = g.index;
    now.error = g.error;
    now.repeat = g.repeat;
    now.shuffle = g.shuffle;
    if (g.source == Source::Radio) {
        const StationDef& station = kStations[g.index];
        now.count = kStationCount;
        now.title = titleLocked();
        now.subtitle = L(station.aboutZh, station.aboutEn);
    } else if (g.source == Source::Library) {
        now.count = static_cast<int>(g.tracks.size());
        now.title = titleLocked();
        now.subtitle = g.tracks[static_cast<size_t>(g.index)].artist;
    }
    if (g.waiting) now.state = PlayState::Paused;
    if (!g.loaded) return now;
    const hal::media::Status status = hal::media::status();
    now.positionMs = status.positionMs;
    now.durationMs = status.durationMs;
    switch (status.state) {
    case hal::media::State::Loading: now.state = PlayState::Loading; break;
    case hal::media::State::Playing: now.state = PlayState::Playing; break;
    case hal::media::State::Paused: now.state = PlayState::Paused; break;
    default: break;
    }
    if (g.source == Source::Library) {
        // Tags win over the file name; a stream's metadata names the programme.
        if (!status.title.empty()) now.title = status.title;
        if (!status.artist.empty()) now.subtitle = status.artist;
    } else if (!status.title.empty()) {
        now.subtitle = status.title;
    }
    return now;
}

namespace {

int volumeLocked() {
    return g.adjusting >= 0 ? g.adjusting : std::clamp(settings::getInt(key::kVolume), 0, 100);
}

}  // namespace

int volume() {
    std::lock_guard lock(gMutex);
    return volumeLocked();
}

void setVolume(int percent) {
    percent = std::clamp(percent, 0, 100);
    settings::setInt(key::kVolume, percent);
    std::lock_guard lock(gMutex);
    g.adjusting = -1;
    hal::audio::setVolume(std::max(percent, g.volumeFloor));
    bumpLocked();
}

void adjustVolume(int percent) {
    std::lock_guard lock(gMutex);
    g.adjusting = std::clamp(percent, 0, 100);
    hal::audio::setVolume(std::max(g.adjusting, g.volumeFloor));
    bumpLocked();
}

void setVolumeFloor(int percent) {
    std::lock_guard lock(gMutex);
    g.volumeFloor = percent;
    hal::audio::setVolume(std::max(volumeLocked(), percent));
}

std::vector<Track> library() {
    std::lock_guard lock(gMutex);
    return g.tracks;
}

bool cardPresent() {
    std::lock_guard lock(gMutex);
    return g.card;
}

void rescan() {
    {
        std::lock_guard lock(gMutex);
        if (g.scanning) return;
        g.scanning = true;
    }
    sys::async(scan);
}

std::vector<Station> stations() {
    std::vector<Station> out;
    for (const StationDef& s : kStations) out.push_back({L(s.nameZh, s.nameEn), L(s.aboutZh, s.aboutEn)});
    return out;
}

void playTrack(int index) {
    std::lock_guard lock(gMutex);
    if (index < 0 || index >= static_cast<int>(g.tracks.size())) return;
    g.skipped = false;
    if (g.shuffle) buildOrderLocked(index);
    selectLocked(Source::Library, index);
}

void playStation(int index) {
    std::lock_guard lock(gMutex);
    if (index < 0 || index >= kStationCount) return;
    selectLocked(Source::Radio, index);
}

void play() {
    std::lock_guard lock(gMutex);
    playLocked();
}

void pause() {
    std::lock_guard lock(gMutex);
    pauseLocked();
}

void toggle() {
    std::lock_guard lock(gMutex);
    if (g.waiting || (g.loaded && hal::media::status().state != hal::media::State::Paused)) pauseLocked();
    else playLocked();
}

void next() {
    std::lock_guard lock(gMutex);
    g.skipped = false;
    stepLocked(+1, true);
}

void previous() {
    std::lock_guard lock(gMutex);
    g.skipped = false;
    if (g.source == Source::Library && g.loaded && hal::media::status().positionMs > kRestartAfterMs) {
        hal::media::seek(0);
        bumpLocked();
    } else {
        stepLocked(-1, true);
    }
}

void seek(uint32_t positionMs) {
    std::lock_guard lock(gMutex);
    if (g.source != Source::Library || !g.loaded) return;
    hal::media::seek(positionMs);
    bumpLocked();
}

void stop() {
    std::lock_guard lock(gMutex);
    stopLocked("");
}

void setRepeat(Repeat repeat) {
    std::lock_guard lock(gMutex);
    g.repeat = repeat;
    bumpLocked();
}

void setShuffle(bool shuffle) {
    std::lock_guard lock(gMutex);
    g.shuffle = shuffle;
    buildOrderLocked(g.source == Source::Library ? g.index : -1);
    bumpLocked();
}

void beginInterruption() {
    std::lock_guard lock(gMutex);
    if (g.interruptions++ > 0 || !g.loaded) return;
    const hal::media::State state = hal::media::status().state;
    if (state != hal::media::State::Playing && state != hal::media::State::Loading) return;
    g.waiting = true;
    if (g.source == Source::Radio) {
        hal::media::stop();
        g.loaded = false;
    } else {
        hal::media::pause();
    }
    bumpLocked();
}

void endInterruption() {
    std::lock_guard lock(gMutex);
    if (g.interruptions == 0 || --g.interruptions > 0 || !g.waiting) return;
    g.waiting = false;
    if (g.loaded) resumeLocked();
    else startLocked();
}

}  // namespace svc::audio
