# Hybrid EE AOT/JIT execution

For current native launcher use, see [the launcher guide](native-raylib-launcher.md)
and [C++23 backend reference](../ps2_backend/README.md). This file records the
original ORC research and legacy experimental commands. Historical opt-in and
pending-qualification statements apply to their recorded phase, not the
current mandatory native launcher. Retail progressive Hybrid JIT and unpatched
ORC evidence is recorded in [retail qualification](native-retail-qualification.md);
visual live-patch behaviour remains deferred.

The permanent AOT inventory remains the preferred path. Current live expansion
lifts an ELF-backed miss, emits native objects, links an overlay and consolidates
the AOT library after the runner exits. The planned path instead admits a
single missed PC into a session-local JIT, then promotes authenticated entries
in a batch before a later launch.

## Phase 1: isolated ORC feasibility

The existing object-emission test runs generated scalar compare IR through
both the normal native library and llvmlite ORC O0/O1. Compare 128 identical
state inputs per policy, full CPU-state bytes, exact continuation PC and exit
reason. Check one compilation per entry, same-address cache hits, identity
conflicts, aligned PCs, explicit helper resolution and rejection of an unbound
helper. This is a null-runtime fixture: inert diagnostic callbacks are test
imports only, not valid runtime replacements. The test keeps each resource
tracker alive until the final invocation and closes it before unloading the
AOT DLL. First compile time is diagnostic only.

The Python ORC harness is a feasibility test, not a proposed Python-based
retail runner. The native runner currently has a textual LLVM IR emitter but
does not link the LLVM SDK. Native embedding must establish a portable SDK
or shared library dependency, without conflating that with AOT toolchain
installation. No production JIT is enabled by this phase.

## Subsequent admission contract

Use immutable ELF-backed instructions initially; revalidate the actual live
words before admission and reuse. Preserve native ABI, helper semantics,
guest PC ownership, independent resume entries, event-yield and exception
boundaries, and current dispatch precedence. Bind explicit native helper
addresses, with no unrestricted host-process lookup. Keep JIT memory bounded
and alive through all dispatch references. The runtime's discovery journal
must bind ELF SHA-256, patch identity, requested PC and code identity, with
atomic publication and crash recovery. A later launch consumes eligible
entries with the existing append-only AOT verification and never modifies
a loaded DLL. Modified RAM, dynamic code and patched instruction invalidation
need separate admission policies. Retain existing overlays as a fallback
until the JIT path is independently qualified.

No change to main or retail defaults; no performance claim from the pilot.

## Phase 2: optional native bridge

`MIPS_BUILD_EE_ORC=ON` builds a separate LLVM 22 SDK shared library with a small C ABI, explicit imports, disabled default process symbol lookup, bounded input inventory and session-owned native addresses. The foundation SDK workflow builds and runs its callback and admission smoke test. The bridge is not connected to live guest execution yet; its input budget is not a measured machine-code memory bound. Windows SDK/ABI and full generated IR parity remain to qualify.

## Phase 3: discovery persistence and opt-in promotion

The journal binds full original ELF SHA-256 and lowering identity; each record carries an entry PC, sorted actual live instruction words and IR SHA-256. File-backed executable ranges only, no ambiguous mappings, no stale identities, bounded inventory, atomic file replacement. Keep all records after promotion so a cold rebuild can seed them again. `run_game.py --jit-discovery-journal PATH` validates and promotes pending records via existing append-only IR generation, object emission, linkage and cache publication before starting the native runner. C23 is excluded. The native runner does not yet publish these records; actual live instruction collection and dispatcher integration remain outstanding. Journal validation cannot independently establish completeness of runtime word evidence; the producer must enforce this.

## Phase 4: live opt-in runner

The parent pins R5900 c8abcaf6f2edeb46e07e4f58bf3d3da8d9d6a5ac. Set PS2_EE_JIT_LIBRARY to an absolute native ORC bridge library, PS2_EE_DIRECT_DISPATCH=1, PS2_IDLE_SKIP=0, and disable horizon profiling. Live expansion must be enabled. Existing base AOT and JIT dispatcher entries remain disjoint; each new function is lifted in session-local staging with exact owned instruction PCs, then admitted by the paused native process. Full live ELF word validation is repeated before invoking cached entries. No object emission, DLL overlay linking, or permanent IR mutation at a JIT miss. The runner acknowledges successful compilation and admission, the supervisor atomically persists the discovery, and the next launch promotes via the existing AOT path. Initial mode refuses unsupported instructions, patched or changed code and incompatible options instead of mixing overlays. Normal overlay behavior remains default when the environment variable is absent. No claims about guest code modified within one invocation or full dynamic code support. CI and native retail validation pending.

## End-to-end synthetic gate

The foundation Linux live-expansion shard compares complete AOT, live native ORC on a deliberately missing synthetic callee, and a subsequent launch promoting its journal. It checks state traces, architectural reports and unchanged first-session AOT IR/object/cache/library hashes. Windows SDK build runs the native bridge callback test; retail admission and platform-specific live execution still need validation.

The Windows foundation build also packages the native ORC DLL in the existing revision/hash-pinned archive, and the Windows live-expansion shard runs the same three-way synthetic test. No development SDK is required for the normal AOT path or for consuming a qualified, matching prebuilt bridge.

## Windows build and local qualification

Use the pinned LLVM 22.1.8 development SDK (the ordinary Clang installer
may not contain headers and libraries). From the VS x64 developer prompt:

    cmake -S . -B build-ee-orc -G Ninja -DCMAKE_BUILD_TYPE=Release -DMIPS_BUILD_R5900=OFF -DMIPS_BUILD_R3000A=OFF -DMIPS_BUILD_EE_ORC=ON -DLLVM_DIR="C:/Dev/llvm-sdk-22/lib/cmake/llvm"
    cmake --build build-ee-orc --parallel 6
    ctest --test-dir build-ee-orc --output-on-failure
    cmake --build build --parallel 6 --target ee_recomp ee_game_runner
    python tests_r5900/tools/test_ee_live_jit.py build build-ee-orc/ee_orc/ee_orc_native.dll

The synthetic test does not use the retail ELF or alter any canonical cache.
For the single cached P40 graphics replay, opt in with:

    set "PS2_EE_JIT_LIBRARY=%CD%\build-ee-orc\ee_orc\ee_orc_native.dll"
    set "PS2_IDLE_SKIP=1"
    set "PS2_PROFILE_HORIZON=0"
    set "PS2_P40_VU1_AOT=static"
    scripts_r5900\run_ps2_game.bat --full --p40

Use the same command again to promote admitted discoveries before gameplay.
The journal is at runtime/<game>/jit-discovery.json. Clearing the environment
variable restores the ordinary AOT/overlay behavior; journal promotion can
also be requested explicitly with run_game.py --jit-discovery-journal PATH.
Boot provenance binds the bridge SHA-256 without revealing its absolute path.
This initial path stops on refused admission, rather than mixing live
overlays and JIT entries. Do not enable it for patched or dynamically
modified code. It remains experimental until the synthetic and retail gates
pass.

Windows SDK relocation: LLVM's imported PDB target may reference an absolute VS 2022 DIA GUID library on the original build machine. The ORC CMake configuration remaps a missing absolute diaguids.lib dependency to the active x64 VS DIA SDK (or explicit EE_ORC_DIA_GUIDS_LIBRARY). The installed LLVM SDK files remain unchanged.

## First Windows retail admission results

At parent 57305103 the neutral retail session admitted and resumed four missing entries (003f9170, 003ff910, 003ff900, 00378cd8) without replay; all four were acknowledged and persisted. The fifth (00379998, 357 supported instructions, 71 blocks) failed ORC materialization because Windows x64 backend-generated __chkstk was not bound. The permanent cache receipt retained 15,805 IR modules. Bind the real toolchain stack probe as a backend-only absolute symbol; keep process-wide symbol lookup disabled and prohibit direct IR imports of it. Add O0/O1 32 KiB frame materialization/invocation regression. No changes to guest lowering, stack-probing policy or journal identity. Windows regression and repeat retail launch remain required.

### Live inventory progress

The boot wrapper passes a unique temporary display receipt to the live driver. Only acknowledged, persisted JIT modules increment the count. The terminal/GUI preserves the permanent AOT IR file count as its numerator. Acknowledged JIT modules extend only the known-inventory denominator, lowering the AOT completion percentage until promotion. JIT sessions display four decimal places so individual discoveries remain visible in a large inventory; ordinary sessions retain one decimal place. After promotion, the next session starts with a new receipt and counts the promoted modules only as AOT. This is compilation progress, not a measurement of complete game code coverage. No permanent cache marker is rewritten for session-local code.

### Idle-loop acceleration in hybrid sessions

The pilot initially disabled idle-loop skipping for the whole session. This unnecessarily slowed the already-compiled game. With `PS2_IDLE_SKIP=1`, the runner now retains its existing idle probes and bounded event slices for permanent AOT-owned dispatches only. Unowned PCs and JIT entries execute without probes or the reduced idle-probe slice budget. Horizon profiling remains disabled. The synthetic live-replay/promotion gate now runs with idle skip both off and on; the retail menu performance comparison remains outstanding. This does not establish that the synthetic fixture actually exercises an idle loop.

### Window performance sampling

Windowed native runs with `--report` write `<report>.performance.csv` (automatically included in full launcher diagnostic archives). It shares the F5 overlay's 250 ms minimum interval and exact counter deltas, even with the overlay hidden. Rows include elapsed host time from the first sample baseline, interval length, dispatch/field bounds, guest field Hz, actual presentation FPS, nominal CRT rate, EE speed, instruction/dispatch/draw rates and CPU profiling availability/percentages. Invalidated baselines (counter resets, video standard or profiling changes) start a fresh interval instead of crossing incompatible counters. Samples are flushed individually; the report is diagnostic only, with no guest-side changes and no extra host clock polling. A new boot clears stale samples. Analyse a known combat interval separately from boot, loading and menu intervals; no automatic scene classification is claimed.

### Patch-aware JIT preflight (first gate)

With the historical camera-only PNACH, `python tools_r5900/prepare_ee_patch_jit.py PS2_GAME/SLUS_214.42 --group "Widescreen 16:9 (3D only)" --build-dir build` authenticates the current canonical AOT IR inventory, original ELF and CRC-matched selected PNACH. It normalizes timing-1 executable writes, selects all instruction owners (not just block entry PCs), and re-lifts only those owners against a temporary projected ELF. It refuses unowned words, shared dispatch blocks, unsupported instructions, ownership changes, or changed input receipts. No original discovery cache is reused; no persistent patched IR, objects, DLL or original journal mutation. JSON includes original/projected and patch identity, replacement word and dispatch inventories and hashes. Both original AOT inventory and all source identities are revalidated before publishing the report. A synthetic full-AOT caller/callee fixture patches the callee delay slot and checks only that owner is re-lifted. This gate does not compile patch IR to native code or activate a patch. Safe override dispatch, VBlank activation, separate patch generation lifetime, cache invalidation and injected code remain next stages. Ordinary AOT/JIT runs are unchanged. The current consolidated fixture uses the group name `Widescreen 16:9`; its additional injected UI code requires the later authenticated sparse patch gates described below.

### Patch-aware native VBlank admission pilot

The private preflight staging directory now includes a bounded owner inventory and normalized VSync plan. The native runner accepts `--patch-vsync-plan=<stage>/vsync.txt --patch-vsync-jit=<stage>` with the explicit absolute `PS2_EE_JIT_LIBRARY` bridge. All replacement owners are compiled in an independent ORC session before executing the first guest instruction. Each plan's word identity is checked against the prospective projected ELF and original live RAM; its dispatch targets must resolve to the same original AOT owner. The patch transaction is unchanged: activate at a delivered VBlank-start, clear cached native targets/successors/idle and horizon identities, retain the original library, override affected dispatch PCs only after activation. Revalidate every selected module word against active projected RAM at dispatch; refuse a missing replacement block of an affected original target rather than silently falling back. No new code cave, changed ownership, data patch, mixed discovery JIT, live toggle, persistent patch promotion or idle/horizon optimisation is admitted. Native Linux/Windows foundation tests now exercise a scalar callee before and after VBlank against the existing full AOT pair, exact terminal state/trace, missing inventory and wrong-word refusal, and clean unpatched restart. The preflight CLI still exits without executing the runner unless explicit startup opt-in is provided below. Native Linux parity and the standalone production-only build passed at the preceding revision; the new authenticated supervisor requires fresh qualification.

### Authenticated executable-patch startup (experimental)

Preflight remains the default. The explicit `--execute --bridge PATH --disc-folder PATH` options use the existing canonical original native library; they do not prepare or link a second library. The ELF must be the disc's exact BOOT2 target, and the selected CRC-matched PNACH, current recompiler, IR metadata, complete IR inventory, existing native receipt and original library are verified. The shared EE IR lock spans preparation and execution. Runner and bridge hashes and the private staged owner plans/modules are checked again immediately before launch. The report records lift/staging wall time and the byte size of the actual runner inputs (excluding the temporary projected ELF); it does not measure ORC compilation time. The temporary staging directory is removed on exit. Runtime options are refused without explicit opt-in. Existing GUI modes are unchanged; no persistent patched output or ordinary discovery journal updates are performed.

The startup baseline intentionally disables idle/horizon optimisation and ordinary discovery, and uses discard-only memory card writes. Optional `--memcard PATH`, `--window`, and `--max-dispatches N` select the card, interactive window and dispatch bound. This path is not yet a P40 performance configuration. The native regression now additionally constructs a real original AOT receipt, authenticates a synthetic disc/PNACH selection through the supervisor, runs the native patch generation and checks terminal state and byte-identical cache/journal contents. Retail execution is gated on fresh CI and matched local evidence. No injected code, shared dispatch, mixed RAM patches, live toggles or persistent promotion support is implied.

### Retail injected and paired jump-table patch generations

The opt-in `--allow-injected` gate admits certified zero-span J trampolines and JAL tail wrappers, retaining existing dispatch ownership. `--allow-jump-tables` admits one uniquely covering guarded absolute JR table, with both original and projected case modules and disjoint new dispatch partitions. No table value is hard-coded into guest execution. Both arms are materialized before entry; the original arm serves preactivation misses, and the projected arm serves postactivation dispatch. The DE2DF62D combined three-group retail run reached combat and exited cleanly; this is interactive visual acceptance, not matched retail trace parity or optimized-runtime qualification.

### Persistent patch stages and native objects

`--cache-stage` optionally persists only the runner-consumed IR and plan files plus their manifest under runtime/<game>/patch-jit-stages/<key>. It binds the full projection, original metadata and IR inventory, recompiler and source/tool hashes and admission flags. Restores use private copies and validate all file hashes. Local cold/warm combined retail preparation measured 84.687 s / 0.469 s (180.57x), with identical reported inventories and hashes. This excludes complete authentication and native materialization.

Experimental `--cache-native` requires both `--cache-stage` and `--execute`. It selects a separate local object-cache directory under runtime/<game>/patch-jit-native/<key>, bound to the stage generation, authenticated native receipt, runner and bridge binary hashes. The optional LLVM ORC compiler cache keys each relocatable object by exact IR, symbol, target triple, data layout, CPU/features, LLVM version and codegen level. IR is still parsed and verified; helper bindings and relocations are resolved afresh in each session. Object files have a key and payload digest header, bounded size and atomic publication. Corrupt entries are treated as misses and left untouched for diagnosis, not linked or silently replaced. Only trusted locally generated caches are supported; these checks are not signatures against a malicious cache writer. No change to the permanent AOT cache or ordinary discovery journal. Cache statistics include per-session hits, misses, writes and materialization seconds (parse/verify/codegen/link on successful entries, not total startup). Native unit tests check a fresh session with a different helper address, corrupt payload refusal, distinct IR and optimization keys. Fresh Windows and Linux qualification is required. This is persistent relocatable code, not yet promotion into the permanent AOT library or optimized runtime support.

### Opt-in idle skip on unaffected permanent AOT

Patch-JIT startup accepts `--idle-skip` with explicit execution. Only existing native AOT targets not in the replacement-owner set may arm a poll-loop probe, before or after activation. Unowned cases, injected roots and affected owners cannot arm one. Existing patch-session exact word/alias checks, event deadline prediction, and VBlank cache clearing remain mandatory. Horizon and ordinary discovery remain excluded. A positive synthetic RAM-poll fixture compares idle-disabled and idle-enabled patch-JIT execution, requires nonzero charged instructions and no mispredictions, and checks exact trace and architectural reports. Native and retail qualification pending.

### Combined RAM and executable patch-JIT pilot

Explicit repeatable `--data-group` selections may accompany executable `--group` selections. The combined selection must be nonoverlapping; timing-1 RAM writes must be BSS or unmapped according to the existing span audit, with no original or staged instruction ownership. All file-backed RAM candidates remain refused. The private RAM plan is rederived from the original PNACH and authenticated inventories at every launch and is never persisted in the executable stage cache. Both plans use the existing quiescent VBlank field transaction. The supervisor reports the actual process return code separately from guest stop status. Native tests compare an original/projected AOT pair, patch-JIT, and idle-enabled patch-JIT on a RAM flag poll released by VBlank, and reject a file-backed overlapping RAM destination. This gate remains unqualified pending native tests; no ordinary live discovery, runtime toggles or optimized horizon admission implied.

### Ordinary discovery coexistence (experimental)

An explicit `--discover-misses N` (1–128, execution only) opens a third independent ordinary ORC session. The active patch and paired original sessions retain priority. All staged instruction words are reserved in both activation states; the supervisor and runner independently reject ordinary modules intersecting that set, including unchanged instructions in patch owners. Only original ELF-backed, native-acknowledged ordinary misses enter the ordinary discovery journal; no patched lift or patch acknowledgement is accepted by that supervisor. Native library overlays are still forbidden. The private supervisor revalidates original inputs and stage before lifts and journal publication. Permanent AOT is not modified; ordinary next-launch promotion remains the existing unpatched workflow. This deliberately conservative gate can refuse otherwise valid shared-body discoveries. Native coexistence and retail execution are not yet qualified.

### Reversible immediate-only toggle pilot

Explicit repeatable `--toggle-field N` (strictly increasing, N >= 2, at most 64) alternates the patch generation at delivered VBlank-start boundaries after normal first-field activation. This initial diagnostic is scheduled, not a GUI or arbitrary live toggle. Both supervisor and native runner restrict it to same-CFG V1 immediate-only ADDIU/ORI/LUI changes, with no injected or paired new dispatch blocks, RAM plans, or ordinary live discovery. Disabling verifies every current patched word before restoring only selected byte lanes from the original ELF; both directions clear native targets, successor links, ALU and idle certificates. No general rollback of gameplay state or data writes is attempted. The original AOT and patched ORC module stay resident. The native fixture disables on field 2 and reactivates on field 3 in separate runs, checks exact terminal reports and dispatch traces against AOT controls, and rejects invalid schedules. This is experimental pending Windows/CI qualification. The retail three-group patch set is deliberately ineligible until safe suspended-thread/continuation handling for injected code has been established.

### Reversible paired switch-case extension

The scheduled immediate-only toggle also accepts V3 paired switch-case supplements whose two arms have the same instruction and published dispatch sets. Ordinary V1 replacements still require unchanged dispatch ownership. V2 and mixed V3 unpaired dispatch additions are refused. The existing original paired ORC session is selected whenever the patch is inactive, including after deactivation. The paired native fixture now also disables at field two and compares both recovered case targets against complete unpatched AOT. The combined retail sprite/text injection set and RAM writes remain excluded. This extension is pending local qualification.


### Scheduled RAM write pause/resume pilot

The reversible scalar and paired-switch executable toggle pilot has passed the Windows synthetic tests and DE2DF62D widescreen-only retail execution (fields 600/1200, 4,940 fields total, exit 0). Code injection changes remain restart-required: a host VBlank boundary does not prove that guest thread contexts, delayed transfers, exception returns, or stored guest return addresses no longer refer to injected code. Do not retire or zero code caves based on host-frame quiescence alone.

A separate repeatable `--data-toggle-field N` (runner: `--patch-data-toggle-field=N`) pauses/resumes all selected RAM-only timing-1 writes at delivered VBlank-starts, N >= 2, strictly increasing, at most 64. Disabling leaves existing bytes and all subsequent guest writes untouched. Re-enabling applies the selected writes at that field; it is not a rollback of game state. Existing file-backed and instruction-overlap refusals remain. Fixed executable generations continue their normal field transaction; simultaneous executable toggles and ordinary live discovery are refused. This remains an opt-in diagnostic, not a GUI control. A native regression waits for the first RAM write, performs a guest store, then checks preserved RAM when paused and reapplied RAM when resumed, plus a fixed executable generation and malformed schedules. Native qualification pending; the retail PNACH has no RAM-only group.


### Sparse native AOT overlay build pilot

`--build-overlay --cache-stage` performs non-executing, executable-only preparation and links two independently certified dispatch partitions using the existing LLVM object emitter and native linker. The projected library contains only replacement owners and new certified roots/cases; the original library is omitted unless paired switch cases exist. `--overlay-opt` selects portable O0–O3 (default O0). No native loader or dispatch changes yet. Each generation is content-addressed by authenticated stage identity, exact IR/plan hashes, runtime sources, compiler/linker and LLVM target/version, and optimization level. Temporary IR/object/link scratch is discarded; only linked library files and manifest are retained beneath runtime/<game>/patch-aot-overlays. Publication revalidates the original ELF, PNACH, permanent IR inventory and stage; warm reuse validates the full library hashes and inputs. Corruption refuses rather than silently overwriting. This is trusted-local build output, not runtime admission or permanent AOT promotion. Do not pass these libraries as a full game replacement. Existing patch-JIT path is unchanged; runtime loader, exact parity and performance qualification are separate follow-up gates.


### Sparse AOT runtime admission pilot

After the Windows paired-library build test passed, `--use-overlay --execute --cache-stage --disc-folder ...` selects native library targets instead of ORC. No bridge is required or loaded. The supervisor authenticates the original native receipt, builds/restores the content-addressed generation and copies only hash-checked libraries to a private session. The runner reuses the same plan parsing, live instruction word matching, original owner and coverage checks, plus exact native resolver/owner checks for every admitted PC. Only plan-listed targets become reachable; both arms stay resident through VBlank toggles. First runtime pilot is limited to exact replacements and paired case additions; injected code, RAM plans, ordinary discovery and ORC object caching are refused in this mode. An invalid overlay fails closed; omit --use-overlay and supply the normal --bridge/--cache-native flags to use the existing ORC path. No implicit retry of a partially executed session. The native paired fixture compares preactivation, active and deactivated execution with full AOT and refuses missing original library or projected owner. Native runtime qualification pending.


### Ordinary retail discovery diagnostics and overlay preparation attribution

The DE2DF62D isolated lift of 0x001A1670 produced 13 supported instructions and four dispatch blocks, but the subsequent no-toggle retail discovery run admitted and persisted 0x00408EA0 before a request for 0x00408E98 ended without acknowledgement. The prior supervisor masked the actual process exit with an unacknowledged-admission error. Report the exact decimal/hex runner exit and all pending sequence/PC identities; log preparation/response and flushed native admission/materialization boundaries. Pending, unacknowledged entries are still refused and never journaled. The duplicate pending request check uses entry PCs rather than sequence keys. Sparse overlay reports now separate initial/final identity, source validation, generation validation and cold native build time; all prior checks remain. These changes are diagnostic, not a demonstrated fix for the missing acknowledgement or a startup optimization. The stage identity includes changed tooling, and the native receipt includes the changed runner, so first subsequent preparation can be cold.


### GUI launch integration

The Patches tab exposes explicit per-session Hybrid JIT, Sparse AOT and Unpatched (ORC JIT) launch modes alongside unchanged Unpatched, Authenticated and Optimized (retained). Hybrid patch modes use the existing original native cache, selected executable groups and (JIT only) separately classified RAM groups, persistent authenticated stage/native caches, and the existing embedded-window presentation environment. The GUI-selected runner and exact ELF/PNACH catalogue identity are passed to the existing supervisor; no full-pair preparation or silent fallback. The ORC bridge path is selectable. Unpatched ORC requires Full replay, cached graphical execution and live resume with fast overlays. Optional discovery budget and scheduled executable/RAM field toggles retain the existing restrictions; injected executable code is restart-required, and sparse AOT excludes unpaired additions, RAM and ordinary discovery. No arbitrary live toggle buttons are exposed. Hybrid preparation requires existing original AOT and build tools; the recompiler is resolved from the standard build directory. Existing modes remain unchanged and launch consent is not saved. All patched launches discard memory card writes, use live input and unlimited speed. Log status reports sparse preparation and ordinary JIT pause/resume. Automated GUI route and compatibility tests cover the new controls without local gameplay requirements.


### Live GUI patch controls

Choose Live patch control (Executable or RAM) before launch. The checkbox becomes available only after the first successful VBlank acknowledgement; each change publishes a single immutable numbered request in a fresh session directory, and the runner acknowledges the resulting state after applying the existing VBlank transaction. The checkbox is disabled while awaiting acknowledgement. Executable control requires certified reversible immediate-only same-owner or paired dispatch plans; RAM control pauses/resumes future writes with the fixed executable arm, not rollback. No mixed executable/RAM live control, scheduled toggles, or ordinary discovery in the same session. Injected executable selection and unprepared groups remain restart-required. The control is selection-wide, not independent per PNACH group. CLI field schedules remain for deterministic regression tests. Headless GUI protocol tests and native live-vs-scheduled architectural/trace parity fixtures cover the change; no additional user-local tests requested.


### CI selection

See [CI selection policy](ci-selection.md). Request `[JIT][PATCH][GPU]` for hybrid launcher/runtime changes and `[C23]` for LLVM-to-C work. Native hybrid coverage is independent of the C23 converter.


### Independent live patch groups

The Patches tab now shows a checkbox for each catalogue group. Before launch the checkboxes select the prepared set; a hybrid launch with ordinary discovery disabled automatically certifies individual group ownership and enables eligible checkboxes only after the first VBlank acknowledgement. The supervisor partitions the combined authenticated stage by normalized executable words, dispatch owners and RAM writes. Groups sharing a changed compiled owner or normalized word, non-reversible immediates, and unpaired dispatch additions remain fixed until restart. Unprepared groups also require restart. RAM groups can independently pause/resume writes without rolling back RAM. The session-local `EE_PATCH_GROUPS_V1` plan maps changed words and RAM addresses to up to 32 independent bits, leaving other groups fixed; numbered request and acknowledgement files contain decimal masks. The runner validates group ownership and applies both arms at the existing VBlank boundary; the GUI shows only acknowledged state and serializes requests. No combinatorial IR/native cache generation or mid-session compilation. Existing scalar CLI controls and scheduled tests remain supported. Headless classification/GUI protocol and native combined code/RAM execution fixtures cover the new behavior.
