// SPDX-License-Identifier: MIT
#pragma once

namespace render::shader {

// Shared by everything placed in the arena: 1600 x 800 units around the origin.
#define ARENA "const vec2 kArena = vec2(1600.0, 800.0);\nvec2 torus(vec2 d) { return d - kArena * floor(d / kArena + 0.5); }\n"

// --- material buffers: [0] colour + opacity, [1] slope xy, gloss + opacity, [2] light given off + opacity,
//     all premultiplied by opacity, so one blend mode serves the three.

constexpr const char* kSpriteVertex = "layout(location=0) in vec4 place;  // centre, axis\n" // axis is the unit x direction
R"(layout(location=1) in vec4 box;    // lo, hi in sprite space
layout(location=2) in vec4 cell;   // texture area
layout(location=3) in vec4 paint;
layout(location=4) in vec4 state;  // damage, ember heat, glow, seed
layout(location=5) in float lean;  // sine of the roll angle
out vec2 uv; out vec2 local; flat out vec2 axis; flat out float tilt; flat out vec4 tint; flat out vec4 wear;
void main() {
    vec2 k = vec2(gl_VertexID & 1, gl_VertexID >> 1);
    local = mix(box.xy, box.zw, k);
    uv = mix(cell.xy, cell.zw, k);
    axis = place.zw; tint = paint; wear = state; tilt = lean;
    vec2 p = place.xy + local.x * axis + local.y * vec2(-axis.y, axis.x);
    gl_Position = vec4(p / vec2(800.0, 400.0), 0.0, 1.0);
})";

constexpr const char* kSpriteFragment = R"(
in vec2 uv; in vec2 local; flat in vec2 axis; flat in float tilt; flat in vec4 tint; flat in vec4 wear;
uniform sampler2D colour, relief, noise;
layout(location=0) out vec4 o0; layout(location=1) out vec4 o1; layout(location=2) out vec4 o2;
void main() {
    vec4 c = texture(colour, uv), r = texture(relief, uv);
    float a = c.a * tint.a;
    if (a < 0.004) discard;
    vec3 base = c.rgb * mix(vec3(1.0), tint.rgb, r.b);
    vec4 n = texture(noise, local * 0.021 + wear.w);
    float grime = texture(noise, local * 0.05 + wear.w * 1.7).b;
    base *= 0.82 + 0.3 * grime;
    // Scorching eats in from the noisiest spots; its rim still glows while hot.
    float level = wear.x * 1.25 - 0.12, spot = n.b * 0.65 + n.a * 0.35;
    float burnt = smoothstep(spot - 0.10, spot + 0.10, level);
    float rim = burnt * (1.0 - burnt) * 4.0;
    base *= mix(1.0, 0.13, burnt);
    vec2 curve = clamp(local / vec2(26.0, 15.0), -1.0, 1.0) * 0.55; // the whole hull is slightly domed
    vec2 slope = (r.rg * 2.0 - 1.0) * 1.35 + curve + vec2(0.0, tilt * 1.1) + (n.rg * 2.0 - 1.0) * (0.10 + 0.5 * burnt);
    float steep = length(slope);
    if (steep > 0.95) slope *= 0.95 / steep;
    slope = slope.x * axis + slope.y * vec2(-axis.y, axis.x);
    vec3 glow = r.a * wear.z * tint.rgb * (1.0 - 0.8 * burnt) + vec3(1.0, 0.32, 0.06) * (rim * (0.25 + 2.2 * wear.y) * wear.x + burnt * wear.y * (0.25 + 1.6 * n.a * n.a));
    float gloss = mix(0.75, 0.4, r.b) * (1.0 - burnt);
    o0 = vec4(base * a, a);
    o1 = vec4((slope * 0.5 + 0.5) * a, gloss * a, a);
    o2 = vec4(glow * a, a);
})";

constexpr const char* kRockVertex = R"(
layout(location=0) in vec4 spot;   // position, slope in rock space
layout(location=1) in vec4 grain;  // position in the texture, rotation
layout(location=2) in vec4 look;   // kind (0 comet, 1 meteor), tone, damage, opacity
layout(location=3) in float seam;  // 1 on cracks
out vec2 slope; out vec2 at; out vec2 turn; out vec4 what; out float crack;
void main() {
    slope = spot.zw; at = grain.xy; turn = grain.zw; what = look; crack = seam;
    gl_Position = vec4(spot.xy / vec2(800.0, 400.0), 0.0, 1.0);
})";

constexpr const char* kRockFragment = R"(
in vec2 slope; in vec2 at; in vec2 turn; in vec4 what; in float crack;
uniform sampler2D noise, bumps;
layout(location=0) out vec4 o0; layout(location=1) out vec4 o1; layout(location=2) out vec4 o2;
void main() {
    float a = what.w;
    vec4 big = texture(noise, at * 0.0065), fine = texture(noise, at * 0.027 + 0.37);
    vec4 bump = texture(bumps, at / 110.0) * 2.0 - 1.0;
    vec2 s = slope + mix(bump.ba, bump.rg, what.x) * 0.80 + (fine.rg * 2.0 - 1.0) * 0.16;
    vec3 ice = mix(vec3(0.16, 0.27, 0.40), vec3(0.52, 0.74, 0.92), smoothstep(0.25, 0.75, big.b * 0.6 + fine.b * 0.4));
    ice = mix(ice, vec3(0.20, 0.19, 0.20), smoothstep(0.62, 0.86, big.a) * 0.75);    // dusty patches
    vec3 stone = mix(vec3(0.17, 0.12, 0.10), vec3(0.50, 0.37, 0.28), big.b * 0.5 + fine.b * 0.5);
    stone = mix(stone, vec3(0.62, 0.40, 0.22), smoothstep(0.70, 0.95, fine.a) * 0.5); // rusty veins
    vec3 base = mix(ice, stone, what.x) * (1.0 + 0.16 * what.y) * (0.62 + 0.62 * big.b);
    float gloss = mix(0.85 * big.b, 0.12, what.x);
    vec3 glow = mix(vec3(0.02, 0.05, 0.08), vec3(0.0), what.x) * big.b;
    if (crack > 0.5) {
        float hurt = min(what.z, 0.6);
        if (what.z < 1.0) hurt = what.z;
        base *= 0.14;
        gloss = 0.0;
        // Ice lets light through its cracks. Rock stays dark, but for a dull ember just before it gives.
        glow += mix(vec3(0.15, 0.55, 1.0) * hurt * hurt * 1.1, vec3(0.50, 0.09, 0.02) * smoothstep(0.80, 1.0, hurt) * 0.12, what.x);
    }
    if (what.z > 1.0) { // heated until it glows, hollows last
        float hot = clamp((what.z - 1.0) * 1.5 - 0.5 * big.a, 0.0, 1.0);
        glow += mix(vec3(0.9, 0.12, 0.02), vec3(1.7, 0.85, 0.28), hot * (0.4 + fine.b)) * hot * 1.6;
        base *= 1.0 - 0.6 * hot;
    }
    float l = length(s);
    if (l > 0.95) s *= 0.95 / l;
    s = vec2(turn.x * s.x - turn.y * s.y, turn.y * s.x + turn.x * s.y);
    o0 = vec4(base * a, a);
    o1 = vec4((s * 0.5 + 0.5) * a, gloss * a, a);
    o2 = vec4(glow * a, a);
})";

// Stars and the black hole. Drawn into the material buffers, so they also cover what is behind them.
constexpr const char* kBodyVertex = R"(
layout(location=0) in vec4 place;  // centre, radius, kind (1 black hole, else a star; 0, -1 tell stars apart)
out vec2 p; flat out float radius; flat out float kind;
void main() {
    vec2 k = vec2(gl_VertexID & 1, gl_VertexID >> 1) * 2.0 - 1.0;
    radius = place.z; kind = place.w;
    float reach = kind > 0.5 ? 4.2 : 1.45;
    p = k * reach;
    gl_Position = vec4((place.xy + p * radius) / vec2(800.0, 400.0), 0.0, 1.0);
})";

constexpr const char* kBodyFragment = R"(
in vec2 p; flat in float radius; flat in float kind;
uniform sampler2D noise; uniform float time;
layout(location=0) out vec4 o0; layout(location=1) out vec4 o1; layout(location=2) out vec4 o2;
void main() {
    float d = length(p), edge = fwidth(d);
    vec3 glow; float a;
    if (kind > 8.0) { // just the horizon and the rim of light around it
        if (d > 1.12) discard;
        float inside = 1.0 - smoothstep(1.0 - edge, 1.0 + edge, d), rim = exp(-pow((d - 1.06) / 0.045, 2.0));
        a = max(inside, rim * 0.6);
        o0 = vec4(0.0, 0.0, 0.0, a); o1 = vec4(vec2(0.5) * a, 0.955 * a, a); o2 = vec4(vec3(1.0, 0.80, 0.58) * rim * (1.0 - inside) * 1.4, a);
        return;
    }
    if (kind < 0.5) {
        a = 1.0 - smoothstep(1.0 - edge, 1.0 + edge, d);
        float z = sqrt(max(0.0, 1.0 - d * d));
        vec2 q = p / (0.62 + 0.62 * z) * 0.17 + kind * vec2(0.37, 0.61);          // as if wrapped around a ball
        // Currents: two samples of the pattern drift along a swirling flow and take turns, so it
        // streams on for ever without being torn apart.
        vec2 bend = texture(noise, q * 0.55 + time * vec2(0.0021, -0.0016)).rg * 2.0 - 1.0;
        vec2 eddy = texture(noise, q * 1.4 - time * vec2(0.0030, 0.0024)).rg * 2.0 - 1.0;
        vec2 flow = vec2(-bend.y, bend.x) * 0.075 + vec2(-eddy.y, eddy.x) * 0.030 + vec2(0.012, 0.0) * (1.0 - p.y * p.y);
        float f1 = fract(time * 0.16), f2 = fract(time * 0.16 + 0.5), turn = abs(f1 * 2.0 - 1.0);
        vec4 a1 = texture(noise, q * 1.25 - flow * f1), a2 = texture(noise, q * 1.25 + 0.43 - flow * f2);
        vec4 b1 = texture(noise, q * 3.1 - flow * f1 * 2.4), b2 = texture(noise, q * 3.1 + 0.71 - flow * f2 * 2.4);
        float cells = mix(a1.a, a2.a, turn), grain = mix(b1.a, b2.a, turn), body = mix(a1.b, a2.b, turn);
        // Large, slow swells decide where hot matter rises and where cool spots open.
        float swell = texture(noise, q * 0.42 + time * vec2(-0.0100, 0.0078)).b * 0.6 + texture(noise, q * 0.9 + time * vec2(0.0125, 0.0110)).b * 0.4;
        float rising = smoothstep(0.50, 0.72, swell), sunken = 1.0 - smoothstep(0.26, 0.42, swell);
        float heat = 0.16 + 0.55 * cells * cells + 0.25 * grain * cells + 0.22 * body + 0.50 * rising * (0.4 + 0.8 * cells) - 0.42 * sunken;
        heat = clamp(heat * mix(0.62, 1.0, z), 0.03, 1.35);
        glow = mix(vec3(0.32, 0.025, 0.004), vec3(1.0, 0.27, 0.035), smoothstep(0.05, 0.50, heat));
        glow = mix(glow, vec3(1.05, 0.55, 0.16), smoothstep(0.42, 0.88, heat));
        glow = mix(glow, vec3(1.75, 1.25, 0.68), smoothstep(0.85, 1.30, heat));
        // Flares lick over the rim where the surface below is stirred up.
        float around = atan(p.y, p.x) / 6.2831853, above = max(d - 1.0, 0.0);
        float tongue = texture(noise, vec2(around * 5.0 + time * 0.010 + above * 0.4, above * 0.9 - time * 0.085) + kind * 0.3).b * 0.62
                     + texture(noise, vec2(around * 11.0 - time * 0.016, above * 1.9 - time * 0.13)).a * 0.38;
        float vigour = texture(noise, vec2(around * 2.0 + kind * 0.21, time * 0.016)).b;
        float height = 0.05 + 0.38 * smoothstep(0.42, 0.80, vigour);
        float flare = smoothstep(0.44, 0.80, tongue + 0.10 * (1.0 - above / height)) * smoothstep(height, 0.0, above) * step(1.0, d);
        glow = mix(vec3(1.0, 0.24, 0.04) * flare * flare * 1.5, glow, a);
        a = max(a, flare * 0.35 * (1.0 - a));
        o0 = vec4(0.0, 0.0, 0.0, a); o1 = vec4(vec2(0.5) * a, a, a);
        o2 = vec4(d < 1.0 ? glow * a : glow, a);
        return;
    } else {
        float hole = 1.0 - smoothstep(1.0 - edge, 1.0 + edge, d);
        float swirl = atan(p.y, p.x) / 6.2831853, r = clamp((d - 1.12) / 2.7, 0.0, 1.0);
        // The gas turns faster further in; two phases are blended so the shear never winds up.
        float f1 = fract(time * 0.12), f2 = fract(time * 0.12 + 0.5), rate = 1.6 / (0.3 + d);
        float s1 = texture(noise, vec2(d * 0.42, swirl * 2.0 - f1 * rate)).b * texture(noise, vec2(d * 1.1 + 0.3, swirl * 3.0 - f1 * rate * 1.5)).a;
        float s2 = texture(noise, vec2(d * 0.42 + 0.5, swirl * 2.0 - f2 * rate)).b * texture(noise, vec2(d * 1.1 + 0.8, swirl * 3.0 - f2 * rate * 1.5)).a;
        float streak = mix(s1, s2, abs(f1 * 2.0 - 1.0));
        float disc = smoothstep(1.12, 1.35, d) * pow(1.0 - r, 2.2);
        float beam = 1.0 + 0.55 * p.y / max(d, 0.01); // the side turning towards us is brighter
        glow = mix(vec3(1.0, 0.30, 0.10), vec3(1.0, 0.80, 0.62), pow(1.0 - r, 3.0)) * disc * streak * 1.9 * beam;
        float ring = exp(-pow((d - 1.06) / 0.045, 2.0));
        glow += vec3(1.0, 0.80, 0.58) * ring * 1.5;
        a = max(hole, clamp(disc * streak * 2.2, 0.0, 0.85));
        glow *= 1.0 + (kind - 1.0) * vec3(0.55, 0.75, 1.05); // flares up, and bluer, after swallowing something
        glow *= 1.0 - hole * (1.0 - ring);
        o0 = vec4(0.0, 0.0, 0.0, a); o1 = vec4(vec2(0.5) * a, 0.955, a); o2 = vec4(glow, a);
        return;
    }
    o0 = vec4(0.0, 0.0, 0.0, a); o1 = vec4(vec2(0.5) * a, a, a); o2 = vec4(glow * a, a);
})";

// --- the world as the light solver sees it: rgb light given off, a extinction, per cell

// Solid things, from the material buffers. They also throw back light that reached them last frame.
constexpr const char* kMapFragment = R"(
in vec2 uv;
uniform sampler2D m0, m2, m1, nebula, field;
uniform vec2 step_;       // a quarter of a cell
uniform float cell;       // arena units per cell
uniform float walls;      // 1: the outermost cells are opaque, so no light goes round the edge
out vec4 o;
void main() {
    vec4 body = vec4(0.0); vec3 glow = vec3(0.0);
    for (int i = 0; i < 16; ++i) {
        vec2 q = uv + step_ * (vec2(float(i & 3), float(i >> 2)) - 1.5);
        vec4 e = texture(m2, q);
        body += texture(m0, q);
        // Stars and the black hole are marked by a gloss nothing else has. They light the arena;
        // other glowing parts are too small for the grid and add their light as soft lamps.
        float mark = texture(m1, q).b;
        glow += e.rgb * (mark > 0.98 ? vec3(6.8, 10.5, 25.0) : mark > 0.93 ? vec3(4.0, 3.4, 5.0) : vec3(0.12)); // stars shine whiter than they look;
    }
    body /= 16.0; glow /= 16.0;
    float dust = cell * (0.0024 + 0.0030 * texture(nebula, uv).a);
    float solid = cell * 0.16;
    vec3 arriving = texture(field, uv).rgb / 6.2831853;
    o = vec4(solid * (glow + body.rgb * arriving) + dust * arriving * 0.25, body.a * solid + dust);
    vec2 rim = min(uv, 1.0 - uv) * vec2(1600.0, 800.0);
    if (walls > 0.5 && min(rim.x, rim.y) < cell) o = vec4(3.0 * (arriving * 0.35 + vec3(0.02, 0.05, 0.11)), 3.0);
})";

// Light for the faces of solid things. Inside them the solver's light dies away within a few cells, as
// it should, but we look at their upper side, which is lit by what shines around them. So the light
// outside is kept, weighted by how empty each cell is; its mip levels then spread it inwards.
constexpr const char* kSurroundFragment = R"(
in vec2 uv; uniform sampler2D field, source, map; uniform float cell;
layout(location=0) out vec4 o0; layout(location=1) out vec4 o1;
void main() {
    float open = 1.0 - smoothstep(0.012, 0.055, texture(map, uv).a / cell);
    o0 = vec4(texture(field, uv).rgb * open, open);
    o1 = vec4(texture(source, uv).xy * open, 0.0, open);
})";

// Lamps: smooth blobs, never smaller than the solver can follow without flicker. Smoke: shade only.
constexpr const char* kBlobVertex = R"(
layout(location=0) in vec4 place; // centre, radius, extinction
layout(location=1) in vec4 power; // light given off per cell in the middle
out vec2 p; flat out vec4 give;
void main() {
    p = vec2(gl_VertexID & 1, gl_VertexID >> 1) * 2.0 - 1.0;
    give = vec4(power.rgb, place.w);
    gl_Position = vec4((place.xy + p * place.z) / vec2(800.0, 400.0), 0.0, 1.0);
})";

constexpr const char* kBlobFragment = R"(
in vec2 p; flat in vec4 give; out vec4 o;
void main() { float d = max(1.0 - dot(p, p), 0.0); o = give * d * d; }
)";

// --- background: dim nebula in rgb, density of lit dust in a. Painted once per round; tiles.
constexpr const char* kNebulaFragment = R"(
in vec2 uv;
uniform float seed; uniform vec4 tint_a, tint_b;
out vec4 o;
float hash(vec2 p) { p = fract(p * vec2(0.1031, 0.1030) + seed * 0.0137); p += dot(p, p.yx + 33.33); return fract((p.x + p.y) * p.x); }
float value(vec2 p, vec2 period) {
    vec2 i = floor(p), f = fract(p); f = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    vec2 a = mod(i, period), b = mod(i + 1.0, period);
    return mix(mix(hash(a), hash(vec2(b.x, a.y)), f.x), mix(hash(vec2(a.x, b.y)), hash(b), f.x), f.y);
}
float cloud(vec2 p, vec2 period) {
    float s = 0.0, k = 0.5;
    for (int i = 0; i < 6; ++i) { s += k * value(p, period); p *= 2.0; period *= 2.0; k *= 0.5; }
    return s;
}
void main() {
    vec2 p = uv * vec2(8.0, 4.0), t = vec2(8.0, 4.0);
    vec2 bend = vec2(cloud(p + 3.1, t), cloud(p.yx * vec2(1.0) + 7.7, t.yx)) * 1.6;
    float a = cloud(p + bend, t), b = cloud(p + bend.yx + 1.3, t), veil = cloud(p * 2.0 + bend * 2.0, t * 2.0);
    float gas = smoothstep(0.42, 0.80, a), other = smoothstep(0.45, 0.85, b);
    vec3 c = vec3(0.0018, 0.0026, 0.006) + tint_a.rgb * gas * gas * 0.026 + tint_b.rgb * other * other * 0.022;
    c *= 0.55 + 0.9 * veil;
    o = vec4(c, 0.10 + 0.9 * smoothstep(0.30, 0.75, a * 0.6 + veil * 0.4));
})";

// --- putting the arena together, in linear high dynamic range
constexpr const char* kComposeFragment = ARENA R"(
in vec2 uv;
uniform sampler2D m0, m1, m2, light, nebula, around, around_from;
uniform vec4 hole; // position, radius; radius 0 when there is none
uniform float time, texel, walls;
out vec4 o;
float hash(vec2 p) { p = fract(p * vec2(0.1031, 0.1030)); p += dot(p, p.yx + 33.33); return fract((p.x + p.y) * p.x); }
vec3 stars(vec2 p) {
    vec3 sum = vec3(0.0);
    for (int k = 0; k < 2; ++k) {
        float size = k == 0 ? 50.0 : 20.0;
        vec2 cells = kArena / size, id = mod(floor(p / size), cells), f = fract(p / size);
        vec2 seat = 0.15 + 0.7 * vec2(hash(id + 7.0 * float(k)), hash(id + 31.0));
        float rare = hash(id + 57.0 + float(k)), twinkle = 0.8 + 0.2 * sin(time * (1.0 + 2.0 * rare) + 40.0 * rare);
        float d = length(f - seat) * size, w = max(0.55, texel * 0.75);
        float b = (k == 0 ? 0.9 : 0.16) * pow(rare, k == 0 ? 7.0 : 4.0) * twinkle * (0.3 / (w * w));
        sum += b * exp(-d * d / (w * w)) * mix(vec3(1.0, 0.78, 0.6), vec3(0.65, 0.8, 1.0), hash(id + 91.0));
    }
    return sum;
}
void main() {
    vec2 p = (uv - 0.5) * kArena, q = p;
    if (hole.z > 0.0) { // light from behind is bent around the hole
        vec2 d = torus(p - hole.xy);
        float r = max(length(d), hole.z);
        float fade = 1.0 - smoothstep(4.0, 9.0, r / hole.z);
        q = p - d * (hole.z * hole.z * 2.6 / (r * r)) * fade;
    }
    vec4 a = texture(m0, uv), b = texture(m1, uv), e = texture(m2, uv);
    vec3 glow = texture(light, uv).rgb;
    vec4 sky = texture(nebula, q / kArena + 0.5);
    vec3 back = sky.rgb + stars(q) + (0.25 + sky.a) * glow * 0.040;
    vec3 lit = vec3(0.0);
    if (a.a > 0.004) {
        vec2 slope = b.xy / a.a * 2.0 - 1.0;
        float gloss = b.z > 0.93 ? 0.0 : b.z / a.a; // see kMapFragment: marks stars
        vec3 n = vec3(slope, sqrt(max(0.05, 1.0 - dot(slope, slope))));
        // Nearest open surroundings first; wider ones only fill in what is still missing.
        vec4 reach = vec4(0.0); vec4 way = vec4(0.0);
        for (int i = 0; i < 6; ++i) {
            float level = float(i) * 0.9, left = 1.0 - reach.a;
            reach += textureLod(around, uv, level) * left;
            way += textureLod(around_from, uv, level) * left;
        }
        vec3 near = reach.rgb / max(reach.a, 1e-3); vec2 from = way.xy / max(reach.a, 1e-3);
        vec3 fall = near / (1.0 + 0.22 * max(near.r, max(near.g, near.b))); // strong light must not bleach colours
        float bright = max(dot(near, vec3(0.3, 0.5, 0.2)), 1e-4);
        vec2 dir = from / bright; float lean = length(dir), sided = smoothstep(0.02, 0.40, lean);
        vec3 l = normalize(vec3(dir / max(lean, 1e-3) * min(1.0, lean * 4.0), 0.34)); // low over the horizon: long shades
        float facing = mix(0.50 + 0.35 * n.z, 1.75 * pow(max(dot(n, l), 0.0), 1.1) + 0.03, sided);
        float shine = pow(max(dot(n, normalize(l + vec3(0.0, 0.0, 1.0))), 0.0), 8.0 + 70.0 * gloss) * gloss * (0.4 + sided);
        // Faint, constant starlight from the upper left keeps everything readable in the dark.
        vec3 amb = vec3(0.17, 0.21, 0.30) * (0.30 + 0.8 * max(dot(n, vec3(-0.42, 0.52, 0.74)), 0.0));
        float amb_shine = pow(max(dot(n, vec3(-0.22, 0.28, 0.93)), 0.0), 30.0) * gloss * 0.10;
        lit = a.rgb * (fall * facing + amb) + a.a * (fall * shine * 0.55 + amb_shine * vec3(0.8, 0.9, 1.0));
    }
    o = vec4(back * (1.0 - a.a) + lit + e.rgb, 1.0);
    if (walls > 0.5) { // a thin glowing barrier, brighter where light falls on it
        float rim = min(800.0 - abs(p.x), 400.0 - abs(p.y));
        vec3 near = texture(light, (p - sign(p) * step(vec2(790.0, 390.0), abs(p)) * 8.0) / kArena + 0.5).rgb;
        o.rgb += vec3(0.10, 0.32, 0.80) * (1.1 * exp(-rim * rim / 5.0) + 0.10 * exp(-rim / 7.0)) + near * 0.10 * exp(-rim * rim / 12.0);
    }
})";

// --- particles: smoke, glow, sparks and shock rings
constexpr const char* kParticleVertex = R"(
layout(location=0) in vec4 place;  // centre, long half axis
layout(location=1) in vec4 shape;  // short half axis, kind, seed, age 0..1
layout(location=2) in vec4 tint;
out vec2 p; out vec2 spot; flat out vec4 info; flat out vec4 col;
void main() {
    p = vec2(gl_VertexID & 1, gl_VertexID >> 1) * 2.0 - 1.0;
    float l = length(place.zw);
    vec2 side = l > 0.0 ? vec2(-place.w, place.z) / l * shape.x : vec2(0.0, shape.x);
    vec2 w = place.xy + p.x * place.zw + p.y * side;
    spot = w / vec2(1600.0, 800.0) + 0.5; info = shape; col = tint;
    gl_Position = vec4(w / vec2(800.0, 400.0), 0.0, 1.0);
})";

constexpr const char* kParticleFragment = R"(
in vec2 p; in vec2 spot; flat in vec4 info; flat in vec4 col;
uniform sampler2D noise, light, solid;
out vec4 o;
void main() {
    float d = dot(p, p);
    if (d > 1.0) discard;
    if (info.y > 3.5) {                     // fog: no edges at all, thins out in streaks along its drift
        float n = texture(noise, vec2(p.x * 0.05, p.y * 0.12) + info.z).b * 0.6 + texture(noise, vec2(p.x * 0.10, p.y * 0.25) + info.z * 3.0).b * 0.4;
        float soft = (1.0 - d) * (1.0 - d), life = smoothstep(0.0, 0.12, info.w) * pow(1.0 - info.w, 1.3);
        float a = col.a * soft * life * mix(0.80, smoothstep(0.24, 0.76, n) * 1.5, min(1.0, 0.15 + info.w));
        a *= 1.0 - 0.8 * texture(solid, spot).a;
        vec3 l = texture(light, spot).rgb;
        o = vec4(col.rgb * (l / (1.0 + 0.35 * max(l.r, max(l.g, l.b))) * 0.9 + vec3(0.07, 0.085, 0.12)) * a, a);
    } else if (info.y < 0.5) {              // smoke: lit, eaten away as it ages
        float n = texture(noise, p * 0.11 + info.z).b * 0.65 + texture(noise, p * 0.3 + info.z * 2.0).b * 0.35;
        float a = col.a * (1.0 - d) * smoothstep(info.w * 0.75, info.w * 0.75 + 0.35, n + 0.12);
        a *= 1.0 - 0.85 * texture(solid, spot).a;  // passes behind ships and rocks, which must stay visible
        vec3 l = texture(light, spot).rgb;
        l = l / (1.0 + 0.45 * max(l.r, max(l.g, l.b))) * 0.8 + vec3(0.13, 0.155, 0.21);
        o = vec4(col.rgb * l * a, a);
    } else if (info.y < 1.5) {              // glow: hot core, wide falloff
        float f = exp(-5.5 * d) * (1.0 - d);
        o = vec4(col.rgb * col.a * (f + 1.6 * exp(-40.0 * d)), 0.0);
    } else if (info.y < 2.5) {              // spark: streak that is hottest in front
        float f = exp(-3.0 * p.y * p.y) * (1.0 - p.y * p.y) * (0.35 + 0.65 * smoothstep(-1.0, 0.8, p.x)) * (1.0 - p.x * p.x);
        o = vec4(col.rgb * col.a * f * 1.8, 0.0);
    } else {                                // ring: shock front
        float r = sqrt(d), f = smoothstep(0.80, 0.94, r) * (1.0 - smoothstep(0.94, 1.0, r));
        o = vec4(col.rgb * col.a * f, 0.0);
    }
})";

// --- bloom and final image
constexpr const char* kDownFragment = R"(
in vec2 uv; uniform sampler2D image; uniform vec2 step_; uniform float knee; out vec4 o;
vec3 take(vec2 d) {
    vec3 c = max(texture(image, uv + d * step_).rgb, 0.0);
    float b = max(c.r, max(c.g, c.b));
    return knee > 0.0 ? c * max(b - knee, 0.0) / (b + 0.35) : c;
}
void main() {
    vec3 c = take(vec2(0.0)) * 0.25;
    c += (take(vec2(-1.0, -1.0)) + take(vec2(1.0, -1.0)) + take(vec2(-1.0, 1.0)) + take(vec2(1.0, 1.0))) * 0.125;
    c += (take(vec2(-2.0, 0.0)) + take(vec2(2.0, 0.0)) + take(vec2(0.0, -2.0)) + take(vec2(0.0, 2.0))) * 0.0625;
    o = vec4(min(c, vec3(60.0)), 1.0);
})";

constexpr const char* kUpFragment = R"(
in vec2 uv; uniform sampler2D image; uniform vec2 step_; uniform float gain; out vec4 o;
void main() {
    vec3 c = texture(image, uv).rgb * 4.0;
    c += 2.0 * (texture(image, uv + vec2(step_.x, 0.0)).rgb + texture(image, uv - vec2(step_.x, 0.0)).rgb + texture(image, uv + vec2(0.0, step_.y)).rgb + texture(image, uv - vec2(0.0, step_.y)).rgb);
    c += texture(image, uv + step_).rgb + texture(image, uv - step_).rgb + texture(image, uv + vec2(step_.x, -step_.y)).rgb + texture(image, uv + vec2(-step_.x, step_.y)).rgb;
    o = vec4(c / 16.0 * gain, 1.0);
})";

constexpr const char* kFinalFragment = R"(
in vec2 uv; uniform sampler2D image, bloom; uniform vec2 jolt; uniform float narrow; out vec4 o;
void main() {
    vec2 at = vec2((uv.x - 0.5) * narrow + 0.5, uv.y) + jolt; // both textures repeat, like the arena
    vec3 c = max(texture(image, at).rgb, 0.0) + texture(bloom, at).rgb * 0.30;
    vec2 v = uv - 0.5;
    c *= 1.0 - 0.35 * dot(v, v);
    c *= 1.15;
    c = clamp((c * (2.51 * c + 0.03)) / (c * (2.43 * c + 0.59) + 0.14), 0.0, 1.0); // filmic curve (Narkowicz)
    c = pow(c, vec3(1.0 / 2.2));
    float grain = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))); // hides banding
    o = vec4(c + (grain - 0.5) / 255.0, 1.0);
})";

// --- interface: shapes, text and ship diagrams, in 1600 x 900 units from the top left
constexpr const char* kShapeVertex = R"(
layout(location=0) in vec4 place;  // centre, half size
layout(location=1) in vec4 cell;   // texture area, or for shapes: axis, unused
layout(location=2) in vec4 tint;
layout(location=3) in vec4 kind;   // 0 box, 1 ring, 2 text, 3 sprite, 4 danger zone; then parameters
out vec2 p; out vec2 uv; flat out vec4 what; flat out vec4 col; flat out vec2 size;
void main() {
    vec2 k = vec2(gl_VertexID & 1, gl_VertexID >> 1);
    vec2 pad = kind.x < 1.5 || kind.x > 3.5 ? vec2(1.5) : vec2(0.0);
    p = (k * 2.0 - 1.0) * (place.zw + pad);
    size = place.zw; what = kind; col = tint;
    vec2 q = p;
    if (kind.x < 0.5 || kind.x > 2.5 && kind.x < 3.5) q = p.x * cell.xy + p.y * vec2(-cell.y, cell.x);
    if (kind.x > 2.5 && kind.x < 3.5) { q = p.x * kind.zw + p.y * vec2(-kind.w, kind.z); q.y = -q.y; }
    uv = mix(cell.xy, cell.zw, k);
    vec2 s = place.xy + q;
    gl_Position = vec4(s.x / 800.0 - 1.0, 1.0 - s.y / 450.0, 0.0, 1.0);
})";

constexpr const char* kShapeFragment = R"(
in vec2 p; in vec2 uv; flat in vec4 what; flat in vec4 col; flat in vec2 size;
uniform sampler2D font, colour, relief; uniform float time;
out vec4 o;
void main() {
    float a = 0.0; vec3 c = col.rgb;
    if (what.x < 0.5) {            // box: corner radius, border width (0 filled)
        vec2 d = abs(p) - size + what.y;
        float s = length(max(d, 0.0)) + min(max(d.x, d.y), 0.0) - what.y, w = max(fwidth(s), 1e-4);
        a = clamp(0.5 - s / w, 0.0, 1.0);
        if (what.z > 0.0) a *= clamp(0.5 + (s + what.z) / w, 0.0, 1.0);
    } else if (what.x < 1.5) {     // ring: width, share drawn clockwise from the top, dashes
        float r = length(p), s = abs(r - size.x + what.y * 0.5) - what.y * 0.5, w = max(fwidth(r), 1e-4);
        a = clamp(0.5 - s / w, 0.0, 1.0);
        float turn = fract(atan(p.x, -p.y) / 6.2831853 + 1.0);
        if (what.z < 1.0) a *= clamp((what.z - turn) * 6.2831853 * r / w + 0.5, 0.0, 1.0);
        if (what.w > 0.0) a *= smoothstep(0.40, 0.50, abs(fract(turn * what.w + time * 0.05) - 0.5) + 0.12);
    } else if (what.x < 2.5) {     // text, with an optional soft shadow for busy backgrounds
        float d = texture(font, uv).a, w = max(fwidth(d), 1e-4);
        a = clamp((d - 0.5) / w + 0.5, 0.0, 1.0);
        float shade = what.y * smoothstep(0.05, 0.5, d) * (1.0 - a);
        o = vec4(c * a, a + shade) * col.a;
        return;
    } else if (what.x < 3.5) {     // ship part as a diagram: outline shape with a little relief
        vec4 t = texture(colour, uv); vec2 n = texture(relief, uv).rg * 2.0 - 1.0;
        a = t.a; c *= 0.72 + 0.35 * t.g + 0.5 * dot(n, vec2(-0.4, 0.6));
    } else {                       // danger zone: how far the fuse has burnt
        float r = length(p) / size.x, w = max(fwidth(r), 1e-4), t = what.y;
        float inside = clamp(0.5 - (r - 1.0) / w, 0.0, 1.0);
        float line = clamp(1.5 - abs(r - 1.0 + w) / w, 0.0, 1.0) * 0.7;
        float closing = 1.0 - t, ring = exp(-pow((r - closing) / 0.012, 2.0)) * 0.75;
        float wake = smoothstep(closing, closing + 0.30, r) * (1.0 - smoothstep(closing + 0.30, 1.3, r)) * 0.10;
        float hatch = smoothstep(0.42, 0.5, abs(fract((p.x + p.y) * 0.045) - 0.5)) * 0.05 * smoothstep(0.55, 1.0, r);
        a = inside * max(max(line, ring), 0.035 + 0.12 * t * r * r + wake + hatch);
    }
    a *= col.a;
    o = vec4(c * a, a);
})";

} // namespace render::shader
