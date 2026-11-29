# MIPS To LLVM IR To C

Shared LLVM IR infrastructure and an integrated build for the PlayStation
and PlayStation 2 recompilers.

| Location | Contents |
| --- | --- |
| [r5900](https://github.com/twist84/R5900-LLVM-IR) | R5900 Git submodule with the PS2 recompiler, runtime, tests, tooling, and PS2 workflows |
| [r3000a](https://github.com/twist84/R3000A-LLVM-IR) | R3000A Git submodule with the PlayStation prototype and CLI |
| [common/](common/) | Shared instruction lowering and LLVM IR emitter used by the PS2 IOP and the PlayStation prototype |

Clone with both pinned submodules and build:

```sh
git clone --recurse-submodules https://github.com/twist84/MIPS-To-LLVM-IR-To-C.git
cd MIPS-To-LLVM-IR-To-C
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

In an existing checkout, run `git submodule update --init --recursive` after
pulling. Use a fresh build directory for the integrated build if you have an
existing PS2 CMake cache.

Use `-DMIPS_BUILD_R3000A=OFF` for PS2 only or `-DMIPS_BUILD_R5900=OFF` for
PlayStation only. The PS2 launch scripts now live in `r5900/scripts/`.
They use the R5900 checkout as their working directory. Place the disc folder
in `r5900/PS2_GAME` or point `SDBZ_DISC_ROOT` at the existing disc folder.

Standalone child builds fetch a pinned copy of `common/` from this repository.
The integrated build uses the shared sources in the current parent checkout.
