# PS2 patch support

## Current native launcher usage

The [native launcher](native-raylib-launcher.md) uses the C++23 catalogue and
authenticated patch supervisor. Select a CRC-matched PNACH, refresh the
catalogue, select compatible groups, and choose Hybrid JIT, Sparse AOT or
Authenticated mode. Hybrid JIT supports certified executable/mixed groups;
Sparse AOT requires executable-only selection; Authenticated supports RAM-only
or eligible verified full pairs. Boot executable patches require Hybrid JIT
or Sparse AOT. Retained optimized pairs remain standalone legacy-only.
Do not install the PCSX2-only consolidated fixture in the native sparse
patch directory. The original ELF and canonical unpatched IR are preserved.
The [retail qualification record](native-retail-qualification.md) distinguishes
successful progressive Hybrid JIT execution from live-control acknowledgements
whose visual camera effect is unqualified and deferred.

The P-series sections below retain the original research chronology,
including older fixture variants, legacy Python commands and historical
pending gates. They are not instructions to use the legacy backend from
the native launcher.

## Initial fixture and inspection

The maintained DE2DF62D PNACH fixture contains three mutually exclusive widescreen groups: 16:9 (37 timing-1 writes), experimental 21:9 (41), and experimental 32:9 (37), plus independent Native progressive 480p (9 timing-0 writes). Select at most one widescreen group. Widescreen combines the original camera, sprite and text corrections, fullscreen fade geometry (x=-86, width=684 before the sprite squeeze), and two movie destination rectangle writes at 0x00114018 and 0x00114028. The latter inset the 512-wide movie by 64 pixels on both sides without changing vertical geometry or texture coordinates; the maintainer confirmed the opening movie displays with black pillarboxes. All existing camera, UI, overlay and progressive write values are unchanged. The former No Interlacing group is superseded by progressive mode and remains absent. Historical P6 results below refer to older patch files. The fixture is not automatically installed or enabled. Only this retail revision is the initial regression target.

P1 is read-only. It discovers CRC-named PNACH files from runtime/patches, lists named groups and metadata and decodes selected EE extended type-2 writes. The timing field (0, 1 or 2) is retained, not executed. Unsupported directives, CPU targets, extended codes, unaligned/out-of-range writes and conflicting selected writes are refused. The original ELF and generated cache are never modified.

Windows CMD, from the repository root:

```bat
if not exist runtime\patches mkdir runtime\patches
copy /-Y tests_r5900\fixtures\patches\DE2DF62D.pnach runtime\patches\DE2DF62D.pnach
py -3.12 tools_r5900\inspect_ps2_patches.py PS2_GAME\SLUS_214.42
py -3.12 tools_r5900\inspect_ps2_patches.py PS2_GAME\SLUS_214.42 --group "Widescreen 16:9"
py -3.12 -W error tests_r5900\tools\test_ps2_patches.py
```

Without an explicit group selection no writes are selected. The JSON inspection includes the original ELF CRC and SHA-256, the patch SHA-256, group metadata, and decoded write addresses, values, source lines and timing. The applied flag is always false.

P2 implements static ELF-backed inspection and explicit offline projection. P3 will address patch-aware cache identity and discovery, P4/P5 injected routines and control flow, P6 continuous application and P7 presentation selection. The normal launcher remains unchanged until these mechanisms can safely handle compiled instructions. PNACH source comments are preserved but encoded words are authoritative.

## P2: offline projection

Inspect mappings without writing anything:

```bat
py -3.12 tools_r5900\project_ps2_patches.py PS2_GAME\SLUS_214.42 --group "Widescreen 16:9"
```

Create an isolated offline copy in a fresh directory:

```bat
py -3.12 tools_r5900\project_ps2_patches.py PS2_GAME\SLUS_214.42 --group "Widescreen 16:9" --static-projection --out runtime\SLUS_214.42_DE2DF62D\experiments\patch-p2-widescreen
```

Each row identifies file-backed mapping status, original and replacement words, ELF file offset, executable flag and original timing. Non-file-backed, unmapped, ambiguous and aliased writes or ELF-header modifications are refused. The output includes patched.elf and projection.json; it is not a launchable production cache. No original files are replaced. Do not upload or commit patched.elf (retail content). Return projection.json only.

The explicit static projection changes initial bytes, not continuous VSync scheduling. It is an inspection artifact, not an assertion of PNACH runtime equivalence. Do not boot the projected ELF or put it in the normal generated cache until P3 validates integration and P6 addresses timing.

## P3a: isolated IR discovery comparison

Run the regression tests and compare the existing P2 projection against the unchanged original ELF:

```bat
py -3.12 -W error tests_r5900\tools\test_ps2_patch_ir.py
py -3.12 tools_r5900\compare_ps2_patch_ir.py PS2_GAME\SLUS_214.42 --projection runtime\SLUS_214.42_DE2DF62D\experiments\patch-p2-widescreen --build-dir build
```

The tool reconstructs the entire projected image from the original ELF and current CRC-matched PNACH, verifies the receipt and every output byte, and uses the same existing ee_recomp binary for full discovery in both arms. It creates a fresh directory under generated/patches/<original-game-key>/<24-hex-key>, keyed by full projection provenance, recompiler SHA-256 and lowering source fingerprints. No production cache or prior generation is reused or overwritten. Existing output is refused. The comparison report distinguishes unchanged, changed, added and removed IR modules, and reports block-PC ownership and uncovered patch writes. Raw IR differences alone are not proof of semantic differences. Discovery is not complete dynamic reachability, and no native object emission or execution is performed. Return comparison.json and, if discovery fails, the corresponding discovery.log only; do not upload retail ELF or generated IR.

### P3a instruction evidence

The recompiler's block_pcs inventory contains block entry addresses only. It must not be interpreted as complete instruction coverage. audit_ps2_patch_ir.py scans the retained IR for the emitter's instruction comments, recomputes the inventory delta, verifies metadata hashes and projection provenance, and writes a separate instruction-audit.json. Positive comment matches identify modules containing the instruction; missing comments do not prove missing code (control-flow lowering can omit them). The original comparison receipt is preserved. No rediscovery or native emission is needed for this audit.

P3b must validate native object manifests against exact source IR, compiler and target identity before reuse; the initial comparison's equality counts alone are not sufficient.

## P3b: isolated native object reuse pilot

build_ps2_patch_objects.py defaults to read-only eligibility inspection. It checks the original production cache receipt, exact recompiler/lowering/emitter identities, native target and object manifest, candidate IR hashes and individual reusable object bytes. A compatible existing production cache is required; do not overwrite or rebuild the original cache to satisfy this experiment. Explicit --emit copies verified objects (no hardlinks) into a fresh native-o<opt>/objects directory in the isolated comparison, rebases their manifest paths, and runs the normal incremental verifier. The default 64-miss limit prevents an unexpected whole-game build. The final manifest and input receipts are rechecked; no library linking, launch, or canonical cache publication is permitted yet. Return native-comparison.json or the read-only report and emission.log if needed. The remaining missing instruction comment must still be investigated independently of object eligibility.

### Gameplay-expanded baseline

Cold discovery excludes live-appended gameplay functions. The read-only audit_ps2_patch_gameplay.py authenticates the current production IR against its translation receipt, scans patch-address comments and reports missing module entries, dispatch entries and production block PCs separately. The cold native pilot refuses emission if production dispatch coverage is absent. Re-lifting missing entries against the projected ELF and native integration remain follow-up work; do not discard or regenerate the original gameplay inventory.

### Gameplay-seeded IR generation

seed_ps2_patch_gameplay.py retains the cold projected inventory in a new content-keyed generation and re-lifts missing production dispatch entries in ordered batches (128 maximum), retrying skipped entries individually. It does not import original gameplay IR or modify the production cache. The report records the exact candidate IR hashes, remaining production block/entry coverage, instruction comment evidence and delta relative to production. Complete means preserved dispatch coverage, not runtime equivalence or exhaustive instruction coverage. Cold retained comparison hashes were not independently authenticated when first emitted; the delta is rechecked. Native emission from the seeded generation remains a follow-up. Do not run the cold object pilot when coverage is missing.


## P3c: isolated native cache publication

After a complete matched native generation from refresh_ps2_patch_ir.py, run publish_ps2_patch_cache.py with the original ELF, --patch-dir, --projection, --generation, --ee-recomp, --coverage-metadata and --coverage-receipt. Partial native samples are refused. The publisher re-authenticates original/projected ELF bytes and exact selected PNACH, lowering and tool fingerprints, coverage reference, both full IR inventories, native object manifests and every object hash. It rechecks exact ownership and dispatch coverage before linking.

The native linker builds a library in same-filesystem temporary staging under generated/patches/<game>/; publication.json binds the full matched-generation receipt, projection, metadata digest, target, host linker/toolchain and runtime source fingerprints. After checking linked file hashes and revalidating the inputs, a directory rename publishes the immutable offline bundle at published-<24-hex-key>. Failed linking or validation exposes no complete bundle. Repeated publication of the same valid generation does not relink; incompatible/tampered publications are refused rather than repaired in place. Existing generated IR and objects remain in the matched generation. The publication retains its authenticated source metadata as an audit snapshot, not a relocated IR inventory.

Use --select <published-directory> with the original ELF and patch directory to re-authenticate the selected offline bundle and report its projected ELF and library. This does not execute the game or change normal launcher defaults, and reports runtime_launch_allowed=false. Static projection is not equivalent to continuous PNACH writes; launch integration must wait for a safe runtime contract. Persistent reuse of an unpatched control across independent patch selections remains follow-up work.


### Persistent unpatched control reuse

Pass --reuse-control <previous-matched-directory> with --native (without --sample-unchanged) to refresh_ps2_patch_ir.py for a different selection. The source must be a completed full matched generation in the same game's isolated patch root. Its original ELF, recompiler, lowering sources, coverage reference, discovery policy, native target and emitter/tooling must agree; the explicitly reviewed pre-reuse comparison tool hash is accepted only as a control source. The current run still reconstructs both IR inventories and requires exact equality between the fresh original IR and the retained original IR. The prior receipt and all original objects are revalidated before and after reuse. Copies are independent, not hardlinks; manifest input paths are rebased. Report control_reused, control_emitted and control_validation_and_copy separately from candidate emission. Incompatible or incomplete source generations fail closed; they do not silently trigger a full control rebuild.

This does not change the publisher's exact current-tooling check for new publications. Existing published bundles are retained and can still be selected using the unchanged publisher; an old matched generation requiring re-publication must use its original tool revision or a new matched comparison. Do not discard the previous native control.

Retail Linux sprite-only comparison reused all 15,987 control objects and 15,986 candidate objects, emitting only sub_0x19b1f0. The combined widescreen/sprite/text comparison recovered all changed instructions and preserved dispatch coverage but deliberately refused two removed standalone text functions whose ownership moved into injected wrappers; the ownership transfer needs a separate conservative gate before native emission. No guest execution is claimed.


### Text wrapper ownership transfers

The matched delta now permits a narrow, explicitly evidenced removal of a standalone module when its complete instruction set and dispatch blocks are retained inside exactly one added wrapper. The original callee must not contain any changed patch words; the wrapper's additional instructions must form a contiguous zero-filled original code cave, with only non-trapping integer shifts/additions that do not write RA, followed by a direct J to the old entry and an unchanged NOP delay slot. At least one original JAL must be redirected to the wrapper by a patch word in a retained caller. The new dispatch blocks must equal the original blocks plus the wrapper entry. No missing coverage or unrelated changes are excused; the publication stage independently recomputes the same delta. The receipt records the transfer, call sites, tail address and retained counts. This is a static ownership check, not a proof of arbitrary guest code equivalence or continuous patch timing.

### Quiet experimental gameplay runs

The R5900 runner's recurring successful IOP interrupt acknowledgements/returns and SPU2 DMA start/completion messages are disabled by default. Set `PS2_TRACE_IOP_IRQ=1` and/or `PS2_TRACE_SPU2_DMA=1` before starting the runner to restore the original diagnostics. Explicit `0` also disables them. The environment is sampled once per diagnostic family, not on every event. Deferred DMA, faults and other diagnostics remain unchanged. This is host logging only; no guest timing or scheduling changes. Rebuild `ee_game_runner` after updating the submodule; the existing isolated patched ELF/DLL pairs do not require regeneration for this runner-only change.


## P6a: prepare an offline native pair for timing-1 executable patches

`prepare_ps2_patch_runtime.py <original-elf> --patch-dir <dir> --publication <published-directory> --generation <matched-directory> --ee-recomp <path> --coverage-metadata <path> --coverage-receipt <path>` validates the complete matched generation and matching static publication, links the original native library from the already authenticated control objects, copies the original and projected ELF, and copies the patched native library and metadata. It writes a bounded, explicit plan of aligned executable 32-bit old/new words with timing 1. Input receipts and actual copied/linked bytes are rechecked before atomic directory rename to `runtime-pair-<key>`. `--select <pair-directory>` revalidates without relinking. This is preparation only; the runtime still has no safe VSync dispatch switch and `runtime_launch_allowed` remains false. Existing static publications and the canonical game cache are not overwritten.

## Expanded PNACH inspection

The read-only parser accepts extended write types 0/1/2 (8/16/32 bits) and direct byte/short/word writes within 32 MiB EE RAM. The explicit 0x20000000 RAM alias is normalized to a physical RAM offset, matching the HLE runner's RAM mirror mode. The parser validates value widths, checks overlap at byte granularity across selected groups, and allows commented-out/empty groups to be listed but not selected. Unaligned writes can be inspected; the existing offline word projector still refuses anything other than aligned 32-bit writes. Conditional, pointer, arithmetic and other extended codes remain unsupported. No runtime writes are implemented by parsing.

The expanded retail PNACH has 14 named groups (10 with active writes, 4 commented out), 93 active writes (65 additional). The three original widescreen/UI groups produce byte-identical projected ELF output to the prior file. New categories: one unaligned 32-bit code write crossing two owned instruction words (no interlacing), one direct word RAM alias outside the ELF (character select scale), 61 BSS writes (unlock, 30 EXP bytes, 30 colour halfwords), one owned instruction write (force wishes), one file-backed word not present in the current owned instruction inventory (transformation duration). Absence of ownership is not a guarantee of non-executable data. The latter categories require separate runtime/data classification and executable-span normalization; do not feed them to an unrestricted static projector or silently treat them as executable. The exact whole-file patch digest changes when the PNACH changes, so retain the old file separately if validating an old publication against its original receipt.


## P6b: typed executable normalization and byte-span audit

The default static projection remains the aligned-word v1 format. For explicitly selected file-backed executable patches, pass `--normalize-executable` to the projection command. The v2 receipt records the original typed writes and the aligned instruction words with their exact per-byte masks and originating lines. It rejects byte overlaps, mixed timing within a word, protected or aliased file offsets, non-executable memory and incomplete word mappings. The matched comparison and publisher independently rederive the projection. Control provenance now includes the projector, ELF projection helper and PNACH parser, with an explicitly reviewed compatibility path for old unpatched controls; fresh original IR must still match byte-for-byte. Existing v1 static publications remain selectable with their original PNACH and compatible linker/source identities; old matched generations require their original tooling for republishing.

The timing-1 native pair preparer retains the old three-column v1 plan and emits a four-column v2 plan (physical address, original word, projected word, byte mask) for normalized projections. Masks may contain only full-byte lanes; bytes outside the mask must be unchanged. A future runtime consumer must not overwrite neighboring bytes or run compiled code when the complete resulting instruction is incompatible. Both plan formats are preparation only; runtime_launch_allowed remains false.

Run `audit_ps2_patch_spans.py <original-elf> --patch-dir <dir> --generation <matched-directory>` to classify all active writes against the verified original exact instruction ownership and ELF load ranges; optional repeated --group limits the selection. The audit verifies the complete original IR inventory and receipt and emits evidence, not a launchable data plan. Unowned BSS, non-executable file-backed and unmapped physical RAM spans are data candidates, not proof of safety against dynamically generated code. Unowned executable file-backed spans remain review-only (including injected code caves). Do not enable continuous runtime writes from this audit alone.

Retail No Interlacing spans 0x00104C68 (AC623154 -> AC603154, mask FFFF0000) and 0x00104C6C (unchanged 0C05C4B4, mask 0000FFFF). Combined with Force Wishes, the full native comparison reused all 15,987 unpatched objects and 15,985 candidate objects; exactly two modules changed, no lost coverage. The masked executable pair was linked and published offline. Of all 93 active raw writes in the expanded file, 9 are originally owned executable spans, 22 unowned executable file-backed review spans (21 known injection writes plus Super Saiyan Time), 61 BSS candidates, and 1 unmapped RAM candidate. No runtime execution yet.


## P6c: explicit executable VSync runtime pilot

The runner accepts `--patch-vsync-plan=FILE --patch-vsync-library=FILE` in addition to the **original** ELF and **original** native library. Supply only an independently authenticated runtime pair. Both libraries are loaded before guest execution; the plan's original executable words must agree with the original file-backed ELF and loaded RAM. The first delivered guest VBlank-start edge validates the entire byte transaction, applies only the selected bytes, and swaps the preloaded native module while clearing native target, successor and ALU identity caches. The original module stays loaded until process exit. Subsequent delivered start edges repeat the selected writes; an unexpected unselected neighbor byte refuses the entire transaction. Before each native host dispatch, the pilot checks that the selected full instruction words match the currently active native library. This is a guarded immutable-code pilot, not general dynamic/self-modifying-code invalidation (writes/execution within one native slice are not independently guarded).

The runner requires HLE compatibility clock, original entry point, no hot expansion, and `PS2_IDLE_SKIP=0` with horizon profiling disabled. Direct dispatch and successor links are supported and tested on the synthetic fixture. Use absolute paths to both libraries. The ordinary launcher and publication tools remain guarded; no automatic runtime launch or live group changes are enabled. Typed runtime data candidates and general continuous PNACH semantics remain separate work.

Parent CTest tests `ee_patch_vsync` and `ee_patch_vsync_native` exercise bounded plan parsing, transaction refusal/atomicity, neighbor preservation, repeated field application and a real synthetic MIPS ELF/native pair. The synthetic program calls the same function before and after guest VSync: unpatched result 2, statically patched result 4, timing-1 native switch result 3; both fields delivered, one switch. No proprietary retail assets in tests. Windows retail validation remains necessary.

## P6d — RAM-only timing-1 pilot

Use `audit_ps2_patch_spans.py <original-elf> --patch-dir <dir> --generation <matched-directory> --group <explicit-group> --data-plan <fresh-file>` to generate a bounded `ps2-data-vsync-v1` plan from authenticated original ownership evidence. All selected writes must be timing 1, byte/halfword/word, nonoverlapping, and classified BSS or unmapped RAM with no instruction owner. All file-backed bytes (including non-executable file bytes), mixed spans and unowned executable words are refused. The audit prints the plan digest and remains offline; no automatic launch is enabled.

Pass `--patch-data-vsync-plan=FILE` to the original runner/ELF/library. The pilot performs no native relink or library switch; reapply little-endian byte lanes on delivered guest VBlank-start, preserving unselected bytes, and allow guest writes between fields. It requires the same HLE compatibility clock, original entry, disabled idle skip/horizon profiling and no hot expansion as P6c. Mixed executable/data plans are intentionally refused at this stage. Unowned BSS/unmapped RAM is not proof against dynamic code, and the runner independently rejects file-backed/partial ELF spans. Manual plans are not a substitute for an authenticated ownership audit. Automatic authentication/launch and reset semantics remain P6e work.

## P6e.1 — explicit authenticated RAM-only launch

`launch_ps2_data_patch.py` accepts the original ELF, verified runtime pair, the PNACH directory used to create that pair, its matched generation, a separate data PNACH directory, explicit groups, runner and disc folder. It authenticates the entire runtime pair with existing strict fingerprints, checks that the original library metadata and matched ownership inventory refer to the same generation and comparison receipt, independently rederives the data plan and prints its digest and launch identities. Default is inspection only; `--run` is an explicit pilot that creates a temporary plan and rechecks inputs immediately before invoking the original ELF/library. It does not recompile or link and does not change the ordinary launcher or the offline runtime_launch_allowed guard. Each run is a fresh process; no live selection, mixed patches or reset-in-process semantics. Caller supplies the trusted runner binary; its hash is recorded, not proof of build provenance. Toolchain identity remains strict, including environment. Use `--window` for retail presentation. Idle skip and horizon profiling are disabled; memory-card writes discarded. No claim of general dynamic-code safety.

## P6e.2 — combined executable and RAM-only timing-1 pilot

Use the same explicit launcher `launch_ps2_data_patch.py` with `--combined` and the authenticated executable runtime pair for the desired executable groups. The `--group` arguments still select data groups only. The launcher validates the pair and both ELF/metadata identities; data spans must classify as BSS/unmapped and unowned in both original and projected inventories, with no executable-word intersection. The receipt records executable groups, normalized word count, plan hash and candidate library/metadata hashes in addition to the data plan. Inspection remains the default, `--run` explicit. The runtime validates both plans before any field write, applies both at each delivered VBlank-start outside native code, and switches the native module exactly once after the first successful combined field. Existing startup restrictions and immutable-code guard remain. No general dynamic code support, live reset or P40 compatibility claim. No relinking or IR regeneration for an already authenticated pair. The normal launcher remains unchanged.

## P6e.3 — process lifecycle and initial P40 compatibility gate

The supported EE restart boundary for the authenticated pilot is a fresh runner process, not an in-process reset. Start each session with the original ELF and original native library. Both module handles are uniquely owned and retained until process exit; candidate exports are resolved before guest execution, so the first combined field does not perform loader lookups after writing RAM. Native targets, successor links and ALU identities are cleared at the executable transition. Fresh instances start inactive with zero field counts. Closing before the first VBlank does not activate either plan. Closing after activation does not write original instructions or old cheat data back to guest RAM; that RAM belongs to the exiting process. The IOP HLE reboot and its EE-side SIF handshake do not constitute an EE reset, and do not restart the patch session. No live selection or in-process EE reset is provided.

The synthetic native test additionally exercises clean unpatched restart after active combined execution, pre-field restart, recovery after a rejected combined plan, and direct dispatch plus successor links plus event-budget offset reuse on the patched fixture. These are regression gates, not a measured P40 retail performance claim. Idle skip and immutable-ELF horizon remain disabled. Existing authenticated publications are retained; do not bypass fingerprint checks if a runner/toolchain change requires a new publication.

## P6e.4a — bounded executable guard fast path

All plan words are aligned low physical EE RAM addresses. The parser records the maximum validated end address. Each existing pre-native-dispatch guard checks one contiguous RAM backing span and compares every selected full instruction word in little-endian order. This replaces repeated address mapping and checked reads, not the coherence check itself. No pointer survives the guard call; no dirty flag or write generation is trusted. Direct RAM/fastmem, DMA and alias writes remain observable on the next guarded boundary. Synthetic tests exercise unsorted addresses, missing backing bytes even for zero expected words, alias writes, and raw physical backing writes. No broader intra-dispatch coherence claim. Performance must be measured against a matched patched control; no retail speedup is claimed yet.

The retained P40 replay implementation in tools_r5900/replay_vif1_join_attribution.py authenticates 55 VU1 program objects compiled with -O3 -Wno-override-module -march=native and a matched host profile. Its explicit common environment disables horizon profiling and event-budget offset reuse; those switches are separate experimental axes, not assumptions about the P40 receipt. Exact P40 artifacts/configuration and current patched control must be reconciled before enabling further optimizations. Idle skip/horizon remain guarded.

## P6e.4b — patch-aware idle probes and ALU horizon diagnostics

The explicit pilot can opt in via `--experimental-idle-skip` and `--experimental-horizon`. Both remain off by default, even if inherited environment variables request them. Direct runner invocations may set the underlying existing environment flags. The receipt records the two opt-ins. Idle probes only admit original file-backed instruction words matching live RAM, reject aliases and any selected executable word, and recheck the whole loop shape before and after the native probe. The normal unpatched path is unchanged. At first executable activation, clear source horizon bounds, native ALU identity, idle shape/header caches and probe slots together with target/successor caches. ALU horizon source and certificate comparisons use original ELF words overlaid with the active plan's complete normalized projected words (including masked writes). Mismatched original identity refuses a word. The horizon remains observational, not an execution bypass. No dynamic code or live reset support is added. The original and projected libraries are still authenticated and retained. Native regression exercises the independent and combined opt-ins on the existing combined synthetic workload; positive idle-skip throughput and actual retail parity are separate gates.

## P7a — read-only GUI patch catalogue

The Patches (preview) tab uses the extracted disc's BOOT2 ELF and a user-selected PNACH directory (default runtime/patches). It lists named groups with author, description, aspect metadata, active write count and conservative mapping classification (executable, RAM, mixed, empty or review). No native ownership is asserted by the catalogue. Strict parser errors refuse the file; empty/comment-only named groups remain visible and cannot be selected for a saved preview. Selections are explicit, checked for overlapping writes, and stored separately against the full ELF and PNACH SHA-256 hashes. Changed inputs do not reuse a stale selection; no patch file, ELF or native publication is modified. The preview reports the selected aspect metadata but does not apply it. The normal game launch remains unpatched, irrespective of preview selections; the authenticated pilot is still separate. This is GUI groundwork, not production launch integration.

## P6e.4c — matched patched optimization screening replay

`replay_ps2_patch_optimization.py` authenticates the combined patch pair and data ownership plan before each independent run and checks the inputs again after execution. The isolated batch compares direct-dispatch patched control, indirect dispatch, successor links, event-budget reuse, idle skipping, horizon diagnostics, combined settings, and repeat control. All arms use the same deterministic PAD recording converted to poll-index holds, fixed RTC, discard-memory-card-writes policy, static native VU1, asynchronous GS/VU1, deterministic observation join and VIF1 batch limit 32. No inherited PS2/EE_WEBGPU overrides. Default is headless native WebGPU snapshot, optional --window for actual presents. Each arm must reach the exact dispatch budget, activate both plans simultaneously once, account for every delivered field, and report native VU1/worker/device success. Compare full normalized terminal report, raw sampled dispatch trace identity, actual framebuffer bytes and patch activation evidence against the patched control. Divergent independent arms are retained, not silently accepted. Outputs and ZIP are fresh and contain logs, reports, snapshot and receipt, not ELF/DLL or memory-card bytes. This tests runtime policy compatibility, not full P40 native object/compiler provenance or repeatable throughput; disc content hashes are not captured, and a later rotated comparison is required for performance acceptance.

Idle probe hardening: the complete cached loop shape is revalidated before arming any native probe in a patch session, as well as during prediction. Only the current matching entry header is installed; other cached headers cannot trigger a probe. The compile-time idle-loop test refuses stale delay slots and missing backing. The replay evidence gate independently confirms actual direct dispatch and rejects missing or inconsistent activation/field/policy markers.

## P6e.4d — retail idle-exit correction and runtime admission

Uploaded P6e.4c retry (40,000,000 dispatches, 2,508 fields, 2,445 PAD polls, 446,036,296 native VU1 pairs) verified archived report/trace/framebuffer digests independently. All eight actual GPU framebuffers and activation boundaries match. Six arms pass the original strict gate; idle and combined differ only in normalized scheduler_yields and raw trace sampling. Idle 39.546 s / 63.42 fields/s vs control 124.000 s / 20.23 fields/s; 1,741,293 idle skips, 11,200,285,691 charged instructions, zero mispredictions. Combined 43.641 s / 57.47 fields/s; horizon 126.656 s. No sustained window throughput or repeatable speed claim. Source audit: the emitted loop tests the event deadline before the watchdog, but the host idle probe returned HOST_YIELD instead of the actual EVENT_YIELD. For patched sessions only, require a successful preflight prediction and equal post-probe slot count, then publish EVENT_YIELD if the exact charged slots reach the deadline; otherwise preserve HOST_YIELD. This leaves prior unpatched replay semantics unchanged. New positive synthetic polling fixture checks raw trace, terminal state and positive skip count. No comparison checks weakened. Focused --matrix idle-confirmation runs control, idle, idle-repeat, control-repeat. Runtime-only validation allows changed build-environment strings while keeping the exact current compiler/linker executable hashes and paths, target, source fingerprints, all files, both link receipts and normalized plan. Preparation/publication remain strict; exact previous preparer LF/CRLF hashes recognized, no cache rewrite. Latest native validation pending.

## P6e.4e — confirmed idle parity; matched host IPO/PGO

P6e.4d archive SHA-256 c89b78fe44584c961f0d46c9b4404c1cf0dacc3ef7c1ca1c71f9d86f7680f5ef independently verified: 4/4 normalized reports, raw sampled trace and actual GPU image identities, data plan digest, 40M dispatches, 2,508 fields, 2,445 polls, 446,036,296 native VU1 pairs. All scheduler yields zero. Both idle arms charged 11,200,285,691 instructions, zero mispredictions. A/B/B/A wall seconds 121.891/40.141/39.703/122.156 (67.28% reduction; 3.057x speedup). Late dispatch interval 35,004,416–39,993,344: 13.49/22.00/22.47/13.68 fields/s, mean 13.58 vs 22.23 (+63.67%). Headless fields, not sustained window FPS. Prior exact heads passed all 11 parent workflows and R5900 standalone. Experimental idle option accepted for this retail pair, no generic default promotion.

New `replay_ps2_patch_host_pgo.py` revalidates the exact accepted prior archive (not just summary flags), freezes all patch pair, workload, static VU1 object/IR/manifest, source gitlink and shared dependency identities; builds isolated matched control, host ThinLTO, instrumented training and host ThinLTO+PGO runners using the active Ninja Release Clang configuration. Training uses the same validated patched workload, exact state/trace/framebuffer/idle charge gate, and fresh profile; it is excluded from the six measured A/T/P/P/T/A runs. Each measured run must match P6e.4d. Compare full wall and fixed late field interval against within-arm repeat variation. No old PGO binary reuse, guest recompilation, or VU1 object mutation. Build directories and saved runners remain local; ZIP contains logs, profile, reports and receipts only. This stage isolates host compilation; native VU1 targeting and full guest IR PGO are separate outstanding stages. Actual Windows build/training and performance results pending.

## P6e.4f — matched native VU1 targeting

P6e.4e archive SHA-256 8b8c15798a55c006a892eece2150abd2649d3a5d9d9d81e112d9f38f0b27632d independently verified: all seven reports, sampled traces and actual framebuffers match P6e.4d; both training profile digests, compiler flags, idle charges and late interval rates verified. Control/ThinLTO/ThinLTO+PGO mean wall 39.9845/38.1875/33.4610 s; fixed late interval means 21.9836/23.1620/25.3040 fields/s. Combined wall reduction 16.315%, late gain 15.104%; both component gains exceed within-arm repeat variation. Fresh profile contains 1842 functions. Prior 858808c passed all 11 parent workflows, 873ccfa standalone passed.

Optional --native-prior revalidates the exact P6e.4e archive and extracts its retained merged profile, requires identical R5900 pin, tool identities, static inventory, patch pair and workload. Reuse the previously tested P40 native-target inventory builder for all 55 unchanged LLVM program IR files, generic O3 vs O3 -march=native, requiring Zen 2 target and exact guest symbols. Only separate candidate program objects change. Rebuild matched host ThinLTO+PGO control, relink candidate using the same profile, require all host object hashes unchanged and dependencies equal, then run A/B/B/A against exact P6e.4d evidence and idle counters. No retraining, no guest DLL regeneration, no overwrite of existing static VU1 artifacts. Candidate is an experiment, not a production static publication. If original VU1 flags are already native or otherwise differ, refuse rather than silently compare different pipelines. Guest IR PGO and GUI production launch still outstanding.

## P6e.4g — native VU1 confirmation; full guest IR PGO

P6e.4f archive SHA-256 25e2e51ec670895c76c5ac6868b4952b5b22747f59319da4e33e394e361008f9. Independently verified CRC, all four raw reports, normalized architectural state, traces, actual framebuffer and data plan against P6e.4d, idle counts and late interval rates. Retained host profile ab9566c52af5bb6c89329f3654917d63a9e7feb531c012823abe2c8fa7dc4d1e matches P6e.4e. All 55 VU1 program object fingerprints changed, 59 other inventory entries unchanged; archived 92 host object hashes and single-step candidate relink. Zen2/AVX2. A/B/B/A wall 32.797/30.922/30.984/33.079 s (6.026% reduction), late fields/s 25.8023/28.1435/27.9567/25.4280 (9.506% mean gain). Both metrics exceed repeat variation. Local candidate object and executable bytes are not included in the ZIP; build receipt and runtime evidence verified.

New replay_ps2_patch_guest_pgo.py revalidates exact P6e.4d/e/f archives and the retained native VU1 host runner hash/dependencies. It authenticates both matched generation IR/object inventories, stages unchanged IR with stable module identities, builds matched Clang O2 control libraries with data dispatch, and gates control parity before instrumentation. Separate original/projected training runs instrument only one DLL at a time; never merge profiles across differing patched function bodies. Compile exercised modules with IR profile use, retain matched Clang cold objects, verify source/object/profile hashes and guest symbol inventory. Four measured A/B/B/A runs compare complete control and PGO pairs against the exact validated replay. Baseline preflight and two training runs excluded. Existing runtime pair, matched generation, static VU1 objects and host runner remain read-only; no normal launcher substitution or EE ThinLTO. Experimental library substitution is internal to the audit driver. Native execution and Windows build pending; no performance claim until upload.

## P6e.4h — full guest PGO acceptance and retained pipeline selection

P6e.4g archive SHA-256 `9de77d51095cf7d2d625159f47fbb086463d443c08de42d5c05dfb733dec067f`, CRC clean (69,162 entries). All seven normalized reports, raw trace rows, actual framebuffer and data plan match P6e.4d; exact idle charge. Both independent profiles and their raw count inventories revalidated: 15,987 instrumented modules per arm; original 350 exercised / 15,637 cold, projected 4,790 exercised / 11,197 cold. All six native link/object manifests, metadata hashes and cold matched-Clang reuse records cross-checked. Native binary bytes not supplied. A/B/B/A wall 30.922/28.485/28.141/29.875 s; means 30.3985 vs 28.3130 s (6.86% reduction, 7.37% speedup); late 28.2479/30.5518/30.8855/29.3956 fields/s; means 28.8217 vs 30.7187 (+6.58%). Both gains exceed within-arm variation. These are matched Clang O2 controls, not a direct comparison with the existing authenticated O5 DLL pair. Prior parent b8a46e8 passed all 11 workflows; R5900 873ccfa standalone passed.

New `replay_ps2_patch_pipeline.py` reauthenticates the four exact accepted archives, all P6e.4g run evidence, profile and object receipts, saved native runner/dependencies, original pair and both retained PGO DLL bytes. Four A/B/B/A measurements compare the existing authenticated production DLL pair versus the retained PGO pair under the same native host runner and fixed patched runtime policy. No builds, no archive DLL extraction, no publication or overwriting; experimental substitution only in the replay driver. Gate requires exact P6e.4d parity and separately reports whether both performance improvements exceed repeat variation. Retained local directories from P6e.4f/g are required. Production configuration and GUI launch remain gated; no aspect/presentation changes in this stage.

## P6e.4i — retained optimized selection and guarded interactive launch

P6e.4h archive SHA-256 `9a65b0c7e48c93470bfcc9688208a8db482e0c2069800513589378083b8c966c`. CRC clean; all four actual report/trace/framebuffer hashes, data plan, both activation boundaries, idle counters and fixed late interval rates independently verified. Normalized reports, raw trace identity and actual framebuffer match the retained P6e.4d archive. All four prior archive SHA-256 identities match; P6e.4g retained library receipt matches. A/B/B/A wall seconds 31.266/28.016/27.671/31.266 (10.95% wall reduction, 12.29% speedup). Late fields/s 28.6065/31.4739/31.4069/28.5518 (mean 28.5791 vs 31.4404; +10.01%). Both gains exceed observed repeat variation. Preferred optimized pair for this exact replay, not generic production acceptance. Actual native executable/DLL bytes are local and not included in the archive. No source pin change.

New launch_ps2_optimized_patch.py offers an explicit interactive window pilot; default is read-only authentication, --run required. Pin the independently audited P6e.4h archive SHA, exact R5900 source, authenticated original pair/ownership/plans and exact selected groups, retained native host runner/dependencies and both retained guest PGO DLL hashes. Use the accepted card hash with discard-writes, deterministic observation join, fixed native VU1 and idle-skip policy, unlimited speed and audio disabled. Remove the recorded PAD script for live input; this is no longer the fixed deterministic replay. No trace, cache mutation, compilation or implicit GUI substitution. The old O5 pair remains available through the existing explicit pilot. Retain local P6e.4f/g directories and P6e.4h ZIP. Windows interactive pilot and general GUI integration still pending. No window/screenshot implementation changes.

## P7b — explicit authenticated GUI launch

The Patches tab retains independent group selection and per-ELF/PNACH persistence. Session-only launch mode defaults to Unpatched; saved groups alone never activate patches. Authenticated mode selects a matching prepared pair and revalidates native artifacts, ownership and RAM spans. Executable-only, RAM-only and combined selections are supported; mixed/review groups are refused. RAM-only can reuse the original arm of a compatible pair without activating its executable groups. Optimized (retained) requires the exact accepted P6e.4h configuration, source pin, retained P6e.4f/g binaries and validated memory card. No silent fallback. Explicit session-only Prepare missing executable selections permits the existing projection, matched-generation, publication and pair-preparation tools to run only when no compatible prepared pair exists. Reuse a fully authenticated existing matched generation first, otherwise reuse a compatible original control inventory where possible. New preparation requires a built ee_recomp and the authenticated canonical coverage metadata/translation receipt. Stale/tampered pairs and incomplete generation destinations are refused rather than overwritten. RAM-only without any authenticated original arm remains guarded; optimized mode never compiles replacements. Direct command and unpatched boot paths remain unchanged. Patch selection changes affect the next fresh process only. The child helper retains a temporary data plan through the runner lifetime and rechecks authentication immediately before launch. Existing GUI HWND, host presentation controls, process-tree close and logging paths are reused. Patched modes use a window, live input, unlimited speed, disabled audio and discard-writes; ordinary runtime overrides are not inherited. Baseline selects the runner configured in Direct command; optimized uses the accepted retained runner. Windows validation pending. P6e.4i authenticated interactive launch ran until an uncovered dispatch at 0x00230D10 during Videl gameplay; discovery correction remains separate. No new discovery or presentation sizing changes here.

## Shared patch module cache

New complete matched generations retain the same logical function metadata,
IR hashes and native object manifests. Each arm's `ir/shared-modules.json`
and `objects/shared-modules.json` records the content digest for every
logical module and binds the index to its existing metadata/manifest hash.
Unique bytes live at
`generated/patches/<game>/.shared-modules/{ir,objects}/<hash-prefix>/<hash>.{ll,o}`.
There are no hardlinks, symlinks, or runtime overlay DLLs. The native linker
resolves these explicit references in logical function order and still
verifies the actual object size and SHA-256. Ordinary full inventories and
the C23 backend remain supported. A missing or corrupted shared blob is an
error, not a reason to link stale objects.

The patched native emission stages only changed/added IR; unchanged
objects resolve directly from the original or an authenticated retained
control. Removed modules do not enter the effective manifest. Complete
IR discovery and gameplay coverage comparisons are still performed against
both ELFs before deduplicating IR. This avoids assuming that every patch
only affects its immediate instruction owner. Sampled/incomplete pilots
retain their old behavior. Store blobs are immutable; compile in fresh
directories, not in the store.

Existing complete matched generations can be compacted without changing
metadata, object manifest or comparison receipt bytes. From the repository
root, preview then apply:

```bat
python scripts\cleanup_project.py --patch-only --compact-patches
python scripts\cleanup_project.py --patch-only --compact-patches --apply
```

Use `--game <cache-directory>` for another game. Stop all builds, launchers,
linkers and replays before applying. For older tools that directly access
generation files, restore ordinary copies first:

```bat
python scripts\cleanup_project.py --patch-only --materialize-patches --apply
```

Materialization preserves the shared store and requires free disk space.
Do not archive a sparse generation alone: it depends on the game's shared
store. The cleanup script refuses to retire such a generation before
materialization. The existing SDBZ experiment cleanup preset also retains
original ZIPs and creates verified supplemental archives. Use
`--compact-patches` instead of retiring matched generations. No automatic
shared-store garbage collection is performed; never manually remove blobs
while any generation references them. Existing linked runtime pairs and
PGO use libraries remain independent of the shared store.


## Retail native progressive mode (480p)

The SLUS_214.42 / DE2DF62D ELF already contains a progressive video configuration. At 0x00106324, the mode selector in function 0x001062F0 is loaded from 0x005030F0. The value 2 reaches the existing progressive dimension validation at 0x00106490, rather than the interlaced branches. The initializer at 0x00105890 passes interlace=0, CRT mode=0x50, FFMD=0 to SetGsCrt. The presentation path writes SMODE2=0 at 0x001054F8. This path also bypasses the interlaced half-pixel XYOFFSET adjustment at 0x00104FD0.

Maintained boot selection for this exact retail ELF (also in the fixture):

```ini
[Native progressive 480p]
author=Twist.
description=Selects native progressive output with a 512-wide render/display path. Requires a fresh boot; do not combine with legacy No Interlacing patches.

// Initialize stored video-mode selector to 2 (progressive).
// 0x00106810: lui $v0,0x0050 (3C020050) -> addiu $v0,$zero,2 (24020002)
patch=0,EE,20106810,extended,24020002
// 0x0010681C: sw $zero,0x30F0($v1) (AC6030F0) -> sw $v0,0x30F0($v1) (AC6230F0)
patch=0,EE,2010681C,extended,AC6230F0
// 0x00106824: sw $zero,0x3148($v0) (AC403148) -> sw $zero,0x3148($v1) (AC603148)
// Preserve adjacent configuration initialization after replacing the base load.
patch=0,EE,20106824,extended,AC603148

// Preserve progressive mode during subsequent graphics initialization.
// 0x00199BF4: addiu $a0,$zero,1 (24040001) -> addiu $a0,$zero,2 (24040002)
patch=0,EE,20199BF4,extended,24040002
// 0x00199C08: nop (00000000) -> addiu $a0,$zero,2 (24040002)
patch=0,EE,20199C08,extended,24040002

// Keep startup and gameplay at the same 512-pixel native width.
// 0x00106814: addiu $a0,$zero,640 (24040280) -> addiu $a0,$zero,512 (24040200)
patch=0,EE,20106814,extended,24040200
// 0x001064B0: addiu $s5,$zero,640 (24150280) -> nop (00000000)
// Prevent the progressive path from expanding the requested width to 640.
patch=0,EE,201064B0,extended,00000000
// 0x001058D8: addiu $v1,$zero,2 (24030002) -> addiu $v1,$zero,1 (24030001)
// Set the horizontal magnification encoding to 1 (2x).
patch=0,EE,201058D8,extended,24030001
// 0x001055D0: addiu $a0,$zero,1279 (240404FF) -> addiu $a0,$zero,1023 (240403FF)
// DISPLAY.DW = 512 * 2 - 1; shares an owner with No Interlacing.
patch=0,EE,201055D0,extended,240403FF
```

The previous timing-1 selector-read experiment did not activate progressive output in retail testing. The sparse patch supervisor now accepts timing-0 executable words, generates a timed V3 plan for mixed selections, and certifies that boot owners preserve dispatch ownership and do not contain changed VSync words. The runner validates original ELF/RAM and admits all owners before applying boot words and exposing their replacement targets at dispatch zero. Other executable and RAM writes remain VBlank-driven. Boot groups are restart-required; V1/V2 plans retain their previous behaviour. Whole-selection executable toggles and legacy paired-library launches refuse boot plans. This is a bounded executable-only boot pilot, not general boot-time data or injected-code support.

Select Native progressive 480p in Hybrid JIT or Sparse AOT, alongside Widescreen 16:9 if desired. Launch from a fresh session. Require the dispatch-zero activation line, guest CRT mode 80 (0x50), and non-interlaced scanout; then verify boot, menus, gameplay, pause/fades, FMV and speed. The 480p compatibility clock retains 60000/1001 cadence, not hardware-calibrated horizontal timing. Retail training-stage visual qualification passed at 1x with texture upscale off and at the maintainer-reported 4x with Scale2x enabled. The latter launcher log confirmed nine timing-0 writes, dispatch-zero boot activation, both CRT requests in mode 80, non-interlaced/full-height scanout, 3119 GS field advances, zero GPU submission failures and process exit 0. Full stage/FMV coverage, physical PS2 compatibility and performance qualification remain outstanding. The maintained fixture has four groups and 124 writes (alternative widescreen groups must never be combined); the legacy No Interlacing group is absent. For older external PNACH files, the GUI still deselects incompatible progressive/No Interlacing groups and refuses stale conflicting selections during preview/launch. Native owner admission remains unchanged.

## Experimental ultrawide

The standard PNACH metadata is `gsaspectratio=21:9` or `gsaspectratio=32:9`. Use a PCSX2 build that supports custom aspect metadata, or manually set a matching aspect on older builds if possible. The launcher sets the matching host aspect at patched launch. 21:9 uses a matched 73/128 UI/text transform with 110-pixel centre offset and FMV inset; the camera inverse aspect is the nearest LUI-only float to 3/7. 32:9 uses exact 3/8 UI/text scale and 160-pixel centre offset and FMV inset, with exact 9/32 camera inverse aspect. Fade geometry rounds outward. The 21:9 text stubs occupy four additional original zero words in the existing cave; the ownership gate must still authenticate them. No GS framebuffer or VRAM layout change. Both variants require fresh retail ownership, gameplay, culling, UI, fade and FMV validation; PCSX2 execution is untested.

## PCSX2 consolidated progressive edition

`tests_r5900/fixtures/pcsx2/SLUS-21442_DE2DF62D.pnach` is the sole PCSX2 PNACH fixture for this game. Install it in the PCSX2 patches directory, replacing all earlier video patch editions. Select **exactly one** of eight self-contained presets: 512x448 or 640x480, each at 4:3, 16:9, 21:9 or 32:9. Fresh boot required after changing resolution or aspect ratio. Do not combine with earlier widescreen, HUD, scouter, action gauge, native progressive or legacy No Interlacing patches. PCSX2 does not enforce mutual exclusion. All 1,214 writes use standard PNACH syntax and aligned inline MIPS assembly or .word comments. Regression tests protect the fixture and individual selections with exact digests (canonical LF line endings), and reject overlapping selections.

The four 512x448 presets preserve the original independent PCSX2 progressive and widescreen writes exactly. The 640x480 presets apply resolution-specific final sprite/text transforms and FMV rectangles while retaining the logical HUD, scouter and action gauge coordinates. The rejected XYOFFSET experiment is excluded. Maintainer visual testing in PCSX2 confirmed the 640x480 progressive output, all three widescreen cameras, FMVs, scouters and fullscreen overlays. Earlier 32:9 projection distortion resulted from switching patches during gameplay; fresh boot resolves it. Longer-term VRAM pressure remains unverified.

### Edge HUD, scouters and action gauge

The widescreen presets retain the tested 16:9 edge HUD and scouter placement and the corresponding ultrawide extensions. Pre-squeeze outward offsets are 64, 144 and 320 logical pixels, respectively. The scouter code preserves the relative icon spacing and refreshes cached origins for ultrawide. The player-join prompt moves with the HUD. The 34 action gauge data writes per widescreen preset extend each half by 1.25, 1.625 or 2.375, respectively; the central label and capacity logic are unchanged. Asymmetric four/five-segment capacities were visually tested; three- and six-segment layouts remain unqualified.

The separate native sparse fixture is unchanged: do not install this PCSX2 edition in the native sparse directory. File-backed data, rewritten CFG and the expanded resolution path require further native admission work. The common read-only PNACH parser accepts 4:3 in addition to the three widescreen aspect ratios.

### Hybrid JIT mixed-selection preparation

The GUI permits selecting mixed executable/BSS groups as one checkbox in Hybrid JIT mode. The supervisor internally partitions the selected writes using the authenticated ELF mapping and verifies the complete original selection, disjoint byte spans, original ownership, and staged ownership. BSS/unmapped timing-1 writes use the existing RAM plan. Mixed selections are restart-only and cannot be used by the sparse-AOT, authenticated or retained optimized launch modes. The consolidated and earlier experimental video presets are mutually exclusive. Bounded two-callee font wrappers can now be certified: an explicit forward BEQ/BNE follows an ANDI of the original JAL return address, and both tails must resolve to their respective original callees. The new cave blocks are published without shadowing original AOT blocks. The arithmetic whitelist covers the fixed-point font scaling and floating-point sprite scaling, including certified non-control-transfer delay slots. The generic V4 restart-only JIT inventory reads the identity-keyed audited data manifest in `common/ps2_patch_data_words.json` and explicitly authenticates the 59 known file-backed HUD/scouter/gauge data words against the exact retail ELF SHA256, original word values, full original instruction ownership and staged instruction coverage. These words are reserved from ordinary discovery and are applied by the existing VBlank word scheduler; arbitrary unowned WAX data is not admitted. The V5 restart-only JIT inventory supports an explicitly audited structural split described in `common/ps2_patch_structural_rewrites.json`. It verifies exact original and projected region hashes and complete unique original ownership, lifts the shortened routine and extracted helper separately, certifies any borrowed tail as a bounded trampoline, retires obsolete dispatch entries, and admits only explicit non-entry NOP padding outside the lifts. Original native fallback is refused at retired dispatch entries. Retail native execution remains to be qualified. The PCSX2 fixture is unchanged.

The read-only `prepare_ee_patch_jit.py --audit-groups` report now partitions mixed groups, identifies certified file-backed and BSS data writes, and includes the exact original instruction and block inventory of affected owners for structural rewrite analysis. It does not publish replacements or start a runtime.
