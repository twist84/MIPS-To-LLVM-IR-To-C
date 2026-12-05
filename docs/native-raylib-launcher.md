# Native raylib launcher — migration stage 1

The optional C++23 launcher is a separate executable. The existing Tk launcher remains the default and is not removed. No new GUI library or dependency pin is introduced. When explicitly enabled, the existing raylib configuration enables basic shapes, TrueType support and the built-in fallback font. It loads Segoe UI for controls and Consolas for logs from the local Windows Fonts directory (Arial and the raylib default are fallbacks). No font files are distributed.

From the workspace root in a Windows developer command prompt, reconfigure the existing WebGPU/raylib build:

```bat
cmake -S . -B build -DMIPS_BUILD_RAYLIB_LAUNCHER=ON -DEE_ENABLE_WEBGPU=ON -DEE_ENABLE_RAYLIB_WINDOW=ON
cmake --build build --config Release --target ps2_launcher ps2_launcher_protocol_test
ctest --test-dir build -C Release -R ps2_launcher_protocol --output-on-failure
build\launcher\ps2_launcher.exe
```

Multi-config generators place the executable under `build\launcher\Release\`. Run from the repository root. The normal Python, LLVM and native runtime prerequisites still apply.

Stage 1 provides editable disc/PNACH/runner/ORC/memory-card paths, a scrollable one-row-per-group catalogue with a responsive description column, resolution scale, Scale2x, aspect, automatic/off deinterlacing, unpatched full replay, and single-group authenticated Hybrid JIT launch. The existing Python patch catalogue and supervisors still own all authentication, projection, selection, staging and runtime admission. The frontend never parses PNACH itself. Child output goes to separate per-launcher-process logs under `runtime/raylib-launcher/<pid>/`, and the Windows job object owns the process tree. Game presentation remains in a separate window for this stage. Close the game normally before exiting; Force stop terminates the process tree.

The build check uses the existing GPU CI opt-in. The native protocol test checks malformed/truncated catalogues, duplicate names and Windows argument quoting. The transport test checks the catalogue wire format.

Remaining migration: full settings persistence/migration, path picker and text editing polish, multiple compatible groups and live group controls, embedded WebGPU child window and fullscreen transitions, all diagnostic/performance controls, all launch/direct-command modes, progress reporting, and Windows visual validation. Do not remove the existing launcher until parity is demonstrated.
