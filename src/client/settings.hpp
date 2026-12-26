// SPDX-License-Identifier: MIT
// A small text of "key value" lines, kept in the user's settings folder or the browser's storage.
#pragma once
#include <string>

namespace client {
std::string load_settings(); // empty when there are none
void save_settings(const std::string& text);
}
