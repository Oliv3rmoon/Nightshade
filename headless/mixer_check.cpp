// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
// Host check of the launcher's sounds under fast navigation (tools/check-mixer.py): the mixer is
// rendered directly, as the audio thread does, and its output measured.
//
// usage: mixer_check <shipped ui/sounds folder> <scratch folder>

#include "pe/audio/mixer.hpp"
#include "pe/audio/sounds.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

using namespace pe::audio;

namespace
{

int failures = 0;

template <class... Args>
void expect(bool ok, const char *pattern, Args... args)
{
    char text[256];
    std::snprintf(text, sizeof(text), pattern, args...);
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", text);
    failures += ok ? 0 : 1;
}

// Rendered in 64-frame grains, finer than the console's 256 (pe/platform/audio_out.hpp), so a
// voice that fades out within one console grain is still counted while it plays.
constexpr int kGrain = 64;
constexpr int kLauncherFrame = kSampleRate / 60; // audio frames per 60 Hz launcher frame
constexpr int kMs = kSampleRate / 1000;
constexpr double kFullScale = 32767.0;

// A 48 kHz 16-bit mono WAV, as tools/launcher/process-sfx.py writes them.
bool write_wav(const std::string &path, const std::vector<float> &mono)
{
    std::string data;
    auto u16 = [&data](std::uint32_t v) {
        data.push_back(static_cast<char>(v & 0xff));
        data.push_back(static_cast<char>((v >> 8) & 0xff));
    };
    auto u32 = [&u16](std::uint32_t v) {
        u16(v & 0xffff);
        u16(v >> 16);
    };
    const std::uint32_t bytes = static_cast<std::uint32_t>(mono.size() * 2);
    data += "RIFF";
    u32(36 + bytes);
    data += "WAVEfmt ";
    u32(16);
    u16(1); // PCM
    u16(1); // mono
    u32(kSampleRate);
    u32(kSampleRate * 2);
    u16(2);
    u16(16);
    data += "data";
    u32(bytes);
    for (const float s : mono)
        u16(static_cast<std::uint16_t>(
            static_cast<std::int16_t>(std::lrint(std::clamp(s, -1.0f, 1.0f) * 32767.0f))));
    std::FILE *file = std::fopen(path.c_str(), "wb");
    if (file == nullptr)
        return false;
    const bool written = std::fwrite(data.data(), 1, data.size(), file) == data.size();
    return std::fclose(file) == 0 && written;
}

// A synthetic stress sound, far longer than the shipped ticks (50-60 ms) so that repeats at
// navigation speed overlap unless the cue restarts: 400 ms of 1 kHz with process-sfx.py's 2 ms
// fade in, then a straight decay. Every cue gets one in the stress folder.
std::vector<float> long_tick()
{
    std::vector<float> mono(static_cast<std::size_t>(400 * kMs));
    for (std::size_t i = 0; i < mono.size(); ++i)
    {
        const double t = static_cast<double>(i) / kSampleRate;
        const double attack = std::min(1.0, t / 0.002);
        const double decay = 1.0 - static_cast<double>(i) / static_cast<double>(mono.size());
        mono[i] = static_cast<float>(0.35 * attack * decay * std::sin(6.283185307179586 * 1000.0 * t));
    }
    return mono;
}

struct Run
{
    std::unique_ptr<Mixer> mixer = std::make_unique<Mixer>();
    std::vector<std::int16_t> out; // interleaved stereo
    int most_voices = 0;

    void render(int frames)
    {
        while (frames > 0)
        {
            const int n = std::min(kGrain, frames);
            const std::size_t at = out.size();
            out.resize(at + static_cast<std::size_t>(n) * 2);
            mixer->render(out.data() + at, n);
            most_voices = std::max(most_voices, mixer->active_voices());
            frames -= n;
        }
    }
    std::size_t frames() const
    {
        return out.size() / 2;
    }
    int peak() const
    {
        int result = 0;
        for (const std::int16_t s : out)
            result = std::max(result, std::abs(static_cast<int>(s)));
        return result;
    }
    // The largest change from one sample to the next on either channel, from frame on.
    int max_step(std::size_t frame) const
    {
        int result = 0;
        for (std::size_t i = std::max<std::size_t>(frame, 1) * 2; i < out.size(); ++i)
            result = std::max(result, std::abs(static_cast<int>(out[i]) - static_cast<int>(out[i - 2])));
        return result;
    }
};

std::unique_ptr<SoundBank> load(const std::string &folder)
{
    auto bank = std::make_unique<SoundBank>();
    std::vector<std::string> errors;
    if (bank->load(folder, &errors) == 0 || !errors.empty())
    {
        std::printf("FAIL: the sounds in %s did not load\n", folder.c_str());
        std::exit(1);
    }
    return bank;
}

// Posts cue every interval_ms for seconds, as a held or tapped button does, then lets it ring out.
Run repeat(const std::string &folder, Cue cue, int interval_ms, int seconds)
{
    const auto bank = load(folder);
    Run run;
    int next = 0;
    for (int t = 0; t < seconds * kSampleRate; t += kGrain)
    {
        if (t >= next)
        {
            bank->play_frame(*run.mixer, {cue});
            next += interval_ms * kMs;
        }
        run.render(kGrain);
    }
    run.render(kSampleRate);
    return run;
}

// Repeated navigation restarts the cue: only the sounding tick and the one fading out live at
// once, and the mix stays near one tick's level. The bound allows the 5 ms crossfade: a new
// tick's 2 ms attack over the old one's fade can add up to about half the old one's level.
void check_repeats(const std::string &folder, Cue cue, int interval_ms)
{
    constexpr double kPeakRatio = 1.6;
    const char *name = cue_name(cue);
    Run single;
    {
        const auto bank = load(folder);
        bank->play_frame(*single.mixer, {cue});
        single.render(kSampleRate);
    }
    const Run fast = repeat(folder, cue, interval_ms, 5);
    expect(fast.most_voices <= 2, "%s every %d ms for 5 s: at most 2 live voices (saw %d)", name,
           interval_ms, fast.most_voices);
    const double ratio = static_cast<double>(fast.peak()) / std::max(1, single.peak());
    expect(ratio <= kPeakRatio, "%s every %d ms for 5 s: peak %.3f is %.2fx one %s (at most %.1fx)", name,
           interval_ms, fast.peak() / kFullScale, ratio, name, kPeakRatio);
}

// Two posts of a cue in one launcher frame sound exactly as one: same samples, and the next
// frame's variation and pitch are not moved on by the duplicate.
void check_frame_duplicates(const std::string &shipped)
{
    const std::vector<std::vector<Cue>> doubled = {
        {Cue::focus, Cue::focus, Cue::select, Cue::focus, Cue::select}, {}, {}, {Cue::page, Cue::page}, {},
        {Cue::focus}, {Cue::toggle, Cue::toggle}};
    const std::vector<std::vector<Cue>> single = {
        {Cue::focus, Cue::select}, {}, {}, {Cue::page}, {}, {Cue::focus}, {Cue::toggle}};
    auto play = [&shipped](const std::vector<std::vector<Cue>> &frames) {
        const auto bank = load(shipped);
        Run run;
        for (const auto &cues : frames)
        {
            bank->play_frame(*run.mixer, cues);
            run.render(kLauncherFrame);
        }
        run.render(kSampleRate);
        return run;
    };
    const Run a = play(doubled);
    const Run b = play(single);
    std::size_t differing = 0;
    for (std::size_t i = 0; i < std::min(a.out.size(), b.out.size()); ++i)
        differing += a.out[i] != b.out[i] ? 1 : 0;
    expect(b.peak() > 0 && a.out.size() == b.out.size() && differing == 0,
           "a cue posted twice in one frame plays once: %zu of %zu samples differ from posting it once",
           differing, a.out.size());
}

// The cues that restart (sounds.cpp); every other cue plays in full.
constexpr Cue kRestarting[] = {Cue::focus, Cue::page, Cue::slider, Cue::toggle, Cue::open, Cue::back};

// Every cue, with the 400 ms stress sound, posted every 110 ms (the hold repeat, radio_input.c):
// exactly the restarting cues stay at the sounding one plus the one fading out; the others stack.
void check_restart_set(const std::string &stress)
{
    for (std::size_t i = 0; i < kCueCount; ++i)
    {
        const Cue cue = static_cast<Cue>(i);
        const bool restarting = std::find(std::begin(kRestarting), std::end(kRestarting), cue) != std::end(kRestarting);
        const Run run = repeat(stress, cue, 110, 2);
        expect(restarting ? run.most_voices <= 2 : run.most_voices >= 3,
               "%s (400 ms) every 110 ms: %s (saw %d live voices)", cue_name(cue),
               restarting ? "restarts, at most 2 live" : "plays in full, overlapping", run.most_voices);
    }
}

// A restart, sample by sample. The clip holds 0.02 for its first 100 ms, then 0.01, so each
// instance's level shows where it is. Posted twice 200 ms apart with one retrigger key: the old
// instance (at 0.01) must keep sounding beside the new one (0.02), fall in a straight line to
// silence over Mixer::kReleaseFrames, and leave the new one alone at its start level.
void check_restart()
{
    const std::size_t frames = static_cast<std::size_t>(kSampleRate);
    std::vector<float> samples(frames * 2);
    for (std::size_t f = 0; f < frames; ++f)
        samples[f * 2] = samples[f * 2 + 1] = f < static_cast<std::size_t>(100 * kMs) ? 0.02f : 0.01f;
    const Clip clip{samples.data(), frames};
    PlayParams params;
    params.retrigger = 1;
    Run run;
    run.mixer->play_clip(&clip, params);
    run.render(200 * kMs);
    const std::size_t at = run.frames();
    run.mixer->play_clip(&clip, params);
    run.render(kGrain);
    const int both = run.mixer->active_voices();
    run.render(300 + kGrain);
    const int later = run.mixer->active_voices();

    auto sample = [&run, at](int i) { return static_cast<int>(run.out[(at + static_cast<std::size_t>(i)) * 2]); };
    auto level = [](double value) { return static_cast<int>(std::lrint(value * kFullScale)); };
    const int fade = Mixer::kReleaseFrames;
    int worst = 0;
    bool falling = true;
    for (int i = 0; i < 300; ++i)
    {
        const double old_part = i < fade ? 0.01 * static_cast<double>(fade - i) / fade : 0.0;
        worst = std::max(worst, std::abs(sample(i) - level(0.02 + old_part)));
        falling = falling && (i == 0 || sample(i) <= sample(i - 1));
    }
    expect(both == 2, "restart: old and new instance both live in the first grain after (saw %d)", both);
    expect(std::abs(sample(0) - level(0.03)) <= 1,
           "restart: first sample is old (0.01) plus new (0.02) at full level: %d LSB (want %d)", sample(0),
           level(0.03));
    expect(falling && worst <= 1,
           "restart: old instance falls steadily to silence over %d frames (largest miss from the ramp %d LSB)",
           fade, worst);
    expect(later == 1 && std::abs(sample(300) - level(0.02)) <= 1,
           "restart: 300 frames on only the new instance plays, at its 0.02 start (%d live, %d LSB)", later,
           sample(300));
}

// At most 32 LSB (1/1024 of full scale, -60 dBFS) between two samples where voices are taken.
// Stopping a voice on a sample steps by its whole level (655 LSB at 0.02); a 5 ms fade by 1/240
// of it per sample.
constexpr int kMaxStep = 32;
// What a new sound in the steal cases holds, reached by a 10 ms straight fade in so that its own
// start moves the mix by at most 164 / 480 LSB per sample.
constexpr float kNewLevel = 0.005f;

// A second of a steady level, optionally faded in over fade_in frames. No waveform of its own
// moves the output, so every change in the mix is a voice starting or leaving.
struct Steady
{
    std::vector<float> samples;
    Clip clip;
    Steady(float level, int fade_in = 0) : samples(static_cast<std::size_t>(kSampleRate) * 2)
    {
        for (std::size_t f = 0; f < samples.size() / 2; ++f)
            samples[f * 2] = samples[f * 2 + 1] =
                fade_in > 0 ? level * std::min(1.0f, static_cast<float>(f) / static_cast<float>(fade_in)) : level;
        clip = Clip{samples.data(), samples.size() / 2};
    }
    Steady(const Steady &) = delete;
    Steady &operator=(const Steady &) = delete;
};

int lsb(double value)
{
    return static_cast<int>(std::lrint(value * kFullScale));
}

// A voice taken for a new sound fades out instead of stopping on a sample. 32 voices hold a
// steady level; extra sounds (kNewLevel, faded in) start in one grain and take the oldest ones'
// places. The mix must move by small steps only and end at the steady voices left plus every new
// sound at its level: each one started and is heard. Twelve at once must all fade together, so
// that case uses 0.01 voices: 12 x 328 / 240 = 16 LSB a sample, plus the new sounds' fade in.
void check_steal(std::size_t extra, float level)
{
    const Steady steady(level);
    const Steady fresh(kNewLevel, 480);
    Run run;
    for (std::size_t i = 0; i < Mixer::kVoices; ++i)
        run.mixer->play_clip(&steady.clip, PlayParams{});
    run.render(1024);
    const std::size_t steal_at = run.frames();
    for (std::size_t i = 0; i < extra; ++i)
        run.mixer->play_clip(&fresh.clip, PlayParams{});
    run.render(4096); // long enough for every fade to finish
    const int step = run.max_step(1);
    const int after = run.out.back();
    const int want = lsb(static_cast<double>(Mixer::kVoices - extra) * level + static_cast<double>(extra) * kNewLevel);
    expect(step <= kMaxStep,
           "%zu sound(s) over 32 voices of %.2f at frame %zu: largest sample step %d LSB (at most %d)", extra,
           static_cast<double>(level), steal_at, step, kMaxStep);
    expect(std::abs(after - want) <= 2 && run.mixer->dropped_commands() == 0,
           "%zu sound(s) over 32 voices: all %zu heard, mix %d LSB (want %d: %zu steady + %zu new)", extra, extra,
           after, want, Mixer::kVoices - extra, extra);
}

// A voice taken partway through its fade: its last output, already scaled by the fade, is what
// keeps playing as it decays. 32 voices of 0.02, then 8 silent sounds fade out 8 of them in the
// spare slots; 128 frames into those fades (at 112 of 240) one more sound finds every slot busy
// and takes a fading voice's slot.
void check_steal_mid_fade()
{
    const Steady steady(0.02f);
    const Steady quiet(0.0f);
    Run run;
    for (std::size_t i = 0; i < Mixer::kVoices; ++i)
        run.mixer->play_clip(&steady.clip, PlayParams{});
    run.render(1024);
    for (std::size_t i = 0; i < Mixer::kReleaseSlots; ++i)
        run.mixer->play_clip(&quiet.clip, PlayParams{});
    run.render(128);
    const int busy = run.mixer->active_voices();
    const std::size_t taken_at = run.frames();
    run.mixer->play_clip(&quiet.clip, PlayParams{});
    run.render(4096);
    const int step = run.max_step(1);
    // 8 faded, then the last sound faded the oldest still sounding: 23 left.
    const int want = lsb(23 * 0.02);
    expect(busy == static_cast<int>(Mixer::kVoices + Mixer::kReleaseSlots) && step <= kMaxStep &&
               std::abs(run.out.back() - want) <= 2,
           "a slot taken mid-fade (%d live) at frame %zu: largest sample step %d LSB (at most %d), mix %d LSB "
           "(want %d)",
           busy, taken_at, step, kMaxStep, static_cast<int>(run.out.back()), want);
}

// A voice that puts infinity or NaN in the mix (a bad gain here) is taken mid-fade: its output must
// not stay in the mix after it. It is posted first, so it is the oldest and in the first slot:
// the first to fade, and the one taken when all fading voices are equally far along.
void check_non_finite(float gain, const char *what)
{
    const Steady steady(0.01f);
    const Steady quiet(0.0f);
    Run run;
    PlayParams bad;
    bad.gain = gain;
    run.mixer->play_clip(&steady.clip, bad);
    for (std::size_t i = 1; i < Mixer::kVoices + Mixer::kReleaseSlots; ++i)
        run.mixer->play_clip(&steady.clip, PlayParams{});
    run.render(128);
    run.mixer->play_clip(&quiet.clip, PlayParams{});
    run.render(4096);
    // The bad voice and 7 others faded, 8 new steady ones came, the last sound faded one more.
    const int want = lsb(31 * 0.01);
    int worst = 0;
    for (std::size_t i = run.out.size() - 2048; i < run.out.size(); ++i)
        worst = std::max(worst, std::abs(static_cast<int>(run.out[i]) - want));
    expect(worst <= 2, "a voice with gain %s taken mid-fade: the mix recovers to %d LSB (furthest off %d LSB)",
           what, want, worst);
}

// stop_all and stop_all_fenced end every voice, fading ones too, and what voices taken mid-fade
// left decaying: the caller frees the clips once the fence is acknowledged, so a voice left in
// any slot would read freed memory (the sanitized build reports it), and the mix is silent at
// once.
void check_stop(bool fenced)
{
    auto steady = std::make_unique<Steady>(0.01f);
    Run run;
    for (std::size_t i = 0; i < Mixer::kVoices + Mixer::kReleaseSlots; ++i)
        run.mixer->play_clip(&steady->clip, PlayParams{});
    run.render(kGrain); // shorter than a fade: 32 sounding, 8 fading
    const int busy = run.mixer->active_voices();
    run.mixer->play_clip(&steady->clip, PlayParams{}); // takes a fading slot: some residual
    run.render(kGrain);
    std::uint64_t fence = 0;
    if (fenced)
        fence = run.mixer->stop_all_fenced();
    else
        run.mixer->stop_all();
    const std::size_t stopped_at = run.frames();
    run.render(kGrain);
    const int left = run.mixer->active_voices();
    const bool acknowledged = !fenced || (fence != 0 && run.mixer->completed_fence() == fence);
    steady.reset();
    run.render(1024);
    int loudest = 0;
    for (std::size_t i = stopped_at * 2; i < run.out.size(); ++i)
        loudest = std::max(loudest, std::abs(static_cast<int>(run.out[i])));
    const int slots = static_cast<int>(Mixer::kVoices + Mixer::kReleaseSlots);
    expect(busy == slots && left == 0 && loudest == 0 && acknowledged,
           "%s with all %d slots busy (%d live, some fading): %d live after, loudest sample after %d LSB, %s",
           fenced ? "stop_all_fenced" : "stop_all", slots, busy, left, loudest,
           !fenced ? "no fence" : acknowledged ? "fence acknowledged" : "fence not acknowledged");
}

// The limiter still shapes a mix louder than full scale: never past -1 dBFS, and no hard clip.
void check_limiter()
{
    const std::size_t frames = 4096;
    std::vector<float> loud(frames * 2, 0.05f); // 32 of them sum to 1.6
    const Clip clip{loud.data(), frames};
    Run run;
    for (std::size_t i = 0; i < Mixer::kVoices; ++i)
        run.mixer->play_clip(&clip, PlayParams{});
    run.render(1024);
    const double peak = run.peak() / kFullScale;
    expect(peak <= Mixer::kCeiling + 1.0 / kFullScale && peak > Mixer::kKnee,
           "32 voices summing to 1.6: limited to %.3f (knee %.2f, ceiling %.3f)", peak,
           static_cast<double>(Mixer::kKnee), static_cast<double>(Mixer::kCeiling));
}

// The left channel's frequency from its rising zero crossings, over frames [from, to).
double frequency(const Run &run, std::size_t from, std::size_t to)
{
    double first = -1.0, last = -1.0;
    int crossings = 0;
    for (std::size_t f = from + 1; f < to; ++f)
    {
        const double a = run.out[(f - 1) * 2], b = run.out[f * 2];
        if (a < 0.0 && b >= 0.0)
        {
            const double at = static_cast<double>(f - 1) + a / (a - b);
            first = first < 0.0 ? at : first;
            last = at;
            ++crossings;
        }
    }
    return crossings > 1 ? (crossings - 1) * kSampleRate / (last - first) : 0.0;
}

// Each play of one recording still gets its own pitch, within +-3 %.
void check_pitch(const std::string &folder)
{
    const auto bank = load(folder);
    Run run;
    double low = 1e9, high = 0.0;
    for (int i = 0; i < 6; ++i)
    {
        const std::size_t start = run.frames();
        bank->play_frame(*run.mixer, {Cue::focus});
        run.render(450 * kMs); // past the 400 ms tick, so each is measured alone
        const double hz = frequency(run, start + 5 * kMs, start + 300 * kMs);
        low = std::min(low, hz);
        high = std::max(high, hz);
    }
    expect(low >= 965.0 && high <= 1035.0 && high - low > 2.0,
           "six plays of one 1 kHz recording: %.1f..%.1f Hz (each within +-3 %%, not all the same)", low, high);
}

} // namespace

int main(int argc, char **argv)
{
    if (argc != 3)
    {
        std::fprintf(stderr, "usage: %s <shipped ui/sounds folder> <scratch folder>\n", argv[0]);
        return 2;
    }
    const std::string shipped = argv[1];
    const std::string stress = std::string(argv[2]) + "/stress";
    std::error_code error;
    std::filesystem::create_directories(stress, error);
    const std::vector<float> tick = long_tick();
    for (std::size_t i = 0; i < kCueCount && !error; ++i)
        if (!write_wav(stress + "/" + cue_name(static_cast<Cue>(i)) + "_01.wav", tick))
            error = std::make_error_code(std::errc::io_error);
    if (error)
    {
        std::printf("FAIL: could not write the stress sounds in %s\n", stress.c_str());
        return 1;
    }

    // Fast navigation: the 400 ms stress tick tapped every 90 ms; the shipped page, open and back
    // cues at the L1/R1 hold repeat (110 ms, radio_input.c; open and back as a held L1/R1 crosses
    // sections); and the shipped 50 ms focus tick.
    check_repeats(stress, Cue::focus, 90);
    check_repeats(shipped, Cue::page, 110);
    check_repeats(shipped, Cue::open, 110);
    check_repeats(shipped, Cue::back, 110);
    check_repeats(shipped, Cue::focus, 90);
    check_restart_set(stress);
    check_restart();
    check_frame_duplicates(shipped);
    check_steal(1, 0.02f);
    check_steal(12, 0.01f); // more than the spare slots, in one grain
    check_steal_mid_fade();
    check_non_finite(INFINITY, "infinity");
    check_non_finite(NAN, "NaN");
    check_stop(false);
    check_stop(true);
    check_limiter();
    check_pitch(stress);
    std::printf("%s\n", failures == 0 ? "mixer check: PASS" : "mixer check: FAIL");
    return failures == 0 ? 0 : 1;
}
