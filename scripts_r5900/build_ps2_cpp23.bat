@echo off
setlocal EnableExtensions DisableDelayedExpansion
rem Explicit Python-free production host bootstrap. No Git pull or test tools.
cd /d "%~dp0.."
if errorlevel 1 exit /b 1
if /I "%~1"=="--help" goto :usage
if not "%~2"=="" goto :usage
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
for %%I in ("%PS2_CPP23_HOST_BUILD%") do set "HOST_BUILD=%%~fI"
if not defined PS2_CPP23_HOST_JOBS set "PS2_CPP23_HOST_JOBS=4"
set "MANIFEST="
if not "%~1"=="" set "MANIFEST=%~f1"
if defined MANIFEST if not exist "%MANIFEST%" (
    echo ERROR: Static VU1 manifest not found.
    exit /b 1
)
rem Keep this unified build separate from legacy caches/build trees.
rem Explicitly clear the static selection for a capture-only host rebuild.
set "PATH=%SDK%\bin;%PATH%"
cmake -S . -B "%HOST_BUILD%" -G Ninja -DCMAKE_BUILD_TYPE=Release ^
    "-DCMAKE_C_COMPILER=%SDK%\bin\clang.exe" ^
    "-DCMAKE_CXX_COMPILER=%SDK%\bin\clang++.exe" ^
    "-DLLVM_DIR=%SDK%\lib\cmake\llvm" ^
    "-DMIPS_NATIVE_REPLAY_COMPILER=%SDK%\bin\clang++.exe" ^
    -DCMAKE_DISABLE_FIND_PACKAGE_Python3=TRUE -DBUILD_TESTING=OFF ^
    -DMIPS_BUILD_R5900=ON -DMIPS_BUILD_R3000A=OFF -DMIPS_BUILD_LLVM_TO_C=OFF ^
    -DMIPS_BUILD_PS2_BACKEND=ON -DMIPS_BUILD_PS2_BACKEND_LLVM=ON -DMIPS_BUILD_EE_ORC=ON ^
    -DMIPS_BUILD_RAYLIB_LAUNCHER=ON -DEE_ENABLE_WEBGPU=ON -DEE_ENABLE_RAYLIB_WINDOW=ON ^
    "-DEE_VU1_AOT_STATIC_MANIFEST=%MANIFEST%"
if errorlevel 1 exit /b %ERRORLEVEL%
cmake --build "%HOST_BUILD%" --config Release --parallel "%PS2_CPP23_HOST_JOBS%" --target ^
    ee_recomp ee_game_runner iop_recomp vu1_recomp ps2_backend_cli ps2_backend_llvm_cli ee_orc_native ps2_launcher
if errorlevel 1 exit /b %ERRORLEVEL%
echo Native host tools ready: "%HOST_BUILD%"
echo Launcher: "%HOST_BUILD%\launcher\ps2_launcher.exe"
echo Native replay CLI: "%HOST_BUILD%\ps2_backend\ps2_backend_llvm_cli.exe"
exit /b 0

:usage
echo Usage: build_ps2_cpp23.bat [STATIC_VU1_MANIFEST]
echo Required: PS2_CPP23_SDK (installed LLVM 22 SDK root), x64 developer command prompt.
echo Optional: PS2_CPP23_HOST_BUILD, PS2_CPP23_HOST_JOBS.
exit /b 2
