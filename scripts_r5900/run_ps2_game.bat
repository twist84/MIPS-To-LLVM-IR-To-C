@echo off
setlocal EnableExtensions DisableDelayedExpansion
rem Keep Windows CRLF checkout endings for cmd.exe backward GOTO labels.

rem Boot the repo's extracted PS2_GAME disc through the BIOS-free HLE path.
rem BOOT2 in SYSTEM.CNF chooses the executable; no region/ELF is hardcoded.
rem Never switch branches, fetch ROM0, or require an ISO.
cd /d "%~dp0.."
if errorlevel 1 exit /b 1
if /I "%~1"=="--cpp23" goto :cpp23

rem Usage: scripts_r5900\run_ps2_game.bat [--p40^|--p40-listen] [--full^|--quick^|--matched^|--recover-cache] [--cross^|--neutral]
rem --recover-cache reconstructs known IR without a game replay. Optional
rem --accept-new-ir explicitly permits changed lowering IR hashes; this never
rem deletes or overwrites the previous guest cache.
rem --overwrite-ir explicitly replaces shared EE IR using the saved entry
rem inventory, builds only the selected native profile, and continues --full.
rem --replay-after-expand opts out of in-process live cache-miss resume.
rem --live-full-relink disables PR #152's fast overlay DLLs for live misses.
rem PRECOMPILE_ALL=0 disables cold whole-image precompilation.
rem --matched executes a CPU-only neutral/Cross pair with known cached IR,
rem never running guest function discovery or auto-expansion.
rem Full retail diagnostics use the usual local replay settings below.
rem --cross injects eight Cross polls starting at poll 200; --neutral
rem clears any pad injection left in the caller's environment.
rem Without either switch, retain explicitly configured pad variables.
set "REQUESTED_SESSION_MODE="
set "REQUESTED_PAD_PROFILE="
set "ACCEPT_NEW_IR="
set "FULL_NATIVE_BACKUP="
set "OVERWRITE_IR="
set "CACHE_MISS_ARGS="
set "LIVE_RELINK_ARG="
set "P40_PRESET="
rem Parse all options before applying P40 and re-enter after fast-forwarding.
goto :parse_launcher_options

:p40_prepare
if /I "%PS2_GAME_RESOLVE_ONLY%"=="1" goto :p40_apply
if "%PS2_P40_UPDATED%"=="1" goto :p40_apply
git pull --ff-only
if errorlevel 1 exit /b 1
git submodule update --init --recursive
if errorlevel 1 exit /b 1
set "PS2_P40_UPDATED=1"
call "%~f0" %*
exit /b %ERRORLEVEL%

:p40_apply
set "PS2_P40_UPDATED="
if /I "%P40_PRESET%"=="--p40-listen" set "PS2_P40_LISTEN=1"
if not defined REQUESTED_SESSION_MODE set "REQUESTED_SESSION_MODE=full"
if not defined REQUESTED_PAD_PROFILE set "REQUESTED_PAD_PROFILE=neutral"
set "PS2_EE_OPT=5"
set "PS2_SKIP_HEADLESS_EXPANSION=1"
set "PS2_SPEED_PERCENT=0"
rem Opt-in real-time listening; default P40 remains uncapped and device-free.
if "%PS2_P40_LISTEN%"=="1" (
    set "PS2_SPEED_PERCENT=100"
    if not defined PS2_HOST_AUDIO set "PS2_HOST_AUDIO=1"
)
if not defined PS2_HOST_AUDIO set "PS2_HOST_AUDIO=0"

set "MAX_DISPATCHES=40000000"
set "MAX_EXPANSION_DISPATCHES=40000000"
set "MAX_REPLAY_DISPATCHES=40000000"
rem Optional short diagnostic budget; normal P40 remains 40 million.
if defined PS2_P40_MAX_DISPATCHES set "MAX_DISPATCHES=%PS2_P40_MAX_DISPATCHES%"
if defined PS2_P40_MAX_DISPATCHES set "MAX_EXPANSION_DISPATCHES=%PS2_P40_MAX_DISPATCHES%"
if defined PS2_P40_MAX_DISPATCHES set "MAX_REPLAY_DISPATCHES=%PS2_P40_MAX_DISPATCHES%"
set "BOOT_TIMEOUT_SECONDS=600"

rem Lean gameplay defaults; explicit caller overrides retain diagnostics.
rem F6/F7/F8 remain available for on-demand main-thread/GPU/PC profiles.
rem Set collectors to 1 before launching to restore whole-session diagnostics.
if not defined PS2_RUNTIME_PROFILE set "PS2_RUNTIME_PROFILE=0"
if not defined PS2_REPORT_HOTSPOTS set "PS2_REPORT_HOTSPOTS=0"
if not defined PS2_REPORT_BOUNDARY_TIMING set "PS2_REPORT_BOUNDARY_TIMING=0"
if not defined PS2_VU1_NATIVE_OVERLAP_PROFILE set "PS2_VU1_NATIVE_OVERLAP_PROFILE=0"
echo P40 diagnostics: runtime=%PS2_RUNTIME_PROFILE% hotspots=%PS2_REPORT_HOTSPOTS% boundary=%PS2_REPORT_BOUNDARY_TIMING% overlap=%PS2_VU1_NATIVE_OVERLAP_PROFILE%
set "PS2_TRACE_BUFFERED=1"
set "PS2_REPORT_SNAPSHOT_MS=2000"
rem Progress text only; retain exact dispatch counters and periodic snapshots.
set "PS2_REPORT_PROGRESS_EVERY=8192"
set "PS2_DISPATCH_TRACE_EVERY=1024"
rem Host polling gate; every observed guest field advance is still serviced.
set "PS2_WINDOW_PUMP_STRIDE=64"

set "PS2_EE_DIRECT_DISPATCH=1"
set "PS2_VU1_ASYNC=1"
set "PS2_GS_ASYNC=1"
rem Diagnostic controls: preserve the P40 workload while isolating host workers.
if "%PS2_P40_SYNC_VU1%"=="1" set "PS2_VU1_ASYNC=0"
if "%PS2_P40_SYNC_GS%"=="1" set "PS2_GS_ASYNC=0"
rem Retail-validated experimental mode; regular runner defaults remain unchanged.
set "PS2_GS_GPU_VRAM=1"
rem Disable byte-wise image hashing, retain committed event/QWC counters.
set "PS2_GIF_IMAGE_DIGEST=0"

set "PS2_VU1_AOT="
rem Compare already-built native inventories without changing other P40 settings.
if defined PS2_P40_VU1_AOT set "PS2_VU1_AOT=%PS2_P40_VU1_AOT%"
set "PS2_VU1_AOT_CAPTURE="
set "PS2_VU1_AOT_CAPTURE_MISSES="

set "EE_WEBGPU_SNAPSHOT=1"
set "EE_WEBGPU_WINDOW=1"
echo P40 preset: speed=%PS2_SPEED_PERCENT% audio=%PS2_HOST_AUDIO% opt=%PS2_EE_OPT% dispatches=%MAX_DISPATCHES%
goto :validate_launcher_options

:parse_launcher_options
if "%~1"=="" goto :launcher_options_ready
if /I "%~1"=="--p40" goto :parse_p40
if /I "%~1"=="--p40-listen" goto :parse_p40
if /I "%~1"=="--full" (
    set "REQUESTED_SESSION_MODE=full"
    shift /1
    goto :parse_launcher_options
)
if /I "%~1"=="--quick" (
    set "REQUESTED_SESSION_MODE=quick"
    shift /1
    goto :parse_launcher_options
)
if /I "%~1"=="--matched" (
    set "REQUESTED_SESSION_MODE=matched"
    shift /1
    goto :parse_launcher_options
)
if /I "%~1"=="--recover-cache" (
    set "REQUESTED_SESSION_MODE=recover"
    shift /1
    goto :parse_launcher_options
)
if /I "%~1"=="--overwrite-ir" (
    set "OVERWRITE_IR=1"
    shift /1
    goto :parse_launcher_options
)
if /I "%~1"=="--full-native-backup" (
    set "FULL_NATIVE_BACKUP=--full-native-backup"
    shift /1
    goto :parse_launcher_options
)
if /I "%~1"=="--accept-new-ir" (
    set "ACCEPT_NEW_IR=--allow-ir-changes"
    shift /1
    goto :parse_launcher_options
)
if /I "%~1"=="--replay-after-expand" (
    set "CACHE_MISS_ARGS=--replay-after-expand"
    shift /1
    goto :parse_launcher_options
)
if /I "%~1"=="--live-full-relink" (
    set "LIVE_RELINK_ARG=--live-full-relink"
    shift /1
    goto :parse_launcher_options
)
if /I "%~1"=="--cross" (
    set "REQUESTED_PAD_PROFILE=cross"
    shift /1
    goto :parse_launcher_options
)
if /I "%~1"=="--neutral" (
    set "REQUESTED_PAD_PROFILE=neutral"
    shift /1
    goto :parse_launcher_options
)
echo ERROR: Unknown launcher option "%~1".
echo Usage: scripts_r5900\run_ps2_game.bat [--p40 or --p40-listen] [--full or --quick or --matched or --recover-cache] [--cross or --neutral] [--accept-new-ir] [--full-native-backup] [--overwrite-ir] [--replay-after-expand] [--live-full-relink]
exit /b 2

:parse_p40
set "P40_PRESET=%~1"
shift /1
goto :parse_launcher_options

:launcher_options_ready
if defined P40_PRESET goto :p40_prepare

:validate_launcher_options
if defined P40_PRESET if /I not "%REQUESTED_SESSION_MODE%"=="full" (
    echo ERROR: P40 requires full replay.
    exit /b 2
)
rem All optimisation levels use one active generated EE cache.
if not defined PS2_EE_OPT set "PS2_EE_OPT=0"
if not "%PS2_EE_OPT%"=="0" if not "%PS2_EE_OPT%"=="1" if not "%PS2_EE_OPT%"=="2" if not "%PS2_EE_OPT%"=="3" if not "%PS2_EE_OPT%"=="4" if not "%PS2_EE_OPT%"=="5" (
    echo ERROR: PS2_EE_OPT must be 0..5 ^(4=O2 IR + O2 backend, 5=host-native O2 backend^).
    exit /b 2
)
if not "%PS2_EE_OPT%"=="0" if /I not "%REQUESTED_SESSION_MODE%"=="full" if /I not "%REQUESTED_SESSION_MODE%"=="recover" (
    echo ERROR: Optimized EE cache experiments require --full or --recover-cache.
    exit /b 2
)
if defined OVERWRITE_IR if /I not "%REQUESTED_SESSION_MODE%"=="full" (
    echo ERROR: --overwrite-ir requires --full.
    exit /b 2
)
if defined FULL_NATIVE_BACKUP if /I not "%REQUESTED_SESSION_MODE%"=="recover" (
    echo ERROR: --full-native-backup requires --recover-cache.
    exit /b 2
)
if defined ACCEPT_NEW_IR if /I not "%REQUESTED_SESSION_MODE%"=="recover" (
    echo ERROR: --accept-new-ir requires --recover-cache.
    exit /b 2
)
if /I "%REQUESTED_SESSION_MODE%"=="recover" if defined REQUESTED_PAD_PROFILE (
    echo ERROR: Cache recovery does not run the game; omit --cross or --neutral.
    exit /b 2
)
if /I "%REQUESTED_SESSION_MODE%"=="matched" if defined REQUESTED_PAD_PROFILE (
    echo ERROR: --matched runs both profiles; omit --cross and --neutral.
    exit /b 2
)
if defined CACHE_MISS_ARGS if /I "%REQUESTED_SESSION_MODE%"=="recover" (
    echo ERROR: --replay-after-expand has no meaning during cache recovery.
    exit /b 2
)
if defined CACHE_MISS_ARGS if /I "%REQUESTED_SESSION_MODE%"=="matched" (
    echo ERROR: --replay-after-expand has no meaning during matched replays.
    exit /b 2
)
if defined LIVE_RELINK_ARG if /I "%REQUESTED_SESSION_MODE%"=="recover" (
    echo ERROR: --live-full-relink has no meaning during cache recovery.
    exit /b 2
)
if defined LIVE_RELINK_ARG if /I "%REQUESTED_SESSION_MODE%"=="matched" (
    echo ERROR: --live-full-relink has no meaning during matched replays.
    exit /b 2
)
if defined LIVE_RELINK_ARG if defined CACHE_MISS_ARGS (
    echo ERROR: --live-full-relink requires live cache-miss resume.
    exit /b 2
)
if /I "%REQUESTED_PAD_PROFILE%"=="cross" (
    set "PS2_PAD0_SCRIPT="
    set "PS2_PAD0_CROSS_FIRST_POLL=200"
    set "PS2_PAD0_CROSS_POLL_COUNT=8"
)
if /I "%REQUESTED_PAD_PROFILE%"=="neutral" (
    set "PS2_PAD0_SCRIPT="
    set "PS2_PAD0_CROSS_FIRST_POLL="
    set "PS2_PAD0_CROSS_POLL_COUNT="
)
if /I "%REQUESTED_SESSION_MODE%"=="matched" set "PS2_PAD0_SCRIPT="
set "CAPTURE_PROFILE=neutral"
if defined PS2_PAD0_CROSS_FIRST_POLL set "CAPTURE_PROFILE=pad-custom"
if defined PS2_PAD0_CROSS_POLL_COUNT set "CAPTURE_PROFILE=pad-custom"
if "%PS2_PAD0_CROSS_FIRST_POLL%"=="200" if "%PS2_PAD0_CROSS_POLL_COUNT%"=="8" set "CAPTURE_PROFILE=cross"
if defined PS2_PAD0_SCRIPT set "CAPTURE_PROFILE=pad-script"

set "DISC_ROOT=%CD%\PS2_GAME"
if defined PS2_DISC_ROOT set "DISC_ROOT=%PS2_DISC_ROOT%"
if not defined EMIT_JOBS set "EMIT_JOBS=%NUMBER_OF_PROCESSORS%"
if not defined EMIT_JOBS set "EMIT_JOBS=8"
rem Cold builds translate every statically discovered EE function once
rem (about two minutes with parallel object emission) instead of pausing the
rem guest for a ~3 s compile and relink at each cache miss. Live cache-miss
rem expansion still covers PCs that static discovery missed.
rem PRECOMPILE_ALL=0 restores the entry-only cold start.
if not defined PRECOMPILE_ALL set "PRECOMPILE_ALL=1"
rem Pure guest poll loops run one real iteration
rem per native slice; the runner charges the remaining budgeted iterations.
rem Guest-visible results are identical. PS2_IDLE_SKIP=0 disables it.
if not defined PS2_IDLE_SKIP set "PS2_IDLE_SKIP=1"
if not defined SIF_POLL_LIMIT set "SIF_POLL_LIMIT=2048"
rem Bound each native auto-expansion session; both limits are configurable.
rem EXPANSION_PASSES: 1..64, number of bounded passes (default 8).
rem EXPANSION_PER_PASS: 1..1024, newly emitted functions per pass (default 128).
rem Stop early at genuine guest blockers; never fabricate completion.
if not defined EXPANSION_PASSES set "EXPANSION_PASSES=8"
if not defined EXPANSION_PER_PASS set "EXPANSION_PER_PASS=128"
if not defined PS2_REPORT_SNAPSHOT_MS set "PS2_REPORT_SNAPSHOT_MS=2000"

where python >nul 2>nul
if errorlevel 1 (
    echo ERROR: Python was not found in PATH.
    exit /b 1
)
set "GAME_ELF="
for /f "usebackq delims=" %%I in (`python "tools_r5900\resolve_ps2_boot.py" "%DISC_ROOT%"`) do set "GAME_ELF=%%I"
if not defined GAME_ELF (
    echo ERROR: Could not resolve BOOT2 from "%DISC_ROOT%\SYSTEM.CNF".
    exit /b 1
)
if not exist "%GAME_ELF%" (
    echo ERROR: BOOT2 executable does not exist: "%GAME_ELF%"
    exit /b 1
)
echo Disc folder: "%DISC_ROOT%"
echo Boot ELF: "%GAME_ELF%"
set "GAME_KEY="
if /I "%PS2_GAME_RESOLVE_ONLY%"=="1" (
    for /f "usebackq delims=" %%I in (`python "tools_r5900\r5900_layout.py" "%GAME_ELF%"`) do set "GAME_KEY=%%I"
) else (
    for /f "usebackq delims=" %%I in (`python "tools_r5900\r5900_layout.py" "%GAME_ELF%" --claim`) do set "GAME_KEY=%%I"
)
if not defined GAME_KEY exit /b 1
set "GENERATED_GAME=generated\%GAME_KEY%"
set "BASE_WORK_DIR=%GENERATED_GAME%\ee"
set "SESSION_DIR=runtime\%GAME_KEY%"
set "WORK_DIR=%BASE_WORK_DIR%"
echo Game identity: %GAME_KEY%
set "VU1_STATIC_MANIFEST="
if exist "%GENERATED_GAME%\vu1\static\vu1-objects.cmake" set "VU1_STATIC_MANIFEST=%CD%\%GENERATED_GAME%\vu1\static\vu1-objects.cmake"
if not defined PS2_VU1_AOT if defined VU1_STATIC_MANIFEST set "PS2_VU1_AOT=static"
rem Alternate static inventories are explicit P40 experiments, never the default.
if defined P40_PRESET if /I "%PS2_VU1_AOT%"=="static" if defined PS2_P40_VU1_STATIC_MANIFEST for %%I in ("%PS2_P40_VU1_STATIC_MANIFEST%") do set "VU1_STATIC_MANIFEST=%%~fI"
if defined P40_PRESET if /I "%PS2_VU1_AOT%"=="static" echo P40 VU1 static manifest: "%VU1_STATIC_MANIFEST%"
if defined P40_PRESET echo P40 VU1 AOT: "%PS2_VU1_AOT%"
if /I "%PS2_GAME_RESOLVE_ONLY%"=="1" exit /b 0
rem P40: explicit off prevents automatic linking/selection; capture misses remain enabled.
if defined P40_PRESET if not defined PS2_VU1_AOT echo P40 VU1 AOT: capture-only; build the generated inventory with tools_r5900\build_vu1_aot.py.
if defined P40_PRESET if /I "%PS2_VU1_AOT%"=="static" if not exist "%VU1_STATIC_MANIFEST%" (
    echo ERROR: Requested static VU1 manifest is missing: "%VU1_STATIC_MANIFEST%"
    echo Build the inventory with python tools_r5900\build_vu1_aot.py --build-dir build after capturing programs.
    exit /b 2
)

rem Mount the shared slot 1 card unless explicitly overridden.
if not defined PS2_MEMCARD if exist "runtime\memcards\slot1.ps2" set "PS2_MEMCARD=%CD%\runtime\memcards\slot1.ps2"

rem The CMake/LLVM toolchain on Windows uses the Visual Studio x64 SDK.
if defined VCToolsInstallDir goto :toolchain_ready
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
    echo ERROR: Visual Studio vswhere.exe not found.
    exit /b 1
)
for /f "usebackq delims=" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSINSTALL=%%I"
if not defined VSINSTALL (
    echo ERROR: Visual Studio C++ build tools not found.
    exit /b 1
)
call "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat"
if errorlevel 1 exit /b 1

:toolchain_ready
if not defined CXX (
    if exist "C:\Program Files\LLVM\bin\clang++.exe" (
        set "CXX=C:\Program Files\LLVM\bin\clang++.exe"
    )
)
rem CMake 4.x refuses to configure when C/ASM resolve to MSVC cl.exe
rem while CXX is clang++ ("mixes Clang and MSVC"). Pair CC with clang.
if not defined CC (
    if exist "C:\Program Files\LLVM\bin\clang.exe" (
        set "CC=C:\Program Files\LLVM\bin\clang.exe"
    )
)
where cmake >nul 2>nul
if errorlevel 1 (
    echo ERROR: CMake was not found in PATH.
    exit /b 1
)

rem Default full runs to the WebGPU snapshot and native Win32 window
rem used in the local graphics investigations. Preserve explicit 0/1
rem overrides, and keep --quick headless regardless of prior settings.
rem Only the final traced replay opens a window; expansion is headless.
if /I "%REQUESTED_SESSION_MODE%"=="quick" (
    set "EE_WEBGPU_SNAPSHOT=0"
    set "EE_WEBGPU_WINDOW=0"
)
if /I "%REQUESTED_SESSION_MODE%"=="matched" (
    rem Force CPU-only; do not download/configure WebGPU for paired replays.
    set "EE_WEBGPU_SNAPSHOT=0"
    set "EE_WEBGPU_WINDOW=0"
)
if /I "%REQUESTED_SESSION_MODE%"=="recover" (
    rem Cache recovery never runs the game or starts WebGPU.
    set "EE_WEBGPU_SNAPSHOT=0"
    set "EE_WEBGPU_WINDOW=0"
)
if /I "%REQUESTED_SESSION_MODE%"=="full" (
    if not defined EE_WEBGPU_SNAPSHOT set "EE_WEBGPU_SNAPSHOT=1"
    if not defined EE_WEBGPU_WINDOW set "EE_WEBGPU_WINDOW=1"
)
set "EE_WEBGPU_MODE=OFF"
set "EE_RAYLIB_MODE=OFF"
set "EE_WEBGPU_RUN_ARG="
set "EE_WEBGPU_WINDOW_ARG="
if /I "%EE_WEBGPU_SNAPSHOT%"=="1" (
    set "EE_WEBGPU_MODE=ON"
    set "EE_WEBGPU_RUN_ARG=--gs-webgpu-snapshot=%SESSION_DIR%\gs-webgpu.ppm"
)
if /I "%EE_WEBGPU_WINDOW%"=="1" (
    set "EE_WEBGPU_MODE=ON"
    set "EE_RAYLIB_MODE=ON"
    set "EE_WEBGPU_WINDOW_ARG=--gs-webgpu-window"
)
rem Reuse the pinned MSVC SDK in build\_deps or download it once.
rem Set this outside the block: cmd.exe expands %%VARS%% before executing
rem a parenthesized block, so setting and reading inside it passes an empty root.
rem Normal rendered gameplay uses the VU1 worker and publishes completed
rem work as it becomes available. Explicit diagnostic overrides still win.
if /I "%REQUESTED_SESSION_MODE%"=="full" if "%EE_WEBGPU_MODE%"=="ON" (
    if not defined PS2_VU1_ASYNC set "PS2_VU1_ASYNC=1"
    if not defined PS2_VU1_JOIN_AT_FIELD set "PS2_VU1_JOIN_AT_FIELD=0"
    if not defined PS2_VU1_NATIVE_OVERLAP_PROFILE set "PS2_VU1_NATIVE_OVERLAP_PROFILE=0"
)
if /I "%REQUESTED_SESSION_MODE%"=="full" if "%EE_WEBGPU_MODE%"=="ON" if "%PS2_SKIP_HEADLESS_EXPANSION%"=="1" if not defined PS2_GS_ASYNC set "PS2_GS_ASYNC=1"
if "%EE_WEBGPU_MODE%"=="ON" if not defined EE_WEBGPU_ROOT set "EE_WEBGPU_ROOT=%CD%\build\_deps\wgpu-native"
if "%EE_WEBGPU_MODE%"=="ON" (
    python "tools_r5900\ensure_wgpu_native.py" --root "%EE_WEBGPU_ROOT%"
    if errorlevel 1 exit /b 1
)
if defined P40_PRESET set "PS2_VU1_REQUIRE_NATIVE="
if defined P40_PRESET if /I "%PS2_VU1_AOT%"=="off" set "VU1_STATIC_MANIFEST="
if defined P40_PRESET if /I "%PS2_VU1_AOT%"=="off" set "PS2_VU1_AOT="
if defined P40_PRESET if defined PS2_VU1_AOT set "PS2_VU1_REQUIRE_NATIVE=1"
if not defined PS2_VU1_AOT_CAPTURE_MISSES set "PS2_VU1_AOT_CAPTURE_MISSES=%CD%\%GENERATED_GAME%\vu1\capture"
if not exist "%PS2_VU1_AOT_CAPTURE_MISSES%" mkdir "%PS2_VU1_AOT_CAPTURE_MISSES%"
if not defined PS2_IOP_AOT if exist "%GENERATED_GAME%\iop\aot\modules" set "PS2_IOP_AOT=%CD%\%GENERATED_GAME%\iop\aot\modules"
echo === Configuring native host tools ===
if exist "build\CMakeCache.txt" (
    cmake -S r5900 -B build "-DFETCHCONTENT_SOURCE_DIR_MIPS_SHARED=%CD%" "-DR5900_TESTS_DIR=%CD%\tests_r5900" "-DR5900_TOOLS_DIR=%CD%\tools_r5900" "-DR5900_WORKSPACE_DIR=%CD%" "-DEE_VU1_AOT_STATIC_MANIFEST=%VU1_STATIC_MANIFEST%" -DEE_ENABLE_WEBGPU=%EE_WEBGPU_MODE% -DEE_ENABLE_RAYLIB_WINDOW=%EE_RAYLIB_MODE% "-DEE_WEBGPU_ROOT=%EE_WEBGPU_ROOT%"
) else (
    cmake -S r5900 -B build "-DFETCHCONTENT_SOURCE_DIR_MIPS_SHARED=%CD%" "-DR5900_TESTS_DIR=%CD%\tests_r5900" "-DR5900_TOOLS_DIR=%CD%\tools_r5900" "-DR5900_WORKSPACE_DIR=%CD%" "-DEE_VU1_AOT_STATIC_MANIFEST=%VU1_STATIC_MANIFEST%" -G Ninja -DCMAKE_BUILD_TYPE=Release -DEE_ENABLE_WEBGPU=%EE_WEBGPU_MODE% -DEE_ENABLE_RAYLIB_WINDOW=%EE_RAYLIB_MODE% "-DEE_WEBGPU_ROOT=%EE_WEBGPU_ROOT%"
)
if errorlevel 1 exit /b 1

echo === Building native EE runner and recompiler ===
cmake --build build --config Release --parallel 8 --target ee_recomp ee_game_runner vu1_recomp
if errorlevel 1 exit /b 1
if defined PS2_IOP_AOT_CAPTURE (
    cmake --build build --config Release --parallel 8 --target iop_recomp
    if errorlevel 1 exit /b 1
)

if not exist "%WORK_DIR%" mkdir "%WORK_DIR%"
if errorlevel 1 exit /b 1

rem One active EE cache. Existing IR is authenticated before replacing native objects.
set "CACHE_FLAG="
set "COLD_START="
set "HAVE_KNOWN_MANIFEST="
if not exist "%SESSION_DIR%" mkdir "%SESSION_DIR%"
if errorlevel 1 exit /b 1
if /I "%REQUESTED_SESSION_MODE%"=="recover" (
    python tools_r5900\recover_translation_cache.py --elf "%GAME_ELF%" ^
        --build-dir build --config Release ^
        --base-work-dir "%CD%\%BASE_WORK_DIR%" ^
        --emit-opt=%PS2_EE_OPT% --emit-jobs=%EMIT_JOBS% %ACCEPT_NEW_IR% %FULL_NATIVE_BACKUP%
    exit /b
)
if defined OVERWRITE_IR if exist "%WORK_DIR%\ir\ee_functions.json" (
    echo === Re-emitting existing EE function inventory in place ===
    python tools_r5900\refresh_known_ir.py --elf "%GAME_ELF%" ^
        --build-dir build --config Release ^
        --base-work-dir "%CD%\%BASE_WORK_DIR%" ^
        --emit-opt=%PS2_EE_OPT% --emit-jobs=%EMIT_JOBS%
    if errorlevel 1 exit /b 1
    set "CACHE_FLAG=--no-recompile"
)
rem Strict unattended recovery only accepts matching source and IR hashes.
if not defined CACHE_FLAG if exist "%WORK_DIR%\ir\ee_functions.json" (
    echo === Validating shared EE IR and active native output ===
    python tools_r5900\prepare_runtime_cache.py "%GAME_ELF%" ^
        --build-dir build --config Release --work-dir "%WORK_DIR%" ^
        --emit-opt=%PS2_EE_OPT% --emit-jobs=%EMIT_JOBS% --existing-only
    if not errorlevel 1 set "CACHE_FLAG=--no-recompile"
)
if not defined CACHE_FLAG if /I not "%REQUESTED_SESSION_MODE%"=="matched" (
    if exist "%WORK_DIR%\translation-cache.json" set "HAVE_KNOWN_MANIFEST=1"
    if exist "%SESSION_DIR%\recovery\ee-known-manifests\*.json" set "HAVE_KNOWN_MANIFEST=1"
)
if not defined CACHE_FLAG if defined HAVE_KNOWN_MANIFEST if /I not "%REQUESTED_SESSION_MODE%"=="matched" (
    echo === Recovering verified EE inventory in place ===
    python tools_r5900\recover_translation_cache.py --elf "%GAME_ELF%" ^
        --build-dir build --config Release ^
        --base-work-dir "%CD%\%BASE_WORK_DIR%" ^
        --emit-opt=%PS2_EE_OPT% --emit-jobs=%EMIT_JOBS%
    if errorlevel 1 exit /b 1
    set "CACHE_FLAG=--no-recompile"
)

rem A paired experiment MUST use the existing guest IR, never prompt for
rem a destructive rebuild or replay to discover additional functions.
rem Resolve defaults before the parenthesized command expands variables.
if /I "%REQUESTED_SESSION_MODE%"=="matched" if not defined MAX_DISPATCHES set "MAX_DISPATCHES=6000000"
if /I "%REQUESTED_SESSION_MODE%"=="matched" if not defined MAX_REPLAY_DISPATCHES set "MAX_REPLAY_DISPATCHES=%MAX_DISPATCHES%"
if /I "%REQUESTED_SESSION_MODE%"=="matched" if not defined BOOT_TIMEOUT_SECONDS set "BOOT_TIMEOUT_SECONDS=600"
if /I "%REQUESTED_SESSION_MODE%"=="matched" (
    if not defined CACHE_FLAG (
        echo ERROR: Known-function replay requires a valid guest translation cache.
        echo Preserve existing IR; use --reconstruct with tools_r5900\run_known_replays.py
        echo in a separate work directory if you need to rebuild from a manifest.
        exit /b 1
    )
    echo === Running matched CPU-only known-IR neutral/Cross replays ===
    python tools_r5900\run_known_replays.py ^
        --disc-root "%DISC_ROOT%" ^
        --build-dir build --config Release ^
        --work-dir "%WORK_DIR%" ^
        --emit-jobs=%EMIT_JOBS% ^
        --max-dispatches=%MAX_REPLAY_DISPATCHES% ^
        --timeout-seconds=%BOOT_TIMEOUT_SECONDS%
    rem EXIT /B without a number preserves Python's actual ERRORLEVEL.
    rem Percent-expanded %%ERRORLEVEL%% inside this block would be stale.
    exit /b
)

rem Cold runs create one selected native cache directly, including P40.
if not defined CACHE_FLAG (
    set "COLD_START=1"
    set "COLD_FUNCTIONS=all"
    if "%PRECOMPILE_ALL%"=="0" set "COLD_FUNCTIONS=entry"
)
if not defined CACHE_FLAG (
    python tools_r5900\prepare_runtime_cache.py "%GAME_ELF%" ^
        --build-dir build --config Release --work-dir "%WORK_DIR%" ^
        --emit-opt=%PS2_EE_OPT% --emit-jobs=%EMIT_JOBS% --functions=%COLD_FUNCTIONS%
    if errorlevel 1 exit /b 1
    set "CACHE_FLAG=--no-recompile"
)
set "DIRECT_REPLAY_ARG="
if "%PS2_SKIP_HEADLESS_EXPANSION%"=="1" (
    if /I not "%REQUESTED_SESSION_MODE%"=="full" (
        echo ERROR: PS2_SKIP_HEADLESS_EXPANSION requires --full.
        exit /b 1
    )
    if defined CACHE_MISS_ARGS (
        echo ERROR: Direct replay requires live cache misses.
        exit /b 1
    )
    if not "%EE_WEBGPU_WINDOW%"=="1" if not "%EE_WEBGPU_SNAPSHOT%"=="1" (
        echo ERROR: Direct replay requires native WebGPU window or snapshot.
        exit /b 1
    )
    set "DIRECT_REPLAY_ARG=--skip-headless-expansion"
)
if /I "%EE_WEBGPU_SNAPSHOT%"=="1" set "EE_WEBGPU_RUN_ARG=--gs-webgpu-snapshot=%SESSION_DIR%\gs-webgpu.ppm"
if "%PS2_EE_OPT%"=="4" (
    echo EE native object optimization: O2 IR pipeline + O2 backend
) else if "%PS2_EE_OPT%"=="5" (
    echo EE native object optimization: host-native O2 backend + selective VU0 FMAC IR passes
) else (
    echo EE native object optimization: O%PS2_EE_OPT%
)

echo === Starting extracted-disc HLE boot session ===
set "SESSION_ARGS=--quick-probe --no-iop-catalog"
set "REPORT_NAME=quick-probe.json"
set "DEFAULT_MAX_DISPATCHES=100000"
if defined COLD_START set "SESSION_ARGS="
if /I "%REQUESTED_SESSION_MODE%"=="quick" set "SESSION_ARGS=--quick-probe --no-iop-catalog"
if /I "%REQUESTED_SESSION_MODE%"=="full" set "SESSION_ARGS="
if "%EE_WEBGPU_MODE%"=="ON" set "SESSION_ARGS="
if defined SESSION_ARGS (
    echo Using the cached HLE quick probe.
    echo Boot log: "%SESSION_DIR%\quick-probe.log"
) else (
    set "REPORT_NAME=first-boot.json"
    set "DEFAULT_MAX_DISPATCHES=6000000"
    set "SESSION_ARGS=--gs-snapshot=%SESSION_DIR%\gs-display.ppm --gs-upload-snapshot=%SESSION_DIR%\gs-upload.ppm"
    echo Using the full traced HLE boot session.
    echo Boot log: "%SESSION_DIR%\boot.log"
    echo Expansion log: "%SESSION_DIR%\expansion.log"
    echo Guest display VRAM if configured: "%SESSION_DIR%\gs-display.ppm"
    echo GS texture upload if complete: "%SESSION_DIR%\gs-upload.ppm"
)
rem Full replays have millions of dispatch boundaries. Retain every
rem actual dispatch and the complete JSON diagnostic summaries while
rem sampling *only* ordinary verbose stdout lines. Set
rem PS2_DISPATCH_TRACE_EVERY=1 for the historical full text trace.
rem The environment is host-only and never fingerprints guest LLVM IR.
if not defined PS2_DISPATCH_TRACE_EVERY set "PS2_DISPATCH_TRACE_EVERY=1024"
if /I "%REPORT_NAME%"=="first-boot.json" echo Verbose dispatch trace: first 64, each %PS2_DISPATCH_TRACE_EVERY%, and exceptional transitions
rem Quick probes retain their short limits. Full retail diagnostics use
rem the observed 6M dispatch / 600s budget unless explicitly overridden.
if not defined MAX_DISPATCHES set "MAX_DISPATCHES=%DEFAULT_MAX_DISPATCHES%"
if not defined MAX_EXPANSION_DISPATCHES set "MAX_EXPANSION_DISPATCHES=%MAX_DISPATCHES%"
if not defined MAX_REPLAY_DISPATCHES set "MAX_REPLAY_DISPATCHES=%MAX_DISPATCHES%"
if not defined BOOT_TIMEOUT_SECONDS (
    if /I "%REPORT_NAME%"=="first-boot.json" (
        set "BOOT_TIMEOUT_SECONDS=600"
    ) else (
        set "BOOT_TIMEOUT_SECONDS=120"
    )
)
rem Preserve the 1000000-instruction native watchdog. Bounded resumes
rem reset only after genuine guest GS fields, IOP RPC commits or GIF writes,
rem not on arbitrary dispatches, guest instructions or host time.
rem Use LOOP_YIELD_RESUMES=0 to stop on the first native loop watchdog.
if not defined LOOP_YIELD_RESUMES set "LOOP_YIELD_RESUMES=16"
echo Native loop watchdog: 1000000 instructions per native slice, %LOOP_YIELD_RESUMES% resumes between real GS/GIF/IOP progress
echo Expansion budget: %EXPANSION_PASSES% passes, %EXPANSION_PER_PASS% new functions per pass
echo Dispatch budgets: %MAX_EXPANSION_DISPATCHES% per expansion pass, %MAX_REPLAY_DISPATCHES% final replay; timeout: %BOOT_TIMEOUT_SECONDS% seconds
echo Report: "%SESSION_DIR%\%REPORT_NAME%"
echo Controller profile: %CAPTURE_PROFILE%
if defined PS2_PAD0_CROSS_FIRST_POLL echo Injected Cross: first poll %PS2_PAD0_CROSS_FIRST_POLL%, count %PS2_PAD0_CROSS_POLL_COUNT%
if /I "%EE_WEBGPU_SNAPSHOT%"=="1" echo Native WebGPU raster: "%SESSION_DIR%\gs-webgpu.ppm"
if /I "%EE_WEBGPU_WINDOW%"=="1" echo Native WebGPU presentation: raylib Win32 window in final replay
rem Clear only presentation outputs before a full replay, so that a
rem cancelled run cannot accidentally archive old GS images as new ones.
rem NEVER remove the guest IR, translated DLL, or object cache here.
if /I "%REPORT_NAME%"=="first-boot.json" (
    for %%F in (gs-display.ppm gs-upload.ppm gs-webgpu.ppm replay-provenance.json first-boot.json.pc-profile.csv first-boot.json.performance.csv) do (
        if exist "%SESSION_DIR%\%%F" del /q "%SESSION_DIR%\%%F"
    )
)

rem The active generated library is ready before starting the runtime.
set "FUNCTIONS_ARG="
if defined LIVE_RELINK_ARG echo Live cache misses: legacy full-library relink
if not defined LIVE_RELINK_ARG if not defined CACHE_MISS_ARGS echo Live cache misses: fast overlay DLLs

rem Optional guest memory traces. These are host-only and never repair
rem invalid pointers or alter emulated guest instructions.
set "GUEST_TRACE_ARGS="
if defined PS2_WATCH_WORD set "GUEST_TRACE_ARGS=%GUEST_TRACE_ARGS% --watch-word=%PS2_WATCH_WORD%"
if defined PS2_TRACE_STORE set "GUEST_TRACE_ARGS=%GUEST_TRACE_ARGS% --trace-store=%PS2_TRACE_STORE%"
if defined PS2_TRACE_V0 set "GUEST_TRACE_ARGS=%GUEST_TRACE_ARGS% --trace-v0=%PS2_TRACE_V0%"

rem Display live LLVM IR file count and percentage in both quick and full
rem sessions; the orchestrator keeps in-place updates out of boot logs.
python tools_r5900\run_boot_session.py "%GAME_ELF%" ^
    --ll-progress ^
    --replay-provenance ^
    --disc-root "%DISC_ROOT%" ^
    --disc-folder "%DISC_ROOT%" ^
    --build-dir build ^
    --config Release ^
    --work-dir "%WORK_DIR%" ^
    --session-dir "%SESSION_DIR%" ^
    --report "%SESSION_DIR%\%REPORT_NAME%" ^
    --expansion-passes=%EXPANSION_PASSES% ^
    --expansion-per-pass=%EXPANSION_PER_PASS% ^
    --hle-startup ^
    --kseg-ram ^
    --emit-jobs=%EMIT_JOBS% ^
    --emit-opt=%PS2_EE_OPT% ^
    --max-dispatches=%MAX_DISPATCHES% ^
    --max-expansion-dispatches=%MAX_EXPANSION_DISPATCHES% ^
    --max-replay-dispatches=%MAX_REPLAY_DISPATCHES% ^
    --loop-budget=1000000 ^
    --loop-yield-resumes=%LOOP_YIELD_RESUMES% ^
    --sif-poll-limit=%SIF_POLL_LIMIT% ^
    --timeout-seconds=%BOOT_TIMEOUT_SECONDS% %CACHE_FLAG% %FUNCTIONS_ARG% %SESSION_ARGS% %CACHE_MISS_ARGS% %LIVE_RELINK_ARG% %DIRECT_REPLAY_ARG% %GUEST_TRACE_ARGS% %EE_WEBGPU_RUN_ARG% %EE_WEBGPU_WINDOW_ARG%
set "EXIT_CODE=%ERRORLEVEL%"
rem First-run GUI AOT bootstrap: the interpreter has now captured linked IRX.
rem Build only after the runner exits (no loaded DLLs to replace). Preserve
rem the session result even if optional AOT compilation fails.
if defined PS2_IOP_AOT_BUILD_OUT if defined PS2_IOP_AOT_CAPTURE (
    echo === Building captured IOP IRX module libraries ===
    python tools_r5900\build_iop_aot.py --build-dir build --capture "%PS2_IOP_AOT_CAPTURE%" --out "%PS2_IOP_AOT_BUILD_OUT%" --bootstrap
    if errorlevel 1 (
        echo WARNING: IOP AOT build failed; captures retained for retry.
    ) else (
        echo IOP AOT libraries ready for the next launch.
    )
)
rem Save a unique upload-ready archive after every full replay, even
rem when the guest exits at its dispatch budget or is cancelled.
rem Keep the original native exit code; archive failure is non-fatal.
if /I "%REPORT_NAME%"=="first-boot.json" call :archive_full_run
echo.
echo Native HLE boot session exit code: %EXIT_CODE%
echo Logs are in "%SESSION_DIR%".
exit /b %EXIT_CODE%

:archive_full_run
rem Match the files formerly selected by the manual PowerShell command.
rem Never include guest .ll/.o files in these small diagnostic archives.
rem Distinct neutral/Cross names prevent overwriting experiment evidence.
powershell -NoProfile -Command "$files = @(Get-ChildItem -LiteralPath '%SESSION_DIR%' -File | Where-Object { $_.Name -in @('boot.log','expansion.log','first-boot.json','replay-provenance.json','first-boot.json.pc-profile.csv','first-boot.json.performance.csv','iop-disc-catalog.json','gs-display.ppm','gs-webgpu.ppm','gs-upload.ppm') }); if (Test-Path -LiteralPath '%WORK_DIR%\translation-cache.json') { $files += Get-Item -LiteralPath '%WORK_DIR%\translation-cache.json' }; if ($files.Count -gt 0) { $archive = '%SESSION_DIR%\ps2-%GAME_KEY%-%CAPTURE_PROFILE%-' + (Get-Date -Format 'yyyyMMdd-HHmmssfff') + '.zip'; Compress-Archive -LiteralPath $files.FullName -DestinationPath $archive -ErrorAction Stop; Write-Output ('Diagnostic archive: ' + $archive) } else { Write-Output 'No diagnostic files to archive.' }"
if errorlevel 1 (
    echo WARNING: Diagnostic archive failed; original logs remain in "%SESSION_DIR%".
    exit /b 1
)
exit /b 0

:cpp23
rem The opt-in entry point takes explicit typed settings instead of legacy
rem environment-driven experiments. Never silently fall back to Python.
call "%~dp0run_ps2_game_cpp23.bat" %*
exit /b %ERRORLEVEL%
