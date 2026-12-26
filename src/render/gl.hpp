// SPDX-License-Identifier: MIT
// The common subset of OpenGL 3.3 core (desktop) and WebGL 2 (browser).
#pragma once
#include <string>
#include <unordered_map>
#include <vector>

#ifdef __EMSCRIPTEN__
#include <GLES3/gl3.h>
#else
#include <GL/glcorearb.h>
// clang-format off
#define AIRBOMB_GL(X) \
    X(ACTIVETEXTURE, ActiveTexture) X(ATTACHSHADER, AttachShader) X(BINDBUFFER, BindBuffer) \
    X(BINDFRAMEBUFFER, BindFramebuffer) X(BINDTEXTURE, BindTexture) X(BINDVERTEXARRAY, BindVertexArray) \
    X(BLENDFUNC, BlendFunc) X(BUFFERDATA, BufferData) X(BUFFERSUBDATA, BufferSubData) \
    X(CHECKFRAMEBUFFERSTATUS, CheckFramebufferStatus) X(CLEAR, Clear) X(CLEARCOLOR, ClearColor) \
    X(COMPILESHADER, CompileShader) X(CREATEPROGRAM, CreateProgram) X(CREATESHADER, CreateShader) \
    X(DELETEBUFFERS, DeleteBuffers) X(DELETEFRAMEBUFFERS, DeleteFramebuffers) X(DELETESHADER, DeleteShader) \
    X(DELETETEXTURES, DeleteTextures) X(DISABLE, Disable) X(DRAWARRAYS, DrawArrays) \
    X(DRAWARRAYSINSTANCED, DrawArraysInstanced) X(DRAWBUFFERS, DrawBuffers) X(ENABLE, Enable) \
    X(ENABLEVERTEXATTRIBARRAY, EnableVertexAttribArray) X(FINISH, Finish) \
    X(FRAMEBUFFERTEXTURE2D, FramebufferTexture2D) X(GENBUFFERS, GenBuffers) X(GENERATEMIPMAP, GenerateMipmap) \
    X(GENFRAMEBUFFERS, GenFramebuffers) X(GENTEXTURES, GenTextures) X(GENVERTEXARRAYS, GenVertexArrays) \
    X(GETERROR, GetError) X(GETPROGRAMINFOLOG, GetProgramInfoLog) X(GETPROGRAMIV, GetProgramiv) \
    X(GETSHADERINFOLOG, GetShaderInfoLog) X(GETSHADERIV, GetShaderiv) X(GETSTRING, GetString) \
    X(GETUNIFORMLOCATION, GetUniformLocation) X(LINKPROGRAM, LinkProgram) X(PIXELSTOREI, PixelStorei) \
    X(READPIXELS, ReadPixels) X(SCISSOR, Scissor) X(SHADERSOURCE, ShaderSource) X(TEXIMAGE2D, TexImage2D) \
    X(TEXPARAMETERI, TexParameteri) X(UNIFORM1F, Uniform1f) X(UNIFORM1I, Uniform1i) X(UNIFORM2F, Uniform2f) \
    X(UNIFORM4F, Uniform4f) X(UNIFORM4FV, Uniform4fv) X(USEPROGRAM, UseProgram) \
    X(VERTEXATTRIBDIVISOR, VertexAttribDivisor) X(VERTEXATTRIBPOINTER, VertexAttribPointer) X(VIEWPORT, Viewport)
// clang-format on
#define AIRBOMB_DECLARE(type, name) extern PFNGL##type##PROC gl##name;
AIRBOMB_GL(AIRBOMB_DECLARE)
#undef AIRBOMB_DECLARE
#endif

namespace render {

bool load_gl(std::string& error); // with a context current

class Program {
public:
    bool build(const char* name, const std::string& vertex, const std::string& fragment, std::string& error);
    void use() const { glUseProgram(id_); }
    GLint at(const char* uniform);
    void set(const char* u, float v) { glUniform1f(at(u), v); }
    void set(const char* u, float x, float y) { glUniform2f(at(u), x, y); }
    void set(const char* u, float x, float y, float z, float w) { glUniform4f(at(u), x, y, z, w); }
    void texture(const char* u, int unit, GLuint tex) {
        glActiveTexture(GLenum(GL_TEXTURE0 + unit));
        glBindTexture(GL_TEXTURE_2D, tex);
        glUniform1i(at(u), unit);
    }

private:
    GLuint id_ = 0;
    std::unordered_map<std::string, GLint> where_;
};

struct Texture {
    GLuint id = 0;
    int w = 0, h = 0;
    // pixels may be null. `mips` builds a full chain and filters between levels.
    void make(int w, int h, GLenum internal, GLenum format, GLenum type, const void* pixels, bool repeat, bool mips);
    void free();
};

// Something to draw into: one framebuffer with up to three equally large textures.
struct Target {
    GLuint fbo = 0;
    std::vector<Texture> tex;
    int w = 0, h = 0;
    bool make(int w, int h, std::vector<GLenum> formats, bool repeat); // GL_RGBA8 or GL_RGBA16F
    void bind() const;
    void free();
};

// A vertex buffer made of floats, refilled every frame. `sizes` lists the attribute widths.
class Stream {
public:
    void make(std::vector<int> sizes, bool instanced);
    void draw(const std::vector<float>& data); // instanced: one four-cornered strip per record, else triangles
private:
    GLuint vao_ = 0, vbo_ = 0;
    int stride_ = 0;
    size_t capacity_ = 0;
    bool instanced_ = false;
};

} // namespace render
