// SPDX-License-Identifier: MIT
#include "settings.hpp"
#ifdef __EMSCRIPTEN__
#include <cstdlib>
#include <emscripten.h>

// Storage can be blocked, for example in private windows; the game then simply forgets.
EM_JS(char*, stored_settings, (), {
    try { return stringToNewUTF8(localStorage.getItem('airbomb2') || ""); } catch (e) { return stringToNewUTF8(""); }
});
EM_JS(void, store_settings, (const char* text), {
    try { localStorage.setItem('airbomb2', UTF8ToString(text)); } catch (e) {}
});

namespace client {
std::string load_settings() {
    char* p = stored_settings();
    std::string s = p;
    std::free(p);
    return s;
}
void save_settings(const std::string& text) { store_settings(text.c_str()); }
}
#else
#include <SDL.h>
#include <fstream>
#include <sstream>

namespace client {
static std::string path() {
    char* dir = SDL_GetPrefPath("airbomb2", "airbomb2");
    if (!dir) return {};
    std::string p = std::string(dir) + "settings.txt";
    SDL_free(dir);
    return p;
}
std::string load_settings() {
    std::ifstream in(path());
    std::ostringstream s;
    s << in.rdbuf();
    return in ? s.str() : std::string();
}
void save_settings(const std::string& text) {
    const std::string p = path();
    if (!p.empty()) std::ofstream(p) << text;
}
}
#endif
