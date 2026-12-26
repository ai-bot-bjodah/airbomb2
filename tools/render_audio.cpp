// SPDX-License-Identifier: MIT
// Writes what a bot match sounds like to a WAV file, and checks the signal.
//   render_audio FILE.wav [seconds] [--music | --effects] [track number]      render_audio --check
#include "audio/soundstage.hpp"
#include "sim/match.hpp"
#include <chrono>
#include <cstdio>
#include <cstring>

using namespace sim;
constexpr int kRate = 48000, kFrames = kRate / 60;

static std::vector<float> perform(float seconds, float music, float effects, int bots, int track = 0) {
    MatchConfig cfg;
    cfg.world.seed = 11;
    cfg.world.centre = Centre::Star;
    cfg.rule = Rule::Timed;
    cfg.time_limit = 1e6f;
    Match m(cfg);
    for (int i = 0; i < bots; ++i) m.add("b", true, Skill::Hard);
    m.start();
    audio::Soundstage stage(kRate);
    stage.synth.set_track(track);
    stage.synth.music_volume = music;
    stage.synth.effects_volume = effects;
    std::vector<float> out(size_t(seconds * 60) * kFrames * 2);
    for (size_t t = 0; t * kFrames * 2 < out.size(); ++t) {
        if (t < 60 * 20 && effects == 0) stage.idle(); // let the calm music be heard first
        else { m.step({}); stage.tick(m.world(), 1); }
        stage.synth.render(&out[t * kFrames * 2], kFrames);
    }
    return out;
}

static void put(FILE* f, uint32_t v, int bytes) { for (int i = 0; i < bytes; ++i) std::fputc(int(v >> (8 * i) & 255), f); }

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "--check")) {
        const float seconds = argc > 2 ? float(std::atof(argv[2])) : 90;
        const char* only = argc > 3 ? argv[3] : "";
        auto s = perform(seconds, std::strcmp(only, "--effects") ? 0.7f : 0.0f, std::strcmp(only, "--music") ? 0.8f : 0.0f, 4, argc > 4 ? std::clamp(std::atoi(argv[4]), 1, int(audio::tracks().size())) - 1 : 0);
        FILE* f = std::fopen(argv[1], "wb");
        if (!f) { std::perror(argv[1]); return 1; }
        const uint32_t bytes = uint32_t(s.size() * 2);
        std::fputs("RIFF", f); put(f, 36 + bytes, 4); std::fputs("WAVEfmt ", f); put(f, 16, 4); put(f, 1, 2); put(f, 2, 2);
        put(f, kRate, 4); put(f, kRate * 4, 4); put(f, 4, 2); put(f, 16, 2); std::fputs("data", f); put(f, bytes, 4);
        for (float v : s) put(f, uint32_t(uint16_t(int16_t(std::lround(v * 32767)))), 2);
        return std::fclose(f) != 0;
    }
    int failed = 0;
    auto check = [&](bool ok, const char* what) { std::printf("%s  %s\n", ok ? "ok    " : "FAILED", what); failed += !ok; };
    struct Case { std::string name; float music, effects; int track; };
    std::vector<Case> cases = {{"effects", 0, 0.8f, 0}, {"everything, full volume", 1, 1, 2}};
    for (size_t i = 0; i < audio::tracks().size(); ++i) cases.push_back({audio::tracks()[i].title, 0.7f, 0, int(i)});
    float softest = 1, strongest = 0;
    for (auto& c : cases) {
        auto t0 = std::chrono::steady_clock::now();
        const float seconds = 40; // music: 20 s calm, then 20 s of fighting
        auto s = perform(seconds, c.music, c.effects, 8, c.track);
        double spent = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        float peak = 0, quietest = 1, loudest = 0;
        double mean = 0;
        int bad = 0, hot = 0;
        for (float v : s) { bad += !std::isfinite(v); peak = std::max(peak, std::abs(v)); mean += v; hot += std::abs(v) > 0.93f; }
        for (size_t i = size_t(kRate) * 8; i + size_t(kRate) * 2 <= s.size(); i += size_t(kRate) * 2) {
            double e = 0;
            for (size_t k = 0; k < size_t(kRate) * 2; ++k) e += double(s[i + k]) * double(s[i + k]);
            float rms = float(std::sqrt(e / (kRate * 2)));
            quietest = std::min(quietest, rms);
            loudest = std::max(loudest, rms);
        }
        std::printf("-- %s: peak %.2f, loudness per second %.4f .. %.4f, near ceiling %.3f%%, %.1f%% of one core\n", c.name.c_str(), peak, quietest,
                    loudest, 100.0 * hot / double(s.size()), 100 * spent / seconds);
        check(bad == 0, "no invalid samples");
        check(peak < 0.98f, "never clips");
        check(hot < double(s.size()) * 0.002, "rarely near the ceiling");
        check(std::abs(mean / double(s.size())) < 0.005, "no offset");
        if (c.music > 0) check(quietest > 0.01f, "music never falls silent");
        check(loudest > 0.03f, "loud enough");
        if (c.effects > 0) continue;
        double calm = 0; // as a small speaker plays it: without the lowest octaves
        float low = 0;
        const size_t from = size_t(kRate) * 2 * 6, to = size_t(kRate) * 2 * 20;
        for (size_t i = from; i < to; i += 2) { low += (s[i] - low) * 0.02f; calm += double(s[i] - low) * double(s[i] - low); }
        const float heard = float(std::sqrt(calm / double((to - from) / 2)));
        std::printf("      calm part above the bass: %.4f\n", heard);
        softest = std::min(softest, heard);
        strongest = std::max(strongest, heard);
    }
    check(strongest < 1.6f * softest, "tracks are about equally loud");
    return failed != 0;
}
