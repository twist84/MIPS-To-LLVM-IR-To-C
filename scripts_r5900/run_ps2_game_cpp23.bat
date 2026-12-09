@echo off
setlocal EnableExtensions DisableDelayedExpansion
rem Native production replay entry point; no Python or llvmlite.
cd /d "%~dp0.."
if errorlevel 1 exit /b 1
if /I "%~1"=="--cpp23" shift /1
if "%~1"=="" goto :usage
if "%~2"=="" goto :usage
if not "%~6"=="" goto :usage

set "SETTINGS=%~f1"
set "SESSION=%~f2"
set "PROFILE=%~3"
set "WORKERS=%~4"
set "MISS_BUDGET=%~5"
if not defined PROFILE set "PROFILE=auto"
if not defined WORKERS set "WORKERS=8"
if not defined MISS_BUDGET set "MISS_BUDGET=128"
if not defined PS2_DISC_ROOT set "PS2_DISC_ROOT=%CD%\PS2_GAME"
if not defined PS2_CPP23_HOST_BUILD set "PS2_CPP23_HOST_BUILD=%CD%\build-ps2-native"
if not defined PS2_CPP23_BUILD if exist "%PS2_CPP23_HOST_BUILD%\r5900\ee_game_runner.exe" set "PS2_CPP23_BUILD=%PS2_CPP23_HOST_BUILD%\r5900"
if not defined PS2_CPP23_BUILD set "PS2_CPP23_BUILD=%CD%\build"
if not defined PS2_CPP23_CONFIG set "PS2_CPP23_CONFIG=Release"
if not defined PS2_CPP23_CLI if exist "%PS2_CPP23_HOST_BUILD%\ps2_backend\ps2_backend_llvm_cli.exe" set "PS2_CPP23_CLI=%PS2_CPP23_HOST_BUILD%\ps2_backend\ps2_backend_llvm_cli.exe"
if not defined PS2_CPP23_CLI set "PS2_CPP23_CLI=%CD%\build-ps2-backend-llvm\ps2_backend\ps2_backend_llvm_cli.exe"
if not defined PS2_CPP23_COMPILER if defined PS2_CPP23_SDK set "PS2_CPP23_COMPILER=%PS2_CPP23_SDK%\bin\clang++.exe"
if not defined PS2_CPP23_COMPILER (
    echo ERROR: Set PS2_CPP23_COMPILER to the absolute LLVM SDK clang++.exe path.
    exit /b 2
)
if not exist "%PS2_CPP23_CLI%" (
    echo ERROR: Native LLVM backend not built: "%PS2_CPP23_CLI%"
    exit /b 1
)
if not exist "%PS2_CPP23_COMPILER%" (
    echo ERROR: LLVM C++ driver not found: "%PS2_CPP23_COMPILER%"
    exit /b 1
)
if not exist "%SETTINGS%" (
    echo ERROR: Typed replay settings not found: "%SETTINGS%"
    exit /b 1
)
if not defined VCToolsInstallDir (
    echo ERROR: Run from a Visual Studio x64 developer command prompt.
    exit /b 1
)

rem Only archive a session created by this invocation; never package an
rem old session after the backend refuses a reused destination.
if exist "%SESSION%" (
    echo ERROR: Session destination must be fresh: "%SESSION%"
    exit /b 1
)
if not defined PS2_CPP23_ARCHIVE set "PS2_CPP23_ARCHIVE=1"
if not "%PS2_CPP23_ARCHIVE%"=="0" if not "%PS2_CPP23_ARCHIVE%"=="1" (
    echo ERROR: PS2_CPP23_ARCHIVE must be 0 or 1.
    exit /b 2
)
if "%PS2_CPP23_ARCHIVE%"=="1" if exist "%SESSION%.zip" (
    echo ERROR: Evidence archive already exists: "%SESSION%.zip"
    exit /b 1
)

rem The backend owns generation/session admission and creates the fresh
rem session directory. Its parent must already exist. Runtime options,
rem presentation, controller and card settings come from SETTINGS_JSON,
rem not inherited PS2_* environment overrides.
"%PS2_CPP23_CLI%" run-disc-config-stream "%CD%" "%PS2_DISC_ROOT%" "%PS2_CPP23_BUILD%" "%PS2_CPP23_CONFIG%" "%CD%\r5900" "%CD%\tools_r5900" "%PS2_CPP23_COMPILER%" "%SESSION%" "%SETTINGS%" "%PROFILE%" "%WORKERS%" "%MISS_BUDGET%"
set "REPLAY_RESULT=%ERRORLEVEL%"
if "%PS2_CPP23_ARCHIVE%"=="0" exit /b %REPLAY_RESULT%
if not exist "%SESSION%\." exit /b %REPLAY_RESULT%
call "%~dp0archive_ps2_evidence.bat" "%SESSION%"
if errorlevel 1 (
    echo ERROR: Evidence ZIP failed; original session retained: "%SESSION%"
    if "%REPLAY_RESULT%"=="0" exit /b 1
)
exit /b %REPLAY_RESULT%

:usage
echo Usage: run_ps2_game_cpp23.bat SETTINGS_JSON FRESH_SESSION [PROFILE [WORKERS [MISS_BUDGET]]]
echo Also: run_ps2_game.bat --cpp23 SETTINGS_JSON FRESH_SESSION [PROFILE [WORKERS [MISS_BUDGET]]]
echo PROFILE defaults to auto: 5 for P40, otherwise 0.
echo A sibling FRESH_SESSION.zip is created after replay; PS2_CPP23_ARCHIVE=0 disables it.
echo Configure PS2_CPP23_COMPILER and, if needed, PS2_CPP23_CLI, PS2_CPP23_BUILD, PS2_CPP23_CONFIG, PS2_DISC_ROOT.
exit /b 2
