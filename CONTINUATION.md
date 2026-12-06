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

Last validated code commit: [`b28fec4`](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/commit/b28fec4fe22df411c355c92e2a3f93226c18782b).
All 16 reported workflows succeeded; [backend run 47656356758](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47656356758).

Latest implementation commit (excluding this documentation handoff):
[`f466d4a`](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/commit/f466d4ad8bf92058b752e0cae6031935e283e8f7).
B8h-g-c2 adds historical profile/recovery-root discovery, legacy live
`translation-cache.json` insertion-order fallback, and exact candidate
filtering before ranking. Unordered history still refuses.

[Backend run 47658062901](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47658062901)
completed with successful Linux LLVM and both standalone jobs, but the Windows
LLVM job was cancelled by the documentation handoff. Full validation remains
outstanding on the next code-bearing revision.
Check the run for the **implementation commit**, even if a subsequent
documentation-only commit skips backend CI. If documentation superseded
or cancelled that run, obtain actual backend validation on a code-bearing
revision before marking B8h-g-c2 passed. Do not treat a docs gate as proof
of implementation validation.

Latest implementation checkpoint: [PR comment 7458601520](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/pull/205#issuecomment-7458601520).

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
| B8h-g-c2: historical manifest compatibility | Implemented, CI pending |
| B8h-i-a: native legacy settings conversion | Standalone CI passed; LLVM pending |
| B8h-i-b: Direct preferences and launcher adoption | Implemented, CI pending |
| B8h-j-a: native Direct metadata/defaults | Implemented, CI pending |
| B8h-j-b1: Native runner Direct preview/execution | Implemented, CI pending |
| B8h-j-b2: Boot session and Game runner preparation/execution | Next |
| Production integration and retail qualification | Pending |
| Native default and production Python removal | Pending |

“Passed” denotes applicable synthetic/CI validation, not retail qualification.
No local tests are currently outstanding.

## Next actions

### B8h-i — Settings migration (implementation complete, validation pending)

1. Verify B8h-g-c2 backend CI; repair failures before claiming validation.
2. Audit Python launcher/backend settings operations and native launcher
   settings storage. Identify remaining Python invocations, persistent formats,
   defaults and migration behaviour.
3. Extend existing C++23 configuration infrastructure and pinned nlohmann/json
   to load, update and persist settings without Python. Preserve user paths,
   values, defaults and old configurations; do not redesign the UI or
   introduce a parallel settings system.
4. Add focused compatibility/migration and differential tests. Commit, push
   and record the results on PR #205.

### B8h-j — Direct tools (metadata/defaults implemented)

Audit all Direct tools and ancillary Python-backed commands. Distinguish
production functionality needing native replacement, existing native
functionality needing launcher integration, development-only scripts and
explicitly unsupported historical/experimental operations.

Port supported production operations in coherent batches, reusing existing
interfaces and executables. Inspect disc/IOP preparation, capture/bootstrap,
cache inspection and maintenance. Do not delegate production work to Python.

### Final integration and retail qualification

- Audit residual Python/llvmlite invocations and dependency discovery.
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

Latest implementation batch: native settings conversion `55b252e` passed both
standalone CI jobs (backend run 47659594289); LLVM jobs were still running.
The following commit adds Direct settings conversion, native metadata/defaults
and launcher adoption. Validate both BACKEND and GPU suites on the new revision
before marking settings complete. Continue with native Direct preview/execution,
then remaining production integration and consolidated retail qualification.

Direct settings/metadata batch: `89afafb`, backend run 47660044386,
launcher run 47660044384. Linux standalone passed; remaining jobs were active
when the next Direct runner batch was prepared. The Native runner Direct choice
now uses the C++ CLI and process supervisor, including literal argv preview,
validated presentation and memory card, fresh log and exit propagation. The
next implementation work is native replacement of the two preparation-backed
Direct choices, then remaining production integration and retail qualification.
