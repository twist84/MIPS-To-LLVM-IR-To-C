@echo off
setlocal EnableExtensions DisableDelayedExpansion
rem Explicit Python-free production host bootstrap. No Git pull or test tools.
cd /d "%~dp0.."
if errorlevel 1 exit /b 1
if /I "%~1"=="--help" goto :usage
set "HOST_IPO=OFF"
set "HOST_PGO=OFF"
set "PROFILE_DATA="
set "HOST_VARIANT="
if /I "%~1"=="--thinlto" (
    set "HOST_IPO=ON"
    set "HOST_VARIANT=thinlto"
    shift /1
)
if /I "%~1"=="--pgo-generate" (
    if defined HOST_VARIANT goto :usage
    set "HOST_IPO=ON"
    set "HOST_PGO=GENERATE"
    set "HOST_VARIANT=pgo-generate"
    shift /1
)
if /I "%~1"=="--pgo-use" (
    if defined HOST_VARIANT goto :usage
    set "HOST_IPO=ON"
    set "HOST_PGO=USE"
    set "HOST_VARIANT=pgo-use"
    shift /1
)
if not "%~3"=="" goto :usage
if "%HOST_PGO%"=="USE" (
    if "%~2"=="" goto :usage
    set "PROFILE_DATA=%~f2"
) else (
    if not "%~2"=="" goto :usage
)
if not defined VCToolsInstallDir (
    echo ERROR: Run from a Visual Studio x64 developer command prompt.
    exit /b 1
)
if not defined PS2_CPP23_SDK (
    echo ERROR: Set PS2_CPP23_SDK to the installed LLVM 22 development SDK root.
    exit /b 2
)
for %%I in ("%PS2_CPP23_SDK%") do set "SDK=%%~fI"
if not exist "%SDK%\lib\cmake\llvm\LLVMConfig.cmake" (
    echo ERROR: LLVM development SDK configuration not found.
    exit /b 1
)
if not exist "%SDK%\bin\clang.exe" exit /b 1
if not exist "%SDK%\bin\clang++.exe" exit /b 1
if not exist "%SDK%\bin\lld-link.exe" exit /b 1
if not defined PS2_CPP23_HOST_BUILD set "PS2_CPP23_HOST_BUILD=%CD%\build-ps2-native"
for %%I in ("%PS2_CPP23_HOST_BUILD%") do set "BASELINE_BUILD=%%~fI"
set "HOST_BUILD=%BASELINE_BUILD%"
if "%HOST_IPO%"=="ON" (
    set "HOST_BUILD=%CD%\build-ps2-native-%HOST_VARIANT%"
    if /I "%BASELINE_BUILD%"=="%CD%\build-ps2-native-%HOST_VARIANT%" (
        echo ERROR: Host optimisation needs a separate baseline host build.
        exit /b 1
    )
)
if not defined PS2_CPP23_HOST_JOBS set "PS2_CPP23_HOST_JOBS=4"
set "MANIFEST="
if not "%~1"=="" set "MANIFEST=%~f1"
if defined MANIFEST if not exist "%MANIFEST%" (
    echo ERROR: Static VU1 manifest not found.
    exit /b 1
)
if "%HOST_IPO%"=="ON" (
    if not defined MANIFEST (
        echo ERROR: Host optimisation comparison requires the existing static VU1 manifest.
        exit /b 1
    )
    for %%T in (ee_recomp iop_recomp vu1_recomp ee_game_runner) do if not exist "%BASELINE_BUILD%\r5900\%%T.exe" (
        echo ERROR: Missing baseline host tool %%T.exe.
        exit /b 1
    )
    if not exist "%BASELINE_BUILD%\ps2_backend\ps2_backend_llvm_cli.exe" exit /b 1
    if not exist "%BASELINE_BUILD%\ee_orc\ee_orc_native.dll" exit /b 1
)
rem Keep this unified build separate from legacy caches/build trees.
rem Explicitly clear the static selection for a capture-only host rebuild.
set "PATH=%SDK%\bin;%PATH%"
if "%HOST_PGO%"=="USE" (
    cmake "-DROOT=%CD%" "-DSDK=%SDK%" "-DMANIFEST=%MANIFEST%" "-DPROFILE=%PROFILE_DATA%" -DMODE=VERIFY -P scripts_r5900/host_pgo_identity.cmake
    if errorlevel 1 exit /b 1
)
cmake -S . -B "%HOST_BUILD%" -G Ninja -DCMAKE_BUILD_TYPE=Release ^
    "-DCMAKE_C_COMPILER=%SDK%\bin\clang.exe" ^
    "-DCMAKE_CXX_COMPILER=%SDK%\bin\clang++.exe" ^
    "-DLLVM_DIR=%SDK%\lib\cmake\llvm" ^
    "-DMIPS_NATIVE_REPLAY_COMPILER=%SDK%\bin\clang++.exe" ^
    -DCMAKE_DISABLE_FIND_PACKAGE_Python3=TRUE -DBUILD_TESTING=OFF ^
    -DMIPS_BUILD_R5900=ON -DMIPS_BUILD_R3000A=OFF -DMIPS_BUILD_LLVM_TO_C=OFF ^
    -DMIPS_BUILD_PS2_BACKEND=ON -DMIPS_BUILD_PS2_BACKEND_LLVM=ON -DMIPS_BUILD_EE_ORC=ON ^
    -DMIPS_BUILD_RAYLIB_LAUNCHER=ON -DEE_ENABLE_WEBGPU=ON -DEE_ENABLE_RAYLIB_WINDOW=ON ^
    "-DEE_VU1_AOT_STATIC_MANIFEST=%MANIFEST%" ^
    "-DEE_HOST_RUNTIME_IPO=%HOST_IPO%" "-DEE_HOST_RUNTIME_PGO=%HOST_PGO%" "-DEE_HOST_RUNTIME_PGO_DATA=%PROFILE_DATA%"
if errorlevel 1 exit /b %ERRORLEVEL%
if "%HOST_IPO%"=="ON" goto :thinlto
cmake --build "%HOST_BUILD%" --config Release --parallel "%PS2_CPP23_HOST_JOBS%" --target ^
    ee_recomp ee_game_runner iop_recomp vu1_recomp ps2_backend_cli ps2_backend_llvm_cli ee_orc_native ps2_launcher -- -k 0
if errorlevel 1 exit /b %ERRORLEVEL%
echo Native host tools ready: "%HOST_BUILD%"
echo Launcher: "%HOST_BUILD%\launcher\ps2_launcher.exe"
echo Native replay CLI: "%HOST_BUILD%\ps2_backend\ps2_backend_llvm_cli.exe"
exit /b 0

:thinlto
rem Build only the runtime candidate. Do not relink the authenticated emitter,
rem recompiler or ORC bridge. Stage byte-identical baseline translation tools.
cmake --build "%HOST_BUILD%" --config Release --parallel "%PS2_CPP23_HOST_JOBS%" --target ee_game_runner -- -k 0
if errorlevel 1 exit /b %ERRORLEVEL%
set "REPLAY=%HOST_BUILD%\replay"
cmake -E make_directory "%REPLAY%"
if errorlevel 1 exit /b %ERRORLEVEL%
for %%T in (ee_recomp iop_recomp vu1_recomp) do (
    cmake -E copy_if_different "%BASELINE_BUILD%\r5900\%%T.exe" "%REPLAY%\%%T.exe"
    if errorlevel 1 exit /b 1
    cmake -E compare_files "%BASELINE_BUILD%\r5900\%%T.exe" "%REPLAY%\%%T.exe"
    if errorlevel 1 exit /b 1
)
cmake -E copy_if_different "%HOST_BUILD%\r5900\ee_game_runner.exe" "%REPLAY%\ee_game_runner.exe"
if errorlevel 1 exit /b %ERRORLEVEL%
rem If a shared WebGPU dependency is present, require the same bytes in both
rem builds. A static WebGPU build needs no staged DLL.
if exist "%BASELINE_BUILD%\r5900\wgpu_native.dll" (
    if not exist "%HOST_BUILD%\r5900\wgpu_native.dll" exit /b 1
    cmake -E compare_files "%BASELINE_BUILD%\r5900\wgpu_native.dll" "%HOST_BUILD%\r5900\wgpu_native.dll"
    if errorlevel 1 exit /b 1
    cmake -E copy_if_different "%BASELINE_BUILD%\r5900\wgpu_native.dll" "%REPLAY%\wgpu_native.dll"
    if errorlevel 1 exit /b 1
) else (
    if exist "%HOST_BUILD%\r5900\wgpu_native.dll" exit /b 1
    if exist "%REPLAY%\wgpu_native.dll" exit /b 1
)
if "%HOST_PGO%"=="USE" (
    cmake "-DROOT=%CD%" "-DSDK=%SDK%" "-DMANIFEST=%MANIFEST%" "-DPROFILE=%PROFILE_DATA%" -DMODE=VERIFY_USE -P scripts_r5900/host_pgo_identity.cmake
    if errorlevel 1 exit /b 1
)
if "%HOST_PGO%"=="GENERATE" (
    cmake "-DROOT=%CD%" "-DSDK=%SDK%" "-DMANIFEST=%MANIFEST%" -DMODE=RECORD -P scripts_r5900/host_pgo_identity.cmake
    if errorlevel 1 exit /b 1
)
echo Host optimisation candidate tools: "%REPLAY%"
echo Use PS2_CPP23_BUILD to select these tools and retain the baseline LLVM CLI and ORC bridge.
exit /b 0

:usage
echo Usage: build_ps2_cpp23.bat [--thinlto ^| --pgo-generate] [STATIC_VU1_MANIFEST]
echo        build_ps2_cpp23.bat --pgo-use STATIC_VU1_MANIFEST MERGED_PROFILE
echo Required: PS2_CPP23_SDK (installed LLVM 22 SDK root), x64 developer command prompt.
echo Optional: PS2_CPP23_HOST_BUILD, PS2_CPP23_HOST_JOBS.
exit /b 2
