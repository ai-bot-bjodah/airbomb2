// SPDX-License-Identifier: MIT
// One port for everything: the web build, a health check, and game connections at /ws.
#include "hub.hpp"
#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <sstream>

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;
namespace fs = std::filesystem;
using tcp = asio::ip::tcp;

namespace {

const char* content_type(const fs::path& p) {
    const auto e = p.extension();
    return e == ".html" ? "text/html; charset=utf-8" : e == ".js" ? "text/javascript" : e == ".wasm" ? "application/wasm"
         : e == ".css" ? "text/css" : e == ".png" ? "image/png" : nullptr;
}

using Response = http::response<http::string_body>;

Response answer(const http::request<http::string_body>& req, const fs::path& root, const server::Hub& hub) {
    Response res{http::status::ok, req.version()};
    res.set("X-Content-Type-Options", "nosniff");
    res.set(http::field::cache_control, "no-cache");
    res.keep_alive(req.keep_alive());
    auto fail = [&](http::status s) {
        res.result(s);
        res.set(http::field::content_type, "text/plain");
        res.body() = std::string(http::obsolete_reason(s)) + "\n";
    };
    if (req.method() != http::verb::get && req.method() != http::verb::head) {
        fail(http::status::method_not_allowed);
    } else {
        std::string path(req.target().substr(0, req.target().find('?')));
        if (path == "/health") {
            res.set(http::field::content_type, "text/plain");
            const auto l = hub.load();
            res.body() = "ok\nplayers " + std::to_string(l.peers) + "\nrooms " + std::to_string(l.rooms) + "\nmatches " + std::to_string(l.matches) + "\n";
        } else {
            if (path == "/") path = "/index.html";
            // Flat directory, known types only: a second slash, a leading dot or an escape never matches.
            const bool plain = path.size() > 1 && path[1] != '.' && path.find_first_of("/\\%", 1) == std::string::npos;
            const char* type = plain ? content_type(path) : nullptr;
            const fs::path file = root / path.substr(1);
            std::error_code ec;
            std::ifstream in;
            if (type && fs::is_regular_file(file, ec)) in.open(file, std::ios::binary);
            if (in.is_open()) {
                std::ostringstream data;
                data << in.rdbuf();
                res.set(http::field::content_type, type);
                res.body() = std::move(data).str();
            } else {
                fail(http::status::not_found);
            }
        }
    }
    res.prepare_payload();
    if (req.method() == http::verb::head) res.body().clear();
    return res;
}

constexpr size_t kMaxPlayers = 200;

struct Socket {
    websocket::stream<beast::tcp_stream> ws;
    asio::steady_timer wake;
    std::deque<std::string> out;
    size_t waiting = 0;
    bool closing = false;
    explicit Socket(beast::tcp_stream s) : ws(std::move(s)), wake(ws.get_executor()) {}
};

asio::awaitable<void> write(std::shared_ptr<Socket> s) {
    try {
        for (;;) {
            while (!s->out.empty()) {
                const std::string m = std::move(s->out.front());
                s->out.pop_front();
                co_await s->ws.async_write(asio::buffer(m), asio::use_awaitable);
                s->waiting -= m.size();
            }
            if (s->closing) { co_await s->ws.async_close(websocket::close_code::normal, asio::use_awaitable); co_return; }
            s->wake.expires_at(asio::steady_timer::time_point::max());
            co_await s->wake.async_wait(asio::as_tuple(asio::use_awaitable));
        }
    } catch (const boost::system::system_error&) {
        // Gone. The reading side notices too and cleans up.
    }
}

asio::awaitable<void> play(beast::tcp_stream stream, http::request<http::string_body> req, server::Hub& hub) {
    auto s = std::make_shared<Socket>(std::move(stream));
    auto& tcp_layer = beast::get_lowest_layer(s->ws);
    tcp_layer.expires_never(); // the WebSocket has its own timeouts
    tcp_layer.socket().set_option(tcp::no_delay(true));
    tcp_layer.socket().set_option(asio::socket_base::send_buffer_size(64 * 1024)); // old news should not pile up in there
    s->ws.set_option(websocket::stream_base::timeout{std::chrono::seconds(10), std::chrono::seconds(10), true});
    s->ws.read_message_max(1024);
    s->ws.binary(true);
    co_await s->ws.async_accept(req, asio::use_awaitable);
    const int id = hub.connect({[s](std::string m) {
                                    if (s->closing) return;
                                    s->waiting += m.size();
                                    s->out.push_back(std::move(m));
                                    s->wake.cancel();
                                },
                                [s] { return s->waiting; },
                                [s](std::string) { s->closing = true; s->wake.cancel(); }});
    asio::co_spawn(s->ws.get_executor(), write(s), asio::detached);
    try {
        beast::flat_buffer in;
        for (;;) {
            co_await s->ws.async_read(in, asio::use_awaitable);
            const auto d = in.cdata();
            hub.receive(id, {static_cast<const char*>(d.data()), d.size()});
            in.consume(in.size());
        }
    } catch (const boost::system::system_error&) {
    }
    s->closing = true;
    s->wake.cancel();
    hub.disconnect(id);
}

asio::awaitable<void> beat(server::Hub& hub) {
    using clock = std::chrono::steady_clock;
    asio::steady_timer timer(co_await asio::this_coro::executor);
    const auto step = std::chrono::nanoseconds(1000000000 / 60);
    for (auto next = clock::now();;) {
        next += step;
        if (clock::now() - next > std::chrono::milliseconds(250)) next = clock::now(); // was suspended: do not race to catch up
        timer.expires_at(next);
        co_await timer.async_wait(asio::use_awaitable);
        hub.tick();
    }
}

asio::awaitable<void> session(beast::tcp_stream stream, const fs::path& root, server::Hub& hub) {
    beast::flat_buffer buffer;
    try {
        for (;;) {
            http::request_parser<http::string_body> parser;
            parser.header_limit(8 * 1024);
            parser.body_limit(1024);
            stream.expires_after(std::chrono::seconds(30));
            co_await http::async_read(stream, buffer, parser, asio::use_awaitable);
            if (websocket::is_upgrade(parser.get()) && parser.get().target() == "/ws" && hub.load().peers < kMaxPlayers) {
                co_await play(std::move(stream), parser.release(), hub);
                co_return;
            }
            Response res = answer(parser.get(), root, hub);
            const bool keep = res.keep_alive();
            http::response_serializer<http::string_body> out{res};
            stream.expires_after(std::chrono::seconds(60));
            if (parser.get().method() == http::verb::head) co_await http::async_write_header(stream, out, asio::use_awaitable);
            else co_await http::async_write(stream, out, asio::use_awaitable);
            if (!keep) break;
        }
    } catch (const boost::system::system_error&) {
        // The visitor went away, timed out or sent something that is not HTTP.
    }
}

asio::awaitable<void> listen(tcp::acceptor acceptor, const fs::path& root, server::Hub& hub) {
    for (;;) {
        auto [ec, socket] = co_await acceptor.async_accept(asio::as_tuple(asio::use_awaitable));
        if (ec) { // for example out of file handles: wait instead of spinning
            asio::steady_timer pause(acceptor.get_executor(), std::chrono::milliseconds(100));
            co_await pause.async_wait(asio::use_awaitable);
            continue;
        }
        asio::co_spawn(acceptor.get_executor(), session(beast::tcp_stream(std::move(socket)), root, hub), asio::detached);
    }
}

} // namespace

int main(int argc, char** argv) {
    int port = 8080;
    std::string bind = "0.0.0.0";
    fs::path root = "dist/web";
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--port" && i + 1 < argc) port = std::atoi(argv[++i]);
        else if (a == "--bind" && i + 1 < argc) bind = argv[++i];
        else if (a == "--web-root" && i + 1 < argc) root = argv[++i];
        else { std::cerr << "usage: airbomb2-server [--port N] [--bind ADDRESS] [--web-root DIR]\n"; return 1; }
    }
    if (port < 1 || port > 65535) { std::cerr << "port must be between 1 and 65535\n"; return 1; }
    if (!fs::exists(root / "index.html")) std::cerr << "warning: no index.html in " << root << "\n";
    try {
        asio::io_context io;
        server::Hub hub(std::random_device{}()); // after io: it holds sockets, which must go first
        tcp::acceptor acceptor(io, {asio::ip::make_address(bind), static_cast<unsigned short>(port)});
        asio::signal_set stop(io, SIGINT, SIGTERM);
        stop.async_wait([&](auto, auto) { io.stop(); });
        asio::co_spawn(io, listen(std::move(acceptor), root, hub), asio::detached);
        asio::co_spawn(io, beat(hub), [](std::exception_ptr e) { if (e) std::rethrow_exception(e); });
        std::cout << "airbomb2-server on http://" << bind << ":" << port << ", serving " << root << std::endl;
        if (bind == "0.0.0.0") {
            // The address other machines on the network can use. Connecting a UDP socket sends nothing.
            boost::system::error_code ec;
            asio::ip::udp::socket probe(io);
            probe.connect({asio::ip::make_address("192.0.2.1"), 9}, ec);
            const auto own = ec ? asio::ip::udp::endpoint() : probe.local_endpoint(ec);
            if (!ec) std::cout << "others on your network: http://" << own.address().to_string() << ":" << port << std::endl;
        }
        io.run();
    } catch (const std::exception& e) {
        std::cerr << "airbomb2-server: " << e.what() << "\n";
        return 1;
    }
}
