// SPDX-License-Identifier: MIT
// Game controllers: the first one connected flies player 1, the second player 2.
#pragma once
#include "sim/world.hpp"
#include <SDL.h>
#include <array>
#include <optional>

namespace client {

struct Jolt { float power = 0; int ms = 0; }; // power 0 .. 1

// What the ships went through in the latest step, as something to feel.
class Knocks {
public:
    std::array<Jolt, sim::kMaxShips> tick(const sim::World& w);

private:
    std::array<float, sim::kMaxShips> before_{}; // what ship and shield could still take, 0 when lost
    std::array<float, sim::kMaxShips> stun_{};
};

class Pads {
public:
    struct Press { int player; SDL_GameControllerButton button; };

    void start(); // controllers already connected are announced as events
    // Follows controllers coming and going. Returns a button that just went down;
    // pushing the left stick counts as the direction pad.
    std::optional<Press> handle(const SDL_Event& e);
    sim::Input read(int player) const; // what is held now
    static sim::Input tap(SDL_GameControllerButton b); // the weapon or device on this button
    // Shakes a player's controller, or the one used last for -1. A weak jolt does not cut a stronger one short.
    void shake(int player, Jolt j);
    bool any() const { return pads_[0].device || pads_[1].device; }

private:
    struct Pad {
        SDL_GameController* device = nullptr;
        SDL_JoystickID id = -1;
        Uint32 used = 0, calm = 0; // when it was last used, and when it stops shaking
        float shaking = 0;
        bool awake = false; // has sent something; until then a wireless stick may read as pushed to a corner
        std::array<int, 2> pushed{}; // the left stick as a direction pad: -1, 0 or 1 per axis
    };
    void fill();
    int player_of(SDL_JoystickID id) const;
    std::array<Pad, 2> pads_;
};

} // namespace client
