# Native C++23 retail qualification

Target: Super Dragon Ball Z (USA), SLUS_214.42 / DE2DF62D.
Hosted implementation verification passed at 99faafe. This exercise checks
the remaining real-disc and Windows graphical behavior, not every synthetic
fixture again. Keep the legacy path available. Use a fresh evidence directory
for each attempt; do not delete or overwrite existing guest caches, VU1
inventories or memory cards. Do not continue past a failed host build.

## 1. Prepare the unified host

From a Visual Studio x64 developer command prompt:

```bat
cd /d C:\Dev\MIPS-To-LLVM-IR-To-C
git switch feature/cpp23-backend
git pull --ff-only
git submodule update --init --recursive
set "PS2_CPP23_SDK=C:\Dev\llvm-sdk-22"
set "PS2_CPP23_HOST_BUILD=%CD%\build-ps2-native"
set "PS2_CPP23_BUILD=%PS2_CPP23_HOST_BUILD%\r5900"
set "PS2_CPP23_CLI=%PS2_CPP23_HOST_BUILD%\ps2_backend\ps2_backend_llvm_cli.exe"
set "PS2_CPP23_COMPILER=%PS2_CPP23_SDK%\bin\clang++.exe"
set "PS2_CPP23_CONFIG=Release"
set "PS2_DISC_ROOT=%CD%\PS2_GAME"
set "PATH=%PS2_CPP23_SDK%\bin;%PATH%"
set "VU1_MANIFEST=%CD%\generated\SLUS_214.42_DE2DF62D\vu1\static\vu1-objects.cmake"
if exist "%VU1_MANIFEST%" (call scripts_r5900\build_ps2_cpp23.bat "%VU1_MANIFEST%") else (call scripts_r5900\build_ps2_cpp23.bat)
```

Stop if the build fails. The host is built with Python discovery disabled.
The existing canonical static VU1 inventory is selected if present; otherwise
the capture-only runner is built. Do not force admission of an incompatible
legacy manifest. Existing canonical IOP modules may be selected by P40.

## 2. Unpatched P40

Run the commands below only after a successful build. Choose a new evidence
parent if it already exists. P40 profile 5 is selected automatically, native
discovery budget 128, 40M dispatches and 600-second guest session limit.
Memory-card writes are discarded. Input is manual; use a controller to
reach a match. Both attempts use the same settings; the first may reuse an
already prepared SDK cache, so do not describe it as cold unless evidenced.

```bat
mkdir runtime\cpp23-retail-b10
echo {"p40":{},"discard_card_writes":true,"runtime":{"runtime_idle_skip":"1"}}>runtime\cpp23-retail-b10\p40.json
set "PYTHONHOME=%CD%\runtime\cpp23-retail-b10\missing-python-home"
call scripts_r5900\run_ps2_game_cpp23.bat runtime\cpp23-retail-b10\p40.json runtime\cpp23-retail-b10\first auto 8 128
```

Play through menus into a match; check graphics, controller and speed.
Close the game normally or allow the bounded session to finish. Exit code
3 or 4 can represent a bounded guest stop; inspect the stopped report and
receipt rather than interpreting every nonzero exit as a crash. If first
run fails, retain all evidence and stop; no forced cache repair.

After a successful first run:

```bat
call scripts_r5900\run_ps2_game_cpp23.bat runtime\cpp23-retail-b10\p40.json runtime\cpp23-retail-b10\warm auto 8 128
```

Repeat the same gameplay exercise. Return first/warm runner.log, session.json
and runner-report.json (where present), plus any console error prior to
session creation. Note approximate gameplay speed, not merely menu speed.
These runs are not a deterministic benchmark or proof of performance parity.

## 3. Launcher and patch controls

Only after first/warm replay succeeds:

```bat
build-ps2-native\launcher\ps2_launcher.exe
```

- Enable C++23 replay (still opt-in), select SDK profile 5 and Full replay.
  For saved settings, verify disc, runner and ORC bridge paths:
  build-ps2-native/r5900/ee_game_runner.exe and
  build-ps2-native/ee_orc/ee_orc_native.dll.
- First test embedded unpatched playback, input, aspect and resizing,
  fullscreen, progress/output, and normal stop. Native launcher Full replay
  is not the P40 preset; do not compare its throughput directly.
- Test one already-known compatible patch selection via Hybrid JIT;
  check its expected gameplay effect, and toggle a live-eligible group
  only if the catalogue admits it. Check acknowledgement/active status.
  Preserve restart-only restrictions. Do not force historical retained pairs.
- Return the launcher session log and relevant native replay evidence under
  runtime/raylib-launcher, plus any visual or input issues.
- If testing card persistence, use a separate copy of a known card, never the
  primary save. Do not test destructive cache corruption on production data.

Clear PYTHONHOME when the native-only exercise ends. An invalid PYTHONHOME
is a useful smoke condition, not proof that the computer has no Python
installed. Hosted tests already cover cold/warm synthetic preparation,
recovery, static VU1 and IOP builders, patch admission and discovery. Further
retail tests should address only actual findings or uncovered acceptance
requirements. The native default remains unchanged pending approval.
