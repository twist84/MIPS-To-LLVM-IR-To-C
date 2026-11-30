# Windows x64 retail validation kit

Download the **retail-kit-windows-x64** artifact from a successful LLVM to C
foundation workflow, extract the artifact and then extract its inner ZIP into
a fresh directory. The kit includes the exact revision's headless runner,
EE recompiler, LLVM-to-C converter, tracked runtime sources and pinned offline
llvmlite wheel. It contains no retail game files, LLVM development SDK or
precompiled guest code.

Requirements: Windows x64, Python 3.12 x64, Clang 22.x with matching clang++
and lld-link and their resource/runtime files, Visual Studio x64 C++ build
tools and Windows SDK. Use the x64 Developer Command Prompt. CMake, Ninja,
LLVM headers/development libraries and Internet access are not needed for
the comparison. CI uses Clang 22.1.8.

```bat
py -3.12 run_retail_kit.py --clang "C:\Program Files\LLVM\bin\clang.exe" --self-test
py -3.12 run_retail_kit.py "C:\Dev\MIPS-To-LLVM-IR-To-C\PS2_GAME\SLUS_214.42" --disc "C:\Dev\MIPS-To-LLVM-IR-To-C\PS2_GAME" --out "C:\Dev\c23-retail-comparison" --max-dispatches 100000 --trace-every 16 --opt 2 --jobs 8
```

Use a fresh output directory outside the kit, disc and other inputs. Optional
`--memcard`, `--recording`, `--iop-aot` and `--vu1-aot` select identical
inputs for both arms. `--rtc` sets a fixed UTC epoch; `--timeout` and
`--compile-timeout` bound execution and compilation. The kit is headless,
and compares a fixed static EE inventory with identical IOP/VU1 native
captures or interpreter execution in both arms. It does not test live
expansion, presentation performance or the unified C23 IOP/VU1 bundle.
The final comparison JSON and each backend's logs, manifests, and binary
sizes are retained in the output. A failure is not a successful comparison.

The manifest verifies every packaged file against SHA-256 and records both
repository revisions. The CI artifact is the distribution trust anchor.
The launcher creates an offline temporary Python environment outside the
kit and verifies that the kit remains unchanged after replay.
