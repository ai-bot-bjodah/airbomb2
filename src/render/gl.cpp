// SPDX-License-Identifier: MIT
#include "gl.hpp"
#include <SDL.h>

#ifndef __EMSCRIPTEN__
#define AIRBOMB_DEFINE(type, name) PFNGL##type##PROC gl##name = nullptr;
AIRBOMB_GL(AIRBOMB_DEFINE)
#endif

namespace render {

bool load_gl([[maybe_unused]] std::string& error) {
#ifndef __EMSCRIPTEN__
#define AIRBOMB_LOAD(type, name)                                                     \
    gl##name = reinterpret_cast<PFNGL##type##PROC>(SDL_GL_GetProcAddress("gl" #name)); \
    if (!gl##name) { error = "the graphics driver lacks gl" #name; return false; }
    AIRBOMB_GL(AIRBOMB_LOAD)
#endif
    return true;
}

static GLuint compile(GLenum kind, const std::string& source, std::string& error) {
#ifdef __EMSCRIPTEN__
    const std::string full = "#version 300 es\nprecision highp float;\nprecision highp int;\nprecision highp sampler2D;\n" + source;
#else
    const std::string full = "#version 330 core\n" + source;
#endif
    const char* text = full.c_str();
    GLuint s = glCreateShader(kind);
    glShaderSource(s, 1, &text, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048] = {};
        glGetShaderInfoLog(s, sizeof log - 1, nullptr, log);
        error += log;
    }
    return s;
}

bool Program::build(const char* name, const std::string& vertex, const std::string& fragment, std::string& error) {
    std::string log;
    GLuint v = compile(GL_VERTEX_SHADER, vertex, log), f = compile(GL_FRAGMENT_SHADER, fragment, log);
    id_ = glCreateProgram();
    glAttachShader(id_, v);
    glAttachShader(id_, f);
    glLinkProgram(id_);
    glDeleteShader(v);
    glDeleteShader(f);
    GLint ok = 0;
    glGetProgramiv(id_, GL_LINK_STATUS, &ok);
    if (ok) return true;
    char text[2048] = {};
    glGetProgramInfoLog(id_, sizeof text - 1, nullptr, text);
    error = std::string("shader ") + name + ": " + log + text;
    return false;
}

GLint Program::at(const char* uniform) {
    auto [it, fresh] = where_.try_emplace(uniform, -1);
    if (fresh) it->second = glGetUniformLocation(id_, uniform);
    return it->second;
}

void Texture::make(int width, int height, GLenum internal, GLenum format, GLenum type, const void* pixels, bool repeat, bool mips) {
    if (!id) glGenTextures(1, &id);
    w = width;
    h = height;
    glBindTexture(GL_TEXTURE_2D, id);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GLint(internal), w, h, 0, format, type, pixels);
    const GLint edge = repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, edge);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, edge);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mips ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    if (mips) glGenerateMipmap(GL_TEXTURE_2D);
}

void Texture::free() {
    if (id) glDeleteTextures(1, &id);
    id = 0;
}

bool Target::make(int width, int height, std::vector<GLenum> formats, bool repeat) {
    free();
    w = width;
    h = height;
    tex.resize(formats.size());
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    std::vector<GLenum> slots;
    for (size_t i = 0; i < formats.size(); ++i) {
        tex[i].make(w, h, formats[i], GL_RGBA, formats[i] == GL_RGBA16F ? GL_HALF_FLOAT : GL_UNSIGNED_BYTE, nullptr, repeat, false);
        slots.push_back(GLenum(GL_COLOR_ATTACHMENT0 + i));
        glFramebufferTexture2D(GL_FRAMEBUFFER, slots.back(), GL_TEXTURE_2D, tex[i].id, 0);
    }
    glDrawBuffers(GLsizei(slots.size()), slots.data());
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}

void Target::bind() const {
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glViewport(0, 0, w, h);
}

void Target::free() {
    for (Texture& t : tex) t.free();
    tex.clear();
    if (fbo) glDeleteFramebuffers(1, &fbo);
    fbo = 0;
}

void Stream::make(std::vector<int> sizes, bool instanced) {
    instanced_ = instanced;
    for (int s : sizes) stride_ += s;
    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &vbo_);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    size_t offset = 0;
    for (GLuint i = 0; i < sizes.size(); ++i) {
        glEnableVertexAttribArray(i);
        glVertexAttribPointer(i, sizes[i], GL_FLOAT, GL_FALSE, stride_ * int(sizeof(float)), reinterpret_cast<const void*>(offset * sizeof(float)));
        if (instanced) glVertexAttribDivisor(i, 1);
        offset += size_t(sizes[i]);
    }
}

void Stream::draw(const std::vector<float>& data) {
    if (data.empty()) return;
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    if (data.size() > capacity_) capacity_ = data.size() * 3 / 2;
    // A fresh allocation each time, so the driver never waits for the previous frame.
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(capacity_ * sizeof(float)), nullptr, GL_STREAM_DRAW);
    glBufferSubData(GL_ARRAY_BUFFER, 0, GLsizeiptr(data.size() * sizeof(float)), data.data());
    const GLsizei n = GLsizei(data.size() / size_t(stride_));
    if (instanced_) glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, n);
    else glDrawArrays(GL_TRIANGLES, 0, n);
}

} // namespace render
