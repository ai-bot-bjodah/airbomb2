// SPDX-License-Identifier: MIT
#include "cascades.hpp"

namespace render {

const char* const kFullscreenVertex = R"(
out vec2 uv;
void main() {
    uv = vec2(gl_VertexID == 1 ? 2.0 : 0.0, gl_VertexID == 2 ? 2.0 : 0.0);
    gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
})";

namespace {

// Storage: all probes of one direction lie side by side, x = k * probes + probe, so that every index
// is a shift or a mask. Opposite quadrants have the same layout and are solved together, one in each
// output; the second is the first seen in a mirror.

// Levels 0 to 2: march through the map. The rays are at most 4 * sqrt(2) cells long.
constexpr const char* kTrace = R"(
uniform sampler2D map; uniform int level, bits; uniform vec2 cells; uniform vec4 frame; // bits: log2 of the probes in a row
layout(location=0) out vec4 o0; layout(location=1) out vec4 o1;
vec4 march(vec2 from, vec2 ray, vec4 f, vec2 base) {
    int steps = 2 << level;
    float s = length(ray) / float(steps);
    vec3 light = vec3(0.0); float through = 1.0;
    for (int i = 0; i < steps; ++i) {
        vec2 q = from + ray * ((float(i) + 0.5) / float(steps));
        vec4 m = textureLod(map, (base + f.xy * q.x + f.zw * q.y) / cells, 0.0);
        float depth = m.a * s, t = exp(-depth);
        light += through * m.rgb * s * (depth > 1e-3 ? (1.0 - t) / depth : 1.0 - 0.5 * depth);
        through *= t;
    }
    return vec4(light, through);
}
void main() {
    ivec2 at = ivec2(gl_FragCoord.xy);
    int probe = at.x & ((1 << bits) - 1), k = at.x >> bits;
    vec2 from = vec2(float(probe << level), float(at.y)) + 0.5, ray = vec2(float(1 << level), float(2 * k - (1 << level)));
    o0 = march(from, ray, frame, vec2(0.0));
    o1 = march(from, ray, vec4(-frame.xy, frame.zw), frame.xy * cells);
})";

// T_n from T_(n-1): a ray is its near half followed by its far half. Odd rays fall between two
// directions of the level below, so the two ways around are averaged.
constexpr const char* kMerge = R"(
uniform sampler2D prev0, prev1; uniform int level, bits, below, rows; // below: bits of the level below
layout(location=0) out vec4 o0; layout(location=1) out vec4 o1;
vec4 join(vec4 a, vec4 b) { return vec4(a.rgb + a.a * b.rgb, a.a * b.a); }
void main() {
    ivec2 at = ivec2(gl_FragCoord.xy);
    int k = at.x >> bits, p = (at.x & ((1 << bits) - 1)) << 1, span = 1 << (level - 1), y = at.y;
    int a = k >> 1, b = (k + 1) >> 1, wrap = (1 << below) - 1;
    int p0 = p & wrap, p1 = (p + 1) & wrap;
    ivec2 n0 = ivec2((a << below) + p0, y), f0 = ivec2((b << below) + p1, (y + 2 * a - span) & rows);
    o0 = join(texelFetch(prev0, n0, 0), texelFetch(prev0, f0, 0));
    o1 = join(texelFetch(prev1, n0, 0), texelFetch(prev1, f0, 0));
    if (a != b) {
        ivec2 n1 = ivec2((b << below) + p0, y), f1 = ivec2((a << below) + p1, (y + 2 * b - span) & rows);
        o0 = 0.5 * (o0 + join(texelFetch(prev0, n1, 0), texelFetch(prev0, f1, 0)));
        o1 = 0.5 * (o1 + join(texelFetch(prev1, n1, 0), texelFetch(prev1, f1, 0)));
    }
})";

// R_n from R_(n+1). Every cone is split in two; each half continues into a cone of the next level.
constexpr const char* kGather = R"(
uniform sampler2D near0, near1, long0, long1, far0, far1, all; // T_n, T_(n+1), R_(n+1) of both quadrants
uniform int level, bits, above, rows, last;                   // above: bits of the next level
layout(location=0) out vec4 o0; layout(location=1) out vec4 o1;
void main() {
    ivec2 at = ivec2(gl_FragCoord.xy);
    int n = 1 << level, m = 2 * n, p = at.x & ((1 << bits) - 1), i = at.x >> bits, y = at.y, wrap = (1 << above) - 1;
    bool odd = (p & 1) == 1;
    // Beyond the longest rays the world is assumed to be as bright as it is on average.
    vec3 rest = last == 1 ? textureLod(all, vec2(0.5), 16.0).rgb / 6.283185307 : vec3(0.0);
    vec3 s0 = vec3(0.0), s1 = vec3(0.0);
    for (int side = 0; side < 2; ++side) {
        int k = i + side, j = 2 * i + side;
        // Angle of cone j on the next level: difference of two arc tangents, written as one.
        float a = float(2 * j - m) / float(m), step_ = 2.0 / float(m), arc = step_ / (1.0 + a * (a + step_));
        arc = level < 3 ? atan(arc) : arc - arc * arc * arc / 3.0;
        ivec2 c = ivec2((j << above) + ((((p + 1) >> 1)) & wrap), (y + 2 * k - n) & rows);
        vec4 t0, t1;
        if (odd) {          // no probe of the next level here: walk to it
            ivec2 t = ivec2((k << bits) + p, y);
            t0 = texelFetch(near0, t, 0); t1 = texelFetch(near1, t, 0);
        } else {            // average of starting here and starting one step out
            ivec2 t = ivec2(((2 * k) << above) + (p >> 1), y);
            t0 = texelFetch(long0, t, 0); t1 = texelFetch(long1, t, 0);
            c = ivec2((j << above) + (((p >> 1) + 1) & wrap), (y + 4 * k - m) & rows);
        }
        vec3 b0 = rest * arc, b1 = b0;
        if (last == 0) { b0 = texelFetch(far0, c, 0).rgb; b1 = texelFetch(far1, c, 0).rgb; }
        vec3 l0 = arc * t0.rgb + t0.a * b0, l1 = arc * t1.rgb + t1.a * b1;
        if (!odd) {
            vec3 h0 = rest * arc, h1 = h0;
            if (last == 0) { ivec2 here = ivec2((j << above) + (p >> 1), y); h0 = texelFetch(far0, here, 0).rgb; h1 = texelFetch(far1, here, 0).rgb; }
            l0 = 0.5 * (l0 + h0); l1 = 0.5 * (l1 + h1);
        }
        s0 += l0; s1 += l1;
    }
    o0 = vec4(s0, 1.0); o1 = vec4(s1, 1.0);
})";

// All four quadrants, with the small cross blur that hides the method's checkerboard pattern.
constexpr const char* kSum = R"(
uniform sampler2D map, east, west, north, south; uniform int w, h;
layout(location=0) out vec4 o0; layout(location=1) out vec4 o1;
vec3 total; vec2 from;
// R_0 is read one step ahead of the cell, or the quadrants would count its diagonals twice. The way
// there, half in this cell and half in the next, still glows and dims. (The paper leaves it out, which
// makes lights too dark inside and solid things too bright at the rim.)
vec3 step_on(vec4 here, ivec2 next, vec3 r) {
    vec4 m = 0.5 * (here + texelFetch(map, ivec2(next.x & (w - 1), next.y & (h - 1)), 0));
    float s = 1.1222, depth = m.a * s, t = exp(-depth); // mean length of a step over the quadrant's directions
    return 1.5707963 * m.rgb * s * (depth > 1e-3 ? (1.0 - t) / depth : 1.0 - 0.5 * depth) + t * r;
}
void add(ivec2 c, float weight) {
    c = ivec2(c.x & (w - 1), c.y & (h - 1));
    vec4 here = texelFetch(map, c, 0);
    vec3 e = step_on(here, c + ivec2(1, 0), texelFetch(east, ivec2((c.x + 1) & (w - 1), c.y), 0).rgb);
    vec3 b = step_on(here, c - ivec2(1, 0), texelFetch(west, ivec2((w - c.x) & (w - 1), c.y), 0).rgb);
    vec3 n = step_on(here, c + ivec2(0, 1), texelFetch(north, ivec2((c.y + 1) & (h - 1), c.x), 0).rgb);
    vec3 s = step_on(here, c - ivec2(0, 1), texelFetch(south, ivec2((h - c.y) & (h - 1), c.x), 0).rgb);
    const vec3 luma = vec3(0.3, 0.5, 0.2);
    total += weight * (e + b + n + s);
    from += weight * vec2(dot(e - b, luma), dot(n - s, luma));
}
void main() {
    ivec2 c = ivec2(gl_FragCoord.xy);
    total = vec3(0.0); from = vec2(0.0);
    float mine = texelFetch(map, c, 0).a, sum = 4.0;
    add(c, 4.0);
    for (int i = 0; i < 4; ++i) {
        ivec2 d = c + (i == 0 ? ivec2(1, 0) : i == 1 ? ivec2(-1, 0) : i == 2 ? ivec2(0, 1) : ivec2(0, -1));
        float other = texelFetch(map, ivec2(d.x & (w - 1), d.y & (h - 1)), 0).a;
        if (abs(other - mine) > 0.15) continue; // do not smear light across the edge of something solid
        add(d, 1.0);
        sum += 1.0;
    }
    o0 = vec4(total / sum, 1.0);
    o1 = vec4(from / sum, 0.0, 1.0);
})";

int log2_of(int v) {
    int n = 0;
    while ((1 << n) < v) ++n;
    return n;
}

} // namespace

bool Cascades::start(std::string& error) {
    glGenVertexArrays(1, &empty_);
    return trace_.build("trace", kFullscreenVertex, kTrace, error) && merge_.build("merge", kFullscreenVertex, kMerge, error) &&
           gather_.build("gather", kFullscreenVertex, kGather, error) && sum_.build("sum", kFullscreenVertex, kSum, error);
}

void Cascades::free() {
    for (Axis& a : axis_) {
        for (Target& t : a.t) t.free();
        a.t.clear();
        for (Target& r : a.r) r.free();
        a.r0.free();
    }
    field_.free();
    w_ = h_ = 0;
}

bool Cascades::resize(int w, int h) {
    if (w == w_ && h == h_) return true;
    free();
    w_ = w;
    h_ = h;
    bool ok = true;
    for (int i = 0; i < 2; ++i) {
        Axis& a = axis_[i];
        a.along = i ? h : w;
        a.across = i ? w : h;
        // The paper stops at rays as long as the world, beyond which it assumes darkness. Here the
        // world repeats. Stopping there would let a probe just before the last column see almost
        // nothing and one just after it a whole turn, which shows as a seam. One level more, and
        // every probe sees at least one full turn. The short axis goes round twice to reach as far.
        a.top = log2_of(std::max(w, h)) + 1;
        a.t.resize(size_t(a.top + 1));
        for (int n = 0; n <= a.top; ++n)
            ok = ok && a.t[size_t(n)].make(std::max(a.along >> n, 1) * ((1 << n) + 1), a.across, {GL_RGBA16F, GL_RGBA16F}, false);
        for (Target& r : a.r) ok = ok && r.make(std::max(a.along, 1 << (a.top - 1)), a.across, {GL_RGBA16F, GL_RGBA16F}, false);
        ok = ok && a.r0.make(a.along, a.across, {GL_RGBA16F, GL_RGBA16F}, false);
    }
    ok = ok && field_.make(w, h, {GL_RGBA16F, GL_RGBA16F}, true);
    if (ok) { // the first frame reads it before anything was written
        field_.bind();
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT);
        glBindTexture(GL_TEXTURE_2D, field_.tex[0].id); // its smallest level is the average over the world
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_NEAREST);
        glGenerateMipmap(GL_TEXTURE_2D);
    }
    return ok;
}

void Cascades::pass() { glDrawArrays(GL_TRIANGLES, 0, 3); }

void Cascades::solve(Axis& a, GLuint map, bool vertical) {
    auto bits = [&](int n) { return log2_of(std::max(a.along >> n, 1)); };
    trace_.use();
    trace_.texture("map", 0, map);
    trace_.set("cells", float(w_), float(h_));
    if (vertical) trace_.set("frame", 0, 1, 1, 0); // directions of "along" and "across" in the map
    else trace_.set("frame", 1, 0, 0, 1);
    for (int n = 0; n < 3; ++n) {
        a.t[size_t(n)].bind();
        glUniform1i(trace_.at("level"), n);
        glUniform1i(trace_.at("bits"), bits(n));
        pass();
    }
    merge_.use();
    glUniform1i(merge_.at("rows"), a.across - 1);
    for (int n = 3; n <= a.top; ++n) {
        a.t[size_t(n)].bind();
        merge_.texture("prev0", 0, a.t[size_t(n - 1)].tex[0].id);
        merge_.texture("prev1", 1, a.t[size_t(n - 1)].tex[1].id);
        glUniform1i(merge_.at("level"), n);
        glUniform1i(merge_.at("bits"), bits(n));
        glUniform1i(merge_.at("below"), bits(n - 1));
        pass();
    }
    gather_.use();
    gather_.texture("all", 6, field_.tex[0].id);
    glUniform1i(gather_.at("rows"), a.across - 1);
    for (int n = a.top - 1; n >= 0; --n) {
        (n ? a.r[n & 1] : a.r0).bind();
        const bool last = n == a.top - 1; // then there is no R_(n+1), and its slot may be the target itself
        for (int q = 0; q < 2; ++q) {
            gather_.texture(q ? "near1" : "near0", q, a.t[size_t(n)].tex[size_t(q)].id);
            gather_.texture(q ? "long1" : "long0", 2 + q, a.t[size_t(n + 1)].tex[size_t(q)].id);
            gather_.texture(q ? "far1" : "far0", 4 + q, last ? 0 : a.r[(n + 1) & 1].tex[size_t(q)].id);
        }
        glUniform1i(gather_.at("level"), n);
        glUniform1i(gather_.at("bits"), bits(n));
        glUniform1i(gather_.at("above"), bits(n + 1));
        glUniform1i(gather_.at("last"), last);
        pass();
    }
}

void Cascades::run(GLuint map) {
    glDisable(GL_BLEND);
    glBindVertexArray(empty_);
    solve(axis_[0], map, false);
    solve(axis_[1], map, true);
    field_.bind();
    sum_.use();
    sum_.texture("map", 0, map);
    sum_.texture("east", 1, axis_[0].r0.tex[0].id);
    sum_.texture("west", 2, axis_[0].r0.tex[1].id);
    sum_.texture("north", 3, axis_[1].r0.tex[0].id);
    sum_.texture("south", 4, axis_[1].r0.tex[1].id);
    glUniform1i(sum_.at("w"), w_);
    glUniform1i(sum_.at("h"), h_);
    pass();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, field_.tex[0].id);
    glGenerateMipmap(GL_TEXTURE_2D);
}

} // namespace render
