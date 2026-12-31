// SPDX-License-Identifier: MIT
#include "audio/soundstage.hpp"
#include "online.hpp"
#include "pads.hpp"
#include "scene.hpp"
#include "settings.hpp"
#include <SDL.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <optional>
#include <sstream>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

using namespace client;
using namespace sim;

namespace {

struct Option {
    const char* key; // in the settings file
    const char* label;
    std::vector<const char*> values;
    int at;
};

struct App {
    SDL_Window* window = nullptr;
    SDL_GLContext context = nullptr;
    render::Renderer view;
    float menu_time = 0;
    Scene scene;
    std::optional<audio::Soundstage> sound; // empty when there is no audio device
    SDL_AudioDeviceID speaker = 0;
    std::vector<float> mix;
    std::unique_ptr<Match> match;
    Online online;
    Pads pads;
    Knocks knocks;
    unsigned locals = 0; // bit per slot flown from this computer
    bool running = true, paused = false, demo = false;
    int row = 0;
    bool choosing_tracks = false; // the track list is open
    int track_row = 0, last_round = 0;
    unsigned skipped = 0;         // bit per track the player does not want to hear
    int titled = -1;              // track whose title is on screen
    float title_age = 99;
    Rng dice{uint64_t(std::time(nullptr))};
    Uint64 last = 0;
    double owed = 0;
    Uint64 readied = 0;
    bool autopilot = false; // for tests: a bot flies in online matches
    Bot robot{Skill::Normal, 7};
    std::array<Input, 2> taps{}; // presses since the last tick, so quick taps are never lost

    enum Row { Pilots, Bots, SkillRow, Sides, CentreRow, Edges, Comets, Rules, Light, Music, Effects, Tracks, OnlineRow, Start };
    std::vector<Option> menu = {
        {"pilots", "PILOTS", {"1", "2 ON THIS COMPUTER"}, 0},
        {"bots", "BOTS", {"0", "1", "2", "3", "4", "5", "6", "7"}, 1},
        {"skill", "BOT SKILL", {"EASY", "NORMAL", "HARD"}, 1},
        {"sides", "SIDES", {"FREE FOR ALL", "TWO TEAMS", "TWO TEAMS, PLAYERS TOGETHER"}, 0},
        {"centre", "ARENA CENTRE", {"EMPTY", "STAR", "DOUBLE STAR", "BLACK HOLE", "RANDOM"}, 4},
        {"edges", "ARENA EDGES", {"WRAP AROUND", "BOUNCY WALLS"}, 0},
        {"comets", "COMETS AND METEORS", {"NONE", "FEW", "SOME", "MANY"}, 2},
        {"rules", "RULES", {"FIRST TO 3 ROUNDS", "4 MINUTES, RESPAWN"}, 0},
        {"light", "LIGHT QUALITY", {"AUTOMATIC", "LOW", "MEDIUM", "HIGH"}, 0},
        {"music", "MUSIC", {"OFF", "25%", "50%", "75%", "100%"}, 3},
        {"effects", "EFFECTS", {"OFF", "25%", "50%", "75%", "100%"}, 3},
        {"", "MUSIC TRACKS", {}, 0},
        {"", "PLAY ONLINE", {}, 0},
        {"", "START", {}, 0},
    };

    void start(uint64_t seed) {
        MatchConfig cfg;
        cfg.world.seed = seed;
        cfg.world.centre = Centre(menu[CentreRow].at);
        cfg.world.walls = menu[Edges].at == 1;
        cfg.world.comets = menu[Comets].at;
        cfg.teams = menu[Sides].at > 0;
        cfg.rule = Rule(menu[Rules].at);
        match = std::make_unique<Match>(cfg);
        locals = 0;
        const bool together = menu[Sides].at == 2 && menu[Bots].at > 0 && !demo; // without bots there is nobody else to fight
        int seat = 0;
        std::array<int, 2> side{};
        auto team = [&](bool bot) { // the bots even out the sides
            const int t = !together ? seat % 2 : bot ? int(side[1] <= side[0]) : 0;
            ++side[size_t(t)];
            return t;
        };
        for (int i = 0; i <= menu[Pilots].at && !demo; ++i, ++seat)
            locals |= 1u << match->add(menu[Pilots].at ? (i ? "PLAYER 2" : "PLAYER 1") : "YOU", false, Skill::Normal, team(false));
        for (int i = 0; i < menu[Bots].at + demo; ++i, ++seat) {
            char name[16];
            std::snprintf(name, sizeof name, "BOT %d", i + 1);
            match->add(name, true, Skill(menu[SkillRow].at), team(true));
        }
        match->start();
        last_round = match->round();
        next_track();
        scene.reset(view, *match);
        paused = false;
        owed = 0;
    }

    static int track_count() { return int(audio::tracks().size()); }

    // Something else than what is playing, if the player's choices leave anything else.
    void next_track() {
        if (!sound) return;
        std::vector<int> options;
        for (int i = 0; i < track_count(); ++i) if (!(skipped >> i & 1)) options.push_back(i);
        if (options.size() > 1) std::erase(options, sound->synth.track());
        sound->synth.set_track(options.empty() ? -1 : options[size_t(dice.below(int(options.size())))]);
    }

    void toggle_track(int i) {
        skipped ^= 1u << i;
        remember();
    }

    void close_tracks() {
        choosing_tracks = false;
        if (sound && (sound->synth.track() < 0 || (skipped >> sound->synth.track() & 1))) next_track();
    }

    // Settings are separated by spaces, so those inside a value become underscores.
    static std::string packed(std::string s) { std::replace(s.begin(), s.end(), ' ', '_'); return s; }
    static std::string unpacked(std::string s) { std::replace(s.begin(), s.end(), '_', ' '); return s; }

    void remember() {
        if (demo) return;
        std::ostringstream s;
        for (const Option& o : menu) if (*o.key) s << o.key << ' ' << o.at << '\n';
        for (int i = 0; i < track_count(); ++i) if (skipped >> i & 1) s << "skip " << audio::tracks()[size_t(i)].id << '\n';
        if (!online.nickname.empty()) s << "name " << packed(online.nickname) << '\n';
        if (!online.server.empty()) s << "server " << packed(online.server) << '\n';
        save_settings(s.str());
    }

    void recall() {
        std::istringstream s(load_settings());
        for (std::string key, value; s >> key >> value;) { // unknown keys and nonsense values are ignored
            if (key == "skip") {
                for (int i = 0; i < track_count(); ++i) if (value == audio::tracks()[size_t(i)].id) skipped |= 1u << i;
                continue;
            }
            if (key == "name") { online.nickname = net::tidy(unpacked(value), net::kNameChars); continue; }
            if (key == "server") { online.server = value.substr(0, 60); continue; }
            const int v = std::atoi(value.c_str());
            for (Option& o : menu) if (key == o.key && v >= 0 && v < int(o.values.size())) o.at = v;
        }
    }

    void click() { if (sound) sound->synth.play(audio::Sfx::Click); }

    void adjust(int by) {
        Option& o = menu[size_t(row)];
        click();
        if (row == Tracks) { choosing_tracks = true; preview(0); return; }
        if (row == OnlineRow) { online.enter(); return; }
        if (row == Start) { start(uint64_t(std::time(nullptr)) * 7919 + SDL_GetPerformanceCounter()); return; }
        int n = int(o.values.size());
        o.at = (o.at + by + n) % n;
        remember();
    }

    // Selecting a track in the list plays it, wanted or not: that is how you find out.
    void preview(int i) {
        track_row = i;
        if (sound && i < track_count()) sound->synth.set_track(i);
    }

    void track_key(SDL_Scancode k) {
        const int n = track_count() + 1; // last row: back
        if (k == SDL_SCANCODE_UP || k == SDL_SCANCODE_W) preview((track_row + n - 1) % n);
        if (k == SDL_SCANCODE_DOWN || k == SDL_SCANCODE_S) preview((track_row + 1) % n);
        const bool enter = k == SDL_SCANCODE_RETURN || k == SDL_SCANCODE_SPACE;
        const bool side = k == SDL_SCANCODE_LEFT || k == SDL_SCANCODE_RIGHT || k == SDL_SCANCODE_A || k == SDL_SCANCODE_D;
        if ((enter || side) && track_row < track_count()) { click(); toggle_track(track_row); }
        else if (enter) close_tracks();
        if (k == SDL_SCANCODE_ESCAPE) close_tracks();
    }

    // Window position to interface units; the picture is centred with bars where the shape differs.
    Vec2 to_view(int x, int y) const {
        int w = 1, h = 1;
        SDL_GetWindowSize(window, &w, &h);
        const float scale = std::min(float(w) / render::kViewW, float(h) / render::kViewH);
        return {(float(x) - (float(w) - render::kViewW * scale) / 2) / scale, (float(y) - (float(h) - render::kViewH * scale) / 2) / scale};
    }

    static float row_y(int i) { return 220.0f + 38.5f * float(i); }

    void key(SDL_Scancode k) {
        if (!match && choosing_tracks) { track_key(k); return; }
        if (!match) {
            const int n = int(menu.size());
            if (k == SDL_SCANCODE_UP || k == SDL_SCANCODE_W) row = (row + n - 1) % n;
            if (k == SDL_SCANCODE_DOWN || k == SDL_SCANCODE_S) row = (row + 1) % n;
            if ((k == SDL_SCANCODE_LEFT || k == SDL_SCANCODE_A) && row < Tracks) adjust(-1);
            if ((k == SDL_SCANCODE_RIGHT || k == SDL_SCANCODE_D) && row < Tracks) adjust(1);
            if (k == SDL_SCANCODE_RETURN || k == SDL_SCANCODE_SPACE) { if (row < Tracks) row = Start; adjust(1); }
#ifndef __EMSCRIPTEN__
            if (k == SDL_SCANCODE_ESCAPE) running = false;
#endif
            return;
        }
        if (k == SDL_SCANCODE_ESCAPE) { match.reset(); return; }
        if (k == SDL_SCANCODE_P) paused = !paused;
        if (paused && k == SDL_SCANCODE_X && sound && sound->synth.track() >= 0) { toggle_track(sound->synth.track()); next_track(); }
        if (match->phase() == Phase::Done && k == SDL_SCANCODE_RETURN) start(SDL_GetPerformanceCounter());
    }

    // The menus know only keys, so controllers press those. In a match, most buttons belong to the ship.
    void pad_button(SDL_GameControllerButton b) {
        SDL_Scancode k = SDL_SCANCODE_UNKNOWN;
        const bool start_button = b == SDL_CONTROLLER_BUTTON_START, back = b == SDL_CONTROLLER_BUTTON_BACK;
        if (online.playing() && !online.typing()) {
            if (back) k = SDL_SCANCODE_ESCAPE; // asks first
        } else if (match && !online.open) {
            if (start_button) k = match->phase() == Phase::Done ? SDL_SCANCODE_RETURN : SDL_SCANCODE_P;
            if (back && (paused || match->phase() == Phase::Done)) k = SDL_SCANCODE_ESCAPE; // too easily hit in a fight
        } else {
            if (b == SDL_CONTROLLER_BUTTON_DPAD_UP) k = SDL_SCANCODE_UP;
            if (b == SDL_CONTROLLER_BUTTON_DPAD_DOWN) k = SDL_SCANCODE_DOWN;
            if (b == SDL_CONTROLLER_BUTTON_DPAD_LEFT) k = SDL_SCANCODE_LEFT;
            if (b == SDL_CONTROLLER_BUTTON_DPAD_RIGHT) k = SDL_SCANCODE_RIGHT;
            if (b == SDL_CONTROLLER_BUTTON_A || start_button) k = SDL_SCANCODE_RETURN;
            if ((b == SDL_CONTROLLER_BUTTON_B || back) && (online.open || choosing_tracks)) k = SDL_SCANCODE_ESCAPE; // but never quit the game
        }
        if (k == SDL_SCANCODE_UNKNOWN) return;
        if (online.open) online.key(k, KMOD_NONE);
        else key(k);
    }

    void handle(const SDL_Event& e) {
        if (const auto press = pads.handle(e)) {
            const bool flying = (match && !paused) || (online.playing() && !online.typing());
            pad_button(press->button);
            if (flying) merge(taps[size_t(press->player)], Pads::tap(press->button));
        }
        if (e.type == SDL_QUIT) running = false;
        if (e.type == SDL_KEYDOWN && !e.key.repeat) {
            const bool playing = match != nullptr || online.playing();
            if (e.key.keysym.scancode == SDL_SCANCODE_F11)
                SDL_SetWindowFullscreen(window, SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN_DESKTOP ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
            if (online.open) online.key(e.key.keysym.scancode, SDL_Keymod(e.key.keysym.mod));
            else key(e.key.keysym.scancode);
            if (playing && (match || online.playing())) {
                Uint8 one[SDL_NUM_SCANCODES] = {};
                one[e.key.keysym.scancode] = 1;
                for (int p = 0; p < 2; ++p) merge(taps[size_t(p)], read(one, p));
            }
        }
        if (e.type == SDL_KEYDOWN && e.key.repeat && online.open && e.key.keysym.scancode == SDL_SCANCODE_BACKSPACE) online.key(SDL_SCANCODE_BACKSPACE, KMOD_NONE);
        if (e.type == SDL_TEXTINPUT && online.open) online.text(e.text.text);
        if (online.open) {
            if (e.type == SDL_MOUSEMOTION) { const Vec2 p = to_view(e.motion.x, e.motion.y); online.mouse(p.x, p.y, false, false); }
            if (e.type == SDL_MOUSEBUTTONDOWN) { const Vec2 p = to_view(e.button.x, e.button.y); online.mouse(p.x, p.y, true, e.button.button == SDL_BUTTON_RIGHT); }
            return;
        }
        if (!match && (e.type == SDL_MOUSEMOTION || e.type == SDL_MOUSEBUTTONDOWN)) {
            const float y = e.type == SDL_MOUSEMOTION ? to_view(e.motion.x, e.motion.y).y : to_view(e.button.x, e.button.y).y;
            const bool pressed = e.type == SDL_MOUSEBUTTONDOWN;
            for (int i = 0; i < (choosing_tracks ? track_count() + 1 : int(menu.size())); ++i) {
                if (y < row_y(i) - 12 || y > row_y(i) + 26) continue;
                if (choosing_tracks) {
                    if (i != track_row) preview(i);
                    if (pressed) { if (i < track_count()) { click(); toggle_track(i); } else close_tracks(); }
                } else {
                    row = i;
                    if (pressed) adjust(e.button.button == SDL_BUTTON_RIGHT ? -1 : 1);
                }
                break;
            }
        }
    }

    static void merge(Input& a, const Input& b) {
        a.fire |= b.fire; a.missile |= b.missile; a.mine |= b.mine; a.flare |= b.flare; a.boost |= b.boost; a.special |= b.special;
    }

    // Two devices flying the same ship.
    static void combine(Input& a, const Input& b) {
        merge(a, b);
        a.turn = std::clamp(a.turn + b.turn, -1.0f, 1.0f);
        a.thrust = std::min(a.thrust + b.thrust, 1.0f);
        a.reverse = std::min(a.reverse + b.reverse, 1.0f);
    }

    static Input read(const Uint8* k, int player) {
        Input in;
        if (player == 0) {
            in.turn = float(k[SDL_SCANCODE_A]) - float(k[SDL_SCANCODE_D]);
            in.thrust = k[SDL_SCANCODE_W];
            in.reverse = k[SDL_SCANCODE_S];
            in.fire = k[SDL_SCANCODE_G];
            in.missile = k[SDL_SCANCODE_H];
            in.boost = k[SDL_SCANCODE_J] || k[SDL_SCANCODE_LSHIFT];
            in.flare = k[SDL_SCANCODE_SPACE];
            in.mine = k[SDL_SCANCODE_K];
            in.special = k[SDL_SCANCODE_L];
        } else {
            in.turn = float(k[SDL_SCANCODE_LEFT]) - float(k[SDL_SCANCODE_RIGHT]);
            in.thrust = k[SDL_SCANCODE_UP];
            in.reverse = k[SDL_SCANCODE_DOWN];
            in.fire = k[SDL_SCANCODE_RCTRL] || k[SDL_SCANCODE_M] || k[SDL_SCANCODE_KP_0];
            in.missile = k[SDL_SCANCODE_RSHIFT] || k[SDL_SCANCODE_N] || k[SDL_SCANCODE_KP_1];
            in.boost = k[SDL_SCANCODE_RETURN] || k[SDL_SCANCODE_KP_ENTER];
            in.flare = k[SDL_SCANCODE_PERIOD] || k[SDL_SCANCODE_KP_2];
            in.mine = k[SDL_SCANCODE_COMMA] || k[SDL_SCANCODE_KP_3];
            in.special = k[SDL_SCANCODE_SLASH] || k[SDL_SCANCODE_KP_4];
        }
        return in;
    }

    void feel(const World& w) {
        const auto jolts = knocks.tick(w);
        int player = locals & (locals - 1) ? 0 : -1;
        for (int i = 0; i < kMaxShips; ++i) if (locals >> i & 1) pads.shake(player < 0 ? player : player++, jolts[size_t(i)]);
    }

    void tick() {
        const Uint8* k = SDL_GetKeyboardState(nullptr);
        Inputs in{};
        Input a = read(k, 0), b = read(k, 1);
        combine(a, pads.read(0));
        combine(b, pads.read(1));
        merge(a, taps[0]);
        merge(b, taps[1]);
        taps = {};
        if (locals == 1 || online.open) combine(a, b); // flying alone: both halves of the keyboard and both controllers work
        if (online.open) {
            if (autopilot && online.playing() && online.remote.pilot() >= 0) a = robot.think(online.remote.match().world(), online.remote.pilot());
            online.tick(a);
            if (!online.playing()) return;
            const Match& m = online.remote.match();
            locals = online.remote.pilot() >= 0 ? 1u << online.remote.pilot() : 0;
            if (online.remote.new_round()) {
                if (m.round() != last_round) next_track();
                last_round = m.round();
                scene.reset(view, m);
            }
            scene.tick(m.world());
            feel(m.world());
            if (sound) sound->tick(m.world(), locals);
            return;
        }
        in[0] = a;
        in[1] = b;
        match->step(in);
        if (match->round() != last_round) { last_round = match->round(); next_track(); scene.reset(view, *match); }
        scene.tick(match->world());
        feel(match->world());
        if (sound) sound->tick(match->world(), locals);
    }

    void open_speaker() {
        SDL_AudioSpec want{}, have{};
        want.freq = 48000;
        want.format = AUDIO_F32SYS;
        want.channels = 2;
#ifdef __EMSCRIPTEN__
        want.samples = 2048; // the browser hands out audio on the page's own thread and needs more slack
#else
        want.samples = 512;
#endif
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) < 0 ||
            !(speaker = SDL_OpenAudioDevice(nullptr, 0, &want, &have, SDL_AUDIO_ALLOW_FREQUENCY_CHANGE))) {
            SDL_Log("no sound: %s", SDL_GetError());
            return;
        }
        ahead_frames = Uint32(have.freq / 25 + have.samples); // about 40 ms on top of the device's own buffer
        sound.emplace(have.freq);
        SDL_PauseAudioDevice(speaker, 0);
    }
    Uint32 ahead_frames = 0;

    // Rendered on the main thread and queued, so the synth needs no locks and no threads on the web.
    void feed_speaker() {
        if (!sound) return;
        if (!(match && !paused) && !online.playing()) sound->idle();
        sound->synth.music_volume = float(menu[Music].at) * 0.25f;
        sound->synth.effects_volume = float(menu[Effects].at) * 0.25f;
        const Uint32 queued = SDL_GetQueuedAudioSize(speaker) / Uint32(2 * sizeof(float));
        if (queued >= ahead_frames) return;
        mix.resize(size_t(ahead_frames - queued) * 2);
        sound->synth.render(mix.data(), int(ahead_frames - queued));
        SDL_QueueAudio(speaker, mix.data(), Uint32(mix.size() * sizeof(float)));
    }

    // A drifting backdrop for the menus, lit like the game itself.
    void draw_backdrop() {
        view.begin(menu_time);
        for (int i = 0; i < 9; ++i) {
            Comet c = Comet::make(i % 3 ? Rock::Meteor : Rock::Comet, {}, {}, 14 + 4 * float(i), uint32_t(i * 31 + 2));
            c.age = 10;
            view.rock(c, {-900 + float(i) * 210 + menu_time * (5 + float(i % 4) * 3), 330 * std::sin(float(i) * 2.4f)}, menu_time * (0.05f + 0.03f * float(i % 3)) + float(i));
        }
        view.light({700 * std::sin(menu_time * 0.11f), 380}, 230, {1.5f, 0.9f, 0.5f, 1});
        view.light({-650, -330}, 190, {0.25f, 0.5f, 1.3f, 1});
        view.overlay();
        view.box(0, 0, render::kViewW, render::kViewH, {0.01f, 0.014f, 0.028f, 0.45f});
    }

    void draw_row(int i, bool on, std::string_view label, std::string_view value, Colour c) {
        if (on) {
            view.box(400, row_y(i) - 12, 800, 38.5f, {0.10f, 0.16f, 0.28f, 0.85f}, 8);
            view.box(400, row_y(i) - 12, 4, 38.5f, {1, 0.75f, 0.3f, 1}, 2);
        }
        view.text(430, row_y(i), label, 16, c);
        view.text(1170, row_y(i), value, 16, c, render::Align::Right);
    }

    void draw_menu() {
        const Colour lit{1, 0.88f, 0.55f, 1}, plain{0.68f, 0.75f, 0.86f, 1}, off{0.36f, 0.40f, 0.48f, 1}, hint{0.55f, 0.62f, 0.74f, 1};
        draw_backdrop();
        view.text(kMid, 110, "AIRBOMB2", 74, {0.45f, 0.75f, 1, 1}, render::Align::Centre);
        if (choosing_tracks) {
            for (int i = 0; i <= track_count(); ++i) {
                const bool on = i == track_row, back = i == track_count(), kept = !(skipped >> i & 1);
                draw_row(i, on, back ? "BACK" : audio::tracks()[size_t(i)].title, back ? "" : kept ? "PLAY" : "SKIP", on ? lit : kept || back ? plain : off);
            }
            view.text(kMid, 700, "SELECT A TRACK TO HEAR IT     ENTER: PLAY OR SKIP IN MATCHES     ESC: BACK", 10.5f, hint, render::Align::Centre);
            return;
        }
        for (int i = 0; i < int(menu.size()); ++i) {
            const Option& o = menu[size_t(i)];
            const bool on = i == row;
            std::string v;
            if (i == Tracks) {
                int kept = track_count();
                for (int t = 0; t < track_count(); ++t) kept -= int(skipped >> t & 1);
                v = std::to_string(kept) + " OF " + std::to_string(track_count());
            } else if (!o.values.empty()) {
                v = o.values[size_t(o.at)];
            }
            if (on && !v.empty()) v = "<  " + v + "  >";
            draw_row(i, on, o.label, v, on ? lit : plain);
        }
        const char* help[] = {"PLAYER 1:  W A D FLY   S REVERSE   G CANNON   H MISSILE (HOLD TO LOCK)   J BOOST   K MINE   SPACE FLARE   L SPECIAL",
                              "PLAYER 2:  ARROWS FLY   M CANNON   N MISSILE (HOLD)   ENTER BOOST   . FLARE   , MINE   / SPECIAL",
                              "ENTER START    P PAUSE    ESC MENU    F11 FULL SCREEN"};
        if (pads.any()) view.text(kMid, 847, "CONTROLLER:  LEFT STICK TURN   R2 THRUST   L2 REVERSE   A CANNON   X MISSILE (HOLD)   R1 BOOST   Y MINE   B FLARE   L1 SPECIAL   START PAUSE", 10.5f, hint, render::Align::Centre);
        for (int i = 0; i < 3; ++i) view.text(kMid, 772 + 25 * float(i), help[i], 10.5f, hint, render::Align::Centre);
    }
    // Automatic light quality: step down when frames come late for a while, step up when everything
    // has been smooth, and remember a level that proved too much. Below the lowest light quality, the
    // arena is also drawn at a lower resolution. Low already looks good, so that is where it starts.
    int auto_light = 0, too_much = 3;
    float slow = 0, smooth = 0;
    void choose_light(float dt) {
        const int fixed = menu[Light].at;
        if (fixed == 0 && dt < 0.09f) { // longer gaps are a hidden tab or a dragged window, not slowness
            slow = dt > 0.0195f ? slow + dt : std::max(0.0f, slow - 0.5f * dt);
            smooth = dt > 0.0195f ? std::max(0.0f, smooth - 6 * dt) : smooth + dt;
            if (slow > 0.6f && auto_light > -1) { too_much = auto_light--; slow = smooth = 0; }
            else if (smooth > 4 && auto_light + 1 < too_much) { ++auto_light; slow = smooth = 0; }
        }
        view.set_light_quality(fixed ? fixed - 1 : std::max(auto_light, 0));
        view.set_sharpness(!fixed && auto_light < 0 ? 0.68f : 1.0f);
    }

    static constexpr float kMid = render::kViewW / 2;

    // Fades in when a track starts, stays a few seconds, fades out. Always visible while paused.
    void draw_title() {
        if (!sound || menu[Music].at == 0) return;
        const int now = sound->synth.playing();
        if (now != titled) { titled = now; title_age = 0; }
        if (now < 0) return;
        const float shown = paused && match ? 1.0f : std::clamp(std::min(title_age / 0.6f, (5.5f - title_age) / 1.2f), 0.0f, 1.0f);
        if (shown <= 0) return;
        const char* title = audio::tracks()[size_t(now)].title;
        const float slide = (1 - shown) * -14;
        view.box(24 + slide, 818, std::max(200.0f, view.text_width(title, 17)) + 44, 60, {0.01f, 0.015f, 0.03f, 0.62f * shown}, 8);
        view.box(24 + slide, 818, 4, 60, {0.45f, 0.75f, 1, shown}, 2);
        view.text(42 + slide, 828, "NOW PLAYING", 8.5f, {0.55f, 0.72f, 0.95f, shown});
        view.text(42 + slide, 847, title, 17, {0.95f, 0.97f, 1, shown});
        if (paused && match) view.text(42, 796, "X: NEVER PLAY THIS TRACK AGAIN", 10, {0.8f, 0.86f, 0.96f, 1});
    }

    void render(float ahead) {
        int w = 0, h = 0;
        SDL_GL_GetDrawableSize(window, &w, &h);
        if (w < 16 || h < 16) return;
        if (online.playing()) {
            const Match& m = online.remote.match();
            scene.done_hint = "BACK TO THE ROOM IN A MOMENT";
            scene.draw(view, m, m.phase() == Phase::Intro ? 0 : ahead, locals);
            online.draw_overlay(view);
        } else if (online.open) {
            draw_backdrop();
            online.draw(view);
        } else if (match) {
            scene.done_hint = pads.any() ? "ENTER OR START: PLAY AGAIN     ESC OR SELECT: MENU" : "ENTER: PLAY AGAIN     ESC: MENU";
            scene.draw(view, *match, match->phase() == Phase::Intro || paused ? 0 : ahead, locals);
            if (paused && !gallery) view.text(kMid, 480, "PAUSED", 46, {1, 1, 1, 1}, render::Align::Centre);
        } else {
            draw_menu();
        }
        draw_title();
        view.finish(w, h, (match && !paused) || online.playing() ? scene.jolt() : Vec2{}, !match && !online.playing());
    }
    bool gallery = false, was_online = false;

    void show_gallery() {
        MatchConfig cfg;
        cfg.world.centre = Centre(gallery_centre);
        cfg.world.seed = 3;
        match = std::make_unique<Match>(cfg);
        for (const char* name : {"YOU", "BJÖRN", "ÅSA", "BOT 4", "A LONG NICKNAME", "BOT 6", "BOT 7", "BOT 8"}) match->add(name, true);
        match->start();
        for (int i = 0; i < 100; ++i) match->step({}); // past the intro
        pose_gallery(*match);
        locals = 1;
        scene.reset(view, *match);
        for (int i = 0; i < 24; ++i) { scene.tick(match->world()); if (i == 0) match->world().events.clear(); }
        gallery = paused = true;
    }
    int gallery_centre = 1;

    void frame() {
        SDL_Event e;
        while (SDL_PollEvent(&e)) handle(e);
        Uint64 now = SDL_GetPerformanceCounter();
        double dt = std::min(0.1, double(now - last) / double(SDL_GetPerformanceFrequency()));
        last = now;
        title_age += float(dt);
        choose_light(float(dt));
        menu_time += float(dt);
        online.frame(float(dt));
        if (autopilot && online.remote.where == net::Remote::Where::Room && !online.playing() && !online.remote.host() &&
            !online.remote.room.members[size_t(online.remote.room.you)].ready && last - readied > SDL_GetPerformanceFrequency()) {
            readied = last;
            online.remote.ready(true);
        }
        if (online.open || (match && !paused)) {
            for (owed += dt; owed >= tune::kDt; owed -= tune::kDt) tick();
        }
        feed_speaker();
        const bool shown = online.playing();
        if (was_online && !shown) last_round = 0; // home from an online match
        was_online = shown;
        render(float(owed / tune::kDt));
        SDL_GL_SwapWindow(window);
    }
};

App app;

} // namespace

// Without a window manager, for tests and pictures: SDL_VIDEODRIVER=offscreen airbomb2 --screenshot ...
static bool save_picture(const char* file, int w, int h) {
    std::vector<uint8_t> px(size_t(w * h * 4));
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 24, SDL_PIXELFORMAT_RGB24);
    if (!s) return false;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            std::memcpy(static_cast<uint8_t*>(s->pixels) + y * s->pitch + x * 3, &px[size_t(((h - 1 - y) * w + x) * 4)], 3);
    const bool ok = SDL_SaveBMP(s, file) == 0;
    SDL_FreeSurface(s);
    return ok;
}

static int fail(const std::string& why) {
    SDL_Log("%s", why.c_str());
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "airbomb2", why.c_str(), app.window);
    return 1;
}

int main(int argc, char** argv) {
    const char *shot = nullptr, *invitation = nullptr, *name = nullptr;
    float seconds = 6;
    uint64_t seed = 1;
    int bench = 0, width = 1600, height = 900;
    bool gallery = false, menu_only = false;
    for (int i = 1; i < argc; ++i) {
        auto is = [&](const char* s) { return !std::strcmp(argv[i], s) && i + 1 < argc; };
        if (is("--screenshot")) shot = argv[++i];
        else if (is("--seconds")) seconds = float(std::atof(argv[++i]));
        else if (is("--seed")) seed = std::strtoull(argv[++i], nullptr, 10);
        else if (is("--centre")) app.gallery_centre = app.menu[App::CentreRow].at = std::clamp(std::atoi(argv[++i]), 0, 4);
        else if (!std::strcmp(argv[i], "--walls")) app.menu[App::Edges].at = 1;
        else if (is("--bots")) app.menu[App::Bots].at = std::clamp(std::atoi(argv[++i]), 0, 7);
        else if (is("--skill")) app.menu[App::SkillRow].at = std::clamp(std::atoi(argv[++i]), 0, 2);
        else if (is("--bench")) bench = std::atoi(argv[++i]);
        else if (is("--size")) { if (std::sscanf(argv[++i], "%dx%d", &width, &height) != 2) width = 1600, height = 900; }
        else if (is("--light")) app.menu[App::Light].at = std::clamp(std::atoi(argv[++i]), 0, 3);
        else if (is("--join")) invitation = argv[++i];
        else if (is("--name")) name = argv[++i];
        else if (!std::strcmp(argv[i], "--autopilot")) app.autopilot = true;
        else if (!std::strcmp(argv[i], "--demo")) app.demo = true;
        else if (!std::strcmp(argv[i], "--gallery")) gallery = true;
        else if (!std::strcmp(argv[i], "--menu")) menu_only = true;
        else {
            std::printf("usage: airbomb2 [--demo | --gallery] [--centre 0-4] [--walls] [--bots 0-7] [--skill 0-2] [--seed N] [--size WxH] [--light 1-3]\n"
                        "       airbomb2 --join SERVER-OR-INVITE-LINK [--name NICKNAME]\n"
                        "                [--screenshot FILE.bmp [--seconds S]] [--bench FRAMES]\n");
            return 1;
        }
    }
    if (SDL_Init(SDL_INIT_VIDEO) < 0) { SDL_Log("SDL_Init: %s", SDL_GetError()); return 1; }
#ifdef __EMSCRIPTEN__
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
#else
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
#endif
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
    const bool hidden = shot || bench;
    const Uint32 flags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI | Uint32(hidden ? SDL_WINDOW_HIDDEN : 0);
    app.window = SDL_CreateWindow("airbomb2", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, width, height, flags);
    if (!app.window) return fail(std::string("Could not open a window: ") + SDL_GetError());
    app.context = SDL_GL_CreateContext(app.window);
    if (!app.context) return fail(std::string("airbomb2 needs OpenGL 3.3 or WebGL 2: ") + SDL_GetError());
    std::string error;
    if (!app.view.start(error)) return fail("Graphics could not start: " + error);
    if (!hidden && SDL_GL_SetSwapInterval(-1) < 0) SDL_GL_SetSwapInterval(1);
    if (!hidden) app.pads.start();
    if (!hidden && !gallery) {
        if (!app.demo) app.recall();
        app.open_speaker();
        app.next_track();
    }
    app.last = SDL_GetPerformanceCounter();
    app.online.remember = [] { app.remember(); };
    app.online.click = [] { app.click(); };
    if (name) app.online.nickname = net::tidy(name, net::kNameChars);
    if (invitation) app.online.invite(invitation);
    else if (!hidden && !gallery && !app.demo) app.online.follow_link();
    if (app.demo) app.start(seed);
    if (gallery) app.show_gallery();

    if (hidden) {
        app.view.set_light_quality(app.menu[App::Light].at ? app.menu[App::Light].at - 1 : 1);
        if (invitation) { // in real time
            for (const Uint64 end = SDL_GetTicks64() + Uint64(seconds * 1000); SDL_GetTicks64() < end; SDL_Delay(4)) app.frame();
        }
        if (!app.match && !menu_only && !invitation) app.start(seed);
        for (int i = 0; app.match && !gallery && i < int(seconds * 60); ++i) app.tick();
        SDL_GL_GetDrawableSize(app.window, &width, &height);
        if (bench) {
            std::vector<double> ms;
            for (int i = 0; i < bench; ++i) {
                if (!gallery) app.tick();
                auto t0 = std::chrono::steady_clock::now();
                app.render(0);
                glFinish();
                ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
            }
            std::sort(ms.begin(), ms.end());
            std::printf("%s\n%dx%d: median %.2f ms, 99%% below %.2f ms\n", app.view.info().c_str(), width, height, ms[ms.size() / 2], ms[ms.size() * 99 / 100]);
        }
        for (int i = 0; i < 12; ++i) app.render(0); // let bounced and far light settle
        const GLenum e = glGetError();
        if (e) SDL_Log("OpenGL error 0x%x", e);
        const bool ok = (!shot || save_picture(shot, width, height)) && !e;
        SDL_Quit();
        return ok ? 0 : 1;
    }
#ifdef __EMSCRIPTEN__
    emscripten_set_main_loop([] { app.frame(); }, 0, true);
#else
    while (app.running) app.frame();
    SDL_GL_DeleteContext(app.context);
    SDL_DestroyWindow(app.window);
    SDL_Quit();
#endif
    return 0;
}
