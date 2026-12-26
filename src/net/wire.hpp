// SPDX-License-Identifier: MIT
// Compact binary messages. Reading never runs past the end: a short or bad message turns ok() false
// and yields zeros from then on, so callers check once at the end.
#pragma once
#include "sim/math.hpp"
#include <cstring>
#include <string>
#include <string_view>

namespace net {

class Writer {
public:
    std::string out;
    void u8(unsigned v) { out.push_back(char(uint8_t(v))); }
    void u16(unsigned v) { u8(v & 255); u8(v >> 8 & 255); }
    void u32(uint32_t v) { u16(v & 65535); u16(v >> 16); }
    void var(uint32_t v) { while (v > 127) { u8((v & 127) | 128); v >>= 7; } u8(v); }
    void f32(float v) { uint32_t b; std::memcpy(&b, &v, 4); u32(b); }
    void unit(float v) { u8(unsigned(std::clamp(v, 0.0f, 1.0f) * 255 + 0.5f)); }                       // 0 .. 1
    void sunit(float v) { u8(uint8_t(int8_t(std::lround(std::clamp(v, -1.0f, 1.0f) * 127)))); }       // -1 .. 1
    void fixed(float v, float step) { u16(uint16_t(int16_t(std::lround(std::clamp(v / step, -32767.0f, 32767.0f))))); }
    void pos(sim::Vec2 p) {
        p = sim::wrap(p);
        u16(unsigned((p.x / sim::kArenaW + 0.5f) * 65536) & 65535);
        u16(unsigned((p.y / sim::kArenaH + 0.5f) * 65536) & 65535);
    }
    void vel(sim::Vec2 v) { fixed(v.x, 1 / 16.0f); fixed(v.y, 1 / 16.0f); }
    void angle(float a) { u16(unsigned(int(std::lround(sim::wrap_angle(a) / sim::kTau * 65536))) & 65535); }
    void text(std::string_view s) { s = s.substr(0, 255); u8(unsigned(s.size())); out.append(s); }
};

class Reader {
public:
    explicit Reader(std::string_view in) : in_(in) {}
    bool ok() const { return ok_; }
    bool done() const { return ok_ && at_ == in_.size(); }
    void fail() { ok_ = false; }
    unsigned u8() {
        if (!ok_ || at_ >= in_.size()) { ok_ = false; return 0; }
        return uint8_t(in_[at_++]);
    }
    unsigned u16() { const unsigned a = u8(); return a | u8() << 8; }
    uint32_t u32() { const uint32_t a = u16(); return a | uint32_t(u16()) << 16; }
    uint32_t var() {
        uint32_t v = 0;
        for (int shift = 0; shift < 35; shift += 7) {
            const unsigned b = u8();
            v |= uint32_t(b & 127) << shift;
            if (!(b & 128)) return v;
        }
        ok_ = false;
        return 0;
    }
    int count(int most) { const uint32_t n = var(); if (n > uint32_t(most)) { ok_ = false; return 0; } return int(n); }
    float f32() { // only ordinary numbers
        const uint32_t b = u32();
        float v;
        std::memcpy(&v, &b, 4);
        if (!std::isfinite(v) || std::abs(v) > 1e6f) { ok_ = false; return 0; }
        return v;
    }
    float unit() { return float(u8()) / 255; }
    float sunit() { return std::max(-1.0f, float(int8_t(uint8_t(u8()))) / 127); }
    float fixed(float step) { return float(int16_t(uint16_t(u16()))) * step; }
    sim::Vec2 pos() { const float x = float(u16()), y = float(u16()); return {((x + 0.5f) / 65536 - 0.5f) * sim::kArenaW, ((y + 0.5f) / 65536 - 0.5f) * sim::kArenaH}; }
    sim::Vec2 vel() { const float x = fixed(1 / 16.0f), y = fixed(1 / 16.0f); return {x, y}; }
    float angle() { return sim::wrap_angle(float(u16()) / 65536 * sim::kTau); }
    std::string text(size_t most) {
        const size_t n = u8();
        if (!ok_ || n > most || at_ + n > in_.size()) { ok_ = false; return {}; }
        at_ += n;
        return std::string(in_.substr(at_ - n, n));
    }

private:
    std::string_view in_;
    size_t at_ = 0;
    bool ok_ = true;
};

} // namespace net
