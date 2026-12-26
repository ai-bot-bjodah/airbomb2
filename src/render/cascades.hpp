// SPDX-License-Identifier: MIT
// Holographic Radiance Cascades (Freeman, Sannikov, Margel: arXiv 2505.02041), written as ordinary
// fragment shader passes and extended to a world that wraps around.
//
// Input: a map of the world. rgb: light given off per cell of path length; a: extinction per cell.
// Output [0]: fluence, the light arriving at each cell from all around. [1].xy: which way it mostly
// comes from, weighted by brightness.
//
// Each of four 90 degree quadrants is solved on its own. With x along the quadrant's middle and y
// across it, level n has probes every 2^n cells in x but at every y, and rays to
// v_n(k) = (2^n, 2k - 2^n), k = 0 .. 2^n.
//   T_n(x, y, k): light and transmittance along one such ray. Levels 0-2 are traced through the map,
//                 higher ones are put together from pairs of the level below.
//   R_n(x, y, i): fluence through the cone between rays i and i + 1, from the probe to infinity,
//                 computed from the farthest level down to R_0.
#pragma once
#include "gl.hpp"

namespace render {

class Cascades {
public:
    bool start(std::string& error);
    bool resize(int w, int h); // powers of two
    void run(GLuint map); // the previous result provides the light from beyond the longest rays
    const Target& field() const { return field_; }
    int width() const { return w_; }
    int height() const { return h_; }
    void free();

private:
    struct Axis { // storage shared by the two quadrants along x, or along y
        int along = 0, across = 0, top = 0;
        std::vector<Target> t; // T_0 .. T_top
        Target r[2], r0;       // R_n back and forth; R_0
    };
    void solve(Axis& a, GLuint map, bool vertical);
    void pass();

    Program trace_, merge_, gather_, sum_;
    GLuint empty_ = 0;
    Axis axis_[2];
    Target field_;
    int w_ = 0, h_ = 0;
};

extern const char* const kFullscreenVertex;

} // namespace render
