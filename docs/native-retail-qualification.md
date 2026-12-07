# Native C++23 retail qualification

Target: Super Dragon Ball Z (USA), SLUS_214.42 / DE2DF62D.

**Current result:** B10 and the startup-consolidation retail smoke are
accepted. Visual live-patch effect is explicitly deferred: acknowledged
transitions did not establish a visible camera change. No repeat retail
exercise is required for the accepted scope. B11 removes the GUI's Python
backend switch; see [current continuation](../CONTINUATION.md) for its CI
status. The following commands and results preserve the historical
qualification procedure, not a new test request.

Always use a fresh evidence directory; preserve guest caches, VU1 inventories,
discovery journals and cards. Use a stable compiler environment, particularly
PATH, INCLUDE, LIB and LIBPATH. The reference user's tested slot1.ps2 was
explicitly disposable; protect other memory cards. Do not continue after a
failed host build or admission refusal.

## 1. Prepare the unified host

From a Visual Studio x64 developer command prompt:

```bat
cd /d C:\Dev\MIPS-To-LLVM-IR-To-C
git switch feature/cpp23-backend
git pull --ff-only
git submodule update --init --recursive
set "PS2_CPP23_SDK=C:\Dev\llvm-sdk-22"
set "PS2_CPP23_HOST_BUILD=%CD%\build-ps2-native"
set "PS2_CPP23_BUILD=%PS2_CPP23_HOST_BUILD%\r5900"
set "PS2_CPP23_CLI=%PS2_CPP23_HOST_BUILD%\ps2_backend\ps2_backend_llvm_cli.exe"
set "PS2_CPP23_COMPILER=%PS2_CPP23_SDK%\bin\clang++.exe"
set "PS2_CPP23_CONFIG=Release"
set "PS2_DISC_ROOT=%CD%\PS2_GAME"
rem Keep the previously authenticated PATH unchanged on warm runs.
set "VU1_MANIFEST=%CD%\generated\SLUS_214.42_DE2DF62D\vu1\static\vu1-objects.cmake"
if exist "%VU1_MANIFEST%" (call scripts_r5900\build_ps2_cpp23.bat "%VU1_MANIFEST%") else (call scripts_r5900\build_ps2_cpp23.bat)
```

Stop if the build fails. The host is built with Python discovery disabled.
The existing canonical static VU1 inventory is selected if present; otherwise
the capture-only runner is built. Do not force admission of an incompatible
legacy manifest. Existing canonical IOP modules may be selected by P40.

## 2. Retry unpatched P40 using ORC

The first retail AOT attempt reached gameplay but was interrupted before
the first replacement response (PC 0x00408EA0). The new ORC combination
passed all 15 BACKEND jobs at 9ddb6e6, including both cold/warm profile-5
fixtures. Do not repeat the original full-library AOT miss experiment.
After successfully rebuilding the unified host, use a fresh evidence parent
(change the name if it already exists). The new emitter identity requires
an explicit profile-5 SDK recovery, preserving verified guest IR and
previous native generations.

```bat
mkdir runtime\cpp23-retail-b10-orc
echo {"runtime":{"session_mode":"Recover translation cache"}}>runtime\cpp23-retail-b10-orc\recover.json
set "PYTHONHOME=%CD%\runtime\cpp23-retail-b10-orc\missing-python-home"
call scripts_r5900\run_ps2_game_cpp23.bat runtime\cpp23-retail-b10-orc\recover.json runtime\cpp23-retail-b10-orc\recovery 5 8 0
```

Stop if recovery fails. Do not delete any caches or bypass a provenance refusal.
Hash the newly built bridge using the Windows PowerShell SHA-256 helper
from CMD, then explicitly select unpatched ORC. Verify the digest variable
is populated before writing the settings.

```bat
set "ORC_HASH="
for /f %H in ('powershell -NoProfile -Command "(Get-FileHash -LiteralPath 'build-ps2-native\ee_orc\ee_orc_native.dll' -Algorithm SHA256).Hash.ToLowerInvariant()"') do set "ORC_HASH=%H"
echo %ORC_HASH%
echo {"p40":{},"discard_card_writes":true,"orc_bridge":"build-ps2-native/ee_orc/ee_orc_native.dll","orc_bridge_sha256":"%ORC_HASH%","runtime":{"runtime_idle_skip":"1","unpatched_orc":"1"}}>runtime\cpp23-retail-b10-orc\p40.json
call scripts_r5900\run_ps2_game_cpp23.bat runtime\cpp23-retail-b10-orc\p40.json runtime\cpp23-retail-b10-orc\first auto 8 128 >runtime\cpp23-retail-b10-orc\first-console.log 2>&1
```

The above FOR syntax is for interactive CMD, not a batch file. The console
log includes supervisor phases and ORC admission timing; graphical playback
remains enabled. Play into a match, checking actual response at new guest
functions and approximate speed. P40 remains graphical and unlimited, with
40M dispatches and 600-second timeout; card writes are discarded. Stop
normally or allow the bounded session to finish. Exit codes 3 or 4 can
represent bounded stops. Return first-console.log and the first session
directory including hot-expand evidence, runner.log, runner-report.json
and session.json where present. If interrupted or refused, preserve the
partial evidence and stop. Return recovery output if recovery failed.

The first ORC run completed all 40M dispatches with 11 acknowledged misses,
no timeout and no AOT replacement. The warm run below has now also passed all 40M dispatches, ten successful
admissions, five object-cache hits and five new entries; all prior journal
records retained (16 total). It need not be repeated. Historical command: Use the identical host binaries, settings and profile-5 cache;
do not rebuild or recover again. A warm run may still encounter misses;
compare repeated-entry object-cache hits and successful acknowledgement.
Return warm-console.log and the complete warm session evidence. If the
warm path is refused, preserve the error and stop.

```bat
call scripts_r5900\run_ps2_game_cpp23.bat runtime\cpp23-retail-b10-orc\p40.json runtime\cpp23-retail-b10-orc\warm auto 8 128 >runtime\cpp23-retail-b10-orc\warm-console.log 2>&1
```

## 3. Launcher and patch controls

First/warm standalone qualification has passed and need not be repeated.
The initial embedded run (5212.7z) connected the renderer and admitted 24
ORC entries, but stopped at request 25 (0x0031bd1c) because overlapping CFG
blocks produce 425 instruction occurrences across 420 unique addresses.
The ordinary ORC coverage repair at 87b2d97 passed all 15 BACKEND jobs.
Before the embedded retry, close the old launcher and repeat section 1
from the same developer prompt, preserving the existing VU1 selection.
Recover the changed emitter identity explicitly in a fresh evidence folder:

```bat
mkdir runtime\cpp23-retail-b10-gui-repair
echo {"runtime":{"session_mode":"Recover translation cache"}}>runtime\cpp23-retail-b10-gui-repair\recover.json
call scripts_r5900\run_ps2_game_cpp23.bat runtime\cpp23-retail-b10-gui-repair\recover.json runtime\cpp23-retail-b10-gui-repair\recovery 5 8 0
```

Stop on any recovery refusal and preserve evidence. After successful recovery,
launch from the same developer prompt so the compiler/linker environment
matches. Do not delete prior caches or journal records.

```bat
build-ps2-native\launcher\ps2_launcher.exe
```

- Select SDK profile 5 and Full replay. Historical builds had a C++23 toggle;
  the native-only launcher no longer has one.
  For saved settings, verify disc, runner and ORC bridge paths:
  build-ps2-native/r5900/ee_game_runner.exe and
  build-ps2-native/ee_orc/ee_orc_native.dll.
- Clear selected patches, enable unpatched ORC, set discovery budget 128,
  enable window and embedded game, and select Full replay. Use a separate
  copy of the memory card (the GUI may persist writes).
- First test embedded unpatched playback, input, aspect and resizing,
  fullscreen, progress/output, and normal stop. Native launcher Full replay
  is not the P40 preset; do not compare its throughput directly.
- Test one already-known compatible patch selection via Hybrid JIT;
  disable unpatched ORC, set discovery budget to zero for live group
  controls, clear scheduled toggles and select only non-restart-only groups.
  Check the expected effect and toggle a live-eligible group, verifying
  acknowledgement/active status. If an actual miss stops this zero-budget
  session, retain evidence rather than bypassing the live admission gate.
  Preserve restart-only restrictions. Do not force historical retained pairs.
- Return the launcher session log and relevant native replay evidence under
  runtime/raylib-launcher, plus any visual or input issues.
- If testing card persistence, use a separate copy of a known card, never the
  primary save. Do not test destructive cache corruption on production data.

Clear PYTHONHOME when the native-only exercise ends. An invalid PYTHONHOME
is a useful smoke condition, not proof that the computer has no Python
installed. Hosted tests already cover cold/warm synthetic preparation,
recovery, static VU1 and IOP builders, patch admission and discovery. Further
retail tests should address only actual findings or uncovered acceptance
requirements. The historical test results below precede B11's approved native-only implementation.

### Latest embedded result and remaining exercise

The 15976.7z retry passed embedded execution and the exact overlapping CFG
entry: 150,800,420 dispatches, 32/32 admissions, 4,513/4,513 successful
presentation attempts. The user used forced stop, which terminates the
whole launcher job and can interrupt native receipt publication. The
missing final session receipt is not evidence of a backend defect.
Do not repeat the extended unpatched run or rebuild/recover. Complete the
remaining compatible Hybrid JIT/live-group exercise at 1x/Scale2x off.
Use the launcher **Close game** button (graceful renderer exit), not
**Hold to stop** (forced job termination), and allow the supervisor to
finish validation. Return the session folder with final session.json,
runner-report.json and logs. If live patch discovery is refused with zero
budget, preserve the evidence rather than bypassing restrictions.

## 4. Validation performance qualification (V6)

Supersedes the earlier no-rebuild instruction after the validation changes.
All 15 BACKEND jobs passed at 655431b (47806067933). Close the launcher,
repeat section 1 with the same static VU1 selection, then recover profile 5
once. Use a fresh evidence parent (rename if it already exists). Do not
remove the discovery journal, native objects, retained IR or old generations.

```bat
mkdir runtime\cpp23-retail-v6
echo {"runtime":{"session_mode":"Recover translation cache"}}>runtime\cpp23-retail-v6\recover.json
call scripts_r5900\run_ps2_game_cpp23.bat runtime\cpp23-retail-v6\recover.json runtime\cpp23-retail-v6\recovery 5 8 0 >runtime\cpp23-retail-v6\recovery-console.log 2>&1
```

Stop on recovery failure. Use the same P40 configuration as the earlier
40M retail pair, explicitly retaining 1x and no Scale2x. Card writes are
discarded. Run both arms separately with the same gameplay inputs as
closely as practical; allow bounded completion. Exit 4 is the expected
bounded stop. Do not run the second arm on a failed first admission.

```bat
set "ORC_HASH="
for /f %H in ('powershell -NoProfile -Command "(Get-FileHash -LiteralPath 'build-ps2-native\ee_orc\ee_orc_native.dll' -Algorithm SHA256).Hash.ToLowerInvariant()"') do set "ORC_HASH=%H"
echo %ORC_HASH%
echo {"p40":{},"scale":"1","texture_upscale":"0","discard_card_writes":true,"orc_bridge":"build-ps2-native/ee_orc/ee_orc_native.dll","orc_bridge_sha256":"%ORC_HASH%","runtime":{"runtime_idle_skip":"1","unpatched_orc":"1"}}>runtime\cpp23-retail-v6\p40.json
call scripts_r5900\run_ps2_game_cpp23.bat runtime\cpp23-retail-v6\p40.json runtime\cpp23-retail-v6\first auto 8 128 >runtime\cpp23-retail-v6\first-console.log 2>&1
```

```bat
call scripts_r5900\run_ps2_game_cpp23.bat runtime\cpp23-retail-v6\p40.json runtime\cpp23-retail-v6\warm auto 8 128 >runtime\cpp23-retail-v6\warm-console.log 2>&1
```

Return both console logs, session receipts, runner logs and reports (and
hot-expand evidence), recovery evidence and settings. Measure full
preparation/selection phase durations, ordinary guard count, fresh versus
retained lift preparation and acknowledgement timings for repeated PCs,
object-cache counts, closing generation milliseconds and final receipt
publication time. Historical P40 mean plan readiness 2.913/2.8403 s;
acknowledgement plus journal mean 3.212/3.1168 s. These are observed wall
latencies, not exact exclusive guest pause time. Different guest paths or
cache populations preclude a controlled overall FPS comparison. Do not
claim warm lift reuse if no repeated PCs were encountered. The subsequent
Hybrid JIT/live-control exercise uses the same recovered build, 1x/no
Scale2x, compatible non-restart-only groups and zero discovery budget.
Use graceful Close game. No default change or merge without approval.

### V6 outcome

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
ae137f8. B11 accepted at bef0c51: [BACKEND](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47851172757)
15/15, [GPU](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47851172872)
5/5 and [native launcher](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47851173101)
2/2 passed. The production smoke with invalid Python references and
PYTHONHOME, raw Direct preview/help, and launcher protocol passed.
The native-only frontend has hosted validation; prior retail evidence
applies to the unchanged execution backend. The PR remains open pending
explicit squash-merge approval.
