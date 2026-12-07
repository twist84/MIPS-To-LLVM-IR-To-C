# Native PS2 backend migration — historical checkpoint log

This is an archived copy of the migration handoff through B11 implementation
(commit bef0c51). Entries reflect the status and next actions **at the time
they were written**, not current instructions. Later entries supersede earlier
ones. See [current continuation](../CONTINUATION.md),
[retail qualification](native-retail-qualification.md) and
[backend reference](../ps2_backend/README.md) for current use.

## Original handoff and chronological record

This is the working handoff for the backend migration, not permanent repository
policy. Read [AGENTS.md](../AGENTS.md) for development and CI rules and
[ps2_backend/README.md](../ps2_backend/README.md) for architecture, supported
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

Last full BACKEND/GPU/launcher validation: [`99faafe`](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/commit/99faafecd337691559bb7523a4aca6dcefce51c1).
All 22 actual jobs passed at that revision:

- [BACKEND 47687566371](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47687566371): 15/15, both standalone builds, both SDK builds, eight fixture shards, two aggregates and selector.
- [GPU 47687566462](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47687566462): 5/5.
- [Launcher 47687566350](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47687566350): 2/2, real unified Windows bootstrap, CLI/runner smoke, cold/warm native replay with invalid Python references and PYTHONHOME, launcher protocol.

Pinned R5900: `f1766b9ce3851f1471fb4dfb36668c4c5d3600aa`.
Pinned R3000A: `b9133c7cd7ab4685ccc1c3c8e6f9cf011b708a4c`.

| Stage | State |
| --- | --- |
| B1–B6: configuration, disc/layout, patches, authenticated LLVM emission/linking | Passed |
| B7: supervision, live discovery/publication, patch execution and live groups | Passed |
| B8a–g-a: launcher, sparse/ORC/full projected patch pairs | Passed |
| B8g-b: historical retained optimized pairs | Deferred |
| B8h: session modes, recovery, settings, Direct Boot/Game, IOP catalogue, sibling batching | Passed |
| B9a–d: Python-independent replay, native IOP build/bootstrap, P40, WebGPU provisioning | Passed |
| B9e–h: static VU1 admission, builder, static-linked fixtures, alternate inventory and automatic profile | Passed |
| B9i: unified Windows host bootstrap | Passed |
| B9j: production dependency boundary and cold/warm synthetic replay | Passed |
| B10a: first retail P40 ORC run and SDK recovery | Passed |
| B10b: warm retail replay and persistent ORC reuse | Passed |
| B10c: embedded launcher and overlapping CFG retail admission | Passed (forced stop, no final receipt) |
| B10d: retail active patch/live controls and graceful session completion | Awaiting user |
| B11: native production default | Awaiting qualification and explicit approval |

Passed denotes synthetic/hosted CI validation, not retail qualification.
The remaining legacy Direct Native runner wrapper is Python-supervised;
the preparation-backed native Direct Boot/Game choices replace the supported
production workflow. Five reference Python files still participate in
provenance hashing, without executing them.

## Next actions

Perform the bounded retail qualification described in
[docs/native-retail-qualification.md](native-retail-qualification.md).
The first retail P40 AOT attempt was interrupted during its first miss.
The P40 ORC retry passed all 40M dispatches with 11 acknowledged admissions.
The warm run also passed all 40M dispatches, with five reused objects and
five new journal entries. Next check embedded presentation and supported
patch/live controls using the same host; no more standalone replay required. Do not delete caches or bypass provenance refusals.
If a first retail run fails, obtain its log/receipt and repair that issue
before requesting additional exercises. Do not require repetition of already
passed synthetic recovery/patch fixtures unless a real regression warrants it.

No native default switch or merge without explicit user approval.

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

First retail evidence (user archive cpp23-retail-b10.7z): reached match,
26.75M+ dispatches, screenshot guest speed 45.7%, present 23.8 FPS; last
snapshot had 55 VU1 native programs and zero interpreter fallbacks. Request
1 PC 0x00408EA0 lifted 156/156 supported instructions, 30 overlapping blocks
removed in staging, complete staged receipt with 15,927 functions; no
replacement directory or response or final session receipt. Interrupted
before completion, not a confirmed deadlock. Latest batch accelerates full
Windows file hashing through BCrypt without relaxing integrity, logs AOT
replacement phases and admits explicitly authenticated unpatched ORC with
P40 (still opt-in). CI pending. Retry after validation; do not delete caches
or request repeated unrelated retail exercises.

Follow-up: `528434c` passed WebGPU and unified launcher, both standalone
and SDK builds and Linux fixture aggregate; Windows fixture shards were
still running when checked. Latest batch adds a bounded headless P40 option
(default graphical behavior unchanged), end-to-end profile-5 P40/ORC
cold/warm execution and acknowledgement regression, and ORC miss timing
messages. CI pending; wait for full integration results before requesting
another retail run. No cache deletion or validation relaxation.

`ad326a0`: both standalone/SDK builds and generation, initial-preparation,
and live-discovery shards passed. Both remaining shards failed new P40/ORC
fixture at the stopped-report assertion (47693042402). Runner output was
not printed. Source inspection confirms headless P40 left PS2_GS_ASYNC=1,
which the runner rejects without an initialized WebGPU bridge. Latest batch
makes headless P40 CPU-only for GS (async and GPU VRAM authority off), leaves
graphical P40 unchanged, and prints runner.log on fixture startup failure.
CI pending. The older 528434c Windows run was partially cancelled by the
newer commit; do not claim its aggregate passed. No local retry requested.

`9ddb6e6` passed all 15 actual BACKEND jobs ([47694217239](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47694217239)), including both real profile-5 P40/ORC cold/warm discovery fixtures. GPU/launcher builds skipped by gate (not claimed as passed at this revision); their latest executed jobs passed at `528434c`. Retail retry now required. The new emitter identity invalidates earlier SDK generations, so explicitly recover profile 5 using verified canonical IR before replay. Retain old generations and all prior evidence. Follow the ORC retry commands in docs/native-retail-qualification.md. Do not switch defaults or merge.

Retail P40 ORC first run (user archive cpp23-retail-b10-orc.7z, code
9ddb6e6, documentation head df4185e): PASS. SDK recovery selected
profile-5/generation-2 from authenticated 15,926-function IR without guest
IR reconstruction; prior pointer backed up. Final stopped report: exactly
40,000,000 dispatches, exit code 4, exit reason DISPATCH (3), dispatch
status 1, no timeout, 4,881 GS fields. Runner log and stopped-report SHA-256
match session receipt. All 11 ORC requests acknowledged, journal has 11
entries, zero AOT replacement responses, no AOT append publication. ORC
cache: 0 hits / 11 misses / 11 writes, materialization 0.263934 s total.
Plan readiness mean 2.913 s (2.883–2.983), acknowledgement plus journal
verification mean 3.212 s (3.163–3.399), summed 35.333 s; these are
observations, not exact exclusive guest pause time. Performance CSV spans
73.184 s; wholly contained 37.5M–40M intervals total 3.300 s at 37.28 Hz,
not a deterministic gameplay benchmark. VU1: 55 programs, 324,069 native
runs, 20,418 interpreter fallbacks (15,209 no entry, 5,209 code mismatch),
14 captures, zero capture errors. No inference of gameplay correctness
from the report alone. The AOT stall is avoided on the ORC path; remaining
per-miss preparation latency is visible, not a confirmed deadlock. Do not
expand runtime optimization scope during backend migration without need.
Next: warm replay same settings and binaries (no rebuild/recovery), return
warm session and console log, then embedded and live-patch checks. Warm
object hits are expected only for repeated entries; existing journal alone
does not establish that misses are pre-admitted. No default switch/merge.

Warm retail evidence (cpp23-retail-b10-orc(1).7z): PASS. Same active
selection, runner, ELF and bridge SHA-256 as first run; log/report hashes
match session receipt in both arms. Exactly 40M dispatches, exit code 4,
no timeout, 10/10 acknowledged ORC admissions, zero AOT replacements,
no AOT publication. Five repeated PCs (00336360, 003388e0, 0033ce20,
0033ce40, 00338820) reused matching object identities; five new PCs added,
all 11 previous journal records unchanged, total 16. Cache 5 hits / 5 misses /
5 writes; materialization 0.051370 s. Plan mean 2.8403 s, acknowledgement
mean 3.1168 s (total 31.168 s), observed wall times rather than exclusive
pause time. Performance CSV ends at 72.481 s; 37.5M–40M contained intervals
5.751 s at 19.48 Hz versus first 37.28 Hz. Runs have different guest paths
(14.985B vs 23.465B attempted instructions; 3083 vs 4881 fields), not a
controlled performance comparison. VU1 710167 native runs, zero interpreter
fallbacks/captures/errors. Remaining per-miss preparation latency is an
optimization follow-up, not a failed admission. Next only GUI qualification:
embedded Full replay with unpatched ORC and positive discovery; then
compatible Hybrid JIT patch with unpatched ORC off, zero discovery for live
control and non-restart-only selection. Use a disposable card copy. No
production default switch or merge until explicit approval.

Embedded launcher evidence 5212.7z: authenticated renderer child connected,
24/24 ORC admissions, 52,452,352+ dispatches before request 25 at 0x0031bd1c.
Last snapshot 2,772/2,772 successful presentation attempts, 708,801 VU1
native runs and zero interpreter fallbacks. Exit 1, no final session receipt;
not a completed qualification. The lifter succeeded: 425 per-block instruction
occurrences, 420 unique owned PCs, 420/420 unique supported, 87 blocks all
inside owned PCs. The R5900 lifter counts occurrences by iterating CFG blocks
and independently deduplicates ownership. The shared paired-lift gate's
exact count equality incorrectly rejects ordinary overlap. Latest repair
uses unique function-scoped coverage plus bounded occurrence counts for
ordinary ORC only; retains strict patch/raw-lift gates, duplicate-address
refusal, original executable word and block admission checks. Compile-time
regression uses the observed counts and rejects incomplete/unsupported
coverage; actual retail entry still needs execution validation. CI pending.
No further local testing until verified. Changed emitter requires explicit
profile-5 recovery from authenticated IR after rebuild. GUI used 4x+Scale2x,
no P40 preset; do not compare speed with standalone P40.

`87b2d97`: all 15 actual BACKEND jobs passed ([47701707499](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47701707499)). Both SDK builds and all fixture shards passed, including the compile-time observed overlap count regression and existing live discovery tests. The exact retail function 0x0031bd1c has not yet been admitted in a repaired retail session. Next: rebuild unified host with the same static VU1 manifest, explicitly recover profile 5, launch GUI from the same x64 developer prompt and retry embedded Full replay with unpatched ORC. Preserve earlier session evidence and do not repeat standalone P40 runs. Patch/live controls remain pending. No default switch/merge.

Embedded retry (15976.7z, 87b2d97 code): 150,800,420 dispatches,
32/32 ORC admissions including formerly refused 0x0031bd1c as request 12,
4,513/4,513 successful presentation attempts, 1x scale and Scale2x off.
Runner stopped report RETURN (0); supervisor log ends at Finishing session,
exit 1 without session.json. User confirms they used the force-close button.
Launcher Hold to stop calls TerminateJobObject(job, 1), terminating the
supervisor as well as the runner. This is intentional forced interruption,
not evidence of a finalization defect. No backend code repair required.
Embedded execution and retail overlap admission accepted; graceful GUI
completion still needs a receipt. Combine that check with the remaining
Hybrid JIT/live patch exercise, using Close game rather than Hold to stop
and allowing final validation to complete. No rebuild, SDK recovery or
repeat of extended unpatched gameplay necessary. No default switch/merge.

Validation performance follow-up authorized before native default switch.
First batch: bounded four-worker full digest scans for shared IR and data-link
IR/object inventories, preserving input order, exceptions, content and path
checks. New 34-function link-plan fixture compares deterministic dispatch
with Python and rejects modified same-size IR/object and missing object.
Streaming validation phase timing, ORC precheck/lift/plan/recheck timing,
and session-log hashing timing added. CI pending. No claimed speedup before
measurement. Further incremental reuse must retain reliable change detection
and full explicit recovery; no timestamp-only authentication. The changed
backend identity will require recovery before the next retail exercise.

V1 34bade0: all 15 BACKEND jobs passed (47798765255). V2 first batch:
selection uses already authenticated canonical IR hashes for the middle
link plan, with both full outer source scans retained; native objects
still hashed. Warm preparation removes a redundant source scan for the
known-inventory archive (both locks remain held). Consolidate up to three
closing baseline selections into one before patch/raw cache publications.
Standalone link planning/actual linking and explicit recovery retain full
verification. New same-size, restored-mtime IR/object tamper refusals in
real generation fixture. CI pending. No measured retail gain yet. Remaining
V2 per-miss repeated large artifact digests, V3 cross-session incremental
validation, V4 discovery evidence reuse, V5 lightweight finalization and
V6 retail timing. Do not skip content checks merely based on mtime/size.

V2 be7e269: all 15 BACKEND jobs passed (47800351966). Next V2 batch
uses local Windows NTFS session read handles denying writes/deletion for
four immutable ordinary ORC artifacts. Authenticate held bytes and path
identity, then check current path identity on each admission phase. Other
platforms/filesystems or unavailable guards fall back to full SHA-256.
Full checks on mutable inputs and closing generation remain. Tests cover
protected write/delete refusal, digest mismatch, fallback mutation, release,
plus real patched/unpatched discovery integration and guard accounting.
CI pending, no measured retail gain. V3 persistent cross-session reuse still
requires a safe mechanism; no mtime-only trust.

V2 guard batch 7b7a9f6 CI 47802274095: standalone Linux/Windows builds,
LLVM builds, all Linux fixtures and Windows initial-preparation/generation/
remaining shards passed; Windows live-discovery still running when checked.
Additional warm launch optimization: reuse the initial full IR authentication
within prepare_disc_generation under the same IR lock, bind current metadata
and provenance hashes, keep full closing verification and all object hashes.
Warm preparation now reads canonical IR twice rather than three times,
excluding the subsequent independent runtime admission. No cross-process
trust. Added same-size restored-mtime IR/object corruption refusal tests on
warm prepare-disc; active pointer remains unchanged. New CI pending.
V3 persistent digest reuse deferred pending reliable authenticated change
tracking (mtime/size, even saved file IDs alone, are insufficient). Continue
with safe warm preparation and acknowledged ORC evidence reuse; no retail
speedup claim until measured. No default switch or merge.

V4 ordinary acknowledged lift reuse: cache exact IR only after runner ack
and journal persistence, profile-local jit-lifts, key bound to existing
journal identity/record and verified recompiler digest. Warm restore checks
journal IR hash, parses the LLVM entry switch, reconstructs current plan,
rechecks executable words and reserved/owned dispatch, requires fresh ack.
Missing retained IR relifts; corrupt retained IR fails closed. Recompiler
added as fifth guarded immutable artifact; authenticated source inventory
reused for journal lowering identity. Real patched/unpatched/P40 cold/warm
fixtures assert lift hit/miss counts and no relift folder on hit; corrupt
same-size/restored-mtime retained IR refusal before admission. CI pending.
No measured retail gain yet. Persistent cross-process digest cache remains
deferred; V5 finalization reduction next after validation. No default/merge.

V4 21c14e1 CI 47805256728: standalone builds passed; both SDK builds
failed on two std::string-to-JSON comparisons in ordinary lift publication.
Fixed via explicit json_text extraction; no fixture execution had occurred.
V5 batch also reuses the opening session source inventory for the closing
link-plan comparison under both existing locks after the runner stops.
Current metadata/provenance, all objects and the final complete shared
source/toolchain/library verification remain mandatory. One fewer full IR
scan at shutdown; no persisted hash cache or relaxed publication gate.
Session receipt records closing generation milliseconds; stream reports
finalization duration after receipt rename. Existing live discovery and
stream fixtures assert timing/receipt presence. New BACKEND CI pending.
No local test/rebuild until CI passes. V6 retail comparison still pending;
V3 persistent incremental cache deferred. No default switch or merge.

V4/V5 repair 655431b passed all 15 actual BACKEND jobs (47806067933),
including Windows standalone artifact guard, both LLVM builds, all eight
integration shards and aggregates. V1/V2/V4/V5 implementation validated.
V3 persistent cross-process incremental digest caching remains deliberately
deferred: no weakening authentication. V6 now needs retail timing. Rebuild
unified host once with prior static VU1 selection, recover profile 5 once,
then two graphical 40M P40 ORC runs at 1x/no Scale2x using identical settings
and similar input path. Preserve prior generations, journal, object caches
and memory cards. First encounters without retained IR still lift; repeated
entries on second run should reuse acknowledged IR. Compare phase timing
and repeated PCs, not overall gameplay speed on different guest paths.
Historical first/warm P40 mean plan 2.913/2.8403 s and ack 3.212/3.1168 s;
new guard counts, lift hits/misses and closing/finalization timings required.
Follow section 4 of docs/native-retail-qualification.md. Remaining live
patch control test still required after timing; same build/recovery. No
merge or default switch without explicit approval.


V6 retail evidence cpp23-retail-v6.7z: PASS. Recovery authenticated prior
guest IR and selected profile-5 generation-4. Both first/warm sessions
used identical selection, ELF, runner and bridge identities, completed
40M dispatches (exit code 4, dispatch status 1, no timeout), with 11/13
ordinary admissions respectively, no AOT replacement/publication. Both
log and report digests match session receipts; all 24 staged module
digests and accepted entries match. Five of five immutable artifact guards
active in both runs, no fallback hashing for those artifacts. Journal
52 -> 53 entries, all earlier records unchanged. First/warm retained lifts
0/11 and 10/13; native object cache 0/11 and 10/13 hits (11/3 writes).
First mean plan/ack 2427.64/2487.36 ms; warm all 599.92/647.38 ms.
Ten matched PCs: mean plan 2425 -> 43.9 ms, lift 2386.5 -> 5.5 ms,
verified ack 2477.9 -> 84.9 ms (96.57% reduction, 29.19x). Cached ack
range 76-115 ms. Fresh warm lifts 2411.67 ms mean, verified ack 2522.33
ms. Guarded precheck/recheck about 13 ms each. Total verified ack wall
latencies 27.361 -> 8.416 s across differing counts (not exclusive pause).
ORC materialization 0.192313/0.097840 s. Performance CSV ends 58.387/39.299
s; instruction attempts 13.965/12.424B, GS fields 2908/2572; not a controlled
throughput comparison. VU1 native runs 362690/384492, zero fallbacks,
captures or capture errors. Both final receipts published normally.
Finalization 28.139/28.164 s, closing generation 27.780/27.801 s; log hash
50/45 ms. Closing object inventory/link plan 14.802/14.856 s, closing
source/library 11.821/11.833 s. Warm preparation selection phases sum
27.524/26.871 s (excludes initial IR authentication); independent runtime
admission phases 38.904/39.073 s. Startup/closing scans remain costly;
no measured historical shutdown baseline, no further optimization
authorized by upload alone. V1/V2/V4/V5/V6 validated; persistent V3 deferred.
Remaining retail qualification: Hybrid JIT/live group, zero discovery,
compatible non-restart-only group, 1x/no Scale2x, disposable card, Close
game. Use existing recovered build; no further ORC replay or rebuild.
No default switch/merge without explicit approval.

User authorized V3 NTFS incremental validation after V6 retail timing.
First implementation batch adds protected-handle file USN observations,
volume journal identity and continuity, pure checkpoint comparison, and
expected-SHA-bound incremental verification primitive. Unsupported or
inaccessible journal and changed stamps hash full contents. Tests cover
synthetic rollover/rollback/recreation/identity/change-time/USN and live
same-size restored-mtime mutation with fallback reporting. No automatic
journal creation/elevation. Primitive only, not yet wired into generation
validation; persistent proof storage/trust and inventory-wide integration
remain next. CI pending. No measured improvement or default switch.

V3.1/2 ddcf501 CI 47811192236: both SDK builds/Linux standalone passed;
Windows MSVC standalone failed C4244 wchar_t-to-char volume GUID conversion.
Fix validates ASCII and converts explicitly. V3.3/4 add user-scoped DPAPI
sealed inventory, absolute path and independent generation SHA scope,
ordered bounded parallel verification of independently supplied expected
hashes, explicit atomic publication only after successful batches. Missing,
corrupt or foreign proof falls back to full content. DPAPI is not protection
against malicious same-user code; production integration must be opt-in,
recovery remains full. Tests cover cold/warm seal (when journal available),
foreign scope, corrupt proof and no publication after failed verification.
CI pending; no production call sites or measured speedup yet. Next V3.5:
wire expected IR/object hashes into locked selection with explicit opt-in,
retain full metadata/source/toolchain checks and test bypass/refusal paths.

V3.1–4 90ab22b passed all 15 BACKEND jobs (47812790747). V3.5 first
production integration: Windows opt-in PS2_CPP23_INCREMENTAL_VALIDATION=1,
normal warm prepare/runtime/closing selection only. Independently authenticate
metadata/provenance and generation IR hashes, authenticate batch receipt
before object checks; reuse sealed per-generation profile-local inventory.
Keep all other source/toolchain/receipt/library/runtime object checks full.
Warm initial IR scan deferred to locked generation selection when enabled;
explicit recovery/relink, candidate activation, standalone checks and actual
linking remain full. Existing real preparation fixture covers opted-in
cold/warm, same-size restored-mtime IR/object mutation and corrupt proof
fallback; CI pending. Next expose phase hit/hash counters and qualify actual
Windows journal availability/performance. No default switch or merge.

V3.5 d26d86c integration follow-up: report actual reused/hashed/checkpointed
check counts and separate proof publication milliseconds. Keep default-path
snapshot assertion exact by removing only the test-created optional proof
before continuing the pre-existing fixture. New CI pending. Counters are
per selection, including repeated scans, not unique files. No retail claim.

V3.6 qualification batch: d68e647 completed builds and all eight fixture
shards successfully; Windows aggregate queued at last check (47814463526).
Read-only probe-ntfs FILE reports actual cold checkpoint and warm reuse,
SHA-256 and timing without touching a proof or generation. Added direct
probe assertions, opted-in cold/warm P40 session fixture including closing
validation and guest environment exclusion, synthetic additional continuity
cases, real same-size restored-mtime replacement refusal, and verbose
standalone CI to make journal availability visible. New CI pending. Need
actual reuse evidence before retail benchmark; no default switch/merge.

V3.6 c3dfeda passed all 15 BACKEND jobs (47816008044), but hosted
Windows standalone and retail read-only probe both used full hashing.
Retail volume journal query succeeds without elevation and the selected IR
returns a V3 file USN record with a zero-extended 64-bit NTFS file ID.
Compatibility repair accepts V2/V3, verifies all V3 identifier bytes against
FileIdInfo and the legacy ID, refuses wider identities instead of truncating,
and reports per-observation failure stage/Win32 error/version in probe JSON.
Existing journal continuity and expected digest rules unchanged. CI pending;
repeat read-only probe only after build validation. No retail speedup claimed.

V3.6 fc5af97 passed 15/15 BACKEND jobs (47818777536). Retail repeat
probe fails before file record parsing: journal-query-before Win32 error 1
on the GUID volume opened with zero access. Same failure in hosted CI;
fsutil queryjournal succeeds on retail. Next repair tries read-only GUID,
verified drive-device and GUID root-directory handles, checks mount identity,
uses V2-sized journal query output with validated common V0 prefix, and
reports each failed acquisition method. No write access or elevation,
no change to expected digest or continuity gates. CI pending; repeat only
read-only probe after SDK build passes. No performance claim.

V3.6 retail checkpoint PASS at 9f2d75f (all 15 BACKEND jobs passed,
47820494783). User normal CMD probe on 6,449,771-byte canonical/retained
IR: V3 record, guid-root-attributes, no Win32 errors, cold checkpoint true,
warm reused true; full/cold/warm 13/11/4 ms. Successful method prioritized
first; all fallbacks retained. Added read-only probe-ntfs-inventory DIRECTORY
using real parallel full and in-memory cold/warm verification on flat IR/
object inventory; no proof publication or cache activation. Single large
file timing does not qualify bulk performance or persistent cross-process
reuse. CI pending. Measure bulk before full retail replay/recovery.

V3.7 bulk retail result at 61abf39 (15/15 BACKEND passed, 47822726494):
15,926 canonical IR files, 957,280,489 bytes, all 15,926 checkpointed and
reused in warm arm, no warm hashes. Full/cold/warm 10,736/27,787/27,664 ms.
Warm is 2.577x slower than full; do not enable all-file pilot for retail.
Single large-file gain does not generalize. Next focused experiment adds
optional diagnostic-only size threshold, authenticates all smaller files
with the normal SHA-256 routine and reports eligible file/byte counts.
Production calls retain existing opt-in behavior, no threshold selected as
a default. Compare one representative 1 MiB threshold before considering
any persistent proof or full gameplay exercise. If no meaningful benefit,
defer V3 bulk optimization rather than expanding scope. CI pending.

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

B10 992.7z link input refusal traced to PATH mismatch; restoring recorded
PATH resolves selection (4276.7z). Current catalogue all eight groups
restart-only; 512x448 4:3 nine boot words refused by sparse replacement
policy. Earlier repository fixture DE2DF62D.pnach documents original SW
operand changes at 0010681c/00106824 and NOP/immediate changes at 00199c08/
001064b0, matching the selected progressive replacement words. New scoped
boot full-word straight rule permits SW->SW at unchanged displacement,
NOP<->valid immediate ALU only. Existing ownership/CFG, no shared boot/
VSync owners, timing, authenticated original bytes and no boot injection
remain mandatory. Refusals identify PC/original/projected/mask/timing.
Compile-time cases cover documented pairs; integration exercises boot NOP
substitutions and refuses boot branch and timing-1 NOP. CI pending; exact
retail admission not yet proven. Separate eligible live group still needed.
Do not use primary memory card for retail patch validation.

## B10 progressive retail acceptance (18200.7z)

PASS at 79a4911, all 15 BACKEND jobs (47834235404). Recovered profile-5
generation-5, selected Native progressive 512x448 - 4:3, 1x/no Scale2x,
Hybrid JIT, zero discovery. All nine actual original/projected words match
the documented boot replacements; five affected owner plans accepted
(00104f20, 00105670, 001062f0, 001067e0, 00199b40), zero full projected
native links. Boot activation at dispatch zero; final patch active=1,
9 words, 2213 fields. Final SMODE2=0 and native GPU snapshot 512x448.
31,645,543 dispatches, 2,213/2,213 presentations, 282,998 native VU1 runs,
zero VU1 fallbacks/captures, no ordinary discovery or replacement.
Exit 0, no timeout, normal renderer disconnect and supervisor shutdown.
Session log/report and patch plan/inventory/all five owner-plan SHA-256s
match receipt. Closing validation 27,329 ms, finalization 29,212 ms.
ORC materialization 0.207946 s, five misses/writes. This is not a timing
comparison with the previous P40 workload. Settings identify slot1.ps2
and discard_card_writes=false, so disposable card use is not established.
No further progressive or ORC retry is needed. All eight groups in the
current PNACH are restart-only. Remaining B10 interactive live-group
exercise requires a separate timing-1-only eligible PNACH, no boot or
injected code and zero ordinary discovery. Use a disposable card copy.
Candidate: isolate the four original repository 16:9 camera LUI changes
from tests_r5900/fixtures/patches/DE2DF62D.pnach (no other writes or aspect
metadata); no claim of retail live admission until the actual certified
controller acknowledges both directions. This is a diagnostic camera
patch, not a complete widescreen mode. Use the same recovered host and
stable PATH; do not rebuild/recover solely for this test. No default
switch or merge without explicit approval.

## B10 interactive live retail acceptance (13332.7z)

PASS using the same recovered profile-5 generation-5 and 79a4911 implementation
as the progressive acceptance. The separate diagnostic PNACH contains only
four timing-1 LUI replacements: 002b1034 3c033f40->3c033f10, 002b12d4
3c023f40->3c023f10, 0040e360 and 0040e644 3c023f40->3c023f10.
Certified executable group bit 1, twelve sparse ORC replacement owners and
nine original paired plans; all 21 plan digests and inventory digest match.
No full projected native library. Zero ordinary discovery, no replacement
publication. Initial activation at dispatch 10730; seven interactive changes
at dispatches 22854797, 24901662, 27403330, 29544270, 30884962, 33168546,
35043178. Actual ack masks 1,0,1,0,1,0,1,0; all requests, ack files and
receipt digests match. Final mask 0 (VSync summary active=1 denotes the
scheduler, not the individual live group). Continuous 42188797 dispatches,
2602/2602 successful window presentations, 420991 native VU1 runs and no
fallbacks. Graceful renderer disconnect, exit 0, no timeout; final report,
log, executable and group plan hashes verified against receipt. Closing
validation 27407 ms, finalization 30746 ms. User confirmed slot1.ps2 is
empty/disposable; writes enabled. No separate card copy required. Visual
camera correctness is not independently established by the receipt; this
is an isolated toggle diagnostic, not a full widescreen qualification.

B10 complete; B11 production default and merge remain explicitly gated.
The user identified duplicate startup generation validation: 27003 ms in
preparation and 38562 ms on runtime admission, excluding the additional
unreported post-patch revalidation. Source audit: prepare_disc_generation
releases both locks before run_active_generation reacquires them. Proposed
follow-up before B11: carry an internal authenticated context under both
continuous locks, preserve standalone admission, actual mutation checks,
patch certification, closing verification and all provenance. Do not simply
trust the earlier JSON receipt across an unlocked interval. No measured
speedup yet; do not reopen NTFS V3. No rebuild or repeat B10 solely for
this documentation checkpoint. Implementation pending authorization.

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
ae137f8. B11 implementation pending CI, PR stays open.
