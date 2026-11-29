# MIPS To LLVM IR To C

Shared LLVM IR infrastructure and an integrated build for the PlayStation
and PlayStation 2 recompilers.

| Location | Contents |
| --- | --- |
| [r5900](https://github.com/twist84/R5900-LLVM-IR) | R5900 Git submodule with the PS2 recompiler and runtime |
| [r3000a](https://github.com/twist84/R3000A-LLVM-IR) | R3000A Git submodule with the PlayStation prototype and CLI |
| [common/](common/) | Shared LLVM IR lifter, host PCM output, and Win32 window backend |
| [scripts_r5900/](scripts_r5900/) | PS2 build and launch entry points |
| [tests_r5900/](tests_r5900/) | PS2 regression and hardware tests |
| [tools_r5900/](tools_r5900/) | PS2 host tools, cache recovery, and profiling |

Clone with both pinned submodules:

```sh
git clone --recurse-submodules https://github.com/twist84/MIPS-To-LLVM-IR-To-C.git
cd MIPS-To-LLVM-IR-To-C
```

In an existing checkout, run `git submodule update --init --recursive`
after pulling. The PS2 launch scripts use the parent checkout as their
working directory. Put `PS2_GAME` at the parent root, or set
`SDBZ_DISC_ROOT` to the existing extracted disc directory.

On Windows:

```bat
scripts_r5900\build.bat --test
scripts_r5900\run_ps2_game.bat --p40
```

On POSIX, run `./scripts_r5900/build.sh`. These scripts configure the
R5900 source submodule in the parent's `build/` directory and use the
parent-owned tests, tools and shared sources. Keep the PS2 build/cache
directory separate from an integrated build of both architectures:

```sh
cmake -S . -B build-integrated -DCMAKE_BUILD_TYPE=Release
cmake --build build-integrated --parallel
ctest --test-dir build-integrated --output-on-failure
```

Use `-DMIPS_BUILD_R3000A=OFF` for PS2 only or
`-DMIPS_BUILD_R5900=OFF` for PlayStation only. Do not reuse a CMake cache
configured against a different source directory.

Standalone child builds retain their local test and tool directories and
fetch a pinned copy of `common/` from this repository. Parent builds
select the relocated copies instead.

## Continuous integration

The parent owns full R5900 validation: seven CTest shards, SIF DMA, native WebGPU, original ps2autotests, OpenPS2BIOS, console timing and the manual PCSX2 differential. It also builds R3000A independently and checks the combined architecture build. Both submodules retain their standalone compilation checks; the parent pins their tested source revisions.
