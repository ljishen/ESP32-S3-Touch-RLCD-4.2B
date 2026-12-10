#include <cmath>
#include <cstdlib>

#include "platform/host/host.h"
#include "svc/notify.h"
#include "svc/settings.h"
#include "svc/sounds.h"
#include "test.h"

namespace {

namespace sounds = svc::sounds;
using sounds::Sound;

constexpr int kRate = 48000;

int peakOf(const sounds::Pcm& pcm) {
    int peak = 0;
    for (size_t i = 0; i < pcm.count; ++i) peak = std::max(peak, std::abs(pcm.samples[i]));
    return peak;
}

void boot() {
    host::reset();
    svc::settings::begin();
    svc::notify::begin();
}

}  // namespace

TEST(sounds_have_the_designed_lengths) {
    struct Row {
        Sound sound;
        double seconds;
    };
    const Row rows[] = {{Sound::Tap, 0.020},  {Sound::Toggle, 0.030},         {Sound::Success, 0.30},
                        {Sound::Error, 0.26}, {Sound::AssistantBegin, 0.22},  {Sound::AssistantEnd, 0.22},
                        {Sound::Chime, 1.40}, {Sound::Alarm, 2.40},           {Sound::Timer, 1.00}};
    size_t bytes = 0;
    for (const Row& row : rows) {
        const sounds::Pcm pcm = sounds::pcm(row.sound);
        CHECK(std::abs(static_cast<double>(pcm.count) - row.seconds * kRate) <= 1.0);
        bytes += pcm.count * sizeof(int16_t);
    }
    CHECK_EQ(std::size(rows), static_cast<size_t>(Sound::Count));
    CHECK(bytes < 600 * 1024);
}

TEST(sounds_peak_at_minus_six_dbfs) {
    for (int i = 0; i < static_cast<int>(Sound::Count); ++i) {
        const int peak = peakOf(sounds::pcm(static_cast<Sound>(i)));
        CHECK(peak >= 16000 && peak <= 16384);
    }
}

TEST(sounds_start_and_end_without_a_click) {
    for (int i = 0; i < static_cast<int>(Sound::Count); ++i) {
        const sounds::Pcm pcm = sounds::pcm(static_cast<Sound>(i));
        CHECK_EQ(pcm.samples[0], 0);
        CHECK_EQ(pcm.samples[pcm.count - 1], 0);
        // No jump anywhere near either end: the first and last steps are small.
        CHECK(std::abs(pcm.samples[1]) < 400);
        CHECK(std::abs(pcm.samples[pcm.count - 2]) < 400);
    }
}

TEST(sounds_loops_are_quiet_and_continuous_at_the_seam) {
    for (Sound sound : {Sound::Alarm, Sound::Timer}) {
        const sounds::Pcm pcm = sounds::pcm(sound);
        // The pattern has rung out before the buffer ends, so the wrap from the last
        // sample to the first joins silence to silence.
        int tail = 0;
        for (size_t i = pcm.count - kRate / 100; i < pcm.count; ++i) tail = std::max(tail, std::abs(pcm.samples[i]));
        CHECK(tail < 330);  // below -40 dBFS over the last 10 ms
        CHECK(std::abs(pcm.samples[0] - pcm.samples[pcm.count - 1]) < 50);
        // The largest step inside the sound is far larger than the step at the seam.
        int step = 0;
        for (size_t i = 1; i < pcm.count; ++i) step = std::max(step, std::abs(pcm.samples[i] - pcm.samples[i - 1]));
        CHECK(step > 500);
    }
}

TEST(sounds_synthesis_is_deterministic) {
    for (int i = 0; i < static_cast<int>(Sound::Count); ++i) {
        const Sound sound = static_cast<Sound>(i);
        const std::vector<int16_t> a = sounds::synthesise(sound);
        const std::vector<int16_t> b = sounds::synthesise(sound);
        CHECK(a == b);
        const sounds::Pcm kept = sounds::pcm(sound);
        CHECK(std::vector<int16_t>(kept.samples, kept.samples + kept.count) == a);
        CHECK_EQ(sounds::pcm(sound).samples, kept.samples);  // built once, then kept
    }
}

TEST(sounds_touch_sounds_follow_the_setting) {
    boot();
    sounds::play(Sound::Tap);
    sounds::play(Sound::Toggle);
    CHECK_EQ(host::activePcmVoices(), 0);
    svc::settings::setBool(svc::settings::key::kTouchSounds, true);
    sounds::play(Sound::Tap);
    CHECK_EQ(host::activePcmVoices(), 1);
    host::advance(25);
    CHECK_EQ(host::activePcmVoices(), 0);
}

TEST(sounds_do_not_disturb_silences_all_but_ringing) {
    boot();
    svc::settings::setBool(svc::settings::key::kTouchSounds, true);
    svc::settings::setBool(svc::settings::key::kDoNotDisturb, true);
    for (Sound sound : {Sound::Tap, Sound::Success, Sound::Error, Sound::Chime, Sound::AssistantBegin}) sounds::play(sound);
    CHECK_EQ(host::activePcmVoices(), 0);
    sounds::play(Sound::Timer);
    CHECK_EQ(host::activePcmVoices(), 1);
    const int handle = sounds::playLoop(Sound::Alarm);
    CHECK(handle != 0);
    host::advance(60000);
    CHECK_EQ(host::activePcmVoices(), 1);  // the loop goes on, the one-shot is over
    sounds::stop(handle);
    CHECK_EQ(host::activePcmVoices(), 0);
}
