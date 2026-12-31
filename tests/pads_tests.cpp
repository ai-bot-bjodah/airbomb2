// SPDX-License-Identifier: MIT
// Game controllers coming, going and being used, with SDL's virtual devices.
#include "client/pads.hpp"
#include <cstdio>
#include <cstdlib>
#include <vector>

using client::Pads;

static int bad = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); ++bad; } } while (0)

static std::vector<Pads::Press> pump(Pads& p) {
    std::vector<Pads::Press> v;
    for (int i = 0; i < 2; ++i) { // new devices are announced one round later
        SDL_Event e;
        while (SDL_PollEvent(&e)) if (const auto x = p.handle(e)) v.push_back(*x);
    }
    return v;
}

struct Felt { int times = 0; Uint16 heavy = 0, light = 0; } felt[8];
static int plugged = 0;

static SDL_Joystick* plug(int resting = 0) {
    SDL_VirtualJoystickDesc d{};
    d.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
    d.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
    d.naxes = SDL_CONTROLLER_AXIS_MAX;
    d.nbuttons = SDL_CONTROLLER_BUTTON_MAX;
    d.userdata = &felt[plugged++ % 8];
    d.Rumble = [](void* to, Uint16 heavy, Uint16 light) { auto& f = *static_cast<Felt*>(to); if (heavy || light) ++f.times; f.heavy = heavy; f.light = light; return 0; };
    SDL_Joystick* j = SDL_JoystickOpen(SDL_JoystickAttachVirtualEx(&d));
    if (!j) { std::printf("no virtual controllers: %s\n", SDL_GetError()); std::exit(77); }
    SDL_JoystickSetVirtualAxis(j, SDL_CONTROLLER_AXIS_TRIGGERLEFT, -32768); // released
    SDL_JoystickSetVirtualAxis(j, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, -32768);
    SDL_JoystickSetVirtualAxis(j, SDL_CONTROLLER_AXIS_LEFTX, Sint16(resting));
    return j;
}

static void unplug(SDL_Joystick* j) {
    const SDL_JoystickID id = SDL_JoystickInstanceID(j);
    SDL_JoystickClose(j);
    for (int i = 0; i < SDL_NumJoysticks(); ++i)
        if (SDL_JoystickGetDeviceInstanceID(i) == id) { SDL_JoystickDetachVirtual(i); return; }
}

int main(int, char**) {
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint(SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT, "0x0000/0x0000"); // leave real ones alone
    if (SDL_Init(SDL_INIT_VIDEO) < 0) { std::printf("no video: %s\n", SDL_GetError()); return 77; }
    Pads p;
    p.start();
    pump(p);
    CHECK(!p.any());
    SDL_Joystick *a = plug(), *b = plug();
    pump(p);
    CHECK(p.any());

    SDL_JoystickSetVirtualButton(b, SDL_CONTROLLER_BUTTON_A, 1);
    auto v = pump(p);
    CHECK(v.size() == 1 && v[0].player == 1 && v[0].button == SDL_CONTROLLER_BUTTON_A);
    CHECK(p.read(1).fire && !p.read(0).fire);
    SDL_JoystickSetVirtualButton(b, SDL_CONTROLLER_BUTTON_A, 0);
    CHECK(pump(p).empty() && !p.read(1).fire);

    auto stick = [&](int x) { SDL_JoystickSetVirtualAxis(a, SDL_CONTROLLER_AXIS_LEFTX, Sint16(x)); return pump(p); };
    v = stick(-32768);
    CHECK(v.size() == 1 && v[0].player == 0 && v[0].button == SDL_CONTROLLER_BUTTON_DPAD_LEFT);
    CHECK(p.read(0).turn > 0.99f && p.read(1).turn == 0); // left is positive
    CHECK(stick(-15000).empty() && stick(-25000).empty()); // still the same push
    stick(3000);
    CHECK(p.read(0).turn == 0); // inside the dead zone

    CHECK(p.read(0).thrust == 0 && !p.read(0).reverse);
    SDL_JoystickSetVirtualAxis(a, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 32767);
    SDL_JoystickSetVirtualAxis(a, SDL_CONTROLLER_AXIS_TRIGGERLEFT, 32767);
    pump(p);
    CHECK(p.read(0).thrust > 0.99f && p.read(0).reverse > 0.99f && p.read(1).thrust == 0);
    SDL_JoystickSetVirtualAxis(a, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 0); // half way
    SDL_JoystickSetVirtualAxis(a, SDL_CONTROLLER_AXIS_TRIGGERLEFT, 0);
    pump(p);
    CHECK(p.read(0).thrust > 0.4f && p.read(0).thrust < 0.6f && p.read(0).reverse > 0.4f && p.read(0).reverse < 0.6f);
    stick(-16384); // half way turns at less than half the rate
    CHECK(p.read(0).turn > 0.15f && p.read(0).turn < 0.4f);
    stick(0);

    SDL_JoystickSetVirtualButton(a, SDL_CONTROLLER_BUTTON_LEFTSHOULDER, 1);
    pump(p);
    CHECK(p.read(0).special && !p.read(0).boost && !p.read(1).special);
    SDL_JoystickSetVirtualButton(a, SDL_CONTROLLER_BUTTON_LEFTSHOULDER, 0);
    pump(p);

    p.shake(1, {0.9f, 400}); // each player feels their own
    CHECK(felt[1].times == 1 && felt[1].heavy > 40000 && felt[0].times == 0);
    p.shake(1, {0.3f, 90}); // a small one does not end a big one
    CHECK(felt[1].times == 1);
    p.shake(0, {0.3f, 90});
    CHECK(felt[0].times == 1 && felt[0].heavy < 5000 && felt[0].light > 15000);
    SDL_Delay(120);
    pump(p);
    CHECK(felt[0].light == 0 && felt[1].light > 0); // over, and still going
    {
        using namespace sim;
        WorldConfig cfg;
        cfg.centre = Centre::Star;
        cfg.comets = 0;
        World w(cfg);
        w.spawn_ship(0, 0, {-500, 0}, 0);
        w.spawn_ship(1, 1, {500, 0}, 0);
        client::Knocks k;
        CHECK(k.tick(w)[0].power == 0);
        w.damage(w.ships[0], Module::Core, 1, 1);
        const float small = k.tick(w)[0].power;
        w.damage(w.ships[0], Module::Core, 6, 1);
        const auto big = k.tick(w);
        CHECK(small > 0 && big[0].power > small && big[1].power == 0);
        w.ships[1].pos = {30, 0};
        w.step({});
        const auto sunk = k.tick(w)[1];
        CHECK(sunk.power == 1 && sunk.ms > 1000);
        CHECK(k.tick(w)[0].power == 0);
    }

    unplug(a); // player 1 drops out; player 2 stays player 2
    pump(p);
    CHECK(p.read(0).thrust == 0 && !p.read(0).reverse);
    SDL_JoystickSetVirtualButton(b, SDL_CONTROLLER_BUTTON_X, 1);
    v = pump(p);
    CHECK(v.size() == 1 && v[0].player == 1 && p.read(1).missile);
    a = plug();
    pump(p);
    SDL_JoystickSetVirtualButton(a, SDL_CONTROLLER_BUTTON_Y, 1);
    v = pump(p);
    CHECK(v.size() == 1 && v[0].player == 0 && p.read(0).mine);

    SDL_Joystick* c = plug(); // a third one waits, then takes over a free place
    pump(p);
    SDL_JoystickSetVirtualButton(c, SDL_CONTROLLER_BUTTON_B, 1);
    CHECK(pump(p).empty());
    unplug(b);
    pump(p);
    CHECK(p.read(1).flare);

    unplug(a); // a wireless one that has not reported yet seems to be pushed to the left
    a = plug(-32768);
    CHECK(pump(p).empty() && p.read(0).turn == 0);
    CHECK(stick(0).empty() && p.read(0).turn == 0); // its first report is not a push either
    v = stick(32767);
    CHECK(v.size() == 1 && v[0].button == SDL_CONTROLLER_BUTTON_DPAD_RIGHT && p.read(0).turn < -0.99f);

    std::printf("controllers: %s\n", bad ? "FAILED" : "all passed");
    SDL_Quit();
    return bad ? 1 : 0;
}
