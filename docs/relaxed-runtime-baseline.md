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
