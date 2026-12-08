#include "launcher_detail.h"
#include "live_resize_win32.h"
#include <rlgl.h>

using launcher::app_detail::c_launcher;
using launcher::ui_detail::initialise_fonts;
using launcher::ui_detail::release_fonts;

int main()
{
    // Require the native workspace, not the legacy launcher script.
    if (!std::filesystem::is_regular_file("CMakeLists.txt") ||
        !std::filesystem::is_directory("r5900") ||
        !std::filesystem::is_directory("tools_r5900"))
    {
        return 1; // Start from the repository root.
    }
    std::filesystem::create_directories("runtime");
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_VSYNC_HINT);
    InitWindow(1440, 900, "Native PS2 Launcher");
    initialise_fonts();
    SetWindowMinSize(launcher::s_ui_metrics::minimum_width, launcher::s_ui_metrics::minimum_height);
    launcher::size_default_window(GetWindowHandle(), GetWindowScaleDPI().x);
    SetExitKey(KEY_NULL);
    {
        c_launcher app;
        launcher::c_live_resize resize(GetWindowHandle(), [](void* context)
        {
            auto& launcher_app = *static_cast<c_launcher*>(context);
            if (GetScreenWidth() > 0 && GetScreenHeight() > 0)
            {
                launcher_app.layout_viewport();
                BeginDrawing();
                launcher_app.frame(false);
                // EndDrawing polls GLFW events. Calling it inside the
                // Win32 modal message loop would recursively pump input.
                rlDrawRenderBatchActive();
                SwapScreenBuffer();
            }
        }, &app);
        if (!resize.ready())
        {
            TraceLog(LOG_WARNING, "Launcher: live resize hook unavailable");
        }
        for (;;)
        {
            if (WindowShouldClose())
            {
                if (!app.active())
                {
                    break;
                }
                app.request_exit();
            }
            const double started = GetTime();
            app.update();
            BeginDrawing();
            app.frame();
            rlDrawRenderBatchActive();
            SwapScreenBuffer();
            // Keep drawing and polling separate. Only this outer event
            // pump may invoke the resize repaint callback.
            resize.set_polling(true);
            PollInputEvents();
            resize.set_polling(false);
            const double remaining = 1.0 / 60.0 - (GetTime() - started);
            if (remaining > 0.0)
            {
                WaitTime(remaining);
            }
        }
    }
    release_fonts();
    mips_raylib_close_window();
    return 0;
}
