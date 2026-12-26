// SPDX-License-Identifier: MIT
// Online play: connecting, the lobby screens, coming back after a lost connection, and chat.
#pragma once
#include "link.hpp"
#include "net/remote.hpp"
#include "render/renderer.hpp"
#include <SDL.h>

namespace client {

class Online {
public:
    Online();

    bool open = false;               // these screens or an online match are up
    std::string nickname, server = "localhost";
    std::function<void()> remember;  // settings changed
    std::function<void()> click;

    void enter();                    // from the main menu
    void follow_link();              // at start-up: an invitation in the page's address, or a match to return to
    void invite(const std::string& address) { server = address; enter(); connect(); }
    void frame(float dt);            // every frame, playing or not
    void tick(const sim::Input& in);
    void key(SDL_Scancode k, SDL_Keymod mod);
    void text(const char* utf8);
    void mouse(float x, float y, bool pressed, bool right);
    void draw(render::Renderer& r);          // the screens
    void draw_overlay(render::Renderer& r);  // on top of a match

    bool playing() const { return open && remote.playing(); }
    bool typing() const { return playing() && (chatting_ || leaving_); } // keys are not for the ship
    net::Remote remote;

private:
    enum class Act { None, Name, Server, Connect, Back, Create, Code, Password, Room, Option, Seat, Invite, Ready, Start, Leave, Chat };
    struct Item { Act act; int arg; std::string label, value; float x, y, w; bool live; };
    std::vector<Item> items() const;
    std::string* field(Act a);
    size_t field_limit(Act a) const;
    void connect();
    void hang_up(const std::string& why = "");
    void activate(const Item& it, int by);
    void change(int option, int by);
    void join(const std::string& code);
    std::string invite_link() const;
    void draw_players(render::Renderer& r);
    void draw_chat(render::Renderer& r, float x, float y, float w, int lines, bool fading);

    Link link_;
    Address address_;
    bool wanted_ = false, greeted_ = false; // stay connected; said hello on this connection
    float retry_ = 0, lost_for_ = 0, now_ = 0, copied_ = -9;
    std::string token_, code_, password_, say_, pending_; // pending: room to join once connected
    bool asking_password_ = false;
    bool chatting_ = false, leaving_ = false;
    int row_ = 0;
    net::Remote::Where shown_ = net::Remote::Where::Connecting;
};

} // namespace client
