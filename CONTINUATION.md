# Continuation — native C++23 PS2 backend migration

This is the working handoff for the backend migration, not permanent repository
policy. Read [AGENTS.md](AGENTS.md) for development and CI rules and
[ps2_backend/README.md](ps2_backend/README.md) for architecture, supported
operations, commands and detailed limitations. Read the active PR description
and recent comments, and verify the current branch, HEAD, submodule pins and
actual CI jobs before acting. Live repository state takes precedence over this
checkpoint. Keep this file concise and refresh it at substantive handoffs.

## Active work

- Repository: https://github.com/twist84/MIPS-To-LLVM-IR-To-C
- PR: [#205 — Native C++23 PS2 backend migration](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/pull/205)
- Branch: `feature/cpp23-backend`, base `main`.
- Objective: replace the production Python preparation, recompilation
  orchestration, linking, patching, launch, recovery and supervision backend
  with the shared C++23 library and CLI. Supported end-user operation must
  not require Python or llvmlite. Python can remain for development and
  differential testing.
- Native execution remains opt-in until production parity and retail
  qualification. Do not merge or change the default prematurely.
- Keep LLVM-to-C work separate. Avoid unrelated optimisation/discovery work.

## Checkpoint — 2026-12-06

Last fully validated backend and launcher code commit: [`fbba43c`](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/commit/fbba43c9bc223eadc2eb7e69fdf38ef572573dce).
Both standalone, both LLVM builds, all eight shards and aggregate checks passed
([backend run 47672338404](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47672338404));
[launcher run 47672338479](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47672338479) passed.
Latest fully validated revision: `a0190a2`; all 22 BACKEND/GPU/launcher
jobs passed ([backend 47676113942](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47676113942),
[GPU 47676114102](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47676114102),
[launcher 47676114034](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47676114034)).
The CI-only revision `92129ef` passed both LLVM builds, all eight fixture
shards, both aggregate checks and both standalone jobs (run 47665895440).
Baseline warm-cache LLVM jobs: Windows 12m30s; Linux 7m04s.

Latest implementation batches (2026-12-06):

- `f466d4a`: historical manifest compatibility. Backend run 47658062901
  passed Linux LLVM and both standalone jobs; Windows LLVM was cancelled.
- `55b252e`: native legacy settings conversion. Backend run 47659594289
  passed both standalone jobs; LLVM jobs were superseded.
- `89afafb`: native Direct preferences, metadata/defaults and launcher settings
  adoption. Backend run 47660044386 passed both standalone jobs; LLVM jobs
  were cancelled by the following batch. Launcher run 47660044384 passed.
- `6e70b82` / `1cc3f34`: native Direct runner preview and execution and
  empty-path guard. Backend 47660687595 and launcher 47660687432 failed at
  compilation due to an out-of-scope presentation choice validator.
- `d3a561f`: restore validator scope; backend 47661060293 and launcher
  47661060405: both standalone backend jobs and launcher passed.
- `e84ba09`: read-only Direct preparation planning and ordered IRX list;
  backend 47661450881 standalone jobs and launcher 47661450799 passed;
  LLVM jobs superseded.
- `42d8882`: canonical Direct Game runner execution pilot; backend
  47662033886 initiated. The following batch adds Boot expansion/final
  replay orchestration on the same authenticated generation supervisor.
- `9627e89`: canonical Boot expansion/final pilot. Both standalone jobs in
  backend 47662358616 passed; LLVM jobs were in progress at handoff.
- `e9ac67d`: read-only native IOP diagnostics and explicit bootstrap selection;
  backend 47662934681 both standalone jobs passed, LLVM jobs in progress.
- `686e173`: native final-replay LOADFILE reconciliation and Boot catalogue
  integration, including ordered explicit automatic IRX selection; backend
  47663591480 initiated. Prior `e9ac67d` Linux LLVM passed, Windows superseded.
- `80209b5`: repeated canonical diagnostic destinations, retained prior
  bytes and derived sidecar output publication; all four backend jobs passed.
- `92129ef`: LLVM CI build-once fixture matrix (four shards per OS), all passed.
- `32c8cc7`: native read-only sibling table candidate index with differential
  coverage; backend run 47667539109 initiated.
- `b55c33d`: bounded live batched sibling append; run 47667848418 failed
  compilation on both platforms (string/JSON comparison in staged digest check).
- `bfe8526`: typed digest comparison repair and same-depth reference clone;
  run 47668347254 passed both standalone and both LLVM build jobs, plus
  Linux remaining fixtures. Linux live-discovery failed before native
  invocation because the new synthetic ELF table exceeded its file size.
- `e38c438`: Direct launcher Boot/Game native opt-in routing, shared
  build/config selection, native preview and help; CI initiated.
- `a33d676`: synthetic ELF extension, full BACKEND and GPU validation passed.
- `7353e84`: Python-independent launcher startup and opt-in typed
  command-line replay adapter/batch entry point; Linux standalone and LLVM
  build passed on run 47670142671, integration pending at the next checkpoint.
- `dc5a183`: IOP capture naming and identity inventory; full BACKEND/GPU passed.
- `de69ef2`: explicit native captured IOP module compilation and immutable
  bootstrap publication, real lifter/LLVM/ABI differential fixture; CI initiated.
- `fbba43c`: typed automatic IOP bootstrap after a valid guest stop;
  preserve guest exit and record independent build failure; BACKEND/GPU passed.
- `428c28e`: typed capture-only P40 preset with profile 5 admission, fixed
  runtime flags and typed diagnostics, safe static-inventory refusal; BACKEND passed.
- Latest batch: R5900 `7012d85` replaces Windows WebGPU SDK
  provisioning with pinned CMake download/extraction and locked staging.
  GPU/launcher configure explicitly disables Python discovery; CI pending.

Validate the latest code-bearing revision with actual BACKEND and GPU jobs.
Do not interpret cancelled/skipped jobs or a documentation gate as validation.
See PR #205 comments for subsequent checkpoints.

| Stage | State at handoff |
| --- | --- |
| B1–B3: disc, ELF, layout, configuration | Passed |
| B4–B5: session planning and patch catalogue/projection | Passed |
| B6: authenticated inventories, LLVM emission and native linking | Passed |
| B7: supervision, live discovery and patch admission | Passed |
| B8a–f: launcher integration and live patch controls | Passed |
| B8g-a: authenticated full projected pairs | Passed |
| B8g-b: historical retained optimized pairs | Deferred |
| B8h-a–f: replay modes | Passed |
| B8h-g-a: SDK recovery | Passed |
| B8h-g-b1–b3: ordered reconstruction, missing/corrupt IR recovery | Passed |
| B8h-g-c1: native known-inventory snapshots | Passed |
| B8h-g-c2: historical manifest compatibility | Passed |
| B8h-i-a: native legacy settings conversion | Passed |
| B8h-i-b: Direct preferences and launcher adoption | Passed |
| B8h-j-a: native Direct metadata/defaults | Passed |
| B8h-j-b1: Native runner Direct preview/execution | Passed |
| B8h-j-b2a: preparation-backed Direct argument planning / IRX list | Passed |
| B8h-j-b2b1: canonical Direct Game runner execution pilot | Passed |
| B8h-j-b2b2: canonical Direct Boot expansion/final pilot | Passed |
| B8h-j-b2c1: static IOP catalogue/imports and explicit bootstrap selection | Passed |
| B8h-j-b2c2: runtime IOP evidence and Boot catalogue integration | Passed |
| B8h-j-b2c3: repeated canonical diagnostic outputs and sidecars | Passed |
| B8h-j-b2c4a: sibling table candidate index | Passed |
| B8h-j-b2c4b: live batched sibling append | Passed |
| B8h-j-b2c5: Direct launcher adoption | Passed |
| B9a: native startup and command-line replay entry point | Passed |
| B9b1: verified IOP capture inventory and naming | Passed |
| B9b2a: native captured IOP module build/publication | Passed |
| B9b2b: post-session bootstrap | Passed |
| B9c: typed capture-only P40 | Passed |
| B9d: Python-free Windows WebGPU provisioning | Passed |
| B9e: canonical static VU1 inventory admission | Passed (planner/ordinary runner CI) |
| B9f: native static VU1 preparation | Passed |
| B9g: staged static-linked host integration | Passed |
| B9h: alternate inventory and automatic P40 profile selection | Passed |
| B9i: unified Python-free Windows host bootstrap | Implemented, CI pending |
| Production integration and retail qualification | Pending |
| Native default and production Python removal | Pending |

“Passed” denotes applicable synthetic/CI validation, not retail qualification.
No local tests are currently outstanding.

## Next actions

### B8h-i — Settings migration (implemented)

Verify full backend and launcher CI on the latest revision, including the
historical manifest compatibility work. Fix failures before claiming validation.

### B8h-j — Direct tools (native runner implemented)

Next: validate sibling batching and native Direct launcher routing. Audit
remaining production Python/llvmlite dependencies and explicit safe refusals.
Keep native execution opt-in until parity and retail qualification.
Distinguish supported operations from development-only scripts and unsupported
historical/experimental modes. Do not delegate production work to Python.

### Final integration and retail qualification

- Validate the new WebGPU provisioning with cold Windows GPU and launcher
  configuration; finish supported static VU1 selection with authenticated
  host build provenance; audit residual Python/llvmlite invocations and dependency discovery.
- Complete necessary session and IOP integration.
- Verify cold/warm preparation, persistent discovery, recovery, supported
  patch modes and live controls.
- Verify graphical standalone/embedded presentation, controller input,
  memory cards, cancellation, progress/output and process ownership.
- Qualify sustained retail gameplay and supported operation on an environment
  without Python or llvmlite. Prefer a consolidated retail test exercise.
- Only after qualification, switch native to default and remove the production
  Python requirement; preserve development/reference tests.

Use the Windows retail environment recorded in AGENTS.md when local commands
are needed. No local test request until remote work is exhausted or hardware
validation is necessary.

## Recovery scope and safe refusals

Native recovery supports SDK rebuilding, strict ordered guest reconstruction,
missing canonical IR, and transactional repair of corrupted/missing modules
with intact metadata and provenance. It retains prior IR/generations and
resumes interrupted promotions. Native content-addressed snapshots
(`ps2-native-known-ir-v1`) under
`runtime/<game>/recovery/ee-known-manifests` contain ELF identity, lowering
fingerprints, ordered module names/hashes and normalized map hash, not
executable cache receipts.

Remaining exceptions: ZIP ingestion, intentional lowering-source changes,
arbitrary legacy active-pointer migration, historical native artifact reuse,
unverifiable metadata/provenance, nonreproducible full-discovery inventories,
and guaranteed power-loss durability. Historical optimized-pair admission is
deferred because its accepted R5900 revisions differ from the pinned revision.
Preserve safe refusals; do not bypass authentication to finish the migration.
Revisit exceptions only if necessary for an agreed production workflow.

## Working procedure

Follow AGENTS.md and the actual workflow definitions. Use `[BACKEND]` for
backend code, `[BACKEND][GPU]` for launcher changes requiring both suites,
and `[DOCS]` first for documentation-only changes. Check actual applicable
Windows/Linux standalone and LLVM SDK jobs, not just workflow conclusions.

Implement, test, commit and push coherent changes on the assigned branch.
Keep PR checkpoints accurate; prefer comments while CI runs, consolidate the
PR description at completed milestones, and refresh this handoff as needed.
Continue independent work while CI is active when safe; do not stop merely
to wait. Ask the user only for genuinely necessary input or approval.

Latest batch: R5900 `f26234f` binds the configured static VU1
manifest and object bytes to the runner; native P40 verifies the canonical
receipt and manifest and passes the expected identity. Explicit off suppresses
static autoselection. Native static preparation and stronger immutable build
publication still need implementation. Full BACKEND/GPU validation pending.

`79e4648` passed all 22 BACKEND/GPU/launcher jobs (47677693217,
47677693205, 47677693301). Latest batch implements native static VU1 capture
verification, dense packaging, portable Clang O3 compilation and immutable
fresh-directory publication. Real capture/lift/compiled table execution and
refusal fixtures run in both LLVM build jobs. Static-linked runner build
admission, concurrent configure/link integrity and retail remain outstanding.

B9f validation at `8ffd334`: Windows passed builder execution and all fixture
shards; Linux failed native VU1 preparation before compilation. The original
Clang symlink was incompatible with the strict process supervisor; the next
batch invokes the canonical compiler with explicit GCC driver mode and prints
child logs on failure. R5900 `f1766b9` stages content-addressed static
link inputs and verifies them before/after linking. Both backend build jobs now
also reconfigure and exercise the real static-linked runner/fixture after packing
the ordinary runner bundle. Full BACKEND/GPU CI pending; retail not qualified.

Latest fully validated code revision: `cd6a871`, all 22 jobs passed
([BACKEND](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47681040215),
[GPU](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47681040198),
[launcher](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47681040225)).
The Linux compiler repair and real static-linked VU1 fixture passed on both OSes.
Latest batch adds typed alternate static manifest selection and PROFILE=auto
for the native replay adapter (P40 profile 5, otherwise 0), enabling fresh
inventories to be selected without replacing an existing canonical inventory.
BACKEND validation pending. Remaining: host bootstrap usability, production
dependency audit, consolidated retail validation and approval of native default.

`337725f` passed all 15 actual BACKEND jobs (47682556373); GPU/launcher
builds were intentionally skipped. Latest batch adds explicit unified Windows
host bootstrap using the installed LLVM 22 SDK and Python-disabled CMake,
with EE/IOP/VU1/ORC/backend/launcher targets and optional static manifest.
Native batch resolves the unified outputs, and fresh integrated launcher
settings select the built runner/bridge. GPU CI now exercises the actual
bootstrap; full BACKEND/GPU validation pending. SDK installation remains an
explicit prerequisite. Native default is unchanged.

At `fa8945c`, BACKEND 15/15 and WebGPU 5/5 passed; unified launcher
failed Clang C++23 compilation at two IID_PPV_ARGS macro expansions
(47684291423, job 146192265810). Latest batch uses the explicit SDK interface
IIDs without Microsoft language extensions or warning suppressions. Adds a
unified-host cold/warm replay regression using intentionally invalid Python
provenance inputs, with a bounded headless synthetic ELF and native CLI.
Production audit distinguishes provenance-only Python files, optional legacy
execution (including the explicitly selected Direct Native runner wrapper),
and native preparation-backed Direct Boot/Game. No native default change.
Full validation and retail qualification remain pending.

`cf66649`: BACKEND 15/15 and GPU 5/5 passed (47685728490, 47685727445).
The COM compilation repair passed, but the unified launcher link failed on
MD_DynamicRelease versus MT_StaticRelease (47685727444, job 146196751773).
Latest repair discovers LLVM at parent directory scope only for integrated
Windows SDK/launcher builds, before creating any host targets, so its CRT
preference is inherited consistently. No mismatch suppression. Unified host
and cold/warm production smoke are still unvalidated; retail not requested.
