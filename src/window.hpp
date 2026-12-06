#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace ds3 {

class App;

int run_window(HINSTANCE instance, int show, App& app);

} // namespace ds3
