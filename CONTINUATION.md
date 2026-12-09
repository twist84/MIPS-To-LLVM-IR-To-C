# Continuation — Selective reference adoption: A4 final integration

**Active scope:** final integrated acceptance of A2–A4. Read AGENTS.md and docs/emotion-engine-reference-integration.md. Owner authorised squash merges and final validation. No further reference corpus expansion.

R5900 #19 squash merged to main at 845ce0a3ed71a938ac005e0729e6e9194d0c688d; verified tree 32fb222d74d73a8c00c31c4971676153c6f28d32 identical to accepted 1a46b7892b2d8e0b2a1ee650af8b29a6b369484a. Parent #210 accepted head d44dbd18130d84d1075e687f7f72290e9a66a031 had 16/16 workflow successes, actual Linux/Windows reference consumers 148414487542/148414487561, build 148414506627 and three fast shards 148418109785/148418109871/148418109936, integration 48335231002; optional game matrix skipped. Standalone 48335222571 passed. Selected corrections eliminated 856 distinct mismatching cases (480 register writes, 8 legacy timer, 8 EI/DI, 360 ordinary TLBR pairs). Existing reference test pin and R3000A unchanged.

Private A4.1 four-image cold/full actual production recompiler comparison: A2 artifact 16297027895, A3.5 artifact 16299688874; exact discovery caches, coverage and normalized function inventories preserved. 63713 modules total, 63645 byte-identical, 68 contain 84 intended EI/DI rewrites, zero unexplained IR changes. All A2 gains retained (+1425 entries, +10159 owned PCs). No gameplay claim. A4.2 twenty sequential fresh discovery runs preserved exact inventories; median 2346.85/2320.45 ms, large shared-host variation and nonreproducing USA slowdown; no performance improvement, regression or equivalence claim. Evidence in #210 comments 7556267942 and 7556466264. No private bytes, addresses or IR published.

Repin parent to exact squash-merged R5900 revision and validate with [REFERENCE] gate before authorized squash merge of #210. No new source changes. After final integrated acceptance, return to A5 existing native/runtime performance roadmap; first establish measured retail workload baseline rather than assume previous performance holds. No queue.

## Archived checkpoint (not active instructions)

# Continuation — Selective reference adoption: A3.5

**Active scope:** targeted production instruction fixes, no reference corpus expansion. Read AGENTS.md and docs/emotion-engine-reference-integration.md.

A3.3/A3.4 accepted at parent 996b204b17f9b2d89e18aa8c327d175491691a8a: 16/16 workflow conclusions success, actual REFERENCE Linux/Windows 148405164439/148405164548, R5900 build and fast shards 148407757776/148407757605/148407757538, integration 48332656739. Optional game matrix skipped. Companion #19 7dec5daaf2c492a458ab759bfbcf54afa10157b3 standalone 48332642812 all three jobs passed. Existing register/clock/control tests require 1680/896/192 matches respectively; 496 former discrepancies resolved. Neither PR merged.

A3.5 candidate R5900 1a46b7892b2d8e0b2a1ee650af8b29a6b369484a tree 32fb222d74d73a8c00c31c4971676153c6f28d32. Ordinary guest TLBR readback (EE-ISA v6.0 pp.338–340) clears ignored VPN bits and duplicates combined Global bit, only for defined ordinary field/cache encodings. Shared read_guest called by bounded RAM and strict reset register paths. Existing raw read/write table, probe/lookup/translation and replay snapshot semantics unchanged. Scratchpad/reserved encodings retain existing raw policy; native TLB decoder admission unchanged. Existing callback smoke and standalone targeted CTest updated, parent mirrors smoke and existing 504-pair comparison now requires 504 canonical matches, no VPN/G differences and unchanged raw table assertion/refusals/native absence. No new reference corpus. Legacy invalid-TLB vector and CpU CE lack necessary classification inputs; strict fault path already distinguishes invalid/refill. Defer those ABI/model expansions unless demonstrated consumer need. R3000A/reference pins unchanged. Keep [REFERENCE] gate, source review only pending compiled validation. No merge without acceptance and authorization; no retail gameplay claim.

## Archived checkpoint (not active instructions)

# Continuation — Selective reference adoption: A3.4

**Active scope:** targeted production instruction fixes, no reference corpus expansion. Read AGENTS.md and docs/emotion-engine-reference-integration.md.

A3.4: EE-ISA v6.0 pp.314–315 EI/DI update EIE only when EDI or effective kernel mode (KSU=0 or EXL/ERL). Existing LLVM lowering unconditionally changed EIE, eight known mismatches in 192 cases. Correct the shared LLVM lowering with local SSA predicates and select; no runtime ABI, interrupt safepoint, clock accounting, instruction count, decoder or callback admission change. Strict firmware pilot already restricts admission to kernel; legacy C/C++ lifter maps EI/DI to MTC0 and is outside this LLVM-specific correction. Parent existing COP0 control fixture now requires 192/192 agreements and unchanged 192 RAM callback refusals. Companion candidate 7dec5daaf2c492a458ab759bfbcf54afa10157b3 (tree e844d36201a390d666205af70b14dc830e071402) descends directly from A3.3 a80029f6266cc641800185edef1c73b113e353de. Reference and R3000A pins unchanged. Keep [REFERENCE] gate. Source review only; actual native execution and retail validation pending. No merge without acceptance and authorization.

## Archived checkpoint (not active instructions)

# Continuation — Selective reference adoption: A3.3

**Active scope:** targeted production instruction fixes, no reference corpus expansion. Read AGENTS.md and docs/emotion-engine-reference-integration.md.

A3.3 legacy timer: existing scheduler-backed Count/Compare path is correct and unchanged. Search of both repositories found only test callers of ee_timer_tick plus declaration/definition and documentation; no demonstrated retail impact, no exhaustive proof of absence of external callers. Preserve exported helper ABI. Starting Count == Compare requires 2^32 positive increments to match; uint32_t elapsed cannot represent that interval. Remove premature UINT32_MAX shortcut and redundant exact-match request. Preserve pending IP7, zero/null behavior and other cause bits. Companion candidate a80029f6266cc641800185edef1c73b113e353de (tree 532c7ec1494a36bc9c6d01484629aa60326ef551) descends from published A3.2 9cf423ed0c00fd901bbd0b66e0c65d5b5dcfbbd4. Mirror existing directed smoke controls; existing ER4.4 clock regression requires 896/896 legacy matches (formerly 888/896) and unchanged 1280 scheduler sequences. No new corpus. Preserve reference and R3000A pins. New changes source-reviewed only; actual hosted execution pending. Keep [REFERENCE] gate. No merge without acceptance and authorization.

## Archived checkpoint (not active instructions)

# Continuation — Selective reference adoption: A3.2

**Active scope:** targeted production instruction corrections, no reference corpus expansion. Read AGENTS.md and docs/emotion-engine-reference-integration.md.

A3.1 accepted at parent be712b1fd8a0750521ac095f5a8f0810a01df474: all 16 workflow conclusions successful. R5900 build and three fast shards in 48329299226 (148396365082/148396365385/148396364986), integration 48329299195, actual REFERENCE consumers Linux 148393102166 and Windows 148393102238 passed, including scalar execution. Optional game matrix skipped. Companion #19 at 032ce77a37fc81ab9fd4dadad7f033d48c5df502 passed standalone 48329373315, including directed COP0 write test and both ELF stride jobs. Only standalone workflow text differed from parent-pinned 09c7d6ed. Context zero discrepancies required by existing regression. Neither PR merged.

A3.2 companion candidate 9cf423ed0c00fd901bbd0b66e0c65d5b5dcfbbd4 (tree 1a74c2b56e4c8dddc01fe856d6ed0c1c282fe701), direct descendant of standalone accepted A3.1. EE-CORE v6.0 p.78 and existing strict-reset masks: Config writable 0x00073007, preserve hardware 0x70000fc0, clear remaining bits. Common masks shared with strict reset, whose fixed value and admission rules are unchanged. Ordinary path retains the raw K0 field even for reserved encodings; no new architectural support or cache behavior claimed. Existing smoke test extended for four defined K0 modes and zero write. Parent mirrors test and updates existing ER4.4 disposition to require 1680 projected matches, zero Context and Config discrepancies, unchanged callback refusals/admissions; no new corpus. R3000A/reference pins unchanged. Same scoped companion and parent draft PRs; keep [REFERENCE] gate. New changes source-reviewed only; hosted validation pending. Do not merge without acceptance and authorization. Gameplay, legacy timer, TLB, privilege and exception changes remain separate.

## Archived checkpoint (not active instructions)

# Continuation — Selective reference adoption: A3.1

**Active scope:** targeted production instruction fixes, no reference corpus expansion. Read AGENTS.md and docs/emotion-engine-reference-integration.md.

A2.1 closed: parent #209 squash merged at 2093528cf188989acb332470dc61ade8886bfb12, tree 428c2085d47f76696f1f9da204a2b71f4abefeec identical to final validated cb5426db. Final 16 workflow conclusions success; R5900 build and all three fast shards, integration and DISCOVERY Linux/Windows passed. Optional game matrix skipped. R5900 #18 merged pin 5dc244aa210d30a94ea09e5d8e52c827fdaa8585, tree identical to previously tested c78408f9. All four retail discovery gains +1425 total; USA full common 15601 modules byte-identical. Gameplay not validated.

A3.1 companion draft R5900 #19, candidate 09c7d6ed4e8c5287bc01db147434c14758dcf4b2 (tree 15c3e3089211cc98fca6326b4b94730163501d25), based on exact merged pin. EE-CORE v6.0 printed p.66: MTC0 Context changes only PTEBase bits 31:23, preserves hardware-owned BadVPN2 bits 22:4, clears low reserved bits. Existing fault commit writes the hardware field directly and remains unchanged. Independently implement masks in common ee_cop0_write helper; no decoder/IR/ABI change or reference source import. Two directed controls in existing COP0 write test; standalone production-only build followed by focused test. Parent mirrors controls and updates existing ER4.4 test to require 1440 projected write matches, zero Context differences, unchanged 240 Config differences, unchanged callback admissions/refusals; no new corpus. R3000A and reference pins unchanged. Select [REFERENCE] for existing disposition regression and normal integrated gates; no extra REFERENCE fixtures. All new changes source-reviewed only; actual hosted tests pending. Do not merge until acceptance and authorization. Config, TLB, privilege, legacy timer and gameplay remain separate.

## Archived checkpoint (not active instructions)

# Continuation — Selective reference adoption: A2.1

**Active scope:** improve production function discovery and targeted
instruction handling. No general reference corpus expansion. Read
AGENTS.md and the active roadmap in docs/emotion-engine-reference-integration.md.

Foundation PR #208 squash-merged at eed664a91c40d71fe8067eb35e73842ffefcb78e
(tree 7e021952db079a5096d07aafd703ee447b2b5c58); executable d3819018 passed
17 workflows. Main still pins R5900 753c30508096dfe64552fef0816338d9b0e0cfe8,
R3000A b9133c7cd7ab4685ccc1c3c8e6f9cf011b708a4c, reference test pin
0a19662eda9a8c9a55a13492f6d331290ee9f537.

A2.1 R5900 PR #18, feature/reference-discovery-adoption, candidate
7e4864a5572b6d502037b5624030356e2bbe0045: recognise a preceding JR RA
when the backward address-taken boundary scan skipped its NOP delay.
Retain previous admission paths and require one executable file-backed
mapping for the new path. Standalone 48318986626 actual build and
directed regression job 148356011682 passed, ELF loader Linux and Windows
jobs 148356012116 and 148356012403 passed.

Local private four-image comparison compiled both production collector
excerpts with GCC 14.2 C++23 -O2 -Wall -Wextra -Wpedantic -Werror, exact
eight pinned decoder/ELF-loader source blobs, both collector excerpt
lengths and FNV32 fingerprints checked. Four distinct original ELF files.
Address-taken admission counts baseline -> candidate: USA 8066 -> 8439
(+373), Europe 8043 -> 8413 (+370), Europe beta 8033 -> 8401 (+368),
Japan 8026 -> 8394 (+368); no lost admissions, 1479 added in aggregate.
These are candidate admissions, NOT full discovered-function increases,
not ownership proof or retail runtime validation. No private binaries,
coordinates or inventories committed.

Parent integration draft uses candidate gitlink 7e4864a5 solely for
validation; main remains unchanged and companion PR #18 remains open.
Mirror only the already-passed directed regression into parent
tests_r5900. Keep normal existing R5900 and integration gates, no
REFERENCE expansion. Obtain exact candidate and baseline recompiler
artifacts; run cold discovery on the four original private images;
compare full entry membership, decoded PCs, owner/block preservation,
new candidate evidence and discovery cost using existing reconciliation.
Review cache policy before production adoption: cache format unchanged,
fresh snapshots required for this comparison; ensure native backend
translation identity includes changed source. Do not merge until
qualification and authorisation. If companion is squash-merged,
repin parent to verified equivalent merged tree and rerun relevant
integration gates. Return to targeted instruction handling after
discovery acceptance.


## A2.1 — Bounded table ownership correction

Parent PR #209 cde7084013877c2e02d06fb5e94846ea50613da3 had 15/16 workflow conclusions success; R5900 48321560817 failed fast-2 exclusively in ee_jump_table_cfg (post-delay table target ownership). Integrated build, fast-0/1, integration and both DISCOVERY jobs passed; recomp_discovery_cache passed. The previously reported 16/17 progress count was superseded by this live workflow inventory. Do not accept the earlier candidate.

Actual hosted baseline/candidate ee_recomp artifacts 16291398935/16294673599, run privately on all four images, reproduced +1425 entries and identical decoded instruction inventories. IR emission limited to one selected function per image; no full IR or gameplay claim.

Companion PR #18 published c78408f9cbca611ab056e54c98873161a905d530 (tree 1feae45edcd3b617230d0ade7f93a2eadd9826bb). Keep legacy admission independent; withhold only new zero-delay entry hypotheses matching any existing bounded absolute/indexed/post-delay table recognition. Scan executable file words at SLTIU anchors; this is exclusion evidence, not proof of table execution. No existing test weakened. Standalone CI now runs the unchanged parent jump-table CFG regression as well as the focused leaf test.

Local source-extracted C++23 comparison compiled with GCC -O2 -Wall -Wextra -Wpedantic -Werror; reconstructed full corrected ee_recomp.cpp verified exact Git blob 8ef4a337b523e82f1c37ad9f246b0c64df38c02e, using existing pinned loader/decoder/analyzer and candidate artifact jump-table recognisers. All four baseline-to-corrected counts unchanged from earlier comparison: USA +360 entries/+2560 owned PCs; Europe retail +357/+2547; Europe beta +354/+2526; Japan +354/+2526. Total +1425 entries, +10159 owned PCs, +2507 block starts; zero loss of entries, decoded PCs, owned PCs, blocks, or owner-PC associations, no new invalid PCs. New candidate full binary and existing synthetic CFG test execution still required in hosted CI. No retail bytes or addresses committed.

Cache audit: native provenance.cpp translation_sources includes src/ee/ee_recomp.cpp in the guest map and ee_recomp binary in host map; matching_sources/verify_shared_source and native preparation/live admission reject differing guest sources. Legacy run_game.py ir_generation_inputs and shared_ee_ir.py matching_sources likewise include the changed source. Do not reuse old translation/known-IR provenance as current. EEIDXC02 standalone snapshots bind ELF identity and format only, not source revision; retain format, explicitly use fresh cold snapshots when changing the discovery policy. Archive prior generated IR rather than silently reuse or mutate it. No cache-format change needed for normal authenticated paths.

Next: run standalone corrected tests, then parent integrated CI on the corrective pin. Re-run actual candidate binary private discovery on all four images, verify existing switch CFG semantics, then request merge authorisation. No general corpus expansion.


## A2.1 final acceptance and merged submodule

Corrected parent b3ff16882da14511367cdd16fa3d39c818e58b87 passed all 16 available workflow conclusions, including actual R5900 build and all three fast shards, integration Linux, DISCOVERY Linux/Windows; optional game matrix skipped. Fast-2 148380813547 passed 73/73, including recomp_discovery_cache and unchanged ee_jump_table_cfg. Corrected artifact 16297027895 was built from exact c78408f9 pin. Private actual binary four-image cold comparison retains all 1425 added entries and 10159 owned PCs, identical decoded inventories, zero lost entries. Full USA baseline/corrected emission 15601/15961 modules, 772283/774843 owned PCs, 158648/159280 block starts, 776393/778953 owner-PC associations. All 15601 common IR modules byte-identical; zero invalid ownership records or lost associations. Single-run wall times 12.76/12.66 seconds, not a benchmark. No gameplay claim.

Owner-authorised R5900 #18 squash merged at 5dc244aa210d30a94ea09e5d8e52c827fdaa8585; merged tree 1feae45edcd3b617230d0ade7f93a2eadd9826bb is identical to tested c78408f9 tree. Repin parent draft #209 to merged revision, retain R3000A and reference pins. Run existing DISCOVERY/baseline/integration gates on final pin before authorised parent squash merge. No additional code or corpus changes. Then choose next demonstrated discovery or instruction gap; no broad qualification.

## Archived foundation checkpoint history (not active instructions)

Read [AGENTS.md](AGENTS.md) and [ER roadmap](docs/emotion-engine-reference-integration.md).
C1–C6 complete; C7/C8 deferred. Active parent PR #208, branch
feature/emotion-engine-reference-integration, baseline main
bf452cab75bc5f739662b04eedc08df737a2cbe6.
R5900 PR #17 independently accepted and squash-merged at
753c30508096dfe64552fef0816338d9b0e0cfe8; exact tested tree and Linux/Windows 16/16 fixtures
in run 48110527654, standalone build passed. Parent candidate pins that
revision; R3000A b9133c7cd7ab4685ccc1c3c8e6f9cf011b708a4c and reference
0a19662eda9a8c9a55a13492f6d331290ee9f537 unchanged.
ER1 and ER2.1–ER2.2 integrated REFERENCE 48111716966 passed 6/6
on Linux and Windows at 4473a122: zero undisposed decoder observations,
8/8 ELF and 8/8 relocation guard cases, zero extended-stride differences.
ER2.3a expands valid ELF metadata and stripped/empty-table comparisons;
new candidate validation and parent baseline/integration remain separate. Verify live
HEAD, exact pins, PR checkpoint and actual executed jobs. Next ER2
format/relocation coverage and disposition review. No licence selection,
vendoring or proprietary fixtures.

ER2.3a REFERENCE 48113144889 passed 48 ELF cases on each platform.
ER2.4a live HEAD 9769791877b1c92af06dc20452ee9f22de8a043f; actual
IOP relocation/ERX REFERENCE 48114245064 passed 7/7 CTests each,
30/30 actual IRX and 2/2 ERX metadata cases. ER2.4b/c published at a4f0af3f:
repeated high groups, ERX projections, standalone fields and optional
relocation table comparisons. New batches require hosted validation. ER3.1a read-only seed/CFG
comparison prepared independently, awaiting ER2 acceptance.
Re-read current HEAD, queue checkpoint, CI logs before publication.

ER2.4b/c REFERENCE 48115872228 passed 7/7 per platform at a4f0af3f,
48 ELF and 110 Sony cases each, zero failures. ER3.1a/b published at 73f39571:
explicit seed/CFG comparisons and syntactic pattern/CFG fixtures.
ER3.1a/b REFERENCE 48117343953 passed 8/8 CTests and 20 discovery
fixtures per platform at 73f39571; all 17 workflows accepted. ER3.2a/b
published at d55ac0db, loaded JALR,
fixed-stride pointer family and guarded table evidence comparisons.
ER3.2a/b REFERENCE 48119024303 passed 8/8 and 48 discovery fixtures
per platform at d55ac0db; all 17 workflows accepted. ER3.3a/b/c
published at 9a80cc51: ET_REL fingerprint/alias,
bounded ET_EXEC linked shape and fixed-anchor incoming call context
comparisons; all 17 workflows accepted at 9a80cc51. ER3.4a published
at 504e3928: 92/92 discovery cases and 8/8 CTests per platform;
all 17 workflows passed. ER3.4b published at 8ed30e15: provenance,
historical ledger adapter and independent reference evidence; hosted
validation passed (92 discovery and 8/8 CTests per platform, all 17
workflows). ER3.4b/c adapter and four-build runner published at 5dfdd9b3;
REFERENCE native tests passed but the PowerShell contract step exited
1 despite 13/13 and 15/15 logged cases; acceptance blocked. Cold snapshot
generation and the Python correction published at ffd3ce2a; 19 local
unittest methods passed (36 case observations). REFERENCE Python 3.12
gates passed on both platforms (92 discovery fixtures, 8 CTests,
19 Python methods); all 17 workflows passed. Actual production cold/full
parity and aggregate review published at 29d5d0ba. REFERENCE
48130183047 both platforms built tools and passed native and Python
regressions, but failed the first real same-image fixture assertion:
sectionless reference seeds only the ELF entry, production also follows
the direct call. Correct exact expected counts (one shared retained,
one mapped production-only), assert provenance and keep full parity
checks. Private-run helper ba347028 retained, six local mocked
orchestration tests passed. Corrective 0844df1a REFERENCE 48132002167
passed both platforms (92 discovery fixtures, 8 CTests, 32 Python
methods, four actual cold snapshot cases, four-build parity and two
invalid-cache refusals); all 17 workflows passed. Private ZIP staging
added with six local synthetic tests and successful actual archive
preflight (four distinct ELF images). Published 9b187384: REFERENCE
48135553662 passed 8 CTests, 92 discovery fixtures, 38 Python methods,
7 actual parity/refusal cases on each platform; all 17 workflows passed.
Actual private four-build cold discovery and reconciliation completed:
62288 production entries, 100079 reference records, 62165 shared retained,
35147 reference-only retained, 2767 reference-only withheld, 123 mapped
production-only (all address-taken); zero shared withheld/conflicting,
reference-only conflicting and production-only unmapped. Exact pinned
reference headers (13/13), production audit translation units (5/5) and
parent reconciliation header verified; locally compiled audit and canonical
CLI, both parser checks passed; 616/616 fields matched independent driver.
No ledger supplied or private inputs committed. ER3.5a residual review
reproduced all 616 aggregate fields. Pointer-only retained 29348
(4324 return, 19359 incomplete, 4926 limit, 739 unresolved); other
retained 5799 (5023 return, 48 incomplete, 710 limit, 18 unresolved);
123 mapped production-only (87 return, 16 incomplete, 16 limit,
4 unresolved; all recognized initial selectors/address-taken).
Optional aggregate-only reviewer compiled locally; four synthetic
contracts passed, actual four-image review complete. New REFERENCE
validation passed at 484d83c2 (REFERENCE 48140442875 both platforms,
all 17 workflows). ER3.5b four private cold reruns matched 616/616
canonical fields; 74 call targets all already decoded, 506 raw JAL
source observations all absent and neither adjacent word decoded.
Added optional aggregate-only prefix reviewer and audit-first wrapper,
13 local synthetic contracts passed; 1026ce76 now passed all 17
workflows, including both actual REFERENCE consumers and baseline/
integration. ER3.5c.1 extends the existing audit-first tool with exact
frame/leaf/tail evidence masks, pointer corroboration, decoded and
adjacent membership and bounded flow partitions. New native headers
compiled locally against 13/13 verified pinned reference header blobs;
plain and mixed synthetic cases passed. 4ef8503c passed all 17
workflows; actual REFERENCE 48145903411 Linux/Windows each passed
8 CTests, 13 direct-call and 10 decoded membership contracts.
ER3.5c.1/c.2 local four-build cold review: positive 5725 (5721 decoded,
4 frame-only absent), pointer-only 29348 (9799 decoded, 19549 absent).
All absent lack adjacent decoded words. Pointer exact masks (all mixed):
array+family 297, array alone 21651, family alone 2612, neither 4788.
Pointer flow totals reproduce ER3.5a. Full production audit, exact entry
membership, stable hashes, six R5900 source blobs verified; standalone
local header harness, not newly extended canonical CLI/wrapper.
Pointer reviewer and native synthetic contract compiled locally;
192 partition cells and 4 exclusion controls passed. New hosted
CLI/wrapper and parser contracts pending.
ER3.5c.4 cache layout resolved by exact pinned source: m_source_value
is uint64_t; each site occupies 32 not 28 bytes. 6734*4 = 26936;
7138856+26936=7165792 exactly matches observed size. Both relevant
R5900 source blobs match the downloaded production artifact. No format
or pin changes. ER3.5c.3 local review of four actual cold snapshots:
123 production-only entries (31/31/31/30), all decoded, all address-taken
with LUI/ADDIU witness only; no raw aligned word or ORI witness. Full
production audit, exact inventory equality and stable ELF/cache hashes;
six pinned production and 13 reference header blobs verified locally.
Exact new source-witness header compiled GCC 14.2 C++23 warnings-as-errors;
32 synthetic combinations passed. Integrated --production-membership
CLI/wrapper and 38 contract observations require hosted validation.
No source-intent or ownership inference. ER3.5c.3 hosted REFERENCE
48150016341 Linux/Windows passed all 38 production residual contracts
and all previous native/adapter/parity checks; integration passed.
R5900 48150016430 build passed, fast shards outstanding at inspection.
ER3.6 exact pinned matcher compiled locally (17 source/dependency blobs
verified); two parsed reports identical, four production audits and
stable ELF/cache hashes checked. Reproduced 44854 shape groups,
5372 all-four groups, 4412 unique non-short base, 1386 raw-exact,
3977 fixed anchors, 249 additional unique non-short context.
Production membership of base groups: 3793 all-four, 612 none,
7 partial (six one, one two); context 217 all-four, 32 none.
Same-image counts independently reproduced; no semantic equivalence
or ownership inference. Overall ER3 accepted at 0057be53: all 17 workflows succeeded,
R5900 build and all three fast shards passed. DOCS gate does not
represent new native execution.
ER4.1a implements the first actual production scalar differential:
ADDU/SUBU, DADDU/DSUBU, AND/OR/XOR/NOR, SLT/SLTU. Local GCC 14.2
strict C++23 compiled the exact four production translation units and
verified all 39 production source/header blobs plus the pinned integer
reference header. 30720 boundary and 30720 random instruction cases,
120 noncanonical zero-storage controls and 27 reference-scope controls
passed. Compare all 32 GPR limbs, HI/LO pairs, SA, exit reason, PC and
single retirement. The CI target links the existing ee_core in the
same production build already used for discovery; hosted integrated
build/execution pending. No duplicate execution engine, production
changes or pin movement. ER4.1a accepted at 831dd506 (all 17 workflows; actual REFERENCE
48152679900 both platforms passed 61440 scalar cases, 120 zero storage
and 27 scope controls). ER4.1b adds actual emitted IR and native execution:
120 fixed instruction/alias fixtures, local Clang 17 O0/O3 host objects
with unchanged production IR, 61440 three-way cases plus 120 storage
controls at each level, 27 reference-only scope controls per run.
Scalar corpus shared, interpreter-only index rotation retained.
No native timing-counter comparison (null runtime). Hosted REFERENCE
48154531986 Linux/Windows both passed interpreter and O0/O3 integrated
tests at be1d3a72; remaining baseline pending at initial inspection.
ER4.1c distinguishes reference decoder recognition from executable
scope. All 29 shift/immediate/trapping arithmetic families recognized
but outside pinned integer candidate execution. 11 families supported
by RAM callback; 198 extra words, 3168 local native/interpreter parity
cases per O0/O3, 288 fallback refusal cases per run; 318 emitted modules
per level. Interpreter-only preservation and all prior scalar tests
passed. No independent architectural result for the new families;
trapping behavior and unsupported RAM paths not qualified. Linux REFERENCE passed; Windows rejected scalar_scope.h C4459
(layouts shadows scalar_corpus::layouts). Rename to scope_layouts;
local strict builds and native O0/O3 regression passed, hosted retry
required. ER4.2a local 64 added canonical HI/LO words (MULT/U, MULT1/U1,
DIV/U, DIV1/U1), reference decoder and specified-field matches; pinned
integer candidate and RAM callback explicitly refuse with preserved
state in 32768 cases. Native O0 and O3 each passed 24576 multiplication,
5364 ordinary division, 2816 observed zero-divisor policy, 12 signed
overflow cases, all GPR limbs and both accumulator banks. Widened
mathematical projection and explicitly scoped edge policies, not a
new independent reference execution model. Previous 318 emitted IR
files byte-identical, prior scalar regressions passed. Local exact
production fixture sources and reused runtime objects; new test
compiled strict C++23. Hosted integration pending. ER4.2b adds 64 canonical MADD/MADDU/
MADD1/MADDU1 and MFHI/MFLO/MTHI/MTLO (both banks) fixture words.
Local strict GCC C++23 fixture and comparison, actual previously
verified production objects, all 382 prior IR modules byte-identical;
64 new unmodified modules compiled Clang O0/O3. Each native run
61440 MAC + 4352 transfer cases passed (7730 unsigned carry-out
observations in modulo-64 projection), all GPR limbs and HI/LO banks
compared. Reference decoder and specified constraints match; integer
candidate and RAM callback refuse all 65792 cases with preservation.
No independent executable HI/LO reference or native timing claims.
Hosted integration pending. Next ER4.3a packed arithmetic/logic
against actual pinned integer candidate.
No ownership changes.
No automatic discovery or ownership changes. Recheck CI and exact queue
before publishing.

ER4.1c correction accepted at fc4174b8 (17/17 workflow conclusions,
REFERENCE both platforms and actual baseline/integration passed).
ER4.2a/b published at 53b40083; hosted acceptance remains pending.
ER4.3a adds 264 packed words covering 22 executable reference selectors;
actual isolated native O0/O3 and callback-only harness pass 528648
cases per run (67584 directed, 67584 random, 264 dirty-zero controls,
393216 exhaustive byte pairs). Native compares both GPR limbs against
the pinned integer candidate; callback refuses with zero retirement.
Five reference headers and 16 production TUs match pinned blobs;
production transitive header identities not separately checked. Prior
446 module regeneration and integrated CMake/hosted tests pending.
710 total integrated fixture modules, no production or pin changes.
Next ER4.3b packed accumulator evidence and execution qualification.

ER4.3b.1 adds 60 canonical packed word multiply/MAC encodings and
extends the integrated fixture to 770 modules. Local isolated GCC14.2
strict harness and actual Clang17 O0/O3 emitted native comparisons
passed 76860 cases per level (61440 directed, 15360 random, 60 dirty
zero); reference/callback refusal preserved state. Native projection
uses source-inspected bank semantics, not executable HI/LO reference.
15 separate historical records per level passed, no new physical
hardware measurements or vendored vectors. Existing state comparison
and signed-word helpers reused. Prior module order retained; full
regeneration and integrated candidate regression pending. No pins
or production code changed. Next ER4.3b.2 halfword accumulators,
then bank transfers/permutations and division policies.

ER4.3b.2 adds 60 canonical halfword multiply/MAC encodings, 830
integrated modules. Local isolated native O0/O3 and callback-only
passed 76860 cases each (61440 directed, 15360 random, 60 dirty zero).
Separate 15 historical vector comparisons per native level passed;
PHMADH/PHMSBH upper words are a scoped implementation policy, not
hardware guarantees. Reference/callback refuse with state preserved.
Earlier emission order retained; full integrated CMake and prior IR
regeneration pending. Production objects reused, no pin or production
changes. Next ER4.3b.3 packed bank transfers and layouts, then division.

ER4.3b.1 accepted at 32a76140 (17/17 workflow conclusions, actual
REFERENCE both platforms, baseline and integration passed). Halfword
batch published at f53901b7, hosted qualification pending. ER4.3b.3
adds 30 bank-transfer/layout encodings (860 integrated modules).
Local isolated GCC14.2 strict harness and actual Clang17 native O0/O3
plus callback-only runs passed 15390 cases each (7680 directed, 7680
random, 30 dirty zero). Full transfers, PMFHL five layouts, PMTHL
preserved upper words. Source-inspected comparator, reference/callback
refusal, not independent HI/LO execution or new hardware evidence.
Prior regeneration and integrated qualification pending. No pins or
production changes. Next ER4.3b.4 packed division and edge policies.

ER4.3b.4 adds 15 packed division encodings, 875 integrated modules.
Local isolated GCC14.2 strict harness and Clang17 actual native O0/O3
plus callback-only passed 7695 cases each (3840 directed, 3840 random,
15 dirty zero). Exact 20520 lane results per native run: 11704
ordinary, 8788 zero-divisor policy, 28 signed-overflow policy.
Reference/callback refusals preserve state; no hardware guarantees
for exceptional operands, no new historical replay. Prior regeneration
and integrated acceptance pending. No pin or production changes.
Next ER4.3c packed execution scope and acceptance review.

ER4.3c local review at 56f90107: exact 10/10 packed test header
blobs, four pinned reference evidence/model blobs; 22/22 executable
packed selectors (2048 selector sweep: 22 completed, 2026 unsupported
with preservation), 19/19 HI/LO names and 5/5 PMFHL layouts.
45 distinct selectors/layouts, 429 packed modules byte-identical
on combined regeneration. Strict combined callback-only and native
O0/O3 runs each passed 705453 packed instruction cases. Earlier
446 scalar IR byte regeneration unavailable; previous hosted tests
separate. Of 61 broader lane records, 39 outside executable model
scope remain explicitly unqualified by this consumer. No production
changes, no whole-MMI or hardware accuracy claim. ER4.3 hosted
acceptance pending actual 48165559650/48165559660/48165559625
results at implementation HEAD. This docs-only checkpoint cannot
qualify code. Next ER4.4a COP0 transfer and register effects,
then TLB fields and exception transitions.

ER4.3 implementation accepted at 56f90107 (17/17 workflow conclusions,
actual REFERENCE Linux/Windows, baseline build and all three fast shards,
integration passed). ER4.4a.1 adds 42 canonical ordinary MFC0/MTC0 words,
917 integrated modules. Local strict GCC14.2 fixture/harness, actual
Clang17 O0/O3 and callback-only runs each passed 3360 disposition
cases: 1680 read projections, 1200 write projection matches, 240
Context and 240 Config differences (raw assignment vs reference
field masks). Explicit discrepancy counters, not parity claims.
Callback 1440 executed and 1920 refused with preservation. Exact two
pinned reference model and three production source identities verified.
No production edits or pin movement; integrated acceptance pending.
Next ER4.4a.2 Count/Compare clock advance, specialized transfer scope,
TLB and exception transitions; preserve Context/Config discrepancy
records until correction explicitly reviewed.

ER4.4a.2 actual scheduler-backed Count/Compare API: 1280 reference
advance/acknowledgement sequences pass, both unavailable and monotonic
guards pass. Legacy ee_timer_tick: 888/896 matches; eight early-IP7
differences at initial Count==Compare, clear IP7, elapsed UINT32_MAX.
Local strict GCC14.2 isolated callback-only and retained native O0/O3
COP0 harnesses passed exact counts and previous 3360 transfer cases;
real scheduler/exceptions source and two headers verified at pin,
reference register-effects header verified. Runtime API tests repeated
in three configurations, not newly emitted IR. No new module, no
production or pin changes. Integrated qualification pending. Next
ER4.4a.3 specialized COP0 transfer classification and runtime effects;
retain Context/Config and legacy timer discrepancy dispositions.

ER4.4a.1 Windows C4459 corrected in 5720e4d6 (edges -> cop0_edges);
previous Linux REFERENCE, baseline and integration passed. Correction
published independently; MSVC retry pending. ER4.4a.2 queued on
corrected parent. ER4.4a.3 adds 60 canonical specialized COP0 words,
24 admitted native modules (941 integrated total). Strict local
callback-only and O0/O3 passed 480 classified cases each, including
48 debug selector-zero storage cases, 288 unsupported debug cases,
144 inactive performance transfers and 480 callback refusals.
192 native executions per level; 48 active counter projections only.
Initial emitter stopped at unsupported debug selector, then retained
refusal coverage without emitting unsupported words. No debug-bank,
active event timing or privilege qualification. No pin/production
changes. Next ER4.4b TLB field operations and exception transitions.

ER4.4b.1 local strict GCC C++23 (-Wshadow) isolated callback-only
and retained O0/O3 harnesses pass 504 actual TLBWI/TLBR pairs:
144 canonical matches, 216 VPN differences, 252 Global differences,
108 overlap, 360 distinct discrepancies; raw readback preserved.
Five refusal controls pass. All four TLB opcodes decoder UNSUPPORTED;
initial emitter refusal respected, no new native modules, four native
entry absence checks per level using retained specialized table.
Exact reference TLB-fields and production TLB header blobs match.
No hardware, scratchpad or native TLB execution claim. Integrated
candidate validation pending, 941 modules unchanged, no pin or
production changes. Next ER4.4b.2 complete-snapshot TLBP.

ER4.4b.2 complete 48-slot probe snapshots, actual production table
probe and TLBP callback: 16128 cases (3360 hits, 9408 misses,
3360 multiple-match policy observations). Defined Index bits agree;
reference multiple Index unspecified, production first matching slot,
detailed lookup reports MULTIPLE_MATCHES. All raw slot fields retained,
four reference-only unspecified controls and null-output guard pass.
Strict isolated callback-only/retained O0/O3 each passed final counts;
no native TLB execution, no new hardware evidence, 941 modules
unchanged. Exact three source/model blobs verified, other transitive
headers not independently reverified. No production or pin changes.
Integrated acceptance pending. Next ER4.4b.3 mapped lookup/fault
classification, then exception transitions.

1708de46 accepted (17/17 workflow conclusions, actual REFERENCE
both platforms, baseline build/three shards and integration passed).
ER4.4b.3 direct ordinary mapped lookup and legacy translate:
32256 defined cases pass (7560 translated, 12096 refill, 10080
invalid, 2520 modified); 28 overlapping legacy-first-slot and 20
reserved-cache legacy-acceptance policies separately classified.
Two guards pass. Strict local callback-only/retained O0/O3 each
passed exact counts. Exact three source/model header hashes verified,
other transitive headers not independently reverified. No guest
routing, scratchpad, native TLB execution, hardware or exception
delivery claim. No pin/production changes, 941 native modules.
Next ER4.4c defined exception entry/restart/ERET transitions.

ER4.4c.1 actual Level-1 entry helper vs pinned reference: 592 cases,
464 matches, 32 invalid-TLB vector differences, 96 Cause.CE
differences. Recognized events only, ERL clear, prior CE zero.
Actual return helper and native ERET O0/O3 32 cases each, 32 RAM
callback refusals. One canonical ERET module at 941 (942 total).
Strict GCC C++23 isolated harness with -Wshadow, unmodified Clang17
O0/O3 IR, all exact disposition counts pass in all three configurations.
Two source/model blobs verified, other transitive headers not
independently reverified. No hardware, delivery/timing, Level-2 or
production changes. Integrated candidate regression pending.
Next ER4.4c.2 IRQ eligibility and recognized address fault projection,
then Level-2 scoped transitions.

ER4.4c.2 direct IRQ eligibility sweep 1048576 cases, actual check
148 entries/3948 refusals. 3584 address-fault plans, 112 actual
strict boundary commits, 112 unsafe-boundary refusals all pass.
Strict path distinguishes refill/invalid vectors correctly and
projects defined Context/EntryHi/BadVAddr; prior legacy helper
discrepancy remains separate. Null CPU and modified-load guards pass.
Actual strict isolated callback-only and retained ERET O0/O3
harnesses each passed counts and prior exception regression.
Six exact source/model identities verified; other transitive headers
not independently reverified. No new native modules (942), no
production or pin changes. Integrated candidate validation pending.
No real clock/device delivery, rollback or hardware claim.
Next ER4.4c.3 Level-2 scoped transitions and reset projections.

ER4.4c.3 local Level-2: 256 counter entry projections, 64 recognition
cases, 96 actual synthetic-prefix commits and 576 refusal controls;
512 reference-only NMI/debug projections and 768 ERL refusals.
Strict GCC C++23 callback-only and retained ERET O0/O3 each passed
all counts and previous fault regression. Separate isolated reset
prefix known CPU fields match reference; existing strict reset header
-Wshadow issue (half) prevents inclusion in integrated candidate.
Reset compiled with normal warnings-as-errors, no production changes;
local-only, PCCR/BPC and live reset unqualified. Five pinned
source/model blobs verified, other transitive headers not independently
reverified. 942 modules unchanged, no pin changes, integrated
qualification pending. Next ER4.4 scope review including deferred
Random, scratchpad/routing, reset/event delivery, then ER4.5 COP1.

ER4.4c.1/c.2 accepted at 46f72120 (17/17 workflows, actual REFERENCE
both platforms, baseline build/three shards and integration passed).
Level-2 3e90b21b published; new hosted acceptance pending.
ER4.4d local review: 12/12 published COP0 header blobs and 7/7
pinned reference source blobs match. 67 COP0/ERET IR modules
regenerate byte-identically; combined strict callback-only/O0/O3
all nine COP0 groups pass exact counts. 64/64 source-derived
performance selector inventory identities match actual production
API. Two additional EI/DI emitted modules (942/943) compiled
Clang17 O0/O3; strict isolated harness each passes 192 dispositions
(184 reference matches, eight privilege-dependent EIE differences,
192 RAM callback refusals). Native verifies unconditional EIE
policy; callback-only projection counts are not native execution.
Eight scoped discrepancy groups and residual model gaps recorded
in roadmap; not whole-COP0 or hardware acceptance. 944 candidate
modules, no production/pin changes. Full integrated qualification
pending. Next ER4.5a COP1 transfer/control/raw-word comparisons
using pinned cop1_execution.hpp and fpu_candidate.hpp.

ER4.4c.3 accepted at 3e90b21b (17/17 workflows, actual both
REFERENCE platforms, baseline build/three shards and integration).
ER4.4d c3963e48 published, hosted acceptance pending. ER4.5a.1
210 COP1 transfer words x 16 raw values: 432 canonical reference
cases, 1440 CFC1 read alias cases, 48 CTC1 FCR0 read-only cases,
1440 unsupported CTC1 cases. All 3360 callback refusal checks
and ten reference/decoder controls pass. Actual 120 emitted IR
modules compiled unchanged Clang17 O0/O3; strict isolated GCC
C++23 callback-only and both native configurations pass exact
counts (1920 native executions per level). Canonical revision 0x30,
usable context; aliases/read-only policy separate from reference,
no new hardware evidence. Candidate 1064 native modules, no
production/pin changes; integrated regression and full transitive
verification pending. Next ER4.5a.2 raw unary/min/max and comparison
condition/flag effects, followed by conversion/arithmetic/ACC.

ER4.5a.2 candidate adds 40 canonical ABS/MOV/NEG, MIN/MAX and
C.F/EQ/LT/LE words after the existing 1064 modules (1104 total).
Six FCR31 backing patterns, 16 raw operands, FPR0 and source/destination
aliases; both ACC latch states. Expected counts per harness: 768 unary,
10368 MIN/MAX, 12544 comparison canonical reference projections;
11840 noncanonical storage policies, 35520 RAM refusals, 56 controls.
MIN/MAX raw ordering differs from exponent-zero-normalized comparison
ordering by design; MIN/MAX remains a numerical candidate on noncanonical
zero words. Production preserves reserved FCSR backing bits, unlike the
reference normalized readback; explicitly separate those cases and verify
normalized readback without counting raw-storage parity. Native O0/O3
each require 23680 canonical and 11840 storage-policy executions.
Source reviewed; full local build unavailable, candidate not executed.
No production edits or pin changes. Next ER4.5a.3 conversions.

ER4.5a.3 candidate adds CVT.S.W/CVT.W.S with five canonical layouts
and one ignored-FT production alias per direction (12 new modules,
1116 total). Signed integer power boundaries and deterministic words
(576 observations, duplicates retained); all 256 float exponent
fields, both signs and eight fractions (4096 words). Four canonical
and two noncanonical FCSR backing patterns. Expected per configuration:
11520 CVT.S.W and 81920 CVT.W.S canonical comparisons, 46720 canonical
encoding/raw storage policies, 18688 ignored-FT aliases on canonical
storage, 9344 combined alias/raw storage policies, 168192 callback
refusals and 12 usability controls. Native O0/O3 each require all
168192 executions. Alias reference refusal explicitly checked for each
case; canonical result only is used as production alias projection.
Both conversions preserve raw FCSR while the reference returns
normalized readback. Reference primary-manual audit records historical
21 CVT.S.W truncation observations (17/21 nearest-even); not new
hardware evidence. CVT.W.S saturates by sign for exponent >157.
No production or dependency changes. Source review and mechanical
inventory count only; full local compile/native execution unavailable,
hosted validation pending. Next ER4.5b ADD/SUB/MUL.

ER4.5b.1 separates ADD/SUB from the asymmetric MUL primitive.
46 directed operand pairs, both operations (92 distinct observations),
six layouts including equal-source FPR0, four canonical FCR31 states,
12 new native modules (1128 total). Exact production ADD helper Git
blob 1aaf7a808aced6a7042f52c15169e4caa417ca9d verified locally;
extracted unchanged LLVM helper with a small result wrapper compiled
Clang17 O0/O3; 92/92 results including cause bits identical per level.
Independent source-derived Python projection of reference unpack,
align, add and pack predicts 69 agreements, 21 one-ULP alignment
differences and two cancellation-underflow differences. Not local
execution of the reference or full emitted guest modules. Explicit
23-row exact ledger checks the actual reference result and expected
production result separately; any new difference fails. Underflow
retains normalized fraction in production, mathematical candidate
flushes to signed zero; cause flags agree in isolated projection.
Expected integrated counts: ADD 784 match/140 alignment/20 underflow;
SUB 644/280/20; 1888 RAM refusals and 12 usability controls per harness.
Native O0/O3 each require all 1888 cases, 1428 matching and 460
explicit numerical differences. No new hardware evidence, no production
or pin changes. Integrated execution pending. Next ER4.5b.2 MUL.S.

ER4.5b.2 MUL.S: six new native fixtures, 1134 total. Production
helper e358f0cd33d9ef4df1000cb0e1c7b12497f5a4d7: exact extracted
7088-byte IR checked against pinned source length and FNV-1a64
077d527c10efff3a; small wrapper compiled Clang17 O0/O3. All 53
directed ordered operand pairs agree between optimization levels,
including cause bits. Source-derived integer mathematical projection
47 matches, six exact one-ULP differences, all with matching causes;
six unordered pairs exhibit production operand-order asymmetry
(12 ordered observations). Four additional asymmetry discriminators
selected by fixed-seed search, not a random accuracy sample.
Both signs, zeros/subnormals, exponent-255 finite values,
overflow/saturation and underflow tested. Exact per-row reference,
production and cause expectations; reverse-pair inventory static
assertion. Expected integrated counts 968 matches/120 exact differences,
104 overflow and 104 underflow cases (subsets), 1088 callback refusals,
six usability controls and 1088 native executions per level.
No new hardware observations; local source projection is not execution
of the independent reference, full guest modules not locally run.
No production edits or dependency movement. Next ER4.5c DIV/SQRT/RSQRT.

ER4.5c.1 DIV.S: six appended native fixtures, 1140 total.
Pinned helper a50c0507889cdf838420d914a1c6a9cd222dcb9f, extracted
radix-step and quotient IR 3981 bytes, FNV-1a64 9b819ede3828d026,
matched fetched source and compiled Clang17 O0/O3 with small wrapper.
45 ordered pairs: both native helper levels agree on every result
word; independent source-derived mathematical quotient projection
34 matches and 11 one-ULP differences (eight deliberately selected
by fixed-seed search; not representative accuracy sampling). All
12 exponent-zero divisor results agree; six invalid zero/zero and
six divide-by-zero cases. I/D cause/sticky policy source-reviewed,
not executed by isolated quotient wrapper. Signed zeros/subnormals,
finite exponent-255, saturation and flush included. Exact per-row
reference/production/cause expectations; integrated flags check
preserves O/U, condition and sticky bits. Expected per harness
708 matches, 220 quotient differences, 120 divide-zero and 128
invalid subsets, 928 RAM refusals, six usability controls, 928
native executions per level. No full local reference execution or
guest module execution; integrated validation pending. No production
changes, hardware claims or pin changes. Next ER4.5c.2 SQRT.S.

ER4.5c.2 SQRT.S: six native modules, 1146 total. Exact pinned
radix-step/root IR a50c0507889cdf838420d914a1c6a9cd222dcb9f,
3214 bytes, FNV-1a64 69905c3a255cf956, locally compiled Clang17 O0/O3.
86 unique input words, all root outputs identical between levels:
70 directed boundary inputs (signs, zero/subnormal, exponent parity,
finite exponent 255) plus eight deterministic precision discriminators
with both signs. Independent integer square-root mathematical projection
matches 70 result words; 16 one-ULP differences. Three negative
exponent-zero inputs match result +0 but differ in invalid cause:
production sets I/SI from raw sign, reference flushes before sign.
67 full projected agreements, 16 precision and three flag-policy
differences, not representative accuracy sampling. Flag policy
source-reviewed, not executed by local root-only wrapper. Five
canonical register layouts, including FT=0 and FT=FD, and one
production ignored-FS encoding alias explicitly rejected by reference;
canonical projection tested separately. Four canonical FCR31 states.
Expected per harness canonical 1340 match/320 precision/60 invalid,
alias projection 268/64/12, 2064 refusals, six usability controls,
2064 native executions per level. Exact separate result/cause ledger;
no tolerance or wildcard. No full local guest/reference execution,
no new hardware evidence or production changes. Next ER4.5c.3 RSQRT.S.

ER4.5c.3 RSQRT.S: six native modules appended (1152 total).
Complete pinned signed-digit IR a50c0507889cdf838420d914a1c6a9cd222dcb9f,
5843 bytes FNV-1a64 7e0f7e1aaf38779f, reconstructed and checked
against fetched source. Clang17 O0/O3 wrapper execution agrees
on all 56 ordered pairs. Independent integer mathematical staged
root/quotient projection and source-reviewed causes classify 25
full matches, 11 one-ULP differences (eight selected deterministically),
20 flag-only differences and zero combined differences. All 24
exponent-zero divisor result words agree: numerator sign determines
saturation; reference raises D always, production raises I for zero/zero
and I+D for nonzero numerator and negative exponent-zero divisor.
Separate exact production/reference cause ledger. Expected six-layout
four-FCSR-state execution counts: 520 match, 220 precision, 416 flag
policy, zero combined; production cause subsets none/D/I/I+D =
536/80/460/80. 1156 RAM refusals, six usability controls, 1156 native
executions per level. No new hardware evidence or local complete
guest/reference execution; isolated helper executes results only,
not FCSR updates. No production edits or dependency pin changes.
Next ER4.5d ACC operations, split by primitive and MAC.

ER4.5d.1 ADDA/SUBA/MULA reuses the accepted ordered ADD/SUB
and MUL primitive corpora and exact numerical difference ledgers;
production shares identical arithmetic helpers and O/U flag handling
but writes ACC and replaces the independent overflow latch instead of
writing FD. The pinned reference similarly writes ACC and replaces
an explicitly present latch. Five canonical layouts (including FPR0
and FPR31 equal-source) and one nonzero-FD production alias per
operation; reference rejection checked without mutation before
canonical projection. Reference FPR primitive retirement independently
checks destination routing and unchanged ACC/latch; exact directed
differences retained. Four canonical FCSR values, three prior ACC
words (finite and signed maximum), both prior latch states independently
crossed, unrelated FPR/GPR/COP0/HI/LO/SA backing preserved. Expected
per harness canonical match/difference ADD 3024/576, SUB 2520/1080,
MUL 3720/432; separate ignored-FD alias match/difference 912/192,
744/360, 1128/144. 14832 callback refusals and native cases per
optimization level, 18 usability controls, all four prior/new latch
transitions required, symmetric prior-latch counts and a finite
maximum result with clear latch required. 18 new native modules,
1170 total. Reuse previously hosted-qualified arithmetic evidence;
new corpus inventory mechanically checked from exact pinned source
rows. No new local C++ build or integrated execution; no production
changes, dependency movement or hardware claims. Next ER4.5d.2
MADD/MSUB with independent prior ACC latch and product overflow priority.

ER4.5d.2 MADD/MSUB: 40 directed product/ACC/latch scenarios each
for two operations, six destination/source layouts and four canonical
FCSR states. Exact source-derived staged projections: reuse accepted
MUL result/cause rows, cross-check mathematical unpack/align/pack
and production one-guard-bit ADD projections against all 92 accepted
ADD/SUB cases, plus mathematical MUL against 53 accepted rows.
Separate product-overflow priority, latched ACC priority, non-fused
sum, intermediate underflow sticky, and numerical/flag differences.
ACC and explicit prior latch preserved for FPR destination. Twelve
reference unusable and twelve inconsistent-latch refusal controls;
nonmaximum ACC with set latch is outside the reference contract,
not a production execution claim. Expected MADD match/precision/
flags/combined 708/144/0/0; MSUB 684/168/0/0;
1704 RAM refusals and native cases per level, 128 product
underflow sticky-only cases. Projected priority subsets product
overflow without/with prior latch, prior latch alone, ordinary sum:
80/80/256/1288. Twelve new modules, 1182 total. Source-derived
projection and mechanical inventory checks only; new local C++,
MAC helper and integrated execution not run. No production edits,
hardware claims or pin changes. Next ER4.5d.3 MADDA/MSUBA.

ER4.5d.3 MADDA/MSUBA reuses the hosted-qualified 80 exact MAC
rows (REFERENCE 48188114861, actual 1704 FPR MAC cases per
optimization level on Linux and Windows) and the six ACC layouts
from accepted ER4.5d.1. Five canonical layouts and one ignored-FD
production alias per operation. Independent reference FPR probe
checks identical result and flags, preserved probe ACC/latch,
and preservation of every ACC-destination FPR backing slot.
Check alias refusal before canonical projection; separately check
unusable and inconsistent-latch refusal (canonical word). Exact
numerical, cause, sticky and new latch expectations independently
asserted against native output. Mechanical enumeration of accepted
ledger: MADDA canonical match/precision 492/92, alias 132/28;
MSUBA canonical 472/112, alias 128/32; no expected flag differences.
1488 cases/refusals per harness and native level, 12 usability
controls, 12 inconsistent-latch controls, 320 alias rejection checks.
Latch transition 00/01/10/11 = 1072/128/0/288, sticky-only
canonical/alias 88/24, finite maximum without overflow 80/16.
Twelve new native modules, 1194 total. Source review and mechanical
enumeration only; no new local C++ build or integrated execution.
No production changes, hardware claim or pin changes. Next
ER4.5d.4 chained ACC operations and cached register/latch state.

ER4.5d.4 chained ACC/FPR execution: six directed chains, 25
independently emitted prefixes, each using the real decoder,
function analyzer and CFG builder, preserving the single-word
fixture lookup. Each prefix executes from the original state as one
native function (not sequential dispatcher calls); check dispatch
PC and full existing COP1/COP0/GPR/HI/LO/SA backing comparison.
Use explicit per-step ACC/FPR word, cause and intermediate sticky
expectations and compare against independent canonical reference
retirement. Cases cover new FPR-to-ACC dependency, cached ACC/latch,
opposite product-overflow priority, incoming saturated latch,
primitive latch reset, finite maximum without latch, FPR0 overlap,
and a real integer NOP cache invalidation barrier. The NOP has
scoped no-state-change expectation, not COP1 reference retirement.
Four canonical FCSR inputs per chain; expected 100 prefix checks,
96 COP1 reference steps, four NOP controls, 100 native prefix
calls per optimization level, 260 cumulative guest instructions
across the prefix calls. Twenty-five appended modules, 1219 total.
Source review and inventory arithmetic only; new integrated
C++/CFG/native execution not locally run. No production changes,
pin changes or hardware claims. Next ER4.5e flags/branches and
remaining scoped COP1 controls.

ER4.5e.1 FCSR mixed-operation chains: four six-instruction chains,
24 independent real CFG prefixes (1243 modules total), six initial
FCSR words (four canonical and two intentionally raw backing states).
Cover O/U and I/D cause independence, sticky retention, condition
replacement, CFC1 GPR observation, CTC1 normalized write including
GPR0, and reserved backing preservation until CTC1. Explicit per-step
raw masks/result words independent of reference retirement. Compare
normalized reference readback and exact production storage separately;
ACC/latch and unrelated state preserved. Expected 144 prefix checks,
48 CFC1 reads, 18 CTC1 writes, 30 raw-storage differences, 144 native
calls and 504 cumulative guest slots per native level. Reuses actual
emitter and separate prefix lookup. Source review and mechanical
counts only; no new integrated execution, production edits, hardware
claim or pin changes. Next ER4.5e.2 COP1 branches/delay slots.

ER4.5e.2 COP1 branches: four BC1 selectors, eight signed displacement
boundaries, four aligned PCs (including 32-bit wrap), four canonical
FCSR words: 512 decoder/reference boundary observations, 40 reserved,
unusable, unaligned and nested-delay scope controls. Actual native
fixtures: all four selectors, no prelude or C.F/C.EQ condition
replacement, MOV.S or CTC1 delay slot, forward/backward external
targets; 48 real CFG modules, 1291 total. CTC1 deliberately reverses
the pre-slot FCC0 so successor must use the sampled branch condition;
MOV.S visibly overwrites an independent FPR backing slot. 192
expected cases per level, 96 taken/96 not taken, 144 executed delay
slots/48 annulled, 72 condition-changing executed slots. Independent
reference branch boundary followed by separate slot retirement only
when required; exact successor and full state compared at native
dispatch. No nested-branch hardware claim or RAM callback parity.
Source review and mechanical enumeration only; new integrated build
and execution pending. No production edits or pin changes. Next
ER4.5e.3 historical numerical evidence and remaining scope controls.

Historical structural cleanup checkpoints follow (not active tasks).

---

# Continuation — C++23 structural refactor

Repository: https://github.com/twist84/MIPS-To-LLVM-IR-To-C
PR: #207; branch: `feature/cpp23-structural-cleanup`; baseline main `6cb1b5f`.

Read [AGENTS.md](AGENTS.md), [structural roadmap](docs/cpp23-structural-refactor.md)
and the active PR. Verify live HEAD, submodule pins and actual CI jobs.
Prior Python migration acceptance remains in [refactor roadmap](docs/native-backend-refactor.md)
and [history](docs/native-backend-refactor-history.md).

## Current checkpoint

C1.1–C1.4 individually accepted (15/15 BACKEND jobs each):
- a5d7d16: 47932892528
- 0612d04: 47934844665
- a105f81: 47936426459
- 0860c50: 47938520222

C1.5–C1.8 collectively accepted at 04574e76ce96b07a7681081da4adc21af1bc5335:
[BACKEND 47941109657](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47941109657)
passed 15/15 actual jobs, including all Windows/Linux fixture shards.
No separate intermediate acceptance is claimed.

C1.9a e7c6f11: cache-miss request/response and journal publication.
C1.9b 64bac88: staged AOT miss and ordered replacement receipt source.
C1.9c 23885d7: ordinary ORC miss staging, retained lift and typed progress.
C1.9d 49137d2: ordinary ORC acknowledgement collection.
C1.9a–d collectively accepted at `49137d244544eb7af453c036b2c9f8b234aaba0a`:
[BACKEND 47942734390](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47942734390),
15/15 actual jobs passed, including every Windows and Linux fixture shard.
No separate intermediate acceptance is claimed.

C1.9e separates ordinary discovery guards, ownership and journal setup.
C1.9f separates closing patch/cache validation and session receipt publication.
C1.9g moves typed admission into native_session_admission.cpp.
C1.9h separates discovery protocol and authenticated state into native_session_discovery.cpp.
C1.9i separates finalisation into native_session_finalisation.cpp and completes
its private discovery record validator declaration.
C1.9j separates process request construction and ORC object cache setup/validation.
C1.9e–j collectively accepted at 859d367d135ac84444732b47e8a6fdc8e7f068ef:
[BACKEND 47944495519](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47944495519),
15/15 actual jobs passed; no separate intermediate acceptance claimed.
C1.9k separates authenticated patch-session preparation and combined RAM validation.
C1.9l separates scheduled/live patch control preparation and acknowledgement collection.
C1.9k–l collectively accepted at `2241684f13a2d29db349496af5f7ef6d6244e28c`:
[BACKEND 48018175878](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48018175878),
15/15 actual jobs passed, including every Windows and Linux fixture shard.
No separate intermediate acceptance is claimed.

C1.10a separates Direct diagnostic output publication into direct_outputs.cpp.
C1.10b separates the immutable Direct option catalogue.
C1.11a separates historical IR backup inventory and staging.
C1.11b separates matched module and generation inventory verification.
C1.11c separates incremental proof storage and batch verification.
C1.10c moves Direct argument encoding/defaults/settings adaptation into direct_options.cpp.
C1.10a–c/C1.11a–c collectively accepted at `2cba50a14b69c9396dbb9b3da188a97b18a632fa`:
[BACKEND 48019763169](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48019763169),
15/15 actual jobs passed, including every Windows and Linux fixture shard.
No separate intermediate acceptance is claimed.
C1.10d separates Direct preparation planning into direct_preparation.cpp.
C1.11d separates individual file authentication and NTFS observation into inventory_file.cpp;
private inventory_hash.h shares the unchanged file/handle/receipt SHA-256 provider.
C1.12a separates authenticated patch-stage cache operations into native_patch_stage.cpp.
C1.12b separates live patch ownership and group planning into native_patch_live.cpp.
C1.12c separates raw and paired patch lift execution and publication into native_patch_lift.cpp.
C1.13 separates typed native replay request decoding into session_request.cpp.
C1.14 separates sparse patch ownership certification into native_patch_ownership.cpp.
C1.10d/C1.11d/C1.12a–c/C1.13–14 collectively accepted at `6887d1d9cdfcd7e75699ee393fae6b4ddf1751d9`:
[BACKEND 48021528346](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48021528346),
15/15 actual jobs passed, including every Windows and Linux fixture shard.
No separate intermediate acceptance is claimed.
C1 scoped decomposition is complete; CLI/launcher/lifting responsibilities remain in C3–C5.
C2.1: consolidate 29 identical require definitions into backend_detail.h (four commits).
C2.2a–b: share ten UTF-8 encoders with distinct native/generic/preferred policies.
C2.1/C2.2a–b collectively accepted at `4960ee13dd7f5b1a43f0d05d40b0a12afa99640d`:
[BACKEND 48023127949](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48023127949),
15/15 actual jobs passed; no individual intermediate acceptance claimed.
C2.3a shares ten exact UTF-8 decoding sites in backend implementation files
and private headers; C2.3b shares the three equivalent CLI conversion sites.
Caller-specific empty/NUL rejection, diagnostics and validation order remain.
C2.3a–b collectively accepted at `446fb7fc35d880cfde5849298da09cd016fd9026`:
[BACKEND 48024816597](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48024816597),
15/15 actual jobs passed; no individual intermediate acceptance claimed.
C2.3c (91eb5c29): two remaining exact path conversion sites.
C2.4a (4ff802a9): four equivalent ASCII trimming bodies.
C2.3d (15ed1f61): consolidate byte-wise decoding without typed aliasing.
C2.3e (d9bf325a): nine iterator-based path encoders.
C2.4b (b1f8960d): focused UTF-8 and trim regression fixture.
C2.5a (f8a56a20): equivalent lexical containment and presence predicates.
C2.6a (431e55d4): five identical indented JSON receipt writers.
The private utility test also covers lexical boundaries and ordinary presence.
C2.3c–e/C2.4a–b/C2.5a/C2.6a collectively accepted at
`e37b282a838acbf3e321a65a103a137c9e0ed61f`:
[BACKEND 48026868604](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48026868604),
15/15 actual jobs passed, including every Windows/Linux fixture shard.
No separate intermediate acceptance is claimed.
C2.6b (62e6247a): fourteen explicitly closed transactional JSON writers.
C2.7a (bdb0e66c): four identical one-shot text digest bodies.
C2.7b (39dbaa98, 4c42c161): eight authenticated diagnostic input snapshots.
C2.8a (e593cafa): pass existing live control state to acknowledgement collector.
C2.8b (7c640000, f95ea952): retain typed patch-stage state through closing validation.
C2.7c (8c1716d0, c4df2bc2): common one-shot byte/text SHA-256 and independent
known-answer vectors, including embedded zero and high bytes.
C2.6b/C2.7a–c/C2.8a–b collectively accepted at
`094d2d1204ffc67b5a40112ad4d7d1613ddec4be`:
[BACKEND 48028711894](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48028711894),
15/15 actual jobs passed; no separate intermediate acceptance claimed.
C2.8c (fc16852d, 51fd7e32): borrow the eight common immutable generation inputs
in four session helpers; keep original/canonical ELF spelling explicit.
C2.8d (d9a4cb4a): retain admitted patch selection for preparation and
stopped validation, and use named live-control state in its producer.
C2.8c–d collectively accepted at `f9da4991e3219203c0285dbfdcdaa51069b5d360`:
[BACKEND 48031609841](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48031609841),
15/15 actual jobs passed. C1 and C2 are complete within scope.
C3.1–4 (2323bc31, 5d779149, 502ff78b, a49d2bd6): LLVM CLI handlers,
command arity/refusal and Unicode diagnostic fixtures; all 22 guards/order
and 21 moved bodies checked against original (indentation only).
C3.5 (489fe712): seven typed numeric limit domains at 26 call sites.
C3.6–7 (19efc842, c465fca9): standalone CLI diagnostics, maintenance,
session and patch handlers. All 46 guards/order and 46 moved bodies checked,
with original arity/usage preamble unchanged. Default boot resolver moved.
C3.1–7 collectively accepted at `7244969b54ba19941ba7cc1829c73abd5ec91f0c`:
[BACKEND 48033579046](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48033579046),
15/15 actual jobs passed.
C3.8 (9d723f07): archive recovery and observation separated from dispatch.
C3.9–10 (d97d150a, b412f59b): share exact decimal/decimal-or-hex parsing,
preserve distinct bounded/rank/profile/argument encoding policies.
C3.11–12 (f4cfc46a, 291caeae): eight argument-list collectors and parser
boundary/refusal/Unicode regression tests in private utility fixture.
C3.13 (a71a20f2): direct and configured disc replay share named borrowed
native arguments; no reconstructed argv or recursive dispatch. Existing
configured execution fixture extended with direct/configured profile,
worker and budget refusal parity in both output modes.
C3.8–13 collectively accepted at `2a57ef0740865fcfe15ace41c4c81609a19d0618`:
[BACKEND 48035538248](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48035538248),
15/15 actual jobs passed. C3 is complete within scope.
C4.1 (a1b295d3): extract launcher drawing, fonts, DPI and hover helpers.
C4.2 (fc0aebf1): separate 47 launcher methods into six translation units,
keeping a single owner and member order; main body unchanged.
C4.1–2 BACKEND at `377a7453c4d1074299b3a6afe67fbe002eaffa10`:
[48037624129](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48037624129),
15/15 actual jobs passed. GPU [48037624109](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48037624109)
built the unified Windows host successfully but failed the production
source assertion `"launcher-catalogue"` because it inspected only main.cpp.
Production replay and protocol tests did not complete; no full C4 acceptance.
C4.3 (8ec8ebca): four process-completion handlers, unchanged poll priority.
C4.4 (e32370db): scoped Direct request enum.
C4.5 (36c6e711): named launch options and typed scrollbar axes.
C4.6 (09380b18): grouped output and published presentation state.
C4.7 (2657184f): preserve all required/forbidden production source checks
across launcher implementation/header files; run guard before host build
and again in production smoke. No runtime assertion removed.
C4.1–7 collectively accepted for hosted validation at
`d8b0c8462871779f84ed920827fe57e22ce21b8c`:
[BACKEND 48039402217](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48039402217),
15/15 actual jobs passed; [GPU 48039402317](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48039402317),
2/2 actual jobs passed, including early source guard, unified Windows
build, cold/warm production replay, protocol and transport tests.
C4.8 (24f4a279): narrow launcher private header dependencies.
C4.9 (5e7c2c84): share exact native UTF-8 path encoder.
C4.10 (1ea0b6e1): Direct argv settings codec and protocol boundary tests.
C4.11 (dcf8fc0d): typed eight navigation identities.
C4.12 (73aa20c8): group eleven contiguous Direct state fields.
C4.13 (b39617d4): hide mutable drawing globals, retain frame and font lifetime.
Final scoped C4 batch requires fresh BACKEND and GPU validation. On success
record C4 hosted acceptance and begin C5: inventory common IR lifting and
LLVM-to-C sources, identify cohesive lowering, emission and shared
utility responsibilities; define narrow independently validated batches.
Audit CI source-path assumptions and build manifests before every source
decomposition. Keep the launcher production guard and protocol checks.
Preserve modal repaint, process/viewport lifetimes and frontend protocols.
Windows interactive visual qualification remains separate from hosted
build and transport tests; no retail/performance claim.
Keep CLI spelling, protocol, refusal distinctions and platform entry points. Distinct
filesystem admission, transactional locks, streaming hash policies and public
long signatures remain deliberately separate. No generic wrapper solely to
reduce apparent duplication.
Preserve public APIs,
guest semantics, authentication, lock order, cache formats and dependencies.
Keep both submodule pins unchanged until separately scoped.
No squash merge without explicit authorisation.

## C5 initial audit

C5.1 separates the fixed generated C23 runtime prelude from the LLVM-to-C
module emitter. CMake lists the new source and the existing differential
fixture checks its exact pre-refactor length and byte fingerprint. C23
workflow directly compiles the common lifter; keep that path in scope
for later lifter decomposition. C4 hosted acceptance is still pending;
C5.1 requires fresh C23 validation after publication. Next isolate call,
intrinsic, memory/GEP and vector/scalar lowering responsibilities; keep
SSA and memory layouts distinct. See the structural roadmap.

C4.8–13 collectively accepted for hosted validation at `77699fee3f7747f4d17da591d3c680fbe62a1284`:
[BACKEND 48041427655](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48041427655)
15/15 actual jobs passed; [GPU 48041427670](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48041427670)
2/2 actual jobs passed, including the early recursive source guard, unified
Windows production host, cold/warm replay without executable Python
references, launcher protocol build and transport tests. Cumulative BACKEND:
300/300 jobs across 20 successful runs. C4 hosted scope is accepted;
interactive Windows visual and retail/performance validation remain separate.

C5.2 separates call/intrinsic emission from the instruction dispatcher.
The complete overflow, vector/integer intrinsic, direct and indirect call
body is moved without changing branch order, refusal text, attributes,
operand evaluation or generated expressions. No source path changed in
this increment; the C23 differential suite remains the validation gate.
C5.1–2 require combined C23 hosted acceptance after publication.

C5.3 separates load, store and GEP emission into private methods. Keep
DataLayout acquisition and dispatch order unchanged; preserve each
layout check, refusal, byte normalization, memcpy/memset and pointer
expression. All moved bodies roundtrip exactly apart from indentation.
No source relocation, manifest or fixture-path change in this batch.
Validate against the existing C23 scalar/vector memory, layout, GEP and
refusal differential fixtures; C5.3 is not yet hosted-validated.

C5.4 separates vector element extraction/insertion, shuffle, bitcast,
integer/binary32 conversions, and aggregate extraction/insertion into
private methods. Keep the original instruction dispatch order, the
shared scalar/vector conversion paths, poison/undef refinement, overflow
aggregate handling, layout/refusal checks and generated C expressions.
All eight original bodies roundtrip exactly apart from indentation;
the integer-to-float helper retains the same local opcode alias.
No source relocation or manifest/fixture path change. Existing C23
vector, floating, aggregate and refusal fixtures remain the gate.
C5.3–4 require fresh hosted validation after publication.

C5.5 separates integer/pointer comparison, select, integer casts and binary
arithmetic into four private methods. Preserve shared scalar/vector paths,
width and signedness handling, pointer refusal, opcode alias, narrowing,
shift/division helper selection and unsupported-opcode diagnostics. All
four original bodies roundtrip exactly apart from indentation. Dispatch
order and fallback remain unchanged. Instruction dispatcher is now
136 lines including trailing separation (previously 289).
No source relocation or manifest/fixture path change. Existing C23
arithmetic/vector/cast and refusal differentials remain required.
C5.3–5 require fresh hosted validation after publication.

C5.6 separates global and SSA type emission and their existing shared
scalar type/literal/layout/symbol utilities into source-private
c_type_emission.h/.cpp. The nine member bodies and thirteen helper bodies
are relocated without semantic edits; default argument for wide remains
at its declaration, and constructor initialization/order is unchanged.
Global memory layout and SSA wrappers remain distinct classes with their
original maps, numbering, assertions and refusal text. The public API and
module emission order are unchanged. CMake explicitly lists the new TU.
Audited C23 Linux/Windows build paths, Windows foundation input/object
scripts, foundation SDK script, converter/IOP/runtime fixtures and CPU,
integration and BACKEND workflows: none compiles c_backend.cpp directly.
The C23 direct common lifter compile remains unchanged for later work.
C5.3–6 need fresh C23 validation after publication; source checks alone
are not compiler or fixture acceptance.

C5.7a separates the fixed bootstrap runtime IR template and prefix
substitution into source-private ir_runtime_helpers.cpp/.h. The raw
IR and substitution loop are byte-identical to the original; both
monolithic and split calls retain their consumer prefix and placement.
No instruction or dispatcher logic changes. The common CMake target and
C23 direct IOP compile now include the new TU. The existing IOP discovery
shared-memory fixture reads the template from its new owner; no original
assertions are removed. The converter differential additionally checks
the emitted IOP helper bytes against the original 3635-byte FNV-1a
fingerprint 0xd7985a8595d42743 (normalizing stdout CRLF on Windows).
Pinned R5900 and R3000A CMake manifests link mips_ir_lifter rather than
compiling the common source directly; both standalone workflows use CMake.
R5900's MIPS_COMMON_SOURCE_DIR test now resolves the updated parent fixture.
Both submodule gitlinks and public headers are unchanged. Fresh C23,
R5900/R3000A baseline and BACKEND validation required as applicable.
No hosted candidate acceptance claimed. Next separate table/dispatcher
responsibilities and audit remaining instruction emitter boundaries.

C5.1–2 collectively accepted at `ee49ec8a3c5feed0ec62e29da4beeea26d88f74a`:
[C23 48043390044](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48043390044)
63/63 actual jobs passed; [BACKEND 48043390094](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48043390094)
15/15 actual jobs passed. Cumulative BACKEND 315/315 across 21 successful
runs. C5.3–7a published at `fbbca974f22121e21b2cfebf67d3aa792bf2173c`; fresh C23 and BACKEND
plus applicable baseline CPU validation pending. No intermediate acceptance claimed.

C5.7b separates module table emission and region dispatcher body into
source-private ir_module_dispatch.cpp/.h. The public table function,
region dispatcher body, name and integer-text helpers are unchanged.
Context offsets now have a single private inline constexpr definition;
existing values, ABI and symbol names are retained. Region validation,
ordered region lowering/declaration emission and output assignment remain
in the original lifter. The new dispatcher function appends after the
same declarations, preserving output ordering and fallback semantics.
Update common CMake and C23 direct IOP compiler source list. Pinned CPU
manifests continue linking mips_ir_lifter, and the shared-memory fixture
still reads ir_runtime_helpers.cpp; no other source-path edit identified.
Existing C23 split replay and table registration fixtures remain intact;
repeat the split lift and compare all four IR files byte-for-byte.
No public API or submodule changes. Candidate awaits compilation and
fresh relevant hosted validation. Next audit instruction emitter
responsibilities and remaining common/LLVM-to-C boundaries.

C5.7c moves instruction decoding/classification, simple instruction
lowering and control/delay-slot lowering into ir_instruction_emitter.cpp.
The private ir_instruction_emitter.h declares the same emitter state and
methods, with the existing small temporary/label generators inline.
The original lifter retains context emission, ownership checks, resume
state, budget transfer, entry/function and module orchestration. All
21 relocated/outlined method bodies (including the original one-line
immediate formatter) are preserved apart from indentation; constructor
member order and default argument remain unchanged. Instruction
classification, temporary allocation order, guest PC ownership, delay
slot execution, guard and budget behaviour are unchanged.
Update common CMake and C23 direct IOP source list; rechecked pinned
CPU target manifests and the existing helper-template source fixture.
Add repeated monolithic IOP IR byte comparison to the existing C23
fixture alongside C5.7b's four-file split comparison. No existing
assertion or public API change; no submodule changes. Candidate not
compiled or hosted-validated. Next review common emitter boundaries
and remaining LLVM-to-C orchestration for focused cleanup.

C5.8 isolates LLVM-to-C module type declaration, prototype emission and
function definition emission as three private orchestration functions.
The original traversal loops roundtrip after indentation changes; the
identical unused/supported-intrinsic declaration predicate is shared.
Retain verifier, module/layout refusal, prelude, global construction,
type/prototype/global/definition output ordering, per-function exception
context, and final transactional output assignment. Restrict the common
private emitter's PC ownership/iteration/read methods to its private
section (only constructor and emit_function needed externally).
Add byte-for-byte repeated IOP C conversion in the existing differential
fixture. Existing assertions unchanged. No TU relocation or CMake/CI
source-list changes needed; existing converter and common lifter CMake
and direct IOP source entries audited. Both gitlinks unchanged.
No candidate compile or hosted acceptance claimed. C5 acceptance needs
all queued work published and validated before C6 submodule changes.

C5.9 acceptance preparation: extend the existing common IOP fixture with
an optional --r3000a target selector, preserving default invocations.
Assert that monolithic IR and all four split/table IR files match across
target modes after only their documented target label/prefix substitution.
This directly covers the second consumer of the shared lifter without
adding a new test dependency or changing production code. Existing
execution, determinism and ABI assertions remain intact. The fixture is
already linked to mips_ir_lifter and C23 already invokes it; no new build
source or CI path changes needed. New assertions await hosted execution.

## C6 — Preliminary pinned-source inventory (no implementation yet)

R5900 pin f1766b9ce3851f1471fb4dfb36668c4c5d3600aa: 194 C++ source/header
files under src, 356 C++ files/headers repository-wide (recursive tree
not truncated). Largest implementation files by bytes: runner 642241,
LLVM module_builder 331897, WebGPU GS gpu 176662, ee_vu0 119292,
ee_vu1_ir 106580. These are audit priorities, not automatic split targets;
read actual responsibilities, private interfaces, ownership, fixtures,
and build constraints before proposing bounded changes. Separate runner,
lowering and runtime/device changes; require corresponding regression
and differential suites. The IOP adapter is already a thin forwarding
wrapper over all three common lifter entry points.
R3000A pin b9133c7cd7ab4685ccc1c3c8e6f9cf011b708a4c: two implementation
files and two public headers. The 783-byte lifter adapter forwards all
three entry points; the 2699-byte CLI validates inputs and emits IR.
No decomposition target justified from these two implementations alone.
Both CPU manifests link mips_ir_lifter and standalone builds use CMake.
Do not create CPU branches, modify submodules or move gitlinks until C5
has been published and accepted. Then audit R5900 responsibilities in
small independently validated batches; inspect the R3000A public ABI and
CLI contract before deciding whether any R3000A change is justified.

## C5.3–7a accepted; C5 final validation and C6 audit

At fbbca974f22121e21b2cfebf67d3aa792bf2173c the following workflows
completed successfully: C23 48046154305 (63/63), BACKEND 48046154299
(15/15), R5900 48046154370 (5 successful, 1 skipped), R3000A
48046154239 (2/2), integration 48046154242 (2/2). Total 87 successful
executed jobs, cumulative BACKEND 330/330 across 22 successful runs.
C5.7b–9 and AGENTS.md queue policy published by checked fast-forward
at 7df84e2b395cbcee24597aea13d6c81e363af00a. Fresh validation:
C23 48048634020, BACKEND 48048634060, R5900 48048634107,
R3000A 48048634050, integration 48048633944. C5 final acceptance pending.

### C6.0 — Read-only responsibility and dependency audit

Pinned R5900 sources:
- src/tools/ee_game_runner_main.cpp: 13,770 lines; main starts at
  line 1974 and spans almost 11,800 lines. Existing separate headers
  already cover host timers, idle skip, live JIT, patch protocols,
  pacing and other boundaries. Candidate first extraction: report
  serialization (write_report, GS/GIF/VIF diagnostic writers and their
  small dependencies), keeping identical schema, error handling,
  profiling scope and snapshot cadence. Inspect complete dependencies
  and call sites first. Do not move the scheduler, IRQ/DMA ordering,
  VU publication, guest context lifetimes or live cache activation
  in the initial batch.
- src/llvm/module_builder.cpp: 7,234 lines. Candidate first extraction:
  terminal IR text optimisation section (is_pure_binop_def and
  optimize_ir, approximately 220 lines) into a separate TU of ee_core.
  No optimiser algorithm, output byte, cache key or ABI change.
  Later review discrete existing member definitions: header/helper
  declarations, memory lowering, register tracking, MMI lowering,
  scalar specialisation, CFG and block orchestration. Keep existing
  private state and preserve exact IR and temporary numbering.
- CMake currently builds the runner from ee_game_runner_main.cpp and
  module_builder.cpp into ee_core. Preserve target names, target-wide
  options and host PGO/ThinLTO flags. Audit source inventory/provenance
  and every direct compiler or source-text fixture before splitting.
- Parent tests_r5900/tools/test_boot_session.py reads runner source to
  enforce guest RPC snapshot guards and diagnostic strings. If moving
  those functions, update fixture to check their actual implementation
  and call site; do not merely weaken/remove assertions.
- host_native_target.py inventories runtime compiler commands;
  host_opt_experiment.py and host_target_experiment.py authenticate
  runner and IOP kernel compile log evidence. Retain runner entry TU,
  and verify any new TUs have required options/provenance. Matching
  test_relaxed_runtime.py fixtures must remain meaningful.
- test_cache_recovery.py uses module_builder.cpp as a synthetic source
  identity key. Preserve its rejection checks. Actual native and
  legacy source inventory/provenance paths still require inspection
  before moving lowering code. Do not bypass invalidation or reuse
  stale IR because an extraction is intended to be semantic-neutral.
- R3000A public headers explicitly describe the bootstrap ABI, not a
  complete PS1 CPU contract. Both implementation files already have
  small focused responsibilities. No structural change justified
  presently; retain its public ABI, CLI and pins. Cross-target C5.9
  tests are not PS1 runtime qualification.

Only audit preparation in this batch. No CPU branch created, no
submodule source or gitlink changed. C6 implementation remains blocked
by C5 acceptance. First planned C6 change is the bounded text optimiser
extraction, after full provenance/build dependency audit, on a separate
R5900 branch/PR. Then review runner report extraction independently.
Use appropriate baseline and C23 tests plus host evidence as applicable;
do not assume all gated suites execute merely because a workflow exists.

### C6.1a — Guest lowering source provenance guard (parent preparation)

Native provenance.cpp fingerprint_tree and legacy run_game.py
ir_generation_inputs both recursively inventory .h/.hpp/.cpp files
under src/llvm, src/architecture, src/lift and src/elf, in addition to
their existing explicit inputs. Adding an optimiser translation unit
under src/llvm therefore changes the guest source inventory without
requiring a production fingerprint algorithm change. The host map
includes the compiler binary identity; source-only synthetic scans
with an unchanged compiler fixture should leave that map unchanged.
Strict source-map equality and existing legacy hash normalization
must remain intact. No migration exemption for a semantic-neutral
source extraction. Rebuild/re-authenticate against the changed source
inventory before using cached guest IR. Windows foundation receipts
authenticate revision and complete built-file hashes, not individual
source files; preserve the existing target outputs.

Extend ps2_backend/tests/test_provenance.py: use the existing native/
Python source-map differential to verify adding, modifying and
removing a proposed src/llvm/module_builder_optimize.cpp. Exercise
the existing cache verifier before and after publishing a fresh synthetic
matching source receipt. Explicitly assert that the old receipt cannot
be replaced across source identities; only remove it in the disposable
fixture before creating a fresh receipt. Include rejection with unchanged IR bytes
when the source map changes. Restore the original cache and receipt
and retain every original assertion. No production code or build
manifest change; existing BACKEND fixture target already runs the
test. Fresh BACKEND validation required; no test execution claimed
for this unpublished candidate. No CPU source/branch/gitlink changes
until final C5 acceptance.

## C5 final acceptance and C6.1b candidate

C5 accepted at 7df84e2b395cbcee24597aea13d6c81e363af00a:
C23 48048634020 (63/63), BACKEND 48048634060 (15/15),
R5900 48048634107 (5 successful, 1 skipped), R3000A 48048634050
(2/2), integration 48048633944 (2/2). Total 87 executed jobs
successful; cumulative BACKEND 345/345 across 23 runs.
C6.0 and C6.1a published at e43b13f86f1c65c453559aa69f20881481651097;
fresh BACKEND 48051326821 and baseline checks are pending.

C6.1b: prepare the R5900 optimiser extraction as an unpublished
direct descendant of the authenticated parent gitlink:
R5900 candidate 533f5dd8ef51008af5f519a20bf9882c6e03e797,
tree 80b54cfcccef8378f8da3e4555356581c33bc48c, base f1766b9ce3851f1471fb4dfb36668c4c5d3600aa.
Move the entire 224-line terminal text-optimiser section, including
is_pure_binop_def and module_builder::optimize_ir, byte-for-byte into
src/llvm/module_builder_optimize.cpp. Register it in ee_core; no
algorithm, public header, caller, runtime or emitted IR intent change.
Source roundtrip verified. Existing CMake-linked IR fixtures, standalone
build and source inventory cover the new TU; search of parent/submodule
compiler references found no direct compilation of module_builder.cpp.
The parent trace-helper optimiser fixture already checks named SSA and
LLVM verification at O0–O3; add repeat-lift byte parity at each level
without changing existing assertions. Require baseline R5900 fixture
and C23 representative IR validation against the actual new gitlink
once integration is authorised; BACKEND provenance must also pass.
Repeat-lift checks are determinism tests, not cross-revision equivalence.

R5900 main currently 5493a60a04d8483de0f90c64d47806e4b40bc755,
four commits behind the parent pin. Do not inadvertently include or
merge those four commits as part of a new structural PR. Resolve the
appropriate base branch and ancestry before publishing a separate
R5900 branch/PR. No CPU branch or gitlink moved in this queued batch;
both candidate source and parent test changes await validation.

### C6.2 — Runner report serialization candidate

Unpublished R5900 candidate 6afe9ea2c2882d6986082d13094b299f083ff35d,
tree 87701b67745e1cc24b432532f47eb19b347a01f1, direct descendant of
C6.1b 533f5dd8ef51008af5f519a20bf9882c6e03e797. Move report writers,
exit/cycle labels, report sample records and the existing host CRT
file-open helper to source-private ee_runner_report.cpp/.h and
ee_runner_host_file.h. Original writer and helper bodies checked for
byte-preserving relocation. Same 64-entry history, original format
strings, report call sites, profile stop/serialization ordering,
WebGPU compile guard, published counter reads and file error checks.
No scheduler, worker, timing, IRQ/DMA or guest ABI change intended.
Runner entry TU shrinks from 13,770 to 13,150 lines. CMake explicitly
adds report TU to ee_game_runner, inheriting its existing feature
defines, libraries and target-wide compilation options. Do not reuse
an old host PGO profile without validation; new TU/symbol identities
may require recapture. No new dependencies.

Parent source-text RPC guard remains in the original runner; existing
host compiler evidence checks still reference the retained entry TU
and inventory the runtime target's compilation commands. New report
TU is under src/tools (not guest lowering sources); preserve existing
runner binary hash authentication. Parent test_native_generation.py
now checks schema, final snapshot kind and required diagnostic sections
for both actual supervised/direct reports, retaining all existing
architectural comparison assertions. Runtime timing/profile values
are not compared as deterministic data. No new fixture source path
or build manifest needed in parent. Require R5900 baseline, C23,
BACKEND native generation and native WebGPU build on the actual
integrated candidate (GPU opt-in as applicable); no validation claimed.
The current R5900 parent pin is the tip of feature/cpp23-backend-wgpu,
four commits ahead of main. Resolve dependent PR base before publishing
CPU work. No CPU refs or gitlinks changed. Continue with bounded
memory lowering audit or cross-revision IR evidence, not broader
scheduler refactoring until the current candidate is validated.

### Submodule PR workflow

User authorised independent submodule PRs while parent pins remain fixed.
R5900 PR #15: https://github.com/twist84/R5900-LLVM-IR/pull/15
Base feature/cpp23-backend-wgpu at f1766b9ce3851f1471fb4dfb36668c4c5d3600aa;
head feature/cpp23-structural-cleanup at 1050efb9abba54df82bd6253a36ec40ac5e857cd,
tree 7cffc77362611861d4fee00931262eebdc973e22. Three commits:
533f5dd8 optimiser, 6afe9ea2 report extraction, 1050efb9 standalone
workflow pull_request branch-filter removal (push remains main-only).
The stacked PR contains only three new commits, not the four pinned
commits missing from main. Standalone build is necessary but insufficient
for parent integration. Track its CI independently; hold parent gitlink
until relevant acceptance and explicit integration/merge instructions.
No R3000A PR needed without a justified change. Parent fixture changes
remain queued, no parent CI restart or published pin change.

### C6.3 — LLVM memory lowering

R5900 PR #15 published candidate
`0904cbab03c27000f5bc8dc9b986a11285a3b72a`,
tree `59ae6e95c52b6fe16652656297393c2904b172f9`,
direct descendant of `1050efb9abba54df82bd6253a36ec40ac5e857cd`.
Relocate the six complete effective-address, scalar fastmem, store trace,
quadword fastmem gate/read/store definitions into
`src/llvm/module_builder_memory.cpp` (317 original lines).
Original builder: 7,010 -> 6,693 lines. Reconstructed source and retrieved
candidate bodies match exactly; no file-local helper dependency, public
interface or call-site change. CMake registers the new TU in ee_core;
legacy scripts/build.sh now lists both extracted memory and optimiser
sources. The legacy direct compiler route is not independently validated.

Prior standalone production build 48052549463 succeeded; new standalone
build 48054633541 is pending. Parent gitlinks must remain fixed during
independent development. Parent alignment fixture now checks 36 memory
modes for exact repeated emitted modules and LLVM verification, retaining
all architectural assertions. Its optional third argument is a distinct
baseline fixture executable, enabling exact whole-module comparisons
against a pre-refactor build with the same host ABI, fixture and options:

`python tests_r5900/smoke/test_ee_alignment_ir_runtime.py <candidate_fixture> <candidate_exception_lib> <baseline_fixture>`

Use ee_vu0_transfer_ir_fixture binaries built against the old/new R5900
revisions with identical parent fixture sources, compiler, ABI and flags.
Record both source revisions and fixture identities. Ordinary CI performs
the deterministic comparison, not cross-revision evidence unless a
baseline is explicitly supplied. No cross-revision run or integration
acceptance claimed yet. Require R5900, C23, BACKEND and GPU validation
against the eventual new gitlink. Parent changes are queued while its
current C23/BACKEND runs remain active. Next C6.4: audit register/SSA
tracking dependencies before relocating complete member definitions.

### C6.4 — Register and SSA tracking

Backend correction: R5900 PR #16 passed standalone CI 48055668042 and
was squash merged to `4d75137e0633e69eb34da29b0bf936675f7c1bc2`.
Its tree `0732a6be4d819fe9123610cfb390c59a22cfb390` exactly equals
the parent pin f1766b9ce3851f1471fb4dfb36668c4c5d3600aa; the original
backend branch is retained. PR #15 now targets main. Historical
pre-rebase hashes above are superseded by:
533f5dd8 -> 20470c0304b964574700586a3358c5b6e18c56f5;
6afe9ea2 -> 1165f466450925f8d280b2f9bd46ac3203162c6d;
1050efb9 -> c44788af1e7c5f07f79542625ba224121fc9f8d8;
0904cbab -> a9fc8fc6abffb289f044df8e12eea987be51835d.
Every replayed tree is identical. Rebased standalone run 48056368710
passed. C6.3 standalone run 48054633541 also passed.

R5900 C6.4 candidate published:
`4c95ae501a1fa0891a411e079b740aca7fbff0fc`,
tree `7380d0141404dcddda2e62b60c70092ccd9079bb`.
Move 30 complete member definitions and three TU-private helpers
into src/llvm/module_builder_registers.cpp. Preserve all original
register/SSA and COP1 cache logic, zero suppression, dirty upper
half publication, known bits, V0 trace and temporary allocation.
Retain block_label with CFG orchestration. Remote source comparison
exact except removal of now-unused charconv include from original TU.
Original builder 6,693 -> 6,335 lines. CMake and direct compiler list
updated, no header or call site changes. New CI required.

Parent trace-helper fixture retains O0-O3 repeat and LLVM verification
and now optionally compares full IR to a distinct baseline fixture:
`python tests_r5900/smoke/test_trace_helper_optimizer.py <candidate_mmi_fixture> <baseline_mmi_fixture>`.
Both executables must use identical fixture sources, options and host ABI.
Existing MMI/half-register, scalar facts, COP1 and alignment runtime
fixtures remain required. Cross-revision evidence not yet executed.
Parent published 67274ecb validation: BACKEND 15/15, C23 63/63,
R5900 5 successful (one skipped), R3000A 2/2, integration 2/2.
No parent gitlink change; cumulative BACKEND 375/375 before next batch.
Next C6.5 MMI lowering; audit its file-local formatting helper before
moving definitions. Keep independent standalone and integrated
acceptance distinct.

### C6.5 and C6.6 — MMI, scalar and instruction lowering queue

R5900 PR #15 published HEAD remains 4c95ae501a1fa0891a411e079b740aca7fbff0fc.
Standalone C6.4 run 48056754489 passed. At user direction, prepare two
unpublished direct-descendant batches without moving the published refs:

- C6.5 `6207ee31912f68959f424ec28d92d7a600fa2bb0`,
  tree `1ba37af63b280cccad671fe61783a225dd362a5a`.
  Move 1,511 lines (including section comment and separators) into
  module_builder_mmi.cpp. Original emitter byte-identical; share u32hex
  via source-private inline module_builder_detail.h with unchanged body
  and call sites. Original builder 6,335 -> 4,816 lines.
- C6.6 `86ec56c0dca1299a97586b83d95278620164cc34`,
  tree `be89e38ffb3ee366cdba608c2f77c9d39627a89f`.
  Move try_specialize_scalar (414 lines including comment/separators)
  into module_builder_scalar.cpp; move emit_guest_instruction_count and
  emit_insn (1,976 lines including separators) into
  module_builder_instruction.cpp. Preserve instruction scope restore,
  exception gates, guest accounting, SSA and memory helper calls.
  Keep counted ALU run orchestration and CFG/liveness helpers in builder.
  Original builder 4,816 -> 2,423 lines. Remote retrieval verified all
  relocated definitions byte-identical. No public declaration changes.

CMake ee_core and legacy direct compiler manifests include all new TUs.
Recursive source fingerprints already cover the new cpp/h files.
No additional dependency. Existing MMI, scalar, control-flow, alignment,
checked arithmetic, COP1/VU0 and runtime fixtures remain required.
Parent scalar specialization fixture now additionally compares repeated
whole-module emission and accepts an optional distinct baseline binary
for exact cross-revision IR comparison. Retain all existing execution,
resume, accounting and register assertions; exercise default and existing
pilot variants under identical environment settings.
`python tests_r5900/smoke/test_scalar_specialize_ir_runtime.py <candidate_fixture> <baseline_fixture>`.
No new CI or emitted-IR comparisons executed for either queued candidate.
Legacy direct compiler route remains unverified.

Parent published HEAD f9c6c97ac640c8010ce9746df8bf2d754d490860 remains
unchanged; queue companion test/docs commit separately. Both gitlinks
must remain f1766b9ce3851f1471fb4dfb36668c4c5d3600aa and
b9133c7cd7ab4685ccc1c3c8e6f9cf011b708a4c. Require standalone build
after R5900 publication and actual new-pin parent R5900/C23/BACKEND/GPU
integration; do not reuse unverified cache or profile evidence.
Next C6.7: audit CFG and block orchestration boundaries, including
liveness, helper/observation boundaries and guest entry/resume.

### C6.7 — CFG and block orchestration

Unpublished R5900 direct descendant of C6.6:
`f562e5e64204948740c1bd0def968855bc7cf2ec`,
tree `2886aa11d381688fbe7b14a73153e4b471e6bd59`.
Extract block_label, counted-run eligibility and emission, and emit_block
into module_builder_block.cpp (916 lines including comments/separators).
Move the two file-local block liveness helpers, emit_function and
emit_function_cfg into module_builder_cfg.cpp (1,017 lines). Keep
liveness helpers private to the CFG driver and counted-run eligibility
private to block emission. Original module builder retains constructor,
optimisation selection, module framing and helper declaration emission:
2,423 -> 490 lines, compared with original 7,234. Existing includes
retained in the original TU for now to avoid unrelated cleanup.

Retrieved source checked for exact relocation of all definitions and
remaining text. Preserve guest entry/resume, instruction count fast/slow
PHIs, branch/delay ordering, exception/helper observations, register
liveness, loop safepoints, idle probes, guest PC labels and module
finalisation. CMake ee_core and direct compiler manifests updated;
no header changes or extra dependencies. No scheduler/runtime changes.

Parent control-flow runtime fixture now performs exact repeated emission
for every existing case, including nested/re-entry cases, and optionally
compares against a distinct baseline fixture built with identical source,
options and host ABI:
`python tests_r5900/smoke/test_control_flow_ir_runtime.py <candidate_fixture> <baseline_fixture>`.
Existing JIT/SSA/liveness, delay-slot and dispatcher/resume assertions
unchanged. Cross-revision evidence and queued candidate compilation
remain unexecuted. Existing legacy compiler route remains unverified.

Parent published f9c6c97a CI complete: BACKEND 15/15 (run 48056974900),
C23 63/63 (48056974971), R5900 5 successful and one skipped
(48056974894), R3000A 2/2 (48056974914), integration 2/2 (48056975004).
Cumulative BACKEND 390/390 across 26 runs. C6.5-C6.7 remain unpublished
as requested; keep parent gitlinks unchanged. Require fresh standalone
and eventual new-pin parent R5900/C23/BACKEND/GPU validation.
Next audit remaining runner responsibilities and GS/VU ownership
boundaries; avoid refactoring scheduler or publication ordering without
specific architectural justification.

### C6.8a — Runner IOP RPC diagnostics

C6.5-C6.7 published after successful prior CI. R5900 HEAD
f562e5e64204948740c1bd0def968855bc7cf2ec, parent HEAD
1af02cfb0e76ba6629b46ed90d70e94ab44cbf50. Both gitlinks unchanged.
Fresh standalone run 48064318650, parent BACKEND 48064328800 and
C23 48064328811 started; no new acceptance yet.

Unpublished R5900 direct descendant:
`ae24b9b1f4cdf873fe3eebc8f0f5ef9397cf4909`,
tree `26a684f01e346e503c85f31155db285ac5788172`.
Move dump_iop_rpc_wait_threads and dump_pending_iop_guest_rpc into
src/tools/ee_runner_iop_diagnostics.cpp with a source-private header.
213 lines relocated exactly; runner 13,150 -> 12,940 lines. Preserve
all format strings, guest reads, highest-priority selection, two sampled
windows maximum, 129-word bounds, stack sampling and caller cadence.
No scheduler, RPC transport, reboot validation or guest state changes.
CMake ee_game_runner target explicitly adds new TU; same flags and
runner binary authentication. Parent source guard in test_boot_session.py
keeps the original cadence assertions against runner main and checks
diagnostic text/limits in its actual owner, supporting the unchanged
parent pin as well as future integrated pin. Existing host compiler
evidence continues to check original runner TU and target inventory.

Remote relocation/source checks passed; queued candidate build and
runtime fixtures not executed. Require standalone, parent BACKEND,
R5900 and actual integrated pin validation; do not claim retail parity.
Next C6.8b: GS PPM and bounded field capture audit, keep GPU readback
order, presentation ownership and compile-time feature guards intact.

### C6.8b — Runner GS capture diagnostics

Unpublished R5900 direct descendant of C6.8a:
`16daf8e226ff5d0ab54ec73080d90f31776706be`,
tree `44cfad088f3b3d720f64cce392d9e4e0d0aee73d`.
Move write_gs_ppm and capture_gs_field into
src/tools/ee_runner_gs_capture.cpp, with s_gs_field_probe and declarations
in its source-private header. 202 lines relocated; runner 12,940 ->
12,744 lines. Retrieved definitions, state layout and retained caller
text verified exactly (apart from new include/using declarations).
PPM serialization stays unconditional; field capture and GPU headers
remain EE_ENABLE_WEBGPU guarded. Preserve 64-capture bound, start
dispatch gating, selected display/frame ordering, readback/digest
sequence, first/first-nonblack PPM policy, JSON fields and flush/error
handling. File ownership, scanout clock and GPU submission/synchronization
stay in the original runner. No GS register or presentation behavior change.

Parent-owned GPU-independent C++ fixture
tests_r5900/smoke/ee_runner_gs_capture_test.cpp checks exact P6 header
and RGB bytes, alpha omission, invalid dimensions/count/null path,
64-bit dimension product, preexisting output preservation and failed
open. Registered in R5900 CMake only when BUILD_TESTING and the parent
fixture exists; no GPU or runner runtime dependencies. Old pinned
R5900 does not register this new fixture. Parent full CTest sharding
will discover it on the integrated pin. Require native WebGPU runner
build and existing graphics tests on that same pin; no field-readback
or retail replay equivalence claim from the PPM fixture alone.

R5900 published f562e5e6 standalone run 48064318650 passed. Keep
published HEADs and both gitlinks fixed while queueing. Both C6.8
candidate builds and the new PPM fixture remain unexecuted.
Next C6.9: audit the remaining host-only runner boundaries and the
GS/VU0/VU1 ownership map; do not move scheduler/publication code solely
to reduce line counts.

### C6.9 — Runner boot image loading and device-boundary audit

Unpublished R5900 direct descendant of C6.8b:
`2a734ca3c9e3c8002ac202f411f7fcdd3419c845`,
tree `7709dab7191ded1a6d7946a39691cf24f11d133c`.
Move load_kernel_ram_snapshot and load_segments (94 lines) into
ee_runner_boot_image.cpp with a source-private header; move the
512 KiB constant with its only consumer. Runner 12,744 -> 12,652
lines. Remote retrieval confirms exact original function bodies,
constant and remaining text except the include/using additions.
Keep raw snapshot loading before PT_LOAD, the existing validation,
zero-initialized BSS assumption, address aliases, error messages,
caller-owned memory and native module loading order unchanged.
No new dependency, CMake runner manifest updated.

Parent game_runner end-to-end fixture now exercises the native loader
directly with missing, short, oversized and ZIP-impostor raw snapshots
before loading a native module, retaining wrapper rejection and valid
snapshot register-value checks. This directly tests errors otherwise
masked by the wrapper. It works with the current pin; no result yet.

Device ownership audit of queued source:
- ee_gs.cpp (1,971 lines): swizzle tables and six address helpers form
  a candidate boundary, but CPU read/write hot paths call them in the
  same TU. Defer until inlining/cost can be measured; keep transaction,
  CLUT, staged VRAM, readback and committed observers together.
- gpu.cpp (4,307 lines): TU-local device/queue/cache state, batching,
  upload/feedback hazards and timestamp publication are tightly coupled.
  Do not distribute globals or split submission/flush for line count.
- ee_vu0.cpp (3,619 lines): decode and arithmetic helpers are possible
  boundaries; retain issue/retire, readiness, scalar Q/clip, scheduler
  callbacks and COP2 synchronization together until differential gates.
- ee_vu1_ir.cpp (2,747 lines): private straight-line emitter and
  dynamic CFG share readiness, scalar state, helper text and lowering.
  Audit embedded IR helper ownership next; preserve generated bytes
  and module fingerprint provenance before considering emitter split.
- Runner native module lifetime, hot-expand polling, VU0/VU1 callbacks
  and main scheduling remain in place. No device code was changed.

R5900 C6.5-C6.7 standalone passed; parent integration and R5900
workflows completed successfully, BACKEND/C23 pending at audit.
No new publication or pin movement; C6.8a/C6.8b/C6.9 candidate builds
remain unexecuted. Next C6.10: audit VU1 IR text/dependency boundaries
and scope any extraction using actual generated-module comparisons.

### C6.10 — VU1 embedded IR helper ownership

Unpublished R5900 direct descendant of C6.9:
`5721e11c91e9566ef1620bdbc17f34c1b38ae66e`,
tree `b7e64d0cbd580f1ff6d0fddd793eeb9666bbd5ea`.
Move the entire k_fp_ir raw string and its comment into private
src/runtime/ee_vu1_helper_ir.h as an inline constexpr definition
in ee::vu1_ir_detail. 154 lines relocated, ee_vu1_ir.cpp 2,747 ->
2,594 lines. Ten internal LLVM functions covering flag history,
DIV/SQRT/RSQRT, scalar scheduling and Q synchronization. Raw
literal bytes and concatenation order checked exactly after remote
retrieval; no new TU or CMake source list needed. Leave readiness,
dynamic/straight-line emitter, issue/retire and publication untouched.

Fingerprint audit: native provenance.cpp and legacy run_game.py
recursively inventory src/runtime .h/.hpp/.cpp for host identity.
The new VU1-only header is not an EE lowering input; shared
ee_vu_fmac4_ir.h remains explicitly included in EE IR fingerprints.
VU1 static and ordinary AOT receipts in build_vu1_aot.py record
vu1_recomp SHA256 and actual IR/object/library hashes as applicable.
Use a fresh authenticated recompiler and rebuild receipts when
identity changes; source relocation does not authorize reuse.
No fingerprint algorithm change required. Parent native provenance
fixture checks addition, modification and removal of the new header,
native/legacy agreement, host cache refusal and unchanged EE guest
fingerprints.

Parent test_vu1_integer_ir_runtime.py now checks exact repeat IR and
interpreter output for all 13 existing cases, with optional distinct
baseline executable:
`python tests_r5900/smoke/test_vu1_integer_ir_runtime.py <candidate_fixture> <baseline_fixture>`.
Use identical fixture source, host ABI, options and pilot environment;
existing CTest register-pilot variants and O0/O3 JIT differential
assertions retained. No cross-revision emitted module, compile or
runtime evidence yet. Both published refs and pins remain fixed.
Next review VU0 decoder dependency boundary and actual validation
coverage before any additional extraction.

### C6.11 — VU0 microinstruction decoder ownership

C6.8a-C6.10 published: R5900 5721e11c91e9566ef1620bdbc17f34c1b38ae66e,
parent ff1052fda96bf6a19b8604e3c4d127630b38604e. Previous BACKEND
15/15, C23 63/63, R5900 5 executed successful (1 skipped), R3000A 2/2,
integration 2/2; cumulative BACKEND 405/405 across 27 runs.
R5900 standalone C6.8a-C6.10 run 48067293354 passed. Parent candidate
workflows run against the unchanged original gitlinks.

Unpublished R5900 direct descendant:
`2507828b8cd599ddb3a8956d7caaf1b8be9e6df5`,
tree `55c3c9c89165b61f2de6cc7c05dd639abfe50b22`.
Move six private functions (read_le32, lower/upper primary and
secondary decode, decode_micro_op_fields) to ee_vu0_micro_decode.h.
312 lines relocated, ee_vu0.cpp 3,619 -> 3,308 lines. Retain the
unnamed namespace and same translation unit; only ee_vu0.cpp includes
the private implementation fragment. This avoids a separate hot
fetch/decode call boundary and preserves the direct ee_vu0_jit_helpers
shared-library build. Exact retrieved source comparison passed.
Public ee_vu0_fetch_micro_instruction and all callers unchanged.
No opcode table, operand extraction, issue/retire, scheduling, cycle
accounting, ABI, or synchronization changes. Existing recursive host
fingerprints cover the new header; no EE lowering-source change.

Parent vu0_runtime_test.cpp adds a 262,144-pair sweep (128 primary x
64 selectors x 32 FD values) for independently constructed decoded
operand fields, upper flags, little-endian word order, final-slot PC
wrap and unchanged cycle count. Existing selected opcode-classification
and runtime execution checks remain. The sweep is not an independent
oracle for every opcode classification; retain the existing VU0
interpreter/PCSX2 differential gates. Candidate build and expanded test
not executed. Both published branches and gitlinks remain fixed.
Next review C6 acceptance boundaries: actual new-pin integrated builds,
cross-revision IR evidence, GPU build and remaining source manifests;
do not split additional device hot paths without a concrete benefit.

### C6.12 — Integrated acceptance preparation

C6.11 published via checked fast-forwards: R5900
2507828b8cd599ddb3a8956d7caaf1b8be9e6df5, parent
4b17d0debe176cd78c398af774d0adf51e57e461. Prior standalone
48067293354 passed; parent BACKEND 48067306668 15/15, R5900
48067306697 5 successful/1 skipped, R3000A 2/2, integration 2/2.
Cumulative BACKEND 420/420 across 28 runs. Important correction:
C23 run 48067306349 was selector-only (1 success, 6 skipped), not
63 executed jobs; 48069200242 on C6.11 likewise selector-only.
Last fully executed C23 was 48064328811 (63/63). Enable C23
explicitly on the next validation-requiring parent batch.

Manifest audit: all eight extracted module_builder TUs are in
ee_core and scripts/build.sh; all four runner TUs are in
ee_game_runner. VU0 decoder and VU1 helper headers remain single
consumer; recursive host source fingerprints cover them. Both old
and candidate CMake expose the five fixture targets. Baseline
R5900 has no nested gitlinks. No additional source relocation
needed for C6; defer hot-path splits.

Prepare optional [C6] acceptance step in ci_r5900.yml using the
existing suite selector and tools_r5900/ci/verify_c6_ir_equivalence.sh.
On an explicitly selected integrated-pin run, verify actual
checkout matches the parent gitlink and differs from the original
f1766b9ce3851f1471fb4dfb36668c4c5d3600aa. Fail closed on old pin
or missing extracted source. Build the exact original revision in
a detached temporary worktree with identical parent fixture/shared
sources, compiler, Release configuration and Ninja. Compare the
five existing harnesses (MMI O0-O3, 36 memory modes, scalar default
and accounting pilot 4, CFG cases, VU1 13 cases at masks 0/124/256).
Retain their LLVM verification and existing runtime assertions.
Full candidate CTest still exercises all registered pilot variants.
No cross-revision runs executed yet. This is CI-only validation,
not a production Python dependency. Manual workflow dispatch requires
its explicit c6_equivalence checkbox (default false); ordinary manual
runs retain existing behavior. Select it only on an integrated pin.

Acceptance sequence: finish C6.11 standalone and parent baseline
validation; publish this parent CI preparation with [BACKEND] [C23],
leaving [C6] disabled until real integration. Obtain maintainer
authorization for submodule merge/pin update. After standalone
success, verify squash tree identity if merged, pin the accepted
exact revision and select [BACKEND] [C23] [GPU] [VU0] [C6] on
the integrated parent commit. Require actual job outcomes, PPM and
VU0 field-sweep registration/execution, baseline equivalence,
native WebGPU builds and differential validation. Confirm legacy
direct compiler route and retail replay only where required;
no claim of runtime/performance equivalence from source relocation.
Keep both existing published pins and branches stationary now;
no integration commit or merge authorized in this batch.

### C6.13 — Acceptance guard hardening

Keep C6.12 queued; no published refs or gitlinks moved. Standalone
C6.11 run 48069187856 passed. Bind C6 acceptance to its exact tree
55c3c9c89165b61f2de6cc7c05dd639abfe50b22, allowing an identical
squash tree but not an unqualified revision. Reject tracked changes,
mismatched CMake source/common roots and mismatched effective
Release C/C++ flags or relevant GPU/profiling feature toggles.
Require the configured inventory to contain PPM, VU0 runtime,
alignment, scalar, CFG, MMI, VU1 and every existing pilot variant
plus all four game runner shards. Explicit [C6] now also selects
the existing four game-runner jobs (native boot rejection and
runner behavior checks); [GAME] need not be separately specified.
Ordinary non-C6 selection and manual checkbox default unchanged.
No duplicate CTest execution added. Gate remains disabled until
the actual qualified integrated tree is pinned.

The legacy scripts/build.sh source manifest includes the extracted
builder TUs, but its independent compiler route is not demonstrated
by CMake acceptance. Do not count it as tested. No further code
extraction or submodule changes needed; prioritize actual acceptance.
Next publication of the combined parent queue requires prior
baseline green; retain [BACKEND] [C23] on head. Obtain explicit
authorization for R5900 merge/integration before selecting [C6].

### C6.14 — Acceptance-tool regression and one-time gate selection

No further R5900 extraction. Queue a parent-only regression batch.
The C6 gate is bound to a specific historical candidate tree and
must not be implicitly selected by [ALL] on unrelated future pins.
Extend the existing reusable selector with include_all (default
true for every existing suite); only C6 sets it false. Explicit
[C6] still selects the equivalence and game-runner jobs; manual
dispatch retains the explicit default-off checkbox. Existing DOCS,
BASELINE, normal [ALL] and other optional suite rules preserved.
Add selector assertions for ALL-only refusal, explicit C6 selection
and DOCS precedence.

Add tools_r5900/ci/test_c6_acceptance_guards.sh to the ordinary
R5900 build job before configuration. Bash syntax-check the real
gate; create disposable real Git parent/submodule histories and
verify exact exit-1 diagnostics for mismatched gitlink and
unqualified tree. On the original actual checkout additionally
verify original-pin rejection. Tests require no compilation,
network, mocked successful result or new dependency. Negative
checks do not constitute positive cross-revision acceptance.
Keep [BACKEND] [C23] on combined queue head; no [C6] until actual
integration. No publication, merge or pin update in this batch.

### C6.15 — Independent legacy compiler validation

C6.12-C6.14 published at parent
768e54b862d2198b326e28869472044a43bea7ad following successful
prior parent CI. R5900 stays 2507828b8cd599ddb3a8956d7caaf1b8be9e6df5
(standalone 48069187856 passed). Prior BACKEND 48069200221 15/15;
cumulative 435/435 across 29 runs. Prior C23 was selector-only.
New parent BACKEND 48071365491, C23 48071365515, R5900 48071365484
include the published acceptance preparation, not an integrated pin.

Queue parent-only addition to [C6] acceptance. Audit original and
candidate legacy scripts/build.sh, local tests and decoder ownership
lookup source: the legacy manifest already links recompiled_functions.cpp
for the decoder, and the candidate adds all eight relocated builder TUs.
The supported CMake build does not prove this separate route links.
After positive baseline IR comparisons, make a second detached worktree
at the exact integrated candidate, verify its tree, run the original
candidate scripts/build.sh with g++, require all three legacy binaries,
execute the existing smoke and decoder tests from its root. Do not
modify the configured candidate build, baseline worktree or CTest
artifacts. Clean up both temporary worktrees. Distinguish the IR PASS,
legacy PASS and combined build-check PASS; the ordinary negative-path
guard must reject all success markers. Any direct-build/test failure
blocks the C6 job; investigate rather than bypass, distinguishing
pre-existing baseline issues if encountered.

No additional R5900 code change, no new dependency and no source
manifest duplication. No actual legacy build or new-pin IR run has
executed; this is queued preparation. Parent subject [BACKEND] [C23]
preserves current CI selection; [C6] remains disabled on original pin.
Do not merge or move either gitlink without maintainer authorization.

### C6.16 — Require executed mandatory CTest results

Parent C6.15 remains unpublished. CTest may report successful exit
despite skipped or disabled tests. Confirmed with a disposable local
CTest 3.31.6 fixture: pass status=run, skipped status=notrun with
skipped element, disabled status=disabled; exit zero.
Factor the existing 23-test inventory into CI-only c6_ctest_evidence.py.
On explicit C6 acceptance, each of the seven existing shards requires
exactly one JUnit entry with status=run and no skipped/failure/error
element for each mandatory test assigned to that shard. Remove stale
reports first. Missing/duplicate results fail closed. Unrelated
permitted skips and ordinary baseline jobs keep existing behavior.
No extra CTest invocation or production dependency. Add parser unit
tests to the ordinary refusal-guard step before compilation; cover
missing inventory/report, duplicate/missing result, skip, disabled,
failure/error, unknown status and valid passing result with unrelated
skip. New tests prepared, not yet executed on the repository candidate.
No additional R5900 work or pin changes. Head retains [BACKEND] [C23].

### C6.17 — Complete VU0 decode classification comparison

C6.11 field sweep checks operands, flags, raw words, PC wrap and
cycle preservation but does not independently check all operation
classification enums. Reuse that exact sweep in a fixture-private
helper, with an optional --decode-sweep mode that emits one ordered
text row for each primary/selector/FD tuple and both decoded opcode
classification enum values. Normal no-argument CTest retains every
existing assertion and does not emit the rows. Fail on validation
or output errors. No production code or ABI changes.

Add the baseline ee_vu0_runtime_test target to C6 build and compare
the 262,144 emitted rows exactly between original and integrated
candidate (524,288 classifications). Require both processes succeed
and exact row counts before cmp. No padding, hash collision or
partial-prefix acceptance. This establishes equivalence to the
original decoder for this matrix, not independent ISA correctness.
Keep selected opcode assertions and VU0/PCSX2 differential gates.
Reject the additional PASS marker in negative guard tests.
No candidate compile, cross-revision run, merge or pin change.
Parent head retains [BACKEND] [C23], R5900 queue remains empty.

### C6.18 — Direct runtime cache provenance coverage

C6.15-C6.17 published at 385278f0b122dce9b45e03bd6aef02310cafcfeb
after successful parent BACKEND 48071365491 (15/15) and full C23
48071365515 (63/63). Cumulative BACKEND 450/450 across 30 runs.
R5900 remains 2507828b8cd599ddb3a8956d7caaf1b8be9e6df5.
New BACKEND 48074285039, C23 48074284950, R5900 48074284926.

Audit both native and legacy direct link source manifests:
ee_vu0.cpp remains a directly compiled TU; its new private header
is included by that TU, not a new separate compiler input. Native
link uses exact preprocessed per-object hashes and rechecks runtime
header inventory before publication. Legacy runtime_cache_key
recursively includes include, src/runtime and src/ee headers.
Neither VU header should enter the EE guest lowering fingerprint.

Extend existing BACKEND provenance fixture to both extracted VU
headers. Require host map addition/change/removal and unchanged
guest map, native/reference map agreement, stale translation receipt
refusal and restored acceptance. Also exercise legacy aggregate
runtime object key and reproducible legacy variants: addition and
content change invalidate; CRLF canonical key equals LF; removal
restores original keys. Use the real legacy key function, no cache
algorithm edits or synthetic compilation claims. Native per-object
preprocessing behavior source-audited only, not newly executed.
No additional R5900 changes, merge or pin update. New tests queued
under [BACKEND] [C23]; actual integrated acceptance remains pending.

### C6.19 — Actual legacy runtime object-cache regression

C6.18 remains queued at 45995395f98731b8da9fa815986ea61828fc78bc.
Published parent remains 385278f0b122dce9b45e03bd6aef02310cafcfeb;
R5900 companion remains 2507828b8cd599ddb3a8956d7caaf1b8be9e6df5.
Extend the existing LLVM-backed native-link fixture with a separate
minimal C++23 translation unit and both named private VU headers in a
disposable source tree. Invoke the real legacy cached_runtime_objects
implementation and existing configured clang++ driver. Count actual
compiler invocations via a wrapping observer (never a fake compiler).
Assert cold compilation, warm reuse, CRLF reuse, independent header
content changes requiring a real new object and key, restored canonical
keys requiring recompilation, and damaged object refusal/recompilation.
Authenticate each returned object against the actual receipt. Do not
require deterministic object bytes across independent compilations.
No production changes, additional CTest registration or dependencies.
This tests the legacy aggregate cache with synthetic source, not native
per-object preprocessing of the extracted R5900 implementation. New
fixture unexecuted; retain [BACKEND] [C23] for publication. No ref or
submodule changes; integrated [C6] acceptance remains outstanding.

### C6.20 — Native per-object VU header cache regression

C6.18 and C6.19 remain queued through
3a3593db6cb0d53b936f88d3ba578f4dd3cd90dc. Published parent
385278f0b122dce9b45e03bd6aef02310cafcfeb unchanged. Extend the
existing SDK native-link fixture to work on a disposable copy of the
R5900 include/src trees. On the original pin only, supply the missing
private headers and include the VU0 fragment from ee_vu0.cpp. When
integrated, use the actual extracted headers without source additions.
After the existing warm and changed-guest links, independently append
a harmless static_assert to each header and relink against the same
previous receipt. Require changed VU0 preprocessing and exactly one
miss (six hits); require seven hits for VU1 IR-only header changes.
Check header inventory, unchanged compile/source/batch identity, exact
object digests, reused flags, unchanged prior receipt and guest export
execution. Restore fixture header bytes after each case. No changes to
checkout, production cache algorithms, dependencies or test inventory.
Adds two links to the existing SDK fixture; no extra CTest job. Actual
integrated header coverage depends on the qualified R5900 pin. New
fixture unexecuted; retain [BACKEND] [C23], no ref or gitlink moves.

### C6.21 — Failed native header compilation and recovery

C6.18-C6.20 remain queued through
e730763e28c4c90405cc5d97ed107c66e4797d8c; published parent
385278f0b122dce9b45e03bd6aef02310cafcfeb unchanged. Parent R5900
48074284926 passed; BACKEND 48074285039 and C23 48074284950 active
at last check. Extend the disposable native-link fixture to append a
deterministically failing static_assert to the included VU0 header.
This must reach the real compiler rather than reuse its old object.
Require exit 1, exact diagnostic marker, no receipt on stdout and
removal of the entire failed destination. Verify the previous receipt,
library and all seven objects retain their hashes. Restore exact header
bytes in finally; link against the same previous receipt and require
seven authenticated reused objects, unchanged header/source/compiler
identity and successful guest exports. Recheck prior artifact hashes.
No synthetic compiler results, production changes, extra CTest jobs
or gitlink updates. Adds one expected failed link and one warm link.
Source review only; new regression unexecuted. On original pin uses
synthetic private VU0 header, on qualified integration uses real header.
Keep [BACKEND] [C23] at publication and [C6] for integrated acceptance.

### C6.22 — Mandatory SDK object-fixture execution

C6.18-C6.21 published at 53449fc944542fc36b5800120ff9a3d48085717a
following BACKEND 48074285039 (15/15), C23 48074284950 (63/63),
R5900 48074284926 (6 successful jobs, optional game matrix skipped).
Cumulative BACKEND 465/465 across 31 runs. New BACKEND 48077181364,
C23 48077181605, R5900 48077181336. Both gitlinks unchanged.
The previous SDK CTest regex and --no-tests=error only require at
least one selected fixture, not every required test. Replace the
Windows/Linux SDK steps with one shared CI-only wrapper: remove stale
JUnit evidence, run the same CTest selection once and require exactly
one executed passing result for each emit, batch and link fixture.
Reuse the C6 evidence parser with an explicit required inventory;
ordinary C6 semantics remain unchanged. Add parser coverage for a
missing native-link fixture and a complete passing inventory. Mark
native-link copied-source fixture mode as synthetic or actual and
reject a partial private-header pair. The qualified integrated C6
gate already requires both real files; no new production dependency,
no additional CTest execution, no pin or ref move. Source-reviewed
only; new wrapper/tests not yet executed. Retain [BACKEND] [C23].

### C6.23 — Exercise SDK evidence wrapper against real CTest

C6.22 remains queued at c6f2bc391b076d96c3f89f38aefc617faef59506.
Published parent 53449fc944542fc36b5800120ff9a3d48085717a unchanged.
Add a CI-only integration test to the existing C6 refusal guard step.
Use a disposable CTestTestfile.cmake with the three mandatory SDK
fixture names and real cmake -E true/false commands; no C++ build,
network or mocked CTest/JUnit output. Execute the actual wrapper with
a valid inventory, then independently omit, skip, disable or fail the
link fixture. Before each rejection obtain a genuine passing report
in the same directory. Require nonzero exit, absence of the 3/3
success marker, expected diagnostics and replacement of stale report.
Finally restore the inventory and require success. Local disposable
CTest 3.31.6/Python 3.13.5 experiment using the new test and equivalent
copies of the wrapper/parser logic passed (nine wrapper invocations).
Hosted candidate validation still pending. No additional production
fixture invocations, new CI jobs, production edits or dependencies.
Retain [BACKEND] [C23]. No published ref or gitlink changes.

### C6.24 — Select required companion acceptance gates

C6.22-C6.23 remain queued through b1cb6a4e86e54de20ea9b5d918ddd0320580718d.
Published parent 53449fc944542fc36b5800120ff9a3d48085717a unchanged.
C6.12 documents BACKEND, C23, GPU, VU0 and C6 as mandatory for
the actual integrated candidate. The shared opt-in selector previously
required separately spelling every tag. Explicit leading [C6] now
selects those four companion suites on the same PR or push revision,
in addition to the existing C6 equivalence and game-shard jobs.
This does not select unrelated suites or make [ALL] implicitly select
the one-time C6 gate. DOCS precedence and ordinary/manual selections
remain unchanged; manually dispatching only the R5900 workflow does
not dispatch other workflows. Add inline selector assertions for both
tag sources, push, DOCS precedence, nonleading tags and unrelated
suites. No production changes or new workflow jobs. Existing C6
candidate-tree guard still required; no integration or pin update
authorised. Source review only; hosted selector validation pending.
Keep [BACKEND] [C23] for the current queue; no [C6] until integration.

### C6.25 — Bind synthetic header fallback to original pin

C6.22-C6.24 remain queued through 9093696945408c951dd7cf826c21001030749438.
Published parent 53449fc944542fc36b5800120ff9a3d48085717a unchanged.
The native-link fixture previously allowed synthetic private VU
headers whenever both were absent, regardless of the source revision.
Require Git HEAD of the original source to equal the exact pre-C6
pin before supplying synthetic headers. On other revisions both
real headers must be present; partial inventory still rejected.
No production admission change. Retain native-object JUnit reports
from both SDK jobs as separate seven-day artifacts on success or
failure. Missing evidence still fails the C6.22 wrapper; artifact
upload warnings do not replace test validation. Reports preserve
fixture diagnostics for inspection of synthetic versus actual mode.
No extra compilation, CTest run, workflow job or dependency.
Source-reviewed, not executed; hosted validation remains pending.
No ref or pin changes. Retain [BACKEND] [C23] at publication.

### C6.26 — Preflight integrated source before expensive compilation

C6.22-C6.25 remain queued through f570768938e4ba2d3c34a4a258b9f06422cbbb10.
Published parent 53449fc944542fc36b5800120ff9a3d48085717a unchanged.
BACKEND 48077181364 and R5900 48077181336 successful; C23 48077181605
still active at last check. Explicit C6 now runs the same qualified-tree,
gitlink, tracked-source and required-file guard immediately after checkout,
before CMake setup or configuration. The full equivalence gate rechecks
the same conditions after compilation. Add --preflight mode to the
existing script, not a second implementation or an alternate acceptance
route. Negative fixture invokes both modes for mismatched gitlink,
unqualified tree and actual original pin when present; rejects preflight
success marker as well as existing acceptance markers. Preflight PASS
means source admission only, never compiled or runtime equivalence.
No new CI jobs, compilation, production changes or dependencies.
Source-reviewed, unexecuted; no ref or pin moves. Retain [BACKEND] [C23].

### C6.27 — Retain cross-revision acceptance transcript

C6.22-C6.26 published at ad6a87191bbf6302d7d458d3767a52eb61b38830
after BACKEND 48077181364 (15/15), C23 48077181605 (63/63),
R5900 48077181336 (6 executed successes, optional game matrix skipped).
Cumulative BACKEND 480/480 across 32 runs; both SDK native-object
fixture steps executed successfully at the previous parent revision.
New BACKEND 48080329481, C23 48080329566, R5900 48080329555.
Queue a CI-only evidence change: print the exact baseline and candidate
tree identities and SHA256 of both complete VU0 decoder sweep outputs
after exact row-count and cmp checks. Keep the comparison itself
unchanged; the digest is additional evidence, not a replacement.
Capture stdout/stderr of the existing C6 equivalence command using tee
with explicit pipefail so compiler/test failures cannot become success.
Retain transcript for 30 days on explicitly selected C6, including
failed comparisons where the step ran; preflight/build failure may
leave no transcript, so upload warns rather than inventing evidence.
No extra build, test execution, CI job, dependency or production edit.
Source-reviewed, not executed. No branch or gitlink changes in this
batch. Retain [BACKEND] [C23], and [C6] only upon authorized integration.

### C6.28 — Exercise all seven CTest shards

C6.27 remains queued at 0e14d3e61b5f337bc6bc36c288863727bdb99c6b.
Published parent ad6a87191bbf6302d7d458d3767a52eb61b38830 unchanged.
Remove any previous shard JUnit report before metadata/inventory
validation in both ordinary and C6 modes. Require --no-tests=error
when executing the selected CTest regex, so an empty execution cannot
silently pass. Add a real CTest disposable inventory regression to
the existing R5900 acceptance guard step. All seven shards must
execute exactly once across the 23 mandatory fixture names and one
extra fixture; game shards retain their exclusive assignment.
Reject a disabled mandatory game fixture in C6 mode. Reject a
missing game fixture in both ordinary and C6 modes and verify stale
JUnit removal even on early inventory rejection. Restore and rerun
the fixture to establish recovery. No C++ compilation, new CI job
or production change; synthetic fixture execution tests the CI
orchestration only, not the actual guest behavior. Source-reviewed;
hosted candidate validation outstanding. No ref or gitlink moves.
Retain [BACKEND] [C23] when publishing.

### C6.29 — Bind equivalence inputs to the parent revision

C6.27-C6.28 remain queued through 772452307ea2f0cd1d5bce06c943381aec6acb35.
Published parent ad6a87191bbf6302d7d458d3767a52eb61b38830 unchanged.
The C6 source guard previously checked R5900 cleanliness but did not
reject modified parent-owned comparison fixtures and shared code.
Capture the exact parent HEAD and require a clean tracked parent diff
at admission and before the final acceptance marker; ignore submodule
worktree dirt in this parent check only, not changed gitlinks. Retain
the separate R5900 tracked-status check and repeat it at completion.
Require configured CMake test, tool, workspace, Python and common-root
paths to match the exact parent inputs used for baseline configuration.
Extend the existing disposable Git rejection fixture to cover staged
and unstaged parent changes in both invocation modes and restoration.
No new build, job, dependency or production change. Source review only;
new checks not executed. Tracked-input check is not a claim about all
untracked or external toolchain inputs. No published ref or pin moves.
Retain [BACKEND] [C23] for publication.

### C6.30 — Match host build configuration

C6.27-C6.29 remain queued through c9d289b38b5169b823cde899deb547ea3e5ff2d3.
Published parent ad6a87191bbf6302d7d458d3767a52eb61b38830 unchanged.
Both pinned R5900 CMake revisions declare the same host IPO and
warning-policy options. Extend the C6 cache comparison to require
compiler paths, build type/generator, C/C++ and linker flags,
BUILD_TESTING, IPO and warning options and existing GPU toggles.
Compare optional toolchain, compiler-target, launcher, sysroot and
generic IPO settings when present; distinguish absent versus empty
values and refuse duplicate entries. Print matched values to the
existing C6 evidence transcript. The shared shell comparator is
exercised by the existing guard fixture with disposable cache files:
equal, missing required option, changed IPO, one-sided launcher and
duplicate entry, followed by restored equality. No additional build,
CI job or production changes. Source-reviewed only; new checks not
executed, and this is a cache-level comparison rather than complete
compiler command-line equivalence. Both pins unchanged.
Retain [BACKEND] [C23] when publishing.

### C6.31 — Correct shard regression and integrate the qualified R5900

Maintainer explicitly authorised closing C1-C6 as PR #207, squash-merging
R5900 PR #15 and opening a separate C7 cleanup PR after parent acceptance.
C6.27-C6.30 published at 912a33a4959e123e72f604e680d18ad66f881798.
Previous BACKEND 48080329481 (15/15), C23 48080329566 (63/63),
R5900 48080329555 (6 executed successes, optional matrix skipped).
Cumulative BACKEND 495/495 across 33 completed runs.
R5900 parent run 48083265264 failed in the new disposable CTest shard
regression before production configure/build: --no-tests=error returns
nonzero for a disabled-only shard before the parser emits its diagnostic.
The shell refusal fixture, evidence parser and native wrapper regression
passed. Require nonzero exit, no acceptance marker and an actual disabled
JUnit entry; accept either CTest's no-tests diagnostic or the executed-pass
parser diagnostic. Reproduced locally with CTest 3.31.6 and Python 3.13.5;
the corrected disposable regression with equivalent copies of the runner
and parser passed (all seven shards, rejection paths and recovery).
R5900 standalone run 48069187856 passed at 2507828b8cd599ddb3a8956d7caaf1b8be9e6df5.
R5900 #15 squash-merged to main at 75d7273324a2873b2ab36db254e7d6e8130a24e5.
Its tree is exactly the qualified 55c3c9c89165b61f2de6cc7c05dd639abfe50b22.
Update only the R5900 gitlink to this merged revision. R3000A remains
b9133c7cd7ab4685ccc1c3c8e6f9cf011b708a4c. Publish the CI fix and integrated
pin together to avoid a redundant full build; supersede the incomplete
old-pin runs, do not claim acceptance from them. Select [C6] [BACKEND]
[C23] [GPU] [VU0] and require actual executed companion suites and
seven CTest shards plus the cross-revision/legacy checks. No additional
structural work in C6. Parent remains unmerged until integrated acceptance
passes. C7/C8 cleanup and final review belong to a new PR based on
the actual C1-C6 parent squash commit; no new unrelated work in #207.

## ER1.1 — Production decoder baseline inventory

Build the real r5900/src/ee/decoder.cpp directly in a parent-owned C++23
test executable, linked only to the independent installed reference.
The CPU build options remain OFF; no ee_core, runtime or LLVM dependency.
Enumerate each scalar/COP2 reference leaf's canonical and six alternate
free-field patterns, one-bit mutations of all 32 positions, and all 64
primary selectors with seven patterns. Deduplicate words and compare at
four guest PCs including high-region and 32-bit wrap boundaries.
Record each raw word, PC, exact reference identity/status, production
mnemonic/status, raw-field and scoped direct-target result to a
deterministic TSV. Compare raw rs/rt/rd/sa/funct, signed/unsigned immediate
and input identity; independently compare J/JAL and primary conditional
branch targets for recognized, production-valid samples. These invariants
must pass; status differences and grouped mnemonic differences are
observations, not automatic defects. Report aggregate status-pair counts.
No lowering or execution-coverage claim, no full 32-bit exhaustive sweep,
no VU micro decoder comparison yet. Both CI platforms fetch the already
pinned R5900 submodule; retain synthetic inventory for seven days.
Reference and CPU pins unchanged. Source reviewed, not compiled or run.
Next: classify actual report differences, add focused semantic identity
mapping rather than treating grouped mnemonics as instruction identities.

ER4.5e.2 corrective candidate: REFERENCE 48299414992 Linux job
148287474624 generated the native fixtures but failed compilation of
both execution targets with -Werror=sign-compare at the branch target
comparison (signed decoder storage versus unsigned guest address).
Compare the decoder target as uint32_t, preserving modulo-2^32 address
bits, including wraparound. No expected-count or production changes.
Isolated C++23 GCC warnings-as-errors conversion check passed for all
32 PC/displacement pairs; this is not actual decoder or native execution.
Hosted acceptance remains blocked pending corrected Linux/Windows
execution, baseline and integration. ER4.5e.3 remains next.

ER4.5e.2 corrective 9e95e893 published after Windows confirmed the same
C4389 signed/unsigned mismatch; R5900 build and three fast shards and
integration passed on 53262841. New REFERENCE 48300856085, R5900
48300856292 and integration 48300856114 require actual acceptance.
ER4.5e.3a historical inventory: 492 COP1 raw selected result values
(491 historical mathematical matches), nine indexed transcripts;
32 raw root rows, 18 exact existing corpus intersections (9+9), both
result ledgers match all 18. New exact overlap test reuses existing
root execution; 1291 native modules unchanged. 14 uncovered raw root
rows remain, including the one-ULP RSQRT discriminator. No flag or
physical hardware claim. New integrated harness not executed.

ER4.5e.3b adds all 14 previously uncovered raw historical root rows
(1 SQRT, 13 RSQRT) to the existing operand corpora, no additional
emitted modules. Exact production projections from pinned signed-digit
IR helper a50c0507889cdf838420d914a1c6a9cd222dcb9f: independent
32-bit recurrence translation reproduced all 86 prior SQRT and 56
prior RSQRT production words, then all 14 new recorded words.
Historical mathematical reference retains exact 1/sqrt(25)
3e4ccccc vs recorded/production projection 3e4ccccd. All other
new reference result words match the previously verified raw historical
subset. Causes are separately derived from accepted scoped policies,
not historical observations. Static and integrated expectations updated:
SQRT 87 operands, 2088 execution/refusal cases per harness; RSQRT 69
operands, 1432 cases per harness, category counts 776/240/416/0,
cause counts 748/100/504/80. The full historical root ledger now
requires 10 SQRT and 22 RSQRT records, 1 exact reference discrepancy,
zero projected production differences. Native inventory unchanged at
1291. Mechanical source checks only; actual new native/reference
execution awaits CI. No new hardware measurement or production changes.

## ER4.5e.3c — Historical comparison and conversion vectors

Pinned ps2autotests 97469ffbed8631277b94e28d01dabd702aa97ef3,
compare.expected blob 2fe6dcb3c2e92012a4e07522e4863a51184e837f,
convert.expected blob 1bbd5484438321d775f92cbe8a1d9341c668d7ba.
Selected raw rows exactly as in the independent historical checker:
23 operand pairs × four comparison selectors (92 FCC0 observations),
21 raw input words × two conversion selectors (42 FD observations).
Independent integer/BigInt source-level projection matched 134/134
recorded results. Historical expectations are asserted directly against
actual reference retirement and existing canonical native functions
(C.F/EQ/LT/LE fs1 ft2 fd0; CVT.W.S/CVT.S.W fs1 fd2 ft0).
Four canonical initial FCSR words, full unrelated state preservation,
expected 536 native calls per optimization level and 536 actual RAM
callback refusals per harness. These are synthetic state controls, not
historically observed flags or additional independent hardware results.
No duplicate emitted modules (1291 unchanged), no production or pin
changes. Integrated execution pending. Next historical raw arithmetic
and MAC families, with evidence-based exact discrepancy disposition.

## ER4.5e.3d — Historical raw arithmetic vectors

At 509cd2fd all 17 workflow conclusions passed; REFERENCE Linux
148296456358 and Windows 148296456424 each reported root ledger
sqrt=10 rsqrt=22 reference_differences=1, native O0/O3 each
2088 SQRT and 1432 RSQRT; R5900 three fast shards and integration
passed. Published ER4.5e.3c 62228562 via checked fast-forward.

Pinned ps2autotests arithmetic.expected blob
60739a74b0730336fca22045fe267498a5770198 at
97469ffbed8631277b94e28d01dabd702aa97ef3: 9 raw operands each for
ABS/MOV/NEG (27), 19 ordered pairs each for ADD/SUB/MIN/MAX/ADDA/SUBA
(114), 141 selected historical observations. Independent BigInt
mathematical projection matched all 141; one-guard-bit ADD/SUB
translation from production helper 1aaf7a808aced6a7042f52c15169e4caa417ca9d
matched the 38 raw ordered ADD/SUB results and derived cause words;
ADDA/SUBA reuse the same primitive and independently recorded
destination results. Raw unary and MIN/MAX projections also match.
Nine existing canonical native instructions reused, four canonical
initial FCSR states; expected 564 execution cases per harness,
564 native O0/O3 calls each and callback refusals. Historical
destination observation separate from synthetic flags and latch
expectations, including overflow. No native module count change
(1291), production or pins changed. New integrated test not run.
Next ER4.5e.3e selected MUL/MULA/DIV and MAC observations.

## ER4.5e.3e — Historical MUL/MULA/DIV raw vectors

Pinned ps2autotests muldiv.expected 1b7e23fb49b4f48937e9a563734a5fb471cfc109
at 97469ffbed8631277b94e28d01dabd702aa97ef3: 19 ordered raw pairs,
three selectors, 57 selected historical observations. Independent
integer mathematical and production helper projections (Booth/carry-save
MUL e358f0cd33d9ef4df1000cb0e1c7b12497f5a4d7 and radix quotient
a50c0507889cdf838420d914a1c6a9cd222dcb9f) reproduced all 98 existing
MUL/DIV ledger words in both models, with exact causes, and all 57
historical result observations (MULA repeats recorded MUL destination
values). Three existing canonical native instructions, four initial
canonical FCSR states, 228 additional execution cases/refusals per
harness, 228 native calls per optimization level. Cause masks
0xc000 (MUL/MULA) and 0x30000 (DIV), sticky bits and ACC overflow
latch expectations are synthetic controls, not recorded observations.
No new emitted modules (1291), production or pin changes. New
integrated test not compiled or executed. Selected historical coverage
364/492 including queued work; 128 MAC observations remain.

## ER4.5e.3f — Historical MAC raw vectors

Pinned ps2autotests muldiv.expected 1b7e23fb49b4f48937e9a563734a5fb471cfc109
and muldiv.cpp 20ac1c7c8b1a5d5648e67e67d25e65254f2977f9 at
97469ffbed8631277b94e28d01dabd702aa97ef3. Selected 32 raw observations
each MADD/MSUB/MADDA/MSUBA, 128 total. Independent staged mathematical
and production helper translations cross-checked all 53 accepted MUL
and 80 MAC ledger entries with exact result/cause/sticky projections.
Both models match all 128 historical destination results. Source
SET_ACC_U32 uses ADDA(raw,-0); all selected input ACC values project
to exact raw bits and clear overflow latch. PRINT_ACC uses MADD(-0,+0);
all 128 source readback projections also match recorded readback
(64 FPR-destination preserved ACC, 64 ACC-destination results).
Do not mistake this for a physical latch measurement or direct
historical ACC read. Test uses explicit synthetic initial clear latch
and four canonical FCSR words, direct destination result, unrelated
state, cause/sticky/latch checks and callback refusal, reusing four
canonical native fixtures. 512 additional cases per harness and
native O0/O3 each, no new emitted modules (1291). Setup/readback
mechanically projected, not separately replayed in this harness.
All 492 selected historical rows now incorporated, 491/492
mathematical and 492/492 production projected matches, with the
one exact known RSQRT difference. Named constants and other
transcript observations outside selected scope. New integrated
test uncompiled/unexecuted; no production or pin changes.
Next ER4.5f discrepancy consolidation then ER4.6 combined acceptance.

## ER4.5f — COP1 discrepancy consolidation accepted

At executable HEAD 2eb7a357dac79583fc3e68012a1da85c058443fb, tree c70122db93cac8751f85ca8e5d3f2cf19e927784, all 17
workflow conclusions passed. REFERENCE 48305151323 actual Linux
148307549059 and Windows 148307549139 each passed eight foundation
and three execution CTests, identical COP1 counters. All 492 selected
historical result rows now covered; production 492/492, mathematical
491/492, exact RSQRT witness retained. New arithmetic/MUL-DIV/MAC
564/228/512 native calls per level, all passed. R5900 actual build and
three fast shards and integration passed; optional game matrix skipped.
See ER4.5f in docs/emotion-engine-reference-integration.md for numerical,
representation, latch, FCSR, branch and scope dispositions and
optimisation constraints. No production changes or pin movement.
This is a documentation-only acceptance record, not a new executable
validation. ER4.6 combined CPU acceptance next, then ER5.


ER4.6 scoped combined CPU acceptance reviewed at actual executable
2eb7a357dac79583fc3e68012a1da85c058443fb: REFERENCE 48305151323
Linux 148307549059 and Windows 148307549139, all 38 callback and 39
native metric lines equal cross-platform, O0/O3 39/39 equal each.
All 17 workflow conclusions success; actual baseline build and
three fast shards, integration and R3000A passed, optional matrix
skipped. Generator reconciles 1194 single-word + 97 CFG modules =
1291; COP0 helper/recognition/refusal observations not native counts.
Existing exact COP0/COP1 residual ledger preserved. ER4 accepted
within scope; no new production defect, executable/pin change or
hardware/retail claim. ER5.1a started: existing Linux foundation
VU upper/lower 10240/10875, VU0 fetch/literal/branch 640/20/8192,
VU1 CFG/literal 56/20, zero failures; VU1 lifter is not native
execution. Next ER5.1b actual pinned API and macro/micro interpreter/
native capability inventory, reuse existing suites; then ER5.2.


ER5.1b source inventory complete at existing pins; VU state, local/
micro execution, COP2 transfer, numerical/observed candidates and
production macro, interpreter and AOT boundaries mapped to existing
test paths. ER5.2a extends existing standalone VU0 runtime consumer:
seven VI ALU operations, expected 5632 independent comparisons
(2048 binary, 2048 signed Imm5, 1536 split Imm15), 1408 zero
destinations, all 16 VI backing words preserved except admitted low
halfword writes, dirty VI0 and selector/PC/TPC checks. Source-reviewed,
not yet compiled/executed; hosted REFERENCE required. No production
or pin edits. Next ER5.2b VU1 VI and register/lane transfer comparisons.


ER5.2b queued: extracted unchanged shared VI corpus, VU1 bounded
interpreter 5632 expected independent integer comparisons + 192
MOVE/MR32 lane transfers; canonical VI0/VF0, all masks, aliases,
full VI/VF/ACC, data RAM/PATH1 and E-delay completion checks.
Explicit run_slice avoids native AOT; no timing/native claim.
New integrated ee_core CTest and REFERENCE build/run steps.
No production or pin changes; source review only, hosted validation
pending. Next ER5.2c VU0 lane/transfer and MFIR/MTIR.


ER5.2c prepared: shared transfer projection and exact selector
encodings; VU0 832 expected lower transfer cases (192 MOVE/MR32,
512 MFIR, 128 MTIR), VU1 adds 640 MFIR/MTIR to prior 5824
expected calls. All VF/VI and ACC checked; dirty VU0 zero storage
and upper VI halves retained, canonical VU1 zero storage. Source
review only, hosted validation pending. No timing, dual-issue or
native claim, no production/pin changes. Next ER5.2d random and
conversion boundaries.


ER5.2d: REFERENCE workflow repaired from 14429a4f baseline (only
one target addition + five VU1 test step lines); malformed earlier
workflow meant missing validation at 5e715cf3. Acceptance blocked
until both platforms execute. Shared random and exact fixed conversion
corpus adds 640 random + 1024 conversion calls per unit; 128 VU0
RNEXT VF0 observations, source predicts 112 unchanged-R differences,
tracked separately from unexpected failures. No production/pin
changes. Expected total ER5.2 16256. Source review only. Next
ER5.2 acceptance and ER5.3 numerical FMAC.


ER5.3a queued at published dca8c94b: 2176 expected exact
normal FMAC cases per unit, 4352 combined; 17 vector/broadcast
selectors, all masks, distinct/alias/VF0 destinations. Pinned
mathematical candidate result words compared to actual
VU0 callback and VU1 interpreter; full VF/VI and ACC preservation.
No flags or physical timing/native claim, no production or pin
changes. Source-reviewed only. Repaired REFERENCE is running;
ER5.2 acceptance still blocked pending actual Linux/Windows.
Next ER5.3b rounding-sensitive model comparisons.


ER5.2 REFERENCE both platforms passed on dca8c94b (48312398844):
8128 calls per unit, 112 known VU0 RNEXT VF0 differences,
zero unexpected failures, 8+3+1 CTests each. ER5.3b prepared:
4608 ordered raw-word ADD/SUB/MUL cases per VU (9216 selected
lanes), strict source-observed match and separate mathematical
difference counts. No production/pin changes; source review
only. Next ER5.3c ACC and staged MAC chains.


ER5.3c prepared at 079a3bda: 3840 expected two-pair ACC/MAC
chains per VU, 7680 pairs each; five ACC producers, four MAC
consumers, three raw snapshots, four explicit overflow latches,
independent first/second masks. Strict source-observed final
VF/VI/ACC/latch checks; VU1 E delay pair active. No flag/timing/
native claim, no production/pin changes. Source review only.
Next ER5.3d I/Q, broadcast ACC, ABS/MIN/MAX boundaries.


ER5.3d queued: 53 upper selectors, 5088 expected scalar,
broadcast ACC and raw extrema comparisons per VU. Three
snapshots, two layouts, all masks; distinct seeded I/Q,
VF0, full VF/VI/ACC/latch preservation. Source-observed
arithmetic and mathematical raw ordering kept separate;
no timing/native claim, no production/pin edits. Source
review only. Next ER5.3e outer product and broadcast VF MAC,
historical numerical corpus reconciliation.
