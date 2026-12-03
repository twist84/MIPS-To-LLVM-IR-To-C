# PS2 patch support — P1/P2/P3

The initial fixture is the maintainer-supplied DE2DF62D PNACH, stored byte-for-byte under tests_r5900/fixtures/patches. It is not automatically installed or enabled. Only this revision is an initial regression target.

P1 is read-only. It discovers CRC-named PNACH files from runtime/patches, lists named groups and metadata and decodes selected EE extended type-2 writes. The timing field (0, 1 or 2) is retained, not executed. Unsupported directives, CPU targets, extended codes, unaligned/out-of-range writes and conflicting selected writes are refused. The original ELF and generated cache are never modified.

Windows CMD, from the repository root:

```bat
if not exist runtime\patches mkdir runtime\patches
copy /-Y tests_r5900\fixtures\patches\DE2DF62D.pnach runtime\patches\DE2DF62D.pnach
py -3.12 tools_r5900\inspect_ps2_patches.py PS2_GAME\SLUS_214.42
py -3.12 tools_r5900\inspect_ps2_patches.py PS2_GAME\SLUS_214.42 --group "Widescreen 16:9 (3D only)"
py -3.12 -W error tests_r5900\tools\test_ps2_patches.py
```

Without an explicit group selection no writes are selected. The JSON inspection includes the original ELF CRC and SHA-256, the patch SHA-256, group metadata, and decoded write addresses, values, source lines and timing. The applied flag is always false.

P2 implements static ELF-backed inspection and explicit offline projection. P3 will address patch-aware cache identity and discovery, P4/P5 injected routines and control flow, P6 continuous application and P7 presentation selection. The normal launcher remains unchanged until these mechanisms can safely handle compiled instructions. PNACH source comments are preserved but encoded words are authoritative.

## P2: offline projection

Inspect mappings without writing anything:

```bat
py -3.12 tools_r5900\project_ps2_patches.py PS2_GAME\SLUS_214.42 --group "Widescreen 16:9 (3D only)"
```

Create an isolated offline copy in a fresh directory:

```bat
py -3.12 tools_r5900\project_ps2_patches.py PS2_GAME\SLUS_214.42 --group "Widescreen 16:9 (3D only)" --static-projection --out runtime\SLUS_214.42_DE2DF62D\experiments\patch-p2-widescreen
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
