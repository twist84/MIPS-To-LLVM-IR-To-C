@echo off
setlocal

cd /d "%~dp0.."
call "%~dp0build.bat" --cdvd
if errorlevel 1 exit /b %errorlevel%

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSINSTALL=%%I"
if not defined VSINSTALL (
    echo ERROR: Visual Studio C++ tools were not found.
    exit /b 1
)
call "%VSINSTALL%\VC\Auxiliary\Build\vcvars64.bat"
if errorlevel 1 exit /b %errorlevel%

set "CXX=C:\Program Files\LLVM\bin\clang++.exe"
if not exist "%CXX%" (
    echo ERROR: LLVM clang++.exe was not found at %CXX%.
    exit /b 1
)

set "SDBZ_IOP_ROM0=%CD%\build\openps2bios\rom0.bin"
set "SDBZ_ISO=D:\Games\PS2_ISO\Super Dragon Ball Z (USA).iso"
set "GAME_KEY="
for /f "usebackq delims=" %%I in (`python "tools_r5900\r5900_layout.py" "PS2_GAME\SLUS_214.42" --claim`) do set "GAME_KEY=%%I"
if not defined GAME_KEY exit /b 1
set "SDBZ_WORK=generated\%GAME_KEY%\ee"
set "SESSION_DIR=runtime\%GAME_KEY%\cdvd"
rem OpenPS2BIOS scans the real IOPRP image after the RESET command before
rem it publishes BOOTEND. The general 256-poll diagnostic is intentionally
rem short, but cuts off that legitimate firmware work.
if not defined SIF_POLL_LIMIT set "SIF_POLL_LIMIT=2048"
echo IOP SMFLAG poll diagnostic limit: %SIF_POLL_LIMIT%
set "TRACE_FLAG="
if "%SDBZ_TRACE%"=="1" (
    set "TRACE_FLAG=--trace"
    echo Native EE syscall/thread trace enabled.
)
if not exist "%SESSION_DIR%" mkdir "%SESSION_DIR%"
python tools_r5900\prepare_runtime_cache.py PS2_GAME\SLUS_214.42 --work-dir "%SDBZ_WORK%" --emit-opt=0 --emit-jobs=8
if errorlevel 1 exit /b 1

del /q "%SESSION_DIR%\run.log" 2>nul
set "RUN_RESULT=1"
rem A fresh runtime fingerprint starts with only the entry function.  Give the
rem chunked auto-expander enough bounded replays to rebuild its reachable
rem native call frontier before reporting the next genuine runtime boundary.
for /l %%P in (1,1,32) do call :run_pass %%P
goto show_result

:run_pass
if "%RUN_RESULT%"=="0" exit /b 0
set "RECOMPILE_FLAG=--no-recompile"
set "PASS_KIND=cached expansion"
echo ==== %PASS_KIND% pass %1 ==== >> "%SESSION_DIR%\run.log"
python tools_r5900\run_game.py PS2_GAME\SLUS_214.42 ^
    --work-dir="%SDBZ_WORK%" ^
    --report="%SESSION_DIR%\first-boot.json" ^
    --build-dir=build ^
    --config=Release ^
    --hle-startup ^
    --kseg-ram ^
    --emit-jobs=8 ^
    --emit-opt=0 ^
    --max-dispatches=100000 ^
    --loop-budget=1000000 ^
    --sif-poll-limit=%SIF_POLL_LIMIT% ^
    --timeout-seconds=120 ^
    --auto-expand=128 %TRACE_FLAG% ^
    %RECOMPILE_FLAG% ^
    --disc-image="%SDBZ_ISO%" >> "%SESSION_DIR%\run.log" 2>&1
set "RUN_RESULT=%errorlevel%"
exit /b 0

:show_result

type "%SESSION_DIR%\run.log"
echo run_game exit code: %RUN_RESULT%
exit /b %RUN_RESULT%
