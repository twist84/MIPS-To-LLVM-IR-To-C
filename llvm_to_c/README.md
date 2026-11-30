# LLVM IR to C

An architecture-independent, optional backend in the parent project. The
existing LLVM-native pipeline remains the default. R3000A is not a prerequisite;
the first architectural integration target is the existing PS2 IOP lifter.

## Foundation

- Read LLVM textual IR and bitcode through LLVM's parser and verifier.
- Inventory definitions, declarations, globals, opcodes, and call categories.
- Emit deterministic C23 for a strict scalar subset: i1/i8/i16/i32/i64/i128,
  integer add/sub/mul, bitwise operations, shifts, integer comparisons,
  truncation/extension, select, branches, switches, PHIs and returns.
- Use unsigned representations and explicit narrowing to avoid C signed
  overflow and arithmetic-shift implementation dependencies.
- PHI assignments use per-edge staging to preserve parallel copies.
- Opaque address-space-zero data pointers, fixed entry-block scalar allocas,
  scalar loads/stores using memcpy, scalar and nested unpacked struct/array
  GEP using LLVM DataLayout offsets and signed indices, pointer equality,
  select, and PHI.
- Direct calls (including forward declarations and external symbols), indirect
  host callbacks with scalar/pointer C ABI, and signed/unsigned division and
  remainder. Signed arithmetic uses unsigned magnitudes to avoid C overflow.
- Signed add/sub overflow intrinsics with scalar integer results and direct
  extractvalue consumers; unsigned arithmetic and sign-bit overflow tests.
- Private immutable globals with scalar, array and unpacked struct constant
  initializers, including data and function address relocations. Generated
  aggregate size and field-offset assertions preserve the host layout.
- General SSA structure and fixed array values, including nested constants,
  insertvalue/extractvalue, select, parallel PHI copies and direct internal
  aggregate arguments and returns. SSA arrays use assignable C wrappers.
  Poison/undef constructor seeds are refined to zero in untouched fields;
  arbitrary poison/undef operands and freeze remain unsupported.
  SSA representations are not memory layouts or external ABI types.
- Scalar llvm.ctlz for all supported integer widths, with defined zero
  returning the width. Zero with the poison flag set is outside the
  defined-result contract; the C helper deterministically returns the width.
- Fixed 128-bit integer vectors (16x8, 8x16, 4x32, 2x64), represented
  as assignable C23 structs. Supports lane constants, insertion/extraction,
  bitcasts among these vectors and i128, memory transfers, integer binary
  operations and signed/unsigned min/max intrinsics. Out-of-range lane
  indices and unspecified constructor lanes are refined deterministically.
  Also supports lane comparisons, boolean mask SSA, lane-wise selects,
  integer vector casts, shuffles and signed/unsigned saturating add/sub.
  Narrower SSA vectors are supported for 2/4/8/16 lanes up to 128 bits;
  full 128-bit vectors support memory transfers and ordinary bitcasts;
  supported 256-bit integer vectors also support memory transfers when
  LLVM store and allocation sizes match their lane storage.
  No public vector ABI or packed boolean mask memory representation.
  VU-shaped SSA additionally supports four binary32 lanes (raw bits),
  four i64 lanes, eight i32 lanes, scalar i4 with masked writes, mask/i4 bitcasts,
  vector integer/float conversions, abs, ctlz and OR reduction.
  Fixed aggregate allocas use LLVM layout in aligned byte storage;
  zero-initializer stores to fixed integer arrays use layout-checked
  byte clearing, including nested arrays. Other aggregate loads and
  stores remain unsupported. Scalar i1 memory uses
  explicit byte loads/stores and low-bit normalization rather than
  copying arbitrary bytes into C bool objects.
- Scalar IEEE binary32 SSA bit patterns, float/i32 bitcasts, and fptosi
  to supported scalar integer widths. The conversion uses unsigned integer
  arithmetic and truncation toward zero; out-of-domain LLVM poison inputs
  return zero as a deterministic refinement. Floating-point host ABIs and
  floating-point arithmetic remain unsupported. Signed and unsigned scalar
  integer to binary32 conversions use round-to-nearest, ties-to-even with
  explicit significand rounding and no host floating-point operations.
- Preserve explicit DLL export annotations on external definitions.
- Enforce a little-endian integral 64-bit pointer data layout and compatible
  C ABI. Memory operations use scalar storage sizes checked against LLVM.
- Refuse unsupported instructions, operands, and ABI constructs. No partial
  translation is published on semantic rejection.

The current contract is defined LLVM execution on compatible C targets.
Poison/undef/freeze semantics, packed GEP, unsupported vector GEP layouts, dynamic allocas,
volatile/atomic operations, nonzero address spaces, pointer/integer casts,
variadic and special calling conventions, other intrinsics, mutable/external globals, general constant expressions,
general floating-point arithmetic and conversions,
other vector shapes and operations, other integer widths, aggregate memory transfers, external or
address-taken aggregate ABI, by-value i128 function/callback ABI,
and public i1 function definitions/declarations are
not implemented. Direct and indirect i8/i16 calls use the conventional x64
low-bit C ABI. LLVM i1 SSA values use native C23 bool, with explicit
low-bit masking for modulo-2 arithmetic and truncation. Indirect i1 arguments
require zeroext; returns from a compatible C bool callback are supported.
Narrow unsigned zeroext ABI attributes are supported; other ABI attributes
remain rejected.
Indirect calls require compatible host function/data pointer representations.
The defined-domain contract excludes division by zero and signed division overflow. Scalar i1 memory uses explicit byte normalization. The
initial pointer representation targets conventional flat 64-bit little-endian
host ABIs, not arbitrary LLVM targets. Do not use this backend for retail
execution yet. LLVM flags can constrain the defined domain; this initial
backend does not diagnose poison produced dynamically on out-of-domain
inputs. Input must not depend on ignored target-specific function attributes.

## Build

Requires a full LLVM development SDK (LLVM 22.x; the ordinary compiler-only
distribution is insufficient), C++23 and CMake 4.5.1.

```sh
cmake -S . -B build-llvm-to-c -DMIPS_BUILD_R5900=OFF -DMIPS_BUILD_R3000A=OFF \
  -DMIPS_BUILD_LLVM_TO_C=ON -DLLVM_DIR=/path/to/lib/cmake/llvm
cmake --build build-llvm-to-c --config Release
ctest --test-dir build-llvm-to-c -C Release --output-on-failure
```

Generated C requires C23 (Clang 22.x is the validated compiler).
The differential tests require Clang 22.x and Python. Set
MIPS_LLVM_TO_C_TESTS=OFF only for standalone builds without test tools.
CI always enables and runs the tests.
The optional converter does not change the existing CPU submodule build
or require either CPU checkout.

```sh
llvm_to_c input.ll output.c
llvm_to_c --inventory input.ll another.bc
```

On rejection the CLI leaves any existing output unchanged. Inventory accepts
multiple verified modules and reports sorted tab-separated aggregate counts.
For large generated inventories, pass bounded batches and aggregate counts.

## Validation and next work

The standalone differential test compiles identical synthetic IR directly
with Clang and through generated C at O0/O2; it checks wraparound, signed
comparisons, arithmetic shifts, narrow conversions, cyclic PHI copies,
unaligned scalar accesses, pointer round trips and negative GEP offsets.
A separate fixture uses the real shared IOP lifter to exercise inventory
and executes it directly through LLVM and generated C at O0/O2. The fixture
compares 3072 combinations for each of the monolithic and split-region forms of entry PCs, budgets, operands, RAM/mirror/MMIO
addresses, and callback success/failure. Its canonical transcript records GPRs,
HI/LO, exit reason, retirement count, resume/delay state, callback traces,
RAM hash and modified bytes. A mirrored ABI layout is statically checked;
this is a standalone synthetic test, not full runtime integration. Split
regions and their dispatcher are translated as separate C translation units;
comparison is against the corresponding split LLVM execution. Linux CI also
loads both complete AOT shared libraries, checks registration descriptors,
and calls their relocated entry pointers. Windows export support is emitted
but Windows DLL loading is not yet validated.

Each implementation batch must pass the LLVM to C foundation CI workflow
before further development. Other runtime workflows are not stage gates for
this opt-in backend. The converter remains opt-in, so ordinary builds
do not need the LLVM development SDK.

## IOP AOT tool integration

Use the existing capture pipeline with an explicitly selected converter:

```sh
python tools_r5900/build_iop_aot.py --build-dir build --capture CAPTURE \\
  --out FRESH_OUTPUT --llvm-to-c /path/to/llvm_to_c --clang clang-22 --opt 2
```

The default is still direct LLVM compilation. Both monolithic and ordinary
split builds use the same IR, filenames and registration ABI; C is retained
in `FRESH_OUTPUT/c/`. C output is staged and only published after all
libraries link. Existing output, bootstrap, region-cache reuse and experimental
compact-router/helper/chain rewrites are intentionally rejected for this
backend until independently validated. C DLLs use the normal host CRT for
memcpy instead of the freestanding LLVM DLL linker options.

The EE inventory CI stage builds existing scalar, control-flow, checked
arithmetic, MMI and COP1 fixtures using the production R5900 emitter.
It verifies every module, records opcode/type/GEP/alloca counts and the first
conversion rejection, and uploads the IR and JSON report. Scalar, control, checked ADD/DADD, COP1 equality, ADD, MUL, DIV, RSQRT
and matrix-chain fixtures must translate and compile as C, along with both
MMI inventory modules and CVT.W. The expanded inventory covers all 37
COP1 fixture modes plus the six original non-COP1 modules. All 43 established EE modules are mandatory.
Every COP1 module is included in
differential execution against the same production ee_core library and real
CPU/runtime headers, with 1024 input/observation cases per module and three
comparisons per case at native LLVM and C O0/O2, including
GPR halves, COP0 exception state, COP1 state, counters, trace entries and
timing observer rejection. The two MMI emitter optimization variants use
packed signed/unsigned boundary patterns in both source GPR halves, with
independent checks for logical operations, aliasing and the skipped branch
path, in addition to complete architectural transcript comparisons.
This tests synthetic fixtures, not the full EE dispatcher or retail games.
The vector-unit inventory adds 50 VU0 macro, transfer, branch, and
quadword-memory fixtures and 13 VU1 microprogram fixtures. The latter
cover integer execution, memory wrap, stores, direct/indirect branches,
accumulator operations, conversions, flags, Q and random-register state.
The existing VU1 fixture emits a canonical interpreter transcript including
all 16 KiB of data memory, which is retained beside its IR. Separate EE,
VU0 and VU1 coverage and first-blocker maps are recorded in inventory.json.
All 106 EE/VU0/VU1 modules are mandatory for translation and compilation;
The EE execution gate includes all 43 established EE and 50 VU0 modules.
The VU0 cases use the real CPU/runtime/VU0 state types and bounded EE
RAM, with deterministic host synchronization and control callback
success/failure, both branch predicates and aligned/misaligned quadword
transfers. The transcripts include VU0 architectural and pipeline fields,
callback ordering and arguments, complete bounded EE RAM, VU0 memory
fingerprints and the existing EE architectural/trace fields. Each module
has 1024 directed inputs at native LLVM and C O0/O2 (51,200 VU0 cases,
153,600 comparisons). These callbacks test ABI and failure propagation;
they are not an implementation of a VU0 micro-engine.
The VU1 execution gate compiles each of the 13 identical emitted programs
directly with Clang and through generated C23, at O0 and O3. Each of the
52 isolated executions must match the existing interpreter transcript
(16,544 state/data fields), with 39 additional comparisons against
native LLVM O0. It uses the existing fixture's initial VI/VF/ACC, scalar
registers, TOP/ITOP and complete data memory, and checks cycles, step
count, PC, flags and all data bytes. The generated code runs in separate
processes with execution and compilation timeouts; no llvmlite is required.
These are directed microprogram fixtures, not retail capture coverage
or a test of VU1 AOT packaging, callbacks or the full dispatcher.
## VU1 static AOT integration

Opt-in static guest program compilation uses the real capture/lift/package
pipeline and retains both packaged IR and generated C:

```sh
python tools_r5900/build_vu1_aot.py --build-dir build --capture CAPTURE \\
  --out FRESH_OUTPUT --static-only --llvm-to-c /path/to/llvm_to_c --clang clang-22
```

The static table is still compiled from the existing LLVM registration
module (address-only metadata, not guest execution). The receipt records
backend, converter digest, IR/C/object hashes and compiler flags.
The native default is unchanged; separate fresh C output is mandatory
and native static builds refuse to replace a C inventory. Unsupported
lifter captures retain their explicit interpreter-only classification;
a converter/compiler failure aborts the entire staged publication.
Profiling, dynamic packaging, cache reuse and Windows validation remain
follow-up work. Linux CI builds the production capture fixture and links
both native and generated-C static tables to the real runtime fixture,
which checks exact-code dispatch, rollback, EFU, PATH1 and worker parity.
## EE production object emission

The existing production emitter has a fresh-only opt-in C23 mode:

```sh
python tools_r5900/verify_ir.py 'IR/*.ll' --emit-dir=FRESH_C23 \
  --emit-opt=2 --llvm-to-c=/path/to/llvm_to_c --clang=clang-22
```

This initial object-emission gate keeps generated C and hashes in a separate
`objects-c23.json` receipt. Native emission rejects that directory. It does
not yet support the runtime cache or profiles 4/5;
native defaults are unchanged. Incremental compilation and append-only
compilation use an explicitly selected prior generation and a new destination:

```sh
python tools_r5900/verify_ir.py 'IR/*.ll' --emit-dir=NEXT_C23 \
  --emit-opt=2 --llvm-to-c=/path/to/llvm_to_c --clang=clang-22 \
  --incremental --reuse-c23=FRESH_C23
```

For append-only add `--append-only` and supply only new IR modules.
The previous generation stays intact; the new receipt records reuse
counts and its parent receipt digest. Every reused IR/C/object hash is
checked; normal incremental mode recompiles changed or corrupt entries,
while append-only refuses them. Converter/compiler, emitter, flags,
host triple, compiler resource path and selected environment are part
of the identity. The cache also fingerprints the preprocessed standard
headers and macros, host target data layout and in-tree EE runtime headers.
The linker checks the runtime header fingerprint and target layout before
accepting a C23 inventory. This is conservative header provenance, not a
complete fingerprint of every host SDK or runtime implementation file.
`--jobs=1..32` selects bounded independent worker processes; manifest order
is independent of completion order. CI compares serial/parallel object
bytes and exercises changed compiler headers and ABI mismatch refusal.
The same original LLVM IR is verified and passed to the converter, and all
objects are staged before publication.

The production linker also accepts the explicit C23 inventory on Linux:

```sh
python tools_r5900/link_native_objects.py IR/ee_functions.json FRESH_C23 \
  FRESH_LINK/game.so --backend=c23
```

A new output directory is required for transactional C23 linking. The
linker verifies the original IR, generated C and object digests and
preserves the existing registration and dispatcher. Native link remains
the default, and cross-backend output replacement is refused. Runtime
cache reuse, Windows linking and ALU certificate integration are deferred.
CI uses the actual EE ELF recompiler, object emitter and linker, loads
the generated library, and exercises registration and bounded dispatch.

## ELF-specific C23 cache preparation and recovery

With a canonical, verified shared EE IR inventory already available:

```sh
python tools_r5900/prepare_c23_cache.py GAME.ELF \
  --ee-recomp build/r5900/ee_recomp --llvm-to-c /path/to/llvm_to_c \
  --clang clang-22 --emit-opt 2 --emit-jobs 8
```

The active generation is recorded under `generated/<ELF_CRC>/ee-c23/`,
separate from the native `ee/` tree. The full ELF SHA-256, PCSX2 CRC,
lowering fingerprints, metadata, object and link receipts, runtime
source fingerprints and toolchain identities are checked before activation.
Use `--check-active` for verification only or
`--recover-generation generation-NAME` to activate a previously built
generation only when it matches current source and toolchain identity.
A failed build or recovery never changes the previous active pointer.
This preparation tool does not reconstruct missing IR;
native IR recovery remains responsible for an existing damaged shared inventory. Old C23
generations are retained; pruning and Windows support remain deferred.

## C23 EE game runner

```sh
python tools_r5900/run_game.py GAME.ELF --build-dir build/r5900 \
  --functions=all --emit-opt=2 --llvm-to-c /path/to/llvm_to_c --clang clang-22
```

The existing runner prepares and loads the C23 EE library explicitly. A
cold directory publishes shared IR without emitting native LLVM objects;
an authenticated existing inventory is reused. `--no-recompile` verifies
the active C23 generation without building it. `--link-only` prepares the
library without executing it. Native LLVM remains the default. Linux,
O0–O3 and bounded execution are the first supported path. Live discovery
with `--auto-expand=N` reuses the existing hot replacement protocol,
strictly appends C23 objects, and publishes a complete immutable library
generation before resuming the existing process. Native LLVM overlays
are never used in this mode. The original toolchain identity and existing
IR hashes must stay fixed. A failed conversion retains the prior active
pointer, but the newly discovered authenticated IR may be ahead of it;
a subsequent successful preparation is required before warm reuse.
Explicit extra functions, replay expansion, Windows and profiles 4/5
are intentionally refused until separately integrated.
The foundation gate runs the actual game runner and compares architectural
stop reports from both backends.

## Unified C23 AOT runtime bundle

Build from explicit IOP and VU1 capture directories using the same converter
and Clang as EE. Use a fresh output separate from captures and builds:

```sh
python tools_r5900/prepare_c23_aot.py GAME.ELF \
  --iop-build build/r5900 --vu1-build build/r5900 \
  --iop-capture CAPTURE_IOP --vu1-capture CAPTURE_VU1 \
  --out generated/GAME_CRC/aot-c23 \
  --llvm-to-c /path/to/llvm_to_c --clang clang-22
```

Pass `--c23-aot-bundle generated/GAME_CRC/aot-c23` to `run_game.py`
alongside its C23 flags. The bundle includes a separately built headless
runner with static C23 VU1 programs and explicit C23 IOP libraries.
It authenticates ELF, toolchain, capture receipts and every published
artifact; incompatible or damaged bundles are refused before guest launch.
The existing runtime retains interpreter fallback for unmatched IOP/VU1
captures. EE-only selection does not automatically select an AOT bundle.
The foundation workflow captures relocated IOP code from a real
synthetic EE/IOP SIF handshake, builds both native LLVM and C23 AOT
libraries, and requires matching nonzero translated-entry/instruction
counts and architectural stop state. The existing boot-session wrapper
accepts the same explicit C23 flags and records backend and bundle digests
when replay provenance is requested. Graphics and Windows remain deferred.

## Complete emitted IR audit

```sh
python tools_r5900/audit_c23_inventory.py \
  --inventory ee=generated/GAME_CRC/ee/ir \
  --inventory iop=generated/GAME_CRC/aot-c23/iop/ir \
  --inventory vu1=generated/GAME_CRC/aot-c23/vu1/ir \
  --llvm-to-c /path/to/llvm_to_c --clang clang-22 \
  --out audit-c23 --opt 2 --jobs 8
```

This Linux diagnostic enumerates every .ll and .bc in the explicitly supplied
directories, retains source hashes, verified instruction/type counts, first
converter rejection, stage logs, timings, per-process peak RSS (GNU time),
generated C and comparable native/C23 object sizes. The native reference uses
the same Clang on original LLVM IR; it is not the llvmlite production profile.
Matched byte totals exclude failed modules. A failure is reported even when
other modules succeed; no failed conversion is compiled or used for dispatch.
The audit never publishes runtime caches. The workflow audits the complete
106-module emitted fixture inventory, not a retail ELF inventory.

For a cold production EE ELF comparison (including final linked libraries):

```sh
python tools_r5900/compare_ee_c23_inventory.py GAME.ELF \
  --ee-recomp build/r5900/ee_recomp --llvm-to-c /path/to/llvm_to_c \
  --clang clang-22 --out comparison-c23 --opt 2 --jobs 8
```

Runs full static discovery exactly once and independently emits complete
native llvmlite and C23 Clang object inventories, checking identical original
IR hashes and defined symbols. Both use the existing production linker.
The report includes discovery/emission/link timings, peak subprocess RSS,
object and library file/executable-section sizes and C source bytes.
All artifacts remain in a fresh diagnostic output, not the active game
cache. A failed stage is recorded and the comparison remains incomplete.
Full static discovery does not imply complete dynamic reachability.

Next: expand autotest and retail validation. Evaluate JuliaHubOSS
llvm-cbe (LLVM 22) separately as a reference, not an unreviewed dependency.
Windows SDK/ABI and C23-capable GCC validation remain follow-up work.
MSVC's native C frontend is not a baseline requirement; clang-cl or Clang
is the intended Windows C23 compiler. The C23 unsigned _BitInt(128) representation supports scalar i128 SSA,
constants, casts, integer arithmetic, comparisons and memory round trips.
The probe compares both native LLVM and generated C against a separate C
implementation at O0/O2. Wide by-value ABI remains deliberately rejected.
No game-specific semantics belong in this backend.

## Original autotests and fixed-inventory replay

Foundation #51 (commit 95d62841) matched all 55 original ps2autotests against
upstream revision 97469ffbed8631277b94e28d01dabd702aa97ef3 in both backends,
with 55/55 exact backend comparisons. This establishes EE transcript parity,
not full retail compatibility or all-C23 VU1/IOP coverage.

Stage 18C starts with a fixed-inventory replay: compile both libraries from
one physical discovery inventory, then execute both through the same runner.
Use a fresh output outside the extracted disc and capture directories:

```sh
python tools_r5900/compare_ee_c23_replay.py /path/to/GAME.ELF \
  --runner build/r5900/ee_game_runner --ee-recomp build/r5900/ee_recomp \
  --llvm-to-c build-llvm-to-c/llvm_to_c/llvm_to_c --clang clang-22 \
  --disc /path/to/disc --out /path/to/fresh-comparison \
  --max-dispatches 10000
```

Optional `--recording`, `--memcard`, `--iop-aot`, `--vu1-aot` and
`--webgpu` select identical replay inputs in both arms. The WebGPU option
requires a runner built with native WebGPU. The tool records hashes, full
reports, trace and checkpoint comparisons, and retains logs. Both arms
must reach the requested dispatch budget. Dynamic cache-miss expansion,
backend-specific IOP/VU1 capture compilation and audio/pacing validation
are separate follow-up gates. No retail game data is distributed by CI.

For long replays select a larger `--trace-every` (for example 1024). The
runner supports at most 100000 architectural samples per trace window; the
harness requires the expected nonempty checkpoint count and never treats
missing state observations as equality. A separate live-expansion CI test
starts both backends with only the entry module, forces a genuine cache miss,
and checks one same-process relink, immutable C23 generations and resumed
execution parity before retail use.

## Prebuilt Linux retail validation kit

The foundation workflow publishes `retail-kit-linux-x64` after testing the
extracted archive in a clean Ubuntu 24.04 container that has Clang 22,
the ordinary host C++ compiler and Python, but no LLVM development SDK.
The kit includes the converter and headless EE tools from that exact CI
revision, their source dependencies and a pinned offline llvmlite wheel.
It contains no game data. The launcher checks the SHA-256 manifest before
running and does not rebuild the converter. It requires Linux x86_64
(Ubuntu 24.04 or compatible WSL); it is not a Windows-native binary kit.

Download and unpack the Actions artifact into a Linux filesystem. With
Docker available, build the supplied compiler/runtime-only image:

```sh
tar -xzf retail-kit-linux-x64.tar.gz
docker build -t c23-retail-kit -f retail-kit/tools_r5900/ci/retail_kit.Dockerfile retail-kit/tools_r5900/ci
```

Run with the game mounted read-only and a separate writable output
directory (replace paths with local values):

```sh
mkdir -p "$HOME/c23-replays"
docker run --rm --network none \
  --mount "type=bind,src=$PWD/retail-kit,dst=/kit,readonly" \
  --mount "type=bind,src=/absolute/path/to/disc,dst=/disc,readonly" \
  --mount "type=bind,src=$HOME/c23-replays,dst=/work" \
  c23-retail-kit bash /kit/tools_r5900/ci/run_retail_kit.sh \
  /disc/GAME.ELF --disc /disc --out /work/first \
  --max-dispatches 10000 --trace-every 1 --jobs 8 --compile-timeout 7200
```

Alternatively, install the compiler/runtime packages listed in the Dockerfile
inside an Ubuntu 24.04 Linux environment and invoke the same launcher
directly. No local LLVM development SDK is needed. Optional controller
recordings and memory cards can be mounted separately read-only; the
launcher forwards `--recording` and `--memcard`. The kit is intentionally
headless and cannot certify WebGPU or C23 IOP/VU1 bundle execution.
The fixed-inventory comparison refuses early termination or divergence;
a retail static-discovery miss remains evidence, not a passing result.

For diagnosis, retain `replay-comparison.json`, `inventory/comparison.json`,
`inventory/*.log` and each arm's `report.json`, `stdout.log` and
`stderr.log`. Do not upload retail ELF, disc, memory card or generated
IR/object payloads merely to report the comparison result.

## Windows x64 converter foundation (Stage 18D.1)

The opt-in Windows CI job uses the official LLVM 22.1.8 x64 MSVC SDK
archive (not the compiler-only installer), with SHA-256 verification and
an installed SDK cache. It builds the C++23 converter and runs the same
standalone native-versus-C23 differential suite using Clang 22. The IOP
registration test also builds PE/COFF DLLs, loads them through Win32 and
checks the real table and relocated entry pointers. This gate is separate
from the Linux foundation aggregate. Windows production EE object/cache
emission, runner integration and retail execution remain separate gates.

### Windows production EE object gate (Stage 18D.2)

The Windows foundation job builds the real EE lowering fixtures and runtime
static library, audits seven emitted modules (six directed execution cases
and one append-only expansion input), then runs the existing production
object-emission regression. Both backends must publish AMD64 COFF objects;
C23 objects use the Windows MSVC ABI and dynamic CRT, and the test driver
links matching Clang compiler-rt builtins. The 6,144 execution cases compare
raw transcripts, including callback and architectural state. Serial/parallel
byte identity, reuse, corruption repair, append-only failure isolation and
compiler-header invalidation remain mandatory. Production DLL linking and
game-runner selection are not enabled by this object-only gate.

### Windows production EE DLL gate (Stage 18D.3)

The production linker accepts an explicitly selected C23 backend on Windows
x64 with fresh DLL output only. Its C++ runtime and dispatch glue and C data
table use the same dynamic CRT as generated guest objects. Clang compiler-rt
builtins are linked explicitly. The existing ELF-discovery regression tests
both chunked and data dispatch, validates AMD64 PE DLL headers, loads the
actual exports through Win32, and compares 128 dispatcher cases including
ownership and relocated function pointers. Native output is still the default.
The Windows test stops at the DLL gate; active cache publication, game runner
selection and live expansion remain separate guarded stages.
