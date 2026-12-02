# P5u — deterministic VU1 observation fences and exact multiplication reuse

Experimental only. No production defaults changed.

## Scheduling pilot

`PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN=1` requires VU1 async and excludes
the P5t first-service join. The DMAC nonblocking service returns pending
without querying host readiness. Existing field, ordered MMIO and explicit
join fences still collect the worker. The runner retains first-service
collection when channel 1/2 DMA IRQs, VIF1/GS INTC IRQs, or outstanding PATH3
can observe the staged transfer. VIF1/DMA status reads and additional GIF
and interrupt register observations fence publication. Cancellation and reset
retain the existing discard semantics.

This is an observation-gated experiment, not a console completion timing
model. It deliberately does not invent a clock ratio or delay. Pending DMA
may still affect execution-horizon decisions and HLE direct observations;
worker execution accounts VU cycles only when the job returns and multiple
MSCAL operations may share one staged transaction. No justified predictive
completion deadline exists in the current model. Exact replay can reject
this policy; even an exact retail replay cannot establish console timing.
Guest-cycle submission/publication trace instrumentation remains follow-up.

## Arithmetic

Scalar entries are 16 bytes: ordered raw operands, exact result, overflow,
underflow and valid bit. Capacities 16/64/256 independently target the
authenticated scalar program identity. Only the scalar VU FMAC product
call is redirected; the original helper and all architectural consumers
are unchanged. The vector candidates retain the P5t hash and full key:
a shared noinline wrapper or a packed 51-byte layout. These are independent
of each other; the original 256-entry cache is an additional comparator.

The driver authenticates the four reference input hashes and 55-program
inventory, checks the synchronous raw dispatch and image hashes, preserves
exact A/A/B architectural comparisons, and refuses nonmatching source
inputs. Separate observation A/A and first-service A/A/B groups run for
VU1-only and VU1+GS. Host-only worker counters are retained in receipts
and raw reports; only the named diagnostic fields are excluded from the
cross-policy guest-report comparison. All PAD, image, trace, job count,
pending, and guest architectural checks remain mandatory. Clean timings
and worker attribution runs are separate. The existing source inventory
and EE DLL are reused; no recovery or overwrite-IR is needed.

## Pinned upstream inspection

* PCSX2 [8b37ff47](https://github.com/PCSX2/pcsx2/blob/8b37ff471f8fbe72c3579e1241c8d30778a779ba/pcsx2/MTVU.cpp):
  MTVU records executed VU cycles in four slots and uses their average
  (minimum four) in ExecuteVU to schedule VU_MTVU_BUSY. Vif1_Dma.cpp
  schedules VIF_VU1_FINISH and DMA events. The rolling estimate is not
  suitable as an exact deadline for our deterministic experiment.
* ps2-native-recomp [c9a4212](https://github.com/exoteric33/ps2-native-recomp/blob/c9a4212e85d2a24226828a8386ebc0ce9cf218df/runtime/src/vif.cpp):
  defers some MSCAL launches past subsequent UNPACKs and flushes pending
  VU execution on conflicts. This suggests separating VIF preparation
  from VU execution; it does not establish an exact completion time.
* ps2-web-recomp [d8a0a45](https://github.com/snuri00/ps2-web-recomp/blob/d8a0a452274447b8e1da984bba1a82f7716e3e8f/runtime/src/vif.cpp):
  VIF command interpretation and UNPACK are separate from VU execution.
  Worker publication timing was not established by the inspected file.
* PS2Recomp [ccc1655](https://github.com/ran-j/PS2Recomp/blob/ccc1655f4fe015b1615eb1a5d63e15acf6d69561/ps2xRuntime/src/lib/ps2_vif1_interpreter.cpp):
  VIF MSCAL/MSCALF invoke a VU1 callback; that call site alone does not
  establish scheduling or publication accuracy.

No upstream timing shortcut or arithmetic replacement was ported.

## Remaining work

Full dynamic per-site recurrence and proven loop-invariant elimination require accounting for all dynamic branch, ACC, flag and memory dependencies. The limited diagnostic below does not prove these invariants. No arithmetic cache or scheduling policy has yet passed retail performance and exact equivalence gates.

## Site-local reuse and loop audit (P5u-D/E)

The `site-reuse` diagnostic selects one native product call per target (preferring a natural-loop site), with optional `--site ENTRY:HASH:PC:ORDINAL` selectors. It counts exact ordered raw operand matches in the immediately previous call and the previous four calls, including duplicate keys; this is not distinct-key LRU distance. Full CFG edges, including dispatcher edges, are used for dominator-based natural-loop discovery. The receipt retains every recognized site, loop membership and explicit hoist refusal. No arithmetic or guest state is replaced. This is not an all-site dynamic histogram or cost estimate, and no hoisting is admitted without operand/flag/delay-slot invariance proof. A native scalar fixture checks zero keys, ordered keys, exact results, recurrence and a CFG backedge.

## Superseding gameplay policy

The project now prioritizes functional compatibility and sustained gameplay
throughput rather than cycle-by-cycle equivalence to a synchronous replay.
The original cycle scheduler, exact LLVM arithmetic, device ownership,
interrupt acknowledgements, GIF ordering and readback fences remain in place.
Normal rendered full/P40 launcher sessions use async VU1 with
`PS2_VU1_JOIN_AT_FIELD=0` unless explicitly overridden: scanout can present
the last committed GS state while unfinished VU work continues. The P40
GS worker remains enabled. Cached full sessions that skip headless expansion
also default to async GS. Direct runner and strict replay diagnostics retain
the historical field join by default, and deterministic policies override the
throughput setting. This is a practical approximation: a field can present
older graphics; visual latency, animation and audio require actual gameplay
review. No PCSX2 cycle estimate is copied, and no arbitrary VU cycle deadline
is introduced.

`tools_r5900/run_gameplay_throughput.py` builds one isolated runner with the
existing authenticated static inventory and O5 EE DLL, runs repeated A/A/B
comparisons with both workers enabled, uses the same explicit poll-index button
script (or converts a complete reset-free digital recording into holds)
without requiring identical poll timing, and compares guest fields
and actual presents per second over a requested field window. Input hashes,
native execution, worker failures, VIF execution failures, complete budget
and progress are checked. The actual script poll counters are checked; raw
PAD recording is not combined with the script because the runner rejects
that combination. Dispatch traces, script summaries, terminal reports and
framebuffer images are archived, not required to hash identically across
scheduling policies. Visual confirmation of comparable gameplay scenes
and no regressions remains mandatory; the tool does not infer correctness
from frame rate. Strict arithmetic and device regression fixtures are not
relaxed. Native VIF double-buffer preparation and overlapping UNPACK remain
follow-up work, not a claimed port of another project's implementation.

## Retail P5u result (2026-12-01)

All 25 phases (67 executions) admitted; 2,985.516 seconds aggregate
process wall time. All arms matched the reference image and trace.
No cache configuration met repeatable wall and present gain criteria.
Packed vector 256 gained 1.35% mean wall and 2.21% mean late presents,
but both wall gains were below corresponding A/A variation.
Site probes: 0x0620 had 7,869 immediate and 172,758 last-four matches
of 1,459,287 calls; 0x0730 had 1,006,111 immediate and 1,592,532 last-four
matches of 2,974,325 calls. These are selected sites, not full-program coverage.

Both deterministic publication policies waited on all 382,637 worker jobs
with essentially zero native EE overlap in attribution runs. Synchronous
control averaged 22.21 late presents/s; deterministic async publication
was slower. No deterministic policy or arithmetic cache is promoted.
Prioritize real overlap, measure both async workers under the new gameplay
policy, and review visual equivalence at comparable scenes. The default
benchmark field window 2250–2480 is within the previously observed late
retail workload (final field 2509); other games must choose their own window.
The digital recording conversion deliberately refuses analog movements and
reset-local poll discontinuities rather than silently changing input.

## Gameplay throughput P1 and P2

P1: all six runs completed 40M dispatches with no VIF rejection, IOP fault,
worker failure or native fallback. All 43 script steps executed with 582
scripted polls per arm. Final images show the same training arena with
animation-phase differences, not byte identity. The measured 2250–2480
field window presented all 230 fields. Mean join-on 33.688 Hz, join-off
33.905 Hz. Candidate gains +0.651% and +0.638%, A/A variation 0.255% and
1.259%; no repeatably noise-beating gain. Mean full-process wall time
35.946s versus 35.9915s. Join-on only waited 30 times/run (1.326ms mean);
join-off zero. Mean worker polls 49.35M, 99.22% empty; actual overlap
instrumentation disabled, so its zero counters are not overlap evidence.
Candidate VU worker execution averaged 12.595s, not additive to EE wall.

P2 introduces opt-in PS2_VU1_BACKGROUND_POLL_STRIDE=1..64. Only the two
runner opportunistic service sites share a bounded countdown measured in
pending service visits, not cycles. Explicit MMIO, conflicting DMA,
field fences, cancellation and deterministic diagnostics stay unthrottled.
This can delay asynchronous completion/interrupt visibility; no exact
cycle claim or default promotion. The VIF fixture checks seven skipped
visits and immediate forced join at stride 8. The gameplay driver
--poll-strides 8 32 uses shared stride-1 A/A controls, field join off in
every arm, and two repeats (eight runs total). It verifies the effective
runtime policy marker and records poll reduction separately from field
and presentation throughput. Evaluate same-scene snapshots and ensure
no device faults before selecting a cadence. Prioritize VIF UNPACK
overlap if polling is not materially faster.

### P2 results and P3 bounded UNPACK preparation

P2: all eight executions reached the dispatch limit, zero reported
worker failures, VIF rejects, IOP faults or native fallbacks. Stride
1/8/32 mean field-window presents/s were 32.99/89.16/59.57; mean full
process wall time 35.71/36.14/68.62 s. Worker poll reductions averaged
approximately 89% and 97%. These are not comparable workload speedups:
stride 8 reached field 2784.5 versus 2516.25 and executed ~9% fewer
native VU pairs, with ~19% fewer committed GPU draws. Its final 5M
dispatches averaged 30.06 Hz versus 32.76 Hz for stride 1. Stride 32
finished at character selection in repeat 1 and a different costume
in repeat 2. No polling cadence promotion. Retain stride 1.

P3 adds opt-in PS2_VIF1_PREPARE_NARROW_UNPACK=1. After successful worker
handoff, look ahead at up to eight commands in the same staged DMA
packet, crossing only noninterrupting NOP/STCYCL. Decode one complete
unmasked V4-8/16 packet with STMOD=0 and CL=WL into bounded controller
scratch. Apply expanded data only after the detached worker result
returns and the parser reaches the original command; use actual
post-launch TOPS, wrap, counts and ordered publication. No concurrent
writes to VU memory, no speculative guest state, no extra DMA accepted.
Unsupported commands/formats retain existing behavior. Counter totals
describe applied staged commands, not necessarily committed transactions
or measured simultaneous worker execution. The fixture compares signed/
unsigned 8/16-bit data, TOPS/DBF wrap and cancellation with the sequential
reference. This is input-preparation overlap, not yet general VIF
double buffering or independent DMA transaction overlap.

Use --prepare-unpack with two repeats (six executions), all arms stride
1, field join off. Archive and compare both the field window and final
5M dispatch window. A candidate with zero prepared commands did not
exercise the optimization. Final images still need scene review;
neither window alone establishes identical work.

### P3 results and P4 private code snapshots

P3: six runs reached 40M, including the final candidate which exited
3 because the final dispatch was HOST_YIELD (status 0, watchdog count
0 of 16). The benchmark marked it failed. All six reports have no
VIF rejected DMA, IOP fault, worker failure or native fallback; final
images show the same training arena. Both candidates applied zero
prepared commands out of 387847/388266 UNPACKs, so no performance
conclusion about input preparation is possible. Final 5M presents/s:
31.019, 32.594, 32.333; 32.464, 32.279, 32.505. Keep P3 disabled.
Fix accepted final HOST_YIELD classification to return budget-exhausted
when remaining is zero, status zero and watchdog count below cap.
Actual early watchdog exhaustion and fault exits remain failures.

P4 adds opt-in PS2_VIF1_REUSE_STAGED_CODE=1: revision-stamped private
code banks skip redundant 16 KiB snapshot copies and enable the existing
unchanged-code publication elision. Data bank and execution state still
copy. Stamp travels with the allocation on detached worker handoff,
invalidates on MPG (including rejected MPG), ordinary full slot
assignment, and committed revision changes (MMIO/full reset). Stamp
is set after successful publication; no global cross-controller cache.
Existing stable committed addresses and transactional GIF ordering are
preserved. Fixture checks repeated launches, rejected MPG, MMIO and reset.
The --reuse-staged-code A/A/B driver uses stride 1, field join off,
UNPACK preparation off, unchanged-code commit override off, and reports
copy/reuse counts; candidate includes both snapshot and publication
elision, not an isolated comparison of the two.

P4 also records a same-packet first substantive opcode histogram after
each successful detached launch in all arms, skipping up to eight
noninterrupting NOP/STCYCL words; bucket 128 means no substantive
opcode in this bounded prefix. This is not a complete VIF command
trace or evidence that a later DMA can be overlapped. Use the data
to choose subsequent VIF pipeline changes. No default promotion yet.

### P4 results and P5 bounded worker batching

P4: all six runs complete, zero reported faults, rejected DMA or fallback.
Control/candidate means: wall 35.3555/34.4065 s, field-window presents/s
32.941/33.527, final-5M presents/s 32.672/33.948. Final-window gains
+8.070/+0.089%, A/A variation 8.777/0.484%; not repeatably noise-beating.
Candidates each copied one initial 16 KiB code snapshot and reused
2501/2499 snapshots (mean 39.0625 MiB initial copies avoided). All six
terminal images show the same training scene. Keep P4 opt-in.

Of 2,306,854 submitted jobs, first substantive same-packet suffix opcode
was V4-32 (0x6c) 1,767,305 times (76.61%), FLUSHA (0x13) 268,848
(11.65%), and no substantive opcode within prefix 270,701 (11.73%).
No narrow UNPACK suffixes observed. Approximately 384k launches per run,
but only ~2500 transaction snapshots.

P5 opt-in PS2_VIF1_BATCH_VU1_LAUNCHES=1 plans a bounded same-packet
prefix through at most eight launches total and 64 suffix commands.
Whitelist: noninterrupting NOP, STCYCL, ITOP, unmasked V4-32 with
STMOD=0, CL=WL, little endian, MSCAL/MSCNT. No PATH2 prefix; stop
at FLUSH/FLUSHA, MPG, MSCALF, IRQs, masked or unsupported commands,
incomplete data and other dependencies. If no additional launch is
found, existing single-job path remains. Worker applies the writes
between launches to its private resident, uses actual sequential
TOPS/ITOP values and retains PATH1 order; EE thread replays metadata
and publishes through the original transaction path. Packet payload
pointers refer only to the immutable owned staged vector; blocking
cancel/destructor retains the vector until worker collection. Failed
transactions do not publish. Tests cover sequential V4-32 wrap and
TOPS, rejection, cancellation and XGKICK input visibility. No change
to guest IR, no general double-buffering or cycle accuracy claim.

Use --batch-vu1 with two repeats (six executions). All arms use stride
1, field join off, P3/P4 disabled; suffix profiling is off because
the existing histogram counts individual submissions. Batch summary
counts collected jobs and extra launches attempted (including discarded
jobs); compare actual execution counts, images, field-window and
final-5M throughput. A zero-extra-launch candidate did not exercise
the optimization. No default promotion.

### P5 retail result and P5a shadow eligibility probe

P5: all six complete, zero reported worker rejection, host failure,
VIF start rejection or IOP fault; 582 scripted polls in all six.
Both candidates submitted ~383k jobs, batched zero and avoided zero
submissions. Final-5M candidate/control gains -0.592/+0.800%;
A/A variation 0.334/1.555%. Mean candidate 34.843 Hz versus 34.808 Hz
controls. No batching speed conclusion because no work was batched.
First candidate committed 371149 MSCNT, 11898 MSCALF, zero MSCAL,
387949 UNPACK, 219570 DIRECT/DIRECTHL, 199853 FLUSHA. The V4-32
suffix histogram alone is insufficient to establish eligible sequences.

P5a --batch-vu1-probe runs one existing-workload execution with actual
batching OFF. It uses the same planner in shadow mode, dropping every
planned descriptor before submission. It counts original eligibility
and hypothetical eligibility if an already-staged PATH2 prefix were
permitted; no actual PATH2 restriction is relaxed. It records presence
of PATH2 prefixes and exclusive planner stop reasons (0–127 = blocking
VIF opcode, 128 = packet end, 129 = step bound, 130 = launch bound,
131 = nonzero STMOD, 132 = initial IRQ, 133 = initial MSCALF,
134 = incompatible policy/host, 135 = CL/WL mismatch, 136 = incomplete
payload, 137 = suffix IRQ). Stop reason describes the end of planning,
not necessarily a failed plan: a valid prefix can precede the stop.
The relaxed extra-launch count overlaps across consecutive observed
launches; it is NOT a prediction of actual avoided submissions.
No performance comparison or production change. Existing batch fixture
checks shadow eligibility and sequential output equivalence. One run
is sufficient to decide whether a larger batching implementation is
worth pursuing, without spending another six executions on zero coverage.

### P5a result and P5b PATH2-prefix batching

P5a completed 40M dispatches in 33.968s with 55 native VU programs,
582 scripted polls, zero worker failures, rejections or native fallback.
Field-window 34.920 Hz; final-5M 34.587 Hz. All 382883 launches had
an existing staged PATH2 prefix. Original eligibility 0; eligibility
without that restriction 331980 (86.70%). Overlapping hypothetical
extra launches 1883920, not an actual submission reduction estimate.
Planner stops: 236164 eight-launch limits, 134824 FLUSHA, 11895 initial
MSCALF. No CL/WL or STMOD stop was observed.

P5b removes only the existing PATH2-prefix exclusion from the real
opt-in planner. PATH2 stays in controller-owned transaction storage.
Batched commands emit only contiguous PATH1, so existing ordered
range publication appends the PATH1 segment after the staged prefix;
the next DIRECT or FLUSHA remains a boundary. Existing combined GIF
batch bounds and transaction rollback remain active; no early DMA or
GIF publication. New fixtures compare sequential/batched/shadow mixed
PATH2 -> three PATH1 kicks -> PATH2, including late rejected GS writes,
and an initial MSCALF followed by three MSCNT continuations and
TOPS-relative V4-32 writes. Probe's original eligibility field remains
a historical P5 counter, not the new planner's eligibility. The
eight-launch/64-command limit remains unchanged.

Run --batch-vu1 with a fresh gameplay-throughput-p5b output, two
repeats (six executions). Both workers enabled, stride 1, field join
off, other experimental options disabled. Check actual extra launches,
worker job count, native pairs, final scene and sustained 3D throughput.
No default promotion, no guest IR changes, no claim of performance gain
until measured. P5a parent/submodule CI all eight passed.

### P5b results and P5c configurable batch bounds

P5b: six of six complete with identical input hashes, 55 native programs,
582 scripted polls each, no reported VU worker failure, VIF start rejection,
IOP fault or interpreter fallback. All final images show the same training
arena; both candidates match original P5u reference image SHA-256.
Control/candidate means: wall 34.121/33.094s (-3.01%), field window
35.060/36.942 Hz (+5.37%), final-5M 34.739/36.638 Hz (+5.47%).
Final-5M candidate gains +6.065/+4.874% versus A/A variation
0.664/0.443%. Native pairs 446.624M/446.506M (-0.026%).
Worker submissions 382668/83062 (-78.29%); actual extra launches
299517/299484 in candidates. Worker queue time 313/84ms (-73.13%).
Worker execution time remains approximately 12.2s. Both candidates
end at field 2509, controls 2511–2514. No strict timing equivalence
required. 8-launch batching is a validated opt-in for this workload,
not yet a general-game default. Enable with PS2_VIF1_BATCH_VU1_LAUNCHES=1.

P5c varies only the batch limit, through PS2_VIF1_BATCH_VU1_LIMIT=8/16/32.
Descriptor capacity grows to 256; the original 8-launch bound still
uses at most 64 suffix commands, 16/32 use 128/256. The opcode whitelist,
FLUSHA/DIRECT/MSCALF boundaries, rollback and ordered publication
remain unchanged. Added a 65-launch sequential-equivalence fixture
checking the exact split count and TOPS. --batch-vu1-limits 16 32 runs
shared A/A controls with 8-launch batching and two candidates per repeat
(eight executions at two repeats). Check both windows, scene, work
counts, actual additional launches and incremental job reduction vs
8-launch controls. No new default or lowering change. Larger batches
may affect host-visible completion latency; measured performance and
functional review are required before selecting them.

### P5c results and batched execution attribution

All eight P5c executions completed. Each terminal framebuffer matched
the P5u reference, all had 2509 final fields, 2446 PAD polls, 582 scripted
polls, and no reported faults/fallbacks. 8/16/32 mean wall seconds:
33.254/33.196/33.180; final-5M presents/s 35.518/35.546/35.748;
field-window presents/s 35.764/35.773/35.835. 16/32 reduced worker
submissions by 20.50/32.91% vs 8 (83053/66027/55720). 32 final-5M
gains +0.735/+0.560% exceeded A/A 0.540/0.096%, but field-window gains
did not beat A/A and whole-process gain was ~0.22%. Keep 8 as validated
opt-in; retain larger limits experimentally. No further limit tuning.
Worker execution averages ~12.5s and polling ~49.7M per run.

Next --attribute-batched runs two diagnostic arms only, both 8-launch,
stride 1 and field join off. EE arm enables runtime/phase/IOP profiling
with worker attribution disabled; VU1 arm enables worker detailed
profiling only, with snapshots at 35M and 39.5M for a 40M run.
Archive raw intervals and rank per-program delta exclusive cost,
pair count and attempts by library identity. Reject missing or
inconsistent profile checkpoints. These are intrusive diagnostic
measurements, not A/A/B timing or additive wall-time estimates.
Choose next implementation target based on measured attribution.
No native source or IR changes; P5c CI all eight passed.

### Batched attribution and P6 packed Booth correction

Both diagnostic runs reached 40M dispatches, 2509 fields and the exact
P5u framebuffer hash; 55 native programs, no worker failure or fallback.
EE/VU1 profile wall 43.751/36.641s, final-5M 28.845/32.993 Hz; these
are intrusive diagnostics, not timing arms. EE late intervals cover
35,558,455–40,000,000 dispatches, 3.477s runner wall, 99 presents.
Exclusive EE native boundary 1.098s (31.58%), uninstrumented 1.026s
(29.51%), IOP service 392ms, device service 204ms, GIF consume 151ms,
GS transaction 135ms. VU1 differential 35,004,416–39,501,824 dispatches:
2.151s exclusive compiled, 73,351,493 pairs, 61,640 invocations.
0x0730: 1.243s (57.81%), 0x0620: 353ms (16.43%), 0x0130: 177ms,
0x0420: 162ms, 0x05A0: 148ms. Top five 96.91%. Worker waits zero.
The two thread measurements are not additive; hot-program attribution
does not establish an individual arithmetic opcode's cost.

P6 opt-in --packed-correction replaces the wide corrected-product phi
in the two authenticated hottest VU1 modules with a packed 32-bit
significand phi. Original Booth row/CSA and eligibility logic retained:
eligible product remainder below 2^15 means subtracting the original
0 or 2^15 correction decrements product >> 23 by exactly 0 or 1.
The cold helper accepts only full_low, returns four narrow decrements;
normalization, flags, overflow and underflow remain unchanged.
This is not memoization. Original helper remains in candidate IR for
independent probes and is not called by the candidate multiply path.
Exact differential tests compile original and transformed helpers at
O0/O3 with targeted boundary products, mixed signs and exponents.
Only isolated candidate native objects change; active generated assets,
registration table, other program objects and compiler flags stay
unchanged. Both arms use 8-launch batching, stride 1, field join off.
Two A/A/B repeats; no promotion or measured gain yet. No source IR
regeneration or cache recovery is required. Parent-only tooling and
tests; R5900/R3000A pins unchanged. Do not combine with cache probes.

### P6 results and P7 IOP service comparison

P6 six of six executions reached 40M dispatches, 2509 fields, 2446 PAD
polls and 582 scripted polls. All six framebuffer SHA-256 hashes
match the original P5u reference. No worker rejection, host failure,
VIF start rejection, guest fault, native fallback or blocking worker
wait. A/A versus candidate mean wall 35.6565/34.9995s (-1.84%),
field window 34.554/35.685 Hz (+3.28%), final-5M 34.473/35.434 Hz
(+2.79%). Both repeats beat A/A variation in all three metrics.
Worker execution 12.9363/12.4466s (-3.79%), native pairs
446.519/446.570M (+0.0114%), submissions 83063/83072. Worker
compiled-specific counters were disabled, not measured zero.
0x0620 object 108622 -> 108023 bytes; 0x0730 189824 -> 188225.
Both objects changed, remaining 53 and registration table unchanged
by authenticated inventory builder. Prior P6 CI 7/7 parent workflows
passed (R5900 unchanged). Retain as validated workload opt-in; not
production default or evidence of general-game compatibility.

Batched attribution recorded 36,286,655 IOP service batches, of
which 25,239,969 (69.56%) executed no guest instructions, and
11,046,686 executed guest work. 40,021,550 checkpoints, 7,668,793
with no debt. Sampled no-guest kernel costs include ready lookup,
idle deadline and device advance; instrumentation overhead is
substantial. SPU2 active with ~2.008M elapsed samples even with host
audio disabled. This establishes a service-cost target, not actual
eligibility for quiet advance or proof of a SPU2 bottleneck.

P7 R5900 adds opt-in PS2_SPU2_CLOCK_FAST_PATH=1: after updating the
absolute clock, if old/new timestamps lie in the same 256-cycle block
then no 768-cycle sample boundary or u64 wrap could occur. Skip the
two sample quotient calculations and leave IRQ cache unchanged; all
other advances take the original path. Host-only successful-path
counter records coverage; no audio, guest cycle or service cadence
changes. Tests compare all 768 starting phases, zero/unit/exact/
multi-sample steps, inactive/active/reset, IRQ and mixer counters
against original SPU2. Local arithmetic guard checked 39,936
combinations including near u64 wrap; full C++ fixture pending CI.
No change to generated guest LLVM IR or active inventory.

--iop-service compares existing quiet IOP turns and new SPU2 clock
fast path independently against shared A/A controls, using the exact
same isolated P6 packed-correction runner in every arm. Eight runs
at two repeats; 8-launch VU1 batching, stride 1, field join off;
coalescing and ready-cache experiments disabled. Parse actual policy,
quiet attempts/advances/cycles, SPU2 coverage, logical turns and debt.
Zero-coverage candidates are not evidence of optimisation benefit.
Do not combine or promote until measured. New CI pending.

### P7 results and P8 incremental packed correction coverage

P7 8/8 complete, no archive error; every framebuffer matches P5u,
2509 fields, 2446 PAD polls, 582 scripted polls, 55 native programs,
zero worker rejection/failure/wait, fallback or IOP debt. All eight
runner hashes match. A/A/quiet/clock means: wall 34.93775/34.95350/
34.71950s, field-window 35.37893/35.58972/35.40436 Hz, final-5M
35.16418/35.28407/35.16108 Hz. Quiet skipped 22.677M/22.679M
kernel invocations (62.5% of service batches); clock fast path exercised
93.296M/93.301M times. Neither improves sustained gameplay beyond
A/A noise in both repeats. Clock whole-process gains 0.604/0.646%
are not sustained gameplay evidence. Quiet final-5M gains
0.539/0.143% versus A/A 0.104/0.190%. Keep both opt-in, do not
combine or promote. P7 parent and standalone R5900 CI 8/8 green.

P8 --extend-packed-correction tests incremental coverage of the
already validated exact narrow Booth correction. Use the authenticated
P6 two-module inventory in A/A controls and a five-module inventory
in B. Additional exact PC:hash pairs 0130:d24243d85623a7b6,
0420:98852bb5a156b5ea, 05a0:bf5c11d796155398. Prior differential
window attributes 22.67% of compiled VU1 worker execution time to
these three; top five 96.91%. Program attribution is not evidence
that individual multiply sites dominate. Reuse original static
receipt, original compiler flags and table, require both P6 objects
changed vs original and same IR/normalized objects in both arms;
50 non-target objects preserved and at least one additional object
must actually change. Archive both inventories and exact work
counts, compare worker execution and total wall plus both gameplay
windows. All five target identities must execute natively in each
run. Two A/A/B repeats; eight-launch batches, stride 1, field join
off; P7 IOP options disabled. No new arithmetic semantics, no source
lowering change, no active inventory overwrite or IR recovery.
No measured incremental gain or default promotion yet.

### P8 result and P9 targeted diagnostic

P8 6/6 complete, 40M dispatches and 2509 fields per arm, exact
P5u framebuffer SHA-256 in all six, 2446 PAD polls and 582 scripted
polls, no native fallback, VIF start rejection, worker fault, blocking
worker wait or outstanding IOP debt. All five targets execute.
P6 A/A vs P8 mean wall 35.191/35.7345s (+1.54% time), field window
35.40168/34.72827Hz (-1.90%), final-5M 34.98871/34.75074Hz
(-0.68%), worker execution 12.52595/12.72340s (+1.58% time).
Both repeats regress worker and total runtime beyond A/A noise.
All three additional objects changed; 591798 -> 583886 bytes.
Retain P6 only; P8 group rejected for performance, not for observed
functional failure. Individual contributions are unknown; code size
does not establish host throughput. P8 parent CI 7/7 passed.

P9 --attribute-packed uses the same authenticated P6 and P8 inventory
construction as P8. Three diagnostic runs: P6 EE runtime/phase/IOP
profile; P6 windowed VU1 worker profile; P8 identically instrumented
windowed VU1 worker profile. Reuse 35M and 39.5M dispatch checkpoints
and compare exact program identity, attempted pairs, attempts and
compiled exclusive ns/pair. Save raw phase intervals and all per-program
deltas, including unchanged programs as contextual controls. Require
all five hot targets measured, exact profile identity/index agreement,
and ordinary gameplay validation. No claim of isolated per-program
causation: scheduler overlap, code placement, instrumentation overhead,
and differing checkpoint work can influence these rates. Do not use
profiled wall times as A/A throughput measurements. Focus next EE
optimisation on measured native boundary subphases instead of further
blind IOP changes or broad Booth expansion. No guest source lowering
change, no active generated inventory changes, no default promotion.

### P9 result, repaired registration accounting and P10 EE source capture

P9 three retail arms reached 40M dispatches, 2509 fields, 2446 PAD
polls, 582 scripted polls, exact P5u framebuffer hash in all three.
The final aggregate failed with duplicate worker profile identity,
not a game failure. Registration table has 55 slots; three PC/hash
groups at PC zero contain 3, 6 and 4 slots respectively. Recover
using library_index, require exact PC/hash at that index across arms,
reject duplicate indices, missing/ambiguous hot targets or negative
counters. Separate pure-Python regression covers legitimate duplicate
non-target identities and rejected malformed inputs.

VU1 profile checkpoints exactly 35004416 and 39501824 dispatches,
2398 and 2498 fields. P6 vs P8 compiled ns/pair: 0730 37.121/34.814,
0620 25.611/28.500, 0130 13.859/13.728, 0420 17.039/15.868,
05a0 28.164/27.246. All three changed identities improved in this
instrumented sample, while unchanged 0730 improved 6.21% and unchanged
0620 regressed 11.28%. No isolated regression cause established;
P8 uninstrumented repeated rejection stands. Total compiled
2.0841371/2.0317174s, 73.382930/73.401125M profiled pairs.

P6 EE complete late intervals cover 36732953..40000000 dispatches,
73 fields, 2.5694384s instrumented wall. Exclusive native boundary
813.4074ms (31.66%), uninstrumented 784.8648ms (30.55%), IOP
299.0936ms (11.64%), device service 131.0439ms (5.10%),
GIF consume 111.925ms, GS transaction 93.7035ms, dispatch
diagnostics 88.447ms. Sampled direct entry 2.9173ms / 12761 calls,
~228.6ns/sample; native invoke exclusive ~95.5ns/sample,
event budget ~75.8ns/sample, target lookup ~32.5ns/sample.
These sampled scopes contain overhead and are not extrapolated as
unprofiled costs. Native direct entry is the next source-level target.

P10 --capture-ee-hot-ir runs one P6 PC-profiled game with eight-launch
batching, stride 1, field join off, both P7 options disabled. Enable
runtime profile for nested native costs but not sampled phase/worker
profiles. Profile ordinals 35000001..39500000 at 40M. Validate actual
window marker, archive CSV and authenticated cache/metadata, use
existing collect_ee_hot_ir to select 25 PCs each by exclusive native
boundary time and call count; export all entry/resume ownership
candidates and verified LLVM IR into ee-hot-ir.zip inside the
gameplay archive. Selection is not proof of dynamic owner; preserve
active cache and DLL, no new source lowering or arithmetic changes.
Diagnostic only; no performance gain claimed. Next inspect actual
reached source and pick focused, independently tested IR changes.

### P10 result and P11 EE VU0 packed correction

P10 complete, no archive error, 40M dispatches, 2509 fields,
2446 PAD polls, 582 scripted polls, 55 VU1 registration slots,
446587399 native pairs, 83075 worker submissions/collections, zero
worker failure/rejection/fallback/wait, exact P5u framebuffer.
38.125s instrumented wall and 30.601Hz final-5M are diagnostic only.
Profile 35000001..39500000 records 4500000 dispatches at 2569 PCs.
39 selected PCs and 29 verified IR modules cover 423.6833ms of
1040.5101ms exclusive native boundary cost (40.72%). Independently
checked all 29 IR hashes against cache and selection, metadata and
CSV SHA-256.

Five VU0-heavy exact entries (108220, 1068e0, 106a20, 106950,
106aa0) cost 145.2484ms exclusive (13.96% of native boundary),
42.0185ms nested, 221437 calls, 6477858 guest attempts. The largest
108220 (55.3931ms exclusive) executes sixteen specialized VU0
FMAC calls per invocation, four chains of MUL/MADD with ACC;
106a20 and 106950 execute four specialized calls each; 1068e0
executes three (one vector multiply, two single-lane adds).
All five contain byte-identical vu_mul4 and vu_mul_correct4 helpers.
Costs include other instructions and boundary overhead, not only
FMAC arithmetic.

P11 --ee-vu0-packed accepts the P10 gameplay archive, checks
baseline DLL/ELF/memcard/static inventory/metadata/cache hashes and
workload, extracts the nested authenticated selection into a fresh
output, and reuses the isolated O5 pilot builder with vu0-packed.
Apply the already tested P6 narrow Booth correction only to the
five selected EE modules. Reproduce original O5 object hashes,
use the same backend/flags, size guard 110%, unchanged external
entry inventory and retain non-target objects. Compile in parallel;
link a separate experimental DLL. All six A/A/B runs share the
same two-module P6 VU1 runner; P7 options and detailed profiling
disabled. Log DLL hashes, plans, wall/field/final-window metrics,
exact reference image, controller and guest-work comparison. No
production defaults, no C++ arithmetic change, no active cache
overwrite or IR regeneration. Local LLVM 20.1.8 verified all five
captured full original/transformed IR modules; extracted identical
arithmetic helpers passed 128000 exact lane comparisons at O0/O3
including constructed correction-boundary products. Retail Windows
O5 native object emission, link and throughput remain to be tested.

### P11 result and P12 native EE hot layout

P11 6/6 complete, all exact P5u framebuffer hashes independently
verified; 2509 guest fields, 2446 PAD polls, 582 scripted polls,
zero worker failures/rejected jobs/blocking waits and IOP debt.
Identical P6 runner SHA across all runs. Five of five EE modules
passed object-size and original O5 reproduction gates, 16074 entries
retained; executable bytes 67637 -> 68279 (+642). P6 controls vs
P11 mean wall 35.01975/35.64850s (+1.795% time), field window
34.85782/34.92197Hz (+0.184%), final-5M 34.67877/34.73155Hz
(+0.152%), worker execution 12.82502/12.85045s (+0.198% time).
Repeat 2 fails all performance gates. Reject P11 for promotion.
Original control DLL and relinked candidate also differ in layout
and host link provenance; do not claim arithmetic alone caused
the wall-time regression. P11 CI 8/8 passed.

P12 --ee-hot-layout P10_ARCHIVE tests profile-guided object placement
without recompiling any guest object or changing dispatcher metadata,
guest code, flags, timing policy, or VU1 inventory. Authenticate
P10 selection, cache, metadata and original DLL; hash-check all
guest objects via the existing linker. Link two isolated libraries
with a shared cached host dispatcher/runtime inventory, compare
host-object hashes and record both link receipts. Candidate moves
the 29 captured modules first in cost-ranked selection order
(including resume ownership candidates), retaining relative order of
all remaining objects. Preserve original dispatcher function and
PC table order. Capture actual Windows COFF map addresses for all
29 entries, require reduced entry span and differing DLL hash;
if linker ignores input ordering, refuse the measurement rather
than assume locality. Entry span/pages are proxies, not actual
instruction-cache misses. Two serial repeats, relinked A/A, hot
candidate B, original production DLL reference arm. Record both
comparisons against relinked A/A; original is not a second A/A
control. Same P6 runner, batch 8, stride 1, field join off, P7
disabled. No active cache mutation, no IR recovery, no default
promotion. Windows full retail links and performance pending.

### P12 result and P13 diagnostic overhead isolation

P12 8/8 complete, exact reference framebuffer SHA-256 independently
verified in every arm, 2509 fields, 2446 PAD polls, 582 scripted,
382023 VIF1 starts, zero worker faults/rejections/blocking waits or
IOP debt; one identical P6 runner hash. Both raw linker maps match
their recorded SHA-256. Both linked libraries retain 16074 guest
entries and 109995520 bytes, identical 64 dispatcher + 6 runtime
objects. 29 selected entry span 18168448 -> 385760 bytes (-97.88%),
4KiB entry pages 27 -> 25, 64KiB regions 17 -> 5. Placement proven,
not measured cache-miss reduction. Relinked A/A / hot / original
mean wall 35.03175/34.88250/34.98400s, field window
34.99511/35.60627/35.11783Hz, final-5M 34.75704/35.20877/34.98679Hz,
worker execution 12.68898/12.53614/12.62862s. Hot final-5M gains
2.877/-0.239% vs A/A 0.244/0.105%; second repeat fails all gates.
Retain layout tooling opt-in, no promotion. P12 CI 8/8 passed.

P13 --lean-diagnostics P10_ARCHIVE compares baseline/control with
independent trace-off and snapshot-60s arms (two serial repeats).
P12 r1 baseline stdout contains 375042 lines, ~25MB including
169585 dispatch lines; stderr retains ~4882 progress samples.
Measure host diagnostic overhead separately from guest execution.
Use original authenticated EE DLL and identical P6 static runner,
batch 8, stride 1, field join off, P7 options disabled; maintain
8192-dispatch progress and present reporting, terminal report,
history, timing, and scheduler boundaries. Trace-off omits --trace
only; snapshot-60s changes existing 2000ms interval to 60000ms
only (0 would instead restore legacy 128-dispatch snapshots).
Check actual trace marker and dispatch lines, snapshot interval,
progress cadence/count and last reported snapshot time; record
stdout/stderr byte counts. Authenticate P10 input/workload and
compare images and work, wall/field/late-window and worker timing.
No new guest semantics, no IR change or cache mutation. Not a
combined optimisation; require repeated gain over A/A variation.
No performance result claimed until retail replay.

### P13 measured result and P14 boundary/overlap attribution

P13 8/8 completed, all actual framebuffer SHA-256 equal P5u
reference; 40M dispatches, 2509 fields, 2446 PAD polls, 582
scripted polls, 382023 VIF1 starts, same EE DLL and P6 runner
hashes, no worker failures/rejections/waits, interpreter fallback
or IOP debt. A/A / trace-off / snapshot-60s mean wall
35.14825/34.63250/34.96100s, common field window
35.37120/35.43844/35.62657Hz, final-5M
35.15970/35.08352/35.33973Hz, worker execution
12.55508/12.53289/12.46774s. Trace-off wall gains 1.722/1.209%
vs A/A 0.178/0.092%; late gains +0.523/-0.949% vs A/A
0.132/0.344%. Snapshot wall gains 0.750/0.312%; late gains
0.820/0.207%. Neither passes both late gates. Stdout reduces
25170292 -> 679861 bytes (-97.30%) with trace off; snapshot
report time 17.075 -> 1.15ms with 60s interval. Both retain
4882 progress samples. No throughput promotion. P13 CI 8/8 green.

P14 --attribute-boundary P10_ARCHIVE is a two-run diagnostic,
not a new optimization. Use original authenticated EE DLL and
same P6 static VU1 runner, batch eight, field join off, stride
one, P7 flags disabled, no guest execution or IR changes.
One arm enables existing shadow horizon only, measuring source
deadline histogram, normal exits before deadline, IOP-lookahead
and MMIO/VU/COP0-quiet candidates, and DMA/worker/IRQ barriers.
Second enables existing native VU1 overlap only, measuring
intersection of native EE invocation and outstanding worker
execution windows, completed-at-entry/exit and pending boundary
counts. Record raw full-run counters (not a late-only window).
Overlap is wall-time intersection, not CPU utilization or
critical-path proof; pending final job can affect the ratio to
collected worker time. Lookahead counters are not permission to
skip device/IRQ service, and certificates remain disabled.
Check counter consistency, actual arm policy, P10 source identity,
reference image/work, native and IOP safety. Separate diagnostic
arms to avoid mixing overheads. Register independent parser
regressions with CTest. Next use evidence to assess whether
larger exact scheduler slices or worker execution changes are
worth pursuing, rather than extrapolating gains from small
isolated helper changes. No production defaults modified.

### P14 measured boundary result and P15 host CPU placement

P14 2/2 complete, 40M dispatches, 2509 fields, 2446/582 PAD
polls, 382023 VIF1 starts, identical runner, both framebuffer
SHA-256 hashes independently verified against P5u reference,
zero fallback/worker failures/rejections/waits or IOP debt.
Horizon 40M samples: barrier 30090794 (75.226985%), IOP
9909180 (24.77295%), scanout/timer/COP0 23/2/1, unknown 0.
Entry VIF1 pending 24111636 (60.27909%); SIF0 only 15543863,
passive SIF0 11023662; DMA started barriers 4736097, GS worker
barriers 1120659. Overlapping categories, not independent.
Normal before actual deadline 1487511 (3.72%), IOP lookahead
5230268 (13.08%), MMIO/VU/COP0-quiet lookahead 5146874 (12.87%),
bounded ALU candidates/matches/owner matches 954574 (2.39%);
certificates disabled. No evidence that broad boundary elimination
is safe. Overlap arm collected worker 12.8718018s, native EE
intersection 5.8056139s (45.103%), 19026208 intervals,
23183942 pending boundaries, 33145 completed at entry, 37519
at exit, queue .1275553s, zero blocking waits. One pending
terminal job. Nonintersection time can include IOP/GS/other
concurrent main-thread work, not EE idleness. Diagnostic wall
36.265/35.906s, final-5M 35.053/33.793Hz; not throughput controls.
P14 CI 8/8 passed.

P15 --host-core-placement P10_ARCHIVE tests OS CPU placement,
not guest scheduling. Same P6 runner, original O5 DLL, batch 8,
stride 1, field join off, P7 disabled, no detailed profiling.
Two serial A/A/B repeats: unrestricted Windows scheduling
versus two separate physical cores sharing an enumerated L3
cache, one logical processor per core. Require single Windows
processor group and MSVC-compatible native thread handles;
query allowed process mask and physical-core/cache masks,
verify selected thread masks after SetThreadAffinityMask.
No process affinity change, no GS/driver placement change,
no fixed CPU numbering or SMT-topology guess. Refuse if topology
or accounting unavailable. Both policies record endpoint EE
thread, VU1 thread and whole-process CPU time (100ns units);
not per-dispatch timing or critical-path proof. Other thread
CPU residual approximate because samples are not simultaneous.
Compile-time synthetic core selection cases and Python receipt
regression added. Authenticate P10 image/work/input evidence,
record actual masks and wall/field/late/CPU timing. No new guest
arithmetic, no IR recovery, no production default. Windows
retail placement/throughput and CI remain unverified.

### P15 measured result and P16 existing guarded EE RAM paths

P15 6/6 complete, 40M dispatches, 2509 fields, 2446/582 PAD
polls, 382023 VIF1 starts, identical P6 runner and O5 DLL
hashes; independently verified all six actual framebuffer hashes
against P5u reference. No worker failure/rejection/fallback/wait
or IOP debt. Shared-L3 masks 1/4, L3 3f both repeats.
Unrestricted/pinned means wall 34.91425/35.64850s (+2.103% time),
field window 35.30782/35.31733Hz, final-5M 34.86657/35.23287Hz,
worker execution 12.522384/12.109207s (-3.30% time),
worker queue .123675/.357628s (+189.17% time). Repeat 2 late
gain -0.217%, wall regresses both repeats; reject affinity for
default. OS CPU times EE 28.777344/28.484375s, VU1
12.640625/12.382813s, process 43.167969/42.781250s,
approximate residual 1.75/1.914063s. EE accounts for 66.66%
of unrestricted process CPU time. Main loop elapsed 30.08615s
mean in controls; CPU endpoints are separately sampled and
not precisely aligned to that loop. Evidence supports primarily
CPU-bound main thread, not a measured GPU stall. P15 parent CI
8/8 passed.

P16 --ee-fastmem P10_ARCHIVE checks existing IR direct-RAM paths.
P15 stdout shows no fastmem enable markers; replay_environment
preserves caller flags rather than selecting these paths. Earlier
graphics experiments used fastmem with a different workload.
Authenticated P10 29-module capture contains 746 word, 138
other-scalar and 156 quad direct-path labels in 22/12/17
modules respectively; static sites, not dynamic executions.
Recheck all captured module bytes against receipt and current
source before replay. Reuse original DLL and P6 static runner,
same memory map, no IR regeneration, no source/runtime changes.
Five serial arms in each of two repeats: all flags explicitly
off for both A/A controls; word-only; scalar (existing runner
enables word plus 8/16/64-bit); quad-only. Scalar is a superset
of word and not an independent other-scalar-only switch.
Validate actual startup markers and exact reference image/work,
native and IOP safety, wall/field/final-5M and worker metrics.
Keep existing bounds and fallback/MMIO handling, no strict-MMU
or ROM0 use. No change in default flags. No performance or
dynamic-hit claim until tested. Parser/source-evidence tests
registered with CTest. No combined scalar+quad experiment until
independent results establish whether it is worthwhile.

### P16 measured result and P17 counterbalanced quad confirmation

P16 10/10 reached 40M dispatches. Independently checked every
actual PPM SHA-256. Controls 4/4, quad 2/2 match P5u image and
reference work (2509 fields, 2446/582 PAD, 382023 VIF1 starts).
Word 1/2 images, 0/2 work (2510/2511 fields, 2447/2448 PAD);
scalar 0/2 images/work (2518/2512 fields, 2455/2449 PAD,
383561/382535 VIF1 starts). No native fallback, IOP guest fault,
blocking worker waits or IOP debt. Reject word/scalar throughput
claims; async scheduling may contribute, semantic bug not proven.
Source inspection: guarded direct physical RAM scalar IR and
runtime scalar fallback both use bounded RAM reads/writes for
backed low addresses; no identified discrepancy from that review.
Keep word/scalar disabled until separate correctness investigation.

A/A / word / scalar / quad mean wall 34.52725/33.84400/
33.74250/33.18750s; common field 35.79205/36.01167/
36.16960/36.33399Hz; final-5M 35.51833/35.58884/36.27190/
35.98535Hz; worker 12.49749/12.38560/12.51641/12.19604s.
Word/scalar workload incomparable. Quad wall gains 4.711/3.019%
vs A/A 0.265/2.259%; final-5M gains 0.815/1.799% vs
A/A 0.422/3.705%. Repeat 2 field A/A spread 4.022%, so no
sustained promotion. P16 summary comparison flags incorrectly
combined every arm in each repeat: quad's per-run flags and
actual image/work are valid; fixed to compare each candidate
only against both named controls. Include VIF1 starts in
fastmem reference work gate.

P17 --ee-fastmem P10_ARCHIVE --quad-confirm --repeats 3
uses identical P6 runner and original EE DLL, word/scalar off
for every run. Three serial groups with Latin rotation
A/A/B, A/B/A, B/A/A (named baseline/control/quad rotate);
each arm occupies each serial position once. Compare named
controls irrespective of execution order. Existing P15
unrestricted CPU accounting in every arm, no pinning, capture
EE/VU1/process CPU seconds, wall, common field/final-5M and
worker metrics. Per-candidate reference gates and explicit
performance_comparable flag; do not promote merely because
total wall improves. Retain raw evidence even on mismatch.
No regeneration, no guest source or scheduler changes, no
new default. Parser/ordering regression extended; retail
and CI pending.

### P17 measured quad confirmation and P18 host IPO

P17 9/9 complete, Latin rotation, actual framebuffer SHA-256
independently matches P5u in every run, 40M dispatches, 2509
fields, 2446/582 PAD polls, 43 script steps, 382023 VIF1
starts, no native fallback, IOP fault, worker failures or
blocking waits, zero IOP debt. All nine have identical
runner and EE DLL hashes. Native pairs vary only 446451219
to 446491038; final pending job in each run. P17 tooling
incorrectly compared VIF1 starts to instrumented P10
(382637); all nine reference_work_match flags therefore
false despite identical field/PAD/launch work among arms.
Correct the gate to preserve P10 field/PAD/image checks and
require exact positive VIF1 counts between each candidate
and its two same-repeat A/A controls. No retrospective
claim of exact asynchronous trace equivalence.

A/A / quad mean wall 32.744833/32.682000s, common field
37.150161/37.195177Hz, final-5M 36.593034/36.862305Hz,
worker 12.070093/12.040933s, EE CPU 27.213542/27.020833s,
VU1 CPU 12.114583/12.140625s, process CPU
41.002604/41.078125s. EE CPU gains 0.288/1.004/0.832%
exceed respective A/A variations 0/0.057/0.631%; final-5M
gains 1.501/0.218/0.493% exceed noise only in R2.
No quad promotion. P17 CI 8/8 passed.

P18 --host-ipo P10_ARCHIVE --repeats 3 tests matched Release
host compiler IPO on ee_core, iop_cpu, ee_game_runner only.
New opt-in R5900 EE_HOST_RUNTIME_IPO uses CheckIPOSupported
and INTERPROCEDURAL_OPTIMIZATION_RELEASE; default OFF.
Controls explicitly disable CMake IPO. Candidate reconfigures
same isolated build, same host compiler/flags, P6 external
native VU1 objects, original EE DLL; compiler-generated
host IPO only, no new guest source IR, runtime algorithm or
graphics backend changes. Refuse unsupported toolchain,
identical executable or changed guest inputs/shared DLLs.
Save both runners and verbose candidate build log, Ninja
rules, hashes. Three Latin-rotated A/A/B repeats, all
fastmem modes OFF, unrestricted CPU accounting, P7 disabled.
Validate per-arm actual image/work and candidate-local VIF1
gate; compare CPU, worker, wall and field throughput.
No production promotion or Windows build claim before
local and CI evidence.

### P18 accepted opt-in ThinLTO and P19 host instrumentation PGO

P18 nine Latin-rotated runs complete, all actual PPM SHA-256
independently match reference, 40M dispatches, 2509 fields,
2446/582 PAD polls, 43 script steps, 382023 VIF1 starts.
Corrected candidate-local work gate passes 3/3. No worker
failures/rejections/waits or IOP debt. Build log confirms
55 -flto=thin occurrences; receipt records 114 identical P6
guest-input files and unchanged wgpu_native.dll hash.
Original binaries not in archive. A/A vs ThinLTO mean wall
34.481667/33.937000s (-1.58% time), common field
35.746526/36.363243Hz (+1.73%), final-5M
35.360345/36.195310Hz (+2.36%), EE CPU
28.375000/27.953125s (-1.49%), process CPU
42.656250/42.119792s (-1.26%), VU1 worker
12.407224/12.413722s (+0.052% time).
All 12 primary wall/field/late/EE CPU comparisons exceed
same-repeat A/A variation. Retain validated opt-in ThinLTO;
default OFF pending broader compatibility. P18 parent 8/8
and R5900 standalone CI green.

P19 --host-ipo P10_ARCHIVE --host-pgo --repeats 3 keeps
P18 ThinLTO-only runner as A/A and compares host Clang
instrumentation PGO-use. New optional R5900 CMake modes
OFF/GENERATE/USE on the same three host targets, require
Clang GNU-style driver plus IPO, use atomic instrumentation
updates during training and reject out-of-date profile data.
Require llvm-profdata alongside the configured compiler,
matching version, nonempty raw and merged profile counts.
One separate training replay excluded from timed comparisons,
same P6 inventory and original EE DLL, script completion,
safe native workload and field count within 1% of reference.
Record actual training image/work flags; training may differ
due to instrumentation. Save raw/merged data and verbose
generate/use logs, verify P6 guest inputs, shared DLL and
profile hashes unchanged, separate runners and actual flags.
Nine uninstrumented measured runs with Latin rotation, all
fastmem disabled, unrestricted CPU accounting, corrected
reference/candidate gates. Same retail workload used for
training/evaluation; cannot infer generalization to other games.
No guest IR generation, production default change, or verified
Windows PGO result yet.

### P19 training success and profile-use build repair

P19 archive: training completed 40M dispatches in 125.562s,
2509 fields, 2446/582 PAD polls, 43 script steps, 382637 VIF1
starts; actual framebuffer SHA-256 independently verified
79318e59dacd3080625ba1d5d7c5ab570970a1a9f8a05a59366ad4b75931edfe.
No worker failures/rejections/waits or IOP debt. Clang and
llvm-profdata 22.1.8; raw 406712 bytes, merged 419200 bytes;
1792 functions, 19324 blocks, total count 25175393046.
Raw SHA-256 03974ebc15ed14dca42c716cb105def39df4f74c80a013d8ac4a096e7aed31ce;
merged SHA-256 3f3b7765a3b766e3965614ac4090f36f506de74044646496761caa4d83bc2983.
Profile-use build failed with -Werror,-Wprofile-instr-unprofiled
on six ee_core translation units before any timed runs.
Missing static archive coverage is expected when members
are not linked into the training executable. Demote only
profile-instr-unprofiled on ee_core and iop_cpu in Release
PGO USE mode; explicitly require coverage on ee_game_runner
and keep profile-instr-out-of-date fatal on all three targets.
Preserve warnings in build log and summary. A local Clang 17
fixture reproduced and demoted missing-coverage diagnostics;
a wholly mismatched function can also be reported unprofiled,
so the warning exception alone does not certify profile freshness.
Use fresh same-source training and merge, not arbitrary old data.
P19 original parent CI 8/8 and standalone CI passed; default
PGO OFF builds did not test the profile-use path. Retry in fresh
p19-repair directory; no measured PGO result yet.

### P19 repaired PGO result and P20 deterministic diagnostic

P19 repair 9/9 completed. Training 124.218s, 1792 functions,
19324 blocks, count 25179738799, exact reference image.
Independently verified raw/merged profile hashes, actual
ten PPMs. USE log 54 profile-use and 55 ThinLTO flag
occurrences, ten unprofiled ee_core TUs, successful build.
Receipt records unchanged 114 guest input hashes and shared
wgpu_native.dll. Six controls match reference. Three PGO
candidates share alternative PPM SHA-256
bada25a23c485a458db536255208b930073c10d3b559c0915c2d5eae9e8b954c;
65.246% pixels differ. Candidate fields 2514/2512/2514
vs 2509, PAD 2451/2449/2451 vs 2446, scripted 582, steps
43, VIF1 starts 382023 in all nine. No worker rejection,
fault, wait or IOP debt. Mean ThinLTO/PGO wall
33.544167/29.875000s, field 37.496656/38.370159Hz,
late 37.159855/38.149487Hz, EE CPU 27.755208/23.822917s,
process CPU 41.684896/37.822917s, worker execution
12.188156/12.073333s. All 12 primary timing comparisons
beat A/A spread but all candidate equivalence gates fail.
Reject promotion; async timing vs semantic defect unresolved.
Sampled transitions differ between same-runner controls
from ~11M dispatches, PGO vs r1 baseline first common
mismatch 11196416 in all three candidates. Not proof of
compiler fault or timing-only cause. P19 repair CI 8/8
and standalone passed.

P20 replay_host_pgo_audit.py reuses exact saved P19
runner-ipo and runner-pgo-use executables plus DLLs,
authenticated by P19 archive hashes; verify original O5
EE DLL/ELF/metadata/cache/card/recording and script.
Three serial diagnostic runs, A/A/B, 40M dispatches,
first-service VU1 deterministic join, GS async off, field
join on, stride one, batching off (required by join policy),
all fastmem off, P7 disabled. This changes scheduling policy
equally in all arms; not a throughput comparison or a proof
of accurate PS2 timing. Require actual join exercise,
native safety, no debt, full replay, capture raw images,
reports and sampled transitions; compare normalized reports
(removes established host timing fields only), trace and
image between both controls and both candidate comparisons.
Do not require old asynchronous P5u image. If A/A diverges,
audit is inconclusive; if A/A matches and candidate differs,
investigate before enabling PGO; if all match, evidence
supports scheduling sensitivity but does not prove full
semantic equivalence. No rebuild/retraining, defaults unchanged.
Saved local P19 directory required alongside archive. New
diagnostic not yet executed on Windows.

### P20 deterministic PGO correctness checkpoint; P21 EE IR PGO pilot

P20 3/3 complete; actual image SHA-256 independently verified
79318e59dacd3080625ba1d5d7c5ab570970a1a9f8a05a59366ad4b75931edfe.
All three timing-normalized reports exactly match, 169570
identical sampled transition keys/values; no missing samples.
40M dispatches, 2509 fields, 12347230291 EE cycles,
12142589252 guest attempts, 382637 VIF1 launches/waits,
446587399 native pairs, 2446/582 PAD polls, 43 steps, no
pending terminal job or debt. Mean ThinLTO/PGO wall
44.6405/38.907s (-12.844%), EE CPU 28.375/22.4375s
(-20.925%), process CPU 41.0859375/35.65625s (-13.215%).
This is a single diagnostic A/A/B, not a repeated async
throughput acceptance. Strong evidence of scheduling sensitivity;
not proof that asynchronous semantics are correct. Keep host
PGO opt-in guarded; use ThinLTO-only runner for guest trials.

P21 extends replay_host_pgo_audit.py with --guest-pgo-capture
P10_ARCHIVE and --jobs 8. Authenticate P19 saved ThinLTO
runner and original production cache, 29 captured hot IR
modules, all original object hashes. First compile/link/run
a small IR instrumentation DLL and require measured 90/10
branch metadata from the merged profile. If DLL profile
emission is unsupported, fail closed before retail training.
For the 29 modules, add stable unique source_filename on
staged copies to distinguish internal helper profile names.
Use matched Clang O2 and explicit production CPU name/triple
for control, IR profile-generate atomic and profile-use
objects; this is not bit-exact llvmlite O5 re-emission.
Preserve other 16045 original objects, complete metadata
and dispatcher/runtime link cache. Require guest definitions
using llvm-nm, matching LLVM tool versions, unchanged source
and staged IR, profile records for selected guest entries.
Isolated training DLL links Clang profile runtime only,
retail training must produce raw profile on exit; missing
coverage is fatal for selected modules. Original O5 plus
two matched Clang controls, instrumented training and
profile-use candidate all replay using exact same deterministic
ThinLTO runner and policy from P20. Compare normalized
reports, images and sampled traces (including original and
training). Only matched Clang A/A vs profile-use isolates
PGO. Instrumented timing excluded; one diagnostic group,
no throughput promotion. Store raw/merged profiles, build
logs, hashes and receipts; no production cache modification.
Windows full path unverified; local Clang 17 handwritten IR
shared-library fixture obtained exact 90/10 branch weights,
one captured hot module compiled to instrumented Windows COFF.
No guest arithmetic or native ABI changes, no new default.

### P21 Windows guest IR PGO success; P22 full inventory

P21 5/5 deterministic executions complete, independently verified all
five actual PPM hashes and timing-normalized reports, exact 169570
sampled transitions each. 40M dispatches, 2509 fields, 12347230291
EE cycles, 12142589252 attempts, 382637 VIF1 launches, 446587399
native pairs, 2446/582 PAD, 43 steps, no worker/native/IOP failure
or debt. Windows LLVM 22.1.8 DLL preflight exit/unload both recovered
90/10 branch weights; gameplay raw/merged hashes independently
verified, 84440/85032 bytes. 170 profiled LLVM functions, 7945
counters, total count 1249106203, all 29 guest entries exercised.
All 29 selected control/use object hashes differ; 16045 others
identical across all three archived object manifests. Object bytes
683470/1028094/815175 (control/generate/use); complete DLL
110110720/110359552/110242304. Original O5/control mean/use wall
44.484/43.7185/43.140s; EE CPU 28.250/27.65625/27.0625s;
process CPU 40.96875/40.3671875/39.765625s.
Matched PGO gains wall 1.323%, EE CPU 2.147%, process CPU
1.490% vs A/A variation .359/.791/.194%. Worker time
11.83924775/11.9015184s. Single deterministic group, not a
repeatable asynchronous performance acceptance. Do not promote.

P22 --guest-pgo-capture P10_ARCHIVE --guest-pgo-all stages and
authenticates every dispatchable EE module (not speculative source
files outside metadata), compiles matched Clang O2 control and
IR-instrumented full inventory. Run original O5 and both Clang
controls first; stop before instrumentation build if observed
equivalence fails. Compare instrumentation run before profile-use
build. Parse all guest profile records in one pass; fail on missing
or malformed records rather than treating them as zero. Use PGO
only for guest modules with positive counters; unexercised modules
reuse exact matched Clang control objects, not production O5.
Preserve all external definitions and complete metadata, verify
production manifest and all source/object hashes. Same saved ThinLTO
host runner and deterministic policy; five executions, training
excluded from performance. Compile in bounded parallel batches,
new coverage/reuse regression registered with CTest. Full inventory
compilation is substantially larger than P21; no Windows full-build
or performance claim yet. Production cache and defaults unchanged.

### P22 full EE IR PGO success; P23 guest-only ThinLTO

P22 5/5 deterministic executions, all actual PPM hashes,
normalized reports and 169570 sampled transitions independently
match. Full 16074 module coverage; 5051 exercised, 11023 cold.
All 5051 profile-use objects changed; all 11023 matched Clang
cold objects unchanged across archived manifests. Profile
53119 functions, 1928690 counters, count 2842199604.
Raw/merged 21506104/22015200 bytes independently hash-verified.
Original/Clang A/A mean/PGO wall 44.875/43.3125/42.0s;
EE CPU 28.0/27.234375/25.375s; process CPU
41.78125/40.28125/38.65625s; worker 11.920975/11.946649/12.038889s.
PGO-specific wall/EE/process gains 3.030/6.827/4.034%
vs A/A noise .649/.918/.776%. Full guest native object bytes
178138899/282137777/175053247 control/generate/use;
DLL bytes 141029888/192142336/139921920. Single deterministic
A/A/B group, no async or default promotion. P22 CI 8/8 green.

P23 --guest-thinlto-prior P22_ARCHIVE reuses exact saved P22
unprofiled Clang control DLL and same P19 ThinLTO host runner.
Requires full successful P22 receipt, identical input/source/
staged IR/toolchain identities. Authenticate and copy native
dispatcher/runtime glue from saved P22 directory against
archived receipts, reverify after candidate link. Compile full
inventory with same Clang O2 CPU/triple plus -flto=thin,
require LLVM bitcode and external guest definitions. Isolated
Windows LLD link with -flto=thin and bounded /opt:lldltojobs.
No PGO profile-use or training in P23. Four deterministic
replays original O5, A/A saved Clang, candidate; refuse
candidate build if original and A/A fail equivalence. Preserve
all existing metadata and source/cache files. Local LLVM 17
cross-target COFF smoke test linked a ThinLTO IR object with
lld-link and /opt:lldltojobs; not a full LLVM 22 Windows build.
Record full bitcode inventory and DLL hash, compare final
DLL size (bitcode size not equivalent to native code size).
No production cache mutation or default promotion.


## P23 guest-only ThinLTO results and P24 combined pilot

P23 completed all four deterministic replays: exact framebuffer bytes, 169591 identical raw dispatch lines (169570 audit samples), and terminal reports differing only in worker timing counters. Clang 22.1.8 compiled 16074 guest bitcode objects; manifest and receipt agree, 64 dispatcher and six runtime objects reused according to link receipts. Native DLL 133538816 bytes vs matched O2 141029888 (-5.312%). Mean A/A wall/EE/process/worker 42.930/26.7890625/39.8203125/11.83914035 s, candidate 44.203/27.21875/40.671875/12.0758798 s; regressions 2.965/1.604/2.139/2.000%, all exceed A/A spread. No promotion. P23 CI 8/8 passed.

P24 opt-in --guest-combined-prior P23_ARCHIVE additionally authenticates P22 profile bytes and coverage, P22 PGO DLL, P23 bitcode manifest, every saved object hash/header and ThinLTO DLL. Reuse cold P23 bitcode, recompile exercised modules with strict profile-use and ThinLTO diagnostics, link all bitcode with unchanged native glue. Six deterministic executions: original, matched A/A, saved PGO, saved ThinLTO, combined. Refuse candidate if single-variable controls differ; profile diagnostics fail closed (fresh matched training would be a separate repair if incompatible). No production cache or default changes. Windows build and execution pending.


## P24 combined result and P25 VU1 IR PGO

P24 all 5148 ZIP entries passed CRC. Six exact observed replays, actual PPM hashes, 169591 raw dispatch lines and 169570 sampled transitions; only three worker timing fields differ. P22 merged profile hash matches receipt, 5051 selected objects and 11023 reused ThinLTO entries; all 5051 compiler logs contain no profile diagnostic. DLL 132391424 bytes, link 130.33s, 64+6 reused glue objects. O2 A/A mean wall/EE/process/worker 43.9535/27.4296875/40.59375/12.3000978s; PGO 41.703/25.265625/38.515625/12.0720952s; ThinLTO 43.719/27.4375/40.390625/11.915658s; combined 43.016/25.8125/39.5/12.2705405s. A/A spread 5.331/3.133/1.848/7.138%. PGO alone remains best measured EE pipeline; combined EE gain 5.896% vs PGO 7.889%; no additional ThinLTO promotion. P24 CI 8/8 passed.

P25 --vu1-pgo-build BUILD_DIR uses authenticated P19 P6 static IR and table, matches active original receipt and saved P19 hashes, preserves both packed corrections and code identities. Fresh matched guest controls use original VU1 compiler flags and unique source identities, fixed original EE DLL; host IPO on, host PGO off. Instrument all guest VU1 IR atomically and link profiling runtime only into training executable. Require exact original/control/training equivalence; apply strict IR PGO to exercised indexed entry symbols and reuse cold matched control objects. Five deterministic runs, raw/merged counts and runner/object receipts. Full Windows build and tests pending; fail closed on incompatible toolchain, missing profile, dependency or ABI changes. No default changes.


## P25 retry and source-ABI gate repair

P25 retry ZIP 97 entries passed CRC; original and both matched controls completed with exact actual framebuffer hashes, normalised reports and 169570 sampled transitions. Full 55-program P6 inventory authenticated. Wall original/A/A 43.297/43.484/43.407s; EE CPU 27.203125/27.484375/26.84375s; VU1 CPU 12.578125/13.046875/13.078125s; process CPU 39.953125/40.65625/39.984375s. Generate compilation refused at program_14.ll (entry 0x0050), native symbol gate; compile log empty, exact missing symbol not archived. No training or PGO result. The old gate required all compiler-generated COFF externals to survive; repair derives required ABI from verified staged source definitions, rejects missing or foreign guest symbols and measured profile symbols (including local/undefined), archives per-module symbol differences before any rejection. Compiler constant-pool changes are not guest ABI changes. No relaxation of architectural or replay gates, no production changes. Previous P25 CI 8/8 passed; repair CI and Windows replay pending.


## P25 successful repair and P26 VU1 ThinLTO matrix

P25 repair CI 8/8 passed. Archive 328 entries CRC clean; five exact actual framebuffer hashes and terminal reports (only three worker timing counters differ); audit 169570 matching samples. 55 modules instrumented, 18 exercised, all 18 profile-use object hashes changed, 37 unchanged matched control objects. 256 functions, 36167 counters, total count 2309039171; raw/merged profile sizes 313448/315656, hashes independently matched. Program 14 receipt confirms two removed __xmm COFF constants, all three source ABI symbols retained. A/A mean wall/EE/VU1/process/worker 44.680/28.203125/13.2734375/41.6640625/12.31437255s; PGO 44.485/27.4375/13.578125/41.25/12.1197801s. Gains .436/2.715/-2.295/.994/1.580%, versus A/A spread 2.202/3.213/1.295/1.688/.847%. No performance promotion. Training 56.735s, control/use object sizes 5554062/5587249, executable sizes 16626688/16653312.

P26 --vu1-thinlto-prior P25_ARCHIVE authenticates archived raw/merged profile, source/tool identities, exact replay receipts and coverage, reuses profile without retraining. Fresh same-build host ThinLTO/PGO-off native O3 A/A and PGO controls, guest ThinLTO bitcode arm, combined profile-use bitcode arm; reuse 37 cold ThinLTO objects in combined. Preserve native registration table, verify bitcode magic and source ABI, require identical host object hashes across arms and unchanged shared DLL hashes. Six deterministic executions, fixed EE DLL, strict profile diagnostics and control equivalence. Final LTO can optimize across host/guest boundaries: identical host input objects do not prove identical final host machine code. New test of cold reuse selection. No production cache/default changes; Windows validation pending.


## P26 complete and P27 host/EE PGO integration audit

P26 CI 8/8 passed. ZIP 406 entries CRC clean; six actual framebuffer hashes identical and exact 169570 sampled transitions according to audit. Both raw/merged profile hashes verified; 55 VU1 bitcode modules in ThinLTO and combined, 18 exercised rebuilt and 37 cold bitcode objects reused in combined, 92 host object hashes recorded. A/A mean wall/EE/VU1/process 44.3985/27.8671875/12.984375/40.953125s. PGO 44.906/28.4375/13.265625/41.859375s; ThinLTO 45.235/27.984375/14.15625/42.265625s; combined 43.859/27.15625/13.375/40.640625s. Combined wall gain 1.215%, VU1 CPU regression 3.008% (A/A 4.332%). Executable bytes 16626688/16653312/14475776/15136256 for control/PGO/ThinLTO/combined. No VU1 PGO or ThinLTO performance promotion; no guest ThinLTO. P27 retains P6 corrected VU1 and host ThinLTO, combines saved host PGO and full EE IR PGO. `--host-ee-pgo-prior P22_ARCHIVE` authenticates saved P19 host runners and P22 DLLs, full EE production manifest, profile bytes, P22 archive run evidence and actual reference image. Uses relocated sibling paths, never old absolute experiment paths. No compilation/retraining. One original O5 reference plus three rotated A/A/host-only/EE-only/combined deterministic groups, all sixteen replays must exactly match archived P22 report, sampled transitions, framebuffer bytes and existing device/native safety gates. Compare all four measured variants within groups; only after exact diagnostic acceptance proceed to separately gated async throughput. Preserve P19 repair and P22 directories, original recording and ZIP evidence under experiments. New tests for schedule and full-inventory authentication. No production defaults or cache changes; Windows replays and CI pending.


## P27 deterministic combined success and P28 async acceptance

P27 archive 68 entries CRC clean; 16 exact actual framebuffer hashes, 169591 identical raw dispatch lines, 169570 matching audit samples; all P22 reference file hashes independently verified. A/A mean wall/EE/VU1/process 43.1171667/26.4114583/13.2552083/39.796875s; host PGO 39.1613333/22.125/13.5885417/35.8333333s, EE PGO 40.7656667/24.453125/13.0208333/37.5989583s, combined 37.536/20.4427083/13.46875/34.0364583s. Combined reductions 12.944% wall, 22.599% EE, 14.475% process, VU1 CPU +1.611%; all nine within-group wall/EE/process reductions exceed corresponding A/A variation. Deterministic performance candidate accepted, not async promotion. P27 CI 8/8 passed.

P28 --host-ee-pgo-async-prior P27_ARCHIVE --async-reference P10_ARCHIVE adds exact authenticated P27 replay and P10 reference identity gates to the same saved-binary matrix. Original plus three rotated A/A/host-only/EE-only/combined blocks under P19 async policy: GS/VU1 async, no field or deterministic join, stride 1, VIF1 batches 8. Require existing gameplay window/native/worker/IOP safety gates; retain strict P10 image and terminal work plus within-group VIF starts match for comparability. Record all divergences including normalized report/trace comparisons against deterministic reference; never require async traces to be identical to deterministic runs, never silently accept alternate image. Record field/present rates in original field window and final 5M dispatch window, CPU and wall gains versus A/A. Per-variant comparable only if all three groups pass. Visual review still required. No rebuild or retraining; existing P19/P22 directories and P10/P27 ZIPs, relocated experiments paths. New gate regression coverage; CI and Windows async replay pending.


## P28 rejected async acceptance and P29 scheduling isolation

P28 CI 8/8 passed. ZIP 68 entries CRC clean; all 16 complete, actual frame hashes verified. Only original O5 matched async reference image/work; all 15 O2/PGO runs diverged, including six unprofiled O2 controls. All 43 controller script steps/582 scripted polls complete. Visual review same arena/characters but different poses/frames. Original wall/EE/VU1/process 33.141/27.421875/12.21875/41.34375s. O2 A/A mean wall 31.9113s, EE 26.2734s, VU1 10.5052s, process 38.3802s; combined 27.677/22.0260/10.6927/34.2031s, but no comparable speed claim. Original fields/starts/pairs 2509/382023/446507118; O2 mean 2809.667/356981.5/409084938.3; host-only 3035/354136/405787451.7; EE-only 2515/382637.667/446898796.7; combined 2813.667/357151/409041829.7. Apparent late-window 127.497Hz combined is not equivalent work. Raw sampled trace compared to actual async original: first O2 baseline differing shared dispatch 11113472 (original 00185cb0 -> 001b82c4 RETURN; O2 reverse DISPATCH), one host PGO differs at 10789809 (HOST_YIELD vs EXCEPTION). These are observed differences, not root cause. All P28 performance_comparable flags false. Preserve P27 deterministic evidence, no async promotion.

P29 --scheduling-prior P28_ARCHIVE authenticates completed rejected P28 on same saved binaries and existing P27/P10 identities. One O2/combined pair per seven policies, alternating arm order: original async; GS sync only; batching off only; field join only; observation join only; first-service join only; exact P27 deterministic anchor (GS sync, first-service/field join, batch off). Verify selected flags and existing native/device/IOP/script/window gates; first-service join exercised; compare each pair and each replay against archived P22 exact normalized report, trace and framebuffer; also retain P10 image/work and VIF-start match evidence. Policy differences are diagnostic, not comparable throughput or promotion. Require deterministic anchor exact. No production changes/rebuild/retrain or deleted experiment dirs required. New policy-isolation tests and optional validator flags preserve previous defaults. Windows replay and CI pending.


## P29 partial screen and effective-policy repair

P29 CI 8/8 passed. Uploaded archive 40 entries CRC-clean. Nine completed 40M-dispatch runs, first eight admitted; stopped on ninth with "requested field policy not selected". Async O2/combined fields 2832/2914, GS-sync 2810/2891, batch-off 2828/3034, field-join 2811/2801; none matches reference image/work. Observation-join O2 completed in 42.422s with exact actual P22 framebuffer SHA 79318e59dacd3080625ba1d5d7c5ab570970a1a9f8a05a59366ad4b75931edfe, identical raw dispatch lines, 2509 fields, 12347230291 EE cycles, 382637 VIF starts, 446587399 native pairs; raw report differences only controller_wait_ns, worker_execution_ns and worker_queue_ns. Requested observation join alone was not the effective policy: saved runner reports GS async=1, first-service=0, observation=1, field join=1, batching=0; controller_wait_calls=382637. R5900 pinned 285bf53c src/tools/ee_game_runner_main.cpp lines 4382-4384 and 4419-4421 force field join and disallow batching when either deterministic join is enabled. This confirms the validator's refusal is appropriate, not guest execution failure. P29 repair replaces incomplete screen with five matched O2/combined pairs (10 runs): field join on/batching off with neither deterministic join, observation join with GS async, first-service join with GS async, observation join with GS sync, P27 first-service GS-sync anchor. All pairs use explicit effective settings, existing exact reference and native/device gates remain; compare join modes to matched base and GS sync to corresponding join mode. Capture actual policy markers before validation so future refusals retain evidence. Preserve prior P29 archive; same --scheduling-prior P28, fresh p29-repair output. Single-pair diagnostic, no throughput promotion or production changes; new CI/Windows execution pending.


## P29 repair complete and P30 observation confirmation

P29 repair CI 8/8 passed. ZIP 44 entries CRC clean, all ten complete. Matched field-join/batch-off O2/combined 2823/3029 fields, no reference match; observation, first-service, observation+GS-sync, deterministic pairs all exact actual P22 frame, 169591 raw trace lines, 169570 admitted transitions and normalized report. All eight correct runs 2509 fields, 382637 VIF starts/native jobs, 446587399 native pairs, one blocking controller wait per job and zero background polls. O2/combined wall seconds observation 42.047/37.625, first-service 42.188/37.969, observation+GS-sync 44.047/37.969, deterministic 44.125/38.359. Observation O2/combined EE CPU 25.484375/20.015625s, VU1 CPU 13.15625/14s, process 40.515625/36.125s, worker execution 12.1065536/12.589878s, controller wait 13.3021286/13.9007625s. Late field rates 23.1216/25.2539Hz, last 5M 22.9600/25.5266Hz. Single-pair evidence only, no throughput promotion. Pinned DMAC service_deferred_vif1 suppresses nonblocking publication in observation mode. Explicit fences collect results; host-ready-dependent publication implicated, exact originating observation not proven. Wait time includes worker work, not pure overhead.

P30 --observation-prior P29_REPAIR_ARCHIVE authenticates completed P29 repair and prior saved binary/workload identities. Same observation join+async GS, field fence on, batching off. Three rotated A/A/B blocks (9 uninstrumented replays), then two independent runner-thread scope profile runs and one native-overlap diagnostic (combined candidate). Exclude diagnostics from throughput calculations; retain exact reference report/trace/frame gates and P10 image/work, one wait per collected job and no background polls. Only the explicitly enabled read-only native-overlap counters are excluded from the diagnostic comparison; zero overlap is valid evidence. Validate accounting and late intervals. No source changes to runtime, no rebuild/retrain. Windows replay and CI pending.


## P30 completed data and P31 worker attribution

P30 CI 8/8 passed. Archive 52 entries CRC clean, all twelve return code 4, actual PPMs and raw dispatch traces identical to P22. Eleven accepted comparisons; last diagnostic refused by invalid counter invariant. Uninstrumented O2/combined means wall 42.711/36.343333s, EE CPU 25.770833/19.177083s, VU1 CPU 13.450521/13.734375s, process CPU 41.197917/34.713542s, late fields/s 22.684812/25.836910, final fields/s 22.520454/25.846488; wait 13.460552/13.706348s, worker 12.188075/12.431534s. Wall reductions per group 14.517/13.994/16.208%, EE CPU 24.623/24.067/28.017%, late fields/s gains 13.324/12.486/15.868%, all exceed A/A. EE profiling scope O2/combined seconds wait 13.135/13.447, native boundary 8.066/6.077, IOP service 6.981/4.870. Last overlap diagnostic 7100ns, 4 intervals, pending-at-entry 0, completed-at-entry 0, completed-at-exit 2. In pinned R5900 ee_vif1.h native_execution_begin/end and ee_vif1.cpp submit, jobs can start within native MMIO, so exit completions are not bounded by entry-pending count. Retain completed-at-entry bound; regression uses exact P30 numbers. Independent raw final report differs from P22 only within worker diagnostics/timing. Pinned ee_hw_bus.h observation service conservatively joins if DMA IRQ masks bits 17/18, INTC masks 0/5 or PATH3 active; reason frequency not yet measured. Do not relax any guest fence on this evidence alone.

P31 --worker-attribution-prior P30_ARCHIVE revalidates all twelve P30 replays offline against authenticated P22 reference (saved archive CRC, report/image bytes, exact normalized/trace checks, existing receipts, profile evidence, comparable groups, corrected overlap accounting). Then four read-only worker-only profiles: O2 and combined PGO for observation and first-service joins, both with async GS, same binaries, full guest work and exact image/trace/report gates. Validate worker profile counters, existing late program checkpoints, exclude only additional diagnostic compiled_attempted_pairs from normalized report and preserve actual attempted/native pair counts. Separate worker-native arithmetic, XGKICK and remaining worker execution costs; diagnostic timing not throughput. No rebuild or retrain; no P30 folder needed. Future join-reason instrumentation requires an isolated runtime build; no runtime semantics changed in P31. Windows execution and CI pending.


## P31 completed — worker execution attribution

P31 CI 8/8 passed at 9aaee217786791e7459e3ae956cf06ed47050e5f. Archive SHA-256 32c08061dab20dbaaf83e1472bfe8c2bf0e936e451f65298857e1bf12a4e5a21; 20 entries CRC clean. All four actual report and image hashes verified against receipts; 169591 raw dispatch lines identical to P22 in each arm, 169570 admitted samples exact per audit. P30 offline revalidation successful including all 12 comparisons. All four 40M-dispatch runs reproduced 2509 fields, 382637 VIF1 starts and 446587399 native pairs. Worker execution/compiled exclusive/controller wait seconds: observation O2 12.3609275/11.9766504/13.6511291; observation combined 12.6379623/12.2653442/13.9266343; first-service O2 12.4374231/12.0642408/13.7561196; first-service combined 12.6998391/12.2930255/14.0323622. Compiled native execution about 97% of worker interval; join policy changes worker interval by less than 1%, diagnostic only, no A/A comparison or throughput promotion. Validated late throughput remains P30 25.836910 Hz. Keep P27 preferred pipeline: host ThinLTO+PGO, EE IR PGO, P6 corrected static native inventory; no guest EE/VU1 ThinLTO or VU1 PGO. Prior P28 host-readiness publication rejected; deterministic observation/first-service modes pass exact workload. No fence relaxation yet.

## P32 — deterministic VIF1 join-reason attribution

R5900 84563c9c4bae3a25f621bce4e5c1096b4d2fa82f advanced existing feature/gs-webgpu-optimisation directly; redundant R5900 draft #8 closed. Opt-in PS2_VIF1_JOIN_PROFILE=1. EE-thread-owned counters for pending/idle service, requested/effective waits, worker readiness at entry, completed/rejected/still-pending outcomes and cancellation. Source IDs 0 direct, 1 background, 2 field, 3 status read, 4 ordered read, 5 ordered write, 6 CRT, 7 DMA register write, 8 PATH3 launch, 9 VU0 sync, 10 CMSAR1. Reason bits 0 caller wait, 1 DMAC17, 2 DMAC18, 3 INTC0, 4 INTC5, 5 active PATH3 (mask bits recorded at observation-policy background service; direct fences record explicit reason/source). Histogram partitions pending service calls by source and mask; individual bit counts overlap. Existing worker controller-wait counter deltas are elapsed wait-call time, not exact OS blocked time. Cancellation aggregate separate; any waits outside covered DMAC service remain explicitly unattributed. Compile-time classification and accounting assertions plus parent Python histogram regression. No publication, cancellation, IRQ or guest arithmetic changes intended. Native-overlap counters disabled in initial matched runs; cycle/dispatch locations, staged-effect analysis and finer cancellation causes deferred, not inferred.

New replay_vif1_join_attribution.py authenticates the uploaded P31 archive by SHA and CRC, its archived P22 reference, P19 archive and entire retained corrected static inventory, original ELF/card/input recording and P22 PGO DLL. Mirrors existing Ninja Release host configuration, builds isolated host ThinLTO runner without host PGO or retraining, using original P6 objects. No production object/cache/IR overwrite. Three ordered runs: rebuilt observation control with profile off (must pass exact reference first), observation profile on, first-service profile on; async GS, no batching, forced field joins. Exact normalized report, raw trace and image plus existing gameplay gates; remove only new host diagnostic object after validating accounting. No promotion from this diagnostic. Output ZIP contains reference, configure/build logs, reports/traces/PPMs and join-attribution.json, including refusal evidence. P19 packed-correction directory must remain intact or use --inventory for an exact relocated copy; saved binaries cannot substitute for link inputs. Windows build/replay unverified; CI pending. PR #189 untouched.


## P32 accepted — DMAC channel-1 completion fence

P32 archive SHA-256 941da805bdd97cf14745039821eafd2c664e57bc5a59cc953baf1b4b254d8dc9, all 18 entries CRC-clean. CI 8/8 passed at 1ed26f900f42620789861b538991dbe21a3fd9e1. All three actual report/image SHA-256 values matched receipts; all 169591 raw trace lines identical to P22. Independent report inspection found only worker_execution_ns, worker_queue_ns, controller_wait_ns and the opt-in join object differ. All arms exact at 40M dispatches, 2509 fields, 12347230291 EE cycles, 12142589252 guest attempts, 382637 VIF1 starts/native jobs and 446587399 native pairs. Async GS and effective join/batch settings confirmed. Rebuilt ThinLTO (no host PGO) runner SHA cf9e6f63698847252d2cef7aaf77fe6d9dc00b07fa3e5238af1b8791f31c8c72. Control/observation-profile/first-service-profile wall seconds 41.703/42.640/41.454, worker execution 12.5236783/12.7367881/12.5187924, queue 0.4229262/0.4924323/0.4116492, controller wait 13.8178701/14.1646796/13.7859445, late fields/s 23.605723/23.051867/23.653791. Diagnostic only, no A/A groups; P30 25.836910 Hz remains accepted throughput.

Observation: all 811 pending calls were completed transactions at background service, reason mask 2 (DMAC mask bit17 only); zero explicit waits, zero ready-at-entry, zero still-pending/rejected/cancelled and zero unattributed wait. First-service: all 811 calls explicit requested wait, source background; one ready at entry. Its mask counters were not evaluated and do not establish mask state. Both collected 382637 worker jobs; 471.8076 jobs per completed DMA transaction on average; observation wait 17.4657 ms/transaction. Transaction publication is not worker-job collection. In ee_dmac.cpp finish_deferred_vif1 successful completion sets channel1 post-transfer registers and raise(1u), setting CIS1 and synchronising IRQ. Thus mask17 guards a real effect, not merely a hypothetical unrelated IRQ; cannot simply remove it. In ee_vif1.cpp resume_deferred(true) repeatedly collects jobs and advances private state until publication, so delaying only the first wait cannot remove the serial inner loop. Same-packet batch planner stages all output until original transaction publication, stops at IRQ, FLUSH, MPG, DIRECT, MSCALF or unsupported formats, and probe clears batch count before submission. No publication change justified from these findings.

## P33 — entry dependency and same-transaction batching shadow

R5900 existing feature branch commit 0dc9650dae8f93152de4b27bf8541d63ffd1e320. No additional PR. Adds host-only dependency histogram while join profile enabled: entry D_STAT.CIM1 (bit0), CIS1 (bit1), any masked DMAC pending (bit2), CPU Status IE/EIE and !EXL/ERL (bit3), CPU Status.IM3 (bit4), CPU bound (bit5). Entry CPU status is a snapshot, not a proof of future interrupt eligibility or permission to postpone publication. Per bucket: pending calls, completed transactions, collected worker jobs, wait calls, wait elapsed ns and maximum jobs per service. All partition totals reconcile with actual worker counters and P32 join accounting. No guest state modification. Compile-time tests for mask classification and histogram; Python refusal tests for inconsistent totals, duplicates and invalid maxima. Existing read-only batch probe permitted under deterministic joins (still refuses actual batching simultaneously); no change to batching or publication decisions. Probe clears its plan before submission; extra candidate launches overlap and cannot be summed as saved jobs.

Replay --dependency-shadow-prior P32_ARCHIVE authenticates P32 SHA/CRC, all three actual image/report hashes, raw traces, normalized reports, P22 reference bytes, input and inventory identities, mask17 evidence offline. Rebuild isolated ThinLTO host only, no retraining or guest object changes. Run rebuilt observation control first, then observation join with shadow batch probe limits 8 and 32. Existing exact gates retained; validate dependency partition and batch eligibility totals before excluding only new diagnostic objects. All three must reproduce same deterministic reference and effective async GS, no actual batching. Compare shadow eligibility and stopping reasons across limits, IRQ gate snapshot and jobs per service; no candidate throughput claims. Guest-cycle/dispatch coordinates and staged future-effect/IRQ deadline proof still outstanding. CI and Windows replay unverified at implementation.


## P33 accepted — interrupt dependency and batch eligibility

P33 archive SHA-256 c570df219c8b5dd94c07378d5aa2d8168ea37c8b5c180cd3bb39d261d46d8bbf, all 18 entries CRC-clean. CI 8/8 passed at 6e9e41166bd520635b922334d4f40586ebe21c14. All three actual report/image SHA-256 match receipts, 169591 raw dispatch lines exact against P22. Independent inspection confirms only worker timing and join/dependency diagnostic objects differ. Archived P32 revalidation passed all three. Control/shadow8/shadow32 wall 41.922/41.921/41.797s; worker 12.3273443/12.2274218/12.2202972s, queue 0.3976088/0.3928952/0.3955896s, wait 13.5971527/13.4562342/13.4423967s; late fields/s 23.118598/23.311205/23.194837. Diagnostic only, no A/A groups or throughput promotion. All exact workload (40M dispatches, 2509 fields, 12347230291 EE cycles, 12142589252 attempts, 382637 VIF1 starts/native worker jobs, 446587399 native pairs). Both shadow arms: all 811 deferred joins at background service, reason mask 2 only, dependency mask 57 (CIM1 enabled, CIS1 clear, no masked DMAC pending, CPU IE/EIE open and EXL/ERL clear, IM3 set, CPU bound). Completion raises actual CIS1, hence no simple interrupt-based fence exemption. 382637 jobs per 811 services (471.8 average), max 614. Zero unattributed wait. Batch shadow 8/32: all launches staged PATH2 prefix, original eligibility zero, relaxed eligible 331767 (86.70%), overlapping extras 1882670/5882332; stop reason 19 FLUSHA 134751/245149, 130 launch limit 235999/125601, 133 initial MSCALF 11887/11887. No actual batching. Candidate prefixes overlap and cannot be summed as saved worker jobs.

## P34 — actual deterministic same-transaction batching

Existing R5900 feature branch commit ec08080e13040aad5a8efc68024237551449e44c. New explicit PS2_VIF1_DETERMINISTIC_BATCH=1 requires async VU1, observation join, no first-service join and PS2_VIF1_BATCH_VU1_LAUNCHES=1; otherwise refuse. Old normal/default paths preserved. Use existing private transaction planner and worker unchanged; keep all observation, DMA/IRQ, field and MMIO publication decisions intact. No guest arithmetic changes. Rebuilt ThinLTO host only; no host PGO/retraining, no guest regeneration, same P19 corrected static inventory and P22 EE PGO DLL. Replay --deterministic-batch-prior P33_ARCHIVE with existing P32/P31/P19 inputs. P33 SHA/CRC and actual report/image/trace/reference bytes and receipts revalidated offline. Run rebuilt observation control first then actual limits 8 and 32 under observation joins with join/dependency diagnostics. Refuse on any architecture, report, raw trace, image, IRQ dependency or transaction discrepancy. Only submitted_jobs/collected_jobs/controller_wait_calls may differ in normalized comparison after requiring equality of all three actual counts, positive batching, submitted + extra launches == unchanged guest VIF1 starts, extras within limit, no failures/discards/pending/polls. Raw counters retained, guest attempts, native pairs, per-program profiles and other architectural fields compared exactly. Python regression exercises invalid counters and ensures attempted-pair discrepancies remain visible. No throughput promotion from instrumented single arms; if correct, follow with matched repeated uninstrumented A/A/B and broader workloads. P34 Windows execution and CI pending. PR #189 untouched, no separate PR.


## P34 accepted — exact actual batching

Archive SHA-256 03388628a5d510c9e64843341b5a217aaf93ac3f03a7aa6d261c8e31f9807f5f; CRC 18/18, actual report and framebuffer SHA-256 verified, 169591 raw dispatch lines exact against included P22 reference in all three arms. P32/P33 offline revalidation reported accepted. Independent raw report comparison found only worker timing, the three reconciled transport counters and opt-in diagnostic objects differ. Control/limit8/limit32 jobs 382637/83075/55730; extra launches 0/299562/326907; batched jobs 0/71188/43843. Limit32 eliminates 85.435% of handoffs, limit8 78.289%. Native pairs 446587399 and guest starts 382637 unchanged. Both profiled candidates complete 811 mask2 deferred transactions and dependency mask57, max jobs/service 131/91, zero failures and unattributed wait. Wall 41.312/39.281/39.172s; worker execution 12.2526495/12.1178157/12.1481311s; queue .3775316/.1238447/.0920731s; controller wait 13.4745642/12.4350582/12.3581558s; late fields/s 24.066633/25.117945/25.322867 (+4.37/+5.22%); final 5M fields/s 23.904382/25.060393/25.354043. Single instrumented comparison, not a promotion; P30 25.836910 Hz remains validated production-oriented baseline. P34 saved runner SHA-256 7829247c44afc075f353c7796e1b8469fb72cdc41876d6409d9be91545420f1a. No interrupt-fence relaxation.

## P35 — repeated uninstrumented batching comparison

Use --batch-comparison-prior P34_ARCHIVE with existing P31/P19/P32/P33 inputs. Authenticate P34 archive and actual report/image/trace/reference bytes, diagnostic and transport receipts, retained runner and DLL hashes; reuse the existing P34 runner directory (not a rebuild, not host PGO). Three four-arm blocks A/B8/A2/B32, B32/A2/B8/A, A2/B32/A/B8. Each block contains two unbatched controls and actual deterministic batch limits 8 and 32. Join attribution and batch probe disabled throughout; exact observation publication, async GS and forced field joins. Same native workload and exact raw trace/image/architectural comparison after only reconciled transport counters; each candidate must reproduce P34 transport counts. Reauthenticate inputs and runner at exit. Compare wall speedup and late/final-window throughput against within-block mean A/A; require positive gains exceeding full relative A/A spread in all three blocks and all three metrics for a candidate to pass the noise gate. This is a conservative screening rule, not a statistical confidence interval; no automatic promotion, no cross-run PGO comparison. No changes to R5900/R3000A, guest IR, object cache or saved binaries. P35 CI and execution pending.


## P35 accepted — deterministic batch32 passes all screening gates

Uploaded archive SHA-256 89862109d95e1affc63b200c968b2be6633040cc086a3b682620393f7ab40da9; 52 entries CRC clean, 12/12 actual report/image hashes and raw dispatch traces independently verified against included P22 reference. Only worker timing and the three reconciled transport counters differ. CI 8/8 passed at 5f1118ea87e3855295ffb51b6e1a43a7a39808f7. P34 CI 7/8 passed, remaining Build and test cancelled (superseded by P35). Prior P32/P33/P34 revalidation receipts present; P34 runner SHA 7829247c44afc075f353c7796e1b8469fb72cdc41876d6409d9be91545420f1a. Mean control/limit8/limit32 wall 39.518333/38.479000/38.417000 s; late fields/s 24.633449/25.589426/25.626673; final fields/s 24.607605/25.501722/25.616522. All starts 382637, native pairs 446587399, fields 2509; jobs 382637/83075/55730. Mean within-block gains wall +2.6919/+2.8604%, late +3.8821/+4.0283%, final +3.6351/+4.1032% for limits8/32 respectively. Limit8 narrowly fails group1 wall (3.40394% gain <3.44747% A/A spread); passes eight of nine gates. Limit32 passes all nine. This is screening evidence for limit32 on this workload, not statistical proof of superiority over limit8. Mean worker execution ~12.035/11.989/12.010s, queue .301401/.099024/.079500s, wait 13.138721/12.270065/12.201837s. Transport savings alone do not eliminate the underlying compute bottleneck. Keep deterministic batch32 opt-in pending combined-pipeline verification.

## P36 — matched host PGO with deterministic batch32 and existing EE PGO

Use --combined-batch-pgo-prior P35_ARCHIVE with previous archives and exact retained guest inputs. Authenticate P35 SHA/CRC, all twelve actual report/image/trace bytes, transport receipts and performance screening result offline. No P35 executions repeated. Require clean tracked R5900 source at ec08080e13040aad5a8efc68024237551449e44c. Mirror active Release Ninja/Clang configuration in isolated host-build; compile host ThinLTO OFF-PGO, GENERATE, then USE with same corrected static VU1 manifest. LLVM tool versions must match. One exact deterministic observation batch32 training replay on existing P22 EE PGO DLL, excluded from comparison; verify same guest architecture, raw trace, image and P34 transport before merging profraw; verify nonempty profile counts, compiler flag evidence and unchanged DLL dependencies. Preserve training/profile/build logs and saved runners. No guest regeneration or reuse of stale host PGO counts. Three rotated five-arm blocks with A/A2 matched ThinLTO batch32, C/C2 new host PGO unbatched, B new host PGO batch32. 15 measured runs, same guest DLL/inventory and exact gate, no profiling diagnostics. Compare B against both duplicate control pairs, separately requiring gains larger than respective full A/A spread for wall/late/final metrics in every group. Training on batch32 intentionally favors the candidate training policy; C/C2 is a within-binary batching ablation, not an independently trained optimal unbatched pipeline. Reauthenticate measured binary and profile hashes and guest inputs. No source/submodule/default-policy changes; no automatic promotion. P36 CI and Windows execution pending.


## P36 — exact combined pipeline, host PGO passes; batching repeatability unresolved

Uploaded archive SHA-256 44b453f18baa5dbdfd14704afe145c8806fae3bacafda34521f98c39400923fd; all 78 ZIP entries CRC clean. CI 8/8 passed at 1119b1424c7cf1b873dd9dcf0f4294dec6b44420. Independently verified all 15 measured executions plus exact instrumented training against the included P22 reference: actual report/image hashes, raw 169591 dispatch lines, full raw report differences confined to the three worker transport counters and worker execution/queue/controller-wait timings. All starts 382637, pairs 446587399, fields 2509, no worker failures/discards/pending. LLVM 22.1.8 matching clang/llvm-profdata; actual raw and merged profile hashes verified. Profile contains 1808 functions and 19414 blocks; training 138.109 s excluded. Actual build logs show ThinLTO in all three modes and correct PGO flags; ten unprofiled-file warnings in USE log, not full source coverage. Saved PGO-use runner SHA-256 d6fa482d6f2a7b4b4e87297294d6dbc2bcd8e8d6f7583932bf307e7bd5a3f119 (receipt; executable itself not included in ZIP).

Mean matched ThinLTO batch32 / new host PGO unbatched / new host PGO batch32: wall 39.002500 / 36.518333 / 35.515333 s; late fields/s 25.604513 / 25.760276 / 27.103293; final fields/s 25.593551 / 25.500066 / 27.004261. Worker execution 12.003690 / 12.038418 / 11.985315 s; queue .084819 / .309321 / .079549 s; controller wait 12.205788 / 13.165977 / 12.181649 s. Host PGO passes all nine within-block gates: mean wall speedup +9.8317%, late +5.8493%, final +5.5102%. Batch32 improves every metric in all blocks but passes seven of nine gates: mean wall speedup +2.8383%, late +5.2124%, final +5.9274%. Group2 wall gain 1.1877% < 1.4905% full A/A spread; final gain 7.5813% < 11.1055% spread (unbatched final 23.236341 and 25.968557 Hz). Do not promote batch32 in combined pipeline solely from highest measured 27.103293 Hz mean; keep the P36 failed screening gates visible. Host PGO trained on batch32; comparison of batching uses same executable. No attribution of noisy controls to a specific external cause without evidence.

## P37 — pre-specified independent repeat of combined-pipeline batching ablation

One additional three-block A/A/B repeat on the saved P36 PGO-use executable and same P22 DLL/guest inventory. No recompilation, host training, source/submodule/default changes, or reruns of previous experiments. Replay --repeat-combined-pgo-prior P36_ARCHIVE with existing P31/P19/P32/P33/P34/P35 inputs; authenticate actual P36 training and all fifteen measured report/image/trace bytes, profile hashes, comparison receipt and P34 transport, then authenticate saved P36 PGO runner/dependencies. Blocks A/B/A2, B/A2/A, A2/A/B, A/A2 unbatched, B actual batch32. All nine exact architectural gates and transport reconciliation; compare wall speedup and late/final throughput against respective mean A/A using the unchanged full-spread threshold. No discarded or replaced timings. Report all three blocks, retain P36 failure and evaluate both studies together; do not continue repeating until a pass. P37 CI and local execution pending. This isolates residual transport benefit before returning to native VU1 computation.


## P37 accepted — combined PGO batch32 working workload baseline

Archive SHA-256 74b22a39cac1d7460adc0e1cc980f10fa8af5da5e88da39499aff2089d9e680b; CRC 40/40; independently verified all nine actual report/image hashes and 169591 raw dispatch lines against included P22 reference. Raw report differs only in three worker timing counters and, for batch32, three reconciled transport counters. All runs exact 382637 guest launches, 446587399 native pairs; batch32 collects 55730 worker jobs and 326907 extra launches in 43843 batches. CI 8/8 at 6171e096afac0a137774d94d903f0d4fe8c8842d. Mean unbatched / batch32 wall 36.260667 / 34.932333 s; late Hz 25.900281 / 27.247136; final Hz 26.002307 / 27.087380. Worker execution 12.029168 / 11.935611 s, queue .299308 / .075582 s, controller wait 13.140224 / 12.123145 s. Mean within-block gains wall +3.8024%, late +5.2162%, final +4.1742%. All nine gates pass; P36's two misses retained, pooled descriptive evidence 16/18 gates passed and all 18 gains positive. Adopt the P36 saved host PGO executable + deterministic batch32 + P22 guest EE PGO + P6 static VU1 inventory as the working exact-replay baseline, not a general-game default. No further batching repeat. Saved runner SHA-256 d6fa482d6f2a7b4b4e87297294d6dbc2bcd8e8d6f7583932bf307e7bd5a3f119 (receipt only, executable not included in upload). At 27.247 Hz, 59.94 Hz still requires approximately 2.20x throughput; native computation is the next target.

P37 terminal architectural program counts: index 52 PC 0x0730 204945137 native pairs, index 49 PC 0x0620 77666634, index 28 PC 0x0130 70328833, index 44 PC 0x0420 59094500, index 46 PC 0x05A0 25480122. Together 437515226 of 446587399 pairs (97.97%). P6 already corrected the top two; broad extension to the remaining three regressed P8. Pair counts are not host time.

## P38 — exact combined-pipeline VU1 hot IR capture

Parent-only tooling; no source lowering, runtime, submodule or default-policy changes. Replay --hot-vu1-prior P37_ARCHIVE with existing P31/P19/P32/P33/P34/P35/P36 inputs. Authenticate P37 SHA/CRC, nine actual archived report/image/trace bytes, performance and transport receipts; prior failed P36 performance gates remain intact. Reuse saved P36 PGO-use executable, verify DLL and runner hashes and P19 corrected static source/object inventory. One diagnostic deterministic batch32 run on P22 EE PGO DLL with worker-only profiling, checkpoints 35000000 and 39500000 dispatches. Profile enabled throughout; checkpoint deltas isolate late gameplay. Require exact guest architecture, raw trace, framebuffer and transport after validating then excluding worker-only compiled_attempted_pairs and existing timing/program attribution fields. Require all program counters reconcile with worker total, no fallback, exact identities indexed by library_index (PC/hash alone may duplicate), monotonic checkpoint counters and exact registration slot order. Rank all 55 programs by full and late compiled exclusive ns, report ns/pair and time share; capture original IR bytes for the union of top five executed programs in each window plus static table, manifest and packed inventory receipt into hot-vu1-ir.zip with SHA-256 provenance. Reject missing/reordered registration rows, mismatched source symbol or hashes. No guest arithmetic transformation yet; use captured real IR to design next narrow differential-tested optimization. Timing is intrusive diagnostic only, not comparable with P37. CI and Windows execution pending.


## P38 accepted — combined-pipeline native VU1 hotspot attribution

Uploaded archive SHA-256 229c284275d4ac4d806b1b7f315cd8ccea41b361aa361afd06e80a0160e6cf6e; all nine outer entries and nine nested entries CRC clean. Nested hot-vu1-ir.zip SHA-256 29643c9d74534d2a01d3ee16e1e0f9a28a9b69a7bc19690c469cceac6219c252; all eight captured source/manifest/receipt hashes independently verified against original P19 inventory receipt, selection.json exact. Actual report SHA 89e62671162a4ec4cb72cf500c01f874d813ecd336c9b11ad9e5b3f2dc8941f6; actual framebuffer and all 169591 raw dispatch lines exact against P22, whose three reference hashes independently match prior receipts. Only vu1_worker timing/compiled profile/three transport counters and vu1_aot program profile fields differ. All 382637 guest launches, 446587399 native pairs, 55730 worker jobs exact. CI 8/8 passed at 555e74ba07c133f15eb9a3b9e33f304eb2bf08dd. Diagnostic wall 35.235s, late 27.279304 Hz, final window 27.186559 Hz. Worker execution 12.0319378s, compiled exclusive 11.6924314s (97.18% of worker time), XGKICK .0756539s, queue .0810487s, controller wait 12.2270773s. Full program52 PC0x0730 6.8408445s, 58.5066%, 33.3789 ns/pair; 49 PC0x0620 1.9572133s, 16.7391%, 25.2002 ns/pair; 28 PC0x0130 .976125s; 44 PC0x0420 .927156s; 46 PC0x05A0 .6791502s. Top five 97.33% compiled time. Late checkpoints 35004416/39501824 dispatches, fields 2398/2498, 73068960 pairs and 1.8945827s compiled exclusive; same top five (52 58.67%, 49 16.97%). P37 27.247136 Hz remains accepted baseline; P38 timing is diagnostic.

## P39 — isolated exact vector leading-zero lowering

Captured program52 SHA 49654ad6834c305852b84fc6e20344bbaca30800534f0e56cbb077e54d62657d. The existing vu_clz26_4 computes CLZ via masked 26-bit magnitude, unsigned max, exact signed-int-to-float conversion and exponent extraction. Its sole call site is in vu_add4; each guarded significand <=2^25-2, sum magnitude <2^26. For n>=4, clearing bottom two bits preserves leading bit and makes n exactly representable as binary32; n=1..3 kept by max with low bits, zero yields 32. Replace only that helper with llvm.ctlz.v4i32(..., false), preserving zero semantics, caller, arithmetic flags, all Booth correction and guest timing. Authenticate exact program, helper and caller SHA and sole call site, add intrinsic declaration only; no fast math or approximate arithmetic. Local clang17 Linux x86-64 -march=native differential against actual captured helper passed every 67108864 input magnitude at each of O0/O3 (134217728 lane comparisons), O3 emitted vplzcntd on local AVX512CD/VL host. This does not predict user CPU support or performance; Windows clang22 target must independently pass exhaustive test and archive its assembly. Static program52 has 74 vector FMAC call sites (46 MADD, 23 MUL, 3 SUB, 1 MSUB, 1 ADD); counts are not dynamic opcode attribution.

Replay --clz-prior P38_ARCHIVE with previous inputs; authenticate actual P38 run, raw trace, reference, profile ranking and nested source bytes offline. Verify original compiler receipt and exact frozen P19 inventory, reproduce exhaustive helper probe on actual compiler, compile one isolated candidate guest IR/object pair using original flags, preserve all other files byte-identical. Reuse P36 merged host profile with identical unchanged R5900 source, build matched control and candidate PGO/ThinLTO runner in same isolated host build; require unchanged host object hashes after candidate relink and matching dependencies. Retain both executable hashes, probe source/logs/assembly, transformed IR and original/candidate inventory hashes. No guest regeneration or production overwrite, no host retraining; combined PGO profile intentionally held constant. Three rotated A/A/B blocks, both control and candidate deterministic batch32, exact architecture/raw trace/image/transport with unchanged P22 EE DLL and corrected inventory except program52. Same strict screening rule. No actual Windows performance result or default/source-lowering promotion yet. P39 CI pending.


## P39 — exact CLZ rewrite rejected for performance

Archive SHA-256 09b245976c504f8d1ae3f341d1634f6256ff07660565c7abced6a1d523950c8d; CRC 57/57; independently verified all nine report hashes, actual framebuffer bytes and 169591 dispatch lines against P22. Only three host timing and three reconciled transport counters differ. Transformed IR and P36 merged profile hashes verified; 92 unchanged host objects and 112 unchanged guest inventory files are reported, not independently authenticated object bytes. Both O0/O3 exhaustive 67108864 magnitude tests passed. Mean wall speedup +0.3589%, late throughput -0.0729%, final throughput -0.5872%; two of nine noise gates passed. Reject CLZ candidate, keep original P6 inventory and P37 baseline. P39 CI 8/8 at ad336862cce87c533cc0d49c0158a36084153f93. Original compiler flags were only -O3 -Wno-override-module; assembly contains software packed leading-zero expansion, not vplzcntd. User confirmed AMD Ryzen 5 3600 (Zen 2): AVX2, SSE4.1, scalar LZCNT, BMI1/BMI2, but no AVX-512 or packed VPLZCNTD. Generic target is a separate optimization opportunity; native target does not make packed CLZ a single instruction on Zen 2.

## P40 — native Zen 2 CPU targeting, unchanged VU1 IR

Use --native-target-prior P39_ARCHIVE with prior inputs. Authenticate P39 actual nine reports/traces/images, transformed source/profile bytes, exhaustive probe receipts and failed performance result. Recompile all 55 retained original P6 VU1 program objects using the original compiler and flags plus -march=native. Require Clang -### target evidence to report znver2, +avx2, and no enabled AVX-512 features, matching the declared Ryzen 5 3600 test host. Refuse unexpected per-function target overrides. No CLZ rewrite or new fast math, no guest IR regeneration, no changes to registration table, manifest or other guest source files; compare all frozen inventory hashes and expected exported guest symbols. Record resolved target features, per-object build logs, object sizes and program52 assembly. Reuse P36 merged host PGO profile and matched isolated host PGO/ThinLTO builds, verify identical host object hashes and dependency hashes after relink. Three rotated A/A/B blocks, both deterministic batch32, exact architectural, image, trace and transport gates. Retain full A/A noise screening; no host/EE CPU target changes or retraining. Native-target objects are host-specific; do not promote globally portable caches from this experiment. New test verifies target evidence rejects other CPUs, absent AVX2 and enabled AVX-512. P40 CI and local execution pending.


## P40 accepted — Zen 2 VU1 target working baseline

Archive SHA-256 f5a21856bdb6074408730e2dacb1c68ddf20b310b20772ab3628f3043b3c3a22; all 103 entries CRC clean, all nine actual report/image hashes and 169591 raw trace lines independently verified against P22, whose reference hashes match prior receipts. Only three worker timing and three reconciled transport counters differ. All nine runs retain 55730 jobs, 326907 extra launches, 43843 batches, 382637 guest starts and 446587399 native pairs. CI 8/8 at 559461194d59a329dd095d881cee9aff229e85ff. Actual Clang 22.1.8 driver log resolves znver2, AVX2/BMI/FMA/LZCNT enabled and AVX512 disabled. All 55 program objects changed according to the inventory receipt; other 59 files including IR/table unchanged. Object total 5554062 -> 4284963 bytes (-22.85%); actual object and executable bytes not in archive. P36 merged profile bytes independently verified. Mean generic / native wall 34.820167 / 32.166667s, late Hz 27.542703 / 30.801797, final Hz 27.301984 / 30.541582; worker execution 12.306751 / 9.941092s, controller wait 12.519542 / 10.154714s, queue .093088 / .091915s. Within-block mean gains wall speedup +8.2566%, late +11.8623%, final +11.9013%; all nine gates pass. Adopt P40 native static inventory as working Ryzen 5 3600 workload baseline, not portable or general-game default. P39 CLZ rewrite remains rejected. Target identity must eventually be part of production cache identity. Saved native runner receipt df1226d7a75ad62b393df896c31b02d252f1cf5596b41a6f3660bcc834e39308.

## P41 — isolated native host C++ compilation

Replay --host-target-prior P40_ARCHIVE with previous archives. Offline authenticate all nine P40 actual reports, traces/images, CPU detection, transport, profile and performance receipts. Reuse retained P40 native-target-inventory directory and P36 profile, verifying every input hash; no guest build. Require unchanged R5900 pin and tracked source, matching Clang version, matching native CPU/features. Matched isolated Release host C++ generic control and native candidate; only CMAKE_CXX_FLAGS gains -march=native, existing architecture overrides refused. C compilation flags unchanged, compare C object hashes and shared DLL dependency hashes. Verify runtime C++ compile command inventory, actual target flags and ThinLTO/PGO-use evidence. Archive command manifests and build logs. Both arms use identical P40 VU1 objects, P22 EE DLL, P36 host PGO counts and deterministic batch32. No retraining. Three rotated A/A/B blocks and unchanged exact architecture/raw trace/framebuffer/transport and noise gates. P22 builder already supplies -march from original EE native target manifest; record retained local P22 receipt's target and use flags if available, require its DLL digest matches; local receipt is not independently authenticated by this capture. Do not assume EE generic or alter it yet. Host-specific build only; no defaults or production overwrite. P41 CI and Windows execution pending.


## P41 — exact native host C++ candidate, mixed performance

Archive SHA-256 fcbb5fea69e2cd3c1e3eaf933f00f61406bb19fd521fb533f130588a5b38e1ae; 48 entries CRC clean, independently verified actual nine report hashes, exact P22 framebuffer bytes and all 169591 raw dispatch lines. Raw reports differ only in three worker timing and three reconciled transport counters. All 55730 jobs and 382637 guest launches preserved. CI 8/8 passed at 0b000d5847fc28180f953cafdab036589a025c87. Actual archived command inventories show 54 runtime C++ compile commands, 0/54 generic and 54/54 native containing -march=native; 29 unchanged C objects reported. Configuration difference only CMAKE_CXX_FLAGS=-march=native. P41 native feature list matches P40 exactly. Mean generic/native wall 33.031333/32.947667s, late Hz 30.120237/30.952635, final Hz 29.928081/31.138733, worker execution 10.441792/9.952846s, controller wait 10.656994/10.164449s, queue .094351/.092364s. Mean within-block wall speedup +0.2675%, late +2.7870%, final +4.0704%; 7/9 gates, all six gameplay-window gates pass. Group1 wall +0.1915% below 1.8988% A/A spread; group2 wall -1.8539% vs 1.5797% spread. Keep P40 accepted baseline; native host not promoted. P22 local receipt reports existing -march=znver2, -O2 and -fprofile-use, so no redundant EE architecture experiment. The original EE receipt is not included in archive; the P41 receipt records it after matching DLL hash. Control/candidate executable SHA receipts c3c386cb62e3b20307c5286421ff16ee24cef72bc636a1835682226d74bcd7fe / 1083d063e9fd27a4c338835d082831733d57b813b24dd896970ebec6e5f7148f; actual binary/object bytes absent.

## P42 — single independent native host repeat

Use --host-target-repeat-prior P41_ARCHIVE in addition to earlier archives. Authenticate actual nine P41 execution records, target/config and performance receipts offline; verify both saved P41 runner SHA and dependencies, retained P40 inventory and P36 profile before and after all runs. No rebuild, retraining, source/IR change or production overwrite. Reverse P41 blocks: A2/B/A, A/A2/B, B/A/A2; both arms batch32 and same P40 VU1/P22 EE/P36 PGO inputs. Exact architectural/trace/image/transport gates, unchanged full A/A spread threshold; retain both failed P41 wall gates. Evaluate both studies together; no repeated testing until a pass. Return to native arithmetic or current pipeline attribution after this repeat. P42 CI and Windows execution pending.


## P42 — exact native-host repeat, insufficient repeatability

Archive SHA-256 bd6ba3093990d5abb87bb0ad9b7d34e02e120a1cd72cfccce2d31ff607a41e6d; 40 entries CRC clean; independently compared all nine actual report hashes, exact framebuffer bytes and 169591 dispatch lines against P22 reference. All raw report differences confined to three worker timing and three reconciled transport counters, worker receipt agrees with each report. CI 8/8 passed at dded6fe291636a37a754ee144842bad136515b5c. Generic/native wall 33.281167/32.546667s, late 29.735376/30.481304 Hz, final 29.695194/30.291506 Hz, worker execution 10.536232/9.928539s, controller wait 10.776681/10.151097s, queue .114073/.100593s. Within-block gains +2.2504% wall speedup, +2.5333% late, +2.0322% final. Three of nine gates pass (group2 wall, group3 late/final); all nine gains positive. Combined P41/P42 descriptive evidence 17/18 positive gains, 10/18 gates passed; mean block gains approximately +1.26% wall, +2.66% late, +3.05% final. Retain native host as an exact workload-specific optional configuration, not accepted performance baseline. P40 generic host/native VU1 baseline 30.801797 Hz remains accepted. No further repeat. EE P22 receipt again records znver2.

## P43 — AVX2 exact exponent alignment shift lowering

Use --alignment-shift-prior P42_ARCHIVE with earlier archives; authenticate actual P42 reports/images/traces and mixed performance receipt offline. Reuse retained P40 native-target-inventory and P36 merged host PGO profile, with generic host C++ configuration. The authenticated program52 vu_add4 helper clamps both unsigned exponent differences da/db to 25 before lshr. Guarded ma/mb magnitudes are strictly below 2^25, so counts 0..24 are identical, counts 25..31 discard every possible set bit, and AVX2 PSRLVD explicitly returns zero for counts >=32. Replace only the two clamp-plus-shift sequences with llvm.x86.avx2.psrlv.d calls on original differences; do not use a plain oversized LLVM lshr (poison). Preserve original CLZ (P39 rejected), all other helper instructions, flags, Booth correction and guest timing. Target-specific isolated experiment, not portable IR default. Verify program/helper SHA and exact anchor, match native Zen 2 features to P40, compare candidate against exact original full add/sub helper result bits and overflow/underflow at O0/O3. Local Linux Clang17 -march=znver2 probe passed 12582912 lane comparisons per opt (25165824 total) covering all 65536 exponent pairs, eight edge patterns with mixed signs, and 1048576 randomized vectors, both add/sub; actual probe assembly contains vpsrlvd. Windows probe must repeat before game runs. Compile only changed program52 IR/object, verify all other P40 files unchanged, capture candidate assembly and logs. Matched generic-host PGO/ThinLTO control/candidate builds with unchanged host objects after relink, same P22 EE DLL, batch32 and all exact gates. Three rotated A/A/B blocks, unchanged noise screening. No host retraining or production overwrite. P43 CI and Windows execution pending.

### P43 result — rejected for performance

Archive SHA-256 2ea45edc932f42275e8550e4598df925a4a912b881f5b17a1804a0e3bde240dd, 58/58 CRC-clean. Independently verified nine actual report hashes, exact P22 framebuffer bytes and 169591 raw dispatch lines, with only the three reconciled worker transport and three host timing counters differing. Both Windows O0/O3 probe logs report 12582912 exact add/sub lanes. Actual candidate IR and P36 profile hashes match; candidate assembly contains 164 vpsrlvd instructions. Inventory receipts report two changed files, 112 unchanged files and 92 unchanged host objects; actual object/executable bytes absent. Mean control/candidate wall 32.568/33.062s, late 30.790/30.255 Hz, final 30.680/30.178 Hz, worker 9.963/10.484s, wait 10.171/10.689s. Matched gains -1.4736% wall, -1.7403% late, -1.6389% final; zero of nine gates passed, all negative. Keep P40 original IR and native objects; no repeat or program49 extension. P43 CI 8/8 passed at dda96164c285aeb881fc5f6d3e4c9cafee957935.

## P44 — native Zen 2 hot-program attribution and actual object capture

Use tools_r5900/replay_vu1_native_hot_capture.py with --p40 and --p43 plus original ELF/disc/recording/P22 DLL and fresh --out. Authenticate P43 archive and nine actual executions against its pinned reference, compare retained P40 inventory with both accepted P40 and P43 control receipts, refuse candidate runner or changed dependencies. Reuse saved P43 generic-host PGO control executable (linked against unchanged P40 inventory), original P22 EE DLL, original PAD fixture, deterministic observation and batch32. One worker-only profile run with 35M/39.5M checkpoints; exact normalized architecture, raw trace, framebuffer and reconciled transport required. Rank full and late compiled-exclusive costs using existing P38 validator. Capture the union of top five IR sources and registration/manifest receipts, plus actual retained COFF object bytes, object hashes/sizes and llvm-objdump disassembly. Verify compiler Zen 2 feature evidence matches P40 and recheck inputs after execution. No rebuilding, retraining, cache recovery, arithmetic change or performance promotion. Diagnostic timing only; use actual native instructions and updated costs to choose P45.

### P44 result — exact native attribution

Archive SHA-256 e1fb27985c851bf19b05021235ef17be0ab0a58f58fe113d0ad7c37a36dd5d46, 20/20 CRC-clean, nested IR CRC-clean. Actual P22 reference bytes equal P43; actual report hash, framebuffer and 169591 dispatch trace lines exact after approved profile/transport reconciliation. All five captured actual COFF object hashes, IR hashes and disassembly hashes verified. Worker 10.159301s, compiled exclusive 9.8107026s (96.57%); controller wait 10.3868648s. Native pairs 446587399, worker jobs 55730, exact. Program52 5.6802972s (57.90%, 27.716 ns/pair), program49 1.5918678s (16.23%), program28 .8652671s, program44 .807483s, program46 .5709707s. Top five 96.99% full, 96.76% late. 29.974847Hz diagnostic only; retain P40 30.801797Hz unprofiled baseline.

## P45 — exact Booth signed-digit row lowering

Program52 actual native correction helper has ten XMM saves, packed compare/select and variable left shifts. Local Windows-target Clang17 -O3 -march=znver2 comparison: fastcc 239 instructions (unchanged), regcall 236, signed-digit row 171 vs 239 (-28.45%), compiler spill/reload annotations 20 vs 28. Static code-generation evidence only. For bounded code 0..7, d=b0+b1-2*b2; position=1<<shift, correction=position if d<0 else 0, row=base*d-correction modulo 2^32. Preserves the negative one's-complement row and separate correction, exact CSA and truncation. Authenticate program52 and row helper SHA, 16 bounded call sites; change only row helper, not the correction tree, flags, CLZ or alignment. Local actual extracted original/candidate row, forced delta and full multiply results/overflow/underflow passed at O0/O3 using Clang17 Linux znver2: 4195072 row + 4194304 delta + 4194304 mul lanes per opt, 25167360 total. Windows differential must repeat. New standalone replay_vu1_booth_signed_digit.py uses pinned P36/P40/P43/P44 archives, checks actual P44 profile/reference/object/IR evidence, retained P40 inventory, builds isolated matched generic-host PGO/ThinLTO control and candidate using P36 profile. Only program52 IR/object changed, actual candidate object and disassembly archived; unchanged host objects after relink, no retraining or cache recovery. Nine rotated A/A/B runs with exact report/trace/image/transport, unchanged full A/A noise gates. No production defaults or submodule changes. Local Windows execution and CI pending.

### P45 result — rejected

Archive SHA-256 511c686b24c5aaf1156e77f117933f71c8c762eddde86216d16d212a4f726008, 60/60 CRC-clean. Independently verified all nine actual reports, exact framebuffer bytes, 169591 raw trace lines and six approved host timing/transport differences against included P22; both Windows O0/O3 probe logs exact. Candidate IR and actual COFF hash authenticated, P36 profile matches. Object 137258 -> 136236 bytes; actual LLVM22 Windows correction helper disassembly 227 -> 172 instruction lines including trailing padding. Mean control/candidate wall 32.250/32.990s, late 30.978/30.184Hz, final 30.857/29.854Hz, worker 9.958/10.093s, wait 10.145/10.281s. Matched gains -2.2402% wall, -2.5654% late, -3.2550% final; all nine negative, zero gates pass. Keep original P40, no repeat/extension. P45 CI 8/8 at e73df3e5d341f56200b2572d7a3e43f641df0443.

## P46 — isolate actual native helper costs before more gameplay experiments

P43/P45 demonstrated static instruction count does not predict throughput. New diagnostic-only replay_vu1_helper_benchmark.py authenticates P44/P45 archive hashes, exact prior P45 execution records and candidate/native objects. Extract original program52 row/CSA/correction/full multiply helpers; benchmark original, rejected signed digit (negative control), new exact 16-bit correction and Boolean Booth row decode. Narrowing is valid because only bit15 of low correction is observable; code extraction uses mb bits 0..15, all downstream arithmetic/Boolean operations preserve low 16 bits, and the returned delta is zero-extended. Boolean row computes single=(b0 xor b1), double=!single && (b1 xor b2), negative=active && b2; uses masks/shifts rather than packed multiplies. Actual extracted Linux Clang17 O0/O3 differential probes for both new alternatives passed 4195072 row + 4194304 delta + 4194304 mul comparisons per opt; narrow row probe itself uses unchanged original row, while forced delta/full mul exercise narrowed row. Local Windows-target Clang17 static helper instruction count original 239, narrow 267, Boolean 274; not a performance recommendation. Windows LLVM22.1.8 Zen2 repeats differential checks, builds only isolated helper objects and records actual assembly/objects. QPC timings for forced correction, random full mul and boundary-biased full mul; 4 cyclically rotated blocks per mode, 2097152 calls per arm, per-corpus exact outputs and checksums. Synthetic corpora and wrapper overhead are not actual game distribution; use diagnostic screening only, no production promotion or gameplay claim. No host/EE/VU1 production rebuild, PGO, cache recovery or submodule changes. Next full gameplay comparison only if evidence supports a candidate.

### P46 result — no candidate promoted

Archive SHA-256 80c768d5dda343d3377c79f376db3cec1392b8eeed9a1a20e374b0c67a1b660e, 41/41 CRC-clean. Independently checked 48 actual CSV rows against the receipt, all four COFF object hashes and six Windows O0/O3 probe logs. 75,502,080 lane comparisons and 100,663,296 timed calls. Mean original/signed/narrow/Boolean ns/call: forced correction 19.942/18.325/29.066/24.741; random multiply 11.630/11.537/11.722/11.664; boundary-biased 30.182/28.034/37.806/35.012. Within-block time changes signed -8.11%/-0.78%/-7.11%, narrow +45.68%/+0.81%/+25.26%, Boolean +24.06%/+0.31%/+16.00%. Actual object sizes 5444/4532/6243/5710 bytes. Signed faster in synthetic helper isolation yet P45 gameplay rejected, so benchmark is not a reliable gameplay predictor. Reject narrow and Boolean for progression; retain original P40.

## P47 — fresh runner-side attribution on the accepted native baseline

Use tools_r5900/replay_native_ee_attribution.py with P40/P43/P46 archives, unchanged replay ELF/card/recording/P22 DLL and saved P43 control runner. Authenticate P46 actual CSV, objects and probe logs; authenticate nine P43 executions, P40 inventory and control/dependency identity. Two separate diagnostic 40M-dispatch runs with deterministic batch32: runtime scope profiling alone and runtime scope profiling plus native-PC window 35000001..39500000 (entry ordinals). Reuse existing strict runtime interval accounting, exact P22 report/raw trace/image and reconciled worker transport checks. Any worker profile counter excluded only after checking full coverage against actual native pairs. Rank exclusive runner-thread scopes, retain complete late intervals, rank PC native-boundary minus nested time and call counts with CSV hash. Native boundary time includes host boundary overhead; PC counts are not CFG frequencies or pure CPU time. Runtime scopes may include waits, so do not add them to worker wall times or use these diagnostic runs as throughput gates. No codegen or runtime changes, no host build or cache recovery, no PGO retraining. Use evidence to select next EE optimisation rather than continuing Booth rewrites. CI and Windows replay pending.

### P47 partial result and validator repair

Archive SHA-256 62cb1519e05be71937c74a60e4073f3f5a6cac2d89d3747440b0cf2d519c8183, 8/8 CRC-clean. First replay returned expected code 4 at 40M dispatches, 2509 fields, exact report hash, framebuffer bytes and 169591 raw dispatch lines. Raw report differences limited to runtime_profile and the three approved host timings and three reconciled worker transport counters; program profiles exactly equal P22 (all diagnostic counters zero). Independently checked all 19 interval endpoints, scope counters and terminal totals. Profile wall 36.2923898s, covered 28.1621083s, uninstrumented 8.1302815s; wait 10.1476694s, EE native boundary 6.144s, IOP service 4.844s. Complete late intervals 35755569..40000000: wall 4.0604892s, wait 1.556504s (38.33%), native boundary .6910121s (17.02%), IOP service .2639453s (6.50%). Diagnostic only. Driver refused before PC run because shared extract_profile demanded VU1 program attempts despite explicit worker profiling off. Repair adds keyword-only require_vu1_profile=False for P47, preserving default behaviour for earlier callers and rejecting nonzero or malformed worker/program diagnostic counters in runner-only mode. No change to architectural gates or timing exclusions. Both runs use fresh --out gameplay-throughput-p47-repair; no rebuild. P46 final workflow status 7 success, Build and test cancelled; P47 repair CI pending. Hold merge/rebase until P47 completion and final audit.

### P47 repaired result — close the optimisation cycle

Archive SHA-256 2ff383e349ca84d31c1dd561feb6302803a2803b6ebb3a9aa579a9c61461fae1, 13/13 CRC-clean. Both replays return code 4, 40M dispatches, 2509 fields, 446587399 native pairs, 382637 VIF1 launches, 55730 submissions/collections, 326907 extra launches, 43843 batched jobs. Independently authenticated both actual report hashes, exact framebuffer bytes, 169591 raw trace lines each, P43 reference bytes, P40 control inventory and input receipts. Only runtime_profile and three approved worker timing/three reconciled transport counters differ. All 36 actual profile intervals reconcile to terminal counters; actual CSV SHA and both ranked top-50 lists recomputed exactly (2565 PCs, 4500115 calls, 710377300 ns exclusive). Runner-only: profile wall 36.0658273s, covered 27.8716249s, uninstrumented 8.1942024s; wait 10.1563374s, EE native boundary 6.0359964s, IOP 4.8193026s, device 1.2133552s, dispatch diagnostics 1.0189147s, WebGPU submit .9097748s. Complete late intervals 35964205..40000000: wait 38.735%, native boundary 16.700%, IOP 6.567%, WebGPU submit 1.462%. PC-profile complete late intervals 36157991..40000000: wait 38.175%, native boundary 16.553%, IOP 6.498%, WebGPU submit 1.433%. Top PCs by exclusive time: 00108220 52.5948ms/51934 calls, 001068e0 30.5134ms/93590, 00106a20 24.3158ms/51476, 00106950 12.9226ms/21254, 001a9a40 12.4945ms/49888. Scope times include wait and instrumentation overhead; neither diagnostic throughput is a performance gate.

### Consolidation

Keep P40 as the accepted matched workload baseline (30.801797 Hz late, 30.541582 Hz final, +11.8623% late over generic VU1; 59.94 Hz target not achieved). Preserve P22 EE PGO, P36/P37 matched host PGO/ThinLTO and deterministic observation/batch32 experiment tooling, original packed correction and P40 CPU-specific VU1 inventory. P41/P42 native host targeting mixed gates remains optional, P39 CLZ/P43 alignment/P45 signed digit rejected, P46 narrow/Boolean not promoted, P47 diagnostic only. No promotion to production defaults, no generated game files or training artifacts committed. Generic/portable fallback remains. Workload-specific baseline requires separately retained local artifacts and replay configuration; it is not the default launcher configuration.

R5900 PR #7 squash merged at 44eeb851100d987bcabbc1104440b863a2155814; remote source tree f321885cb1069d4e7dc15b1d07e3140746053a89 is byte-identical in Git to tested head ec08080e13040aad5a8efc68024237551449e44c. Parent pin updated to the merged commit, R3000A unchanged at b9133c7cd7ab4685ccc1c3c8e6f9cf011b708a4c. Historical archived hashes and provenance unchanged; isolated build guards accept only the two authenticated commit IDs with the exact validated tree and clean tracked checkout, retaining actual SHA in newly emitted receipts. R3000A PR #1 is unrelated PS1 work, not part of this consolidation. No P48. Parent final CI required before squash merge, then rebase PR #189 without promoting the opt-in C backend.
