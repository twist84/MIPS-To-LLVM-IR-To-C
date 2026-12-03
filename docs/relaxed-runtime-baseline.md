# Relaxed runtime timing: P2 baseline evidence

Keep the completed aspect-ratio work independent of this phase. Do not
alter guest IR, clocks, DMA, VU or GS rendering until the baseline is
established.

## Observational evidence

`audit_runtime_baseline.py` reads existing retail ZIPs without altering
them. It checks CRCs, unique entries, terminal timing/report agreement,
monotonic progress records, presentation counters and raw PPM dimensions.
It reports the whole-run and sampled 35M–39.5M dispatch window rates,
compile wait, guest instruction attempts, presentation calls and VU1
worker counters. Missing capture data or a short workload is not zero
FPS. The report does not equate fields, draw calls and unique frames.

Example:
```
python tools_r5900/audit_runtime_baseline.py path/to/runtime.zip
```

## Matched performance gate

Use the existing authenticated patch PGO artifacts and replay infrastructure
rather than the live GUI logs as the benchmark. Preserve the ELF, disc,
patch groups and activation plan, memory card, fixed RTC, PAD recording,
native VU1 inventory, DLL hashes, toolchain and host configuration.
Rebuild and authenticate host artifacts for the merged source revision;
do not reuse a source-bound receipt as if it authenticated a new binary.
Keep instrumented attribution separate from repeated unlimited throughput
measurements. Record wall time, actual instruction attempts, guest field
progression, raw PPM identity, presentation counts, worker waits and
audio health independently. Reuse the existing A/A/B methodology.

For relaxed timing, use explicit functional checks in addition to
deterministic mode hashes. A guest clock jump or discarded presentation
must not count as an improvement in executed gameplay throughput.
Unique-frame and actual GS-rendered-frame rates and frame-time percentiles
need dedicated counters; do not infer them from guest fields or draw totals.

## First independent runtime candidates

- `PS2_VU1_BACKGROUND_POLL_BACKOFF=1..64`: 1 disables. Only
  unrestricted async VU1 with fixed stride 1 is supported. Backoff
  doubles after unsuccessful opportunistic polls up to the configured
  limit. Explicit waits, interrupt masks and active PATH3 bypass the
  throttle; attribution mode bypasses it as well. This may provide no
  gain when interrupt masks are continuously active.
- `PS2_GS_PRESENT_INTERVAL=1..4`: 1 preserves existing presentation.
  Larger intervals skip only host composition/presentation, not guest
  draws. Force a present on source geometry/mode, surface or aspect
  changes, discontinuities and failed previous presentations.
- `PS2_GS_ADAPTIVE_PRESENT=0/1`: 0 disables. Requires a window, fixed
  interval 1 and locked speed. A host deadline miss of at least 16 ms
  permits at most one consecutive intentional skip. No EE clock or
  instruction changes. Both presentation experiments reject GS capture
  mode. Skipped fields retain committed GS draw submission and are
  counted separately from actual present attempts.
- Interlaced presentation can lose temporal history when fields are
  omitted; visual quality is not yet accepted. The raw GS snapshot is
  still captured at the terminal dispatch boundary.

Do not change default policies before functional and performance validation.

## Matched replay matrix

`replay_relaxed_runtime.py` authenticates the retained P6e.4h patch
receipt, guest PGO DLLs, the P6e.4f native VU1 inventory, card and controller
recording. It configures a new isolated host build on the current checkout,
trains fresh host PGO (or accepts an explicitly unprofiled host ablation),
and records two counterbalanced repeats per arm.

The scheduler suite uses headless unlimited runs: deterministic observation
join, relaxed publication with field fences, unrestricted publication,
fixed background stride 32, and bounded backoff 32. The presentation
suite uses unlimited windowed runs: every field, every second field, every
third field. The locked suite compares ordinary 100% pacing with adaptive
presentation. Do not compare locked and unlimited rates as equivalent.
Each run retains raw reports, traces, original and display PPMs, and
actual field, instruction, worker and presentation counts. Differences
are evidence, not automatic acceptance. A failed native execution or
patch activation stops the matrix and produces a diagnostic archive.

No guest PGO retraining or source IR regeneration is performed. Host
PGO is freshly trained because the old host profile is source-bound.
The evidence ZIP excludes the isolated CMake build tree.

### Retained pair admission across host revisions

The ordinary launcher still requires current-source guest link provenance.
The relaxed runtime replay authenticates the historical runtime pair against
the exact accepted P6e.4h archive receipt, all retained file hashes, current
native target, linker tooling, projected ELF, ownership and data plan. The
historical source map is not required to equal the newly rebuilt host's
source map. No retained receipt is edited or republished. This is an
experimental cross-host execution, not an ordinary launch approval.
Preflight verifies the historical host and pair before compilation; use
`--preflight-only` with a fresh output path for a no-build check.

## P1 result and P2 selection

P1 repair (SHA-256 162ea4be62c4bea8c6cfbc581cfed8435c2f1b16fa781b4a18bb70eedef8bc49) completed all 20 measured runs. Deterministic headless 29.794 fields/s; field join 49.348; unrestricted 48.548; fixed stride32 44.739; backoff32 50.851. All relaxed arms changed guest reports/traces. Fixed stride changed both terminal images and field counts; backoff suppressed zero polls in both repetitions. Neither is selected. Field join retained both final raw images and 2508 fields but is still a functional candidate, not an exact replacement. Presentation-only skipping retained exact reports/traces/raw images with under 1% late throughput gain.

P2 reuses the hash-authenticated P1 runner directly from the ZIP, with the same guest DLLs and patch pair. It runs 6 unlimited window comparisons (full deterministic, field join, field join interval2), 4 locked window runs with audio enabled, and 4 separate periodic field-capture diagnostic runs. No new compilation. Compare audio counters, raw captures at equal guest fields, late presentation call rates and executed field progression. Do not use diagnostic capture timing as throughput evidence. No actual guest rendering skipping or default promotion yet.

## P2 result and P3 selection

P2 archive SHA-256 a3d28bd4f1e1b2befc0ccd98a25932a3f29a9c300511345731c2f71ff0e99eb0. All 14 runs completed. Windowed deterministic 27.671 fields/s, field join 42.162 (+52.37%), field join interval2 42.178 (+0.037% vs full presentation). Locked audio 28.333 vs 44.463. All 14 terminal raw images matched; both field-join capture runs matched all 21 sampled fields exactly (42/42 total). All field counts 2508 and patch activation points matched. Relaxed terminal registers and trace differ, with instruction attempt deltas approximately -16k to -19k out of 12.137 billion. Audio mean underrun 23008 -> 7648, rebuffer 131 -> 68, prebuffer silence 505680 -> 200880. Still not full-speed or audio-clean. No default promotion.

P3 uses `replay_relaxed_window.py --phase p3` with the exact P2 archive. Reuses the same runner without compiling. Ten unlimited full-presentation throughput runs compare field join against grouped IOP quiet/clock/ready-cache optimizations, grouped VIF staged code/unchanged code/narrow UNPACK optimizations, shared-L3 placement, and IOP+VIF combined. Two independent attribution runs compare deterministic and field join with runtime/IOP/VU1 profiling enabled. Attribution timings are excluded from throughput means. Grouped improvements require follow-up ablation and visual/audio validation. No new guest timing changes.

## P3 result and P4 selection

P3 archive SHA-256 387ffbd741b560ff7e8c6a66122a6fbd06e8af0d190399221501621ce03b5af5. 12/12 complete; all raw PPMs matched. Field-join control 42.625 fields/s, IOP 42.880 (+0.60%), shared-L3 42.766 (+0.33%), VIF 40.052 (-6.04%), combined 40.117 (-5.88%). The VIF-only group advanced 2511 instead of 2508 fields. No candidate accepted. Even the two relaxed controls have differing sampled traces, so exact execution is not guaranteed. Instrumented field-join EE native boundary 6.813s, IOP service 5.313s, device service 1.547s, worker wait 0s; worker compiled execution 9.975s independently. Program PC 0x730/library index 52 accounted for 5.795s of worker compiled exclusive time. Approximately 50M background polls in uninstrumented field-join runs.

P4 keeps the same runner, full presentation and field fence: two reversed passes of field-join control, stride 2, stride 4, quad fastmem, all guarded fastmem, 60-second report snapshots/4096 report clock stride, and ineligible idle lookup elimination. Fine IOP kernel attribution is a separate diagnostic run, excluded from throughput means. Existing guest library may not contain all fastmem lowerings; runtime configuration does not establish that the path is exercised. No new guest IR or host compilation; no new default. All visual and architecture differences remain evidence rather than automatic admission.

## P4 result and P5 experiment

P4 archive SHA-256 238019a8891e8b9d2a1f954e6357725ac0a1688084bd89bee622cb7f9d6d1790. 15/15 completed with identical final raw and display images and 2508 fields. Mean field-join 42.571 fields/s; stride2 40.299; stride4 41.262; quad fastmem 41.198; all fastmem 41.276; lean reporting 41.463; idle lookup 41.492. None selected. Stride4 reduced 50.10M polls to 12.56M without gain. Instrumented IOP 36.39M batches, 25.25M without guest instructions (69.38%); no-guest sampled kernel total 19.167ms, guest 17.998ms (1-in-256 sampling, not exclusive full runtime). No-guest sampled idle advance largest measured kernel phase. Native and IOP service remain primary CPU targets.

P5 adds opt-in PS2_IOP_IDLE_SERVICE_QUANTUM=1..64 (1 default). A known strictly future IOP idle event and bounded outstanding debt are required at each checkpoint. Field transitions, pending IRQs, active SIF DMA/RPC, reboot, callbacks, non-native stops and final dispatch bypass deferral. Debt is retained and budget-stop residual debt rejected. This is experimental relaxed scheduling across EE boundaries; no general pre-MMIO equivalence proof. No cycles are intentionally discarded, no guest IR modified. Run replay_relaxed_runtime.py --suite iop-quantum --p4-prior <P4 zip> with fresh host PGO: two counterbalanced passes of control and quantum 8/32/64 (eight measured runs). Record actual deferrals and maximum debt; compare all runs to P4 raw image, plus matched new-runner control. No default promotion.

## P5 result — reject idle IOP service quantum

Reported retail evidence: relaxed-runtime-p5.zip (8/8 completed; SHA-256 07ec355f750428a138bf5f00b55102b99ad73e9e984c6be26893b5d9e40c7913; ZIP CRC and all eight raw report, raw and display image hashes independently reverified). Full-presentation field join remains the control.

| Quantum | Late fields/s | Runtime (s) | Mean kernel invocations (millions) |
| --- | ---: | ---: | ---: |
| 1 | 42.89 | 27.95 | 36.379 |
| 8 | 42.12 | 29.15 | 22.378 |
| 32 | 41.93 | 29.12 | 18.624 |
| 64 | 42.01 | 29.13 | 17.859 |

All deferred arms cleared outstanding debt but advanced additional guest fields and changed terminal raw framebuffer hashes. Quantum 64 reduced kernel invocations by approximately 50.9% without improving throughput. Reject all three deferred arms; retain quantum 1. No further work on this particular deferral policy without new evidence. The guarded implementation is retained temporarily to reproduce the negative result, not as an accepted optimisation or default.

## P6 — native VU1 and critical-path attribution

The P3 native program at entry PC 0x730, library index 52, attempted 204,568,298 pairs and accounted for 5.795 s of 9.975 s compiled worker execution (~58.1%). The accepted P6e.4f inventory already uses Zen 2-specific compilation. Before selecting a transformation, authenticate the exact retained program IR/object and inventory receipt, inspect disassembly and review prior CLZ, alignment-shift, Booth and register experiments. Do not repeat rejected candidates. Worker and runner times overlap; improvement in worker CPU time alone does not establish improvement in guest field throughput. Keep full presentation and field fences, quantum 1, and separate throughput from instrumented critical-path attribution. Require unchanged unrelated objects, isolated experimental artifacts, matched controls and retail functional evidence. Target 59.94 fields/s (71.93 headroom); P5 control 42.89 fields/s needs ~39.8% improvement to reach nominal.

### P6a — specialised FMAC outlining

The exact accepted program 52 IR SHA-256 is `49410c10243278034cd183524553e608cdb094b5ba5e8d72e67139425d509cc4`; native object is `905c14bda1585b287c2cb914f052dc455c40fa91a5099082afb6ba65e056044b`. P6e.4f archive contains the accepted Zen 2 assembly (9,176-byte stack frame; 4,173 RSP-relative operands; 612 spill/2,960 reload annotations). P44 inventory has different IR and object hashes. P43 alignment shift and P45 Booth signed digit regress late throughput by 1.74% and 2.57%. No repetition of those arithmetic candidates.

The new P6a driver specialises `vu_fmac4` by its literal operation at 74 call sites (ADD 1, SUB 3, MUL 23, MADD 46, MSUB 1), outlines multiply, MAC and all operations separately, and proves that reversing the call rewrites and removing the added definitions restores the original IR. Original helpers and guest ABI remain unchanged. A remote LLVM 17 Windows/Zen2 cross-compile reduced the control object from 137104 bytes to 131673/102790/101795; main function stack operands 4137 to 3803/2587/3099. Native helper differential prototype passed 1,250,000 vectors at each O0 and O3 on remote Linux. Actual LLVM 22 Windows admission requires exact accepted object reproduction, toolchain hashes, target, arithmetic probes and unchanged inventory outside program 52 IR/object. No guest instruction changes or production overwrite.

`replay_relaxed_runtime.py --suite vu1-outline --p5-prior <P5 ZIP>` builds fresh host PGO once and relinks each candidate with the same host objects and profile; requires exact current deterministic replay before candidate throughput. Two reversed full-presentation field-join passes plus separate attribution runs, using 35M–39.5M measurement bounds. Rejected deterministic arms do not enter throughput. P6a is screening; intermediate field capture and locked audio validation for any winner are P6b, and no default promotion or full-speed claim is made. Native candidates and Windows retail results pending.

#### P6a replay repair — COFF timestamp

The first Windows P6a archive SHA-256 `1c55330022ba66590d400e143e47275b640f45bb777104f5a7c584a3782a0bf6` passed CRC and stopped before host compilation or gameplay with `control object reproduction differs`. The rebuilt program 52 object (138349 bytes, SHA-256 `e0cf7989d6ba9aed2982dc5cb0136a74a7d50171ee42fa44b6a067ad9e16be9d`) has COFF TimeDateStamp 1796299665. Independently replacing only bytes 4–7 with the original value 1796279666 reproduced the accepted full object SHA-256 exactly. The fix requires the original unmodified object to match its accepted full hash and permits only the standard AMD64 COFF timestamp to differ in a fresh compilation; every other byte must match. Record both raw digests, timestamps and the reconstructed digest. Neither the accepted inventory nor the rebuilt object is rewritten. Added positive and negative regression coverage. Retry into a fresh `relaxed-runtime-p6a-repair` output. No gameplay performance measured yet.

### P6a result — reject FMAC outlining

Archive SHA-256 4c0cdcd64913c9d58776b673de29b48c58849596f532bfeb10f011c793ce770b; 16/16 completed plus training. Independently verified CRC, all 16 raw reports/trace/image hashes, three candidate IR/object pairs and control runner/profile hashes. All four deterministic gates exact. All eight relaxed raw and display images identical to P6a control; raw images match P5. MAC and all arms advanced 2509 and 2513 fields respectively on one run each; relaxed traces differ including repeat control. Full presentation, no skipped fields. Late 35M–39.5M means: control 42.57018 fields/s / 28.109s; mul 40.99472 / 28.4145s; MAC 41.61961 / 28.3515s; all 40.67921 / 28.578s. Reject all. Native control 138349 bytes, outlined all 97543 bytes (-29.5%), reload annotations 2960->1353. Whole-run compiled worker exclusive 10.016/10.514/10.290/10.437s. Program 52 late snapshots 35004416–39501824: control 33791724 pairs / 980383900ns (29.013ns/pair), mul 33751923 /1042055500 (30.874), MAC 33791724 /1028244500 (30.429), all 33751923 /1046304800 (31.000). Controller wait zero for all, control native-overlap wall 2.627s, EE exclusive native 7.158s and IOP service 5.204s; these overlapping times are not additive. No P6b winner; retain original native inventory.

## P7 — exact SPU2 phase clock

The P4 attribution found 69.38% of IOP batches execute no guest instructions, and P5 deferral regressed despite halving calls. Instead optimise within each existing hardware advance. New opt-in PS2_SPU2_PHASE_CLOCK=1 keeps a cached modulo-768 phase, avoids absolute-clock divisions for sub-sample calls, computes exact sample edges from phase plus cycles, preserves reference wrap fallback and publishes clock/phase before mixer callbacks. Reset and enable reconstruct phase; zero-cycle, exact edges, multi-sample and IRQ deadline tests mirror the reference. No cycle debt, DMA/IRQ ordering, clock cadence, native guest IR or audio changes. Legacy 256-cycle block fast path tested as isolated comparator (previously grouped in P3); mutually exclusive. Both disabled by default. R5900 pin 8d0866a699f282149e30d475c252074f7298072f.

Use replay_relaxed_runtime.py --suite spu2-phase --p6-prior <P6a repair ZIP>. Reauthenticate exact prior, source and retained patch/guest/native artifacts, train fresh host PGO once, use same runner and compare three independent exact deterministic arms, six reversed field-join full-presentation runs, three separate IOP kernel/EE/VU1 attribution runs. Coverage must be positive for each candidate and zero when disabled. Compare against P6a deterministic trace/fields/attempts/images/patch activation and matched current control. No promotion before measured repeatable benefit, functional field captures and locked audio. Prior P6a and P5 candidates remain rejected.

### P7 result — no promotion

Archive SHA-256 `41fa154e4ca0c15403fdbd02c4288085e79b082ce4e8539ea00addf0a0747462`. Independently checked CRC, 13 run reports, traces, raw/display hashes, profile and runner/dependencies. Three exact deterministic gates; six relaxed runs all 2508 fields, no skipped presentation, both terminal images match across all arms, raw matches P6a. Relaxed traces differ including repeat control. Late means 43.86086 / 44.18929 / 44.02651 fields/s (control/block/phase, +0.75%/+0.38%); wall 26.9375 / 26.8900 / 26.9605 s. Phase late rates 44.5110 and 43.5420; no repeatable useful gain. IOP service exclusive 5.247 / 5.292 / 5.316 s, instrumented wall 33.485 / 33.625 / 33.672 s. Approximately 93.3M block and 97.3M phase fast advances. Retain reference clock; both experimental switches remain disabled. Previous exact P7 heads passed parent 10/10 and R5900 standalone.

## P8 — host C++ CPU targeting

The archived P7 use-build log proves generic `-O3 -DNDEBUG` host C++ compilation (including iop_kernel.cpp) with ThinLTO and host PGO, no -march/-mtune. Guest EE/VU1 targeting is already native; do not repeat it. Compare generic control, -mtune=znver2 and -march=znver2 on the C++ Release compilation flags only. Retain the same C flags, host ThinLTO/PGO, exact authenticated P7 profile extracted from ZIP, same R5900 pin, unchanged host build inputs (only explicit replay/test/docs files may change), same accepted guest DLLs, VU1 object inventory and runtime flags. Require exact P7 CMake config apart from isolated build directory/profile path and explicit CPU axis; native detection confirms Zen 2, tool hashes match accepted native compiler receipt. Require real compile log evidence for runner and IOP kernel and identical runner dependency hashes; source and profile rechecked. C++ flags apply to all C++ targets involved in runner build; not a per-source experiment. P7 archive did not separately record host compiler executable hash; current tool compared to accepted native receipt. Three deterministic gates vs P7, six reversed full-presentation field-join runs, three separate attribution runs. No training, production publication or guest IR changes. Both SPU2 experiments and IOP deferral disabled. Windows retail pending.

### P8 result — tune neutral; full target fails exact image

Archive SHA-256 `14cafdbe6b2855c1915a4cffe7ca06928dc0769149170c39f22f97b100de14db`. CRC, all nine reports/traces/raw/display hashes, three runners/dependencies and profile independently verified. Generic and tune exact deterministic; Zen2 matches architectural report, 169526 trace samples, 12137370490 attempts, 2508 fields and patch activation, but raw 512x448 and display 796x448 each differ by one pixel (raw x510 y380, display x793 y380; RGB 68/84/94 vs 66/82/92). Full target excluded from throughput. Control/tune late 43.245569/43.349787 fields/s (+0.24%), wall 28.1095/28.1015s; all four full-presentation runs match prior terminal raw, 2508 fields. No promotion.

## P9 — isolate floating-point contraction under Zen 2

FMA contraction is a hypothesis, not an established cause. Compare fresh generic control, original Zen2 diagnostic reproduction (never eligible for throughput after P8 failure), Zen2 with -ffp-contract=off, and Zen2 with -mno-fma. Keep same C++ release flags otherwise, C flags, ThinLTO, exact retained P8 profile (original P7), native inventory, guest DLLs and R5900 pin; authenticate P8 raw evidence and source/toolchain/config. Require actual compile-log flags and same exact deterministic gate; record whether original failing framebuffer hash reproduces. Two reversed throughput runs per eligible candidate plus control, separate attribution. No new training, no image tolerance, no default promotion. If neither candidate passes, archive control-only measurements. Windows retail validation pending.

### P9 result — retain Zen2/no-FMA as validation candidate

Archive SHA-256 `b52c464fd66b879c54554ca13db46467a025caffdaa00e4a56747c0dc1658b3f`. CRC, all thirteen raw reports/traces/images, four runner executables/dependencies and retained profile independently verified. Original Zen2 reproduces P8 exact failing raw and display hashes; both -ffp-contract=off and -mno-fma restore exact deterministic architecture/trace/image parity. Strong evidence of floating-point contraction sensitivity, not localization of the source expression. All six relaxed throughput runs retain 2508 fields, full presentation and exact terminal images; relaxed traces differ. Control/no-contract/no-FMA late rates 42.839326/43.925974/44.042304 (+2.54%/+2.81%), wall 28.5390/28.2345/27.9065s. No-FMA repeats 44.05863/44.02598 vs control 42.63582/43.04283. Instrumented wall 35.625/33.563/33.688s. Select no-FMA for P10 because the two no-FMA repeats are more consistent and average wall lower. Do not claim general guest correctness or promote default yet. P9 CI 10/10 passed.

## P10 — exact retained-binary confirmation

New replay_relaxed_host_validation.py reads the exact P9 archive and authenticates all thirteen executions, profile, compile flags, runners and patch plan. Extract only generic and Zen2/no-FMA executables and dependencies by checked filenames and hashes. Reauthenticate accepted P6e.4h historical pair, guest DLLs, memory card and recording before and after every run. No builds, no training, no new guest/native artifacts. Four balanced AB/BA throughput pairs (8 executions), independent deterministic and relaxed frame-capture pairs (4 executions, every 120 fields), and two counterbalanced locked 100% speed audio pairs (4 executions). All windowed with one successful present per field; no image tolerance. Capture coverage required and audio device must actually be exercised. Preserve all raw diagnostics and report exact frame comparisons, throughput ranges and audio accounting separately. Relaxed traces can diverge; terminal image equality does not prove whole execution. No automatic promotion or merge. Windows validation pending.

### P10 result — confirmed experimental Zen2/no-FMA baseline

Archive SHA-256 `7ae06af0bf0f1a36e1b2f44fc3c3f1c35fd874db04a7558ddec20f11910639b1`. CRC, 16 reports/traces/raw/display images, 84 intermediate captures, patch plan and both runners/dependencies independently verified. Four AB/BA pairs: generic 44.29936 fields/s, 26.90225s; no-FMA 45.42287 fields/s, 26.3125s (+2.536%, -2.192%). Candidate minimum 44.73183 exceeds control maximum 44.58571. P9 and P10 provide six matched candidate repeats across two batches. All 16 terminal images match P9, all 2508 fields fully presented, 21/21 exact captures in each deterministic and relaxed pair. Deterministic architecture and trace exact; relaxed traces still diverge. Locked audio means: late 43.97639->45.52638 fields/s, underrun 9216->7904, prebuffer silence 213120->185760, rebuffer 71->60, drops 800->1024; produced 2007136 both. Not uninterrupted nominal-speed audio. Retain exact P9/P10 no-FMA binary as experimental performance baseline, not portable default. P10 parent CI 10/10 and R5900 standalone green.

## P11 — host optimisation-level ablation

Compare exact archived P10 no-FMA O3 runner against fresh O2 and Os C++ Release builds, both -march=znver2 -mno-fma, with identical retained P9 profile, host ThinLTO, C flags, guest libraries and native inventory. Authenticate P9 and P10 archives, prior input/build identities, reports, traces, captures and runner hashes; no training, no rebuild of accepted control. Validate actual compiler optimisation and CPU flags in runner and IOP kernel compile logs. Code-size/inlining effects are hypotheses; performance and exact deterministic gate decide. Three deterministic gates, six reversed full-presentation throughput runs and three independent attribution runs maximum. No guest IR changes, no promotion or merge. Windows validation pending.

## Functional-first optimisation policy (2026-12-03)

User decision: original ps2autotests are the required correctness gate, not bitwise equality to our previous runtime. Keep the pinned upstream ELF/expected blobs, transcript judge and all 55 cases unchanged. The P11 head (4dac2ff, original autotests workflow 47121163123, aggregate job 144308713419) reported 55/55 PASS, 0 DIFF/INCOMPLETE/NO_OUTPUT/ERROR. Previous green workflows were observational; now shard exit status and aggregate `--require-pass` enforce actual transcript parity. Reports remain uploaded on failure. Do not treat a successful workflow that never exercised the changed native backend as validation.

Acceptance: all 55 original exact transcripts under the proposed configuration, explicit evidence the changed path executed, functional retail gameplay/rendering/audio/input, and matched full-presentation performance. Dispatch hashes, terminal/intermediate pixel hashes, guest cycle counts and scheduler order differences are diagnostics rather than automatic rejection; observable guest faults, missing work/presents and test mismatches remain failures. No test expectation changes, no hiding regressions, no promotion merely because the reference configuration passes. Accurate path retained until a shortcut passes the candidate gate.

Order: (1) enforce original gate and native VU1 coverage, (2) native SIMD FMAC ordinary-range shortcut with exceptional fallback, (3) VU flag liveness, (4) larger EE execution regions/direct calls and ABI register localisation, (5) library replacements, (6) event-driven IOP, (7) reconsider rejected timing/host FP experiments. Test candidate modes independently; retain exact reference and use retail functional review before changing defaults.

P11 results: retain O3 Zen2/no-FMA, O2 -3.81% and Os -0.05% late throughput versus matched control (42.916/41.282/42.895 Hz), all three deterministic comparisons exact, all six full-present runs 2508 fields. Stop optimisation-level ablation. P11 CI 10/10 and R5900 standalone green.

### Stage 1–2 implementation: strict policy and native SIMD pilot

The strict reference gate now fails on any non-PASS original transcript or missing test; the candidate runs the same six shards independently with `--vu1-policy native-mul`. Each test first captures VU1 on the unchanged path and checks the original console output, then compiles captured supported programs in its own directory and replays with the candidate library set. Unsupported or absent VU1 captures remain on the interpreter, explicitly counted. Candidate aggregate requires actual committed native pairs and nonzero host SIMD multiply calls; zero coverage is not admission. All reports/artifacts retained, including capture and candidate logs, hashes and generated shortcut IR. The optional diagnostic profile is separate from noninstrumented candidate libraries. Existing static table/entry ABI and reference arithmetic are unchanged.

The first shortcut is an opt-in IR post-lift pass, `build_vu1_aot.py --native-mul`, which wraps the exact four-lane `vu_mul4` helper. Ordinary normal operands with conservative biased product exponent [2,253] use vector LLVM fmul; zero/denormal operands are explicitly signed zero and exceptional nonzero lanes fall back to the unchanged exact vector implementation. ADD, scalar FMAC, MADD accumulation/flags, DIV, special-value behavior, guest program identity and timing metadata are unchanged. Rounding may differ by a small amount, intentionally. No fast-math flags. This candidate is not yet accepted; the 55 original transcripts and observed native coverage decide. Separate fresh individual native library directory required; optional `--shortcut-profile` is diagnostic only, never a throughput build. No production publication.

### Directed coverage and local arithmetic probe

Upstream pinned original VU tests primarily exercise VU0 (triace, clip, branch, integer); EFU and random use VU1. Do not silently treat 55/55 original console transcript parity as evidence that the new vector multiplication branch ran. The strict candidate suite now also requires a separate revision-pinned directed native fixture, which captures a real two-pair MUL.xyzw program, generates its candidate native library, runs ordinary nonzero exactly representable products and signed zero, then an exponent-255/underflow vector forcing exact fallback. Both complete native runs must match the interpreter for these directed cases and prove one host multiply and one fallback. The original 55 transcripts remain mandatory and unchanged; original suite coverage is reported independently, even if absent. Original VU candidate shard on first pilot head 98acce2 passed 9/9 (run 47127453554, job 144328904705). No final candidate gate result yet.

Local verification on Linux LLVM 17: exact committed Python transform blob ae9d29f5b84a72d8216360f62628114fe48f80b9 applied to accepted program_52.ll (SHA-256 49410c10243278034cd183524553e608cdb094b5ba5e8d72e67139425d509cc4); Windows/Zen2 COFF cross-compilation at O3 succeeded with and without diagnostic counters. One million mixed vector operands at each O0/O3: 444399 host vectors, 555601 exact-fallback vectors, all fallback outputs and range flags exact, 802623 of 1777596 host lanes differed from the accurate multiplier, maximum observed difference one binary32 ULP; profile totals exact. This is a directed arithmetic probe, not a retail performance result or a universal bound. The full original suite and new native fixture must pass before enabling the shortcut.

### P12 — first retail native SIMD multiplication comparison

The initial candidate/reference original suites both reported 55/55 exact transcripts (workflow 47127453554, aggregate jobs 144331826058 and 144331826436), but original suite native VU1 coverage was zero. The initial candidate coverage gate failed as intended. The supplemental directed fixture remains mandatory; do not claim candidate admission before the latest reference/candidate transcript and directed proof jobs succeed.

P12 uses the authenticated P11 ZIP SHA-256 `3314c5a349ebae09e6758424266eb9b6e1bcbba16ef2c568f2fe0ef3c83d14f5` and exact retained P6e.4f native inventory. Reproduce control COFF (timestamp-only difference allowed) and change only program_52.ll/obj via the uninstrumented native-mul pass; verify exported ABI and every other inventory hash. Fresh matched Zen2/no-FMA host O3 ThinLTO/PGO on current runtime source; candidate relink must retain host objects and profile. Target program index 52 / PC 0x730 / code hash 80e18246ed4922d9 must execute in all compared runs. Two deterministic execution checks (exact prior control required; candidate hash equality diagnostic), 8 reversed unlimited full-present runs, 2 attribution, 2 intermediate capture and 2 locked audio runs; one training run. Raw frame/trace and instruction-count differences retained for diagnostics rather than rejecting candidate. Runtime faults, missing target execution, incomplete replay or skipped presentation remain hard failures. Retail visual/audio review required; no default promotion. Do not overwrite retained guest/native artifacts. Windows retail run is only appropriate after the new original transcript and directed coverage gates pass.

### P12 results and P13 extension

P12 archive SHA-256 `6f1c5feab6e7f24fbceafd69da4aa9e972b2f991091c0b73b906d71ec19c0f7f`. CRC, 17 reports/traces/raw/display images, 42 intermediate captures, three runner binaries/dependencies, profile, and both changed inventory members independently verified. Only program_52 IR/object changed; COFF reproduction timestamp-only. Matched late throughput 43.789842 -> 45.960034 Hz (+4.956%), candidate wins all four paired comparisons; whole replay 27.6680 -> 27.63275s (-0.127%). Instrumented program 52 exclusive CPU 5.5746054 -> 4.6530691s (-16.53%), 204568298 -> 204609490 pairs; total worker compiled 9.6078011 -> 8.6935166s (-9.52%). Single attribution runs, not additive to EE wall. Deterministic dispatch trace/instruction count/fields/activation exact, raw 13 differing pixels of 229376, maximum channel delta 3, display 18 pixels. Intermediate 17/21 exact, differing fields 1681/2161/2281/2401 have 53/20/15/78 changed pixels, max channel delta 154/150/152/94 respectively. All full presentation, relaxed controls 2509/2511/2508/2508 versus candidate all 2508. Audio single pair: produced 2007136 both, underrun 8768->8800, prebuffer silence 187680->190080, rebuffer 62->56, drops 2304->3296. Not a complete functional review; no automatic promotion. Native MUL retained as experimental comparison arm. Original suite 55/55 each (run 47129664152), separate directed native MUL coverage passed; original suite itself zero captured VU1 programs. P12 parent CI 9/10, fast-2 harness assertion incorrectly matched unrelated EFU --report-only flag. Fix scopes assertion to actual transcript step, no test weakening.

P13 adds ordinary-range SIMD ADD/SUB IR wrapping the exact vector add helper, including MADD/MSUB accumulation without FMA contraction. Inputs with exponent zero normalized to signed zero; nonzero exponents [25,253] ensure normal or exact-zero output, all other lanes use unchanged exact vector path. Explicit zero sign, unchanged range flags in ordinary range; no universal ULP equivalence claim. New optional independent ADD coverage accessor, no static ABI change. CI runs reference, MUL and MUL+ADD original transcript policies, separate directed native MUL and ADD/SUB cases with exceptional fallback; combined proof required. P13 reuses P12 exact MUL IR/object from authenticated ZIP, builds MUL+ADD only for program 52, compares both with accurate control, fresh matched host PGO, four rotated three-arm repetitions, three deterministic execution checks, three attribution runs, three intermediate capture and three audio runs (25 total incl training). Never overwrite retained inventory. Functional-first policy: image/trace differences diagnostic; actual complete native execution, original transcripts, directed proof and retail review required. Pending new CI and local validation.


### P13 result and P14 expansion

P13 ZIP SHA-256 `37e8ed2f2fa38bb12b306238acc818109ee36ebe730bd01f66043bfd201b21ca`. Independently verified CRC, 25 reports/traces/framebuffer pairs, 63 intermediate frames, four runners and dependencies, profile and the changed program 52 IR/object hashes. All 25 dispatch budgets complete. Retained P12 object identity is recorded in P13 (original P12 ZIP not rechecked here). Late gameplay accurate/MUL/MUL+ADD 43.988844/45.571919/46.737218 Hz; wall 27.56275/26.89475/27.0625 s. Combined +6.25% vs accurate, +2.56% vs MUL, wins 3/4 against MUL. Target 52 compiled CPU 5.6868277/5.2215031/4.5210965 s; worker compiled CPU 9.8533692/9.4555034/8.6345469 s. Deterministic traces and instruction attempts match, guest report and images do not. Intermediate exact 21/17/16 of 21; terminal raw pixel differences 0/13/20, max channel 0/3/150. No skipped presentations in throughput or functional tests. Locked audio: underruns 7264/6048/15168, drops 800/1504/7072, rebuffer events 59/57/80, produced 2007136 all. Combined audio regression in one sample requires repeat validation; retain MUL as the conservative experimental baseline, no production promotion. P13 reference and combined strict 55-test aggregates and both directed fixtures passed; MUL aggregate failed because its wildcard also selected MUL+ADD artifacts; fixed artifact namespace with double separator and regression test, no relaxation of provenance or judgement.

P14 `vu1-native-wide`: authenticate P13, reuse its exact hot MUL IR/object, compare accurate / hot MUL / expanded MUL. Target next four profiled programs 49, 28, 44, 46; together with 52 they represent approximately 97% of reference compiled worker CPU. Only modules with a vector MUL caller are changed; verify per-object exported ABI and exact inventory delta, archive target IR/object pairs, verify native program execution in separate attribution and functional runs. Preserve existing host PGO configuration, 12 rotated throughput runs, three deterministic checks, three attribution, three frame capture and three locked audio runs plus training (25 total). No new arithmetic policy or default; same original/directed tests. Windows validation pending.


### P14 revised priority — retail VU1 capture and isolated replay

The separate P14-wide arithmetic matrix is retained but deferred. The archived recompilation-techniques audit (SHA-256 `dc4b4e2411f310ac6b83e2f547fe2cc5fba6bf06cd1cad323486e1c06276a300`) reports 1,024 dispatch transitions / 95 combinations, synthetic internal-entry and Videl thunk results, and 1,212,416 arithmetic comparisons. These are archived-source evidence, not current-branch acceptance. The same five hot PC/code-identity pairs account for 97.97% of P10 aggregate native pairs and are corroborated by P13 attribution.

The R5900 launch-boundary VUR1 capture records complete resident code, register state, data memory, TOP/ITOP, PATH1 prefix/result, XGKICK addresses, native identity/ABI, accepted/rejected status and issue/pair/cycle metadata. It samples distinct launch inputs at increasing occurrence counts, not every call. It is opt-in, bounded and explicitly excludes mid-slice pipeline state (the captured entry starts a fresh invocation). Capture errors invalidate the corpus, not guest execution. The parent capture suite authenticates the P13 inputs, uses accurate static native execution and a separate full-presentation replay without host PGO; timing is not a performance result. The archive includes authenticated retained IR/object pairs for all five targets, full run logs and state hashes. No changes to discovery, arithmetic defaults, original test transcripts or suite judgement.

`vu1_isolated_replay.py` authenticates the capture archive and builds matched dynamic accurate / MUL / MUL+ADD libraries from retained IR, then runs the interpreter and the three native policies against each capture. Native replays call the native entry path with an expected code hash and no fallback. The accurate policy must reproduce the captured outcome exactly. Candidate state, memory, packet and issue differences are diagnostic. Compile and state preparation are excluded from timed batches; compilation is parallel, measurements serial. Native replay time includes wrapper dispatch and packet effects, not exclusively arithmetic. Interpreter kick address sequence is not instrumented; its output packets are compared. Retail capture and all-current-revision CI remain required before claiming compatibility. The revised order is isolated VU1 arithmetic, flag liveness, EE control-flow feedback, internal dispatch, EE isolated replay, guarded native chaining, register localisation, library substitution and event-driven IOP. D7–D9 discovery is frozen.


### P14 capture validated; P15 isolated replay
Capture archive SHA-256 `a56085950c08abf7295914808191f37f7a7b7d783bc8a865c0ffe1fce170ca9f`. CRC and 58 unique entries, 37 record and input/output hashes, ten retained IR/object hashes, both runner files, full report/trace/framebuffer hashes and P13 inventory/workload identities independently checked. 40M dispatches, 2508/2508 presentations, no native fallbacks or capture errors, raw/display terminal hashes equal P13 accurate. 37 unique inputs across programs 52/49/28/44/46 (10/8/6/7/6), 34911 captured pairs total, 351161 matching launch observations. All five IR modules separately compiled with Linux Clang17 O0 after export relinking; direct ABI smoke reproduced complete output and packet/kick evidence for 27/27 non-EFU states in programs 28,44,46,49. Program52 requires the reference ERLENG callback and its ten states were deliberately not scored by that independent smoke. This is not a full interpreter/native comparison or performance result. Parent P14 capture head original autotests passed; LLVM-to-C foundation static VU1 fixture failed because the parent fixture lost run-static registration while adding replay. Restored static mode in b85ffc3; added end-to-end replay CLI test and matching Windows dynamic link flags. P15 benchmarks all 37 inputs with four policies, 256 repetitions each, serial timed invocations, parallel compilation, no retail execution. Accurate native must match capture exactly; candidate/interpreter rejected cases retained as evidence, never silently substituted. The output ZIP omits duplicate captured corpus but contains generated IR/libraries and logs. No production changes or new discovery work. Windows full replay and fresh CI pending.


### P15 isolated replay / P16 exact flag-history liveness
P15 SHA-256 `0489f7d3eea1760dfd69e9d8007305e6aaa2f8548135b47ce254819efe7536e3`: verified CRC/357 unique entries, 148 log rows, 15 generated IR/DLL hash pairs, and all 37 capture identities against P14. All policies executed 8,937,216 measured pairs each, no rejection/fallback. Interpreter/accurate/MUL/MUL+ADD total timed ms 825.0435/218.7798/175.9676/162.5594. Interpreter and accurate reproduce 37/37 state, memory, PATH1 and issue; accurate native kick sequences exact. Both shortcuts reproduce 4/37 state/memory/PATH1, 37/37 issue and native kick sequence; no arithmetic promotion. P52/49/28/44/46 total native accurate-to-MUL+ADD savings 30.39/24.80/19.10/8.87/21.32 percent; MUL alone marginally faster for 28 and 44. P16 introduces opt-in exact dead MAC/CLIP history push elimination via backwards minimum writes-to-read dataflow over the full lifted LLVM CFG (including every switch target and loop). Retain the last eight writes along every path to a read; uniform initial ring contents and exact helper identity are checked; unexpected alias, CFG or helper changes reject transformation. Architectural MAC/STATUS/CLIP stores and sticky/overflow bits are untouched. Local scan of P15 IR: remove 70/78 MAC pushes (52), 34/42 (49), 30/38 (46), none for 28/44 or any CLIP. Linux Clang17 O0 direct-ABI check reproduced 27/27 non-EFU captures, including 14 affected inputs; program 52's ten require real EFU callback and remain for Windows verification. P16 compares accurate/flag-liveness on all 37 captures, three rounds and 2048 repetitions recommended, both must exactly reproduce captured outcomes. This is an experimental IR transform only, not yet integrated into the production lifter. No discovery changes, no production defaults changed. Current CI pending.


### P16 exact flag liveness accepted for isolated use / P17 flag-read mask
P16 archive SHA-256 `3a5ea0cd5628eee4c365006e31fd11f046dc5ff6f7b6453ce67088e7037a8d00`. CRC/485 unique entries, 222 execution logs, ten IR and ten DLL hashes, P14 captured pair counts checked. 222/222 exact state/data/PATH1/issue/kick comparisons, all 60 EFU-dependent program52 comparisons exact, zero fallback/rejection, 428,986,368 measured pairs. Accurate/liveness total 4893.9919/4538.0351 ms (-7.2733%); all three rounds improve 7.51/7.27/7.03%. Program52/49/46 improvements 11.10/5.63/6.04%; unchanged 28/44 controls +0.11/-0.21%. Accept P16 for further isolated experiments, not yet a production lifter default. P17 adds an independent exact history-read replacement: compare all eight unsigned wrapped timestamps, rotate ready bit mask by head & 7, force oldest bit for fallback, select highest ready bit via ctlz, load original value. Only little-endian x86-64, exact helper SHA and intrinsic declaration, implicit target required. 100,000 actual compiled original/replacement helper comparisons passed locally with Clang17 O3 including arbitrary timestamps, uint32 wrap and head rotation; full-module local O3 compilation exceeded tool time budget, so full captured-state and Zen2 performance are pending. P17 --flag-read-mask compares accurate, P16 liveness and P16 plus mask, three rotated rounds, all exact. No guest arithmetic or scheduling changes. No production promotion. 


### P17-repair: canonical helper hash
Uploaded failed P17 archive SHA-256 `a9bd09962019762be2924b70acdffab7ff29b2a0ec22047e53a7cccbc42070f6`: 41 unique entries, CRC valid, five accurate and five liveness DLLs compiled, no mask DLLs or timed rows. Failure was the identity guard using a CRLF hash while transform normalizes to LF. All ten retained IRs contain the same helper; canonical LF SHA `c0bce3029dc78e7880f3cef12b9d5dea843d727f573bc9eaa18e4d1c32d1ac16` replaces CRLF SHA. Added positive admission tests with actual helper text for LF and CRLF, and negative changed-timestamp test. All five full modules from the failed archive admit the corrected guard and compile locally at Clang17 O0; direct ABI replay 27/27 non-EFU states exact including full state/data/PATH1, kick addresses, pairs/cycles/last PC. Ten EFU-dependent states and matched Zen2 O3 performance pending. No change to the mask algorithm or P16, no production promotion. Repeat P17 with a fresh output directory; no capture or fixture rebuild.


### P17 validated / P18 flag localization and composition
P17 repair SHA-256 `900d02ce5322ee88b0c9e2cf39ad5abad39577aad457a65bbfd2053e5c572600`, CRC and 727 unique entries, 333 log rows, 15 IR/DLL hash pairs and all P14 identities/counts independently authenticated. All 333 state/data/PATH1/issue/kick comparisons exact, 643,479,552 pairs, no fallback/rejection. Accurate/liveness/liveness+mask totals 4953.7097/4737.3496/4571.9713 ms; mask combined -7.71% vs accurate, -3.49% vs liveness; incremental round reductions 3.44/3.65/3.39%. Mask improvement concentrated in 52; select mask+liveness for 52, liveness for 49/46, accurate for 28/44. P18 experimental flag-local transform checks exact ABI v20 entry signature, Q helper hashes and every architectural flag pointer use. Local MAC/STATUS/CLIP allocated and initialized from incoming state; all accesses redirected, Q helper effects retained, both returns write back. Runtime private state, XGKICK data/packet-only context and scalar EFU callback verified in pinned backend. Linux Clang17 O0 compiled all five localized selected-policy modules and reproduced all 27 non-EFU records; ten program52 EFU inputs and O3 target performance pending. P18 --flag-combined compares accurate, selected exact flags, selected flags+localization, selected arithmetic (MUL for 28/44; MUL+ADD for 52/49/46), selected flags+arithmetic. Exact arms must match all captured outputs; approximate arms report divergences and rejections. Arithmetic selection provisional from P15; no changes to existing arithmetic implementation, guest semantics, submodule pin or production defaults. Three rotated rounds recommended; no retail replay. After this batch select combined candidate for matched retail or proceed to EE transfer feedback; no default promotion without acceptance.


### P18 validated / P19 final isolated VU1 composition
P18 archive SHA-256 `b37307e01f2001af1aeb4960f084469f7aa44c30ce3024c73da1aa738e0347be` authenticated: CRC/1211 unique entries, 555 log receipts, 25 IR/DLL hash pairs, all P14 input identities and pair counts. 1,072,465,920 measured pairs; all 555 issue/kick counts and pair counts match, no rejection/fallback. Accurate/selected flags/localized flags/selected arithmetic/flags+arithmetic totals 4955.8627/4719.4639/4573.3205/3965.5906/3633.3290 ms. Exact local flags -7.72% vs accurate and -3.10% vs selected flags, all 333 exact-policy receipts match. Combined -26.69% vs accurate and -8.38% vs arithmetic alone, 12/111 exact state/data/PATH1 in each approximate arm; no promotion. P19 adds guarded experimental LLVM noalias attributes only on private disjoint state and output-counter ABI arguments: VI/I/TPC/VF/Q/MAC/STATUS/cycles/last-PC/ACC/CLIP/P/R/ACC-overflow; do not annotate DATA or kick/context/EFU pointers because XGKICK accesses data through context. Contract inspected at pinned R5900 560e0a7; this is not a public ABI guarantee, and applies only to these isolated native libraries built for that backend. Exact ABI signature and no preexisting attrs required. P19 --final-vu1 compares six arms accurate, selected localized flags, localized flags+noalias, previous flags+arithmetic, localized flags+arithmetic, localized flags+noalias+arithmetic. Skip localization for program44 based on P18; other selection unchanged. Strict exact parity on three exact arms; report approximate differences without fallback substitution. P19 target-host test and new CI pending. After selecting final candidates move to focused retail validation and EE transfer feedback rather than repeated microbenchmark matrices. No production defaults, guest semantics or submodule pin changes.

### P19 validated / P20 final retail candidate selection

P19 ZIP `641482e64004af9493a491d8e3331402f17b314ecfa3d69568ceb6959c9cd4cf` verified: 1,453 unique entries, CRC, 666 raw execution receipts, 30 IR/DLL pairs and all 30 aggregate rows. All 1,286,959,104 measured pairs, 333/333 exact-policy state/data/PATH1/issue/kick outcomes, no interpreter fallback; each approximate policy 12/111 exact complete outcomes, all issue and kick counts match. Per-arm totals (ms): accurate 5046.8819, flags-local 4757.676, flags-local-noalias 5111.637, flags-arithmetic 3773.605, flags-local-arithmetic 3737.039, flags-local-noalias-arithmetic 3850.664. Use measured per-program selection rather than indiscriminate noalias.

| Program | Exact policy | Approximate policy |
|---|---|---|
| 52 | flags-local | flags-local-arithmetic |
| 49 | flags-local | flags-local-arithmetic |
| 28 | flags-local | flags-arithmetic |
| 44 | accurate | flags-arithmetic |
| 46 | flags-local | flags-local-noalias-arithmetic |

Sum of selected measured rows: 4753.3183 / 3591.8409 ms (5.82% / 28.83% lower than control). These are isolated recombined totals, not measured retail performance. All selected modified arms win every matched round. Noalias rejected outside approximate program 46; approximate policy remains subject to functional acceptance.

P20 `--suite vu1-final-retail --host-pgo fresh --p13-prior ... --p14-capture ... --p19-prior ...` uses authenticated P13 workload/retained native and guest artifacts, authenticates P14 records and P19 logs, pair counts, exact parity, IR/DLL hashes and aggregate receipts. Reconstitutes the archived selected static IR by reversing only the dynamic fixture export rewrite (round-trip verified), reproduces all five accepted control COFF objects (timestamp-only differences permitted), checks compiler identity and all five target native entry/code identities, builds separate candidate inventories and verifies unrelated files unchanged. Local Clang17 O0 Windows COFF compilation: all ten selected/control modules passed after export reversal. Target Windows LLVM22 control object reproduction, native relink, retail results and CI are pending. Uses one matched fresh host profile, three deterministic execution gates, three rotated three-arm throughput rounds, separate attribution, intermediate captures and locked audio runs. Exact arm must satisfy deterministic parity; approximate differences retained as diagnostics; full presentation mandatory. No production default, original IR, guest DLL, discovery, or submodule changes. Candidate IR/objects retained in the new output ZIP.

### P20 validated — final retail VU1 selection

Archive SHA-256 `e577d318425b9c7acbdb1f0f93a021e8ebd16343e743c7dd524c0d7e16a88156`, parent `3d47bc7b1f2f5babf796ba516e620c59b5c0c333`, R5900 `560e0a7cd6209d5289c46daae314f7b46e913bcc`. All 280 unique entries CRC-clean; all 21 evaluation report/raw/display hashes, 63 intermediate capture hashes, four runner/dependency identities, archived candidate IR/object hashes and five COFF control reproductions (only timestamp bytes differ) verified directly. Training report hash verified. All 21 evaluation runs use native execution for all five selected identities with matching native/attempted pair counts. All 18 presented evaluation runs present 2508/2508 fields; deterministic headless runs intentionally do not present. No error. Fresh matched host PGO; no guest DLL change.

| Metric | Field-join control | Final exact | Final approximate |
|---|---:|---:|---:|
| Mean late gameplay Hz (3 rotated runs) | 42.6513 | 46.5188 | 51.1618 |
| Mean wall seconds | 28.391 | 27.406 | 26.167 |
| Mean worker execution seconds | 10.592 | 9.535 | 7.387 |
| Attribution compiled exclusive seconds | 10.382 | 9.235 | 7.118 |
| Deterministic report/trace/raw parity | pass | pass | report/raw differ; trace matches |
| Captured fields identical (of 21) | 21 | 21 | 14 |
| Locked audio underrun frames | 9152 | 6112 | 4960 |
| Locked audio dropped frames | 768 | 2048 | 896 |
| Locked audio rebuffer events | 68 | 58 | 36 |

Both candidates beat control in every throughput round; exact +9.07%, approximate +19.95%. Approximate changed frames 1681/1801/1921/2041/2161/2281/2401: actual pixel mismatch rates 0.107/0.006/0.003/0.822/1.265/1.263/1.310 percent, respectively; only nine pixels across these seven frames have any channel difference above 16/255. This bounds sampled raster differences, not gameplay equivalence. All deterministic runs have 12,137,370,490 instruction attempts and equal sampled dispatch traces. Relaxed runs show scheduling variation even among control repetitions. Locked audio is a single run per arm, neither candidate has completely stable audio. Full retail matrix records performance_accepted=false and functional_review_required=true; do not misinterpret a completed matrix as production acceptance.

Retain final exact as correctness-qualified experimental reference for subsequent optimisation; retain approximate as separately gated functional-review performance candidate, not a default or a substitute for exact autotest coverage. The exact candidate changes only four selected program IR/object pairs; approximate changes all five. P20 control object reproduction confirms target Windows compilation. Parent P20 CI 10/10 successful, R5900 independent transfer-classifier standalone CI successful. Do not repeat P19/P20 solely for performance. Continue precise EE transfer feedback, isolated EE replay, and safe native internal-entry/dispatch optimisation; require matched baseline measurements and keep existing production defaults and R5900 pin until separately validated. No merge.

### P21 — sampled EE terminal-transfer feedback

R5900 `83c09512c07925e14f6024c19e7f1d5d50ed3724` passed standalone build/test CI. Parent pins this revision for P21 only; no guest IR or ABI change. `--suite ee-transfer-feedback --p20-prior ... --host-pgo off` authenticates the P20 ZIP and its deterministic exact receipt, restores five archived IR/object pairs into a copied accepted native inventory, verifies all 114 file hashes and leaves originals untouched. It builds a new host without PGO training; the matched observer-off run must equal the P20 exact deterministic guest report, trace, raster/display, attempts, field count and patch activation before proceeding. Second run samples one native boundary per 257 dispatches across 1–40,000,000. Both are headless diagnostics, not gameplay throughput tests. Transfer CSV records entry, source/target owner and library arm, exact observed branch PC/opcode/register numbers, returned destination, type, annulment, exit reason/status and counts. Manifest binds arms to guest DLL hashes. Target owner is lookup candidate, not proof of subsequent admission or code safety. Counts distinguish unclassified boundaries, zero dispatches, inconsistent metadata, observation gaps, missing sample opportunities and overflow. No live expansion or chaining enabled. Capture can perturb host optimisation eligibility; record exact comparison separately; a divergent capture must not be used as execution-equivalent evidence. No performance acceptance or default promotion. P21 Windows test and parent integration CI pending.

### P21 validated / P22 isolated native EE replay corpus

P21 archive SHA-256 `4c862d179c9dc0cf5e92501032f655b1a4aaed46d8211a5b5aba8b99cf8b5b98` (27 unique CRC-clean entries), parent 87ed9564/R5900 83c09512. Independently verified both raw reports, raster/display hashes, actual dispatch trace hashes, ten candidate IR/object hashes, runner/dependency identities, CSV SHA, row uniqueness and frequency accounting. Cross-checked against the actual P20 exact ZIP: all three traces (169526 samples), images, architectural reports (only VU1 worker counters differ), attempts (12137370490), fields (2508), patch activation, workload inputs and 114 retained exact inventory hashes match. P21 35.485/35.688s observer-off/sampled, +0.57% diagnostic wall time, not a throughput comparison. Planned 155643 samples, 155655 attempts, 12 zero-dispatch, 144465 classified, 11178 unclassified, zero observation gaps/mismatched boundaries/overflow, 5942 unique rows; source owners all known, 144387 target owners known. Types: 64264 direct calls, 6731 indirect calls, 71081 JR ra, 2389 other indirect jumps. Internal destinations 72319; same-owner internal 1930. Most frequent call/return 001bd584 -> 00178de8 -> 001bd58c (7059/7058); second 001c0594 -> 00178de8 -> 001c059c (1991/1994). Register-based internal transfers 00102e1c -> 00102e24/00102e5c (572/219, rs=3), 0019b22c -> 0019b45c (422, rs=2). Occurrence not CPU cost or a chaining proof.

P22 selects eight authenticated entry/owner pairs, preserving shared owner metadata. New opt-in R5900 probe executes the real admitted native call once, snapshots complete CPU/VU0, 32MiB RAM, scratchpad, TLB and explicit scalar runtime/scheduler fields. Records actual instruction events and MMIO/VU callback requests/results; callback-dependent cases excluded from replay-qualified subset. Callback-free cases execute one isolated self-replay with new RAM and rebased fastmem, fresh runtime with explicit scalar copy, no real device callback forwarding, comparing CPU/VU0, complete RAM/scratchpad/TLB, counters, trace and exit. Before/after architectural snapshots, before RAM and post RAM page deltas retained; no persisted host pointers. Corpus is bound to projected DLL SHA, entry and existing owner. Captures are bounded to one admitted invocation per target; coverage requires all eight targets and at least one exact case. No new IR generation or guest ABI changes. Separate offline O0/O3 replay and device effect replay remain outstanding. This is a correctness diagnostic, not timing evidence. P22 suite `ee-isolated-replay --p20-prior ... --p21-prior ... --host-pgo off` runs observer-off control and capture against the accepted P20 exact inventory, requiring exact live-state/trace/raster parity. P22 parent pin e485ed5 -> R5900 2d2615f4; latest CI and local Windows execution pending. No production promotion, native chaining or merge.

### P22 validated / P23 offline recompilation qualification

P22 archive SHA-256 `889529a0afb12ea6eb3df5c929802ca3f95d11be3988e25bba6d4c02f458db65`; parent b5ad6269, R5900 2d2615f4. 139 unique CRC-clean entries. All 104 snapshot file hashes, eight callback CSV hashes, ten candidate IR/object hashes, runner/dependency and report/image/trace hashes checked directly. Reconstructed all eight complete post-RAM images from initial RAM and page deltas; all hashes match. 8/8 isolated native replays exact CPU/VU0/RAM/scratchpad/TLB/runtime/trace/exit; 228 instruction events (203 unique PCs), eight changed RAM pages, zero callbacks and zero replay callbacks. Captured entry counts/pages: 00102d70 28/1, 00102e24 37/2, 00102e5c 34/2, 00178de8 5/0, 0019b1f0 27/1, 0019b45c 82/2, 001bd58c 7/0, 001c059c 8/0. Capture/control 33.312/34.063s (+2.25% diagnostic wall time). Both 40M dispatches, 12137370490 attempts, 2508 fields, 169526 trace samples; only VU1 worker counters differ. Independently compared actual P20, P21, P22 archives: workload, native and guest library identities, exact VU1 inventory, trace/raster/display/fields/attempts/activation all match. Single early invocation per entry (dispatches 10789–4844395), not representative coverage of all function inputs.

P23 standalone `ee_offline_replay` fixture restores P22 admitted state without invoking a live device bus or repeating IRQ admission. Runtime restore explicitly rejects unsupported scheduler/fastmem states; guarded MMIO/VU callbacks must remain unused. Compares complete CPU, VU0, RAM, scratchpad, TLB, runtime scalars, instruction events and exit. `tools_r5900/replay_ee_offline.py` authenticates P22, reconstructs corpus, verifies retained projected retail DLL and matched generation comparison, metadata, object manifest and five source IR hashes, validates first-owner block resolution, then executes eight cases in retail PGO DLL, O0 and O3 isolated candidate DLLs (24 comparisons). Reuses production dispatch generator and helper source list; no new ownership or live game execution. Candidate compilation runs in parallel; execution receipts retained. No timing claims, no IR transform beyond compiler optimisation, no native chaining or register localisation yet. P23 parent pin 5dc95c9 -> R5900 1d755ced. New CI/Windows qualification pending; no defaults changed or merge.
