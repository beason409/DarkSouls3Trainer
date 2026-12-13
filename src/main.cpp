#include "window.hpp"
#include "app.hpp"

#include <shellapi.h>

#include <cstdio>
#include <cwchar>

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    int count = 0;
    wchar_t** args = CommandLineToArgvW(GetCommandLineW(), &count);
    const bool probe = args && count == 2 && std::wcscmp(args[1], L"--probe") == 0;
    if (args) LocalFree(args);

    ds3::App app(instance);
    if (!probe) {
        // Arm once per window. Reconnecting must respect a player's manual opt-out.
        app.set_mods_enabled(true);
        return ds3::run_window(instance, show, app);
    }

    const HANDLE std_out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (std_out == nullptr || std_out == INVALID_HANDLE_VALUE) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            FILE* output = nullptr;
            freopen_s(&output, "CONOUT$", "w", stdout);
        }
    }
    app.poll();
    return app.run_probe();
}
