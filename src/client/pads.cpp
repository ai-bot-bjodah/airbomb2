// SPDX-License-Identifier: MIT
#include "pads.hpp"
#include <algorithm>
#include <cmath>

namespace client {

// -1 .. 1, with a dead zone in which worn sticks and triggers may rest.
static float axis(SDL_GameController* d, SDL_GameControllerAxis a, float dead) {
    const float v = std::clamp(float(SDL_GameControllerGetAxis(d, a)) / 32767, -1.0f, 1.0f);
    return std::copysign(std::max(0.0f, std::abs(v) - dead) / (1 - dead), v);
}

// Small movements of the stick turn the ship gently, for aiming; all the way still turns at full rate.
static float gentle(float v) { return v * (0.4f + 0.6f * v * v); }

void Pads::start() {
    if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) < 0) SDL_Log("no game controllers: %s", SDL_GetError());
}

int Pads::player_of(SDL_JoystickID id) const {
    for (int p = 0; p < 2; ++p) if (pads_[size_t(p)].device && pads_[size_t(p)].id == id) return p;
    return -1;
}

// A controller that comes back takes the free place, so the other player keeps theirs.
void Pads::fill() {
    for (int i = 0; i < SDL_NumJoysticks(); ++i) {
        const SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(i);
        if (!SDL_IsGameController(i) || player_of(id) >= 0) continue;
        for (Pad& p : pads_) {
            if (p.device) continue;
            p = {};
            p.device = SDL_GameControllerOpen(i);
            p.id = id;
            if (!p.device) SDL_Log("controller: %s", SDL_GetError());
            break;
        }
    }
}

std::optional<Pads::Press> Pads::handle(const SDL_Event& e) {
    if (e.type == SDL_CONTROLLERDEVICEADDED) fill();
    if (e.type == SDL_CONTROLLERDEVICEREMOVED) {
        const int p = player_of(e.cdevice.which);
        if (p < 0) return {};
        SDL_GameControllerClose(pads_[size_t(p)].device);
        pads_[size_t(p)] = {};
        fill(); // perhaps a third one was waiting
    }
    if (e.type == SDL_CONTROLLERBUTTONDOWN) {
        const int p = player_of(e.cbutton.which);
        if (p < 0) return {};
        pads_[size_t(p)].awake = true;
        return Press{p, SDL_GameControllerButton(e.cbutton.button)};
    }
    if (e.type == SDL_CONTROLLERAXISMOTION) {
        const int p = player_of(e.caxis.which);
        if (p < 0) return {};
        pads_[size_t(p)].awake = true;
        if (e.caxis.axis != SDL_CONTROLLER_AXIS_LEFTX && e.caxis.axis != SDL_CONTROLLER_AXIS_LEFTY) return {};
        const bool upright = e.caxis.axis == SDL_CONTROLLER_AXIS_LEFTY;
        int& was = pads_[size_t(p)].pushed[upright];
        // Where the stick is now: before its first real move, SDL also reports where it seemed to rest.
        const int value = SDL_GameControllerGetAxis(pads_[size_t(p)].device, SDL_GameControllerAxis(e.caxis.axis));
        const int size = std::abs(value), side = value < 0 ? -1 : 1;
        // Let go further back than it took to push, so a trembling thumb is one push.
        const int now = size > 20000 || (size > 12000 && was == side) ? side : 0;
        if (now == was) return {};
        was = now;
        if (now) return Press{p, upright ? (now < 0 ? SDL_CONTROLLER_BUTTON_DPAD_UP : SDL_CONTROLLER_BUTTON_DPAD_DOWN)
                                         : (now < 0 ? SDL_CONTROLLER_BUTTON_DPAD_LEFT : SDL_CONTROLLER_BUTTON_DPAD_RIGHT)};
    }
    return {};
}

sim::Input Pads::tap(SDL_GameControllerButton b) {
    sim::Input in;
    in.fire = b == SDL_CONTROLLER_BUTTON_A;
    in.missile = b == SDL_CONTROLLER_BUTTON_X;
    in.flare = b == SDL_CONTROLLER_BUTTON_B;
    in.mine = b == SDL_CONTROLLER_BUTTON_Y;
    in.boost = b == SDL_CONTROLLER_BUTTON_LEFTSHOULDER || b == SDL_CONTROLLER_BUTTON_RIGHTSHOULDER;
    return in;
}

sim::Input Pads::read(int player) const {
    sim::Input in;
    SDL_GameController* d = pads_[size_t(player)].device;
    if (!d) return in;
    auto held = [&](SDL_GameControllerButton b) { return SDL_GameControllerGetButton(d, b) != 0; };
    in.fire = held(SDL_CONTROLLER_BUTTON_A);
    in.missile = held(SDL_CONTROLLER_BUTTON_X);
    in.flare = held(SDL_CONTROLLER_BUTTON_B);
    in.mine = held(SDL_CONTROLLER_BUTTON_Y);
    in.boost = held(SDL_CONTROLLER_BUTTON_LEFTSHOULDER) || held(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
    in.turn = std::clamp(float(held(SDL_CONTROLLER_BUTTON_DPAD_LEFT)) - float(held(SDL_CONTROLLER_BUTTON_DPAD_RIGHT))
                         - (pads_[size_t(player)].awake ? gentle(axis(d, SDL_CONTROLLER_AXIS_LEFTX, 0.12f)) : 0.0f), -1.0f, 1.0f);
    in.thrust = held(SDL_CONTROLLER_BUTTON_DPAD_UP) ? 1.0f : std::max(0.0f, axis(d, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 0.05f));
    in.reverse = held(SDL_CONTROLLER_BUTTON_DPAD_DOWN) ? 1.0f : std::max(0.0f, axis(d, SDL_CONTROLLER_AXIS_TRIGGERLEFT, 0.05f));
    return in;
}

} // namespace client
