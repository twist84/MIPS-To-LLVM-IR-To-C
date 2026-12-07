# MIPS To LLVM IR To C

Shared LLVM IR infrastructure and an integrated build for the PlayStation
and PlayStation 2 recompilers.

| Location | Contents |
| --- | --- |
| [r5900](https://github.com/twist84/R5900-LLVM-IR) | R5900 Git submodule with the PS2 recompiler and runtime |
| [r3000a](https://github.com/twist84/R3000A-LLVM-IR) | R3000A Git submodule with the PlayStation prototype and CLI |
| [llvm_to_c/](llvm_to_c/) | Optional architecture-independent LLVM IR-to-C foundation |
| [ps2_backend/](ps2_backend/) | Native C++23 PS2 preparation, compilation, patching, recovery and supervision |
| [launcher/](launcher/) | Windows raylib frontend for the native backend |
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

## Windows native launcher

Install the LLVM 22 development SDK, CMake and Ninja, and use an x64
Visual Studio developer command prompt. From the workspace root:

```bat
set "PS2_CPP23_SDK=C:\Dev\llvm-sdk-22"
call scripts_r5900\build_ps2_cpp23.bat
build-ps2-native\launcher\ps2_launcher.exe
```

The launcher requires the C++23 backend and SDK emitter; there is no Python
interpreter field or backend switch. The integrated build provisions the
pinned WebGPU/raylib dependencies and builds the host tools without Python.
If a verified static VU1 inventory already exists, pass its
`vu1-objects.cmake` as the optional bootstrap argument. Use the same compiler
environment for subsequent cache admission. See the
[launcher guide](docs/native-raylib-launcher.md) and
[backend commands](ps2_backend/README.md).

The separate Python-based batch entry point is retained for legacy and
development workflows:

```bat
scripts_r5900\build.bat --test
scripts_r5900\run_ps2_game.bat --p40
```

The legacy `--p40` preset fast-forwards the current branch and updates its
pinned submodules before building and launching. For native typed replay,
use `scripts_r5900\run_ps2_game_cpp23.bat SETTINGS_JSON FRESH_SESSION`
(with an existing parent directory); this does not implicitly build or update
the checkout.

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

The parent workspace shares one canonical guest IR inventory per ELF identity,
with separately authenticated native generations and retained legacy artifacts:

```text
build/                         Legacy host build
build-ps2-native/              Unified native host build (default)
generated/<ELF_NAME>_<CRC>/
    elf-identity.json          Full SHA-256 collision guard
    ee/
        ir/                    Canonical guest LLVM IR and provenance
        native-sdk/
            profile-0/         Separate immutable generations for SDK profiles 0–5
                native-active.json
                generation-N/  Authenticated batch and linked guest library
            ...
        objects/               Retained legacy native objects (if present)
        game-translated.dll    Retained legacy guest library (if present)
        translation-cache.json
    vu1/
        capture/               Captured microprograms, including new misses
        static/                One static VU1 IR/object inventory and CMake manifest
    iop/
        capture/               Captured linked IRX modules
        aot/                   IOP native modules and build receipts
runtime/                       Persistent user data and session diagnostics
    memcards/                  Shared raw PS2 memory card images
    patches/                   Shared user PNACH definitions
    <ELF_NAME>_<CRC>/
        elf-identity.json      Independent full SHA-256 collision guard
        recovery/              Known-entry receipts and recovery backups
    raylib-launcher/           Native launcher logs and per-session evidence
```

The full uppercase ELF filename (including its extension) and eight uppercase
hexadecimal digits form the game key using PCSX2's checksum: XOR all complete
little-endian 32-bit words, ignoring trailing bytes. Full SHA-256 identity
markers prevent checksum collisions from sharing a cache. All six native SDK
profiles share the canonical IR; each profile owns its own active pointer and
immutable generations. Legacy `PS2_EE_OPT` behaviour remains confined to the
legacy workflow. Do not delete or manually relocate caches to resolve a
provenance refusal; use explicit native recovery with verified inputs.

Memory cards and PNACH definitions remain shared user data. Native Full replay
uses the configured card (typed P40 can select the existing slot-1 card);
do not assume card writes are discarded during ordinary GUI play. The Patches
tab inspects the current CRC-matched PNACH and supports authenticated Hybrid JIT,
Sparse AOT and Authenticated modes within their admission restrictions.
See [patch support](docs/ps2-patches.md). Existing legacy optimized pairs are
not automatically imported. Preserve `runtime/` and existing generations
when rebuilding tools.

The native SDK CLI also provides `build-vu1-static` and `build-iop-aot`
from authenticated captures. See the [backend README](ps2_backend/README.md)
for arguments, fresh output paths and runner configuration. Python AOT
builder scripts remain separate development/legacy alternatives.

## Game-independent runtime configuration

Generic runtime environment variables now use the `PS2_` prefix, including `PS2_EE_OPT`, `PS2_VU1_AOT`, `PS2_IOP_AOT`, `PS2_MEMCARD` and the profiling flags. The old title-prefixed variables are not supported. Normal launch selects the ELF from `SYSTEM.CNF`, not a hard-coded game serial. The native renderer has a generic PlayStation 2 window title and diagnostic archives use the ELF identity. Matched replays accept `--branch-pc` for optional title-specific branch evidence; no particular game address is sampled by default. Historical SDBZ regression scripts, fixtures and upstream source attributions retain their names because they describe actual game-specific evidence. Set `PS2_DIAGNOSTIC_PROFILE=sdbz-us` explicitly to enable the historical read-only SDBZ probes; ordinary runs leave them disabled.

Run `python tools_r5900/audit_title_coupling.py` to list tracked game-specific references across the parent and its submodules. Use `--check` to reject obsolete title-prefixed configuration names in executable source, tooling, and the parent README.
