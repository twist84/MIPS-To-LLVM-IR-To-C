# EmotionEngine-Reference integration (ER)

## Accepted starting point

C1–C6 structural refactoring closed in #207; parent main
`bf452cab75bc5f739662b04eedc08df737a2cbe6` has the exact accepted
integrated tree `1a1163a8fd735d82557d926dda524d05203ea2a0`.
R5900 #15 squash pin `75d7273324a2873b2ab36db254e7d6e8130a24e5`;
R3000A unchanged `b9133c7cd7ab4685ccc1c3c8e6f9cf011b708a4c`.
C6 integrated validation: BACKEND 15/15, C23 63/63, R5900 10/10 jobs
(223 CTest results including all 23 mandatory fixtures; cross-revision
IR equality, 262144 exact decoder comparisons and independent legacy
build), GPU 5/5, launcher 2/2, VU0 2/2, R3000A 2/2, integration 2/2.
101/101 jobs across these eight workflows at `b7dc2b43`; no retail
or physical accuracy qualification. C7/C8 deferred by owner.

## Design and boundaries

Maintain the [independent reference](https://github.com/twist84/EmotionEngine-Reference)
as an architectural evidence and differential-test provider, not the runtime
implementation. Production retains existing ABI, ordering, provenance and
dependencies. Do not automatically equate selector recognition, architectural
legality, production support or evidence-model agreement. Preserve unknown,
out-of-contract, historical, mathematical, source-observed and disputed
results separately. No physical hardware or cycle-accuracy requirement
beyond existing observable-behavior acceptance.

No reference licence has been selected. Owner authorised research integration,
not licence selection, vendoring, packaging or redistributing reference source,
generated data or proprietary inputs. The opt-in CI consumer checks out the
separate owner repository at an exact revision and installs to temporary runner
storage solely for testing; no reference package is uploaded. Normal builds
never fetch or link it. Resolve reuse rights before any production adoption or
redistribution. Keep private game binaries, address inventories and captures
out of public repositories and CI artifacts.

## Roadmap

| Phase | Deliverable and acceptance |
| --- | --- |
| ER0 | Exact revision pin, opt-in installed-package consumer and version/schema checks on Linux and Windows; disabled build independent |
| ER1 | Decode/operand and implementation-support inventory; explicit alias, reserved/context and unknown dispositions, VU literal/control/field comparisons |
| ER2 | Revalidate EE ELF symbol bounds/strides and Sony IRX/ERX relocation gaps; directed malformed and valid fixtures, preserve mapping and ABI |
| ER3 | Read-only candidate reconciliation against existing discovery, pointer/guard/data-flow and cross-build evidence; no automatic ownership or address transfer |
| ER4 | Isolated scalar/MMI/COP0/COP1 reference comparisons against interpreter, lifted IR and native results; raw state and exact operand/flag boundaries |
| ER5 | VU0/VU1 decode, local execution, FMAC/FDIV, VI/VF/ACC and Q/P dependency/scheduling tests; preserve timing and publication observability |
| ER6 | DMAC/VIF/GIF/GS/SIF/IPU/IRQ boundary comparisons using explicit transport and completion inputs; no inferred physical arbitration |
| ER7 | Existing capture and isolated replay adapters, image lifecycle and identity checks, first divergent checkpoint and multi-oracle reports |
| ER8 | Opt-in candidate optimisations qualified with independent state comparisons, existing acceptance and matched profiles; no speculative performance claims |
| ER9 | Exact integrated validation, applicable production gates, reference evidence/residual disposition, docs and acceptance |

ER1–ER3 first; ER5 and ER8 high practical priority. Each production change
gets a separate scoped submodule PR where appropriate; pin only tested
integrated revisions. Do not expand C6 tooling or start C7 until requested.

## ER0.1 — Installed-package consumer

`tests_reference/revision.txt` pins `0a19662eda9a8c9a55a13492f6d331290ee9f537`.
The [reference Linux/Windows run 48088161726](https://github.com/twist84/EmotionEngine-Reference/actions/runs/48088161726)
and [sanitizer run 48088161340](https://github.com/twist84/EmotionEngine-Reference/actions/runs/48088161340)
completed successfully at that revision. Newer reference work does not silently
change the pin. Package 0.1.0, C++ interface, interchange and source schema 1
are checked separately. The expected revision printed by the smoke test is
not an embedded package provenance guarantee: CI verifies the checked-out Git
commit and installs the package from it; local users must establish the same
source identity before installing.

`MIPS_BUILD_EE_REFERENCE_TESTS` defaults OFF. Enable [REFERENCE] explicitly
in a leading PR/commit tag or manually dispatch; [ALL] deliberately does not
select it. Both platforms use the existing setup actions and a temporary
installation; no emulator, LLVM SDK or Python runtime is required; ER1 adds the
pinned R5900 submodule for standalone production comparisons. A disabled configure checks that no reference
package is required. The initial C++23 contract exercises scalar/COP2
selector access, VU literal handling and signed extraction; it is a package
smoke test, not production differential parity. Hosted ER0.1 passed on both platforms at 20332832 (REFERENCE 48090750367).

### Local Windows developer command prompt

Assume the parent is at this branch and the independently checked-out
reference source is available at the sibling path. Verify the revision
before installation:

```bat
git submodule update --init r5900
git -C ..\EmotionEngine-Reference rev-parse HEAD
cmake -S ..\EmotionEngine-Reference -B build-reference-install -G Ninja -DCMAKE_BUILD_TYPE=Release -DEE_REFERENCE_BUILD_TESTS=OFF -DEE_REFERENCE_BUILD_TOOLS=OFF -DEE_REFERENCE_INSTALL=ON
cmake --install build-reference-install --prefix "%CD%\build-reference-prefix"
cmake -S . -B build-reference-consumer -G Ninja -DCMAKE_BUILD_TYPE=Release -DMIPS_BUILD_R5900=OFF -DMIPS_BUILD_R3000A=OFF -DMIPS_BUILD_EE_REFERENCE_TESTS=ON "-DCMAKE_PREFIX_PATH=%CD%\build-reference-prefix"
cmake --build build-reference-consumer --parallel 2
ctest --test-dir build-reference-consumer --verbose --output-on-failure --no-tests=error -R "^ee_reference_(contract|decoder_inventory|vu_decoder_inventory|vu_runtime|vu1_lifter|elf_inventory|sony_module|discovery)$"
```

Require the first command to match revision.txt; do not silently switch a
developer's reference checkout. Same flags apply to Linux with native paths.

Next ER1.1: audit actual R5900 decode enums, status and aliases; compare
bounded canonical samples from the pinned reference with the production
decoder in a separate parent test target. Report disagreements without
treating implementation support as architectural legality. Establish
an exact baseline before changing production code.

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

## ER1.2a — Scoped grouped identity projection

The test-only decoder_identity.h maps 90 explicit production diagnostic
group/selector combinations from the pinned R5900 decoder and opcode
headers. SPECIAL shifts, HI/LO, arithmetic, conditional moves and traps,
REGIMM immediate traps, COP0/COP1 branches, TLB operations, COP1 transfer,
control and scalar arithmetic groups are covered. Each mapping has a
canonical actual-decoder fixture, plus an invalid-status negative check.
The inventory retains all existing columns and appends the mapped name and
name observation, with separate aggregate counts. Reference names are not
used to populate the production map. A mapped-name match is only a
source-inspected selector/name observation, not execution parity; unknown,
unmapped and spelling differences remain unresolved. MMI layout and COP2
macro groups are not inferred here. No production code or pins changed.
Source reviewed; compilation, execution and actual discrepancy disposition
remain pending hosted validation.

## ER1.2b — MMI and COP2 selector coordinates

Test-only production selector projection uses the actual decoded opcode,
validity and selector fields to derive mask/value coordinates for MMI
primary and nested groups, COP2 SPECIAL1/SPECIAL2, transfers and branches.
Compare these coordinates with the independent reference leaf without
assigning a reference mnemonic to a generic production diagnostic name.
Invalid production results do not receive a projected identity. Directed
fixtures cover named and reserved selectors and both transfer interlock
variants. Extend the deduplicated synthetic input inventory with all
MMI funct/sa combinations, COP2 macro funct/destination combinations,
all 128 SPECIAL2 selectors, transfer funct fields and branch rt fields.
Retain the previous TSV columns and append coordinates, selector outcome
and independent observed-support-rule status; the existing production
status remains separate. A coordinate match is not lowering or execution
parity. Mask differences and missing selectors remain observations.
No production code or pins changed; source reviewed, not executed.

## ER1.2c — Hosted inventory disposition and explicit aliases

At published 596020da, [REFERENCE 48094104509](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48094104509)
passed both consumer tests on both platforms. The retained TSVs are
byte-identical (4493054 bytes, SHA-256
0855ff894aa972e3a5120d381e6880521d88a30dd2d494cefb2c72d5c70cfd76).
Per platform: 387 leaves, 12273 unique words, 49092 comparisons,
zero raw-field and scoped direct-target mismatches. Recognized/valid
39100; recognized/unsupported 16 (four canonical TLBR/TLBWI/TLBWR/TLBP
words, explicitly unsupported); outside observed support/unsupported
2932 and /invalid 1132; unknown/invalid 5408 and /unsupported 504.
No reference-unknown production-valid sample. Unknown/unsupported
126 words are generic COP0/COP1 fallbacks, not established instructions.

2960 unique unresolved name differences: 2373 generic COP2 macros
(all recognized/valid), 483 COP1 scalar spelling differences,
79 COP0 transfer forms (all outside observed support and unsupported),
21 CVT.S.W spellings and four COP2 interlock suffixes.
The 28 explicit encoding-scoped alias rows classify the COP1
and interlock spelling differences without altering raw words or either
status. Canonical actual/reference fixtures and negative mask checks
are added. COP0 unsupported transfers remain contextual observations;
generic macro names require ER1.2b coordinates, not inferred mnemonics.
No new candidate execution or production change claimed.

## ER1.3a — VU0 microinstruction decoder inventory

Compile the real private ee_vu0_micro_decode.h fragment directly into a
separate parent-owned consumer, without the runtime or LLVM. Use production
enum names (explicit normalized spelling projection) and independent
reference identities. Sweep every 11-bit low selector with five operand
patterns on both halves, all 128 lower primary selectors, and every
reference VU leaf. Compare raw opcode, VF and narrowed VI indices and
destination mask; retain raw production enum, names and recognition/name
observations in a deterministic TSV. The actual little-endian word reader
is also exercised. Field mismatches are hard failures; recognition/name
differences are evidence for review. Hosted REFERENCE runs all three
consumer tests and retains both synthetic reports. This is a VU0 decoder
test, not VU1 execution, pair literal gating, runtime flag normalization,
branch target execution or timing validation. These require later scoped
comparisons. No production source or pin changed. Not yet compiled/run.

## ER1.2b/c — Retained report disposition

At a2808cd5, REFERENCE 48095947072: both decoder inventory TSVs
byte-identical, 9275933 bytes, SHA-256
9984595edf7311e67f5bf132f248c5545c3100205783f3180d3296931cb7f582.
16900 unique words, 67600 comparisons per platform. Of 3066 remaining
unique name observations, 2987 generic VU0 macros have agreeing
selector coordinates and 79 are unsupported COP0 transfers. All 288
unprojected reference selector words are COP2 transfers outside
observed support and production-invalid (72 each QMFC2/CFC2/QMTC2/CTC2).
No projected coordinate conflicts or production-only projected selectors.
No execution equivalence is inferred.

## ER1.3b — Actual VU0 pair and relative branch comparison

Compile the existing standalone ee_vu0.cpp implementation into a separate
test (as the existing production JIT helper does). Compare real fetch
against reference pair raw words/control bits (640 cases: four byte PCs,
all 32 control combinations, five lower patterns). The runtime normalizes
flags in reverse bit order relative to the reference raw control field.
Compare 20 I-bit execution cases against the reference literal result,
including branch-shaped and reserved-looking values. Compare all 2048
signed relative branch offsets at four byte PCs using actual two-pair
execution (8192 cases); verify wrapped PC, TPC and cleared pending branch.
This does not cover VU1 execution, conditional branch predicates, cycle
accuracy or all upper/lower side effects. All four consumer tests are
selected by REFERENCE. Source review only; no candidate build/run yet.

## ER1.3 validation — Windows alignment diagnostic correction

At f5d56356, REFERENCE 48097341602 Linux passed all four tests:
VU upper 10240 words (7915 name agreements, 2325 both unknown),
VU lower 10875 (1120 name agreements, 9755 both unknown), zero
classification or raw field mismatches. All 640 fetch, 20 literal and
8192 relative branch runtime cases passed. Windows stopped at compilation
of the VU consumer targets because MSVC C4324 reports intentional padding
in the existing alignas(16) s_ee_vu0_state under /W4 /WX. Suppress only
C4324 for the two standalone VU test targets; retain /W4 /WX, other
warnings, Linux options, production layout and all tests unchanged.
Windows results remain pending correction validation.

## ER1.3c — VU1 lifter CFG and literal admission

Separate optional consumer compiles the actual VU1 textual IR emitter
(ee_vu1_ir.cpp) and calls vu1_lift_program_ir. 56 synthetic unconditional
branch graphs (four start PCs including 0x3ff8, fourteen displacement
boundaries), E on the delay pair, expected three reached slots derived
from the reference 16 KB relative target. Compare both admission and
emitted reached sets. Self and delay targets are excluded from this
terminating fixture. 20 I-bit literal/straight-line admission cases
verify branch-shaped lower words do not create CFG branches and the
two-pair E termination wraps correctly. This checks admission and
IR metadata, not execution of the emitted LLVM IR, VU1 interpreter
parity, or native performance. Add fifth test to REFERENCE. No production
source or pin changes. Candidate not compiled or executed.

## ER1.4a — Accepted VU0 evidence and scoped regression gates

At 77755aad, [REFERENCE 48098675321](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48098675321)
passed four actual CTests per platform; the Windows C4324 correction
is validated. The VU decoder TSVs are byte-identical (969758 bytes,
SHA-256 1382e507ee40b4c1e851c428d3305e1cda52d779c90bf7fafd270d58939f0f4e).
Per platform: 21115 VU words (9035 name agreements and 12080 both
unknown), zero raw-field and identity mismatches; 8852/8852 actual
VU0 fetch/literal/branch cases passed. All 17 workflow conclusions
successful, including baseline build, three fast CTest shards and
integration; optional selector-only workflows are not additional tests.
The 67600-row EE inventories at a2808cd5 were independently rechecked
against the recorded disposition and matching SHA-256.

Promote the reviewed sample observations to regression gates. EE fails
on unreviewed name differences, conflicting or reference-absent
projected coordinates, unreviewed missing projections, or unknown
reference words newly marked production-valid. Preserve the explicit
macro coordinate and unsupported contextual dispositions and raw TSVs.
VU fails on any new identity/recognition disagreement in the current
sample. A failing gate requires evidence review rather than an automatic
production change; it is not an architectural legality oracle. No fixed
coverage-count threshold or timing claim. VU1 admission and these new
gates require separate hosted acceptance. ER2 follows with ELF bounds,
strides and relocation fixtures; production changes remain separate PRs.

## ER1.3c validation — Windows lifter warning correction

At 01cb3320, REFERENCE 48100061369 Linux passed five CTests,
including 56/56 VU1 CFG and 20/20 literal admission cases. Windows
failed compilation on C4456 in existing ee_vu1_ir.cpp:617 (inner raw
shadows an outer local). For the optional reference consumer directory,
apply /wd4456 only to that imported source translation unit; retain
/W4 /WX and all other diagnostics. No production source change or
new execution claim. Remove exception when the separately maintained
production source is corrected and a qualified pin is adopted. Windows
and the queued regression gates remain pending validation.

## ER2.1a — Valid ELF segment and symbol inventory

Compile the actual EE elf_loader.cpp against the installed independent
reference. Eight fully synthetic ELF32/MIPS fixture combinations vary
ET_REL/ET_EXEC, 32/40-byte program-header strides and 16/20-byte symbol
strides. Compare entry/machine, PT_LOAD address/size/flags/alignment,
file bytes, executable memory span and file-backed reads. Compare all
symbol fields including undefined/function status and bounded names.
Standard-stride symbol and segment differences are test failures;
extended-stride symbol observations are reported separately for review.
No proprietary input or relocation application. This is the initial
valid-format comparison, not malformed-file acceptance or a full ELF
loader correctness claim. Source-reviewed only, no execution yet.

## ER1.4a validation — Mnemonic content comparison correction

At 43f90a07, REFERENCE 48101517184 failed compilation on both platforms:
two new regression-disposition comparisons used the production mnemonic
array directly against string literals. Compare std::string_view content
instead, retaining warnings-as-errors and the existing review predicates.
No production or dependency changes. Hosted validation pending.

## ER2.1b — Ordinary ELF relocation inventory and constant-read policy

Extend the valid synthetic ELF consumer with eight ordinary ET_EXEC
REL/RELA cases: minimum and padded relocation entry strides, two record
orders and linked symbol/target sections. Check independent reference
record count, offsets, symbol fields, type, ordinary-ELF domain and signed
RELA addends. The actual production loader records relocation offsets,
not applied values. Verify that unaffected read-only file-backed data
remains available for static pointer analysis, relocated words and the
conservative covered range are excluded, writable and non-file-backed
ranges are excluded, and ordinary reads retain original bytes. The
reference record parser is not a constant-read policy oracle. No Sony
module relocation application, malformed input fixtures, retail files or
production source changes. No new hosted execution claimed.

## ER2.1a validation — MSVC CRT compatibility

At 0462f7db, REFERENCE 48102285576 Linux passed all six CTests.
EE and VU regression observations were zero; VU1 CFG 56/56 and literal
admission 20/20 passed. ELF valid inventory reported eight cases,
zero hard failures and four extended symbol stride observations.
Windows stopped on C4996 for std::fopen in the existing imported loader.
Use _CRT_SECURE_NO_WARNINGS only for that source in the optional
consumer directory; retain /W4 /WX and all existing compiler checks
otherwise. No production source change or Windows execution claim.
The correction and ER2.1b remain pending hosted validation.

## ER2.2 — Independently accepted ELF symbol stride correction

R5900 [PR #17](https://github.com/twist84/R5900-LLVM-IR/pull/17) at
563e43f7056ceca0cb940d6390faf12a31e6df61 passed all three jobs in
[48110527654](https://github.com/twist84/R5900-LLVM-IR/actions/runs/48110527654):
production-only build and focused Linux/Windows CTests, each 16/16
valid ELF symbol fixtures. Squash main 753c30508096dfe64552fef0816338d9b0e0cfe8 has the exact tested
tree f58fd14e08e38c5f2b476c84e3f2887dc09802b0. Advance only R5900 to
that commit and require every existing valid ELF mapping and symbol
comparison to pass, including the four previously discrepant padded
symbol-stride cases. Parent REFERENCE and baseline acceptance remain
pending; no full ELF correctness or relocation application claim.
The ordinary relocation inventory and MSVC CRT correction are included
in the same parent batch. Reference and R3000A pins remain unchanged.

## ER1 and ER2.1–ER2.2 — Integrated reference acceptance

At 4473a122, [REFERENCE 48111716966](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48111716966)
passed all six actual CTests on each platform. EE/VU undisposed observations
zero, VU1 CFG 56/56 and literal 20/20 per platform. Valid ELF 8/8 and
ordinary relocation guard cases 8/8 per platform; all four previous
extended symbol-stride differences resolved (zero remaining). Windows CRT
correction accepted. Baseline and integration remain separate gates.

## ER2.3a — Expand valid ELF metadata coverage

Expand the valid-image matrix to 32 cases, crossing two file types,
program-header strides 32/40, section-header strides 40/48, symbol
strides 16/20, and SYMTAB/DYNSYM. Require all mapping and symbol fields
to agree. Add eight optional metadata fixtures with stripped sections or
linked empty symbol/string tables, covering both file types and section
stride variants; require unchanged load mapping and empty symbol lookup.
Retain all eight ordinary relocation guard cases. No production or pin
changes; candidate has not yet been compiled or executed.

## ER2.4a — Sony module metadata and common IRX relocation comparison

Add a seventh consumer using the actual IOP IRX loader and CPU RAM
implementation, without EE core or LLVM. Thirty synthetic IRX cases
cross both IOP module versions, three aligned load bases and five
signed-low boundaries. Compare reference metadata/REL records, then
actual loaded words for NONE, 32, 26 and adjacent HI16/LO16 using
independent arithmetic with explicitly supplied load-base terms.
Check module metadata and BSS. Two ERX variants are metadata and
record inspection only, not an EE module loader. This is a common
arithmetic subset, not general ordinary-ELF/Sony equivalence or
complete relocation-format support. Source review only; hosted
compilation, link closure and execution pending. No production or pin
changes. At preceding 4473a122 all 17 workflow conclusions passed,
including actual baseline build and three fast CTest shards.

## ER2.3a — Hosted reference acceptance

At d7a63cdc, REFERENCE 48113144889 passed 6/6 actual CTests per
platform, including 32/32 valid ELF, 8/8 optional metadata and 8/8
ordinary relocation guard cases. Zero extended-symbol-stride differences.

## ER2.4b — Sony high-half grouping and ERX record projections

Add 30 actual IRX loader cases: V1 consecutive high records sharing
one low record, V2 two adjacent high/low pairs, three aligned bases
and five signed-low boundaries. Compare the loaded words against
explicit independent field projections with supplied load-base terms.
Add 12 reference-only ERX cases (both module variants, forward/reverse
valid two-link MHI16 chains, three addend boundaries). Inspect the
250/251 and following LO16 grouping and projected high words without
modifying image bytes. Do not claim production ERX relocation application
or infer LO16 association from the grouping. Retain the existing 32
Sony cases (74 total planned). No production changes or pin changes.
Source-reviewed and readback-verified; new execution pending.

## ER2.4a — Hosted reference acceptance

At 97697918, REFERENCE 48114245064 actual Linux and Windows jobs
147647323945 and 147647324135 each passed 7/7 CTests, all 48 ELF
cases, 30/30 actual IRX loader comparisons and 2/2 ERX metadata cases.
No compile, link or test failures. Baseline remains a separate gate.

## ER2.4c — Standalone IRX fields and optional relocation tables

Add 24 ordinary supported Sony IRX field comparisons: both versions,
three aligned load bases and four unsigned-word/signed-low boundaries.
Compare independent R_MIPS_32 arithmetic including modulo-32-bit wrap,
standalone LO16 with no pending high, and preservation of NONE words.
Add 12 successful loads without relocations (stripped or empty table,
both versions and all three bases), comparing reference module metadata
and unchanged original words. This closes the selected supported
arithmetic and optional-table inventory, not all Sony loader conventions.
Retain all previous fixtures: 110 Sony cases planned, 96 actual IOP loads
and 14 reference-only ERX cases. No production or dependency changes.
ER2.4b/c execution remains pending. Next reconcile ER2 scope and evidence
before moving to ER3 discovery; no automatic ERX implementation.

## ER3.1a — Synthetic discovery seed and CFG comparison

Prepare independent read-only discovery groundwork while ER2.4b/c is
under hosted validation. Eight synthetic linked EE fixtures cross two
guest address regions, two section-header and two symbol-table strides.
Compare reference entry, symbol alias and raw direct JAL evidence against
actual loader symbol metadata and decoder observations, preserving two
aliases and distinct call sites. Analyze three explicitly supplied fixture
entries with the actual production CFG builder and require exact reachable
instruction PC sets including delay slots. This is not a full production
entry-discovery run or automatic reference ownership adoption. No retail
inputs, production changes or pin changes. New eighth CTest, source
reviewed/readback verified; compilation and execution pending. ER2
acceptance remains a prerequisite for advancing the integrated scope.

## ER2.4b/c — Hosted reference acceptance

At a4f0af3f, REFERENCE 48115872228 actual Windows/Linux jobs
147653205318 and 147653205400 passed 7/7 CTests per platform.
48 ELF cases, 96 actual IRX loader cases and 14 reference-only ERX
cases all passed with zero failures per platform. This accepts the
selected format/arithmetic scope, not general ELF/Sony loader parity.
Baseline and integration remain independent gates. ERX application,
other Sony relocation conventions and broader format-policy differences
remain outside the accepted production comparison scope.

## ER3.1b — Syntactic entry patterns and explicit CFG boundaries

Extend the independent discovery consumer with 12 synthetic cases:
stack-frame immediate/deferred RA saves, ALU/non-stack-load leaves,
and argument-setup tail stubs with two separate explicit destinations.
Cross two linked address regions. Verify reference evidence source PC
and word against the production loader and decoder, and exact first
function instruction ownership including return/jump delay slots using
fixture-declared seeds. This verifies candidate evidence and seeded
CFGs, not production entry-finder parity, automatic seed adoption or
runtime ABI proof. No production or pin changes, no retail inputs.
Retain ER3.1a's eight seed/CFG cases; 20 discovery fixtures planned.
New candidate compilation and execution pending.

## ER2 — Integrated acceptance and residual scope

At a4f0af3f all 17 workflows completed successfully; actual baseline
build and all three fast CTest shards passed (placeholder skipped),
integration and both reference platform jobs accepted. The 48 ELF
and 110 Sony fixtures are accepted on both platforms. General ERX
application and unsupported format-policy conventions remain out of scope.

## ER3.2a — Pointer observations versus production constant JALR recovery

Add eight valid synthetic linked EE cases crossing two guest address
regions, read-only/writable pointer storage, and direct/extended LUI-LW
address construction. Compare three contiguous raw pointer observations
and the loaded-transfer slot against actual ELF bytes and decoder-derived
production static JALR site evidence. Require exact target recovery only
for admitted read-only storage, and preserve unknown production values
for writable storage even when linked-image evidence is present.
This is a deliberate difference between structural observations and
constant-read admission, not a reference regression. No execution of guest
code, automatic seed adoption, production or pin changes, or retail inputs.
28 discovery fixtures planned; candidate build and execution pending.

## ER3.1a/b — Hosted reference acceptance

At 73f39571, REFERENCE 48117343953 actual Linux and Windows jobs
147658431771 and 147658431877 passed 8/8 CTests per platform, including
8/8 discovery seed/CFG and 12/12 syntactic pattern/CFG cases.
No discovery regression. Baseline and integration remain separate gates.

## ER3.2b — Fixed-stride pointer families and guarded table evidence

Add 12 fixed-stride pointer-family fixtures (8/12/16-byte strides,
two address regions, read-only/writable storage). Compare exact slot,
target and first instruction bytes to actual ELF loader observations;
require read-only admission and reject writable constant inference.
Add eight guarded absolute table fixtures with index scaling in or after
the branch delay slot, both storage policies and address regions.
Compare reference guard/fallback, slots and mapped destination words to
production decoding, loader bytes and branch successor observations.
No claim of production switch recognition or inferred CFG edges, no
ownership promotion, retail input or production/pin changes. Combined
48 discovery fixtures planned. Source readback only; new execution pending.

## ER3.1 — Integrated acceptance

At 73f39571 all 17 workflow conclusions passed, including actual baseline
build, all three fast CTest shards, integration and 20 discovery fixtures
on both REFERENCE platforms. Optional placeholder shard skipped.

## ER3.3a — Relocation-aware cross-object fingerprint comparisons

Add 12 paired synthetic ET_REL comparisons crossing REL/RELA, matching
or differing named external targets versus local unresolved target,
and unchanged versus modified non-relocated body words. Preserve two
same-range aliases on each side; require all four candidate pairs for
equal shape, never collapse to a unique function identity. Compare raw
and normalized instruction fields against the actual production decoder;
require opcode, flow, delay-slot and applicable register preservation.
Track implicit fields and explicit addend differences separately.
No linked executable matching, semantic equivalence, retail inputs or
production ownership changes claimed. 60 discovery fixtures planned,
compilation and execution pending. All pins unchanged.

## ER3.2a/b — Hosted reference acceptance

At d55ac0db, REFERENCE 48119024303 actual Linux and Windows jobs
147664438159 and 147664438185 each passed 8/8 CTests and all 48
discovery fixtures: 8 seed/CFG, 12 pattern/CFG, 8 loaded pointer,
12 pointer family and 8 guarded table cases. Zero failures. Baseline
and integration remain independent gates.

## ER3.3b — Linked-image candidate shape comparisons

Add 12 paired synthetic ET_EXEC observations across two address
regions, moved or unchanged relative callee layout, and relocation-only,
changed literal or changed delay-slot variants. Use the reference bounded
intraprocedural walk, compare decoded words, explicit-seed production
CFG PCs and production successor observations. Compare full shape
vectors, masking only direct J/JAL destination fields, retaining delay
words and edge ordinals; separately record distinct call targets.
Four relocation-only pairs must match shape and eight changed-body or
delay pairs must not. This is a directed fixture comparison, not the
full reference multi-image CLI, retail cross-build analysis, automatic
function discovery, or semantic identity. 72 planned discovery fixtures,
no production/pin changes; candidate compilation and execution pending.

## ER3.3c — Fixed-anchor incoming call context reconciliation

Add 12 directed linked-image pair fixtures across two address regions,
normal/swapped callee layout, and distinct, duplicate or partial caller
anchors. Two identical short leaves remain in their original ambiguous
shape group; only fixed non-short caller shapes unique on both sides
contribute incoming call-site ordinal evidence. Require two, zero or one
unique cross-image candidate pair respectively, with exact expected
coordinates even when callee order swaps. Empty evidence is withheld;
no transitive promotion or semantic identity claim. Verify reference
flow PCs, delay words and successors against actual production decoding
and explicit-seed CFGs. This is a directed test-side model of the pinned
reference's incoming context rule, not a full CLI run or production
matching integration. 84 discovery fixtures planned; no production,
pin or retail input changes. Candidate compilation/execution pending.

## ER3.2 — Integrated acceptance

At d55ac0db all 17 workflow conclusions passed, including actual
baseline build and three fast CTest shards, integration and both platform
REFERENCE jobs (48 discovery fixtures each). Placeholder shard skipped.

## ER3.4a — Local aggregate-only discovery reconciliation

Add a bounded optional mode to the existing reference discovery test
executable: `--reconcile ELF entries.txt`. The entry inventory is a
local ASCII one-address-per-line export from the existing production
`ee_discovery_audit` JSON; do not pass a cache from a different image.
The production audit validates the cache fingerprint against the ELF.
The subsequent text export is not independently cryptographically bound
to that ELF; keep the inputs together, do not edit or substitute either.
The consumer does not reconstruct production discovery or import entries.
It runs the pinned mixed-WAX reference audit and partitions the union
by exact address and reference disposition, with production-only mapped
and unmapped counts. Neither an unmatched entry nor a withheld record
is a deletion instruction. No owner or code/data verdict is inferred.

Use a locally built production audit executable and the matching original
ELF plus existing discovery cache. Example PowerShell, with paths set to
local files outside public repositories and CI artifacts:

```powershell
$productionAudit = 'C:\\path\\to\\ee_discovery_audit.exe'
$consumer = 'C:\\path\\to\\ee_reference_discovery_test.exe'
$elf = 'C:\\private\\game.elf'
$cache = 'C:\\private\\ee_discovery_cache.bin'
$entries = 'C:\\private\\entries.txt'
$lines = & $productionAudit $elf $cache
if ($LASTEXITCODE -ne 0) { throw 'Production audit failed' }
$report = ($lines -join "\n") | ConvertFrom-Json
if ($report.source -cne 'EEIDXC02') { throw 'Unexpected audit source' }
$addresses = @($report.entry_sources.PSObject.Properties.Name)
[System.IO.File]::WriteAllLines($entries, [string[]]$addresses, [System.Text.Encoding]::ASCII)
& $consumer --reconcile $elf $entries
if ($LASTEXITCODE -ne 0) { throw 'Reconciliation failed' }
```

Repeat for each original build with its own validated cache. Only
aggregate counts are emitted; no addresses or private paths are emitted.
Eight synthetic reconciliation cases (two regions and four explicit
fixture inventory policies), separate disposition accounting controls
and strict address-parser checks are included in the existing CTest.
92 planned discovery fixtures plus parser checks. No private execution,
new production dependency, pin change or automatic discovery adoption.
Candidate compilation and execution pending.


## ER3.4b — Identity-consistent production provenance

The optional local mode `--reconcile-provenance ELF provenance.tsv` accepts
a bounded ASCII TSV export. Its first line is EEIDXC02, a tab and the
16-hex-digit production cache ELF fingerprint (FNV-1a-64), followed by
one aligned hexadecimal entry, a tab, and comma-separated source labels
per line. A single '-' denotes no source evidence. Duplicate addresses
or labels, unknown labels, malformed rows and identity mismatch fail.
The original address-only mode remains available, but is not identity-bound.
This consistency check reuses the production cache fingerprint algorithm;
it is not cryptographic authentication of the exported rows.

The production audit reconstructs elf_entry, stt_func, direct_call,
address_taken_heuristic and static_indirect_call. The existing
tools/ee_discovery_evidence.py in R5900 supplies runtime_cache_miss and
runtime_table_sibling from an ELF-SHA256-bound historical ledger.
Do not infer historical evidence from missing static provenance.
Only merge ledger labels for entries already in the exported inventory;
a complete expanded inventory comparison remains a separate task.

For a local fingerprint-validated audit report ($report, $elf, $cache and
$consumer from ER3.4a), export its static evidence as follows in PowerShell:

```powershell
$stream = [System.IO.File]::OpenRead($cache)
try {
    $reader = [System.IO.BinaryReader]::new($stream)
    if ([System.Text.Encoding]::ASCII.GetString($reader.ReadBytes(8)) -cne 'EEIDXC02') {
        throw 'Unexpected cache format'
    }
    $identity = $reader.ReadUInt64().ToString('x16')
} finally { $stream.Dispose() }
$rows = [System.Collections.Generic.List[string]]::new()
$rows.Add("EEIDXC02`t$identity")
foreach ($entry in $report.entry_sources.PSObject.Properties) {
    $labels = @($entry.Value)
    $value = if ($labels.Count -eq 0) { '-' } else { $labels -join ',' }
    $rows.Add("$($entry.Name)`t$value")
}
$provenance = 'C:\private\provenance.tsv'
[System.IO.File]::WriteAllLines($provenance, $rows, [System.Text.Encoding]::ASCII)
& $consumer --reconcile-provenance $elf $provenance
if ($LASTEXITCODE -ne 0) { throw 'Provenance reconciliation failed' }
```

Keep the source ELF, cache, and audit report together and immutable during
export. Historical evidence may be added only after the existing ledger
identity check; no automatic historical ledger import is implemented here.
The five disjoint shared-disposition and production-only mapping buckets
report unique entry counts separately from non-exclusive source counts
and multi-source entry counts. Reference dispositions remain independent.
Eight existing reconciliation fixtures now also test multiple labels,
unattributed entries, mapped/unmapped and conflicting/withheld buckets.
Parser controls check the known FNV-1a vector, identity mismatch,
duplicate/malformed/unknown labels and addresses, and empty inventory.
92 discovery fixtures plus parser controls remain planned. No ownership,
production, dependency pin or private-input changes. Compilation and
execution of this candidate pending.

## ER3.4b follow-up — Historical ledger adapter and reference evidence

Run the local-only PowerShell 7 adapter (no production dependency):

```powershell
./tests_reference/reconcile_discovery.ps1 -Elf $elf -Cache $cache -ProductionAudit $productionAudit -Consumer $consumer -Ledger $ledger
```

Omit -Ledger when historical evidence is unavailable. The adapter runs the
actual cache-validating production audit, checks the existing ledger SHA256
against the ELF, validates static and historical labels independently,
rejects duplicate normalized addresses and labels, and merges historical
labels only onto existing inventory rows. Historical-only addresses are
counted separately; they are not presumed production entries. It checks
ELF/cache SHA256 before and after audit, uses a temporary provenance export,
and deletes it after consumer execution. Inputs must remain immutable;
these checks do not authenticate externally edited ledger contents. Do not
publish private paths, JSON, TSV or original inputs. The script is local-only
and its execution has not been validated in this candidate.

The consumer independently reports 16 reference evidence categories by
shared/reference-only disposition, counting presence per record rather
than pointer, symbol or call-site multiplicity. These are non-exclusive
observations, separate from production provenance, and do not infer code
or data truth. Existing eight reconciliation fixtures assert actual ELF
entry evidence, synthetic overlapping evidence, counts rather than hits,
and inconsistent-accounting refusal. Still 92 planned discovery fixtures
plus controls. No production, pin, or ownership change; no private run or
candidate compilation/execution claimed.

## ER3.4b follow-up — Synthetic adapter regression gate

The opt-in REFERENCE Windows/Linux jobs now also execute the local
PowerShell adapter against 13 synthetic cases using mock audit and
consumer scripts. Validate deterministic exact TSV serialization, static
and matched historical evidence, historical-only accounting, wrong
identity, unknown/duplicate/empty labels, duplicate normalized addresses,
unaligned addresses, duplicate JSON properties, failed audit, failed
consumer cleanup and changed cache refusal. The mock verifies exact input
paths and mode, and the test checks temporary export removal on success
and consumer failure. It does not exercise the actual cache parser or
ELF loader; those retain their separate native gates. Consumer output is
only forwarded after its exit status succeeds. No retail input is used.
The native reference consumer still has 92 discovery fixtures and parser
controls; 13 adapter cases are additional, not CTests. Both require
execution against the candidate. Four-build comparison requires each
original ELF and its matching production cache; never substitute a
cache from another region or treat historical-only records as entries.

## ER3.4c — Four-build reconciliation preparation

Use a local, private JSON manifest with exactly four named builds. Each
row requires its own original ELF and matching production EEIDXC02 cache;
optional ledger must be SHA256-bound to that original image. Paths are
relative to the manifest directory or absolute. Example placeholders:

```json
{
  "usa_retail": {"elf":"usa.elf","cache":"usa.bin"},
  "europe_retail": {"elf":"europe.elf","cache":"europe.bin"},
  "europe_beta": {"elf":"beta.elf","cache":"beta.bin"},
  "japan_retail": {"elf":"japan.elf","cache":"japan.bin"}
}
```

```powershell
./tests_reference/reconcile_four_builds.ps1 -Manifest $manifest -ProductionAudit $productionAudit -Consumer $consumer
```

The runner rejects missing/duplicate builds and repeated ELF/cache
identities, reuses the existing single-image adapter, validates exact
aggregate field coverage, disjoint partition sums, and evidence bounds,
and emits one deterministic JSON result only after all four succeed.
No raw addresses, paths, hashes or private tool output enter the JSON.
Keep the manifest and inputs private. The comparison is same-image
production/reference reconciliation for four different builds, not
cross-image semantic matching or an address transfer mechanism. It does
not generate a production cache or claim an existing cache is compatible
until the actual production audit accepts it. Historical-only entries
remain separately counted. 15 synthetic manifest/aggregate contract
checks are added to REFERENCE on both platforms, distinct from 13 adapter
contracts and 92 native discovery fixtures. No private execution or
candidate execution claimed. Cross-image shape, alias and CFG comparisons
remain subsequent work.

## ER3.4c — Cold production snapshot generation

The pinned R5900 ee_recomp writes its EEIDXC02 snapshot after normal
fixed-point discovery and before the max_functions emission loop.
The local cold runner therefore uses only --max-functions=1 and a fresh
output directory per original ELF. Do not pass explicit function seeds,
a reused cache or a pilot: those may change discovery inputs or scope.
The emission cap is not a discovery cap. The existing audit subsequently
validates the complete snapshot fingerprint against the same ELF.

Supply the four-build manifest described above, but omit each cache field
(the cold runner refuses supplied cache paths). Optional ledger remains
per image. Run locally with the pinned production ee_recomp and
 ee_discovery_audit binaries, and the built reference consumer:

```powershell
./tests_reference/reconcile_four_builds_cold.ps1 -Manifest $manifest -Recompiler $eeRecomp -ProductionAudit $productionAudit -Consumer $consumer
```

All four ELF identities must be distinct and stable across discovery and
comparison. The runner uses a unique temporary directory for generated
IR, cache and manifest, suppresses raw recompiler output, invokes the
existing aggregate-only four-build runner, and removes generated files
on success or failure. No retail files, caches, generated IR or logs
belong in hosted CI. Four additional synthetic manifest contract cases
are included (19 total, plus 13 adapter contracts and 92 native cases).
This is source-verified against the pinned implementation, not an
executed cold-discovery parity test or a completed retail comparison.
