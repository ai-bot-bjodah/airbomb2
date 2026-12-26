// SPDX-License-Identifier: MIT
#include "online.hpp"
#include "scene.hpp"
#ifdef __EMSCRIPTEN__
#include <emscripten.h>

EM_JS(char*, room_in_address, (), { return stringToNewUTF8(new URLSearchParams(location.search).get('room') || ""); });
EM_JS(void, show_room_in_address, (const char* code), { // so that the page's address is the invitation
    const u = new URL(location.href), c = UTF8ToString(code);
    if (c) u.searchParams.set('room', c); else u.searchParams.delete('room');
    try { history.replaceState(null, "", u); } catch (e) {}
});
EM_JS(char*, page_address, (), { return stringToNewUTF8(location.origin + location.pathname); });
// Kept per tab, so that reloading the page returns to the match and a second tab is another player.
EM_JS(char*, stored_token, (), { try { return stringToNewUTF8(sessionStorage.getItem('airbomb2-seat') || ""); } catch (e) { return stringToNewUTF8(""); } });
EM_JS(void, store_token, (const char* t), { try { sessionStorage.setItem('airbomb2-seat', UTF8ToString(t)); } catch (e) {} });
EM_JS(void, copy_text, (const char* text), {
    const t = UTF8ToString(text);
    const old = () => {
        const a = document.createElement('textarea');
        a.value = t;
        document.body.appendChild(a);
        a.select();
        try { document.execCommand('copy'); } catch (e) {}
        a.remove();
        document.getElementById('canvas').focus();
    };
    if (navigator.clipboard && isSecureContext) navigator.clipboard.writeText(t).catch(old); else old();
});
static std::string take(char* p) { std::string s = p; std::free(p); return s; }
#endif

namespace client {
using namespace sim;
using net::Remote;
using render::Align;
using render::Colour;
using render::Renderer;

namespace {
#ifdef __EMSCRIPTEN__
constexpr bool kWeb = true;
#else
constexpr bool kWeb = false;
#endif
const Colour kLit{1, 0.88f, 0.55f, 1}, kPlain{0.68f, 0.75f, 0.86f, 1}, kOff{0.40f, 0.45f, 0.54f, 1}, kHint{0.55f, 0.62f, 0.74f, 1}, kWarn{1, 0.55f, 0.4f, 1};
constexpr float kMid = render::kViewW / 2, kStep = 40;
constexpr const char* kCentres[] = {"EMPTY", "STAR", "DOUBLE STAR", "BLACK HOLE", "RANDOM"};
enum Setting { Sides, FriendlyFire, Rules, CentreIs, Edges, Rocks, Bots, SkillIs, kSettings };

std::string upper(std::string s) {
    for (size_t i = 0; i < s.size(); ++i) {
        const auto c = static_cast<unsigned char>(s[i]);
        if (c >= 'a' && c <= 'z') s[i] = char(c - 32);
        else if (i > 0 && static_cast<unsigned char>(s[i - 1]) == 0xc3 && c >= 0xa0 && c <= 0xbe && c != 0xb7) s[i] = char(c - 32); // å, é and the like
    }
    return s;
}

size_t letters(std::string_view s) {
    size_t n = 0;
    for (char c : s) n += (static_cast<unsigned char>(c) & 0xc0) != 0x80;
    return n;
}
}

Online::Online() {
    link_.on_message = [this](std::string_view m) { if (!remote.receive(m)) hang_up("THE SERVER SENT SOMETHING UNREADABLE"); };
    remote.send = [this](std::string m) { link_.send(std::move(m)); };
}

void Online::enter() {
    open = true;
    row_ = 0;
    remote.notice.clear();
    if (kWeb && !nickname.empty()) connect();
}

void Online::follow_link() {
#ifdef __EMSCRIPTEN__
    pending_ = upper(take(room_in_address()));
    token_ = take(stored_token());
    if (!pending_.empty()) enter(); // without a nickname, that is asked first
#endif
}

void Online::connect() {
    nickname = net::tidy(nickname, net::kNameChars);
    if (nickname.empty()) { remote.notice = "PICK A NICKNAME FIRST"; row_ = 0; return; }
    if (!Link::available()) { remote.notice = "THIS VERSION WAS BUILT WITHOUT ONLINE PLAY"; return; }
    if (!kWeb && !parse_address(server, address_)) { remote.notice = "THAT IS NOT A SERVER ADDRESS"; return; }
#if !defined(AIRBOMB_TLS) && !defined(__EMSCRIPTEN__)
    if (address_.secure) { remote.notice = "THIS VERSION WAS BUILT WITHOUT HTTPS SUPPORT"; return; }
#endif
    if (!address_.room.empty()) pending_ = address_.room;
    if (remember) remember();
    remote.notice.clear();
    wanted_ = true;
    greeted_ = false;
    lost_for_ = 0;
    link_.open(address_);
}

void Online::hang_up(const std::string& why) {
    // Called from inside a message as well, so the link itself is closed in frame().
    wanted_ = false;
    if (!why.empty()) remote.notice = why;
}

void Online::join(const std::string& code) {
    code_ = upper(code);
    remote.notice.clear();
    remote.join(code_, password_);
}

void Online::frame(float dt) {
    now_ += dt;
    link_.poll();
    const auto st = link_.state();
    if (!wanted_) {
        if (st != Link::State::Idle) link_.close();
        if (remote.where != Remote::Where::Connecting || remote.playing()) { // forget the match, keep callbacks and message
            const std::string notice = remote.notice;
            const auto send = remote.send;
            remote = Remote{};
            remote.send = send;
            remote.notice = notice;
        }
    } else if (st == Link::State::Open) {
        lost_for_ = 0;
        if (!greeted_) { greeted_ = true; remote.hello(nickname, token_); }
        if (remote.where != Remote::Where::Connecting && token_ != remote.token) {
            token_ = remote.token;
#ifdef __EMSCRIPTEN__
            store_token(token_.c_str());
#endif
        }
        if (remote.where == Remote::Where::Lobby && !pending_.empty()) { const std::string code = std::exchange(pending_, ""); join(code); }
    } else if (st == Link::State::Closed) {
        if (remote.outdated || remote.final) {
            hang_up();
        } else {
            remote.where = Remote::Where::Connecting;
            if (lost_for_ == 0) retry_ = greeted_ ? 0.3f : 2;
            lost_for_ += dt;
            if ((retry_ -= dt) <= 0) { retry_ = 2; greeted_ = false; link_.open(address_); }
            if (lost_for_ > (token_.empty() ? 6.0f : 58.0f)) hang_up("COULD NOT REACH THE SERVER");
        }
    } else if (st == Link::State::Connecting && lost_for_ > 0) {
        lost_for_ += dt;
    }

    if (remote.where != shown_) { // another screen
        shown_ = remote.where;
        row_ = 0;
        asking_password_ = false;
        if (shown_ == Remote::Where::Room) password_.clear();
#ifdef __EMSCRIPTEN__
        if (shown_ != Remote::Where::Connecting) show_room_in_address(shown_ == Remote::Where::Room ? remote.room.code.c_str() : "");
#endif
    }
    if (shown_ == Remote::Where::Lobby && remote.notice.find("password") != std::string::npos && !asking_password_) { asking_password_ = true; row_ = 0; }
    if (!remote.playing()) leaving_ = chatting_ = false;
    row_ = std::clamp(row_, 0, std::max(0, int(items().size()) - 1));
}

void Online::tick(const Input& in) { remote.tick(typing() ? Input{} : in); }

std::string Online::invite_link() const {
#ifdef __EMSCRIPTEN__
    return take(page_address()) + "?room=" + remote.room.code;
#else
    return address_.page() + "?room=" + remote.room.code;
#endif
}

std::string* Online::field(Act a) {
    return a == Act::Name ? &nickname : a == Act::Server ? &server : a == Act::Code ? &code_ : a == Act::Password ? &password_ : a == Act::Chat ? &say_ : nullptr;
}

size_t Online::field_limit(Act a) const {
    return a == Act::Name ? net::kNameChars : a == Act::Server ? 60 : a == Act::Code ? 120 : a == Act::Password ? net::kPasswordBytes / 2 : 80;
}

std::vector<Online::Item> Online::items() const {
    std::vector<Item> v;
    auto add = [&](Act a, std::string label, std::string value = "", int arg = 0, bool live = true, float x = 400, float w = 800, float y0 = 290) {
        v.push_back({a, arg, std::move(label), std::move(value), x, y0 + kStep * float(v.size()), w, live});
    };
    if (remote.where == Remote::Where::Connecting) {
        if (wanted_) { add(Act::Back, "CANCEL"); return v; }
        add(Act::Name, "NICKNAME", nickname);
        if (!kWeb) add(Act::Server, "SERVER OR INVITE LINK", server);
        add(Act::Connect, "CONNECT");
        add(Act::Back, "BACK");
    } else if (remote.where == Remote::Where::Lobby) {
        if (asking_password_) {
            add(Act::Password, "PASSWORD FOR ROOM " + code_, password_);
            add(Act::Back, "BACK");
            return v;
        }
        add(Act::Create, "CREATE A ROOM");
        add(Act::Code, "JOIN WITH A CODE", code_);
        int n = 0;
        for (const auto& l : remote.rooms) {
            if (++n > 9) break;
            add(Act::Room, l.host + "'S ROOM", std::string(l.locked ? "PASSWORD   " : "") + (l.playing ? "PLAYING   " : "") + (l.teams ? "TEAMS   " : "") + kCentres[int(l.centre)] + "   " + std::to_string(l.players) + "/8", n - 1);
        }
        add(Act::Back, "DISCONNECT");
    } else {
        const net::RoomConfig& c = remote.room.config;
        const bool host = remote.host();
        const auto& me = remote.room.members[size_t(remote.room.you)];
        auto row = [&](Act a, std::string label, std::string value = "", int arg = 0, bool live = true) { add(a, std::move(label), std::move(value), arg, live, 70, 720, 200); };
        if (host) row(Act::Start, "START THE MATCH");
        else row(Act::Ready, me.ready ? "READY" : "PRESS WHEN READY", me.ready ? "YES" : "NO");
        row(Act::Seat, c.teams ? "MY TEAM" : "MY COLOUR", c.teams ? (me.team ? "RED" : "BLUE") : std::to_string(me.slot + 1));
        row(Act::Invite, "COPY INVITE LINK", now_ - copied_ < 2 ? "COPIED" : "");
        row(Act::Option, "SIDES", c.teams ? "TWO TEAMS" : "FREE FOR ALL", Sides, host);
        if (c.teams) row(Act::Option, "FRIENDLY FIRE", c.friendly_fire ? "ON" : "OFF", FriendlyFire, host);
        row(Act::Option, "RULES", c.rule == Rule::Timed ? "4 MINUTES, RESPAWN" : "FIRST TO 3 ROUNDS", Rules, host);
        row(Act::Option, "ARENA CENTRE", kCentres[int(c.centre)], CentreIs, host);
        row(Act::Option, "ARENA EDGES", c.walls ? "BOUNCY WALLS" : "WRAP AROUND", Edges, host);
        constexpr const char* rocks[] = {"NONE", "FEW", "SOME", "MANY"};
        row(Act::Option, "COMETS AND METEORS", rocks[c.comets], Rocks, host);
        row(Act::Option, "BOTS", std::to_string(c.bots), Bots, host);
        constexpr const char* skills[] = {"EASY", "NORMAL", "HARD"};
        row(Act::Option, "BOT SKILL", skills[int(c.skill)], SkillIs, host);
        if (host) row(Act::Password, "PASSWORD", asking_password_ ? password_ : c.password.empty() && password_.empty() ? "NONE" : c.password);
        row(Act::Chat, "SAY", say_);
        row(Act::Leave, "LEAVE THE ROOM");
    }
    return v;
}

void Online::change(int option, int by) {
    net::RoomConfig c = remote.room.config;
    auto turn = [&](int v, int n) { return (v + by + n) % n; };
    switch (option) {
    case Sides: c.teams = !c.teams; break;
    case FriendlyFire: c.friendly_fire = !c.friendly_fire; break;
    case Rules: c.rule = c.rule == Rule::Timed ? Rule::Rounds : Rule::Timed; break;
    case CentreIs: c.centre = Centre(turn(int(c.centre), kCentreChoices)); break;
    case Edges: c.walls = !c.walls; break;
    case Rocks: c.comets = turn(c.comets, 4); break;
    case Bots: c.bots = turn(c.bots, kMaxShips + 1 - int(remote.room.members.size())); break;
    case SkillIs: c.skill = Skill(turn(int(c.skill), 3)); break;
    }
    remote.room.config = c; // shown at once; the server confirms
    remote.configure(c);
}

void Online::activate(const Item& it, int by) {
    if (!it.live) return;
    if (click) click();
    switch (it.act) {
    case Act::Name: case Act::Server: ++row_; break;
    case Act::Connect: connect(); break;
    case Act::Back:
        if (asking_password_) { asking_password_ = false; remote.notice.clear(); password_.clear(); row_ = 0; }
        else if (wanted_) { token_.clear(); pending_.clear(); address_.room.clear(); hang_up(); open = !(kWeb || remote.where == Remote::Where::Connecting); row_ = 0; }
        else open = false;
        break;
    case Act::Create: remote.notice.clear(); remote.create(); break;
    case Act::Code: {
        Address a;
        if (code_.find("room=") != std::string::npos && parse_address(code_, a)) code_ = a.room; // a whole link was pasted
        password_.clear();
        if (!code_.empty()) join(code_);
        break;
    }
    case Act::Room: {
        const auto& l = remote.rooms[size_t(it.arg)];
        password_.clear();
        if (l.locked) { code_ = l.code; asking_password_ = true; row_ = 0; } else join(l.code);
        break;
    }
    case Act::Password:
        if (remote.where == Remote::Where::Lobby) { join(code_); break; }
        { net::RoomConfig c = remote.room.config; if (asking_password_) c.password = password_; asking_password_ = false; remote.room.config = c; remote.configure(c); }
        break;
    case Act::Option: change(it.arg, by); break;
    case Act::Seat: {
        const auto& me = remote.room.members[size_t(remote.room.you)];
        if (remote.room.config.teams) { remote.take_seat(!me.team); break; }
        for (int s = (me.slot + by + kMaxShips) % kMaxShips; s != me.slot; s = (s + by + kMaxShips) % kMaxShips) {
            bool taken = false;
            for (auto& m : remote.room.members) taken |= m.slot == s;
            if (!taken) { remote.take_seat(s); break; }
        }
        break;
    }
    case Act::Invite:
#ifdef __EMSCRIPTEN__
        copy_text(invite_link().c_str());
#else
        SDL_SetClipboardText(invite_link().c_str());
#endif
        copied_ = now_;
        break;
    case Act::Ready: remote.ready(!remote.room.members[size_t(remote.room.you)].ready); break;
    case Act::Start: remote.notice.clear(); remote.start(); break;
    case Act::Leave: remote.leave(); break;
    case Act::Chat: if (!say_.empty()) { remote.say(say_); say_.clear(); } break;
    case Act::None: break;
    }
}

void Online::key(SDL_Scancode k, SDL_Keymod mod) {
    const bool enter = k == SDL_SCANCODE_RETURN || k == SDL_SCANCODE_KP_ENTER, escape = k == SDL_SCANCODE_ESCAPE;
    auto edit = [&](std::string& s, Act a) {
        if (k == SDL_SCANCODE_BACKSPACE) {
            while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xc0) == 0x80) s.pop_back();
            if (!s.empty()) s.pop_back();
        }
        if (!kWeb && k == SDL_SCANCODE_V && (mod & (KMOD_CTRL | KMOD_GUI)))
            if (char* clip = SDL_GetClipboardText()) { if (a == Act::Server || a == Act::Code) s.clear(); text(clip); SDL_free(clip); }
    };
    if (playing()) {
        if (chatting_) {
            if (enter) { if (!say_.empty()) remote.say(say_); say_.clear(); chatting_ = false; }
            else if (escape) chatting_ = false;
            else edit(say_, Act::Chat);
        } else if (leaving_) {
            if (enter) { remote.leave(); leaving_ = false; }
            if (escape) leaving_ = false;
        } else if (escape) {
            if (remote.where == Remote::Where::Connecting) hang_up("YOU LEFT THE MATCH"); else leaving_ = true;
        } else if (k == SDL_SCANCODE_T) {
            chatting_ = true;
            SDL_FlushEvent(SDL_TEXTINPUT); // not the t itself
        }
        return;
    }
    const auto list = items();
    const int n = int(list.size());
    const Item& it = list[size_t(std::min(row_, n - 1))];
    std::string* f = field(it.act);
    auto move = [&](int by) {
        if (it.act == Act::Password && remote.where == Remote::Where::Room && asking_password_) activate(it, 1); // leaving the field keeps it
        for (int i = 0; i < n; ++i) { row_ = (row_ + by + n) % n; if (list[size_t(row_)].live) break; }
    };
    if (k == SDL_SCANCODE_UP || (!f && k == SDL_SCANCODE_W)) { move(-1); return; }
    if (k == SDL_SCANCODE_DOWN || k == SDL_SCANCODE_TAB || (!f && k == SDL_SCANCODE_S)) { move(1); return; }
    if (escape) {
        for (const Item& b : list) if (b.act == Act::Back || b.act == Act::Leave) { activate(b, 1); break; }
        return;
    }
    if (enter) { activate(it, 1); return; }
    if (f) {
        if (it.act == Act::Password && remote.where == Remote::Where::Room && k == SDL_SCANCODE_BACKSPACE && !asking_password_) { password_ = remote.room.config.password; asking_password_ = true; }
        edit(*f, it.act);
        return;
    }
    const bool option = it.act == Act::Option || it.act == Act::Seat;
    if (option && (k == SDL_SCANCODE_LEFT || k == SDL_SCANCODE_A)) activate(it, -1);
    if (option && (k == SDL_SCANCODE_RIGHT || k == SDL_SCANCODE_D)) activate(it, 1);
    if (k == SDL_SCANCODE_SPACE) activate(it, 1);
}

void Online::text(const char* utf8) {
    std::string* f = nullptr;
    size_t limit = 80;
    if (playing()) { if (chatting_) f = &say_; }
    else {
        const auto list = items();
        const Item& it = list[size_t(std::min(row_, int(list.size()) - 1))];
        f = field(it.act);
        limit = field_limit(it.act);
        if (it.act == Act::Password && remote.where == Remote::Where::Room && !asking_password_) { asking_password_ = true; password_.clear(); }
    }
    if (!f) return;
    // Whatever is typed one character at a time keeps its spaces; tidy() has the last word on sending.
    const std::string more = std::string_view(utf8) == " " ? " " : net::tidy(utf8, limit);
    for (size_t i = 0; i < more.size();) {
        size_t len = 1;
        while (i + len < more.size() && (static_cast<unsigned char>(more[i + len]) & 0xc0) == 0x80) ++len;
        if (letters(*f) >= limit) break;
        f->append(more, i, len);
        i += len;
    }
}

void Online::mouse(float x, float y, bool pressed, bool right) {
    if (playing()) return;
    const auto list = items();
    for (int i = 0; i < int(list.size()); ++i) {
        const Item& it = list[size_t(i)];
        if (x < it.x || x > it.x + it.w || y < it.y - 13 || y > it.y + kStep - 13 || !it.live) continue;
        if (!pressed) { if (!field(list[size_t(std::min(row_, int(list.size()) - 1))].act)) row_ = i; continue; } // the pointer does not take you out of a text field
        row_ = i;
        if (!field(it.act)) activate(it, right ? -1 : 1);
        return;
    }
}

void Online::draw_players(Renderer& r) {
    const auto& room = remote.room;
    r.text(840, 200, "PLAYERS", 11, kHint);
    float y = 226;
    for (size_t i = 0; i < room.members.size(); ++i, y += 33) {
        const auto& m = room.members[i];
        const Colour c = team_colour(room.config.teams ? m.team : m.slot);
        r.box(840, y, 690, 28, int(i) == room.you ? Colour{0.10f, 0.16f, 0.28f, 0.85f} : Colour{0.04f, 0.055f, 0.09f, 0.8f}, 5);
        r.box(850, y + 6, 16, 16, c, 3);
        r.text(880, y + 7, m.name, 13.5f, m.here ? kPlain : kOff);
        r.text(1518, y + 8, !m.here ? "CONNECTION LOST" : m.host ? "HOST" : m.ready ? "READY" : "NOT READY", 11, !m.here ? kWarn : m.host || m.ready ? Colour{0.45f, 0.9f, 0.55f, 1} : kHint, Align::Right);
    }
}

void Online::draw_chat(Renderer& r, float x, float y, float w, int lines, bool fading) {
    // Newest at the bottom, long lines broken between words.
    struct Row { std::string text; Colour c; };
    std::vector<Row> rows;
    for (const auto& l : remote.chat) {
        const float age = l.age(remote.clock());
        const float shown = fading && !chatting_ ? std::clamp((9 - age) / 1.5f, 0.0f, 1.0f) : 1.0f;
        if (shown <= 0) continue;
        const Colour c = render::fade(l.who.empty() ? kHint : Colour{0.90f, 0.93f, 1, 1}, shown);
        std::string rest = l.who.empty() ? l.text : l.who + ": " + l.text;
        while (!rest.empty()) {
            size_t cut = rest.size();
            while (cut > 1 && r.text_width(std::string_view(rest).substr(0, cut), 12) > w) {
                const size_t space = rest.rfind(' ', cut - 1);
                cut = space != std::string::npos && space > 0 ? space : cut - 1;
                while (cut > 1 && cut < rest.size() && (static_cast<unsigned char>(rest[cut]) & 0xc0) == 0x80) --cut;
            }
            rows.push_back({rest.substr(0, cut), c});
            rest.erase(0, cut + (cut < rest.size() && rest[cut] == ' '));
        }
    }
    const int skip = std::max(0, int(rows.size()) - lines);
    const int n = int(rows.size()) - skip;
    for (int i = 0; i < n; ++i) r.text(x, y + 21 * float(lines - n + i), rows[size_t(skip + i)].text, 12, rows[size_t(skip + i)].c);
}

void Online::draw(Renderer& r) {
    const bool in_room = remote.where == Remote::Where::Room;
    r.text(in_room ? 70 : kMid, in_room ? 90 : 110, in_room ? "ROOM " + remote.room.code : wanted_ && shown_ == Remote::Where::Lobby ? "ROOMS" : "ONLINE", in_room ? 44 : 54, {0.45f, 0.75f, 1, 1}, in_room ? Align::Left : Align::Centre);
    if (in_room) {
        r.box(830, 188, 710, 314, {0.01f, 0.014f, 0.028f, 0.6f}, 8);
        r.box(830, 514, 710, 262, {0.01f, 0.014f, 0.028f, 0.6f}, 8);
        const std::string link = invite_link();
        const bool here = link.find("//localhost") != std::string::npos || link.find("//127.") != std::string::npos;
        r.text(1540, 100, link, 12, kPlain, Align::Right);
        r.text(1540, 124, here ? "THIS LINK ONLY WORKS ON THIS COMPUTER. TO INVITE OTHERS, OPEN THE GAME BY ITS NETWORK ADDRESS" : "SEND THIS LINK TO INVITE FRIENDS", 9.5f, here ? kWarn : kHint, Align::Right);
        draw_players(r);
        draw_chat(r, 846, 526, 676, 11, false);
    } else if (remote.where == Remote::Where::Lobby && !asking_password_) {
        r.text(kMid, 196, "HELLO " + upper(remote.name), 14, kHint, Align::Centre);
        if (remote.rooms.empty()) r.text(kMid, 460, "NOBODY HAS OPENED A ROOM YET", 13, kHint, Align::Centre);
    }
    if (remote.where == Remote::Where::Connecting && wanted_) r.text(kMid, 230, lost_for_ > 0 ? "NO CONNECTION, TRYING AGAIN" : "CONNECTING", 18, kPlain, Align::Centre);

    const auto list = items();
    for (int i = 0; i < int(list.size()); ++i) {
        const Item& it = list[size_t(i)];
        const bool on = i == row_, editable = it.act == Act::Name || it.act == Act::Server || it.act == Act::Code || it.act == Act::Password || it.act == Act::Chat;
        if (on) {
            r.box(it.x, it.y - 12, it.w, kStep - 2, {0.10f, 0.16f, 0.28f, 0.85f}, 8);
            r.box(it.x, it.y - 12, 4, kStep - 2, {1, 0.75f, 0.3f, 1}, 2);
        }
        const Colour c = !it.live ? kOff : on ? kLit : kPlain;
        r.text(it.x + 30, it.y, it.label, 15, c);
        std::string value = it.value;
        const float room = it.w - 90 - r.text_width(it.label, 15);
        while (!value.empty() && r.text_width(value, 15) > room) { // show the end of what is being typed
            value.erase(0, 1);
            while (!value.empty() && (static_cast<unsigned char>(value.front()) & 0xc0) == 0x80) value.erase(0, 1);
        }
        if (on && editable) {
            r.text(it.x + it.w - 34, it.y, value, 15, c, Align::Right);
            if (std::fmod(now_, 1.0f) < 0.6f) r.box(it.x + it.w - 30, it.y - 2, 2, 19, kLit);
        } else {
            if (on && (it.act == Act::Option || it.act == Act::Seat)) value = "<  " + value + "  >";
            r.text(it.x + it.w - 30, it.y, value, 15, c, Align::Right);
        }
        if (it.act == Act::Seat && !remote.room.config.teams && !on) r.box(it.x + it.w - 66, it.y - 1, 16, 16, team_colour(remote.room.members[size_t(remote.room.you)].slot), 3);
    }
    if (!remote.notice.empty()) r.text(kMid, 792, upper(remote.notice), 14, kWarn, Align::Centre);
    const char* help = in_room ? "ARROWS OR MOUSE: CHOOSE     TYPE IN \"SAY\" TO TALK     ENTER: CONFIRM     ESC: LEAVE" : "ARROWS OR MOUSE: CHOOSE     ENTER: CONFIRM     ESC: BACK";
    r.text(kMid, 850, help, 10.5f, kHint, Align::Centre);
}

void Online::draw_overlay(Renderer& r) {
    const bool lost = remote.where == Remote::Where::Connecting;
    if (!lost && remote.round_trip() > 0) {
        const int ms = int(remote.round_trip() * 1000 + 0.5f);
        r.text(render::kViewW - 14, 880, std::to_string(ms) + " MS", 9, ms > 180 ? kWarn : kOff, Align::Right);
    }
    draw_chat(r, 1090, 700, 490, 8, true);
    if (chatting_) {
        r.box(1080, 872 - 4, 430, 24, {0.02f, 0.03f, 0.06f, 0.9f}, 5);
        std::string s = say_;
        while (r.text_width(s, 12) > 360) { s.erase(0, 1); while (!s.empty() && (static_cast<unsigned char>(s.front()) & 0xc0) == 0x80) s.erase(0, 1); }
        r.text(1090, 873, "SAY: " + s, 12, kLit);
    }
    auto box = [&](std::string_view a, std::string_view b, Colour c) {
        r.box(kMid - 330, 440, 660, 120, {0.01f, 0.015f, 0.03f, 0.85f}, 10);
        r.box(kMid - 330, 440, 660, 120, render::fade(c, 0.5f), 10, 1.5f);
        r.text(kMid, 468, a, 22, c, Align::Centre);
        r.text(kMid, 518, b, 13, kPlain, Align::Centre);
    };
    if (lost) box("CONNECTION LOST", "TRYING TO GET YOU BACK IN     ESC: GIVE UP", kWarn);
    else if (leaving_) box("LEAVE THE MATCH?", "ENTER: LEAVE     ESC: STAY", kLit);
    else if (remote.pilot() < 0) r.text(kMid, 140, "WATCHING: YOU FLY IN THE NEXT MATCH", 14, kPlain, Align::Centre);
}

} // namespace client
