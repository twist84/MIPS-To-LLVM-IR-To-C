# Native PS2 backend (C++23)

The parent-owned C++23 backend is shared by the native CLI and Windows
raylib launcher. It is separate from the LLVM-to-C converter and guest
execution runtime. The standalone inspection/configuration CLI builds
without an LLVM SDK; native compilation and the launcher require LLVM 22.
The native launcher has no Python execution path. Five historical Python
sources remain provenance inputs (hashed, never executed). Standalone
legacy scripts and differential test tooling remain available.

For production Windows use the
[unified host bootstrap](#unified-windows-production-host-bootstrap)
and [launcher guide](../docs/native-raylib-launcher.md).
Supported native operations include disc/catalogue/settings, all five
typed replay modes, immutable SDK generations and explicit recovery,
Hybrid JIT/Sparse AOT/Authenticated patch modes within admission gates,
Direct Boot/Game/raw runner, and native IOP/VU1 builders. Historical
retained optimized pairs are deferred. The current checkpoint and
validation status are maintained in [CONTINUATION.md](../CONTINUATION.md)
and [retail qualification](../docs/native-retail-qualification.md).
The B1–B11 and R1–R6 sections below record incremental implementation and
validation; earlier pending/opt-in statements describe their historical
milestone. [Refactor acceptance](../docs/native-backend-refactor.md#final-acceptance)
records the validated recovery, maintenance, diagnostic and developer
commands. These are separate from guest execution and retail qualification.

For standalone inspection and backend development:

```bat
cmake -S . -B build-ps2-backend -G Ninja -DCMAKE_BUILD_TYPE=Release -DMIPS_BUILD_R5900=OFF -DMIPS_BUILD_R3000A=OFF -DMIPS_BUILD_PS2_BACKEND=ON
cmake --build build-ps2-backend
ctest --test-dir build-ps2-backend --output-on-failure
build-ps2-backend\ps2_backend\ps2_backend_cli.exe resolve-boot PS2_GAME
```

## B1: extracted disc boot resolution

The library resolves SYSTEM.CNF BOOT2 paths without relying on filename or
region guesses. It handles ASCII case-insensitive components, quoted CDROM0
paths, ISO9660 version suffixes and casefold aliases. It refuses ambiguous
matches, traversal, symlinks, Windows reparse points and malformed configuration.
The native reader additionally bounds SYSTEM.CNF at 1 MiB. It prints a UTF-8
absolute host path and does not create, rename or claim any game files.
The existing Python resolver remains the comparison oracle and active launcher
backend. This stage does not switch any production callers.

## Migration order

1. Disc boot resolution, shared configuration and argument handling.
2. ELF identity (PCSX2 CRC, full SHA-256 and existing layout), then PNACH metadata.
3. Authenticated cache manifests, staging, publication and native compilation.
4. Patch projections, sparse overlays and JIT admission.
5. Boot and cache-miss supervision, live controls and reporting.
6. GUI and CLI adoption after differential and retail validation.

Keep the existing Python backend operational until replacements pass parity
checks. Preserve cache identities, generated artifacts and guest/runtime ABI.
The opt-in BACKEND CI suite builds and tests this library independently on
Windows and Linux. No new dependency pins or runtime changes are required.

## B2: ELF identity and read-only layout

`identity ELF` emits the existing three-field identity JSON. `layout ELF [workspace]`
prints the exact legacy directory key, checking both generated and runtime markers.
SHA-256 and PCSX2 XOR are computed together in bounded blocks. The filename uses
the Python sanitizer, including Unicode uppercase expansions and Windows reserved
names. Invalid UTF-8 is refused; markers must use the legacy flat JSON schema
with strict string/unsigned integer types (field order, valid JSON escapes and
whitespace are flexible).
Existing marker collisions and reparse points are refused. The stage does not
claim directories, publish artifacts or switch production callers. The tests
compare against hashlib and the existing Python layout implementation, including
SHA padding/block boundaries, Unicode names and identical XOR/different SHA inputs.

## B3: runtime configuration and core launch planning

The native library validates all 46 persisted runtime option keys, defaults,
toggles, duplicate detection and transport limits. The `runtime-options` CLI
returns the parsed configuration. `session-core` computes the session flags,
controller settings, numeric limits, diagnostic addresses and non-path runtime
environment without starting a process. `toggle-fields` and `pad-script`
provide native validation of the existing scheduling and input syntax.

The core planner explicitly refuses active path-dependent settings and ORC
until their full filesystem-aware planner is implemented. It retains the
reference's mode-specific gating. Numeric values are bounded to uint64 where
Python previously allowed arbitrarily large integers; guest addresses and
trace IDs accept plain decimal/base-prefixed digits rather than Python's
underscore or Unicode digit extensions. The native parser is not yet wired
into the launcher. Differential tests cover defaults and all session modes,
profile gating, diagnostic ranges, invalid values and deferred settings.

## B4: filesystem-aware unpatched planning

`session-plan WORKSPACE DISC BRIDGE|- SPEED HWND|- [key=value ...]` resolves the
boot ELF and checks identity markers, maps default IOP and probe destinations to
the per-game layout, validates existing IOP libraries and first-capture mode,
validates ORC and embedding prerequisites, and returns the legacy session flags
and environment plus a deduplicated list of output directories to prepare.
It is read-only: no child process, directories or artifacts are created.
Relative paths resolve against the workspace; current-user tilde expansion is
supported, named-user and ambiguous drive-relative paths are refused. Non-directory
output ancestors are rejected early. Inherited environment sanitization and the
outer presentation/memory-card options are deferred to launch supervision.
The Python batch orchestration remains the active production path.

## B5a: strict native PNACH parsing and selection

`pnach FILE` emits parsed groups, metadata, typed writes and the full file hash.
`pnach-select FILE [GROUP ...]` validates selected groups and returns writes in
file order; `find-pnach DIRECTORY CRC` performs case-insensitive CRC discovery.
The parser preserves UTF-8 BOM, line numbering, comments, supported timing,
byte/halfword/word and extended encodings, the known RAM alias, and selection
checks for overlaps and conflicting aspects. It refuses invalid UTF-8,
unsupported directives, duplicate metadata and invalid values. The native
reader adds a 16 MiB limit and rejects Windows reparse points. The parser does
not classify executable ownership or certify any patch for application.
Differential tests compare complete parsed objects and selections against
`common/ps2_patches.py`; ELF mapping, catalogue classification and executable
projection remain separate upcoming work.

## B5b: ELF mapping, normalization and catalogue preview

`projection ELF PNACH [GROUP ...]` reports the legacy per-word mapping receipt;
`normalize` produces typed executable words and original byte masks/source lines.
ELF32 MIPS header validation includes protected header ranges, aliased file
positions, overlapping virtual mappings, BSS and segment bounds. Inspection
reads at most 256 MiB. `catalogue ELF DIRECTORY` returns the hashed ELF/PNACH
identity and conservative group classifications; `catalogue-preview` checks
file order, overlaps, conflicting aspect metadata and legacy video exclusivity.
Every preview explicitly reports runtime_launch_allowed=false. No projection
is written to disk, no native owner is authenticated, and no live patch is applied.
Differential tests use the existing synthetic ELF fixture and Python reference.

## B5c: mixed partition and offline projection receipts

`partition ELF PNACH [CODE ...] -- [RAM ...]` splits selected groups without
changing their original metadata, hash or order. It rejects missing executable
coverage and unsupported writes. `projection-report ELF PNACH MODE [GROUP ...]`
produces the legacy v1/v2 receipt for audit or in-memory projection; supported
modes are audit, normalized-audit, project and normalized-project. Project mode
computes the patched ELF identity from an independent byte buffer; it never
writes to disk. Runtime timing, ownership, admission and publication remain
separate. The synthetic differential tests compare complete receipts and hashes.

## B6a: manifest parsing and shared inventory verification

The native backend uses the upstream nlohmann/json v3.12.0 amalgamated header,
pinned to commit 55f93686c01528224f448c19128836e7df245f72 through CMake FetchContent.
The default build path is `_deps/nlohmann_json-src/single_include/nlohmann/json.hpp`;
`JSON_MultipleHeaders=OFF`, with upstream tests and install disabled. No JSON
header is checked into the parent repository. Initial configure requires GitHub
access (or a pre-populated `FETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON`).
The native backend reads strict UTF-8 JSON with decoded escape sequences,
duplicate-key rejection, 128-level nesting limit and 256 MiB input limit.
`verify-inventory DIRECTORY EXPECTED_HASHES_JSON` validates local or shared
matched-patch IR/object inventories against an independently provided logical
filename-to-SHA-256 map. The index must match the existing inventory receipt,
kind, schema and expected map; local leftovers must match the shared content.
Unowned modules, corrupt blobs and redirected filesystem entries are refused.
The command is read-only and does not authenticate the generation receipt,
object sizes, source/toolchain identity or execution eligibility. It is an
inspection primitive; concurrent publication requires a separate lock and
revalidation. Tests compact synthetic inventories with the Python reference
and verify both valid and corrupted states without LLVM.

## B6b: historical matched generation integrity

`verify-matched GENERATION` validates the canonical receipt key and directory
name, completion and no-execution flags, both function inventories, object
manifest hashes, target fields, input-to-object ownership and file byte counts.
The canonical serializer matches Python's sorted ASCII-escaped compact JSON
for integer-valued receipt identities, including supplementary Unicode; floating
point identity fields (including integers outside the library's native 64-bit
range) are refused rather than guessed. Actual local/shared
module bytes are authenticated with B6a. It explicitly reports
runtime_launch_allowed=false. This is internal historical integrity, not a
comparison with the current ELF, compiler, source/toolchain or coverage state.
Synthetic tests exercise Python compaction/materialization, corruption and
forged object sizes. No cache publication or execution is performed.

## B6c: current source fingerprints and translation provenance

`source-fingerprints ELF RECOMP SOURCE TOOLS CERTIFICATES` computes the
legacy host/guest input maps independently, including tagged LF-normalized
text and verified legacy LF/CRLF digests. SOURCE is the R5900 source root;
TOOLS is the parent tools_r5900 directory (or fixture tools directory).
Certificate mode is explicit (0/1). Host-only changes do not alter the guest
lowering map. Ambiguous bare CR or NUL stays byte-exact.
`verify-translation ELF RECOMP SOURCE TOOLS CERTIFICATES CACHE META LIBRARY PROFILE`
checks current inputs, metadata/library digests, profile 0–4 pipeline,
owned IR hashes and shared IR provenance. It is deliberately stricter than
legacy library-only validation: it requires recorded IR hashes and checks
all local modules even without shared provenance. Source text is bounded
at 64 MiB; redirected paths are refused. Profile 5, historical preserved-IR
migration, shared alias selection, append recovery and native execution are
not authorized here. No archive, lock, publication or rebuilding occurs.

## B6d-a: native LLVM 22 object emission

Enable `MIPS_BUILD_PS2_BACKEND_LLVM=ON` alongside `MIPS_BUILD_PS2_BACKEND=ON`
and provide the existing LLVM 22 development SDK with `LLVM_DIR`. The ordinary
backend remains SDK-independent. The separate `ps2_backend_llvm_cli` exposes
`native-target` (LLVM's actual host CPU, sorted feature map, triple and version)
and `emit-one INPUT.ll FRESH_DIRECTORY PROFILE`. It parses and verifies the
source, retargets to the host, applies the existing 0–5 optimisation policy and
emits relocatable native code through LLVM C++ APIs. Profile 4 runs O2 IR;
profile 5 uses the native CPU and selective VU0 FMAC O2 IR.

A fresh isolated directory receives the object and `native-emission.json`.
No production objects.json, translation cache, or linked guest library is
published. SDK and llvmlite object bytes/versions need not be identical; this
experimental receipt keeps the emitter identity separate. Tests link emitted
objects using the existing SDK Clang and execute a synthetic function under
all six profiles, then verify the selective pipeline and failure cases.
Production profile-5 cache authentication, batch/reuse emission and linking
remain separate stages.

## B6d-b: parallel native batch emission and incremental reuse

`emit-batch INPUTS_JSON FRESH_DIRECTORY PROFILE WORKERS [PREVIOUS RECEIPT_SHA256]`
accepts a JSON array of complete desired IR paths, relative to the list file
or absolute. Up to 64 independent LLVM workers compile the modules; the
receipt remains in input order. Each module occupies its own named directory.
The complete native-batch.json receipt is published last. Reuse requires the
explicit previous receipt SHA-256, the exact emitter executable, target and
profile identity, unchanged IR, and verified object size/hash. Changed/new
modules compile; reuse copies bytes, never hardlinks. Invalid reused objects
fail closed, and a failed batch removes its new output directory. This is
still an experimental inventory, not the production objects.json format.
The caller must provide exclusive access to the output parent and immutable
inputs during emission; crash-interrupted directories without completion
receipts are not reusable. No runtime admission is granted.

## B6d-c1: experimental data-dispatch link plan

`link-plan META BATCH RECEIPT_SHA256 SOURCE COMPILER OUTPUT` validates the
experimental batch and its current IR/object bytes, preserving function order
and multi-owner PCs. It generates the existing header-free data dispatch
source, ordered object response file, and literal compiler/linker argv for
the six runtime sources and data-dispatch glue. The compiler and runtime
source digests are included. Windows requires the GNU-style clang++ driver.
The plan is read-only, not a production link receipt: no compiler is executed,
no cache is published, and target/ABI/toolchain admission remains outstanding.

## B6d-c2: isolated native link execution

`link-batch META BATCH RECEIPT_SHA256 SOURCE COMPILER FRESH_DIRECTORY` runs the
validated data-dispatch plan using LLVM's native process API (literal argv,
no shell). It requires the current SDK/CPU identity, fingerprints runtime
headers, compiles the seven existing runtime/glue sources and C dispatch
table, and links the guest objects via a response file. Inputs are rechecked
before the completion receipt is published. Failed output directories are
removed. Compiler stderr is inherited; stdout is logged separately, and the
CLI emits only its JSON receipt on success. The caller must keep the inputs,
toolchain environment and output parent exclusively owned during execution.
The compiler has a per-command 600-second limit; full process-tree/job
supervision is deferred. No runtime cache is published or loaded by the
backend. Tests link against the actual R5900 runtime and check the existing
three exports, native entry resolution, owner mapping and synthetic guest
function execution. Full EE dispatch replay and production linking remain
separate validation. The Windows SDK build uses its matching static CRT;
linked game DLLs retain their existing compiler flags.

## B6d-c3: authenticated runtime object reuse

The optional trailing arguments to `link-batch` are now PREVIOUS and
LINK_RECEIPT_SHA256. Each of the seven runtime sources is preprocessed using
the original compile flags, and the exact preprocessed snapshot is compiled
on a miss. A previous v2 experimental link receipt can supply unchanged
runtime objects only when its independent receipt hash, compiler/host identity,
source root, compiler environment, preprocessed contents and compile flags
match. Reused objects are copied and authenticated by byte count and SHA-256.
Changed guest IR still regenerates dispatch data and relinks the library.
This saves code generation, not preprocessing. It does not authenticate an
entire external toolchain installation or admit production runtime caches.

## B6e-a: source-bound native generation

`prepare-generation ELF META RECOMP SOURCE TOOLS COMPILER FRESH_DIRECTORY PROFILE WORKERS`
requires canonical shared IR with a matching ELF, covered entry point, current
lowering fingerprints, exact IR inventory and canonical map-history receipt.
It prepares an isolated batch and linked library, reauthenticates source and
receipt identities, and writes generation.json only after completion. It does
not change the legacy cache, claim a layout, or activate a generation. The
caller must hold the existing shared IR lock; native lock acquisition and
active pointer promotion are deferred. Certificates are disabled for this
path. SDK profiles remain separately identified from llvmlite. The new CI
fixture builds ee_recomp, lowers a synthetic MIPS ELF and uses the existing
EE ABI driver to compare all registers, dispatch counts, status and guest
instruction counters across profiles 0, 2 and 5. No retail ELF is required.

## B6e-b: native shared lock and separate active selection

The prepare-generation CLI now acquires the same actual-IR-root lock as
Python (flock / a one-byte LockFileEx lock). Lock files remain on disk; OS
handle closure releases ownership. Aliases must be resolved to their actual
canonical metadata directory before calling the CLI. Library callers still
own the lock contract. The new activate-generation and check-active commands
use that lock and an independent cache pointer lock. They require the exact
source-bound generation SHA-256, current source/target/compiler/environment,
IR/object identities, runtime inventory and library digest. Atomic replacement
of native-active.json selects a verified generation; failed validation leaves
the previous pointer untouched. No legacy active pointer or translation cache
is changed. A crash-left staging directory is refused rather than reclaimed.
Selection is experimental and reports runtime_launch_allowed=false; full
external SDK authentication and launch-time lifetime ownership remain pending.

## B7a: native process ownership foundation

`supervise REQUEST_JSON` accepts absolute executable, working_directory and
fresh log paths, literal arguments, explicit PS2_/EE_WEBGPU_/LLVM_PROFILE_FILE
settings, timeout_ms (zero unlimited), and optional shared_metadata. It strips
inherited runtime settings without altering the parent environment. Windows
uses CreateProcessW suspended, an explicit inherited handle list and a
kill-on-close job. Linux uses a separate process group and signals that group
on timeout or leader exit. The same shared IR lock can be held during the
whole synchronous session. stdout/stderr are combined into the log; the CLI
returns a JSON exit receipt even for a nonzero child exit. This is a process
primitive, not game-cache admission. Linux process groups do not contain
children that deliberately change groups, and abrupt Linux supervisor death
is not yet guaranteed to terminate descendants. Nonblocking launcher controls,
actual runner admission, and live cache-miss handling are subsequent stages.

## B7b: authenticated bounded headless runner

`run-active ELF META RECOMP SOURCE TOOLS COMPILER CACHE PROFILE RUNNER RUNNER_SHA256 SESSION MAX_DISPATCHES TIMEOUT_MS`
validates the selected generation while holding both the shared IR and native
active-pointer locks, and retains ownership until the child exits. The caller
must provide an independently trusted runner hash; the backend does not yet
prove its build provenance. The runner receives fixed bounded unpatched
headless arguments, no inherited PS2 settings, no memory-card writes, and a
fresh session-local report/log. The receipt records child exit status, timeout,
report identity and stopped state when available. Failed launches preserve
diagnostic output if a session was already reserved. Tests compare the real
runner's direct and supervised reports for the same synthetic ELF and library.
This does not authorize arbitrary production sessions, live expansion,
patches, disc/IOP setup or graphical launch; runtime_launch_allowed remains
false as a production-admission indicator.

## B7c-a: isolated native cache-miss lift and append staging

`stage-miss ELF META RECOMP SOURCE TOOLS FRESH_DIRECTORY PC` acquires the
actual shared IR lock, validates canonical source provenance, refuses already
owned, unaligned, zero, ambiguous, non-file-backed or non-executable PCs,
and invokes the existing native ee_recomp for exactly one guest-proven entry.
It reuses a verified-current discovery-cache input when present (the recompiler
validates its identity), checks the generated module and unique entry/block
map, excludes existing PC owners, and preserves the original function prefix.
The fresh staging directory contains the lift, merged-metadata.json and a
completion receipt binding the original map, new bytes and merged inventory.
No existing IR, metadata, provenance, generation or active pointer is mutated.
The merged map is a publication plan, not a standalone runnable metadata file.
Failures after lifting begins retain diagnostics without a completion receipt.
The existing synthetic caller/callee fixture compares the new IR and merged map
with Python's append transaction on an independent clone. Live request polling,
immutable replacement linking and acknowledged publication are still pending.

## B7c-b: incremental isolated replacement linking

`link-miss ELF META RECOMP SOURCE TOOLS COMPILER CACHE PROFILE STAGE STAGE_SHA256 FRESH_DIRECTORY WORKERS`
validates the current active generation and exact staged receipt under both
locks, requires an append-only metadata prefix and uses the existing IR paths
plus the one staged module. No baseline IR is copied. The existing batch and
runtime reuse mechanisms authenticate and copy unchanged objects, compile the
new IR, regenerate dispatch data and link a separate immutable library. The
replacement receipt is distinct from a generation activation receipt. The
original IR store and active generation are unchanged. The fixture compares
actual runner state against an independently prepared full append generation.
Guest object reuse currently copies verified object bytes rather than using
shared object references. Live handshake, persistent append publication and
multi-miss chaining remain outstanding.

## B7c-c1: single-miss live full replacement

`run-active-live` takes the run-active arguments plus MISS_BUDGET (0 or 1)
and WORKERS. The process supervisor now supports a synchronous polling
callback; callback exceptions terminate and reap the child before returning.
While the original runner waits at its existing zero-dispatch checkpoint,
the callback validates the numbered two-line request, stages the missing
function, reuses existing guest/runtime objects, links a distinct full
replacement, and atomically publishes a matching response. A second miss
receives STOP. Both generation locks remain held throughout. Receipts count
responses, not independent runner acknowledgements; the integration fixture
checks the actual no-replay resume log and final guest report against a full
native generation. No persistent IR/provenance or active pointer changes.
Timeouts are checked between polling callbacks, so synchronous compiler work
can extend the configured wall-clock limit. Multi-miss chaining, durable
publication and explicit admission acknowledgements remain pending.

## B7c-c2: cumulative live replacement chain

run-active-live accepts 0..128 misses. Session-local cumulative metadata and
explicit IR paths carry prior discoveries forward without duplicating or
modifying the original shared IR. Each new link reuses the immediate preceding
batch and runtime objects and binds its predecessor's receipt digest. The
original generation remains the source-provenance anchor. Final session
receipts include the complete replacement chain. A real two-callee fixture
checks two successive no-replay resumes, guest-object reuse of one then two
objects, full-generation architectural parity and STOP on budget exhaustion.
Durable append publication remains separate. Full replacement libraries and
verified object copies are retained for diagnostics; this is not yet sparse
live-overlay linking or a production cache admission mechanism.

## B7c-c3: opt-in persistent discovery append

run-active-live-persist accepts the same arguments as run-active-live. It
requires a stopped report, no timeout or fatal runner exit, and one ordered
resume acknowledgement from the existing runner log per replacement. The
final compiled replacement is retained as a separate native generation.
Shared IR publication uses a complete append journal in the actual EE work
root (.native-append). It records exact old/new metadata and provenance,
current source identities and only newly appended IR. Recovery accepts only
known old/new states and never replaces baseline modules or unknown bytes.
recover-append ELF META RECOMP SOURCE TOOLS JOURNAL_SHA256 completes an
interrupted prepared journal under the shared lock. An incomplete journal
without journal.json is not automatically recovered; no authoritative files
have been modified by the preparation phase. The transaction protects against
process interruption, not guaranteed power-loss durability. Once verified,
shared history is Python-compatible and the native pointer is activated
without recompilation. If activation fails after shared publication, the old
pointer is stale and refuses launch; prepare/activate a new generation.
Session artifacts are preserved (final batch/link objects are copied to the
new generation). Legacy translation-cache.json remains untouched. Tests cover
persistent two-miss publication, warm no-miss replay and interrupted-append
roll-forward on a separate clone. This is still bounded headless execution.

## B7d-a: authenticated fixed-generation RAM patch supervision

run-active-data accepts the run-active arguments plus PATCH_DIRECTORY,
PATCH_SHA256 and one or more explicit group names. The source must be the
CRC-matched PNACH with the independently supplied digest. Selection uses the
native catalogue, rejects incompatible/overlapping groups, requires only
bounded timing-1 BSS/unmapped RAM writes, and checks exact instruction
ownership from the authenticated original metadata (not just block entries).
It emits the existing ps2-data-vsync-v1 format and invokes the real runner
with HLE startup and reference-compatible timing. Both locks remain held;
patch/plan identities are checked before and after the session. No hot
expansion, persistence, boot writes, executable patches, graphical launch or
live toggles in this path. The synthetic fixture verifies plan parity with
Python, refusal cases, runner plan admission and direct/supervised report
parity. It is a bounded admission test, not proof of retail VSync effects.

## B7d-b1: bounded same-ownership executable VSync patch pilot

run-active-code accepts the same arguments as run-active-data. It requires
explicit timing-1 file-backed executable writes with known exact instruction
owners, produces the existing typed VSync v2 plan, and prepares a fresh
projected ELF. The native recompiler lowers the projected image in isolation;
function count, entries, host symbols, block PCs and instruction ownership
must match the original. The projected batch reuses unchanged guest objects
when IR hashes match and reuses runtime objects. The original generation
remains locked and untouched; the runner receives the original ELF/library
and the projected library and plan. The fixture checks projection/plan bytes
against Python and direct/supervised runner parity. This is deliberately a
strict same-ownership pilot: full projected lowering is used, CFG-changing
patches, injected code, combined RAM/code, live controls and retail effects
are not yet validated. No claim of production patch admission is made.

## B7d-b2: combined fixed-generation patch supervision

run-active-combined takes the run-active arguments plus PATCH_DIRECTORY,
PATCH_SHA256, executable group names, --, and RAM group names. It checks
one PNACH identity and the full selection for conflicts, prepares the
existing executable and RAM plan formats, and checks the RAM writes against
both original and projected exact instruction ownership. The projected
ELF, map, plan, library and subreceipt digests remain bound throughout the
session. Corrects the executable-only post-run check to use the executable
validator rather than the RAM validator. Integration tests now surface
subprocess stdout/stderr on failure and compare combined direct and
supervised execution. Still restricted to fixed-generation, same-ownership
headless sessions; hybrid/sparse preparation, live controls and retail
VSync validation remain outstanding.

## B7d-c1: selective owner lowering pilot

run-active-code-sparse accepts the run-active-code arguments. Initially it
requires changed ADDIU immediates with unchanged register operands, exact
known instruction ownership, no unsupported instructions in affected owners,
unique affected dispatch ownership, and at most 128 owners. The projected
recompiler receives only those entries, with no original discovery cache.
The unchanged function rows and IR paths are carried directly from the
locked original generation; affected rows must match the original entry,
block and instruction ownership. The existing full-library linker then
reuses unchanged native objects and runtime objects. There is no duplicate
baseline IR. This is sparse lowering, not yet sparse overlay linking or
Hybrid JIT admission. Full projected lowering remains the reference path.
The fixture compares the complete projected IR hash inventory and direct
projected execution, ensuring the changed instructions execute even before
VSync. The initial ADDIU-only gate has since been extended as described below.

## B7d-c2: native sparse AOT overlay pilot

run-active-overlay uses the same conservative immediate-ALU owner gate as
run-active-code-sparse, but links only affected owners instead of the entire
guest inventory. It writes the runner's EE_PATCH_JIT_V1 inventory and
EE_JIT_V1 per-owner plans with exact projected instruction words and block
PCs, and supplies a separately named projected library via --patch-aot-overlay.
Direct dispatch is enabled, unchanged owners remain in the original library,
and the original shared cache remains locked/read-only. The supervisor hashes
plans and the private overlay library before and after execution and checks
per-owner accepted.txt acknowledgements on nonfatal stopped sessions.
The test compares the affected IR with full projection and checks actual
runner admission and bounded report parity. The fixture may finish before
VBlank, so it does not establish active-overlay gameplay parity. The existing
runtime objects are still copied into the sparse link, and both link scratch
and private library are retained for diagnosis. Injected code, boot timing and live group controls remain outstanding;
ORC and the first broader opcode increment are described below.

## B7d-c3a: native ORC replacement admission pilot

run-active-jit takes the run-active arguments plus PATCH_DIRECTORY,
PATCH_SHA256, BRIDGE, BRIDGE_SHA256 and explicit executable groups.
The same conservative sparse owner gate and exact-word plan builder as
sparse AOT are used, but no projected guest object batch or native library
is linked: only affected IR is copied into the runner's private owner
folders. The existing LLVM 22 ORC bridge materializes it. Bridge, IR and
plan identities are rechecked and runner admission acknowledgements are
verified. Corrects sparse AOT's dangling metadata pointer by deriving
admission from the independently retained validated ordered rows.
CI builds the existing ORC bridge and compares admission plans, projected
IR hashes and bounded reports against sparse AOT. This is not yet full
Hybrid JIT feature parity: the initial timing-1 ADDIU immediate replacements,
no injected or structural patches, mixed groups, ordinary discovery during
patched execution, or durable native JIT object caching in this pilot.

### B7d-c2/c3a fixture correction

The recompiler names IR files from the discovered function name and entry,
whereas the exported symbol is ee_fn_<entry>. The native batch receipt keys
are IR filename stems. The sparse-overlay/ORC fixture now selects the exact
expected module basename from the independently authenticated original map,
checks its host symbol and compares the exact projected IR digest. This is a
fixture correction, not a relaxation of the ownership or hash gates.


### B7d-c3b: immediate ALU replacement increment

The shared sparse lowering, overlay and ORC preparation gate accepts
non-trapping immediate ALU replacements (ADDIU, SLTI, SLTIU, ANDI, ORI,
XORI and LUI), including opcode changes within that class. Both register
fields must remain unchanged; LUI must have a zero source field. Timing-1,
file-backed executable ownership, the 128-owner budget, exact projected
entry/symbol/instruction/dispatch ownership and unique dispatch ownership
remain required. Projected affected owners must also have no unsupported
instructions. Control flow, register-changing edits and other instruction
classes remain outside this increment. The integration fixture compares
ADDIU-to-ORI projected IR and admission across full projection, sparse
AOT and ORC, and checks safe refusal of disallowed replacements. Bounded
admission/report parity does not establish sustained active-patch gameplay.


### B7d-c3b: certified boot timing increment

Sparse AOT and ORC preparation accept timing-0 executable writes within
the existing immediate-ALU gate. A selection with boot writes emits the
runner's ps2-executable-vsync-v3 plan with a timing column for every word;
VSync-only plans remain V2. At least one boot word must change. Changed
boot and VSync instructions must not share a compiled owner, and all
original/projected entry, instruction, symbol and dispatch ownership
checks remain mandatory. The existing runner activates boot owners
before the first guest dispatch; no ABI or protocol changes are needed.
Full-library paths remain timing-1-only. Boot controls remain restart-only.
The integration fixture exercises boot-only AOT and ORC, independent
mixed timing owners, actual pre-VBlank arithmetic, and refusal of shared
owners and no-op boot selections.


### B7d-c3b: direct-J trampoline increment

ORC preparation additionally certifies direct-J trampolines to explicitly
patched, originally zero, unowned contiguous code caves. The existing
Python straight-line instruction and J-tail rules are retained. Original
instruction/dispatch ownership must be preserved, the displaced
instruction retained, and exactly the cave entry and original resume PC
added to dispatch. All changed and unowned words must be covered; new
dispatch must be disjoint from all original and other published blocks.
Expanded inventories use EE_PATCH_JIT_V2. Boot/injection combinations,
JAL wrappers, borrowed caves, paired additions and other structural cases
remain outside this increment. Sparse AOT and full-link paths retain their
previous eligibility. The fixture compares the Python certificate, plan
and IR hash and checks runner admission; it does not qualify sustained
active trampoline execution.


### B7d-c3b: single-target JAL wrapper increment

ORC additionally accepts timing-1 JAL redirections to certified unowned
zero caves that tail-jump to an unchanged independently dispatchable
original callee. The call site must be uniquely owned, the callee must
have supported instructions and unique dispatch ownership, and multiple
calls to the same wrapper must share the same callee. The projected
wrapper must retain the complete callee instruction and block inventory.
The V2 admission plan publishes only the new wrapper root (original
owner zero); the existing callee dispatch remains in original AOT.
Wrapper prefixes follow the Python wrapper instruction whitelist and
the final delay slot must be zero. Conditional multi-target wrappers
remain pending. Differential fixtures compare Python V2 inventories,
plan tokens, IR hashes and acknowledgement, including negative changed
callee, incorrect tail and nonzero delay-slot cases.


### B7d-c3b: conditional JAL wrapper increment

The ORC wrapper certificate also accepts exactly two distinct original
callees redirected from two uniquely owned call sites to one zero cave.
It proves one forward BEQ/BNE controlled by an ANDI of RA, exactly two
J tails to the original callees, zero tail delay slots and bounded
whitelisted arithmetic. Evaluating each call's original RA against the
mask must select its original callee. The complete lifted original
callee bodies remain present, but only the three certified cave blocks
are published. The V2 inventory and restricted plans retain the existing
runtime contract. The integration fixture compares Python and native
certification, IR, plan and admission, and refuses wrong masks, backward
branches and wrong tails. Sustained active VBlank execution remains
outside this admission fixture.


### B7d-c3b: file-backed data and combined-session increment

ORC recognizes explicitly audited file-backed data using the existing
common/ps2_patch_data_words.json policy in the supplied trusted source
tree. Original ELF SHA-256, exact original word, full mask, timing-1,
and disjoint original and projected instruction/dispatch ownership are
required. The receipt binds the manifest digest and selected addresses;
source revalidation is repeated before launch and after execution. V4
admission lists the certified data words separately from replacement
owners. The conservative native gate requires a changed executable owner
and no boot writes in the selection. Unknown or partially written data
is not admitted. Synthetic tests use an isolated source fixture and
compare the Python V4 certificate; retail data remains unqualified.

The CLI additionally supports run-active-combined-sparse (same arguments
as run-active-combined) and run-active-combined-jit (run-active-jit
arguments with executable groups, --, then RAM groups). Both reuse the
existing independently authenticated RAM plan and validate it against
the original and projected instruction inventories. Sparse full-link
reuses unchanged objects, ORC admits affected owners only. Sparse AOT
overlay remains executable-only, as required by the pinned runner.
Bounded integration checks compare the plans, execution reports and
rejected group partitions. The conditional-wrapper test's second callee
is arithmetic-neutral so the existing shared dispatch-driver invariant
remains unchanged.


### B7d-c3b: guarded JR tables and paired dispatch increment

ORC now probes bounded absolute JR tables only from authenticated,
uniquely owned guard instruction sequences. The original and projected
guard, table slots, fallback and roots must match; the selected table
must uniquely cover every missing nonzero original instruction through
actual isolated original lifts. All unowned roots of that table receive
both original and projected lifts, even unchanged cases. The pair must
retain identical instruction and block sets, and every changed word
must match the normalized patch and be unowned in original AOT. Only
new disjoint dispatch blocks are published; unrelated original ownership
is refused. V3 (or V4 with certified file data) admission binds both
arms' exact plans and IR hashes and verifies both acknowledgements.
Paired AOT overlay execution remains pending; the native path is ORC.
The integration test uses the Python guarded-table fixture and compares
both arms, plan tokens, V3 inventory and negative slot/CFG changes.


### B7d-c3b: paired sparse AOT partitions

The isolated sparse AOT overlay gate accepts the bounded paired JR-table
certificate for nonzero unowned timing-1 immediate replacements. It
still refuses zero-cave injection, file-backed data and combined RAM
plans. Both paired arms are linked independently with dispatch metadata
restricted to their certified new blocks. The original partition contains
only paired roots, while the projected partition can also contain ordinary
same-ownership replacements. Both use the existing SDK object emitter,
runtime-object reuse and data-dispatch linker. The runner consumes the
same V3 inventory and acknowledgement protocol as ORC. The receipt binds
both library digests and original partition metadata/batch/link receipts.
The fixture compares both arms' admission plans and bounded reports with
ORC; sustained VBlank execution and retail qualification remain pending.


### B7d-c3b: authenticated structural split and borrowed tail

ORC reads the existing trusted-source structural rewrite manifest and
requires exact original ELF and original/projected region hashes, unique
original instruction/dispatch ownership, and explicit full-word timing-1
writes with the certified hook identity. The original and helper lifts
must partition the active rewritten routine exactly. Borrowed trampoline
storage must match the complete certified tail, with the ordinary J-tail
and displaced-instruction checks. Explicit NOP padding and retired old
dispatch are declared in V5; overlapping or still-executable padding is
refused. The manifest digest is retained in the patch receipt and checked
again before launch and after execution. Structural rewrites remain
restart-only ORC, not sparse AOT or live group controls. A separate
synthetic manifest fixture compares Python plans, IR hashes and admission
and tests rejection of uncertified region/hook and partial-word writes.


### B7d-c3b: patched ordinary ORC discovery

The bounded native CLI accepts run-active-jit-discover and
run-active-combined-jit-discover, using the corresponding existing JIT
arguments with a positive MISS_BUDGET (1–128) after BRIDGE_SHA256.
The existing runner hot-expand request protocol receives session-local
original-ELF JIT plans. Every prepared patch word and both paired arms'
complete word/dispatch plans are reserved; ordinary lifts cannot overlap
them. Existing dispatch blocks are suppressed in the ordinary plan.
The supervisor checks input identity and admission acknowledgement before
publishing evidence to jit-discovery.json in the locked native cache.
The journal uses the original ELF and lowering identity, the existing
Python ee-jit-discovery-v1 schema, exact words and IR digest. Repeated
identical entries are idempotent. This is separate from AOT append
publication and does not mutate baseline IR or the active pointer.
Journal replacement is atomic under cooperative locks, not guaranteed
power-loss durable. The reference-derived fixture compares the journal
bytes and the lifted IR with Python across two launches. Production
promotion of this cache-local journal remains part of integration.


### Backend integration CI execution

The LLVM jobs cache only the headless R5900 ee_recomp and ee_game_runner
executables, not generated IR, test results, CMake build trees or native
backend binaries. Exact keys bind the pinned R5900 revision, parent
common tree and build definitions, hosted runner image, toolchain binary
fingerprints, configuration and relevant environment. A receipt binds
both binary hashes and sizes; both cold and restored artifacts are
verified before running tests. A new cache is saved only after the full
integration suite passes. No restore-key fallback is used.

The native generation integration script accepts --jobs (default 1) and
--fixture for isolated diagnostic execution. CI runs all five fixtures
with two subprocess workers: baseline generation and patch suite,
unpatched live discovery/persistence, paired tables, structural rewrites,
and patched discovery. Each process owns its own temporary directory
and Python reference globals. All fixtures run even if one fails; the
parent returns failure if any fails. The previous assertions are retained
and timing is reported per fixture. LLVM emitter builds use four jobs;
R5900 cold builds use up to four jobs. No guest execution tests are cached.


### Native ORC patch stage cache

Under the existing original IR and native active-pointer locks, ORC
sessions reuse immutable exact-selection preparation in patch-orc-stages.
Identity binds the authenticated generation, normalized patch receipt,
recompiler, backend CLI, bridge, runner and both audited policy hashes.
Only the projected ELF, matched metadata, inventory, and both arms'
plan/module inputs are copied into a fresh session. Cached files, counts,
paths and digests are checked before and after restore. No accepted.txt,
runner report, logs or generated native libraries are restored. The runner
still performs fresh exact-word admission on every launch; only successful
acknowledged sessions publish a new stage atomically. Session receipts
report the exact key and hit status. Cold/warm execution parity, corruption
refusal and warm patched-discovery reuse are covered by integration tests.
Selection-independent raw lifts, native ORC objects and sparse AOT patch
library caching remain separate follow-up work. Cache publication is
cooperatively locked, not power-loss durable.


### Native paired raw lifts and ORC object reuse

The isolated paired-table lift cache is shared by ORC and sparse AOT.
The key binds the entire input ELF, entry, authenticated base generation,
backend and recompiler. Raw unpartitioned function coverage, original
instruction evidence and module digest/size are authenticated on restore.
The paired guard, exact CFG and selection-specific dispatch partition
certificates still execute on every cache miss at the stage level. New raw
lifts are published only after successful admission and input validation.
Other sparse lowering continues to use the existing batch lowering path.

Native ORC sessions enable the existing bridge relocatable-object cache
in an ABI namespace bound to the authenticated base generation, runner
and bridge hashes. The bridge validates exact IR/target identity and the
object payload digest; malformed objects are misses, never overwritten.
Fresh plan admission remains mandatory. Fixtures check cold/warm object
counts and raw paired-lift reuse between ORC and AOT. No new dependencies,
ABI changes or runtime protocol changes. Sparse AOT library caching is
still separate follow-up work.


### Native sparse AOT launch partition cache

Sparse AOT overlays now persist exact-selection launch partitions in
patch-aot-stages, separate from ORC stage and object caches. The identity
binds the authenticated base generation, projection, compiler, backend,
recompiler, runner and policy digests. The cache retains the affected-owner
libraries, admission plans, projected ELF and metadata, and batch/link
provenance receipts; it does not constitute a reusable complete native
object generation. Paired originals retain their independently linked
partition and associated receipts. Library receipt paths are validated
and stored relative to the projected directory, then rebased to private
session copies at restore. All required hashes and partition provenance
are validated before and after copying. Fresh runtime admission is still
required; no acknowledgement or session log is cached. Successful
sessions publish atomically under the existing cooperative locks.
Tests cover single-owner and paired cold/warm parity, no raw lifting on
an exact hit, and refusal of a corrupted cached overlay library.
Full projected library caching and regular batch raw-lift sharing are
not part of this bounded sparse-overlay change.


### Native live group control pilot

Use run-active-jit-groups or run-active-combined-jit-groups with the
corresponding existing JIT arguments. The supervisor derives an immutable
EE_PATCH_GROUPS_V1 plan from authenticated original/projected words and
admitted V1/V2/V3 owner plans. It preserves Python's conservative group
partition: shared words/owners and non-reversible or expanded ownership
are fixed groups, with independent executable and RAM bits. File-backed
data and structural V4/V5 inventories require restart; the existing
runner also forbids combining live control with ordinary discovery.
The session live/control directory accepts numbered request-N.txt files
containing decimal masks and returns actual VBlank ack-N.txt masks.
The native-groups.txt catalogue uses the existing launcher format.
The session receipt reports the actual acknowledged mask, or null if no
field has occurred. Optional leading --live-mask=N arguments after the
bridge digest provide a bounded deterministic diagnostic schedule only.
The new fixture uses the existing three-field code/RAM reference program
and checks Python plan bytes, acknowledgement sequence, guest RAM store
preservation, independent code and RAM toggling, and mask refusal.
Production launcher wiring and interactive request lifecycle remain
follow-up work; this is a bounded headless supervisor path.


## B8a: native launcher catalogue adoption

Build the existing raylib launcher with MIPS_BUILD_PS2_BACKEND=ON in
addition to its usual configuration. Its Refresh patches operation now
invokes the configured native ps2_backend_cli target directly, with the
launcher-catalogue DISC DIRECTORY command. This resolves SYSTEM.CNF,
authenticates the CRC-matched PNACH identity and emits the existing
MIPS_PATCH_CATALOGUE_V3 transport, including boot flags, mixed/consolidated
restart restrictions, aspect metadata, descriptions and video conflicts.
The UI uses the existing asynchronous process/log and strict transport
parser. Native refusal does not fall back to Python. Without the backend
build option, the existing Python catalogue path is unchanged.
Differential tests compare the entire transport against the Python
reference, with Unicode, a path containing spaces, missing PNACH and
invalid BOOT2. The native launcher CI config enables both targets.
This read-only adoption does not switch game preparation, launch,
settings migration, Direct tools or live session supervision yet; those
remain the next native integration stages.


## B8b: native canonical initial game preparation

prepare-disc WORKSPACE DISC RECOMP SOURCE TOOLS COMPILER PROFILE WORKERS
TIMEOUT_MS resolves BOOT2, inspects and claims the existing generated and
runtime game identity markers, and uses the canonical ee.ee-ir.lock
before lowering. Unidentified nonempty directories, stale provenance,
redirected directories and shared-ir aliases are refused. A cold full
recompiler invocation writes to a private sibling of ee/ir; native code
normalizes the metadata, checks the module inventory and writes the
Python-compatible initial ee-shared-ir-v1 provenance/history. The
verified directory is renamed into place, never overwriting canonical
IR. Failed or interrupted private staging is retained for inspection.
Warm IR is fully verified, not regenerated. Each profile gets a distinct
native-sdk/profile-N directory; under both locks the existing native
emitter/linker produces and selects a fresh immutable generation or
validates an existing active pointer. Stale active generations are refused
rather than silently replaced. The receipt exposes the actual paths and
cold/warm status; runtime_launch_allowed remains false, and runner launch
is separate. The timeout bounds the initial recompiler child only.
Differential tests compare cold metadata/module hashes and provenance
against the Python reference, warm reuse, bounded native execution and
unidentified/corrupt inventory refusal. Production UI wiring, alias
migration, automatic stale-generation rebuild, discovery-journal seeding,
full graphical session options and retail qualification remain separate.


## B8c: native Full replay supervision

run-disc-session WORKSPACE DISC RECOMP SOURCE TOOLS COMPILER PROFILE
WORKERS RUNNER SHA256 SESSION SETTINGS_JSON MISS_BUDGET combines the
native cold/warm preparation path with authenticated execution under
both generation locks. SETTINGS_JSON accepts the existing runtime
option map under runtime plus speed, parent_hwnd, aspect, scale,
texture_upscale, deinterlace, aspect_file, deinterlace_file, memcard
and discard_card_writes. Unknown settings are refused; no arbitrary
runner arguments or environment overrides are accepted. Full replay
uses the existing disc/IOP planner and HLE boot, loop watchdog,
controller profiles, trace limits, presentation and snapshot settings.
Memory cards must be exact raw images; writes are discarded only when
requested. The process supervisor sanitizes inherited runtime settings.
The runner digest is checked before preparation and again under the
execution locks. A bounded miss budget (0 disables expansion) uses
the existing session-local in-process AOT replacement path. The
returned JSON contains preparation and session receipts; session.json
contains the actual plan, exit code, timeout, report and log identity.
The headless test compares against an independently invoked runner,
including a mounted disc/card, Cross profile, sanitized inherited
settings and refusal of unsupported settings. Graphical flags are
implemented but require graphical/retail validation. Automatic,
Quick probe, matched and recovery modes, unpatched ORC, IOP bootstrap
compilation, persistent expansion publication, launcher wiring and
production progress/cancellation transport are not switched by this
pilot. No runtime or guest ABI changes. The existing Python launch
path remains available.


## B8d-a: native launcher output transport

run-disc-session-stream accepts exactly the typed replay arguments of
run-disc-session. The streaming form emits native preparation stage
lines and relays the owned recompiler and runner logs incrementally
through stdout, with a bounded 256 KiB read per poll and final drain.
The existing miss callback is preserved and runs first. Session logs
remain authoritative and unmodified; session.json retains the full
machine-readable result. The streaming command returns the runner's
exit status (timeout or status outside 0..255 maps to 1), rather than
printing a large final JSON object to the UI. The original command
continues to emit JSON. The launcher status parser recognizes the
native stage names alongside its existing runner speed messages.
Process fixtures verify output before child exit, final drain and
owned-descendant timeout cleanup with streaming enabled; replay tests
compare streamed bytes and on-disk receipts. This stage adds a transport
for a future native-enabled GUI launch, not the GUI launch switch itself.
Cancellation still uses existing process ownership; nested graphical
job ownership and graceful window close need GUI/retail validation.


## B8d-b: opt-in graphical native replay

Backend-enabled raylib builds expose C++23 replay and native profile
controls on the Game settings tab. C++23 replay defaults off; enabling
it selects the native streaming supervisor for unpatched Full replay
only. Unsupported selections are refused, not silently routed to
Python. Other modes and Direct tools retain the legacy path.
The launcher uses its existing runner path and the sibling ee_recomp.exe.
Build the launcher with MIPS_BUILD_PS2_BACKEND=ON. If the LLVM backend
is built in the same CMake tree, its target is used; otherwise configure
MIPS_NATIVE_REPLAY_CLI to the external ps2_backend_llvm_cli.exe (default
build-ps2-backend-llvm/ps2_backend/ps2_backend_llvm_cli.exe relative to
the workspace). MIPS_NATIVE_REPLAY_COMPILER selects the clang++ driver;
if unset CMake searches for clang++-22/clang++. Use the LLVM 22 SDK and
configured Visual Studio developer environment, as for native CLI
linking. Missing tools refuse visibly. No Python subprocess is needed
for this opted-in launch. Settings and runner digest are validated and
written to a fresh per-launch directory; native profile 0-5, compile jobs
(1-64 or automatic), and the existing discovery limit are passed to the
backend. Runtime arguments remain typed rather than arbitrary argv.
The existing viewport HWND, presentation update files, job ownership,
Output tab and graceful/forced Stop controls are reused. Session evidence
is retained below the launcher process directory in native-N/replay.
The protocol test checks command construction and limit refusal. Actual
window rendering, nested job ownership and cancellation still require
retail validation; GUI execution is not the production default.


## B8e: native patched Full replay and live group attachment

The same run-disc-session and streaming command accept an optional patch
object in settings: directory, catalogue_key (ELF SHA256:PNACH SHA256),
mode, groups, live, and bridge/bridge_sha256 for Hybrid JIT. The planner
rechecks the catalogue, compatible selection and aspect; partitions
separate executable and RAM groups; and verifies the bridge. Under the
execution locks the typed plan must match the actual patch arguments.
Hybrid JIT supports executable-only or separate executable/RAM groups;
Sparse AOT supports executable-only; Authenticated currently supports
RAM-only without a retained pair. Mixed groups and retained optimized
pairs are refused. Patched discovery requires Hybrid JIT, and live group
control requires zero discovery. Existing V1-V5 admission and restart
restrictions remain unchanged. Native GUI launch reuses the saved patch
selection, the existing bridge path, and patch idle-skip setting. For
eligible Hybrid JIT selections it attaches the existing checkbox client
to the supervisor-owned live directory, waiting for its catalogue and
actual VBlank acknowledgements; it never creates the backend's inventory.
Sparse AOT live controls and scheduled diagnostic toggles remain legacy.
The session receipt includes effective runner argv/environment and the
selected catalogue identity. Headless disc-session tests cover RAM,
sparse executable and combined ORC with initial live acknowledgement,
actual guest patch effects and source/bridge/mode/budget refusal. Existing
B7 tests cover independent toggling. Interactive graphical control and
retail qualification remain pending; the C++23 execution switch stays
opt-in.


### Compact native patch cache paths

The canonical per-game/per-profile layout can be long on Windows.
Sparse AOT and ORC stage directories now use 32 hexadecimal digits of
the key as a locator, while manifest.json still contains and validates
the entire SHA256 and exact input inventory. The ORC object namespace
uses orc/<24 hexadecimal digits> with identity.json containing the full
key and generation/runner/bridge identity; this leaves room for the
bridge's full object key and private writer path. A locator collision,
missing or altered namespace receipt, or changed stage inventory is a
refusal, never authorization to reuse a different cache. The bridge's
object-level identity and payload digest checks remain unchanged.
Existing legacy cache directories are not removed or adopted. Cold/warm
native disc patch tests verify the compact locations and actual cache
hits; a tampered namespace receipt is rejected before execution. This
reduces path length for the canonical layout without requiring global
Windows long-path configuration; arbitrarily deep workspaces can still
exceed the filesystem or toolchain's limits.


## B8f-a: scheduled VBlank toggles and Sparse AOT live controls

Native Full replay accepts the existing runtime hybrid_toggle and
hybrid_data_toggle comma-separated field settings (strictly increasing,
2..UINT32_MAX, at most 64). Executable toggles require isolated Hybrid
JIT or Sparse AOT, timing-1 reversible ADDIU/ORI/LUI immediates, and
unchanged or paired V1/V3 dispatch ownership. The backend validates the
actual inventory before forwarding the existing runner flags. RAM
pause/resume uses an authenticated combined Hybrid JIT data plan with
fixed executable selection; RAM is not rolled back when paused.
Scheduled controls require zero discovery and cannot be combined with
interactive live controls or one another. Sparse AOT executable-only
live groups use the same certified group plan, numbered request and
acknowledgement protocol as Hybrid JIT, including the launcher client.
The fixture exercises actual two-field guest execution, toggle summary,
initial Sparse AOT live acknowledgement and invalid combinations.
Mixed groups, retained pairs, unpatched ORC and remaining orchestration
modes are not changed by this stage. Retail graphical qualification
remains pending.


## B8f-b: restart-only mixed Hybrid JIT groups

Native Full replay accepts mixed groups in Hybrid JIT. The original
CRC-selected PNACH, full SHA256 and selected names are preserved. The
existing ELF-map partitioner separates executable and RAM writes in
catalogue order, checks complete write coverage, rejects overlapping
selections and requires each mixed name to occur in both arms. The
backend independently authenticates the executable sparse/ORC inventory
and timing-1 RAM plan and checks RAM writes against original and
projected instruction ownership, including on discovery revalidation.
No synthetic PNACH or source mutation is needed. Mixed groups remain
restart-only: live controls, scheduled toggles, Sparse AOT and retained
pair modes are refused. Separate pure executable/RAM groups retain
their existing control behaviour. The GUI already passes the original
names and treats mixed groups as restart-only, so no launcher change is
required. The integration fixture compares both plan byte streams,
projected ELF digest and architectural guest report against the same
writes in separate groups, verifies warm reuse and refuses incompatible
mode/control/overlap combinations. Retail qualification remains pending.


## B8g-a: native authenticated full projected pair

Authenticated native Full replay accepts executable-only or separate
executable/RAM selections using the existing full-library VSync runner
protocol. Timing-1 same-ownership executable changes only; boot and
structural changes remain Hybrid JIT/Sparse AOT. A missing native full
pair requires explicit prepare_missing=true (the launcher's existing
Prepare missing pair option). Full projected lowering independently
checks every original instruction/dispatch owner and emits a complete
library using the original immutable SDK generation's object/runtime
reuse. The authenticated original generation stays unchanged.
A separate patch-full-stages namespace binds the exact original
selection, code projection, runner, compiler/emitter/recompiler and
policy hashes. It stores the full projected library, ELF and metadata,
batch/link receipts and full SHA256 manifest, not a second original
library or a complete reusable object generation. Warm launches restore
only those private launch inputs and recheck all owners and identities;
corrupt existing entries refuse even when prepare_missing is enabled.
The RAM arm is authenticated independently on each launch. No live or
scheduled controls or discovery for this mode. The GUI retains discard
writes for Authenticated launches. This is the native equivalent, not
an importer of historical Python runtime-pair-* or retained PGO pairs;
those paths remain legacy. Regression tests exercise explicit missing
pair refusal, cold combined execution, warm reuse without recompilation,
and tampered-cache refusal. Retail qualification remains pending.


## B8h-a: native unpatched ORC discovery

The existing unpatched_orc Full replay option now selects native
ordinary ORC cache-miss admission. Typed settings require orc_bridge
and orc_bridge_sha256, no selected patches, and a positive bounded
miss budget (1-128). The native supervisor permits bounded headless
execution for validation as well as the normal graphical session.
The original authenticated AOT library and ownership map remain
active; new original-ELF functions are lifted, validated against
existing dispatch ownership, admitted in process through EE_JIT_V1,
and recorded only after the exact runner acknowledgement. The same
original discovery journal and authenticated ORC object namespace
are shared with patched Hybrid JIT. There is no guest replay, AOT
replacement, baseline IR mutation or persistent generation promotion.
The launcher forwards the existing bridge and discovery settings.
Tests exercise cold/warm canonical native disc sessions, exact original
journal/admission evidence, repeated guest report parity and invalid
bridge/zero-budget refusal. Historical retained optimized execution
remains on its exact legacy allowlist: current R5900 pin is not one of
the accepted historical source pins. No relaxed admission is added.

## B8h-b: graphical Automatic sessions

The native replay pilot also accepts unpatched Automatic sessions when a
window or snapshot is enabled, matching the legacy launcher's full traced
branch. Blank limits select 6M dispatches and 600 seconds; explicit limits
are preserved. The typed planner is shared by the launcher and supervisor.
Headless Automatic is described in B8h-e below. Automatic with patches or
unpatched ORC remains unsupported. Matched replay is described in B8h-f; explicit cache recovery
remains on the legacy path.

`ps2_backend_cli native-replay-plan WORKSPACE DISC SESSION SETTINGS_JSON`
prints the read-only typed execution plan for preflight and regression tests;
it does not create a session or prepare or execute guest code.

## B8h-c: bounded native Quick probe

Unpatched Quick probe runs a single headless expansion pass without the
final traced replay, snapshots, embedded HWND or IOP disc catalogue. It
uses the expansion dispatch limit (100,000 when blank) and the configured
boot timeout (120 seconds when blank), not the final replay dispatch limit.
The effective discovery budget is the lesser of the explicit miss budget,
128, and the configured per-pass expansion limit. Card writes are always
discarded. Acknowledged AOT discoveries use the existing recoverable append
publication and authenticated generation activation; warm probes reuse the
published result. No patch or ORC discovery is admitted in this mode.

The B8h-d extension below adds bounded multi-pass retries, and B8h-e adds
headless Automatic's cache-state-dependent mode choice. Retail qualification
remains outstanding.

## B8h-d: native multi-pass Quick probe

Quick probe honours the configured expansion-pass limit (1–64, default 8).
A retry requires a real nonzero unresolved PC, the cache-miss stop status,
a reached per-pass budget and authenticated publication of that many new
functions. Other guest stops, errors, timeouts and cancellation do not
trigger retries. Each subsequent pass must authenticate the previous
pass's published active generation under the existing cache locks. All
passes discard memory card writes and have independent dispatch/time limits.

The first pass retains the existing session directory and receipt; further
passes use fresh pass-N children. The final stdout receipt is the last
pass, and probe-summary.json records the ordered receipt hashes, retry
eligibility, final directory and exhaustion status. Each pass retains its
own runner log/report. Streaming output reports pass progress. Native
budgets remain capped at 128 discoveries per pass, rather than the legacy
maximum of 1024; no claim of full retail parity is made.

## B8h-e: headless Automatic

Unpatched Automatic with no window or snapshot preflights both Full replay
and Quick probe. Read-only planning returns the cold candidate with
`automatic_pending: true`, not a claim that IR has authenticated. The child
resolves the mode from the authenticated initial preparation's `ir_hit`:
new IR selects Full replay, existing verified IR selects Quick probe even
when SDK objects must be generated. Both resolved paths require the exact
prepared generation at launch. Invalid existing cache inputs are refused;
no implicit recovery or legacy cache import is performed. Explicit limits
are preserved for the selected mode, and the non-streaming response records
`automatic_selection`. Cold Full replay uses the existing native Full
replay implementation (not the complete legacy headless expansion and
CPU snapshot sequence). Patched and ORC Automatic remain unsupported.

## B8h-f: native matched neutral/Cross known-IR replay

The native launcher accepts unpatched matched replay. Existing shared IR
must authenticate; cold guest recompilation and discovery are forbidden.
Missing native SDK objects may be prepared from verified IR before the pair.
Both arms use the same selected SDK profile and immutable library, with
fixed neutral then Cross (poll 200 for 8 polls), the same dispatch and
per-arm timeout limits, reference SIF/yield limits, no graphics or trace,
and discarded memory-card writes. The saved single-run pad profile and
discovery budget do not control the pair. A complete comparison requires
both arms to reach the exact dispatch limit with accepted runner status;
otherwise the command fails and retains partial evidence without a comparison.
The neutral arm occupies the session root; the Cross arm uses cross/.
comparison.json contains both receipt/report hashes and generation identity.
The legacy optional manifest reconstruction and branch-specific instruction
tracing are not migrated. The native profile is selected by the launcher,
not forced to the historical llvmlite O0 profile. Retail validation remains.

## B8h-g-a: verified-IR native SDK recovery

With native execution enabled, Recover translation cache explicitly rebuilds
only the selected SDK profile from existing authenticated canonical guest
IR. No guest process is launched, no discovery or guest lowering occurs,
and no legacy native artifacts are imported. Recovery holds the normal
preparation, shared IR and active-pointer locks, retains the previous native
generation and backs up even a malformed regular active pointer before
activating a fresh independently verified generation. The generation-local
recovery.json records the old pointer hash and immutable new receipt;
the launcher session records the full preparation result. Normal launch
still refuses a damaged pointer. Missing or invalid guest IR, redirected
paths, interrupted pointer staging and Accept new IR remain safe refusals.
Historical manifest selection, ordered IR reconstruction, source-change
migration and legacy backup/archive handling remain separate work.

## B8h-g-b1: isolated exact known-IR reconstruction

`ps2_backend_llvm_cli reconstruct-known-ir ELF RECOMP SOURCE TOOLS MANIFEST MANIFEST_SHA256 FRESH_DIRECTORY TIMEOUT_MS`
requires a plain translation-cache-v1 JSON manifest with explicit ordered
known_entries, exact guest source fingerprints and independently supplied
manifest digest. Seed and batched (up to 128 entries) lowering retain
prior block ownership; omitted explicit entries are reserved and restored
in the private map. All expected module names and SHA-256 values must
match, previous block coverage must survive, and the resulting isolated
IR is certified with current shared-source provenance. No guest execution,
native linking or canonical cache activation occurs. Timeouts apply per
lowering invocation. Old unordered manifests, ZIP extraction, source-change
acceptance, canonical promotion and recovery candidate selection are not
implemented here. Failed evidence is retained without a completion receipt.

## B8h-g-b2: missing canonical IR recovery

Explicit recovery now selects the largest compatible ordered manifest from
canonical ee/translation-cache.json and content-addressed recovery history.
ELF, lowering source fingerprints, historical profile/pipeline, entry
names, digest syntax and executable PCs must validate; history filenames
must match their content hash. Ties prefer the canonical manifest, then
lexical order. Reconstruction remains strict: all IR hashes must match.
Only a missing canonical IR directory is restored by one exclusive rename
from a verified same-depth staging directory. Native SDK preparation then
rebuilds and authenticates the selected profile; other profiles and legacy
artifacts are retained. If native linking fails after IR publication, the
restored verified IR remains available for explicit SDK recovery. Existing
invalid IR, interrupted append/staging, older unordered manifests and
source changes still refuse. No automatic destructive replacement is done.

## B8h-g-b3: transactional repair of corrupted canonical modules

Explicit recovery can repair missing or corrupted module bytes in an existing
flat canonical IR directory when the prior metadata and shared provenance
still authenticate, the selected ordered manifest has exactly the same
inventory, and the reconstructed normalized map matches the prior map hash.
Before publication the original directory is hashed and an immutable promotion
record is linked to ee/.native-recovery-promotion.json. The original IR is
renamed to the staging directory's previous-ir; the verified candidate is
renamed into canonical ir. Recovery verifies the retained bytes and new
identity before retiring the marker. Explicit recovery can resume before the
backup rename, after backup, or after promotion; ordinary native admission
refuses an outstanding marker. The old directory and promotion record remain
available. Metadata/provenance corruption, source changes, inconsistent journal
states, redirects and unknown directory contents are refused. This is a
cooperative process-interruption transaction, not power-loss durability or a
claim that historical Python clients honor the new native promotion marker.

## B8h-g-c1: native known-inventory snapshots

Canonical native preparation and typed persistent append publication now
archive the ordered guest inventory under runtime/<game>/recovery/
ee-known-manifests using a content-addressed ps2-native-known-ir-v1 JSON
record. The record contains only guest evidence (ELF, lowering fingerprints,
ordered module names/hashes and normalized map hash); it does not impersonate
a Python translation-cache receipt or authorize native library execution.
Recovery accepts both the native and historical ordered schemas and demands
exact native map parity for native snapshots. Existing identical snapshots
are reused. The live-discovery fixture restores missing and corrupted IR
from native-generated history alone. Direct isolated run-active persistence
without a canonical typed workspace does not archive to the game history.
A snapshot is evidence of known IR, not a guarantee that an arbitrary
historical full-discovery inventory is reproducible with explicit entry lifts;
nonidentical reconstruction still refuses. Interrupted snapshot staging
requires inspection. No archived native code or source-change acceptance.

## B8h-g-c2: historical live receipt compatibility

Native recovery now inspects the known legacy sibling and nested profile
locations and recovery roots, without following arbitrary legacy active
pointer text or importing native artifacts. Older live translation-cache.json
receipts without known_entries retain the serialized IR dictionary order;
read their exact bytes with strict duplicate-key and nesting validation before
extracting insertion order. Historical archived JSON without explicit order
still refuses. Existing canonical module repair filters candidates by the
prior authenticated inventory (and native map hash where present) before
ranking, so an incompatible larger inventory cannot shadow an exact match.
Source-change acceptance, ZIP ingestion, arbitrary pointer migration and
historical object/link reuse remain excluded. Tests cover the live legacy
ordering fallback, unordered archive rejection and incompatible larger
legacy candidate during exact repair.

## B8h-i-a: legacy settings conversion

`ps2_backend_cli migrate-settings WORKSPACE LEGACY_JSON` reads strict JSON and
returns the existing launcher key/value preferences as JSON. Runtime options
reuse the native option table; legacy dispatch-limit aliases, inferred gates,
paths, presentation and authenticated patch selection are migrated without
modifying the original file. Selection uses current disc/PNACH identity and
file-order preview; no runtime launch is authorized by the settings. Invalid
JSON and duplicate keys refuse. Direct argument conversion is still pending;
the command reports that limitation and the existing launcher importer remains
unchanged until the full conversion is available.

## B8h-i-b / B8h-j-a: Direct preferences and native settings import

The native settings importer also converts saved structured and literal Direct
arguments with the existing option ordering, defaults, required fields, repeat
semantics and transport bounds. `launcher-import-settings WORKSPACE LEGACY_JSON`
emits the existing launcher settings V1 transport. Backend-enabled launchers use
this native command, retain the original JSON and persist the existing native
settings file. Native `direct-options TOOL` and `direct-defaults WORKSPACE DISC TOOL`
use the same descriptors as settings migration; the launcher now uses them for
option metadata and defaults. Direct preview/execution still uses the existing
legacy backend; the Python runner and Boot session execution replacements are
separate work. Named-user home expansion is not implemented in these Direct
commands; use explicit paths. No default execution-mode change.

## B8h-j-b1: native Direct runner preview and execution

Backend-enabled launchers use `direct-runner-preview WORKSPACE RUNNER` and
`direct-runner-launch WORKSPACE RUNNER SESSION_ROOT` for the existing Native
runner Direct choice, accepting literal `--direct-arg=VALUE` and
`--direct-help`. Preview emits the existing V1 argv transport with Windows
CRT-compatible quoting. Execution preserves caller argv, presentation, live
presentation paths, memory card and embedding validation; it sanitizes the
runtime environment, owns the child, streams its output and returns the actual
exit status. Each execution uses a fresh retained child log. This explicit
caller-selected runner/library path is not canonical cache admission or a
compiler supervisor. Boot session and Game runner still use the legacy
execution path until their preparation options are migrated. Current-user
home expansion for Direct defaults is shared with native replay; named-user
expansion remains refused. The Python process used by the fixture is only a
stand-in for the caller-selected executable, not a production dependency.

## B8h-j-b2a: preparation-backed Direct argument planning

`ps2_backend_cli direct-preparation-plan WORKSPACE TOOL ELF [OPTIONS...]`
partitions the existing Boot session and Game runner vocabulary into native SDK
preparation controls, bounded expansion/final replay argv and diagnostic output
paths. Supports both separated and equals-form values, ordered explicit IRXs or
UTF-8 (optional BOM) lists with relative paths, and validates bootstrap limits,
canonical BOOT2/EE ownership, compile controls, clock/loop controls and output
collisions. The plan is read-only and does not authorize runtime execution.
Current scope is extracted canonical BOOT2, full discovery and at most 128
new functions per pass. Explicit custom work/entry-only lifts, PDB, restart or
full-relink expansion, automatic IRX selection and driver overrides refuse.
Legacy sibling prefetch and diagnostic IOP catalogue requests are explicit
pending features, not silently dropped. Guest addresses retain native runner
validation; execution must revalidate input/output identity and authorize the
native generation before launching. The existing preparation-backed launcher
choices remain on the legacy path until that integration is complete.

## B8h-j-b2b1: canonical Direct Game runner execution pilot

`ps2_backend_llvm_cli run-direct-game WORKSPACE RECOMP SOURCE TOOLS COMPILER
RUNNER SHA SESSION [--direct-arg=VALUE ...]` (or `run-direct-game-stream`)
executes the admitted canonical Game runner plan using native SDK preparation
and the authenticated generation supervisor. Existing-only no-recompile requires
both verified IR and an existing native active generation; relink-existing
rebuilds native code from verified existing IR, retains the previous pointer
and never reconstructs or overwrites guest IR. Link-only writes a receipt and
does not execute guest code. Live discoveries are persisted only following
acknowledged successful execution. Explicit build/configuration selection is
checked against the supplied tools, not inferred from a stale executable.

Diagnostic files are staged in the fresh session; after a validated stopped
report, explicitly requested **fresh** outputs are copied without replacement.
Within the workspace they must lie under the canonical game runtime directory,
outside recovery or protected inputs. Existing destinations, unresolved
sibling prefetch, custom compilation modes and unsupported disc inputs refuse.
Primary requested output files are published; auxiliary diagnostic files remain
in session evidence. This is an opt-in CLI pilot, not yet a GUI execution switch.
Boot session orchestration, IOP catalogue and automatic IRX selection remain
outstanding.

## B8h-j-b2b2: canonical Direct Boot execution pilot

`run-direct-boot` and `run-direct-boot-stream` take the same arguments as the
Game runner pilot. They reuse one authenticated preparation, execute bounded
headless expansion passes with acknowledged persistent append publication,
and retry only the existing genuine cache-miss/cap-exhaustion predicate.
Normal Boot then performs a separate traced final replay; Quick probe stops
at its last valid expansion pass. Graphical arguments and live presentation
files/embedding apply only to the final pass. Each pass retains its own
receipt and output, and only the final or last Quick probe publishes requested
fresh primary outputs. The aggregate boot-summary.json binds pass receipts.
Current pilot requires `--no-iop-catalog` and `--auto-expand-table=0`; no
legacy automatic IOP discovery or sibling-prefetch semantics are silently
dropped. Both preparation-backed Direct UI choices still use the legacy
launcher path pending broader feature/diagnostic-output parity.

### Read-only native IOP diagnostics

`iop-irx-imports IRX` inventories file-backed import stubs; `iop-disc-catalogue ELF DISC`
reports static EE path and call candidates, case-insensitive disc resolution and IRX
imports. `iop-bootstrap ELF DISC NAME [NAME ...]` selects explicitly requested
resolved host paths in caller order; it does not infer dependency order or execute
modules. Ambiguity, redirected disc components and invalid IRX headers refuse.
The catalogue contains static evidence only until final-replay LOADFILE reconciliation
and Boot publication are wired in. Existing Boot pilot gates remain in force.

### Native Boot IOP catalogue and committed LOADFILE evidence

The Boot pilot now builds its read-only catalogue by default and supports
ordered explicit `--iop-auto-irx` choices (mutually exclusive with manual
IRX inputs and `--no-iop-catalog`). A diagnostic scan failure alone does
not prevent boot; a requested bootstrap must resolve uniquely. Static
evidence is retained separately in the session. Normal Boot reconciles
only the authenticated final stopped replay log, checking every committed
SIFRPC sequence and counting LOADFILE method-0 successes. Quick probe and
failed replays retain static-only evidence; invalid runtime diagnostics do
not promote static candidates. The session summary binds the catalogue
file hash. `iop-loadfile CATALOGUE_JSON FINAL_LOG SHA256` provides independent
read-only reconciliation. Repeated canonical diagnostic destinations and
legacy sibling prefetch are still outstanding; catalogue files currently
remain in the fresh Boot session.

### Repeated canonical Direct diagnostics

The reserved per-game first-boot/quick-probe reports and default GS snapshot
names may be reused. The native plan captures all previous primary and derived
output identities before execution; publication after a valid stopped replay
locks the canonical game runtime, retains verified previous bytes in the fresh
session, and stages replacement on the destination filesystem. Report performance
and PC profile CSVs and the aspect-corrected WebGPU display snapshot follow their
primary output. Missing new files retire only previously captured canonical
outputs after retaining their bytes. Arbitrary existing destinations and overlaps
with inputs, caches, derived output paths or recovery evidence still refuse.
Publication is per-file, not a multi-file or power-loss transaction; legacy
writers do not participate in the native output lock. Failed replays do not
replace prior diagnostics. Existing custom output paths remain unsupported.

## Hosted LLVM integration matrix

The opt-in BACKEND suite builds the LLVM CLI and ORC bridge once per platform,
runs the native emit/batch/link object fixtures, and restores or builds the
headless R5900 executables. It uploads only the four executables/libraries
and their fixture receipt in a same-run archive. Each of four independent
fixture shards activates the existing pinned SDK and verifies the archive
revision, runner/toolchain identity, fixture receipt and file hashes before
running. The shards are generation, initial-preparation, live-discovery,
and the remaining four fixtures. The partition must cover every registered
fixture exactly once. The original llvm-linux and llvm-windows checks now
aggregate their platform build and all matrix results. Fail-fast is disabled;
local all-fixture and single-fixture invocation remains available.

### Guest-anchored sibling table candidates

`table-siblings ELF PC LIMIT` exposes the native read-only candidate index
for differential testing. It retains the legacy contiguous pointer-run
ranking, neighbor order and guarded indexed JR sequence recognition. Native
candidates additionally require an unambiguous, file-backed executable
instruction, and guarded tables must have a single file-backed mapping.
Candidates alone authorize neither translation nor execution. The live
batched append and acknowledged replacement path remains the next step.

### Direct live sibling prefetch

Direct Game and Boot now consume `--auto-expand-table` (default 24). A real
miss remains the mandatory first entry. The guarded table takes precedence
over the pointer-run heuristic; already-owned candidates are filtered, and
the remaining function cap bounds the request. One recompiler batch and
one immutable incremental replacement admit the ordered valid suffix;
missing/overlapping speculative entries are skipped, while integrity failures
refuse. Baseline IR and block ownership stay unchanged. The replacement linker
checks the staged ordered sibling provenance, module hashes and prefix. The
runner acknowledges the actual guest anchor once per replacement, and the
persistent publication counts admitted functions, not responses. Non-Direct
replay retains its existing exact-entry policy. CI exercises a real two-entry
append against the Python reference and a subsequent warm replay.

### Native preparation-backed Direct launcher routing

Boot session and Game runner route to the streaming native SDK preparation
supervisor, not the Python launcher backend. Their saved tool names/argument metadata remain compatible.
The UI displays the native mode, provides native help and a read-only preview
of the resolved command, and uses the selected Direct build directory/config
rather than the separate explicit Native runner field. Preview does not reserve
a session; a launch reserves a fresh folder and revalidates the plan and tools.
Live presentation files and embedded HWND are passed through the existing
supervision path. Unsupported requests refuse without falling back to Python.
The raw Native runner uses the native catalogue CLI process supervisor.

## Python-independent command-line replay

The native-configured raylib launcher no longer requires the legacy Python
launcher script merely to start. Existing source files used in provenance
fingerprints (including reference Python files) still need to be present;
none of these are executed by the native replay path.

`run-disc-config[-stream] WORKSPACE DISC BUILD CONFIG SOURCE TOOLS COMPILER SESSION SETTINGS_JSON PROFILE WORKERS MISS_BUDGET`
resolves the selected single/multi-config recompiler and runner, pins the
runner digest, and dispatches the same typed `run-disc-session` handler in
process. The explicit native batch entry `scripts_r5900\run_ps2_game.bat --cpp23`
(or `run_ps2_game_cpp23.bat`) supplies these paths without Python. It takes
explicit typed settings, a fresh evidence directory with existing parent,
and optional profile/workers/miss budget. It does not build host tools during a guest launch.
Use the separate Python-free host bootstrap below to build them explicitly.

```bat
set "PS2_CPP23_COMPILER=C:\Dev\llvm-sdk-22\bin\clang++.exe"
set "PS2_CPP23_BUILD=%CD%\build"
mkdir runtime\cpp23-sessions
scripts_r5900\run_ps2_game.bat --cpp23 settings.json runtime\cpp23-sessions\run-1 0 8 128
```

The settings file follows the existing native replay settings schema. Legacy environment-driven batch presets, ISO/ROM0 diagnostics and changed-IR
recovery are not silently translated into this mode. A typed P40 pilot is
described below; captured IOP AOT has its own native builder. The old scripts remain available as legacy/development references.
The standalone legacy batch default remains separate; the native GUI has no backend toggle.

### Captured IOP AOT bootstrap preparation

`iop-capture-plan CAPTURE_DIRECTORY` is read-only and does not admit an IOP
library. It validates paired capture files, aligned bounded linked text,
metadata text size/base, the runtime's FNV-1a content hash and SHA-256 byte
identities. It retains the existing logical LOADFILE/export/legacy naming
order and case-insensitive variant collision suffixes. Original capture files
are untouched. The plan contains the staged logical metadata and ordered
module names for the next native compile/link/publication stage. Native
alignment/size and hash checks are deliberately stronger than the legacy
naming-only helper. Automatic captured-IOP build remains refused until the
native builder is connected and validated.

`ps2_backend_llvm_cli build-iop-aot CAPTURE IOP_RECOMP COMPILER OUTPUT`
uses the verified capture inventory, existing pinned IOP lifter, LLVM SDK
profile 4 (full O2 IR + O2 backend), and Clang/LLD linking. It stages a fresh
build under OUTPUT/native-build-N and publishes the complete modules directory
with a hash-bound receipt only when all captures, code, objects and libraries
have been checked. Existing nonempty module directories are never replaced.
The runtime retains its linked-text hash admission and interpreter fallback.
The new SDK integration fixture compares actual translated execution and
module descriptors against Clang O2 using the existing IOP recompiler.
Automatic post-session bootstrap is the next step. Experimental split/chain
IOP and LLVM-to-C modes remain development-only.

The typed replay planner consumes the legacy build-out marker itself; it is
never forwarded into the guest environment. When IOP AOT and capture are both
enabled and the selected modules directory is empty or absent, the supervisor
preflights the sibling iop_recomp, runs the guest normally, and after a valid
stopped report invokes the native builder. It retains captures and records a
separate iop-bootstrap.json result without changing the completed guest exit
status when building fails. A subsequent launch selects the published
modules via the existing runtime path. Matched replay/recovery do not build.
The existing runtime FNV admission and interpreter fallback remain unchanged.

### Typed P40 preset

Set `"p40": {}` in the typed replay settings JSON. PROFILE defaults to
`auto` in the native batch entry point, selecting SDK profile 5 for P40
and profile 0 otherwise. An explicit P40 profile must still be 5.
This selects unpatched Full replay, 40 million dispatches, a 600-second
session timeout, window and snapshots, unlimited speed, lean diagnostics,
asynchronous VU1/GS, GPU VRAM, direct dispatch and sampled trace/progress.
The preset owns these fixed runtime settings; other supported typed settings
including pad profile and presentation still apply. Optional P40 object keys:
`listen`, `host_audio`, `sync_vu1`, `sync_gs`, `runtime_profile`, `hotspots`,
`boundary_timing`, `overlap_profile` (booleans), `max_dispatches` (positive
32-bit integer), `vu1_aot` (`auto`, `static` or `off`), and
`vu1_static_manifest` (optional workspace-relative or absolute path to a
canonical `vu1-objects.cmake`), and `vu1_register_pilots` (optional exact
receipt mask, 0 or 256; requires a selected static inventory). Listening selects 100% speed
and audio unless explicitly overridden. Existing canonical IOP modules and
the shared raw slot-1 memory card are selected if no explicit choice is given.

Auto selects a verified canonical static inventory when present; explicit
manifest selection must succeed without fallback. Explicit `off` allows
capture-only operation, retaining VU1 miss captures, and cannot be combined
with an alternate manifest. The selected host runner must embed the matching
inventory identity. No Git pull, automatic host build, arbitrary inherited
environment or Python fallback is performed. P40 retail ORC execution and
warm replay are accepted; see the retail qualification record.

Opt-in deterministic benchmark controls: `fixed_rtc_utc` (integer Unix
seconds in the supported PS2 RTC era, with JST offset), `require_native_vu1`
(boolean, requires an authenticated static inventory), `observation_join`
(boolean, requires asynchronous VU1), `deterministic_batch_limit` (8, 16
or 32, requires observation join), and `worker_profile` / `join_profile`
(booleans, asynchronous VU1 diagnostics). Observation join explicitly
selects field joins, disables first-service join and batch probing, and
only enables deterministic batching when a limit is supplied. Omitted
controls preserve the existing P40 plan. Use the existing Scripted pad
profile and explicit memory card with discarded writes. Measure diagnostic
runs separately from throughput. These settings do not recreate historical
PGO training or authenticate a retail replay; no performance claim follows
from plan admission.

`gs_packed_direct` is an opt-in boolean for the existing native WebGPU
PACKED event path (`PS2_GS_PACKED_DIRECT=1`). Headless P40 rejects it;
synchronous and asynchronous WebGPU are supported. Omitted or false
preserves the ordinary plan. No guest IR, runtime scheduling, or renderer
implementation changes are implied. Compare a warm control and candidate
with the same generation, runner, bridge, controller, card and static VU1
inventory. Require the same bounded workload, dispatch trace and framebuffer
outputs before accepting a throughput change.

### Python-independent graphical host configuration

The pinned R5900 submodule now provisions the Windows x64 MSVC wgpu-native
v29.0.1.1 SDK through CMake, retaining the existing release SHA-256. Complete
installed SDKs are reused (layout check, not per-file authentication), incomplete
nonempty destinations refuse, and downloads are authenticated before staged
extraction and locked publication. The archive size check occurs after download;
no new external package dependency is introduced. The Python installer remains
as a legacy/development reference. Native graphics CI configures with
`-DCMAKE_DISABLE_FIND_PACKAGE_Python3=TRUE`; explicit Python differential tests
may still be run separately. Unified native Windows build validation passed
at the earlier B9 checkpoint; check the current B11 runs for the latest code.

### Native P40 static VU1 admission

Typed P40 now accepts `vu1_aot` values `auto`, `static`, and `off`.
The canonical generated static inventory must have a matching LLVM receipt,
exact canonical manifest text, ordered table/program object names and matching
object digests. The selected runner embeds a SHA-256 over the manifest and
ordered object hashes at CMake configuration. The runtime checks the expected
identity before guest execution; a mismatch or missing static build refuses.
Explicit capture-only mode disables automatic static-table selection even when
using a runner built with an inventory. Existing runtime microcode matching
is unchanged. Build the selected runner against the canonical manifest with
`-DEE_VU1_AOT_STATIC_MANIFEST=<absolute canonical manifest path>`.
Existing legacy or native-built inventories are accepted by the same
canonical manifest/receipt contract. Configure and build against an unchanged
inventory; the identity is not a signature or proof against an adversarial
concurrent modification.

### Native static VU1 inventory preparation

`ps2_backend_llvm_cli build-vu1-static CAPTURE VU1_RECOMP COMPILER FRESH_STATIC_DIRECTORY [--register-pilots=256]`
verifies exact 16 KiB runtime captures, entry PCs and filename FNV-1a hashes;
uses the existing native lifter's supported-subset result; densely packages the
three existing exported functions and emits the unchanged static table ABI.
The supplied LLVM SDK Clang driver compiles portable O3 objects (the legacy
static default). The native backend verifies input/output SHA-256 identities
and publishes the canonical manifest and receipt only into a fresh directory.
Unsupported programs remain interpreter-only. Old static inventories are never
replaced; select a fresh inventory and rebuild the host runner explicitly.
The default excludes experimental register/scalar/CFG/profile variants
and host-tuned objects. Explicit `--register-pilots=256` selects the
qualified MAC liveness pilot only, passes that mask to each lifter invocation,
and records it in the published receipt alongside exact IR and object hashes.
Other masks are refused before staging. Higher qualified internal pilot bits
are not exposed by the pinned lifter's CLI; no implicit combination or fallback.
Use a fresh static inventory and rebuild the runner to select the pilot. Windows and Linux builder and static-linked fixture
validation passed at `cd6a871`.

Static host builds copy manifest/object bytes into a content-addressed private
build-tree inventory and recheck the staged identity before and after linking.
The static build must still use a trusted manifest and an ordinary build tree;
these are integrity checks, not signatures or adversarial concurrent-write
protection. CI tests matching/mismatching runner identities and native dispatch
using the directly linked static fixture. No production default change.

### Unified Windows production host bootstrap

From an x64 Visual Studio developer command prompt, set `PS2_CPP23_SDK` to
an installed LLVM 22 development SDK and run:

```bat
set "PS2_CPP23_SDK=C:\Dev\llvm-sdk-22"
call scripts_r5900\build_ps2_cpp23.bat
```

This uses a separate Ninja Release tree (`build-ps2-native` by default),
configures Python discovery OFF, builds the EE/IOP/VU1 host tools, LLVM backend,
ORC bridge and raylib/WebGPU launcher in one build, and retains the existing
pinned dependency provisioning. The replay batch discovers the unified tree
and SDK when available, with explicit path overrides taking precedence.
`PS2_CPP23_HOST_BUILD` and `PS2_CPP23_HOST_JOBS` override the bootstrap location
and parallelism. Pass an explicitly selected static `vu1-objects.cmake` as
the optional argument to build a matching static runner. Without it the
bootstrap configures capture-only host tools. Saved launcher settings remain
authoritative; fresh integrated launcher settings use the built runner and
ORC bridge. The SDK must already be installed; no Git updates, Python or
llvmlite installation, or retail execution is performed by bootstrap.

### Production dependency boundary

The unified native host and typed replay path require the installed LLVM 22
SDK, CMake/Ninja and the host C++ toolchain; no Python interpreter or llvmlite
installation is required for those paths. Pinned graphical dependencies are
provisioned by CMake. Five historical Python source files still participate
in translation provenance and must remain present in the checkout; they are
hashed, not imported or executed. A cold/warm synthetic replay fixture in
unified-host CI replaces those reference files with invalid Python text and
requires native generation and subsequent reuse to succeed. This is not a
claim that the entire repository or a hosted runner has no Python installed.
The native GUI's catalogue, legacy settings import, typed replay, Direct
Boot/Game and raw Native runner all use C++ transports. The Python-based
standalone launcher and batch scripts remain separate legacy tools.
B10 retail qualification is accepted with deferred visual live-patch effect;
B11 native-only frontend validation is tracked in the current continuation.

For the integrated Windows SDK/launcher configuration, the parent CMake
project discovers LLVM before creating the host targets so the SDK-selected
C runtime library is inherited consistently by the native backend, launcher,
raylib and host libraries. Standalone and legacy configurations retain their
existing runtime selection. No linker mismatch suppression is used.

### Retail live-miss response latency

The first SDBZ P40 retail run reached gameplay and staged missing entry
0x00408EA0 (156 supported instructions) against 15,926 existing functions.
The run was interrupted before a replacement response. The AOT path verifies
the full IR/object inventory, reuses/copies baseline objects and relinks the
library; the precise interrupted phase/time is not established. Windows
full-file digests now use the system BCrypt SHA-256 implementation, retaining
ordinary-file, size, timestamp and digest checks; Linux retains the portable
implementation. Streaming AOT miss phases report elapsed time. No verification
or ownership checks have been removed.

P40 can explicitly select the existing authenticated unpatched ORC discovery
mode with runtime.unpatched_orc=1 and an explicit orc_bridge path and SHA-256.
This admits the existing per-entry native JIT path rather than rebuilding a
full AOT replacement at each miss. It remains opt-in; the ordinary P40 preset
is unchanged. The bridge and positive discovery budget are still required,
and existing original-word/dispatch ownership checks remain in force. The
P40 combination needs retail qualification; planner coverage and existing
unpatched ORC synthetic coverage are not retail proof.

P40 additionally accepts an explicit boolean `headless` (default false),
disabling window, snapshots, asynchronous GS and GPU VRAM authority
without changing the selected SDK profile or ORC admission policy. CPU-only
headless execution cannot enable a WebGPU-dependent GS worker. This supports bounded hosted qualification of the
combined P40/ORC path. Streaming ORC discovery reports validation/lifting,
plan readiness and acknowledged journal verification with elapsed time;
these are wall-clock observations, not exclusively guest pause duration.

Ordinary ORC discovery distinguishes per-block instruction occurrences from
unique owned PCs. Overlapping CFG blocks may legitimately increase the
former; validate bounded occurrence counts against fully supported unique
function-scoped coverage, retaining unique mapped executable words and block
ownership. This does not relax the paired patch or cached raw-lift checks.
Retail regression: 0x0031bd1c has 425 occurrences, 420 unique PCs and 87
blocks. The legacy Python discovery reference still uses strict equality.

### Validation performance

Full authenticated IR and link-object inventory scans use up to four
bounded digest workers for inventories of at least 16 paths. Each file
still receives full content hashing and ordinary-path checks, with ordered
results and propagated read failures. Streaming generation validation logs
phase durations for shared IR/source fingerprints, toolchain/library,
IR/object inventory/link plan, headers/runtime objects and closing verification.
Ordinary ORC misses additionally report precheck, lift, plan and recheck
wall-clock durations; session termination logs the final log digest time.
This first optimization does not trust timestamps or skip content checks;
measure phase attribution before introducing incremental cache reuse.

The V2 generation selection transaction compares the middle link plan's
IR receipts to the freshly authenticated, metadata-bound source inventory.
Opening and closing full source scans remain, and native objects are still
independently hashed. Direct link planning and actual compilation/linking
retain their full IR scans. Warm preparation archives the already verified
source receipt under the same locks; cold/recovery archival still uses a
fresh scan. Closing ordinary discovery, patch stage and raw-lift consumers
share one full baseline check before cache publication. No persistent digest
cache or timestamp-only trust is introduced by this batch.

Ordinary ORC discovery now authenticates four fixed session artifacts (ELF,
runner, baseline library and ORC bridge) using session-local read guards
on supported local Windows NTFS. The guard hashes the held file, denies
write/delete sharing, checks file identity against a newly opened path at
each use and stays alive through finalization. If a guard cannot be obtained
or the platform/filesystem is unsupported, full SHA-256 is retained for
that artifact on every check. No persistent trust or timestamp-only reuse.
Mutable pointer, journal, patch plans, new IR and acknowledgements still
receive their existing independent checks. Closing full generation checks
remain. Streaming output and session receipt report guarded/full-hash counts.

Warm preparation also reuses its own opening shared-source verification
when selecting an existing native generation, while the same canonical IR
lock remains held. Current metadata and provenance hashes are checked
before reuse, and closing source verification and native-object hashing
remain mandatory. Standalone selection, cold generation and explicit
recovery retain their existing authentication paths. Each new process
still authenticates content; no persistent timestamp-based cache is used.

Ordinary ORC retains acknowledged raw IR in a separate profile-local
`jit-lifts` inventory. The existing discovery journal remains the authority
for exact IR SHA-256 and original executable words. Cache location includes
the journal identity, record and authenticated recompiler digest; no saved
metadata or object substitutes for current ownership checks. On a hit,
parse the verified LLVM entry switch, rebuild the plan from current reserved
and owned blocks, and require the normal runner acknowledgement. A missing
cache entry relifts; an existing conflicting entry refuses. Publish only
after verified acknowledgement and journal update. Older journals are
supported without cache bytes. The recompiler is now a fifth immutable
artifact guard candidate. Receipts report lift hits/misses separately from
ORC native object cache counts. Full generation validation is unchanged.

Stopped-session generation validation reuses the opening authenticated
source inventory only within the same locked session. It still binds current
metadata/provenance, hashes all native objects and checks full current shared
IR/source/toolchain/library content before any cache publication. This removes
one full IR scan at shutdown, not the final integrity check. The session
receipt records closing_generation_validation_ms (null when that check is
not required), and streaming output reports total finalization wall time
only after atomic receipt publication.

V3 NTFS pilot: `verify_incremental_file` verifies an independently supplied
expected digest and can issue a per-file USN checkpoint from a held
write/delete-denying NTFS handle. Reuse requires the same volume GUID,
journal ID, file ID, USN, size/write/change times and continuous journal
range. An unavailable journal, unsupported record, missing prior proof or
changed checkpoint uses full SHA-256. No volume/journal changes or privilege
elevation. This primitive is not yet connected to generation selection or a
persistent proof store; the default validation path remains unchanged.

V3 proof inventory pilot uses user-scoped Windows DPAPI to seal verified
checkpoints, bound to the absolute store path and independently supplied
SHA-256 generation scope. DPAPI protects integrity of stored bytes; it is
not a security boundary against arbitrary code running as the same user.
The caller supplies expected artifact digests independently of the store.
Invalid, missing or foreign proof falls back to content verification.
Bounded ordered four-worker batches record only verified stamps, and a
failed batch cannot publish. Explicit atomic replacement occurs under the
caller's enclosing locks after validation. Non-Windows uses full hashes
and never publishes a proof. Production integration remains opt-in and is
not wired in yet; recovery must continue to use full authentication.

Opt in on Windows with host environment variable
`PS2_CPP23_INCREMENTAL_VALIDATION=1` before launching the native CLI or
launcher. Normal warm preparation, runtime selection and closing selection
can reuse sealed NTFS proof records for canonical IR and native function
objects only. Expected IR hashes come from the generation receipt after
binding current metadata and provenance; object hashes come from the
receipt-authenticated native batch. All source, metadata, toolchain, header,
runtime-object, linked-library and receipt checks remain full. Proof storage
is profile-local, outside immutable generation directories. A missing or
invalid proof or unavailable journal falls back to full content hashing.
Standalone check-active, actual compilation/linking, new candidate activation,
explicit recovery and relink use the full verification path. Unset the
variable to disable this pilot. Linux ignores the opt-in. No speedup claimed
until actual journal availability and retail timings are measured.

Each opted-in generation selection reports total IR/object checks reused,
fully hashed and checkpointed, plus proof publication time. Counts include
both opening and closing scans where applicable; they are checks, not unique
file counts. A failure to publish does not imply no in-memory reuse; use
the actual counters to determine the effective path.

Use `ps2_backend_llvm_cli probe-ntfs FILE` as a read-only preflight on an
existing ordinary file on the same volume (prefer an actual retained IR or
native object). It reports baseline SHA-256, checkpoint availability,
whether a second observation actually reused the digest, and full-hash,
checkpoint and warm-check milliseconds. It never writes a proof or modifies
a generation. False availability/reuse is a legitimate full-hash fallback;
do not infer a speedup from successful exit. The probe measures only one
file and does not predict bulk-inventory timing. The P40 fixture exercises
the host opt-in through actual admission and finalization on both platforms.

The read-only `probe-ntfs-inventory DIRECTORY` measures a flat existing IR
or object directory using the same parallel full hash and incremental batch
verifier as generation selection. It reports file/byte counts, cold/warm
hashed/reused/checkpointed counts and wall timings. It uses an explicitly
in-memory inventory, never loads or publishes a persistent proof and does
not authorize generation selection. Use a representative complete inventory,
not only the largest file. Successful single-file retail observation uses
GUID root attributes (USN V3), now preferred; other read-only acquisition
methods remain fallbacks. Persistent proof costs and end-to-end startup/
closing latency require separate retail measurement.

Retail canonical IR measurement at 61abf39: 15,926 files, 957,280,489
bytes; full hash 10,736 ms, cold checkpoint 27,787 ms, warm reuse 27,664
ms (all files reused). The all-file pilot is slower on this workload and
should remain disabled for normal retail use. Optional diagnostic argument
`probe-ntfs-inventory DIRECTORY MIN_CHECKPOINT_BYTES` selects only files at
or above that size for checkpoint attempts; smaller files are fully hashed
against the same expected digest in both arms, never trusted by size. The
report includes threshold, candidate file and byte counts. This parameter
is diagnostic only; production policy and proof schema remain unchanged.

## V3.7 outcome — deferred for production

Retail canonical IR inventory (15,926 files, 957,280,489 bytes), normal
non-elevated Windows CMD, same SHA-256 results in each arm:

| Experiment | Full hash (ms) | Cold (ms) | Warm (ms) | Warm reused |
| --- | ---: | ---: | ---: | ---: |
| All files, 61abf39 | 10736 | 27787 | 27664 | 15926 |
| 1 MiB minimum, a2e281d | 10331 | 10464 | 10436 | 47 |

The selective arm covered 62,223,745 bytes (6.50%); remaining 15,879
files were fully hashed. Warm selective is 105 ms (1.02%) slower than its
own full baseline. These single-run measurements do not establish any
selective improvement, and exclude persistent proof costs. All-file reuse
was 2.577x as slow as full hashing. Actual NTFS V3 reuse works through the
GUID root attribute handle without elevation, but is not justified as
a production optimization for this inventory. Retain parallel full SHA-256.
Keep PS2_CPP23_INCREMENTAL_VALIDATION unset for normal sessions. The
experimental opt-in and read-only diagnostics remain available; do not
extend this experiment, benchmark persistent proof, or select a production
threshold absent new evidence and explicit scope approval. a2e281d passed
all 15 BACKEND jobs (47824915926).

Resume the outstanding B10 Hybrid JIT/live group retail acceptance using
the previously V6-qualified recovered host, without rebuilding/recovering
solely for the deferred V3 pilot. Native default switch and merge remain
subject to explicit approval.

Restart-only sparse/Hybrid boot support now permits full-word SW operand
changes with identical displacement and canonical NOP substitutions to/from
valid nontrapping immediate ALU instructions. These forms cover the earlier
documented progressive initialization replacements; original/projected
owner and dispatch coverage must still match, and boot injection, mixed
boot/VSync ownership and live boot toggles remain refused. Unsupported
sparse replacements report the PC and exact original/projected words,
mask and timing. Retail acceptance remains pending.

### Warm Full replay admission consolidation

User reports no visible camera change in 13332.7z and elects not to pursue
live visual behaviour. Acknowledged group transitions, graceful execution and
receipt authentication are accepted; actual camera effect is unverified and
not a B11 gate by user direction. Do not claim visual live-patch correctness
or request further live patch testing. The runtime applies original/projected
RAM words and clears native target/successor caches on VBlank; the receipt
alone does not establish that an affected camera instruction was reached.

The combined single Full replay path now defers the warm preparation's
full generation authentication to the existing runtime admission. This is
not reuse of prior digests across an unlocked interval: the pending internal
preparation has null selection and known-manifest, and binds the exact
active pointer digest across the handoff. The runtime acquires both locks,
performs the same complete source/object/link/toolchain/library verification,
rechecks pointer, game and typed plan identity, then archives the verified
source inventory and completes the normal preparation receipt. No prior
receipt can authorize runtime entry. Standalone prepare, cold generation,
recovery, Automatic, Quick probe, matched and Direct paths retain their
existing checks. Post-patch and closing generation checks remain intact.
The fixture checks one startup admission on warm Full replay, equal
preparation receipts and refusal of same-size restored-mtime IR/object
corruption. No NTFS V3 changes. CI pending; no measured retail speedup yet.
Changed emitter requires one explicit profile-5 recovery after CI passes
if doing a local timing smoke. Native default switch/merge still require
explicit approval.

### Post-patch validation consolidation

The warm Full replay admission consolidation at 10b64bf passed both
standalone builds, both LLVM builds and all four Linux fixture shards
(47843499945); Windows fixture shards were still running at review.
The executable-patch path also performed two full baseline source scans
after patch preparation, without streaming the validation timings. The
opening runtime source inventory is now reused for the middle link-plan
comparison under both continuously held runtime locks. All native objects,
link receipts, compiler/toolchain, metadata/provenance, fresh closing source
and library bytes, and the rederived original/projected patch plan are
still checked before executing the guest. The post-patch pass is now visible
in streaming output. No persisted hash reuse or skipped patch admission.
The existing warm Hybrid fixture uses streaming replay to assert two startup
admissions, one opening full source scan, one reuse, two native object scans
and two closing source/library checks, retaining guest effect and ORC cache
assertions. Estimated additional saving is one full source scan (~11 s on
the user's screenshot), not yet measured. Keep standalone, shutdown and
NTFS policies unchanged. Combined BACKEND CI required before local smoke.

### Combined startup consolidation — CI accepted

All 15 BACKEND jobs at ae137f8 passed (47845034627), including both standalone
and LLVM SDK builds, all eight fixture shards and both aggregates. The
warm Full replay single-admission regression, restored-mtime corruption
refusals, and streamed Hybrid post-patch scan-count regression passed.
The prior 13332.7z session.log directly confirms 27,003 ms preparation and
38,562 ms runtime validation, with a separate unreported post-patch pass
and initial IR authentication. The estimated saving is ~38 s in the
previously timed/redundant passes (27 s + ~11 s), plus the initial source
authentication avoided; no measured retail speedup is yet claimed.
Next: rebuild the unified host once, explicitly recover profile 5 once,
and run one short warm Hybrid JIT graphical session using the same isolated
camera diagnostic selection and stable developer environment. Do not repeat
live toggles or visual qualification; the user has deferred that behaviour.
Close game gracefully and return the recovery evidence and new session
folder. Expect one initial full admission and one post-patch admission
reusing the source inventory, both with object checks and closing source
verification. Preserve production PNACH, all previous generations and
journals; incremental validation remains unset. B10 accepted with the
visual limitation. B11 default switch and merge still require explicit
approval. No further speculative optimisation or repeated retail tests.

### Startup consolidation — retail acceptance (2860.7z)

PASS: profile 5 generation-6, same ELF, original metadata, code-patch
plan, runner and bridge identities and effective user settings as
13332.7z (session paths and parent HWND differ). New session log
shows deferred warm preparation, one full initial runtime validation
37,970 ms and one post-patch validation reusing the opening inventory
26,944 ms. Total timed startup generation validation 64,914 ms.
Old session logged 27,003 ms preparation and 38,562 ms runtime
admission, excluding initial IR authentication and the silent post-patch
pass. Estimating those two old phases from the old 11,023 ms source
scan and 38,562 ms full admission yields ~115,150 ms total and ~50,236
ms saved (~43.6%); this is an estimate, not measured end-to-end startup
time or an exact matched timing comparison. New closing generation
validation 27,028 ms and finalization 30,298 ms (old 27,407/30,746).
New patch stage is cold because the generation changed; no assertion
about warm patch-stage-cache latency.

3,956,737 guest dispatches, 58/58 presentations, exit 0, no timeout.
Short startup smoke did not reach native VU1 work (zero runs/fallbacks);
prior gameplay qualification remains the evidence for VU1. Four
timing-1 camera words and twelve projected owners with nine original
paired plans; all 21 plan digests, patch inventory, code VSync plan,
group plan, initial ack mask 1, runner log and final report SHA-256s
match receipt. No ordinary discovery or replacement/publication, no full
projected native library. No new toggles or claims of visual camera
correctness. The archive contains the session evidence, not the separate
recovery receipt; generation-6 admission and successful execution
establish the new generation was usable, not the independent recovery
procedure's timing or provenance history.

Startup consolidation accepted; all 15 BACKEND jobs passed at ae137f8.
No more local validation required for current scope. B11 native default
switch and squash merge of PR #205 still require explicit approval.
Preserve Python as an explicit legacy/reference path and retain existing
cache/provenance refusal gates. NTFS incremental validation remains off.

### B11 — mandatory native launcher

Maintainer approved removal of Python execution from the native raylib
launcher. Unified C++23 catalogue/settings/replay and native Direct Boot,
Game preparation and raw runner are the only launcher paths. The raw
Native runner already had a C++ supervisor (direct-runner-launch); reuse
it rather than invent a replacement. Build configuration now requires
the native backend and LLVM SDK emitter and a configured clang++ driver.
Remove Python path and backend toggle from the Game tab and ignore their
obsolete saved settings; continue saving the profile and other settings.
Preserve historical Direct tool transport IDs and settings indices, but
display native labels. Legacy settings import reads JSON using the native
CLI, never Python. A previously selected retained optimized pair remains
explicitly unsupported until a native mode is selected; do not silently
substitute another patch mode or import historical libraries. Standalone
Python scripts and differential tests are retained outside the launcher,
and existing reference script provenance fingerprints remain required.
Existing cache and runtime admission guarantees unchanged. Added unified
production smoke checking absence of fallback wiring and raw Direct
preview/help with invalid PYTHONHOME. [BACKEND][GPU] CI required; no merge
authorization implied. Retail startup validation remains accepted at
ae137f8. B11 accepted at bef0c51: [BACKEND](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47851172757)
15/15, [GPU](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47851172872)
5/5 and [native launcher](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47851173101)
2/2 passed. The production smoke with invalid Python references and
PYTHONHOME, raw Direct preview/help, and launcher protocol passed.
The native-only frontend has hosted validation; prior retail evidence
applies to the unchanged execution backend. The PR remains open pending
explicit squash-merge approval.

## Native maintenance refactor

See [roadmap](../docs/native-backend-refactor.md). The standalone CLI
`verify-ir-backup DIRECTORY` verifies unpacked historical IR backup
inventories using the existing strict JSON and full parallel content
digests. It is read-only and does not authorize runtime admission or
restore the archive. Legacy archive handling is not yet replaced.

`plan-ir-backup DIRECTORY` produces the legacy recovery inventory on
stdout for an already isolated IR-only tree with no existing receipt.
Save the output outside the input directory; no cache files are changed.
See the refactor roadmap for archive-ingestion limitations.

`create-ir-backup SOURCE FRESH_DIRECTORY` copies recovery files from a
quiescent displaced legacy tree, generates and checks a matching inventory,
and preserves all original bytes. `stage-ir-backup SOURCE FRESH_DIRECTORY`
copies an unpacked verified backup, including its original receipt, into a
fresh directory and verifies both trees. Both require an ordinary existing
parent outside the source. These are isolated maintenance operations;
they do not extract compressed archives or activate/restore a cache.

With `MIPS_BUILD_PS2_BACKEND_ARCHIVE=ON` and a libarchive development
package with LZMA support, the optional `ps2_backend_archive_cli` stages
ZIP/7z recovery archives using `stage-ir-archive ARCHIVE SHA256 FRESH_DIRECTORY`.
It verifies the archive digest and extracted legacy inventory, allows
only bounded portable recovery paths, and does not admit or restore a
cache. See the [refactor roadmap](../docs/native-backend-refactor.md) for
limits and build instructions. The default launcher/emitter builds are
unchanged.

`ps2_backend_archive_cli create-ir-archive BACKUP zip|7z LEVEL FRESH_DIRECTORY`
writes a ZIP/deflate or 7z/LZMA2 archive from a verified unpacked recovery
backup (level 1–9). It verifies the resulting archive by extraction and
complete inventory comparison before publishing it inside a fresh external
directory. Source files are retained. The stdout report contains the archive
SHA-256 and size; preserve it separately for later staging. No cache restore
or automatic source cleanup is performed.

The SDK CLI also accepts an explicitly selected recovery manifest from
a verified unpacked archive/backup:
`reconstruct-ir-backup ELF RECOMP SOURCE TOOLS BACKUP INVENTORY_SHA256 MANIFEST_RELATIVE FRESH_DIRECTORY TIMEOUT_MS`.
Provide the expected backup-inventory.json digest and an exact relative
translation-cache.json path. This runs the existing source-bound known-IR
reconstruction in isolation and records backup evidence; no automatic
cache publication or execution occurs.

For maintenance without guest execution, append an optional mode to
`prepare-disc WORKSPACE DISC RECOMP SOURCE TOOLS COMPILER PROFILE WORKERS TIMEOUT_MS`:
`prepare` (default), `existing` (require canonical IR), `reuse`
(require an authenticated existing profile), `relink` (new immutable
generation from verified IR), or `recover` (explicit existing recovery
policy). This uses the same locked preparation engine as the launcher;
no warm admission is deferred. The legacy overwrite/changed-source
refresh operation is not supported by these modes.

For a CMake build directory instead of an explicit recompiler executable,
use `prepare-disc-config WORKSPACE DISC BUILD CONFIG SOURCE TOOLS COMPILER PROFILE WORKERS TIMEOUT_MS [mode]`.
The native selector resolves BUILD relative to WORKSPACE, selects the
single/multi-config recompiler, and shares the exact prepare-disc mode
handling. No guest runner is required or launched. This does not migrate
historical llvmlite caches or permit changed-source IR replacement.

`ps2_backend_cli vu1-capture-plan CAPTURE_DIRECTORY` checks captured VU1
microcode names, FNV identities, aligned entry PCs and full SHA-256s,
using the same typed reader as build-vu1-static. Read-only, no LLVM
required, and no runtime admission. Non-.bin evidence is ignored.

`ps2_backend_cli binary-accounting guest|native|coff-payload FILE` reports
SHA-256-bound, read-only executable segment/section or COFF payload
counts, using the existing strict guest ELF mapping. Supports ordinary
COFF, bigobj, PE and little-endian native ELF32/64; 256 MiB input limit.
Diagnostic only, not linker output size prediction or runtime admission.

`ps2_backend_cli function-ownership METADATA [PC ...]` reports separate
instruction and dispatch-block ownership counts and sorted owner entries
for selected PCs, using the same strict reader as patch validation.
Requires complete owned_instruction_pcs metadata. Read-only diagnostic;
metadata SHA-256 is evidence, not source provenance or runtime admission.

`ps2_backend_cli ir-overlap DIRECTORY` compares one flat IR cache's
observed guest PC/block coverage and closed shared-tail candidates.
Includes per-file SHA-256 and per-module counts. Diagnostic only; not
native code equivalence, proof of removable duplication or runtime
admission. Historical attribution and object-size joins are available below.

Optional historical attribution: `ir-overlap DIRECTORY METADATA SNAPSHOT|- ELF|- LEDGER|- [LOG ...]`.
Metadata inventory must match; optional ledger is bound to the supplied
ELF digest. Historical logs are unbound caller evidence. Distinguishes
runtime misses, table siblings, static/nonstatic unattributed entries,
emitted coverage and dispatch ownership. No ledger writes.

`ps2_backend_cli ir-object-audit DIRECTORY OBJECTS_JSON [ELF|- LIBRARY|-]`
joins flat IR and complete object receipt inventories by basename and
SHA-256, reports executable bytes and optional descriptive binary sizes.
No runtime admission; 256 MiB per-file bound.

Object audit also supports existing matched-arm shared-module indexes via
the shared verifier, and combined attribution with extra arguments
`METADATA SNAPSHOT|- LEDGER|- [LOG ...]` after ELF and library. A ledger
requires the supplied ELF. Logical names are preserved, no materialization
or cache publication occurs.

Both overlap and object audit accept `--top=N` immediately after the command
(1–1000). Ranked mode retains at most N entries in each ranking, omits the
unrestricted shared_tail_regions array, and reports exact aggregate counts,
full module details and input identities. Rankings cover overlapping guest
modules, duplicated PCs, terminal blocks, multi-block tails and guest
modules by object/executable bytes. PCs remain numeric; terminal owner names
are limited to N. Object rankings exclude modules without guest annotations
(the complete object inventory and totals still include them). The default
without --top retains the existing unranked report. No runtime admission or
claim of bounded total analysis memory.

`ps2_backend_cli stopped-report REPORT MAX_DISPATCHES` shares the native
session finalizer's stopped report validation and receipt projection. It
checks schema, stopped snapshot, dispatch limit and 32 low GPR entries;
returns the existing seven-field summary with a digest of the exact input.
It is read-only and not an independent admission or execution proof.

`ps2_backend_cli runtime-observation REPORT PROVENANCE` reads explicit
historical first-boot.json and replay-provenance.json files. Checks schema,
terminal snapshot and consistent unsigned presentation counters; reports
source revision, environment, guest fields, dispatches, instruction attempts
and optional worker/runtime profile data with both input hashes. Does not
validate timing logs, images, archive CRC, or match the source to binaries.
Historical archive observations remain available through the Python tool.

`ps2_backend_cli runtime-timing REPORT PROVENANCE LOG [FIRST_DISPATCH LAST_DISPATCH]`
adds historical EE timing-log throughput to runtime-observation. Default
window is 35,000,000–39,500,000 dispatches. Requires a single terminal
record, monotonically increasing cumulative counters and matching report
fields/dispatches. Select the first observed samples at or beyond the
thresholds; missing or same-dispatch boundaries give null late_window.
Includes whole-run field/dispatch rates, elapsed/native/report/IOP/compile
wait deltas and successful presentation calls per second. SHA-256 binds
all three explicit inputs; 256 MiB per-file limit. Malformed recognized
records and timing rows after the terminal record are refused. This is
not exact dispatch-window timing, unique rendered FPS, capture validation
or matched replay admission. Historical ZIP audit remains independent.

`ps2_backend_cli runtime-capture REPORT PROVENANCE LOG RAW_PPM|- DISPLAY_PPM|- [FIRST_DISPATCH LAST_DISPATCH]`
combines timing evidence with explicit optional canonical P6 RGB8 capture
receipts. Use - for an omitted image. Require positive dimensions and exact
RGB payload length; check raw capture dimensions and file_written against
the stopped report. Display-corrected capture is independent; no assertion
about raw pixel equivalence or report dimensions. Hash every supplied file
and recheck the complete set before returning. The timing reader now also
reports historical aspect transitions, including 21:9 and 32:9. This is a
runtime-format reader, not a general PPM decoder or archive validator.

`ps2_backend_archive_cli runtime-archive ARCHIVE SHA256 FRESH_SCRATCH [FIRST_DISPATCH LAST_DISPATCH]`
reads historical runtime ZIP observations through the optional libarchive
executable. Supply the expected archive SHA-256 and an absent scratch
path under an ordinary existing parent in a trusted, quiescent workspace.
Requires the central directory; reads all regular payloads to completion
including unselected entries, with existing portable path, duplicate,
link, encryption, sparse-entry and expansion limits. Only the five fixed
runtime evidence names are staged; scratch is removed on success and
cleanup is attempted on failure. Required report/provenance/log and
optional raw/display images use the shared timing/capture readers. No
runtime execution, replay admission, arbitrary archive extraction or
recovery policy changes. Historical ZIP only; 7z runtime observations
are not supported. Decoder resource use is not a hard sandbox.

`ps2_backend_cli ee-pc-profile CSV LOG METADATA nested|flat [FIRST_DISPATCH LAST_DISPATCH]`
inspects historical inclusive native boundary profiles. Checks canonical
unquoted numeric CSV, unique aligned PCs, summary/count/dispatch-window
consistency, nested accounting and overflow. Reuses patch_pc and preserves
first metadata block owner as the historical lookup candidate (not proven
runtime ownership); reports ambiguous PCs/time and unresolved time. Outputs
ranked owners, top 100 PCs, count-only identity and exact input digests.
Default window 35,000,000–39,500,000; same -1024/+1025 tolerance as the
Python reference. Does not authenticate the runner, runtime or experiment.

`ps2_backend_cli ee-pc-profile-pair CSV_A LOG_A CSV_B LOG_B METADATA nested|flat [FIRST_DISPATCH LAST_DISPATCH]`
validates two raw profile/log pairs using the same metadata and window,
then joins candidate owners, including owners present in only one run.
Returns both profiles and mean inclusive, nested and residual native times,
non-idle instruction counts and a count_identity_match flag. Exact integer
and half-unit mean ranking avoids uint64 addition overflow; fractional
means are serialized as floating-point JSON. No matched execution claim.

`ps2_backend_cli vu1-worker-compare CONTROL EXPANDED slots|packed-p8`
compares explicit historical worker delta JSON objects containing
program_deltas and checkpoints. Join by registration index, verify exact
PC/code identity and unsigned counters, preserve repeated non-target
identities, and calculate exclusive nanoseconds per profiled pair and
relative change (null for undefined rates). slots is the general policy;
packed-p8 additionally requires the five original hot identities to be
unique and measured in both runs, and flags the three additional
transforms. Checkpoints are retained and compared descriptively, not
independently authenticated. Input SHA-256s are bound to parsed bytes.
No runner or matched workload verification, replay admission or runtime
changes. Retain historical Python experiment checks and oracle.

`ps2_backend_cli m2-dispatch-trace LOG REPORT [TOP MAX_RECORDS [CATALOG|- [REVISION]]]`
ports historical M2 offline host-dispatch accounting: final record per
ordinal, repeated/missing indices, bounded hot PC/edge rankings and phase
histograms, nearest preceding trace-dispatch annotations for IRQ/RPC
log events, final runner flag observations and optional descriptive IOP
catalogue count comparison. Defaults 12 ranked rows and 200,000 retained
indices; maximum 64 and 1,000,000 respectively. Input hashes are bound to
parsed bytes. Canonical ASCII trace tokens; unrelated/unrecognized lines
ignored, overflowing matched counters refused, JSON text must be valid
UTF-8. Historical reports may omit snapshot_kind, but explicit snapshots
must be stopped. No cycle, instruction, ELF or matched execution proof.

`ps2_backend_cli ee-instruction-trace NATIVE [REPORT|- LOOP_PCS|- [REFERENCE PROVENANCE]]`
validates canonical numeric attempt/PC/opcode CSV and its bounded trace
footer; optional stopped report and captured contiguous loop pattern.
An explicit already aligned reference with caller-supplied provenance
compares PC/opcode and reports only supplied matched cycle timestamps.
Equal reference cycles are allowed; native attempts strictly increase.
No synthetic EE cycles, independent hardware verification or runtime
admission. Up to 1,000,000 rows per trace and 256 MiB per input; UTF-8 BOM
and CRLF accepted, canonical unquoted decimal/hex fields only. Exact
input hashes and closing rechecks. Retain Python validation oracle.

`ps2_backend_cli vu0-trace-compare REFERENCE CANDIDATE` compares canonical
VU0 architectural JSONL traces. Exit 0 match, 1 difference, 2 malformed or
incompatible input (including different program/initial state). Exact
instruction, VI/VF lane, pipeline, status and data-memory evidence; first
100 diagnostics and total mismatch count, length differences take precedence.
Strict JSON, uint32 words/registers, integer counters and boolean flags
(historical numeric 0/1 m_bit is equivalent to its boolean value);
256 MiB per input, 1 MiB per line, 1,000,000 steps, exact-byte SHA-256 and
closing rechecks. Initial state can be partial, but supplied known fields
must be well-formed. Does not authenticate program bytes or hardware
execution. Existing Python PCSX2 differential oracle remains independent.

`ps2_backend_llvm_cli verify-ir INPUT.ll|DIRECTORY` checks textual LLVM IR
using LLVM 22's assembly parser and verifier, without retargeting or object
emission. Directory mode selects only immediate .ll files; no recursion or
internal globbing. Maximum 100,000 modules, 64 MiB each, 16 GiB total.
Reports SDK version, exact module sizes and SHA-256, and aggregate counts
only after all modules and closing checks pass. No cache or admission
changes; the legacy Python verifier remains an independent reference.

`ps2_backend_cli artifact-inventory DIRECTORY all|ir` reports recursive
regular-file SHA-256/size inventories for explicit developer inputs. IR
mode selects .ll/.bc; all mode includes empty files. Reject redirected or
special entries even when not selected. Limit 100,000 entries, 32 path
components, 4096 UTF-8 path bytes, and 64 GiB of selected input. Recheck
inventory and exact digests. No writes, compiler provenance or runtime
admission; use a quiescent ordinary tree, redirect stdout outside it.

`ps2_backend_cli verify-artifact-inventory DIRECTORY RECEIPT EXPECTED_SHA256`
compares a prior artifact-inventory observation against the current tree.
Store the receipt outside the observed directory and provide its exact
SHA-256 independently. The strict complete comparison refuses changed
selected files, counts, hashes or schema; the receipt is limited to 256 MiB.
No cache admission or compiler/source authentication is implied.

## Refactor acceptance

R1–R5 accepted at tested source a1b417c (15/15 BACKEND jobs,
[47929550545](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47929550545)).
R6 caller audit complete; no legacy or reference implementation removed.
See the [refactor roadmap](../docs/native-backend-refactor.md) for bounds,
acceptance history and retirement rationale. No new retail or throughput
claim follows from these diagnostic and maintenance migrations.

An explicit P40 VU1 pilot expectation refuses missing or different receipt masks.
The replay plan retains the checked receipt SHA-256 and revalidates the same
receipt before runtime admission; the runner's existing manifest/object
identity remains unchanged. This binds the selected receipt within the session,
not a signature or proof that a hostile producer used the declared flags.
