// SPDX-License-Identifier: MIT
// One WebSocket to a game server: the browser's own on the web, Boost.Beast on the desktop.
// Everything happens on the main thread, inside poll() or between frames.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace client {

struct Address { // where a server lives, from whatever a player typed or pasted
    bool secure = false;
    std::string host, port, room;
    std::string page() const; // what to open in a browser
};
bool parse_address(std::string_view text, Address& out);

class Link {
public:
    enum class State { Idle, Connecting, Open, Closed };
    std::function<void(std::string_view)> on_message;

    Link();
    ~Link();
    Link(const Link&) = delete;
    Link& operator=(const Link&) = delete;
    static bool available();
    void open(const Address& a); // on the web the page's own server, whatever the address says
    void send(std::string message);
    void poll();
    void close();
    State state() const;

    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

} // namespace client
