// SPDX-License-Identifier: MIT
#include "link.hpp"
#include <algorithm>
#include <cctype>

namespace client {

bool parse_address(std::string_view text, Address& out) {
    out = {};
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.remove_prefix(1);
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.remove_suffix(1);
    bool scheme = false;
    for (auto [prefix, secure] : {std::pair{"https://", true}, {"wss://", true}, {"http://", false}, {"ws://", false}})
        if (text.substr(0, std::string_view(prefix).size()) == prefix) { text.remove_prefix(std::string_view(prefix).size()); out.secure = secure; scheme = true; break; }
    if (const size_t q = text.find("room="); q != std::string_view::npos)
        for (char c : text.substr(q + 5)) {
            if (!std::isalpha(static_cast<unsigned char>(c)) || out.room.size() >= 8) break;
            out.room += char(std::toupper(static_cast<unsigned char>(c)));
        }
    text = text.substr(0, text.find_first_of("/?#"));
    std::string_view port;
    if (!text.empty() && text.front() == '[') { // IPv6
        const size_t end = text.find(']');
        if (end == std::string_view::npos) return false;
        out.host = text.substr(1, end - 1);
        if (end + 1 < text.size() && text[end + 1] == ':') port = text.substr(end + 2);
    } else {
        const size_t colon = text.find(':');
        out.host = text.substr(0, colon);
        if (colon != std::string_view::npos) port = text.substr(colon + 1);
    }
    out.port = port.empty() ? (out.secure ? "443" : scheme ? "80" : "8080") : std::string(port);
    const bool digits = out.port.size() <= 5 && std::all_of(out.port.begin(), out.port.end(), [](unsigned char c) { return std::isdigit(c); });
    const bool plain = std::all_of(out.host.begin(), out.host.end(), [](unsigned char c) { return std::isalnum(c) || c == '.' || c == '-' || c == ':' || c == '_'; });
    return !out.host.empty() && digits && plain;
}

std::string Address::page() const {
    const std::string h = host.find(':') == std::string::npos ? host : "[" + host + "]";
    return (secure ? "https://" : "http://") + h + (port == (secure ? "443" : "80") ? "" : ":" + port) + "/";
}

} // namespace client

#ifdef __EMSCRIPTEN__
#include <cstdlib>
#include <emscripten.h>
#include <emscripten/websocket.h>

EM_JS(char*, socket_address, (), {
    const u = new URL('ws', location.href);
    u.protocol = location.protocol === 'https:' ? 'wss:' : 'ws:';
    return stringToNewUTF8(u.href);
});

namespace client {

struct Link::Impl {
    EMSCRIPTEN_WEBSOCKET_T socket = 0;
    State state = State::Idle;
};

Link::Link() : impl_(std::make_unique<Impl>()) {}
Link::~Link() { close(); }
bool Link::available() { return emscripten_websocket_is_supported(); }
Link::State Link::state() const { return impl_->state; }
void Link::poll() {}

void Link::open(const Address&) {
    close();
    char* url = socket_address();
    EmscriptenWebSocketCreateAttributes a{url, nullptr, true};
    impl_->socket = emscripten_websocket_new(&a);
    std::free(url);
    if (impl_->socket <= 0) { impl_->socket = 0; impl_->state = State::Closed; return; }
    impl_->state = State::Connecting;
    emscripten_websocket_set_onopen_callback(impl_->socket, this, [](int, const EmscriptenWebSocketOpenEvent* e, void* me) {
        auto* l = static_cast<Link*>(me);
        if (e->socket == l->impl_->socket) l->impl_->state = State::Open;
        return true;
    });
    emscripten_websocket_set_onmessage_callback(impl_->socket, this, [](int, const EmscriptenWebSocketMessageEvent* e, void* me) {
        auto* l = static_cast<Link*>(me);
        if (e->socket == l->impl_->socket && !e->isText) l->on_message({reinterpret_cast<const char*>(e->data), e->numBytes});
        return true;
    });
    emscripten_websocket_set_onclose_callback(impl_->socket, this, [](int, const EmscriptenWebSocketCloseEvent* e, void* me) {
        auto* l = static_cast<Link*>(me);
        if (e->socket == l->impl_->socket) l->impl_->state = State::Closed;
        return true;
    });
}

void Link::send(std::string m) {
    if (impl_->state == State::Open) emscripten_websocket_send_binary(impl_->socket, m.data(), uint32_t(m.size()));
}

void Link::close() {
    if (impl_->socket) {
        const auto s = std::exchange(impl_->socket, 0);
        emscripten_websocket_close(s, 1000, "");
        emscripten_websocket_delete(s);
    }
    impl_->state = State::Idle;
}

} // namespace client

#elif defined(AIRBOMB_ONLINE)
#include <boost/asio.hpp>
#include <boost/beast.hpp>
#ifdef AIRBOMB_TLS
#include <boost/asio/ssl.hpp>
#include <boost/beast/ssl.hpp>
#endif
#include <deque>

namespace client {
namespace asio = boost::asio;
namespace beast = boost::beast;
namespace websocket = beast::websocket;

struct Link::Impl {
    asio::io_context io;
    asio::steady_timer wake{io};
    std::deque<std::string> out;
    State state = State::Idle;
    std::function<void(std::string_view)>* on_message = nullptr;
#ifdef AIRBOMB_TLS
    asio::ssl::context tls{asio::ssl::context::tls_client};
#endif

    template <class Ws> asio::awaitable<void> write(Ws& ws) {
        for (;;) {
            while (!out.empty()) {
                const std::string m = std::move(out.front());
                out.pop_front();
                co_await ws.async_write(asio::buffer(m), asio::use_awaitable);
            }
            wake.expires_at(asio::steady_timer::time_point::max());
            co_await wake.async_wait(asio::as_tuple(asio::use_awaitable));
        }
    }

    template <class Ws> asio::awaitable<void> talk(Ws& ws, const Address& a) {
        beast::get_lowest_layer(ws).expires_never();
        beast::get_lowest_layer(ws).socket().set_option(asio::ip::tcp::no_delay(true));
        ws.set_option(websocket::stream_base::timeout{std::chrono::seconds(10), std::chrono::seconds(10), true});
        ws.binary(true);
        ws.read_message_max(1 << 20);
        co_await ws.async_handshake(a.host + ":" + a.port, "/ws", asio::use_awaitable);
        state = State::Open;
        asio::co_spawn(io, write(ws), [](std::exception_ptr) {}); // when writing fails, so does reading
        beast::flat_buffer in;
        for (;;) {
            co_await ws.async_read(in, asio::use_awaitable);
            const auto d = in.cdata();
            (*on_message)({static_cast<const char*>(d.data()), d.size()});
            in.consume(in.size());
        }
    }

    asio::awaitable<void> run(Address a) {
        asio::ip::tcp::resolver resolver(io);
        const auto found = co_await resolver.async_resolve(a.host, a.port, asio::use_awaitable);
        if (a.secure) {
#ifdef AIRBOMB_TLS
            tls.set_default_verify_paths();
            tls.set_verify_mode(asio::ssl::verify_peer);
            websocket::stream<asio::ssl::stream<beast::tcp_stream>> ws(io, tls);
            ws.next_layer().set_verify_callback(asio::ssl::host_name_verification(a.host));
            if (!SSL_set_tlsext_host_name(ws.next_layer().native_handle(), a.host.c_str())) co_return;
            beast::get_lowest_layer(ws).expires_after(std::chrono::seconds(10));
            co_await beast::get_lowest_layer(ws).async_connect(found, asio::use_awaitable);
            co_await ws.next_layer().async_handshake(asio::ssl::stream_base::client, asio::use_awaitable);
            co_await talk(ws, a);
#endif
        } else {
            websocket::stream<beast::tcp_stream> ws(io);
            beast::get_lowest_layer(ws).expires_after(std::chrono::seconds(10));
            co_await beast::get_lowest_layer(ws).async_connect(found, asio::use_awaitable);
            co_await talk(ws, a);
        }
    }
};

Link::Link() : impl_(std::make_unique<Impl>()) {}
Link::~Link() = default;
bool Link::available() { return true; }
Link::State Link::state() const { return impl_->state; }
void Link::poll() { impl_->io.poll(); }

void Link::open(const Address& a) {
    impl_ = std::make_unique<Impl>(); // ends whatever was going on
    Impl* i = impl_.get();
    i->on_message = &on_message;
    i->state = State::Connecting;
    asio::co_spawn(i->io, i->run(a), [i](std::exception_ptr) { i->state = State::Closed; });
}

void Link::send(std::string m) {
    if (impl_->state != State::Open) return;
    impl_->out.push_back(std::move(m));
    impl_->wake.cancel();
}

void Link::close() { impl_ = std::make_unique<Impl>(); }

} // namespace client

#else
namespace client { // built without Boost: no online play
struct Link::Impl {};
Link::Link() = default;
Link::~Link() = default;
bool Link::available() { return false; }
Link::State Link::state() const { return State::Closed; }
void Link::poll() {}
void Link::open(const Address&) {}
void Link::send(std::string) {}
void Link::close() {}
}
#endif
