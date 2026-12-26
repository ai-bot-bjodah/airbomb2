// SPDX-License-Identifier: MIT
// Compares the radiance cascades with a brute-force tracer, looks for seams, and times them.
//   light_check [--pictures DIR]     exit code 77: no graphics here
#include "render/cascades.hpp"
#include "sim/math.hpp"
#include <SDL.h>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <functional>

using namespace render;
using sim::Vec2;

namespace {

struct Cell { float r = 0, g = 0, b = 0, a = 0; };
struct Map { int w, h; std::vector<Cell> c; };

// Every cell casts rays evenly in all directions and marches them until almost nothing gets through.
constexpr const char* kReference = R"(
uniform sampler2D map; uniform vec2 cells; uniform int first, count, total; uniform float reach;
out vec4 o;
void main() {
    vec3 sum = vec3(0.0);
    for (int i = 0; i < count; ++i) {
        float a = (float(first + i) + 0.5) / float(total) * 6.283185307;
        vec2 d = vec2(cos(a), sin(a));
        float through = 1.0;
        for (float s = 0.25; s < reach && through > 1e-4; s += 0.5) {
            vec4 m = textureLod(map, (gl_FragCoord.xy + d * s) / cells, 0.0);
            float depth = m.a * 0.5, t = exp(-depth);
            sum += through * m.rgb * 0.5 * (depth > 1e-3 ? (1.0 - t) / depth : 1.0 - 0.5 * depth);
            through *= t;
        }
    }
    o = vec4(sum * 6.283185307 / float(total), 1.0);
})";

Map paint(int w, int h, float dust, const std::function<void(Vec2, Cell&)>& f) {
    Map m{w, h, std::vector<Cell>(size_t(w * h))};
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            Cell sum;
            for (int s = 0; s < 16; ++s) { // supersampled, as the game's own map is
                Cell c{0, 0, 0, dust};
                f({float(x) + (float(s % 4) + 0.5f) / 4, float(y) + (float(s / 4) + 0.5f) / 4}, c);
                sum.r += c.r / 16; sum.g += c.g / 16; sum.b += c.b / 16; sum.a += c.a / 16;
            }
            m.c[size_t(y * w + x)] = sum;
        }
    return m;
}
Map shifted(const Map& m, int dx, int dy) {
    Map o = m;
    for (int y = 0; y < m.h; ++y)
        for (int x = 0; x < m.w; ++x) o.c[size_t(((y + dy) % m.h) * m.w + (x + dx) % m.w)] = m.c[size_t(y * m.w + x)];
    return o;
}
float disc(Vec2 p, Vec2 c, float r, const Map&) { return sim::len(p - c) < r ? 1.0f : 0.0f; }

std::vector<Cell> read(const Target& t, int slot = 0) {
    std::vector<Cell> c(size_t(t.w * t.h));
    GLuint f = 0;
    glGenFramebuffers(1, &f);
    glBindFramebuffer(GL_FRAMEBUFFER, f);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.tex[size_t(slot)].id, 0);
    glReadPixels(0, 0, t.w, t.h, GL_RGBA, GL_FLOAT, c.data());
    glDeleteFramebuffers(1, &f);
    return c;
}

float bright(const Cell& c) { return 0.3f * c.r + 0.5f * c.g + 0.2f * c.b; }

void picture(const std::string& file, const std::vector<std::vector<Cell>>& rows, int w, int h, float gain) {
    FILE* f = std::fopen(file.c_str(), "wb");
    if (!f) return;
    std::fprintf(f, "P6\n%d %d\n255\n", w, h * int(rows.size()));
    for (auto& r : rows)
        for (int y = h - 1; y >= 0; --y)
            for (int x = 0; x < w; ++x) {
                const Cell& c = r[size_t(y * w + x)];
                for (float v : {c.r, c.g, c.b}) std::fputc(int(255 * std::pow(std::clamp(v * gain / (1 + v * gain), 0.0f, 1.0f), 1 / 2.2f)), f);
            }
    std::fclose(f);
}

} // namespace

int main(int argc, char** argv) {
    const char* dir = argc > 2 && !std::strcmp(argv[1], "--pictures") ? argv[2] : nullptr;
    if (SDL_Init(SDL_INIT_VIDEO) < 0) { std::printf("no video: %s\n", SDL_GetError()); return 77; }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_Window* win = SDL_CreateWindow("", 0, 0, 64, 64, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    if (!win || !SDL_GL_CreateContext(win)) { std::printf("no OpenGL 3.3: %s\n", SDL_GetError()); return 77; }
    std::string error;
    Cascades light;
    Program reference;
    if (!load_gl(error) || !light.start(error) || !reference.build("reference", kFullscreenVertex, kReference, error)) { std::printf("%s\n", error.c_str()); return 1; }
    std::printf("%s\n", reinterpret_cast<const char*>(glGetString(GL_RENDERER)));

    int failed = 0;
    auto check = [&](bool ok, const char* what) { if (!ok) { ++failed; std::printf("    FAILED: %s\n", what); } };
    Texture tex;
    auto solve = [&](const Map& m) {
        tex.make(m.w, m.h, GL_RGBA16F, GL_RGBA, GL_FLOAT, m.c.data(), true, false);
        if (!light.resize(m.w, m.h)) { std::printf("cannot allocate\n"); std::exit(1); }
        for (int i = 0; i < 12; ++i) light.run(tex.id); // the far light settles over a few frames
        return read(light.field());
    };
    auto trace = [&](const Map& m) {
        tex.make(m.w, m.h, GL_RGBA16F, GL_RGBA, GL_FLOAT, m.c.data(), true, false);
        Target t;
        t.make(m.w, m.h, {GL_RGBA32F}, false);
        t.bind();
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        reference.use();
        reference.texture("map", 0, tex.id);
        reference.set("cells", float(m.w), float(m.h));
        reference.set("reach", float(m.w) * 6);
        constexpr int total = 1024, batch = 16;
        glUniform1i(reference.at("total"), total);
        glUniform1i(reference.at("count"), batch);
        for (int i = 0; i < total; i += batch) {
            glUniform1i(reference.at("first"), i);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            glFinish(); // short pieces, so the driver does not think it hangs
        }
        glDisable(GL_BLEND);
        auto r = read(t);
        t.free();
        return r;
    };

    const int w = 256, h = 128;
    sim::Rng rng(5);
    struct Blob { Vec2 at; float r; Cell c; };
    std::vector<Blob> crowd;
    for (int i = 0; i < 26; ++i) {
        Blob b{{rng.range(0, float(w)), rng.range(0, float(h))}, rng.range(5, 11), {}};
        b.c = i % 3 ? Cell{0, 0, 0, 0.5f} : Cell{rng.uniform() * 0.2f, rng.uniform() * 0.2f, rng.uniform() * 0.2f, 0.02f};
        crowd.push_back(b);
    }
    // The game's dust absorbs at least 0.015 per cell at this size (kMapFragment). The strict limits hold
    // there. A quarter of that is a stress test: light then goes round the arena many times, while the
    // solver follows it for one to two turns and assumes average brightness beyond.
    for (const float dust : {0.015f, 0.004f}) {
    const bool strict = dust > 0.01f;
    std::printf(strict ? "dust as in the game\n" : "four times thinner dust\n");
    const Map scenes[] = {
        paint(w, h, dust, [&](Vec2 p, Cell& c) { // the paper's figure 8: one light, one occluder
            if (disc(p, {60, 64}, 6, {})) c = {0.4f, 0.4f, 0.4f, 0.1f};
            if (disc(p, {120, 64}, 8, {})) c = {0, 0, 0, 2};
        }),
        paint(w, h, dust, [&](Vec2 p, Cell& c) { // figure 9: a pinhole
            if (disc(p, {40, 60}, 14, {})) c = {0.25f, 0.18f, 0.1f, 0.1f};
            if (std::abs(p.x - 110) < 4 && std::abs(p.y - 64) > 6) c = {0, 0, 0, 2};
        }),
        paint(w, h, dust, [&](Vec2 p, Cell& c) { // many small things
            for (auto& b : crowd) if (disc(p, b.at, b.r, {})) c = b.c;
        }),
        paint(w, h, dust, [&](Vec2 p, Cell& c) { // fog, and light that must cross the wrapped edge
            c.a = 0.01f + 0.03f * (1 + std::sin(p.x * sim::kTau * 3 / float(w)) * std::cos(p.y * sim::kTau * 2 / float(h)));
            if (disc(p, {8, 20}, 7, {})) c = {0.4f, 0.3f, 0.2f, 0.05f};
            if (disc(p, {236, 30}, 7, {})) c = {0, 0, 0, 1};
        }),
    };
    const char* names[] = {"occluder", "pinhole", "crowd", "fog across the edge"};
    for (int i = 0; i < 4; ++i) {
        const auto got = solve(scenes[i]), want = trace(scenes[i]);
        double err = 0, mean = 0;
        std::vector<double> local; // error relative to the light in that very place
        std::vector<Cell> diff(got.size());
        for (size_t k = 0; k < got.size(); ++k) {
            const float d = bright(got[k]) - bright(want[k]);
            err += double(d) * d;
            mean += bright(want[k]);
            local.push_back(std::abs(d));
            diff[k] = {std::max(d, 0.0f) * 5, 0, std::max(-d, 0.0f) * 5, 1};
        }
        mean /= double(got.size());
        const double rmse = std::sqrt(err / double(got.size())) / mean;
        for (size_t k = 0; k < local.size(); ++k) local[k] /= bright(want[k]) + 0.1 * mean;
        std::sort(local.begin(), local.end());
        const double typical = local[local.size() / 2], most = local[local.size() * 95 / 100];
        double bias = 0;
        for (auto& c : got) bias += bright(c);
        bias = bias / double(got.size()) / mean - 1;
        std::printf("  %-22s local error: median %.1f%%, 95%% of cells below %.1f%%; rms %.1f%% of mean light; total light %+.1f%%\n",
                    names[i], 100 * typical, 100 * most, 100 * rmse, 100 * bias);
        check(typical < (strict ? 0.03 : 0.05) && most < 0.10, "close to the reference");
        check(std::abs(bias) < (strict ? 0.02 : 0.04), "no light gained or lost");
        if (dir && strict) picture(std::string(dir) + "/light" + std::to_string(i) + ".ppm", {want, got, diff}, w, h, float(0.7 / mean));

        // Moving everything must move the light and change nothing else, wherever the edges fall.
        double worst = 0, largest = 0;
        for (auto [dx, dy] : {std::pair{128, 64}, {64, 32}, {31, 77}, {200, 5}}) {
            const auto moved = solve(shifted(scenes[i], dx, dy));
            double e = 0;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const double d = double(bright(moved[size_t(((y + dy) % h) * w + (x + dx) % w)])) - double(bright(got[size_t(y * w + x)]));
                    e += d * d;
                    largest = std::max(largest, std::abs(d) / mean);
                }
            worst = std::max(worst, std::sqrt(e / double(w * h)) / mean);
        }
        std::printf("  %-22s after moving: %.2f%% rms, largest single change %.1f%%\n", "", 100 * worst, 100 * largest);
        check(worst < (strict ? 0.03 : 0.05), "no seam");
    }
    }

    // A lamp of the smallest size the game uses, creeping along by fractions of a cell. Its light on
    // things around it should glide, not flicker.
    {
        std::vector<std::vector<float>> at(4);
        const Vec2 spot[4] = {{40, 20}, {-55, 30}, {15, -45}, {70, -10}};
        const int steps = 40;
        for (int k = 0; k < steps; ++k) {
            const Vec2 c{100 + 0.13f * float(k), 64 + 0.07f * float(k)};
            Map m = paint(w, h, 0.02f, [&](Vec2 p, Cell& o) { const float x = 1 - sim::len2(p - c) / (4.5f * 4.5f); if (x > 0) o.r = o.g = o.b = x * x; });
            const auto f = solve(m);
            for (size_t i = 0; i < 4; ++i) at[i].push_back(bright(f[size_t(int(64 + spot[i].y) * w + int(100 + spot[i].x))]));
        }
        double jump = 0;
        for (auto& v : at)
            for (size_t k = 1; k + 1 < v.size(); ++k) jump = std::max(jump, std::abs(double(v[k + 1]) - 2.0 * v[k] + v[k - 1]) / v[k]); // departure from gliding
        std::printf("  small moving lamp      unevenness per step at most %.1f%%\n", 100 * jump);
        check(jump < 0.06, "small lights do not flicker");
    }

    for (int size : {256, 512, 1024}) {
        const Map m = paint(size, size / 2, 0.002f, [&](Vec2 p, Cell& c) { if (disc(p, {60, 64}, 12, {})) c = {1, 1, 1, 0.1f}; });
        solve(m);
        glFinish();
        double best = 1e9;
        for (int k = 0; k < 12; ++k) {
            auto t0 = std::chrono::steady_clock::now();
            light.run(tex.id);
            glFinish();
            best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
        }
        std::printf("  %4d x %-4d %6.2f ms\n", size, size / 2, best);
    }
    check(glGetError() == GL_NO_ERROR, "no OpenGL errors");
    std::printf(failed ? "%d checks FAILED\n" : "all passed\n", failed);
    return failed != 0;
}
