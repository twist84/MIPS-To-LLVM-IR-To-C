# MIPS To LLVM IR To C

Shared LLVM IR infrastructure and an integrated build for the PlayStation
and PlayStation 2 recompilers.

| Location | Contents |
| --- | --- |
| [r5900](https://github.com/twist84/R5900-LLVM-IR) | R5900 Git submodule with the PS2 recompiler and runtime |
| [r3000a](https://github.com/twist84/R3000A-LLVM-IR) | R3000A Git submodule with the PlayStation prototype and CLI |
| [llvm_to_c/](llvm_to_c/) | Optional architecture-independent LLVM IR-to-C foundation |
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
`PS2_DISC_ROOT` to an existing extracted disc directory containing
`SYSTEM.CNF`. The launcher reads its `BOOT2` entry to choose the ELF.

On Windows:

```bat
scripts_r5900\build.bat --test
scripts_r5900\run_ps2_game.bat --p40
```

The `--p40` preset fast-forwards the current branch and updates its
pinned submodules before building and launching.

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

## Local generated and runtime output

The parent workspace uses a single active generated inventory:

```text
build/                         Host CMake/Ninja tools and dependencies
generated/<ELF_NAME>_<CRC>/
    elf-identity.json          Full SHA-256 collision guard
    ee/
        ir/                    One guest LLVM IR inventory
        objects/               One native optimisation/target inventory
        game-translated.dll    Active native guest library (platform-specific suffix)
        translation-cache.json
    vu1/
        capture/               Captured microprograms, including new misses
        static/                One static VU1 IR/object inventory and CMake manifest
    iop/
        capture/               Captured linked IRX modules
        aot/                   IOP native modules and build receipts
runtime/                       Persistent user data and session diagnostics
    memcards/                  Shared raw PS2 memory card images
    patches/                   Shared patch definitions (inspection only)
    <ELF_NAME>_<CRC>/
        elf-identity.json      Independent full SHA-256 collision guard
        recovery/              Known-entry receipts and recovery backups
```

The normal launcher uses `generated/<ELF_NAME>_<CRC>/ee` for all optimisation levels. The full uppercase ELF filename (including the extension) is followed by eight uppercase hexadecimal digits using PCSX2's ELF checksum: XOR all complete little-endian 32-bit words, ignoring trailing bytes. SHA-256 in `elf-identity.json` prevents collisions from sharing an inventory. Generated code and game-specific session output are isolated by the same identity; memory cards and patch definitions are shared. Switching `PS2_EE_OPT` validates the existing guest IR and replaces incompatible objects in place; it never creates O0/O1/O2/O3/IR-O2/O2-native copies. A cold `--full --overwrite-ir --p40` creates the selected cache directly. Existing legacy `build/ps2-game-hle` or VU1 versioned directories are neither imported automatically nor deleted. Explicit experiment tools may still use separate output directories. Preserve old directories until a fresh run succeeds; do not move old cache metadata by hand because its paths and hashes must agree.

The launcher creates shared `runtime/memcards/` and `runtime/patches/` directories on the first real launch. Place an existing 8,650,752-byte raw PS2 memory card at `runtime/memcards/slot1.ps2` to mount it automatically in slot 1; an explicit `PS2_MEMCARD` path takes precedence. No blank card is created and the existing discard-write policy during expansion/replays is unchanged. `runtime/patches/` is reserved for user-authored patch files, which can be named by PCSX2 checksum (for example `12345678.pnach`); [P1 patch inspection](docs/ps2-patches.md) can parse and select supported PNACH groups without changing the ELF or cache; the launcher does not apply patches yet. Any future compiled patch artifacts belong under `generated/`, not in this user data directory. Preserve `runtime/` when cleaning generated files or rebuilding host tools.

To build the default static VU1 inventory from the canonical captures:

```bat
cmake --build build --target vu1_recomp --config Release
python tools_r5900\build_vu1_aot.py --march native --jobs 8
```

The next launcher configuration links the static manifest automatically. An empty capture inventory uses the interpreter until native VU1 code is built. Explicit `--package-set --match-inventory --out ...` remains available for controlled packaging experiments. Use `python tools_r5900\build_iop_aot.py --bootstrap` to publish IOP AOT from the canonical IOP capture directory. Capture IOP modules by enabling the GUI capture option or setting `PS2_IOP_AOT_CAPTURE` to `generated\<ELF_NAME>_<CRC>\iop\capture`.

## Game-independent runtime configuration

Generic runtime environment variables now use the `PS2_` prefix, including `PS2_EE_OPT`, `PS2_VU1_AOT`, `PS2_IOP_AOT`, `PS2_MEMCARD` and the profiling flags. The old title-prefixed variables are not supported. Normal launch selects the ELF from `SYSTEM.CNF`, not a hard-coded game serial. The native renderer has a generic PlayStation 2 window title and diagnostic archives use the ELF identity. Matched replays accept `--branch-pc` for optional title-specific branch evidence; no particular game address is sampled by default. Historical SDBZ regression scripts, fixtures and upstream source attributions retain their names because they describe actual game-specific evidence. Set `PS2_DIAGNOSTIC_PROFILE=sdbz-us` explicitly to enable the historical read-only SDBZ probes; ordinary runs leave them disabled.

Run `python tools_r5900/audit_title_coupling.py` to list tracked game-specific references across the parent and its submodules. Use `--check` to reject obsolete title-prefixed configuration names in executable source, tooling, and the parent README.
