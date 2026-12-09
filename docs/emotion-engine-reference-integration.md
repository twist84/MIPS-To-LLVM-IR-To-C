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

## Active roadmap — selective production adoption

**Owner decision (2026-12-09):** stop broad reference qualification.
The goal is better production function discovery and targeted instruction
handling, not qualification of a second PS2 execution model. Retain the
completed opt-in tests, reports, evidence and exact pins; do not expand the
corpus merely to compare another instruction or subsystem. ER5.3e onward
and ER6–ER9 as originally proposed are superseded, not outstanding
acceptance requirements. The historical ER0–ER5 records below are retained
for provenance; their old "next" instructions are not active work.

| Stage | Action and exit condition |
| --- | --- |
| A0 — Close foundation | Finish validation of published d3819018, record exact jobs, retain existing tests, close PR #208 with a squash merge once authorised and eligible. Do not add more execution fixtures. |
| A1 — Select actionable gaps | Compare production sources with the consolidated reference (current inspection revision 417163f9bbc5a529b1a5c6f7796a5d46055833c4; test pin remains 0a19662e). Identify existing coverage, a concrete failure or omission, proposed owner/source change and bounded acceptance. No implementation of already working capabilities. |
| A2 — Improve production discovery | Prioritise missing, independently corroborated entry/control-flow evidence and conservative candidate admission; implement in separately scoped R5900 PR(s) against the actual integrated pin. |
| A3 — Correct instruction handling | Use ER1/ER4/ER5 evidence and newer source audits to select demonstrated decode/operand/IR/runtime mismatches with practical impact. Reuse existing smoke, replay and ps2autotests; add only a small targeted regression when needed. |
| A4 — Retail regression | Rerun the existing private four-image SDBZ cold/full reconciliation and real production discovery. Check exact retained entries/decoded PCs/ownership, justified additions, rejected data, alternate entries, CFG/delay-slot/indirect-target preservation and discovery cost. No published retail bytes or inventories. |
| A5 — Return to performance | Resume the existing native/runtime performance roadmap; pursue measured workload bottlenecks, preserving ABI and runtime ordering. |

### Initial actionable discovery shortlist

Existing ER3 evidence is sufficient to choose a first implementation target;
it is not ground truth or a mandate to promote every residual.

- **First:** inspect the four absent frame-only observations (one per image)
  and the 158 raw-exact non-short all-four shape groups with no production
  entry membership. The 612 no-membership base groups include those 158;
  the 32 additional context groups are disjoint. Join private observations
  to the actual decoded/ownership state; select a small high-confidence
  candidate set, not all 644 groups. Prefer confirmed missing coverage or
  usable alternate entries, and record evidence for every admission.
- **Production comparison:** R5900 `src/ee/ee_recomp.cpp` has
  `collect_address_taken_entries` and `looks_like_function_start`;
  the latter requires a stack prologue or a preceding return/tail boundary
  and scans linearly for JR RA with a valid delay word. Compare its admission
  with the reference's bounded control-flow and frame/leaf/tail evidence
  in `include/ee_reference/discovery.hpp`, pointer evidence in
  `pointer_entries.hpp` and `wide_pointer_families.hpp`, and
  `indexed_switch.hpp`. A specific candidate that fails the linear-return
  heuristic but has independently validated CFG/entry evidence is the first
  proposed target. Source inspection establishes a potential restriction,
  not a confirmed retail bug. Do not wholesale replace the analyzer.
- **Second:** distinguish 5721 already decoded frame/leaf/tail residuals
  from genuinely absent code; a new entry may reuse shared bodies rather
  than create overlapping owners or duplicate lifted instructions.
  Review pointer-only candidates only when stronger evidence warrants it:
  29348 observations include 19549 absent decoded PCs, not confirmed code.
  Preserve all 123 existing production-only entries (address-taken LUI/ADDIU
  evidence) and the existing data filters. Do not automatically admit the
  35147 retained reference-only records or the 2767 withheld hints.
- **Indirect flow:** production `src/ee/function_analyzer.cpp` already
  implements constant JALR discovery and fixed-point iteration. Review
  only missing guarded table/indirect-target patterns against actual
  existing capabilities; preserve runtime fallback for mutable tables and
  unresolved targets. Cross-image similarity corroborates candidate
  identity, never supplies a cross-image guest address or proof of intent.

### Instruction handling and validation limits

ER1's scoped decoder dispositions and accepted R5900 #17 are already useful.
ER4's known COP0 policy differences and COP1 RSQRT historical rounding
residual, ER5.2's VU0 RNEXT VF0 suppression (112 directed differences), and
ER5.3's mathematical/source-model differences remain evidence, not automatic
corrections. Select changes only when the actual instruction support or
guest behavior is wrong for a useful workload, or a clear architectural
case justifies it. Do not change matching source-observed arithmetic to
force agreement with a mathematical model; do not build a general
hardware-accuracy corpus. Keep existing tests opt-in; run relevant
existing gates and a focused regression for a changed behavior. No new
runtime dependency or unlicensed reference-code import. Independently
implement justified changes within the production project's conventions;
resolve reuse rights before copying or distributing reference materials.
Preserve guest ABI, DMA/IRQ ordering, GIF PATH arbitration, VU1
publication/cancellation and field boundaries. No physical-hardware
or cycle-accuracy qualification requirement.

### Foundation closeout status

Published executable `d3819018a108a7e3faa8fad43dc403e3b90be059`
at inspection: REFERENCE 48315270116 Linux 148342966325 and Windows
148342966237 both actually passed 8 foundation, 3 scalar and 1 VU1
execution CTests. Both platforms: each VU 2176 exact FMAC cases,
4608 observed cases (9216 selected lanes, 1296 mathematical
differences), 3840 ACC chains (7680 pairs), 5088 scalar/broadcast
cases; zero unexpected failures. No new corpus is required for closeout.
Integration 48315270185 passed; R5900 48315270257 actual build passed,
fast shards subsequently passed (optional game matrix skipped).
All 17 workflow conclusions succeeded on d3819018; the documentation
closeout is not an additional executable validation. Verify live HEAD
and merge authorisation before merging. No new production edits, dependency pin changes
or native/hardware claims.

## Historical implementation record

The following completed and partial ER stages describe the previous
qualification programme. Preserve their evidence and limitations; do
not resume their superseded future-work instructions.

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

At 504e3928, REFERENCE 48123292385 passed 8/8 CTests, 92/92
discovery fixtures and the address parser on both platforms; all 17
workflow conclusions passed. The optional native discovery consumer
accepts a local one-address-per-line ASCII export with
`--reconcile ELF entries.txt`. That legacy export is not independently
bound to the image. Prefer the provenance mode below.

The consumer runs the pinned mixed-WAX reference audit and partitions
the union by exact address and reference disposition, with mapped and
unmapped production-only counts. No unmatched entry or withheld
record is a deletion instruction; no code/data or ownership verdict
is inferred.

## ER3.4b — Identity-consistent production and reference evidence

At 8ed30e15, REFERENCE 48124796125 passed 8/8 CTests and all 92
discovery fixtures with both parser controls on Windows and Linux;
all 17 workflow conclusions passed.

The native `--reconcile-provenance ELF provenance.tsv` mode reads a
bounded ASCII inventory. Its header is EEIDXC02, a tab and the
16-hex-digit production ELF cache fingerprint (FNV-1a-64). Each row is
an aligned hex entry, tab and comma-separated source labels; '-' means
no source evidence. Duplicate addresses or labels, unknown labels,
malformed rows and identity mismatches fail. This is a consistency
check against the existing cache identity, not cryptographic
authentication of exported rows.

The production audit reconstructs elf_entry, stt_func, direct_call,
address_taken_heuristic and static_indirect_call. The existing R5900
tools/ee_discovery_evidence.py supplies runtime_cache_miss and
runtime_table_sibling through an ELF-SHA256-bound historical ledger.
Historical labels are merged only into existing production inventory
rows; historical-only entries are separately counted. Missing static
provenance does not establish a historical miss. Reference categories
remain independent: 16 evidence-presence counts across six shared or
reference-only disposition buckets, not the number of individual
hits, symbols or sites. Production source counts are non-exclusive
across five membership buckets.

## ER3.4b/c — Python development adapter (replacement)

At 5dfdd9b3, REFERENCE 48126182834 native tests passed on both
platforms. The former PowerShell adapter step logged all 13 adapter
and 15 four-build contracts passing but exited with code 1; the jobs
are failed, not accepted. Replace all six PowerShell reconciliation
scripts with one Python 3.12+ standard-library development adapter
and its regression tests. No Python production dependency or C++23
consumer change. The existing CI PowerShell build orchestration is
unchanged; the adapter test step directly runs Python with warnings
treated as errors.

Use the pinned production ee_discovery_audit and the built reference
consumer. Single-image example (local private paths):

```bat
python tests_reference/reconcile_discovery.py single --elf "C:\private\game.elf" --cache "C:\private\ee_discovery_cache.bin" --production-audit "C:\build\ee_discovery_audit.exe" --consumer "C:\build\ee_reference_discovery_test.exe"
```

Add `--ledger "C:\private\ee-discovery-events.json"` only when the
corresponding historical ledger exists. The adapter runs the actual
cache-validating production audit, checks the ledger ELF SHA256,
validates static and historical labels independently, rejects
duplicate JSON properties and normalized addresses, and checks input
SHA256 before and after both tools. It uses a temporary provenance TSV
and cleans up on success or failure. Tool diagnostics are not forwarded
and only allowlisted aggregate fields are emitted after successful
accounting and inventory-count validation. Inputs must remain immutable;
these checks do not authenticate externally edited ledger contents.
Keep all private paths, files, raw reports, addresses and exports local.

## ER3.4c — Four-build reconciliation and cold snapshots

Use a private JSON manifest with exactly four named builds. Each row
requires its original ELF and matching production EEIDXC02 cache;
an optional ledger must be SHA256-bound to that image. Paths are
relative to the manifest or absolute. Example placeholders:

```json
{
  "usa_retail": {"elf":"usa.elf","cache":"usa.bin"},
  "europe_retail": {"elf":"europe.elf","cache":"europe.bin"},
  "europe_beta": {"elf":"beta.elf","cache":"beta.bin"},
  "japan_retail": {"elf":"japan.elf","cache":"japan.bin"}
}
```

```bat
python tests_reference/reconcile_discovery.py four --manifest "C:\private\builds.json" --production-audit "C:\build\ee_discovery_audit.exe" --consumer "C:\build\ee_reference_discovery_test.exe"
```

The runner rejects missing or duplicate builds and repeated ELF/cache
identities, validates exact aggregate field coverage, partition sums
and evidence bounds, and emits one deterministic JSON result only after
all four succeed. It reports same-image production/reference
reconciliation, not cross-image semantic matching or address transfer.

For a cold run, omit every cache field in the manifest and use:

```bat
python tests_reference/reconcile_discovery.py cold --manifest "C:\private\builds.json" --recompiler "C:\build\ee_recomp.exe" --production-audit "C:\build\ee_discovery_audit.exe" --consumer "C:\build\ee_reference_discovery_test.exe"
```

The pinned ee_recomp saves its full fixed-point discovery snapshot
before applying max_functions to IR emission. The cold runner uses
only --max-functions=1 and a fresh temporary output directory per
image; never pass explicit function seeds, cache reuse or a pilot.
The existing audit then validates each generated snapshot against its
original ELF. Generated IR, cache and temporary inventory are removed
on success or failure. No retail assets or logs enter hosted CI.

### Validation and remaining work

The Python replacement passed local Python 3.13.5 with -W error:
19 unittest methods (13 adapter cases, 19 manifest/aggregate contract
observations across two methods, four additional four-build/cold
subprocess scenarios). These are synthetic mock-tool tests; they do
not qualify the actual pinned production cache parser, discovery
snapshot parity, or the retail comparison. Exact source blobs checked
against the tested local files. REFERENCE will execute the Python
tests on Windows and Linux with Python 3.12. The native consumer
remains at 92 discovery fixtures plus both parser controls.

The four original executables are available privately; no actual
four-build production/reference results are claimed. Next qualify
cold discovery snapshot parity against actual pinned production
binaries, then execute the four-build comparison and investigate
unmatched entries. Cross-image shape, alias and CFG observations
remain distinct. No change to production discovery, ownership, ABI
or dependency pins.

## ER3.4c — Actual production cold snapshot qualification gate

The REFERENCE Windows/Linux jobs additionally build only the pinned
production ee_recomp and ee_discovery_audit targets in a separate
ordinary configuration, with reference support and production tests
disabled. Run test_cold_discovery_parity.py against these real binaries
and the already built independent reference consumer. Four synthetic
stripped ET_EXEC images (two address regions, distinct literals) reuse
the pinned cache fixture layout with two naturally discovered entries.
Compare full and capped snapshots byte-for-byte, exact metadata entry
sets, expected two versus one emitted functions, reconstructed audit
provenance and complete same-image aggregate summaries. Re-run the
actual four-build runner cold and compare its full report to uncapped
inventories; require real audit refusal of a different ELF and truncated
snapshot. Seven planned cases (four snapshot comparisons, one four-build
parity check, two invalid cache refusals), separate from Python mock and
native discovery fixtures. No private inputs in CI. Actual production
qualification remains pending until executed; no retail run or production
modifications.

REFERENCE 48130183047 built all native tools and passed the native
consumer and Python regression steps on Linux and Windows, but failed
at the first synthetic same-image reconciliation assertion. The
fixture deliberately has no section headers. Pinned reference
discover_entries seeds the ELF entry from a program mapping, but
discovers direct JAL targets only while scanning executable sections;
entry patterns and pointer scans likewise require sections. Production
follows the entry-point control flow in the executable segment and
finds both entries. Correct the exact expected inventory to two
production entries, one retained reference record/shared entry, one
mapped production-only callee, zero remaining buckets, with entry and
call provenance asserted separately. Keep byte-for-byte capped/full
snapshot parity, exact two-versus-one emission counts, full aggregate
equality and invalid-cache refusal unchanged. Failure diagnostics now
print the synthetic expected/observed counts. Source-derived correction,
not a change to either discovery implementation; corrected hosted
execution still required.

## ER3.4c — Aggregate unmatched-entry review

For a successfully completed private four-build reconciliation, save the
aggregate JSON locally and summarize it without reading any executable,
cache, historical ledger or address inventory:

```bat
python tests_reference/summarize_reconciliation.py "C:\private\four-build-report.json"
```

The reviewer validates the exact report schema, scope, four named builds,
integer field types and all existing partition/evidence constraints before
producing deterministic JSON. Each build reports shared, reference-only
and production-only totals plus a disjoint seven-bucket review inventory
(shared withheld/conflicting, three reference-only dispositions, two
production-only mapping buckets). Evidence presence counts remain
non-exclusive; in particular mixed pointers, pointer-only records and
data hints cannot be summed to obtain unique functions. Exact coverage
fractions retain their numerator and denominator; an empty denominator
is null, not zero coverage. Historical counts are observations only;
zero cannot distinguish absent ledger from an empty ledger in v1.

The review is same-image address reconciliation, not a semantic match,
ground-truth false-negative rate, cross-build address join or instruction
to adopt or remove functions. No private identity or address fields
are accepted. Seven unittest methods passed locally under Python
3.13.5 with -W error and py_compile; exact source blobs matched tested
files. Tests include invalid schema/counts, overlap, zero denominators,
deterministic ordering and CLI duplicate-property refusal. Both
REFERENCE platforms are configured to run the review tests separately.
No retail reconciliation has been executed and actual production parity
remains pending.

## ER3.4c — Reproducible private execution entry point

Use clean local checkouts of the parent and the separately installed
reference source, with the parent R5900 submodule initialized at its
gitlink. The helper verifies the explicitly selected full parent
revision, the R5900 gitlink, the reference revision.txt pin, independent
checkout roots, and absence of tracked modifications. Use trusted
checkouts and keep sources/toolchains immutable; the tracked status
checks are not a guarantee against untracked files or transient changes.
Requires Python 3.12+, Git, CMake 4.5.1 or newer, Ninja and a supported
C++23 compiler (on Windows, the configured Visual Studio developer
command environment).

Supply the cold manifest (four original ELFs, optional ledger per image,
no cache fields), outside both source checkouts. All paths and distinct
ELF identities are checked before any build. Example, in the parent
checkout containing this helper, with the selected candidate checked
out and its full SHA supplied:

```bat
python tests_reference/run_private_reconciliation.py --parent "C:\Dev\MIPS-To-LLVM-IR-To-C" --reference "C:\Dev\EmotionEngine-Reference" --expected-parent FULL_COMMIT_SHA --manifest "C:\private\builds.json" --jobs 4 > "C:\private\four-build-report.json"
```

Build the two production tools independently of reference support,
install the pinned reference package locally, and build the consumer in
a separate configuration. No network checkout, proprietary artifact
upload, or redistribution of the reference is performed by the helper.
Build diagnostics go to stderr; only a complete validated aggregate
report goes to stdout. The helper rechecks source revisions and original
input hashes before and after reconciliation and removes temporary
builds, IR, caches and inventories. The existing summary tool reads the
result separately.

Six local Python orchestration tests passed under Python 3.13.5
with -W error; py_compile passed and source blobs matched the tested
files. The tests use synthetic inputs and mock build/Git calls: they
check revision/root guards, gitlink/pin selection, private path preflight,
build argument routing, temporary cleanup and changed input refusal.
REFERENCE runs these tests on both platforms. Actual native build and
private retail execution are still outstanding; the local chat runtime
has no pinned native binaries, cannot resolve GitHub for checkout, and
has CMake 3.31.6 rather than the required 4.5.1. Do not infer retail
results from these orchestration tests.

## ER3.4c — Corrective acceptance and private archive preparation

Published 0844df1a passed all 17 workflow conclusions. REFERENCE
48132002167 actual Linux 147710433670 and Windows 147710433749:
8/8 native CTests, 92/92 discovery fixtures, address/provenance
parser controls, 19 adapter, seven review and six private-runner
unittest methods, four actual cold snapshot fixtures, one four-build
parity check and two invalid-cache refusals, all passed on each
platform. R5900 baseline build and three fast shards passed;
integration Linux passed. This qualifies capped discovery on the
synthetic fixtures, not retail equivalence or complete discovery.

The local private-run helper now optionally accepts --archive with
a local ZIP. In this mode the four manifest elf values are exact
ZIP member names, not filesystem paths; optional ledger paths
remain external and relative to the manifest. Select four distinct
members explicitly. For example:

```bat
python tests_reference/run_private_reconciliation.py --parent PARENT_CHECKOUT --reference REFERENCE_CHECKOUT --expected-parent FULL_COMMIT_SHA --manifest PRIVATE_MANIFEST --archive PRIVATE_ZIP
```

Only selected ELF32 little-endian MIPS ET_EXEC members are streamed
to fixed temporary filenames, with declared size and distinct
identity checks. No other archive member is extracted; original
archive hash is checked before and after the run. Staging and builds
are removed with the temporary workspace. The header check is a
preflight, not a replacement for the actual loaders. Six new
synthetic staging tests plus six existing orchestration tests passed
locally under Python 3.13.5 with -W error and py_compile. The private
four-image archive was preflighted locally using the actual staging
helper: four distinct images, only four selected files staged, then
removed. No private paths, member names, identities or bytes are
committed. Actual retail discovery/reconciliation remains pending
because native tools cannot run in this chat environment. New
REFERENCE test step requires hosted validation; pins unchanged.

## ER3.4c — Actual private four-image reconciliation (accepted aggregate evidence)

The archive support at 9b187384 passed all 17 workflow conclusions.
REFERENCE 48135553662 actual Windows 147723075468 and Linux
147723075645 each passed 8/8 native CTests, 92/92 discovery fixtures,
both parser controls, 38 Python test methods (19 adapter, seven review,
six private orchestration and six ZIP staging), four real cold snapshot
comparisons, one four-build parity case and two invalid-cache refusals.
Baseline 48135553183 build and all three fast shards passed; integration
48135553362 Linux passed. Optional placeholder not counted as execution.

The previous local native-tool blocker was resolved without uploading
private inputs. Downloaded the actual Linux ee_recomp from the accepted
baseline build artifact 16202212739; ran independent cold discovery on
all four privately staged originals using only --max-functions=1.
All four exited successfully and each emitted exactly one IR function.
Compiled the production ee_discovery_audit from the same artifact's
sources (five translation-unit blobs verified against R5900
753c30508096dfe64552fef0816338d9b0e0cfe8), using GCC 14.2 C++23 and
link-time unused-section removal for the audit-only executable.
The independent reference source artifact 16186771730 is from
56ddb1ebe4fff83c8b0be95d8f2b2e009fb1625b; all 13 transitive headers
actually included by the audit match the exact pinned Git blobs at
0a19662eda9a8c9a55a13492f6d331290ee9f537. No later reference behaviour
was adopted. Compiled the exact parent discovery_reconciliation.h
(blob ee16d776981f8f5b11542a623ea927f3456621ad) with a minimal local
CLI main, not the CI-built consumer executable. Both native parser
controls passed. Existing Python reconcile_four and aggregate reviewer
accepted all four reports, including same-image cache fingerprint and
stable ELF/cache SHA256 checks. A separate local aggregate driver using
the same pinned reference audit independently matched all 154 fields per
build (616/616). This is local source-qualified execution, not a hosted
retail gate or full checkout build. No historical ledger supplied.

| Build | Production | Reference | Shared retained | Reference-only retained | Reference-only withheld | Production-only mapped |
|---|---:|---:|---:|---:|---:|---:|
| USA retail | 15601 | 25096 | 15570 | 8703 | 823 | 31 |
| Europe retail | 15581 | 25277 | 15550 | 8744 | 983 | 31 |
| Europe beta | 15554 | 24905 | 15523 | 8584 | 798 | 31 |
| Japan retail | 15552 | 24801 | 15522 | 9116 | 163 | 30 |
| Total (per-image counts) | 62288 | 100079 | 62165 | 35147 | 2767 | 123 |

All shared entries were retained; zero shared withheld/conflicting,
reference-only conflicting or production-only unmapped. Shared production
coverage is 62165/62288 (99.8025%). All 123 mapped production-only entries
have address_taken_heuristic provenance (31/31/31/30); this is not proof
of valid function boundaries. Reference-only retained records include
29348 pointer-only (7250/7294/7136/7668), 4686 frame observations,
1018 leaf observations and 74 direct-call observations; the evidence
columns may overlap and must not be added to infer unique functions.
No historical evidence imported; historical zero counts denote absent
ledger here, not absence of runtime discovery events. Do not treat
35147 retained candidates or 2767 withheld data hints as confirmed
missing functions. Counts are sums across different builds, not a
cross-image unique function count, semantic equivalence or a recall
rate against ground truth.

ER3.4c aggregate evidence is recorded. Remaining ER3 acceptance work:
review the 123 address-taken residuals, pointer-only and positive
reference-only evidence separately, cross-build shape/alias/CFG context
and existing discrepancies. Keep any production changes separately
qualified; no automatic adoption or ownership changes. Only aggregate
counts are recorded publicly; no private binaries, addresses, raw
inventories, source asset identities or historical ledgers committed.

## ER3.5a — Residual disposition and bounded flow observations

At d68e9d23 the DOCS-gated workflow conclusions succeeded; no new
native execution is inferred. Re-ran the actual four private cold
snapshots with the previously qualified local tools and canonical
reconciliation header; 616/616 aggregate fields exactly reproduce
the recorded ER3.4c results. The new optional test-only
ee_reference_residual_review accepts the same image-bound provenance
TSV as the canonical consumer, independently validates reconciliation
membership, and emits only aggregate counts. It separates retained
pointer-only records (the pinned audit's existing flow outcome),
other retained reference-only records (exact seven-source presence
mask), and production-only entries (mapping, recognized selector
and address-taken source observation). For non-pointer-only and
mapped production-only records use the existing reference's bounded
64-node intraprocedural candidate walk with the same outcome priority:
incomplete, unresolved, return candidate, no return; node limit
separate. This is an observation, not a proof of function ownership,
valid execution, data or absence of a return. No production changes.

| Flow observation | Pointer-only reference-only retained | Other reference-only retained | Mapped production-only |
| --- | ---: | ---: | ---: |
| Return candidate | 4324 | 5023 | 87 |
| Incomplete flow | 19359 | 48 | 16 |
| Node limit | 4926 | 710 | 16 |
| Unresolved transfer | 739 | 18 | 4 |
| Total | 29348 | 5799 | 123 |

Other retained exact evidence masks: call only 74, frame only 4684,
frame+pointer 2, leaf only 792, leaf+pointer 226, tail only 21.
All 123 production-only mapped entries have recognized initial
selectors and address_taken_heuristic provenance; retain as
production observations, not certified boundaries. All 2767
withheld reference-only observations remain withheld. The production
address-taken admission uses aligned loaded words and constructed
addresses plus its own function-start and linear return heuristic,
not the same section-based reference seed policy. No ledger supplied.
Next prioritize 74 reference-only call candidates (18/19/18/19)
and investigate their source context against the actual production
decoded inventory, before interpreting frame/leaf evidence or
cross-build similarity. No automatic additions/removals.

The exact reviewer compiled locally with GCC 14.2 C++23,
-Wall -Wextra -Werror; four synthetic contracts passed (mapped
production-only return, reference-only entry return, mismatched
fingerprint and duplicate address rejection). Four actual retail
reviews completed and all partitions were checked against prior
canonical counts; no private addresses or files committed. New
REFERENCE step builds this optional tool and runs synthetic tests
on Linux and Windows. Hosted acceptance of this new target is
pending. The remaining cross-build/residual review precedes ER3
overall acceptance and ER4.

## ER3.5b — Direct-call residual disposition

Published 484d83c2 passed 17/17 workflow conclusions. Actual REFERENCE
48140442875 Linux 147740450693 and Windows 147740450911 passed all
8 native CTests, 92 discovery fixtures, parser controls, 38 Python
methods, four residual review contracts and seven native parity cases
on each platform. Baseline build and three fast shards, integration
Linux passed; optional placeholder skipped.

Re-ran all four private cold snapshots and reproduced all 616
canonical aggregate fields. Re-examined the 74 retained reference-only
call candidates against the production decoded instruction and entry
prefix. The optional C++23 reviewer uses the independent reference
audit and direct-JAL source observations, checks per-target observation
counts, and compares each source PC and raw word to the production
decoded map. It partitions absent sources by whether either immediately
adjacent word is decoded, and partitions targets by decoded membership
and presence of a decoded source. No source ownership or runtime
reachability is inferred.

| Build | Call targets | Raw JAL observations | Decoded targets | Absent sources, neither adjacent word decoded |
| --- | ---: | ---: | ---: | ---: |
| USA retail | 18 | 126 | 18 | 126 |
| Europe retail | 19 | 127 | 19 | 127 |
| Europe beta | 18 | 126 | 18 | 126 |
| Japan retail | 19 | 127 | 19 | 127 |
| Total (per-image counts) | 74 | 506 | 74 | 506 |

All 74 targets already have a decoded instruction but are not separate
production entries. None of the raw JAL source observations is decoded.
This is consistent with the section-scan versus worklist distinction;
not proof the source words are data, that all target bodies are
complete, or that none needs an independent entry. No entry promotion,
ownership or execution changes. No historical ledger.

Use the wrapper with an existing cold cache and original ELF:
```bat
python tests_reference/review_direct_calls.py --elf PRIVATE_ELF --cache MATCHING_CACHE --production-audit AUDIT_EXE --reviewer REVIEW_EXE
```
The wrapper runs the existing full production cache validator first,
checks unchanged input hashes, stages the temporary provenance TSV,
and checks allowlisted aggregate fields and partitions. The native
reviewer only projects the decoded-word and entry prefix, verifies
identity, bounded counts, prefix length, alignment, duplicate PCs
and exact provenance inventory membership; it does not independently
interpret or validate the remaining indirect-transfer records.

An additional unresolved local observation: the USA artifact snapshot
length was 7165792 bytes, versus 7138856 calculated from the pinned
writer's seven 32-bit fields per JALR-site record (difference 26936,
four bytes per 6734 sites). Both the existing and freshly rebuilt
production audit accepted the original; the rebuilt audit rejected a
one-byte truncation and a one-byte extension. This apparent
source/artifact layout inconsistency remains open; no alternate
trailing format is inferred or admitted to production. All direct-call
observations use only the validated prefix, with the full audit
precondition retained. Do not treat this result as qualification of
the trailing layout.

Local exact sources compiled GCC 14.2 C++23 -Wall -Wextra -Wpedantic
-Werror; 13 synthetic contract observations passed (four caller/target
partitions, four invalid prefix cases, two adapter cases and three
aggregate rejections), py_compile passed. Four actual wrapper reviews
passed, matching canonical direct-call counts and stable original/cache
hashes. The new optional REFERENCE tests require hosted acceptance.
Next review frame/leaf residual decoded membership, then cross-build
evidence and ER3 acceptance; keep the layout discrepancy explicit.
No private addresses, raw inventories or binaries committed.

## ER3.5c.1 — Decoded membership of frame, leaf and tail-stub residuals

At 1026ce76, all 17 workflows succeeded; REFERENCE 48143424335
executed eight native CTests and 13 direct-call contracts on each
platform (Linux 147751004760, Windows 147751004691); recompiler
integration and R5900 baseline build/three fast shards succeeded.
ER3.5b hosted validation accepted.

Extend the existing audit-first direct-call review CLI with
`--residual-membership`. Reuse the unchanged decoded-prefix reader,
exact provenance membership and full production audit precondition.
Partition retained reference-only frame/leaf/tail records by exact
presence mask, pointer corroboration, decoded membership, immediately
adjacent decoded words, and the existing bounded flow outcome.
Overlapping evidence masks count each address once. The aggregate
parser checks each cell partition and the global total, never emits
private addresses. Membership does not establish ownership, source
validity, independent entry requirements or runtime reachability.
The cache prefix does not provide actual function ownership; no
ownership inference is attempted. Existing direct-call mode is unchanged.
Synthetic frame, leaf, tail and mixed-pointer fixtures cover decoded/
absent/adjacent/isolated and production-entry exclusion, wrapper and
malformed aggregate refusal. The new native membership/flow headers
were locally compiled using GCC 14.2 with C++23 and warnings-as-errors;
plain and mixed-pointer synthetic audits passed with all 13 transitive
reference header blobs matching the exact pin. Full integrated wrapper
and hosted contracts, and actual four-build membership review, remain
to be executed before acceptance.

## ER3.5c.4 — Source-derived cache size disposition

The apparent USA size discrepancy is resolved. In the exact pinned
R5900 `src/ee/ee_recomp.cpp` (blob 2c39604768247ff1606f0d20d1244cd04055d33e)
and `include/ee/function_analyzer.h` (blob 2e20f860484fbf8defb559377b1b19c87b5382d9),
both read and write serialize each field using sizeof its actual type.
The seven fields are six uint32_t fields (caller, PC, register, known,
target, aligned) and one uint64_t source value, not seven uint32_t fields.
Each site occupies 32 bytes, not 28. The complete size on the qualified
little-endian hosts is 36 + 8*instruction_count + 4*(entry_count +
jalr_target_count + jalr_only_count) + 32*site_count. For 6734 sites
the correction is 26936 bytes: 7138856 + 26936 = 7165792, exactly the
observed size. Both source blobs independently matched the earlier
downloaded production artifact. This explains the accounting discrepancy
without a format change, defect claim or pin update. Prior full-audit
acceptance and truncation/extension refusals remain required; this
source accounting does not replace the validator.

## ER3.5c.1/c.2 — Four-build decoded membership and pointer evidence

At 4ef8503c, all 17 workflows completed successfully. REFERENCE
48145903411 actual Linux 147759783835 and Windows 147759783469
each passed 8 native CTests, 13 direct-call and 10 decoded-residual
contract observations; actual cold/full synthetic parity steps passed.
R5900 baseline build and three fast shards and integration passed.

Recreated four private cold production snapshots (limited IR emission
only) with the previously qualified native artifact. Rebuilt the
production cache audit locally; all six relevant R5900 source blobs
verified against the exact parent pin. Used a standalone local
aggregate harness with the exact published decoded-residual header
and new pointer-residual header, requiring successful full production
audit, fingerprint and exact entry-set equality, unchanged SHA256
of ELF/cache before and after. This is local header execution with
an independent prefix harness, not execution of the newly extended
canonical CLI/wrapper. Previous counts reproduced.

| Build | Frame/leaf/tail total | Decoded | Absent | Pointer-only total | Decoded | Absent |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| USA retail | 1435 | 1434 | 1 | 7250 | 2479 | 4771 |
| Europe retail | 1431 | 1430 | 1 | 7294 | 2458 | 4836 |
| Europe beta | 1430 | 1429 | 1 | 7136 | 2438 | 4698 |
| Japan retail | 1429 | 1428 | 1 | 7668 | 2424 | 5244 |
| Total | 5725 | 5721 | 4 | 29348 | 9799 | 19549 |

The four absent positive candidates are frame-only. All absent
positive/pointer candidates had neither adjacent decoded word.
Pointer-only exact presence-mask partition (all have mixed-section
source evidence; array/family flags may overlap at the candidate level):

| Mixed evidence | Array slots | Family memberships | Total | Decoded | Absent |
| --- | --- | --- | ---: | ---: | ---: |
| Yes | Yes | Yes | 297 | 90 | 207 |
| Yes | Yes | No | 21651 | 7256 | 14395 |
| Yes | No | Yes | 2612 | 501 | 2111 |
| Yes | No | No | 4788 | 1952 | 2836 |
| Total | | | 29348 | 9799 | 19549 |

Pointer bounded-flow totals exactly reproduce ER3.5a: 4324 return,
19359 incomplete, 4926 node limit, 739 unresolved. Positive
frame/leaf/tail totals: 4988 return, 48 incomplete, 673 node limit,
16 unresolved. All global and per-group partition sums checked.
No inference of function ownership, source intent, or reachability.

Extend the same reviewer/wrapper with --pointer-membership, using
the pinned audit record fields mixed_pointers, array_slots,
family_memberships and existing pointer_flow; no repeat flow walk.
The 8 exact evidence masks x 4 membership states x 6 flow outcomes
are independently exercised on synthetic audit records (192 cells)
with four exclusion controls. Exact new headers compiled locally
GCC 14.2 C++23 -Wall -Wextra -Wpedantic -Werror; native contract
passed. Existing Python CI contract extends the wrapper/CLI checks
and aggregate parser refusal tests. Integrated CLI/wrapper tests
for this revision remain outstanding. No production changes, no
private inventories/addresses published. Next ER3.5c.3 production-only
evidence review and ER3.6 cross-build disposition; do not promote
any entry automatically.

## ER3.5c.3 — Production-only source witness disposition

Four private cold production snapshots regenerated using the previously
qualified production recompiler artifact, limiting IR emission only.
Rebuilt production audit from the same five translation units, with
all six relevant R5900 source blobs (including ee_recomp.cpp) matching
the exact pin. All 13 transitive reference header blobs also match
the pinned reference. Production entry counts reproduce 15601/15581/
15554/15552. Independently compare exact entry-set membership, image
fingerprint and unchanged ELF/cache SHA256 after full production audit.

The production address-taken admission scans aligned file-backed
PT_LOAD words and LUI/ADDIU or LUI/ORI pairs within 64 bytes. Its
separate function-start and linear return predicate is already applied
by the full audit, and is deliberately not reimplemented. Observe
only seed witnesses for entries absent from all reference dispositions,
partitioning exact three-bit presence masks, address-taken provenance
and decoded membership. Reuse the audit-first reviewer with
--production-membership. The bounded segment scan refuses excessive
work instead of silently discarding observations.

| Build | Production-only | Address-taken with ADDIU witness only | Decoded |
| --- | ---: | ---: | ---: |
| USA retail | 31 | 31 | 31 |
| Europe retail | 31 | 31 | 31 |
| Europe beta | 31 | 31 | 31 |
| Japan retail | 30 | 30 | 30 |
| Total | 123 | 123 | 123 |

No raw aligned pointer or ORI witness matched any of these entries.
All 123 are independently present in the production decoded map.
This supplies an explanation for the difference in seed mechanisms;
it does not establish that the observed source pair is executable,
that its materialization is semantically valid or that an independent
function boundary is justified. No discovery policy or ownership changes.
All observations are per-image, not unique cross-build functions.

Exact new header compiled locally GCC 14.2 C++23 -O2 -Wall -Wextra
-Wpedantic -Werror and executed in a standalone harness against actual
retail snapshots. All 32 synthetic combinations of witness mask,
decoded membership and provenance passed using sectionless ELF
fixtures. This is header-level validation, not integrated CLI
or wrapper execution. Added 38 integrated contract observations
(32 partitions, adapter, truncated prefix, four parser refusals);
hosted execution pending. Next ER3.6 cross-build disposition.

## ER3.6 — Cross-build disposition and discovery acceptance evidence

ER3.5c.3 implementation at 0057be53: actual REFERENCE 48150016341
Linux 147774448344 and Windows 147774448208 passed 8 native CTests,
4 bounded residual, 13 direct-call, 10 decoded membership, 9 pointer
membership (192 cells, four exclusion controls) and 38 production-only
contract observations each; actual capped/uncapped production parity
executed successfully. Recompiler integration 48150016514 passed.
R5900 baseline 48150016430 build passed; three fast shards remained
active at initial inspection. Overall ER3 acceptance requires the
remaining baseline validation on this exact implementation revision.
Do not infer additional native testing from a documentation gate.

Reused the exact independent reference's ee-compare-functions
--context mode at 0a19662eda9a8c9a55a13492f6d331290ee9f537.
The available source archive was newer: reconstructed the two changed
sources and verified exact Git blob identities for compare_functions.cpp
(eb50046aaef96bcbd255e9beb612d958e946ce32) and
function_comparison_context.hpp (780933fed945d8327217c417643d837509e6ddde),
plus cli_output.hpp and all 14 transitive installed headers (17 source
files total). Strict GCC 14.2 C++23 -O2 -Wall -Wextra -Wpedantic -Werror
build succeeded. No newer matching modes or pin changes. Executed the
pinned tool twice on the four original private ELFs; parsed reports
identical. The local aggregate join used the existing cold snapshots,
the rebuilt full production audit, exact cache/audit entry-set equality,
unique candidate coordinates, complete eligible/limited/incomplete
partitions and unchanged SHA256 for all eight inputs. No private
coordinates, paths, inventories or ELF bytes are published.

The pinned matching report reproduces the independent reference's
44854 shape groups (38290 in one image, 836 in two, 356 in three,
5372 in four), 4412 non-short unique four-image groups (1386 raw-exact,
3026 normalized-only), 3977 fixed anchors and 3695 context partitions.
Among same-image duplicate groups, 249 additional unique non-short
four-image context partitions are disjoint from the unique base groups.
No short-group promotion, address transfer, broad operand masking,
or newer linked-text/similarity methods used.

| Evidence category | None of four production entries | One | Two | Three | All four | Total |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Unique non-short base shape | 612 | 6 | 1 | 0 | 3793 | 4412 |
| Raw-exact subset of base | 158 | 0 | 0 | 0 | 1228 | 1386 |
| Normalized-only subset of base | 454 | 6 | 1 | 0 | 2565 | 3026 |
| Additional non-short context | 32 | 0 | 0 | 0 | 217 | 249 |

The seven partial base groups remain observations, not region-specific
function omissions. The 612 base and 32 context groups with no
production entry membership are not evidence of missing execution
coverage. The 256-node matcher and the earlier 64-node residual
review have different eligibility criteria; do not equate their
flow categories or count them as independent function confirmations.

| Build | Eligible shared | Eligible reference-only pointer | Eligible reference-only other | Limited shared | Limited residual | Incomplete shared | Incomplete residual |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| USA retail | 14981 | 2065 | 1433 | 380 | 425 | 209 | 4780 |
| Europe retail | 14959 | 2055 | 1430 | 382 | 417 | 209 | 4842 |
| Europe beta | 14935 | 2034 | 1429 | 380 | 406 | 208 | 4715 |
| Japan retail | 14932 | 2021 | 1428 | 381 | 403 | 209 | 5264 |
| Total | 59807 | 8175 | 5720 | 1523 | 1651 | 835 | 19601 |

The retained reference coordinates independently reproduce all four
same-image shared and retained-residual counts: 62165 shared, 35147
reference-only retained, 123 production-only, 2767 reference-only
withheld and zero conflicts, with previous reconciliation confirming
zero shared withheld/unmapped production-only. Source witness review
accounts for all production-only observations. Decoded membership,
pointer evidence, bounded flow and cross-build candidate evidence
have now been dispositioned without modifying discovery or ownership.

ER3 scope is read-only architectural evidence and differential
reconciliation, not completeness against ground truth. No historical
runtime ledger or physical hardware evidence was supplied. Remaining
uncertainty about candidate intent, independent entry validity, actual
ownership and semantic correspondence is explicit and is not an ER3
blocker. Do not continue expanding ER3 solely to explain every
candidate. After baseline acceptance at 0057be53, proceed to ER4.1:
compare the existing production execution path against the pinned
integer candidate model for canonical nontrapping scalar operations,
raw 128-bit GPR state including high-limb preservation, zero register
and operand/destination aliasing. Separate supported reference scope
from unsupported shifts, immediates and exception cases; extend only
with evidence. Reuse actual production execution/replay and existing
test harnesses, not a new execution engine. No dependency or production
changes in this evidence-only checkpoint.

### ER3 acceptance

R5900 baseline 48150016430 subsequently completed: build and all three
fast CTest shards executed successfully (optional placeholder skipped).
All 17 workflow conclusions succeeded at implementation revision
0057be53ff0a076f24fefc117109389f25f5e7b1. Combined with the actual
four-image evidence above, ER3 is accepted within its read-only scope.
The next implementation phase is ER4.1. Documentation-only descendants
do not qualify any new native execution or production changes.

## ER4.1a — Actual bounded RAM interpreter scalar differential

ER3 is accepted; the two documentation descendants through b8999d65
completed all 17 workflow conclusions without new native acceptance.
Start with the ten canonical nontrapping register-register scalar
operations covered by the pinned integer_candidate.hpp. Execute one
actual instruction using ee_execute_ram_callback, a synthetic 8 KiB
RAM allocation, and return boundary at entry+4. Do not introduce a
second production interpreter or treat decoder recognition as execution.

| Operation family | Selectors | Local cases |
| --- | --- | ---: |
| 32-bit wrap and sign-extension | ADDU, SUBU | 12288 |
| 64-bit wrap | DADDU, DSUBU | 12288 |
| Scalar logical | AND, OR, XOR, NOR | 24576 |
| Scalar comparison | SLT, SLTU | 12288 |
| Total | 10 | 61440 |

Each operation exercises 12 source/destination alias topologies,
all 16x16 directed boundary operands per topology, and 256
deterministic random cases with rotating nonzero register indices.
Initialize nonzero random raw high limbs and compare all 32 GPRs
limb-for-limb after each instruction, including zero and untouched
registers. Check HI/LO and HI1/LO1, SA, exit reason, PC, one retired
instruction, unchanged code word and zero TLB writes. No timing or
coprocessor-state equivalence claim. Additional 120 deliberately dirty
GPR0 backing-storage controls exercise zero reads/discarded writes;
this is an implementation guard, not a claim about architectural
visibility of noncanonical backing bytes. The 27 reference-only
controls check invalid reserved fields even for discarded destinations,
and refusal of unmodeled trapping arithmetic, shifts, immediates and
multiply without state changes. They do not qualify production behavior
for these encodings.

Local strict GCC 14.2 C++23 -O2 -Wall -Wextra -Wpedantic -Werror
compiled the real ee_ram_interpreter.cpp, ee_memory.cpp,
ee_exceptions.cpp and ee_cycle_scheduler.cpp, with the exact test and
section garbage collection; 30720 directed, 30720 random, 120 storage
and 27 reference-scope cases passed. Dependency files identify 39
production source/header blobs, all individually matched against
753c30508096dfe64552fef0816338d9b0e0cfe8. The reference integer header
matches blob 8cf0a7a21f4746979ed3c9a11b61b2f454f09ed9 at the exact
reference pin. No stubs or substitute interpreter. Local direct
compilation does not qualify the full integrated CMake ee_core link.

The optional consumer registers ee_reference_scalar_execution only
when the production ee_core target exists. REFERENCE Linux/Windows
reuse the existing production configuration and build ee_recomp,
ee_discovery_audit and the scalar differential executable; execute the
new CTest explicitly with no-tests=error. Ordinary builds still never
find or link the reference. No new CI job or dependency pin. Hosted
acceptance pending. Next compare lifted/native execution against the
same scoped integer oracle using the existing fixture infrastructure;
then extend supported reference evidence where needed for shifts,
immediate operations and exceptions. No production code modified.

## ER4.1b — Lifted LLVM IR and native scalar execution

ER4.1a accepted at 831dd506: all 17 workflow conclusions succeeded.
Actual REFERENCE 48152679900 Linux 147783786478 and Windows
147783786567 each executed the integrated scalar test (30720 directed,
30720 random, 120 storage controls and 27 reference-scope controls)
and prior consumer/parity checks. R5900 baseline 48152679921 build and
three fast shards passed; integration 48152679941 passed.

Extract the existing scalar selectors, operands and alias layouts
into a common test-only header. The new fixture uses the actual decoder,
function_analyzer and module_builder::emit_function_cfg to emit 120
one-instruction LLVM modules (ten selectors x twelve fixed layouts),
with one exact named entry per encoded word. No IR rewriting or
handwritten instruction semantics. Generate the native entry table
from the same encoded word set; reject duplicate or invalid fixtures.
Compile unchanged IR with host Clang at -O0 and -O3, then link two
native differential executables to the same production ee_core and
pinned reference. Compare each native invocation's GPR limbs, HI/LO
pairs, SA, sequential PC and dispatcher exit against the reference
and separately execute the same word/state via the existing RAM
callback. Native uses a null runtime, so timing/retirement-counter
observations are not compared for that path. No substituted helpers.

Local GCC 14.2 strict C++23 compiled the new fixture and harness,
using production sources from the earlier CI artifact and previously
verified interpreter objects. All 14 production decoder/CFG/loader/
lifter translation unit blobs matched the R5900 pin (the four decoder/
CFG/loader units were verified in ER3). Lifter transitive header
identity was not exhaustively reverified locally. The existing
module_builder_cfg.cpp unused-variable diagnostic prevents a blanket
GCC warnings-as-errors build of those production sources; the new
fixture and comparison source compiled warnings-as-errors separately.
Clang 17 compiled all 120 unchanged modules at O0 and O3. Each native
run passed 30720 directed plus 30720 randomized operand comparisons,
120 dirty-zero backing-storage controls and 27 reference-scope
controls. 122880 native comparisons plus 240 native storage controls
across both levels; repeated same input corpus, not unique tests
or hardware qualification. Native layouts use fixed indices to avoid
thousands of IR modules; original interpreter-only test still rotates
nonzero register indices. The local run links actual production objects,
not the full CMake target.

Enable native scalar tests explicitly in the existing production-enabled
REFERENCE configuration, requiring a host Clang rather than silently
skipping. CMake generates individual unmodified IR files and compiles
them to host objects; independent reference and ordinary builds remain
unchanged. No additional CI job or runtime dependency. Full integrated
Linux/Windows CMake execution remains pending. Next ER4.1c review
reference support for shifts, immediate operations and trapping
arithmetic; keep unsupported and exception evidence separate.
No production changes or pin movement.

## ER4.1c — Scalar scope and production-path agreement

At be1d3a72, actual REFERENCE 48154531986 Linux 147790384947 and
Windows 147790384891 passed all three integrated scalar execution
tests with the previous exact counts, plus the existing consumer
and parity checks. R5900 baseline 48154532224 remained active at
initial inspection. Do not infer completion from a partial workflow.

The pinned reference decoder describes 29 additional canonical
scalar selectors: nine fixed shifts, six variable shifts, eight
nontrapping immediate instructions, and six trapping arithmetic
instructions. The pinned integer_candidate.hpp executable model
does not implement any of them. Its unsupported return and unchanged
GPR state are checked independently of production decoder validity.
The reference must not be treated as an arithmetic oracle here.

The bounded RAM callback executes SLL/SRL/SRA, ADDIU/DADDIU,
SLTI/SLTIU, ANDI/ORI/XORI/LUI (11 selectors); the other 18 refuse.
Extend the existing native fixture with 198 additional canonical
words using four shift counts (0,1,16,31), five immediate fields
(0,1,7fff,8000,ffff), destination/source alias and zero cases.
LUI has canonical zero source only. Reuse the existing 16 edge
operands and deterministic register initialization. For callback
supported words compare interpreter/native both GPR limbs, PC and
exit boundaries and preserved HI/LO pairs/SA. For interpreter-only
configuration check preservation, not destination low64 correctness.
For unsupported callback words check explicit refusal, no retirement,
unchanged GPRs and HI/LO/SA. These are fallback capability observations,
not architecture trap qualification or a verdict on native support.
No native execution of the 18 refused words in this batch.

Local GCC C++23 strict compile of new harness and fixture, actual
production decoder and previous production objects; Clang 17 compiled
318 unchanged emitted IR modules per O0/O3. Interpreter-only and
both native executables passed all original scalar tests plus 3168
supported and 288 refusal cases per run. 6336 additional native/
interpreter comparisons total across levels; 3456 reference
unsupported-state controls per run. No independent reference
execution results for these 29 families and no physical measurements.
The existing REFERENCE workflow runs the same three test targets;
CMake increases generated object count to 318. Full integrated CI
pending. No runtime modifications, dependency changes or vendored
reference code. Next ER4.2 HI/LO evidence and native comparisons.

### ER4.1c Windows qualification correction

REFERENCE 48155875879 actual Linux 147795029531 succeeded; Windows
147795029594 failed at scalar_scope.h:52 C4459, local layouts hiding
scalar_corpus::layouts via the consumer using-directive. Rename to
scope_layouts rather than suppress the warning. No test or semantic
change. Local strict fixture/harness and O0/O3 regression passed;
MSVC execution requires the new hosted gate. No pin or production
changes.

## ER4.2a — Scalar HI/LO native multiplication and division

Reuse the existing actual decoder, CFG analyzer and production LLVM
emitter fixture. Add eight selectors (MULT/MULTU/MULT1/MULTU1 and
DIV/DIVU/DIV1/DIVU1), twelve multiply register layouts and four
canonical divide layouts with reserved rd zero: 64 new emitted
modules. The pinned reference primary_constraints.hpp checks the
eight specified encoding field patterns, but integer_candidate.hpp
does not implement HI/LO effects. The bounded production RAM callback
also refuses all eight. Check explicit refusal, zero retirement,
unchanged GPR limbs, both HI/LO pairs, SA, PC and unchanged word
for the full 32768-case corpus; these are not three-way execution
matches. Decode recognition is not semantic proof.

The native comparator uses separately written widened 32x32 integer
multiplication and widened signed/unsigned quotient and remainder
projections; explicitly sign-extend each result word and check the
selected bank, untouched bank and all 32 GPR limbs. Check the optional
multiply destination including source alias and GPR0 suppression,
and dispatcher PC/exit. Distinguish INT32_MIN/-1 from ordinary
division; zero-divisor expectations are an observed policy, not
mathematical or architecturally required results. The pinned
reference J4/J5 evidence (docs/analysis/phase-j-emulator-arm64.md,
blob 457812c6f1c258825365bf25ab6e5f614bd67f63) documents the
contrasting orbum no-write/incorrect-bank observations and the
ARMSX2-derived zero-result policy. Neither is a fresh hardware
measurement; prior AArch64 host evidence does not qualify actual
EE state publication. Do not label source-policy disagreements
as proved hardware defects.

| Native projection | O0 | O3 |
| --- | ---: | ---: |
| Multiplication | 24576 | 24576 |
| Ordinary division | 5364 | 5364 |
| Zero-divisor policy | 2816 | 2816 |
| Signed division overflow | 12 | 12 |
| Total | 32768 | 32768 |

Local GCC 14.2 compiled the fixture and test with C++23 -O2 -Wall
-Wextra -Wpedantic -Werror; rebuilt actual production decoder/CFG/
lifter sources from the previously verified snapshot (production
translation units compiled separately), linked previous verified
runtime objects, no source edits. Actual interpreter-only harness
passed all refusal and prior scalar checks; Clang 17 compiled all
64 new unmodified modules at both levels. All prior 318 modules
byte-identical on regeneration; reused their locally built native
objects. Both full native executables passed the above and prior
scalar regressions, including the scope_layouts warning correction.
All local counts per execution level, not unique hardware trials.
Native uses null runtime, no timing/counter qualification. Existing
CMake native module count increases to 382, no additional workflow
or runtime dependency. Full integrated hosted validation pending.
No production changes or pin movement. Next ER4.2b MADD/MADDU and
bank-transfer evidence; packed accumulators remain ER4.3.

## ER4.2b — Scalar multiply-accumulate and bank transfers

Extend the actual production LLVM fixture with 64 canonical words:
four MAC selectors with 12 existing alias layouts, and eight
full-width register transfer selectors with two layouts (r0 and r31).
The independent pinned decoder and specified encoding constraints
match all words. Its integer execution candidate and bounded RAM
callback refuse these selectors; assert unchanged GPR limbs, both
HI/LO pairs, SA, and zero callback retirement. Do not treat refusal
as architectural execution parity.

The separate MAC projection computes a widened 32-bit signed or
unsigned product plus the accumulator modulo 2^64, combines only
the low 32 bits of the selected HI and LO, and sign-extends the
result words. Directed inputs use four initial accumulators
(0, all ones, signed max, signed min), 16x16 existing operand pairs
and randomized noncanonical high halves of HI and LO. The random
corpus adds 256 cases per layout. Transfers read/write full low64,
discard GPR0 writes, preserve the GPR high64 and untouched banks.
Use existing state comparison and actual native dispatcher boundary.
Native execution uses null runtime; no timing or sequence-hazard
claims. The mathematical projections are local test expectations,
not newly supported reference execution or fresh hardware evidence.

Local GCC C++23 -O2 -Wall -Wextra -Wpedantic -Werror compiled
the new harness and fixture, linked prior qualified production
decoder/CFG/lifter and runtime objects. Regenerated 382 previous IR
modules byte-for-byte identically, reusing their native objects.
Clang compiled 64 added unmodified modules at both O0 and O3.
Interpreter-only and both full native regressions succeeded.
Each native run passed 61440 MAC and 4352 transfer cases (65792
total), including 7730 unsigned carry-out observations for the
modulo addition projection; reference/callback refusal and
preservation controls passed for the same corpus. O0/O3 total
131584 native comparisons, not unique hardware observations.
The initial local link command included duplicate prior objects;
corrected the object selection and successfully linked both runs.
No production changes, test weakening or dependency changes.
Existing optional CMake fixture count increases to 446. Hosted
integration remains pending. Next ER4.3a packed wrap/saturating
arithmetic and logical operations against the actual pinned
integer candidate, then packed accumulator cases separately.

## ER4.3a — Packed arithmetic and logical reference execution

ER4.1c correction fc4174b8 qualified on both platforms: REFERENCE
48157443191, R5900 baseline 48157443176 and integration 48157443370;
all 17 workflow conclusions passed. ER4.2a/b published at 53b40083;
hosted qualification of that revision remains separate.

Extend the existing native fixture with 264 canonical words (22 packed
selectors and 12 register layouts), retaining all 446 preceding entries.
Directly compare the pinned executable integer candidate with actual
production decoder/CFG/emitter and native code. Mixed-lane edge pairs,
random operands, aliases and dirty zero storage exercise both 64-bit
limbs and all lanes. For the six byte arithmetic selectors, all 65536
operand pairs occur in each of the 16 lanes with distinct source and
destination registers. All 32 GPRs and both HI/LO banks, SA, PC and
exit status are checked. The RAM callback refuses every packed case
with unchanged GPRs and accumulators and zero retirement.

| Packed corpus | Cases per native level |
| --- | ---: |
| Directed | 67584 |
| Randomized | 67584 |
| Dirty zero controls | 264 |
| Exhaustive byte pairs | 393216 |
| Total | 528648 |

Local isolated GCC 14.2 C++23 strict fixture and harness compiled;
Clang 17 compiled 264 new unmodified emitted modules at O0 and O3.
The callback-only harness and both native levels passed the full new
corpus. All five reference header dependencies and sixteen production
translation units used in this local run matched pinned blob identities;
production transitive headers were not independently reverified here.
The two new headers are identical to the locally tested blobs. The
isolated driver used the same emitter body and appended index range;
prior 446 module regeneration and complete integrated CMake regression
remain outstanding, rather than inferred from the isolated test.
The new integrated inventory is 710 modules. No production changes or
pin movement. No claim of physical hardware or native timing accuracy.
Next ER4.3b packed accumulators and related scoped effects.

## ER4.3b.1 — Packed word multiplication and accumulation

The pinned reference data/isa/mmi-hilo.json (blob
0aad15bb3150b08b185cf7781a042bf846b76d69) records source-inspected
packed bank semantics, not executable HI/LO effects. Cover PMULTW,
PMULTUW, PMADDW, PMSUBW and PMADDUW using 60 canonical words (five
selectors and the existing 12 register layouts). Widen signed or
unsigned low words of each GPR limb independently; add/subtract
modulo 2^64, or replace the accumulator for multiplication. Check
sign extension of each result word into LO0/HI0 and LO1/HI1, full
128-bit rd, discarded zero writes and zero reads, and all unrelated
GPRs and SA. Random upper source words and noncanonical bank halves
must not influence the mathematical result. Use the existing state
comparison and signed-word helper, no new production model.

| Packed word corpus | Cases per native level |
| --- | ---: |
| Directed | 61440 |
| Randomized | 15360 |
| Dirty zero controls | 60 |
| Total | 76860 |

Local GCC 14.2 C++23 strict isolated emitter and harness linked the
previously pinned production objects. Clang 17 compiled all 60 new
unmodified IR modules at O0 and O3. Callback-only and both native
levels passed the complete new corpus. Pinned integer candidate and
RAM callback refuse all cases, with checked state preservation and
zero callback retirement; native comparisons use a widened mathematical
projection, not independent reference execution. The isolated harness
reused exact bodies of the existing state and signed-word helpers.
Initial local link attempts lacked required runtime objects/dead-section
elimination; corrected linkage and reran successfully without altering
production or tests.

Separate local native replay of 15 recorded hardware observations per
level (zero-based rows 10,26,29 for each of the five selectors) passed.
Source: pinned R5900 tests/smoke/mmi_hardware_vectors.py, blob
690c18e054a9b081e87411e534b25c4c9bcf749c, derived from ps2autotests
97469ffbed8631277b94e28d01dabd702aa97ef3. Its blob matches the
historical source cited in the reference. No vectors vendored into
the parent; this local selection is not fresh hardware evidence.
Existing production mmi_hilo_ir_runtime and mmi_mac_ir_runtime passed
in ER4.2 baseline 48159355180 fast-1 job 147809717661.

ER4.3a actual REFERENCE Linux and Windows executed 8 foundation
and 3 execution tests each, reproducing 528648 packed cases per run
at 35ef9def. Baseline acceptance separate. This batch extends the
integrated fixture to 770 modules, previous emission order preserved;
prior IR byte-regeneration and full integrated regression pending.
Local production object identities inherited from ER4.3a; transitive
headers not independently reverified. No pin or production changes.
Next ER4.3b.2 packed halfword multiplication and accumulation.

## ER4.3b.2 — Packed halfword multiplication and accumulation

Cover PMADDH, PMSUBH, PMULTH, PHMADH and PHMSBH: 60 additional
canonical words using all 12 existing layouts. The source-inspected
reference mmi-hilo.json (0aad15bb3150b08b185cf7781a042bf846b76d69)
describes eight signed halfword products, eight independently wrapping
32-bit accumulator words ordered LO0, HI0, LO1, HI1, and the four
even words in rd. For horizontal operations check the low-word sum
or odd-minus-even difference separately from the deterministic upper
word policy (odd product or complement); the upper words are not
architecturally guaranteed for unmeasured operands. Check full GPR
state, banks, SA, aliases, zero suppression and dispatch boundaries.
The executable integer candidate and callback refuse these selectors;
assert zero retirement and preserved state, not execution parity.

Local GCC14.2 C++23 strict isolated emitter and harness built using
previous production objects. Clang17 compiled all 60 unmodified IR
modules at O0/O3; callback-only and both native levels passed 61440
directed, 15360 randomized and 60 dirty-zero cases each (76860 total).
Separately replayed 15 historical hardware records per native level
(rows 10,26,29 per operation from pinned mmi_hardware_vectors.py,
blob 690c18e054a9b081e87411e534b25c4c9bcf749c); all 30 comparisons
passed. The initial historical replay link omitted the production
trace helper, corrected by linking existing production objects.
No new physical measurements or copied vectors committed. Existing
production source identity inherited from ER4.3a; transitive headers
not independently reverified. Integrated fixture grows to 830 modules;
prior emission order retained but full regeneration and integrated
CMake regression pending. No production changes or pin movement.
Next ER4.3b.3 packed bank transfers and PMFHL/PMTHL layouts, then
division separately.

## ER4.3b.3 — Packed bank transfers and accumulator layouts

ER4.3b.1 accepted at 32a76140: all 17 workflow conclusions passed,
actual Linux/Windows REFERENCE 48162618440 reproduced 76860 word
cases per run; baseline 48162618348 and integration 48162618326
passed. ER4.3b.2 published at f53901b7, qualification pending.

Cover PMFHI/PMFLO, PMTHI/PMTLO, PMFHL.LW/UW/SLW/LH/SH and
PMTHL.LW. Use 30 canonical words (ten selectors/layouts, three
register choices r0/r3/r31), including reserved zero fields. Compare
reference decoder and specified encoding fields. Test full 128-bit
transfers, independent bank ordering, low/high word extraction,
signed 64-to-32 saturation and sign extension, eight low-halfword
or signed 32-to-16 saturated lanes, and PMTHL low-word writes with
preserved upper words. Mixed edge pairs sweep low/high SLW input
words; random upper words verify independence. Check all GPR limbs,
all four banks, SA, zero-register backing controls and dispatch state.

Local GCC14.2 strict C++23 isolated emitter/harness, using previously
qualified production objects and the actual pinned reference headers;
Clang17 compiled 30 unmodified generated modules per level. Actual
callback-only and O0/O3 runs each passed 7680 directed, 7680 random
and 30 dirty-zero cases (15390 total, 30780 native comparisons).
Both pinned integer candidate and RAM callback refuse with preserved
state and zero callback retirement. The native projection follows
source-inspected mmi-hilo.json semantics, not independent executable
HI/LO reference parity or fresh hardware observations. No historical
vectors added for these transfer/layout operations. Source identity
inherited from previous local pinned-object verification; transitive
headers not independently reverified. Integrated fixture extends to
860 modules, prior emission order retained. Full earlier IR byte
regeneration and integrated CMake acceptance remain outstanding.
No production changes or pin movement. Next ER4.3b.4 packed division
and exceptional operand policies.

## ER4.3b.4 — Packed division and exceptional operands

Cover PDIVW, PDIVUW and PDIVBW: 15 canonical encodings with five
source layouts including aliasing and zero sources, reserved rd=0.
The pinned decoder and specified fields must match. Use widened signed
and unsigned mathematical division for ordinary operands, and classify
zero-divisor and signed INT32_MIN/-1 narrowing as explicit production
policies. PDIVW/UW write sign-extended quotient and remainder words
in each of the two banks; PDIVBW broadcasts a signed low halfword
across four signed numerators and writes four packed result words.
Check all GPR limbs, both accumulator pairs, SA and dispatch state.
The pinned reference mmi-hilo.json identifies these selectors as
review-required; neither executable integer candidate nor RAM callback
supports them. Refusal must preserve state and retire nothing.

Local GCC14.2 C++23 strict isolated fixture/harness linked previously
pinned production objects; Clang17 compiled all 15 new unmodified
emitted modules at O0 and O3. Callback-only and both native levels
passed 7695 cases each (3840 directed, 3840 randomized, 15 dirty-zero).
Each native level compared 20520 lane results: 11704 ordinary,
8788 zero-divisor policy and 28 signed-overflow policy. Exact counts
are enforced and the final sources rerun successfully. This is
15390 instruction comparisons / 41040 lane comparisons across
native levels, not fresh hardware measurements or executable
independent reference parity. No historical vectors replayed for
this batch. Existing production object identities inherited from
ER4.3a; transitive headers not independently reverified. Integrated
fixture grows to 875 modules; previous emission order retained but
full regeneration and integrated CMake qualification pending. No
production edits or pin changes. Next ER4.3c acceptance/coverage
review against the pinned packed integer and HI/LO inventories.


## ER4.3c — Packed execution coverage and scoped acceptance review

Review implementation 56f90107fcac7bb77d1f32085aae4160abdc801a.
Compare all five packed corpus headers and five corresponding execution
headers against the exact published Git blobs (10/10 match). Local
reference data/isa/mmi-lanes.json (402912cb28deb1b7fa0c82a302921465bc788c36),
data/isa/mmi-hilo.json (0aad15bb3150b08b185cf7781a042bf846b76d69),
integer_candidate.hpp (8cf0a7a21f4746979ed3c9a11b61b2f454f09ed9)
and primary_constraints.hpp (333fba719a788980f712a66f2d0e2e324a164669)
match the exact reference pin. The five packed corpora cover 45
distinct selectors/layouts, representing 41 distinct instruction
names. The independent executable model's 22 packed selectors are
all represented; a strict C++23 standalone audit of all 2048 MMI
function/subselector combinations using the public retirement API
returned completed for exactly those 22 and unsupported with unchanged
GPR storage for the other 2026. This is a model scope sweep, not a
claim that all those words are valid architectural encodings.
All 19 named HI/LO records are covered, including all five PMFHL
layouts and PMTHL.LW. These use source-inspected mathematical or
explicit policy projections, not independent executable HI/LO parity.

| Packed corpus | Canonical words | Cases per native level |
| --- | ---: | ---: |
| Executable arithmetic/logic | 264 | 528648 |
| Word multiply/MAC | 60 | 76860 |
| Halfword multiply/MAC | 60 | 76860 |
| Bank transfers/layouts | 30 | 15390 |
| Packed division | 15 | 7695 |
| Total | 429 | 705453 |

Regenerated all 429 packed IR modules (indices 446 through 874) in
one combined fixture, using the original production emitter and
previously qualified production objects. Every emitted file matched
its previously retained local isolated IR byte-for-byte. Reused the
previous Clang17 O0/O3 objects, then compiled a combined callback-only
and two native harnesses with GCC14.2 C++23 -O2 -Wall -Wextra
-Wpedantic -Werror. All three passed every packed corpus and exact
count; 1410906 native instruction comparisons across both levels.
The 60 historical word/halfword hardware-vector native comparisons
from ER4.3b.1/b.2 are separate earlier evidence, not repeated here.
The standalone review uses the same packed headers and shared helper
bodies, not a new integrated CMake build. Earlier 446 non-packed
IR files were not available for a new byte comparison; their earlier
hosted execution evidence remains separate. Production transitive
header identities not independently reverified here. Native null
runtime excludes cycle/timing and multi-instruction hazard qualification.

The source-inspected broader mmi-lanes.json inventory has 61 names:
22 covered executable arithmetic/logic and 39 outside ER4.3's
executable model scope. Explicitly unqualified by this consumer batch:
pabsh, pabsw, padsbh, pceqb, pceqh, pceqw, pcgtb, pcgth, pcgtw,
pcpyh, pcpyld, pcpyud, pexch, pexcw, pexeh, pexew, pextlb, pextlh,
pextlw, pextub, pextuh, pextuw, pinteh, pinth, pmaxh, pmaxw, pminh,
pminw, ppacb, ppach, ppacw, prevh, prot3w, psllh, psllw, psrah,
psraw, psrlh, psrlw. This residual list is not an inventory of
production defects; existing production tests are independent
evidence. No claim of whole-MMI execution coverage.

Local ER4.3 scope review complete; hosted acceptance remains tied
to implementation 56f90107 (REFERENCE 48165559650, R5900 baseline
48165559660, integration 48165559625), not this documentation-only
checkpoint. At inspection Linux REFERENCE had actually passed
8 foundation and all 3 execution CTests, reproducing exact new
bank and division counts; Windows and baseline still outstanding.
Do not advance acceptance until the actual gates pass. No production
or dependency changes.

Next ER4.4a: audit and compare defined COP0 transfer/register effects
using the pinned cop0_transfer.hpp and cop0_register_effects.hpp;
inspect exact production COP0 paths and separately classify unsupported
effects before adding tests. Subsequent ER4.4 batches cover TLB field
operations and defined exception transitions; keep register-field
projections, source observations, actual production state transitions
and unresolved timing/exception policies distinct.

## ER4.4a.1 — Ordinary COP0 transfers and selected register writes

ER4.3 implementation 56f90107 accepted: all 17 workflow conclusions
successful; actual REFERENCE 48165559650 Linux 147829529417 and Windows
147829529310 each executed 8 foundation + 3 execution CTests, bank
15390 and division 7695 cases per run with exact division lane counts.
R5900 baseline 48165559660 actual build and three fast shards passed;
optional game matrix skipped. Integration 48165559625 passed.

Cover 42 canonical MFC0/MTC0 encodings (Random, Context, Wired, Count,
Compare, Cause, Config; rt=0/3/31). Compare the actual reference
classify_cop0_transfer and project_cop0_transfer_value APIs, production
decoder, runtime ee_cop0_write, bounded RAM callback and emitted native
IR. Explicit usable=true, inactive-counter, null-runtime local data
projection only; no privilege, timing, SYNC.P update latency or debug/
performance-bank execution claim. Read values are supplied register
storage, not dynamic architectural read timing. Restrict Wired writes
to 0..47 and Config K0 to 0/2/3/7. Other randomized backing fields
exercise a storage projection, not arbitrary reserved-bit legality.

Local strict GCC14.2 C++23 isolated emitter/harness; actual Clang17
O0/O3 compiled 42 unmodified emitted modules per level. Each run
(callback-only and both native levels) passed 3360 disposition cases
(42 words x 80 samples). 1680 read projections, 1680 write requests:
1200 selected-write projections match production, 240 Context and
240 Config writes differ. Both differences are explicitly recorded,
not counted as reference parity: production ee_cop0_write assigns the
requested raw value, whereas the reference preserves Context BadVPN2
and normalizes low bits, or preserves Config hardware fields and
applies its writable mask. Tests characterize the existing raw
assignment and enforce exact observed counts for this pin. A future
production correction must update the disposition and tests together;
no register-effect behaviour changed here. These synthetic observations
are not a hardware qualification or a claim all backing states are legal.

RAM callback supported 1440 cases (Wired, Compare, Cause), each
retiring once; 1920 refused (Random, Context, Count, Config), preserving
state and retiring nothing. Full GPR/HI/LO/SA/COP0 arrays, PC, exit,
code word, and zero TLB writes checked as applicable. Native O0/O3
match the explicit disposition of all cases, including raw assignments;
not all 6720 native cases agree with the reference. No fresh hardware
observations. Exact local pinned cop0_transfer.hpp and
cop0_register_effects.hpp blobs verified (6dccb4b5968f97a7e06380af78818f9165449823,
e962625af53e3653a93547b7d851cfedb8c0012a); exact ee_exceptions.cpp,
ee_ram_interpreter.cpp and module_builder_instruction.cpp source blobs
reverified at production pin. Other objects reused, transitive headers
not independently reverified. Final exact-count assertions rebuilt and
rerun. Integrated inventory 917 modules; prior emission order retained,
full CMake regression and earlier IR regeneration outstanding.

Next ER4.4a.2 Count/Compare clock advance, then specialized transfer
scope and TLB/exception projections. Context/Config register-effect
corrections require explicit disposition and production change review;
keep these known discrepancies visible.


## ER4.4a.2 — Count/Compare clock advance and IP7 acknowledgement

Compare the real production ee_cop0_clock_sync and ee_cop0_clock_write
with the pinned project_cop0_count_advance API. Install the scheduler's
explicit validated-source interface solely to publish synthetic clock
timestamps; this is not a claim that the production instruction timing
producer is validated. Test eight starting Count values, eight modular
Compare distances, ten elapsed intervals (zero through two full wraps),
and both initial IP7 states: 1280 sequences. Each sequence checks initial
synchronization, same-timestamp idempotence, Compare write clearing IP7,
one additional cycle reaching Compare, and Count write preserving IP7.
Check the selected and unrelated COP0/GPR/HI/LO/SA state, PC/exit and
scheduler-backed clock storage and cursors. Unavailable clock and
monotonic timestamp rejection controls also pass.

Compare the legacy ee_timer_tick API separately for the 896 sequences
with representable 32-bit elapsed counts. 888 match; eight differences
occur precisely when initial Count == Compare, IP7 clear, elapsed
UINT32_MAX. The legacy shortcut raises IP7 one cycle early, unlike
the scheduler-backed implementation and the reference full-wrap rule.
Retain explicit discrepancy disposition for the exact production pin;
this is not a hardware measurement or a qualification of interrupt
delivery, instruction/clock coincidence, or compatibility-budget timing.
No call sites to ee_timer_tick were found in the local pinned production
src tree other than its definition; no whole-repository dead-code claim.

Local GCC14.2 C++23 strict isolated harness linked real production
ee_exceptions and newly compiled ee_cycle_scheduler translation unit,
with previous production objects and retained 42 COP0 native objects.
All callback-only, native O0 and O3 harness runs passed the exact
1280/888/8 clock disposition counts, both guards and previous 3360
COP0 transfer cases. Clock checks are runtime API tests repeated in
the three harness configurations, not new native clock instructions
or independent input sets. Verified local hashes of ee_exceptions.cpp
4de513e3abfaf765987b266608f043dc6042980f, ee_cycle_scheduler.cpp
dbaa337aa6aa28fd7616aa0bc111e89cdec0592e, ee_runtime.h
2aeabb8837a4f5d232a6b38a4389c0ba6e2170d7, ee_cycle_scheduler.h
c019f48316c2b280f0916af6037084e441b522a8 at the R5900 pin; local
cop0_register_effects.hpp e962625af53e3653a93547b7d851cfedb8c0012a
matches the reference pin. Other transitive headers not independently
reverified. Existing 917 native modules and build manifest unchanged;
full integrated CMake candidate regression remains pending. No
production or dependency edits. Next ER4.4a.3 specialized COP0
debug/performance transfer classification and supported runtime effects.
Context/Config and legacy timer differences remain explicitly open.

## ER4.4a.3 — Specialized COP0 transfer scope

ER4.4a.1 Windows REFERENCE failed C4459 (local edges shadows scalar
corpus global). Corrective 5720e4d6 renames it cop0_edges, no assertion
or warning-policy changes. Linux actual 8+3 tests, baseline build and
three fast shards, and integration passed at e08fdccf. Correction
published independently; new hosted qualification pending.

Use the pinned classify_cop0_transfer and project_cop0_transfer_value
APIs for all seven recognized debug selector values and three
performance selector values, both directions and rt=0/3/31: 60
canonical words and eight data patterns each. The production decoder
admits only debug selector zero (six words) and the three performance
selectors (18 words). The six other debug selectors (36 words) are
explicitly UNSUPPORTED; do not emit them or claim debug execution.
The initial local emission attempt stopped at the first such word;
restrict emission to the admitted set while retaining refusal checks.

24 new unmodified native modules compiled at Clang17 O0/O3; strict
GCC14.2 C++23 isolated callback-only and native harnesses each passed
480 classified cases: 48 debug selector-zero storage cases, 288
unsupported debug cases, 144 inactive performance transfer cases.
All 480 RAM callback refusals preserve checked state and retire zero.
The two native harnesses execute the 192 admitted cases per level;
unsupported native entries are absent. Performance transfers also
execute the actual ee_cop0_perf_transfer helper in each configuration.
Check both runtime performance counters, control mask (CTE clear),
GPR low sign extension and high preservation, unrelated COP0 storage,
HI/LO, SA and dispatch. Debug selector zero uses ordinary COP0[24]
backing; this is not an independent debug-bank or breakpoint model.
48 active-counter write projections classify value undefined; no
active counter execution or event timing qualification. No privileged
exception or invalid-special-selector execution claims. Initial
isolated harness missing decoder include corrected; final strict
builds passed. Integrated inventory 941 modules, unchanged prior
order; full integrated candidate build and transitive production
header verification remain pending. No production or pin changes.
Next ER4.4b TLB field projection and supported operations.


## ER4.4b.1 — Ordinary TLBWI/TLBR field projections

The exact pinned cop0_tlb_fields.hpp blob
afa382a9a1aeb9d4776e36faf81add79c4fe20df and production ee_tlb.h
7fd4262f9bad3d443b451eb7017097086e4ce38b match local files.
The bounded RAM callback implements TLBWI/TLBR using raw entry storage.
Compare actual writes and readbacks against specified_tlb_write_fields
and specified_tlb_read_fields for seven page masks, three valid cache
modes, four Global-bit combinations, both ignored-VPN patterns and
slots 0/23/47. 504 paired operations (1008 retired instructions).
Assert full raw storage and callback register state, exact retirement,
PC, unchanged opcode, one write for TLBWI and zero for TLBR.
144 canonical projections agree; 216 have VPN differences, 252 have
Global differences, and 108 overlap (360 distinct differing cases).
Production retains ignored VPN bits and unequal Global bits rather
than normalizing the ordinary architectural register image. These
are explicit discrepancy counts, not parity claims or new hardware
measurements. Five refusal controls (unwritten TLBR, out-of-range
TLBR/TLBWI, unsupported TLBWR, unsupported PageMask) pass, preserving
checked CPU state and retained entry. No reserved-field or scratchpad
legality claim.

All four canonical TLB opcodes decode UNSUPPORTED in production.
An initial isolated native emitter attempt correctly rejected the first
TLBR; do not bypass decoder admission. The static lifter contains
source-inspected no-op placeholders, not supported native execution.
The new native harness checks absence of all four entries. No new
native modules (941 candidate inventory). The strict local GCC C++23
isolated callback-only and retained O0/O3 harnesses compiled with
-Wshadow additionally enabled and each passed exact counts; the
native entry lookup uses the previous specialized corpus table locally,
not the full integrated generated table. Hosted integrated regression
required. Production objects reused; other transitive header identities
not independently reverified. No production or dependency changes.
Next ER4.4b.2 complete-snapshot TLBP hit/miss/multiple disposition.


## ER4.4b.2 — Complete ordinary TLB probe snapshots

Use the actual pinned specified_tlb_probe API over complete ordered
48-slot ordinary snapshots. Sweep all seven page masks, all 48 target
slots, four Global-bit combinations, both matching/nonmatching ASIDs,
both zero and set V/D flags, and three query scenarios (target VPN,
different VPN, second matching candidate): 16128 cases. Populate the
actual production table through its public write API, project canonical
reference fields separately. Each case compares the actual table probe
and one retired TLBP RAM callback, complete raw table preservation,
unrelated checked CPU state, PC, exit, opcode and zero TLB writes.
3360 unique hits match all known Index bits; 9408 misses match the
reference known mask 0xffffffc0 (production writes 0x80000000).
3360 multiple matches are deliberately separate policy observations:
reference Index has no known bits; production probe and RAM callback
choose the first matching slot, while the detailed lookup API reports
MULTIPLE_MATCHES. This is neither reference parity nor a demonstrated
architectural mismatch. No guest address translation or hardware
exception delivery exercised.

Four reference-only unspecified controls (47 slots, reserved query
bits, invalid mask, scratchpad entry) and production null-output guard
pass. Actual strict local GCC C++23 isolated callback-only and retained
O0/O3 harness configurations each pass exact 3360/9408/3360 counts and
all controls, with -Wall -Wextra -Wpedantic -Werror -Wshadow. These are
runtime tests repeated in three configurations, not native TLB
instruction executions or independent input sets. Strengthened initial
canonical image preservation check to all raw fields of all 48 slots;
final exact header rebuilt and rerun at all three levels. Local pinned
cop0_tlb_fields.hpp afa382a9a1aeb9d4776e36faf81add79c4fe20df,
ee_tlb.h 7fd4262f9bad3d443b451eb7017097086e4ce38b and
ee_ram_interpreter.cpp ca1296dcd326543a5fc171375fced32f5d14560b
match exact pin blobs; reused production objects, other transitive
headers not independently reverified. No new modules (941), no
production edits or pin changes. Full integrated candidate regression
pending. Next ER4.4b.3 ordinary mapped lookup and fault classification,
then separately scoped exception transitions.


## ER4.4b.3 — Ordinary mapped lookup and fault classification

ER4.4a.2/a.3/b.1 implementation 1708de46 accepted: all 17 workflow
conclusions passed; actual Linux and Windows REFERENCE 48170930536
each executed 8 foundation and 3 execution CTests with exact clock,
special transfer and TLB field counts, including all four native entry
absence controls. R5900 baseline 48170929832 actual build and all
three fast shards, integration 48170929692 actual build and smoke
passed; optional game matrix skipped.

Compare production c_ee_tlb::lookup and legacy translate against
the pinned specified_ordinary_tlb_lookup API. Use a single ordinary
entry, all seven masks, all three defined cache modes, independent
V/D flags on both halves, four raw Global combinations, two ASIDs,
even/odd selection, three offsets per page, and load/store. Exact
32256 cases: 7560 translated, 12096 refill, 10080 invalid, 2520
modified. Detailed lookup agrees in every defined case, including
physical address and cache mode on success, slot, page size and
half on match. Legacy translate agrees on success and ordinary
refusal, and leaves the output untouched on failure.

Separately, 28 overlap cases across the seven masks and two halves
and access directions: reference and detailed lookup report multiple,
legacy translate returns the first slot's physical projection.
Twenty reserved cache mode cases: reference leaves the outcome
unspecified, detailed lookup reports RESERVED_CACHE_MODE, legacy
translate returns a physical address without checking cache mode.
These are explicit policy observations, not defined hardware results.
Two empty-table/null-output controls pass. No guest access, address
routing, scratchpad, exception delivery or cache emulation claim.

Actual GCC14.2 strict C++23 isolated callback-only and retained O0/O3
configurations each passed the exact counts, including -Wshadow.
These are repeated direct table API tests, not native TLB execution.
Local ee_tlb.h 7fd4262f9bad3d443b451eb7017097086e4ce38b,
primary_constraints.hpp 333fba719a788980f712a66f2d0e2e324a164669,
and cop0_tlb_fields.hpp afa382a9a1aeb9d4776e36faf81add79c4fe20df
match exact pins. No production changes, no new native modules (941).
Integrated regression pending; production transitive header identities
not independently reverified. Next ER4.4c defined exception entry,
restart state and ERET, with recognized events distinct from detection,
delivery and timing.


## ER4.4c.1 — Level-1 exception entry and ERET

Compare actual ee_raise_exception against pinned specified_level1_entry
for caller-supplied recognized events, not detection or arbitration.
Exercise all 14 Level-1 codes, refill and invalid matching TLB vectors,
four coprocessor numbers, BEV, EXL nesting, delay slot, prior BD, and
two instruction PCs. IRQ inputs have IE/EIE and defined pending bits
enabled, with EXL clear. ERL clear; prior CE zero. Check complete
COP0 array and GPR/HI/LO/SA preservation, vector, EPC/BD, Status,
ErrorEPC, BadVAddr production effects, exit and host trap PC.
592 entry cases: 464 reference matches, 32 invalid-TLB vector
differences (non-nested helper always chooses refill for TLBL/TLBS),
96 Cause.CE differences (CpU helper has no coprocessor-number input,
CE zero instead of 1/2/3). Explicit disposition checks, not blanket
reference parity; no production correction in this batch.

Actual ee_exception_return and native ERET compare against
specified_eret for both BEV values, all four EXL/ERL combinations,
four EPC addresses with distinct ErrorEPC values. All 32 helper and
32 native cases per level pass, including ERL priority preserving EXL.
All 32 RAM callback refusals preserve checked CPU state and retire
nothing. A null runtime deliberately excludes clock and pipeline
effects. Reference assumes executable ERET outside delay slots;
no privilege/admission or detection claim for the sampled states.

Actual production decoder/CFG/lifter emitted one canonical ERET
module (index 941), unchanged Clang17 O0/O3 compiled objects.
GCC strict C++23 isolated harness (-Wall -Wextra -Wpedantic -Werror
-Wshadow) built and ran callback-only and both native levels, exact
464/32/96/32/32 counts per configuration. Entry helper tests repeat
in the three configurations, not native exception-detection cases.
Local ee_exceptions.cpp 4de513e3abfaf765987b266608f043dc6042980f
and primary_constraints.hpp 333fba719a788980f712a66f2d0e2e324a164669
match exact pinned blobs. Production objects reused; full transitive
header identities not independently reverified. Integrated inventory
942 modules, prior emission order retained, integrated candidate
regression pending. No new hardware, delivery/timing, or Level-2
qualification. No production or dependency edits.
Next ER4.4c.2 interrupt eligibility and recognized address fault
register projections, then Level-2 scoped transitions.


## ER4.4c.2 — Interrupt eligibility and strict memory-fault transitions

Compare actual ee_interrupts_enabled with specified_pending_irq over
all sixteen IE/EIE/EXL/ERL combinations, all 256 interrupt masks and
all 256 pending patterns: 1048576 cases. The raw ee_pending_interrupts
API deliberately reports the hardware-line intersection independently
of eligibility. Separately exercise ee_check_interrupts for all
hardware-line mask/pending combinations, both BEV and delay states,
and sixteen control combinations: 148 eligible entries and 3948
ineligible refusals. Check full selected architectural register
storage, PC, exit, trap PC and state preservation on refusal. Null
CPU controls pass. Supplied pending bits, not real device signalling.

Compare ee_plan_memory_fault with specified_address_fault for seven
defined fault/direction pairs, eight addresses, four prior Context
values, four ASIDs and four BEV/EXL states: 3584 exact projections.
A modification fault on a load refuses. Context/EntryHi undefined
for address errors, so no architectural preservation claim there.
Exercise the existing strict ee_commit_memory_fault_at_boundary
using actual ordinary table entries or misaligned word requests:
112 commits, both page halves, BEV/EXL and delay states, seven
fault/direction pairs. All reference-defined entry and fault fields
agree. Undefined address-error TLB fields retain production storage.
112 corresponding unsafe-boundary refusals preserve state and the
caller-owned delay flag. The strict path correctly distinguishes
invalid matched entries from refills, unlike the legacy code-only
ee_raise_exception path characterized in ER4.4c.1. No changes to
production. These tests supply the architectural-restoration evidence;
they do not prove caller rollback, actual pipeline detection, clock
accounting, arbitrary privilege routing or hardware delivery.

Actual GCC strict C++23 -O2 -Wall -Wextra -Wpedantic -Werror -Wshadow
compiled the isolated harness linked real production objects. Callback-only
and retained ERET native O0/O3 configurations each ran exact
1048576/148/3948/3584/112/112 counts and previous ER4.4c.1
regression. No new native IR (942 candidate modules); repeated runtime
tests, not independent native fault instruction executions.
Local exact pinned ee_memory_fault_commit.h
9b2a44b3568097477190cddc8575ba507bbe82c6, ee_memory_fault.h
f6efdfdb0352b9a73bab675c40a4c0c94b0c34b4, ee_interrupt_fast.h
86f89aac7f2434270336105d15aa02bc94e5e4bc, ee_address_route.h
edd40b26c15495b7ca247581596cd93a29f20da3, ee_exceptions.cpp
4de513e3abfaf765987b266608f043dc6042980f and pinned reference
primary_constraints.hpp 333fba719a788980f712a66f2d0e2e324a164669
match recorded blobs. Other transitive header identities not
independently reverified. Integrated candidate regression pending.
Next ER4.4c.3 Level-2 scoped transitions and reset projections.


## ER4.4c.3 — Level-2 counter entry and reset projection review

Compare the actual ee_perf_project_exception_entry helper with the
pinned specified_level2_entry for counter events. Sweep BEV/DEV/EXL,
four prior Cause patterns, four cancelled PCs and both delay states:
256 exact projections. Check Status, Cause.BD2/EXC2 and other
retained bits, ErrorEPC and vector; reference preserves Level-1 EPC.
Separately compare overflow recognition across CTE, ERL, all four PCR
overflow masks and supplied reset/NMI pending flags: 64 cases.
Reference pending predicate is compared without competing events;
reset/NMI priority decisions are explicit production policy checks.
512 NMI/debug reference-only projections and 768 reference-only
ERL refusal controls are not production NMI/debug qualification.

Exercise real ee_cop0_perf_preflight_crossing and commit_crossing with
a synthetic one-cycle event prefix, caller-owned restored boundary
and explicit scheduler capability authorization. Both counters select
processor cycles, crossing PCR0, PCR1 or both; sweep BEV/DEV/EXL,
delay state and two cancelled PCs: 96 commits. Compare reference
entry state, both PCR increments, Level-1 EPC and trap diagnostics,
all checked COP0/GPR/HI/LO/SA, PC and exit. Each case additionally
checks six refusals (unavailable source, stale snapshot, unavailable
restoration, pending NMI, pending reset, inconsistent live PC):
576 refusal controls with checked CPU and PCR/control preservation.
No installed production timing producer, cancellation, rollback,
event detection or hardware exception delivery claim.

Local GCC14.2 strict C++23 -O2 -Wall -Wextra -Wpedantic -Werror
-Wshadow linked real production objects; callback-only and retained
ERET native O0/O3 configurations each executed all exact counts and
previous Level-1/strict-fault regression. No new native IR, 942 modules
unchanged. Separate local reset-prefix check using actual
ee_make_strict_reset_prefix_state matches the pinned specified_reset
PC, masked Status/Cause/Config and Random/Wired. PCCR and BPC are not
qualified. The initial combined harness failed the additional local
-Wshadow diagnostic on the existing ee_strict_reset.h nested half
variable (lines 1816/1934); isolated reset comparison compiled and
ran with normal -Wall -Wextra -Wpedantic -Werror, without extra
-Wshadow. No warning-policy or production edits. Do not add this
header to the integrated candidate until its compiler compatibility
is addressed. Reset observation is local only, not a committed CI
test or live reset qualification.

Local exact production ee_perf_events.h
46402e82115c8664963a62f4e3f713702c08047e, ee_strict_reset.h
6d8fb28f38fc2ae3a023c9e17d556a2d1e2cba54, ee_exceptions.cpp
4de513e3abfaf765987b266608f043dc6042980f, ee_cycle_scheduler.h
c019f48316c2b280f0916af6037084e441b522a8 and reference
primary_constraints.hpp 333fba719a788980f712a66f2d0e2e324a164669
matched pinned identities. Other transitive headers not independently
reverified. Integrated candidate qualification pending. No production
changes or pin movement. Next ER4.4 scope review, including remaining
Random progression, scratchpad/routing, reset and event-delivery gaps,
then ER4.5 COP1. Do not mark deferred behavior as qualified.


## ER4.4d — COP0 coverage review and EI/DI

ER4.4c.1/c.2 accepted at 46f72120: all 17 workflows succeeded;
actual REFERENCE 48174453017 Linux 147860738203 and Windows
147860738314 each executed eight foundation and three execution
CTests with exact prior exception/IRQ/strict fault counts. Actual
baseline 48174452989 build and three fast shards passed, optional
matrix skipped. Integration 48174452838 build both and three smoke
tests passed, exact pins confirmed. Level-2 implementation 3e90b21b
published; its new hosted acceptance remains pending.

Local coverage review against exact 3e90b21b: all twelve COP0 corpus
and test headers match their Git blob identities. All seven pinned
reference source identities match: cop0_transfer.hpp,
cop0_register_effects.hpp, cop0_tlb_fields.hpp, cop0_breakpoint.hpp,
primary_constraints.hpp, cop0-exceptions.json and
cop0-performance-events.json. All 14 Level-1 inventory codes are
exercised, within the earlier constrained entry corpus. A standalone
strict C++23 audit generated from the 64 counter/selector/event
inventory records compared the production ee_perf_event_for_selector
API; 64/64 identities match. This inventory was source-derived from
an earlier production audit, not independent evidence of event
semantics. Actual event production remains outside this comparison.

Combined local production emitter regenerated all 67 COP0/ERET
modules (875..941), byte-identical to retained isolated IR. A strict
GCC14.2 C++23 -O2 -Wall -Wextra -Wpedantic -Werror -Wshadow harness
linked previously built production objects and retained native
Clang17 objects, executing all nine COP0 groups in one process
(callback-only, O0 and O3 each passed). All exact prior counts
reproduced, including four TLB native entry absence checks. This
combined local table covers the COP0 segment, not a fresh full
integrated 942-module build; other transitive headers not independently
reverified.

Add the remaining bounded canonical EI/DI selectors at indices
942/943. Actual decoder/CFG/lifter emits both unchanged modules,
Clang17 O0/O3 compiled them. Strict isolated GCC C++23 callback-only
and native O0/O3 harnesses each passed 192 disposition cases:
184 reference projections agree, eight privilege-dependent EIE
differences; all 192 actual RAM callback refusals preserve checked
state. Sweep kernel/supervisor/user KSU, EXL/ERL, EDI, EIE and BEV,
both EI and DI. Production native lowering unconditionally sets or
clears EIE; pinned specified_ei_di preserves EIE in ordinary user
and supervisor mode when EDI is clear. Explicit expected difference,
not a production correction or hardware qualification. In callback-only
the counts describe projection versus source-inspected policy; native
checks actually execute it. New native inventory 944. Full integrated
regression pending.

### Disposition ledger at ER4.4 boundary

| Defined comparison gap | Observed cases per relevant run | Disposition |
| --- | ---: | --- |
| Context selected write | 240 | Raw assignment vs field preservation |
| Config selected write | 240 | Raw assignment vs field mask |
| Legacy timer early IP7 | 8 | Scheduler-backed path agrees |
| TLB readback ignored VPN bits | 216 | Raw readback vs canonical projection |
| TLB readback unequal Global bits | 252 | Raw readback vs shared Global projection; 108 overlap VPN |
| Legacy invalid TLB vector | 32 | Strict memory-fault path agrees |
| Legacy CpU Cause.CE | 96 | No coprocessor-number input; initial CE zero corpus |
| Native EI/DI privilege gating | 8 | Unconditional EIE update |

Keep these as unresolved scoped discrepancies. Separate multiple-match
TLBP/legacy translate first-slot and reserved-cache legacy translation
policies do not establish a reference-defined hardware result. No
production behavior changed and no discrepancy was counted as parity.

Remaining scope: other ordinary COP0 register access effects and
legality, BC0 branch/DMAC condition, specialized debug register
storage/matching and disputed BED polarity, active performance
counter writes and event generation beyond supplied synthetic cycle
prefix, Random decrement and TLBWR, scratchpad and full address
routing, TLB successor/placement constraints, native TLB refusal,
actual privilege and exception recognition/delivery, NMI/debug
production entry and live reset/PCCR/BPC. Reset CPU prefix observation
remains local-only due to existing shadowing diagnostic. No claim
that every reference API or COP0 instruction is executed or that
hardware timing is qualified. No production or dependency changes.

ER4.4 scoped evidence review complete locally; hosted acceptance
of 3e90b21b and this subsequent candidate required separately.
Proceed with ER4.5a COP1 transfer/control/raw-word candidate
comparisons (cop1_execution.hpp, fpu_candidate.hpp); classify
executable model scope and actual callback/native support first.
Numerical candidate is not a bit-accurate hardware FPU; retain
rounding/ACC/flag discrepancies and historical evidence separately.


## ER4.5a.1 — COP1 raw register and control transfers

ER4.4c.3 accepted at 3e90b21b: all 17 workflow conclusions success;
actual REFERENCE 48176320180 Linux 147867330485 and Windows
147867330348 each ran eight foundation and three execution tests
and reproduced all Level-2 disposition counts. Baseline 48176319997
actual build and three fast shards passed, optional matrix skipped.
Integration 48176319953 actual build both and three smoke CTests
passed; exact CPU/reference pins confirmed. ER4.4d c3963e48 published,
its hosted acceptance pending.

Exercise actual decoder admission and pinned retire_cop1_candidate
for MFC1/MTC1 at FPR 0/3/31 and CFC1/CTC1 at every control selector,
all with GPR 0/3/31. Total 210 words, 16 directed raw values each
(3360 cases). Canonical 27 words/432 cases agree with reference,
using explicit revision 0x30 and usable context. CFC1 selectors
1..30 are production read aliases (90 words/1440 cases); CTC1
selector zero is read-only no-op (3 words/48 cases). Reference
rejects these noncanonical forms, so count as production policy,
not reference parity or newly measured hardware evidence. Other
CTC1 selectors (90 words/1440 cases) are unsupported and must have
no native entry. All 3360 actual RAM callback refusals preserve
checked state with no retirement. Four reserved-bit decode/reference
controls, four reference unusable controls and two missing-GPR
controls pass; no production privilege/detection claim.

Actual production decoder/CFG/lifter emitted 120 admitted words
at indices 944..1063; unchanged IR compiled by Clang17 at O0/O3.
Strict GCC C++23 -O2 -Wall -Wextra -Wpedantic -Werror -Wshadow
compiled and ran isolated callback-only and both native harnesses,
reproducing exact counts. Native levels each executed 1920 admitted
cases. Check all GPR limbs, FPR backing slots, COP0/HI/LO/SA,
FCSR, ACC and overflow latch, PC/exit and callback boundaries.
MTC1 zero-extends the 32-bit FPR into production's 64-bit slot;
upper backing bits are implementation policy, not architectural
FPR width. CFC1 masks FCR31 and forces fixed bits; CTC1 canonical
writes compare the same projection. No numerical arithmetic, memory,
branch, pipeline, exception delivery or hardware claim. Prior
production objects reused; full integrated inventory 1064 modules,
earlier emission order retained, full integrated CMake regression
and independent transitive-header verification pending. No production
changes or dependency movement. Next ER4.5a.2 raw unary/min/max
operations and comparison condition/flag effects, then conversions
and arithmetic/ACC candidate differences.

## ER4.5a.2 — Raw unary, MIN/MAX and comparison execution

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


## ER4.5a.3 — Conversion execution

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


## ER4.5b.1 — ADD/SUB numerical candidate comparisons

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


## ER4.5b.2 — Asymmetric MUL.S candidate comparisons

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


## ER4.5c.1 — DIV.S quotient candidate comparisons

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


## ER4.5c.2 — SQRT.S root candidate comparisons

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


## ER4.5c.3 — RSQRT.S staged root/quotient comparisons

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


## ER4.5d.1 — ACC primitive destination and latch comparisons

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


## ER4.5d.2 — FPR-destination MAC comparisons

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


## ER4.5d.3 — ACC-destination MAC comparisons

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


## ER4.5d.4 — Chained ACC and cached-state comparisons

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


## ER4.5e.1 — FCSR mixed-operation chains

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


## ER4.5e.2 — COP1 conditional control flow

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

### ER4.5e.2 corrective compilation candidate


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

## ER4.5e.3a — Historical evidence inventory and root ledger overlap

Pinned reference `0a19662eda9a8c9a55a13492f6d331290ee9f537`:
`data/validation/ps2autotests-index.json` identifies nine EE FPU
transcripts (arithmetic, branch, branchdelay, compare, convert, fcr,
muldiv, sqrt, transfer) at unknownbrackets/ps2autotests
`97469ffbed8631277b94e28d01dabd702aa97ef3`.
The reference's `tools/verify_historical.py` selects 492 COP1 values:
21 CVT.W.S, 21 CVT.S.W, 92 comparison, 141 arithmetic, 57 MUL/MULA/DIV,
128 MAC and 32 SQRT/RSQRT. Prior reference offline result 491/492
for this COP1 subset (1272/1273 across all selected domains); exact
RSQRT 3f800000 / sqrt(41c80000): mathematical 3e4ccccc versus
recorded 3e4ccccd. The four other indexed COP1 transcripts are not
in that selected offline numerical subset. These are historical
reported results, not a newly authenticated physical run.

Reference R5 records 77 PS2Float peer-source rows (66 mathematical,
76 source-observed matches), not independent console evidence.
The reported VU multiplier pairs are VU evidence, not an EE COP1
measurement. Existing production ledgers are implementation-specific
observations; mathematical and PCSX2-derived state/rounding policies
are separate candidates. No combined accuracy percentage.

Inspected exact indexed sqrt.expected blob
f049b85750ccdb2cc274eea33017c72ffd0ecd9c and source blob
086c1eac7ff98a1b0bf64fcc18429ef071509097 via GitHub at the pinned
revision. Of 10 raw SQRT and 22 raw RSQRT rows selected by the
historical checker, 9 each have exact operand intersections with
the already accepted production/native test corpora; both existing
result ledgers agree with all 18 recorded words. The new harness
asserts unique exact ledger matches after the existing root execution
checks, adds zero native modules, and does not infer flag agreement.
Fourteen raw rows remain uncovered (1 SQRT and 13 RSQRT), including
the known one-ULP discriminator; named-constant rows are outside
this first selected raw subset. Next add exact uncovered root
vectors via existing emitted instructions, then other historical
families and scope controls. Mechanical source comparison only;
new C++ harness not yet compiled/executed. No production or pin
changes, no external implementation or transcript file vendored.

## ER4.5e.3b — Remaining raw historical root vectors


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

## ER4.5f — Accepted COP1 discrepancy and production preservation ledger

**Evidence boundary.** Accepted executable tree `c70122db93cac8751f85ca8e5d3f2cf19e927784`,
HEAD `2eb7a357dac79583fc3e68012a1da85c058443fb`; reference
`0a19662eda9a8c9a55a13492f6d331290ee9f537`, R5900
`753c30508096dfe64552fef0816338d9b0e0cfe8`, R3000A
`b9133c7cd7ab4685ccc1c3c8e6f9cf011b708a4c`.
[REFERENCE 48305151323](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48305151323):
[Linux 148307549059](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48305151323/job/148307549059)
and [Windows 148307549139](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48305151323/job/148307549139)
each passed eight foundation and three execution CTests; all 19 O0
COP1 metric lines agree between platforms. O3 produced the same
executed case counts. All 17 workflow conclusions successful;
[R5900 48305151492](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48305151492)
actual build and three fast shards passed, optional game matrix skipped;
[integration 48305151306](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48305151306)
passed. No acceptance transferred to a changed executable tree.

### Numerical differences: keep exact separate expectations

Counts are deliberately directed ledger rows and hosted per-optimization
execution cases, not random sampling or hardware accuracy percentages.
Counts for ACC operations reuse the primitive or MAC ledgers; do not
count them as independent physical evidence.

| Area | Directed result/cause ledger | Actual cases per native level | Disposition and optimisation constraint |
| --- | --- | --- | --- |
| ADD/SUB | 92 rows: 69 agree, 21 alignment, 2 cancellation-underflow | 1888: 1428 agree, 420 alignment, 40 underflow | Preserve one retained alignment guard bit, truncation, exponent-zero flush on inputs, normalized fraction on cancellation underflow, and O/U cause/sticky. No host float substitution or reassociation based on mathematical parity. |
| MUL | 53 ordered rows: 47 agree, 6 one-ULP differences; 12 ordered observations of asymmetry | 1088: 968 agree, 120 differ; overflow 104, underflow 104 (subsets) | Preserve operand order and asymmetric Booth correction; no commutative operand exchange even when signs/cause agree. |
| DIV | 45 rows: 34 agree, 11 quotient differences | 928: 708 agree, 220 differ; D 120, I 128 (subsets) | Preserve signed-digit quotient, signed maximum zero-divisor result and separate I/D cause/sticky. No approximate reciprocal substitution. |
| SQRT | 87 words: 68 agree, 16 precision, 3 invalid-policy | 2088: canonical 1360/320/60, ignored-FS alias 272/64/12 | Preserve signed-digit root, FT source and raw negative exponent-zero I cause; positive-zero result for -0. Reference EE-028 manual/historical result conflict retained. |
| RSQRT | 69 pairs: 37 agree, 12 precision, 20 flags, 0 combined | 1432: 776/240/416/0; production causes none/D/I/I+D 748/100/504/80 | Preserve staged root/quotient, numerator sign on zero divisor and separate raw negative FT / zero numerator causes. Reference D-only zero-divisor policy differs; physical flag oracle unresolved. |
| ACC primitives | Reuse ADD/SUB/MUL ledgers | 14832, including 96 finite-maximum results with clear latch | Preserve independent latch replacement, ignored-FD alias scope and FPR storage. Raw maximum alone cannot reconstruct latch. |
| FPR MAC | 80 directed rows, staged product and sum | 1704: 1392 agree, 312 precision; 128 product-underflow sticky-only (subset) | Non-fused, product overflow takes priority over prior ACC latch; preserve product underflow sticky and prior ACC/latch on FD destination. |
| ACC MAC | Same 80 staged rows with ACC destination | 1488: 1224 agree, 264 precision (canonical and alias); 320 alias rejection controls | Preserve new latch from final overflow, all FPR backing slots, exact source order and destination distinctions. |

The one historical mathematical result discrepancy has an exact
witness: RSQRT.S FS=0x3f800000, FT=0x41c80000 produces
0x3e4ccccd in the recorded transcript and native O0/O3; mathematical
reference returns 0x3e4ccccc. Reference EE-029 remains open as a model
difference, not a production correction request. Other directed
precision or flag discrepancies do not acquire historical or physical
authority from this one witness. No blanket tolerance or wildcard.

### Representation, control and execution scope

| Area | Actual accepted scope | Disposition |
| --- | --- | --- |
| Transfers | 210 encoded words, 432 canonical, 1440 read-alias, 48 read-only, 1440 unsupported cases; 3360 RAM refusals | Preserve MFC1/MTC1 FPR0/GPR0 rules and 32-bit architectural value vs 64-bit backing. CFC1 indices 1..30 read aliases; CTC1 index zero no-op and other non-31 selectors unsupported. No expansion of canonical reference or architectural legality. |
| Raw operations | 23680 canonical executions and 11840 raw-storage policy executions | MIN/MAX raw ordering distinct from normalized zero-exponent compares; C.F/EQ/LT/LE replace FCC0. Preserve backing reserved bits until normalized read/write observation. |
| Conversions | 168192 native calls: 93440 canonical, 46720 storage-only, 18688 alias-only, 9344 combined | CVT.S.W truncation and CVT.W.S signed saturation; ignored-FT production alias independently refused by reference. Preserve raw FCSR, compare normalized readback separately. |
| ACC/latch | ACC primitive and MAC ledgers; 100 ACC chain prefixes, 260 cumulative slots | Finite maximum and saturated maximum have distinct latch histories; retain explicit state, never derive it from raw ACC or FCSR, preserve product-overflow priority. Inconsistent nonmaximum ACC/set-latch outside reference scope. |
| FCSR | 144 mixed-chain prefix cases, 48 CFC1 reads, 18 CTC1 writes, 30 raw storage differences, 504 cumulative slots | O/U and I/D cause domains independent; sticky retained, condition replaced, normalized CFC1/CTC1 distinguished from backing storage. Do not treat reserved backing differences as architectural mismatch. |
| BC1 | 512 boundary observations, 40 scope controls, 48 native CFG fixtures, 192 cases; 96 taken/96 not, 144 executed/48 annulled slots, 72 condition reversals | Branch condition sampled before delay instruction, preserve likely annulment, 32-bit guest wrap and dispatch. No nested-delay, unusable exception delivery or RAM callback branch parity claim. |

Single-word admitted native invocations per platform per optimisation:
232920; plus 100 ACC chain prefix, 144 FCSR chain prefix and
192 branch CFG invocations = 233356. Single-word callback refusal
count 234360 includes the 1440 unsupported CTC1 cases; it is not a
native retirement count. Prefix calls and cumulative guest instruction
slots must not be conflated. These totals are derived from actual
counters, with transfer admitted invocations derived from the three
admitted categories and successful harness checks. Existing 1291
native modules include non-COP1 fixtures; no additional modules here.

### Historical scope and release decision

All 492 selected raw historical result observations now asserted in
hosted tests: 32 roots, 92 comparisons, 42 conversions, 141 arithmetic,
57 MUL/MULA/DIV, 128 MAC. Production result agreement 492/492,
mathematical 491/492. Root overlap asserts exact entries in the already
executed operand ledgers; other historical families execute 1840
additional cases at each level (four canonical FCSR states for each of
460 observations). ACC historical readback/setup remain source-projected;
FCSR, hidden latch, unrelated register checks are synthetic controls.
Named constants and branch/branchdelay/fcr/transfer transcripts outside
the selected historical numerical scope; LWC1/SWC1 are external memory
boundaries in the reference. No fresh physical trace, cycle accuracy,
complete numerical exhaustiveness or retail performance claim.

**Decision:** ER4.5 scoped acceptance complete; no production defects
requiring an immediate change established by this ledger. Preserve
production implementations, explicit difference rows, alias/scope
assertions and independent reference. Carry constraints to ER5
without equating EE COP1 arithmetic with VU arithmetic, and ER8 with
matched state/ordering evidence before any optimisation. Unresolved
physical behavior, reference precision/cause policy and untested
contextual boundaries are nonblocking for this scoped milestone,
not resolved discrepancies. ER4.6 next: review combined CPU coverage
at the accepted executable tree, consolidate residuals (including
COP0/TLB and exception boundaries), then begin ER5.



## ER4.6 — Combined CPU scoped acceptance

Accepted executable revision `2eb7a357dac79583fc3e68012a1da85c058443fb`;
subsequent documentation-only head `20b28549c98507c5ce3524ee1a81f8a727187d6e`. Actual REFERENCE
[48305151323](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48305151323)
jobs 148307549059 (Linux) and 148307549139 (Windows): eight foundation
and three execution CTests on each platform. Extracted metric payloads
from CTest 20/21/22, removed only timestamps and platform line endings:
38/38 callback/reference lines match cross-platform; 39/39 native
metric lines match cross-platform at each level and O0/O3 within each
platform. All 17 workflow conclusions successful; R5900 48305151492
build and fast-0/1/2 passed (optional game matrix skipped), integration
48305151306 and R3000A 48305151400 actual build jobs passed. Log checkout
identities: R5900 753c30508096dfe64552fef0816338d9b0e0cfe8, R3000A
b9133c7cd7ab4685ccc1c3c8e6f9cf011b708a4c, reference
0a19662eda9a8c9a55a13492f6d331290ee9f537. Documentation gate
48307666477 executed only selector, consumer skipped.

### Combined counter inventory

Per platform/level, not summed across repeated harnesses. Native
instruction cases where applicable:

| Group | Counts |
| --- | --- |
| Scalar base | 30720 edge + 30720 random + 120 dirty-zero; 27 reference-only controls |
| Scalar extension | 198 admitted words, 3168 completed; 18 refused words, 288 refusal cases |
| HI/LO | 24576 multiply, 5364 ordinary divide, 2816 zero-divisor policy, 12 overflow policy |
| HI/LO accumulate and transfer | 61440 MAC + 4352 transfer; 7730 unsigned carry observations within MAC |
| Packed candidate | 67584 directed + 67584 random + 264 dirty-zero + 393216 exhaustive byte pairs |
| Packed word | 61440 directed + 15360 random + 60 dirty-zero |
| Packed halfword | 61440 directed + 15360 random + 60 dirty-zero |
| Packed bank | 7680 directed + 7680 random + 30 dirty-zero |
| Packed divide | 3840 directed + 3840 random + 15 dirty-zero; lane partition 11704 ordinary / 8788 zero / 28 overflow |
| COP1 | 233356 admitted native invocations, 234360 single-word callback refusals; 492 selected historical observations, production 492/492, mathematical 491/492 |

The packed total is 705453 instruction cases; lane counts and historical
observations are not additional instruction cases. Scalar extension,
HI/LO and packed source-projection groups retain their existing
independent-model limitations. Callback-only metrics are not native
retirement evidence. COP1 detailed family counts and historical RSQRT
disposition remain as recorded in ER4.5f; no new numerical tolerance.

COP0/runtime groups deliberately mix helper, projection, recognition,
refusal and native comparisons. They are not a native invocation total:

| Group | Exact logged counts |
| --- | --- |
| Ordinary COP0 | 42 words, 3360 cases; 1440 callback matches / 1920 refusals; 1200 write matches / 240 Context / 240 Config differences |
| Clock | 1280 sequences; 888 legacy matches / 8 legacy differences, unavailable=1, monotonic=1 |
| Special | 60 words; 48 debug-zero, 288 debug unsupported, 144 perf, 480 callback refusals, 48 active-counter projections |
| TLB fields | 504 pairs; 144 match, 216 VPN, 252 Global, overlap 108; 5 refusals and four native entry absence checks |
| TLB probe | 3360 hits, 9408 misses, 3360 multiple policy, 4 unspecified controls, null guard 1 |
| TLB lookup | 7560 translated, 12096 refill, 10080 invalid, 2520 modified, 28 multiple policy, 20 cache policy, 2 controls |
| Exception | 464 entry matches, 32 vector and 96 CE differences, 32 ERET and 32 callback refusals |
| Fault/IRQ | 1048576 eligibility, 148 entries, 3948 refusals, 3584 plans, 112 commits, 112 boundary controls |
| Level-2 | 256 projections, 64 recognition, 96 commits, 576 guards, 512 reference-only, 768 ERL refusals |
| Control | 184 matches, 8 privilege differences, 192 callback refusals |

### Native fixture reconciliation

Read actual generator scalar_native_fixture.cpp and CMake manifest at
the tested revision. Generator admits only unique single words,
then emits independent ACC/FCSR prefixes and branch CFGs, and asserts
index == 1291. CMake compiles indices 0..1290 at both levels.
The admitted inventory reconciles: 120 scalar base + 198 scalar
extension + 64 HI/LO + 64 HI/LO accumulation/transfer + 264 packed
candidate + 60 packed word + 60 packed half + 30 packed bank + 15
packed divide + 42 COP0 ordinary + 24 admitted special + ERET/EI/DI
(3) + 120 admitted COP1 transfer + 40 raw + 12 conversion + 12 ADD/SUB
+ 6 each MUL/DIV/SQRT/RSQRT + 18 ACC primitives + 12 FPR MAC + 12
ACC MAC + 25 ACC prefixes + 24 FCSR prefixes + 48 BC1 fixtures
= 1291. Single-word subtotal 1194, multi-instruction subtotal 97.
Historical checks reuse modules. Unsupported TLB native entries are
absence checks, not emitted fixtures.

### Residual disposition and transition

ER4.4's exact ledger remains in force: Context raw assignment vs
field preservation (240), Config raw assignment vs masking (240),
legacy early IP7 (8; scheduler-backed path agrees), TLB ignored VPN
(216) and unequal Global representation (252, 108 overlapping),
legacy invalid-TLB vector (32; strict fault path agrees), legacy CpU
CE (96; missing coprocessor-number input), unconditional native EI/DI
(8 privilege differences). Multiple-match first-slot and reserved-cache
legacy policies are not reference-defined hardware outcomes. Level-2
synthetic commit/projection checks do not establish production
recognition or delivery; reference-only and ERL refusal counts remain
separate. Other COP0 register legality, BC0, debug and active perf
events, TLBWR/Random, full routing, NMI/debug and live reset remain
unqualified. Source-derived projections are not physical measurements.
ER4.5f preserves all exact numerical/state differences, including
historical RSQRT mathematical 0x3e4ccccc vs production/historical
0x3e4ccccd; no new production defect established by this review.
No production change, dependency movement, fresh execution or retail
qualification. ER4 accepted within its documented scope; proceed ER5.

## ER5.1a — Existing VU consumer baseline (source and hosted evidence)

Reuse three existing consumers rather than duplicating ER1 fixtures.
At the same accepted executable revision, Linux foundation logs show
upper 10240 and lower 10875 unique decoder words, zero raw-field
mismatches and zero name/scope regression observations; VU0 runtime
640 fetch, 20 literal execution, 8192 branch cases, zero failures;
VU1 lifter 56 branch CFG and 20 literal admission cases, zero failures.
The VU0 test runs ee_vu0_execute_ialu_callback; the VU1 test inspects
emitted IR/admission metadata, not native execution. Pair flag
normalization and literal bypass already tested in their stated scope.
Pinned reference reference.hpp supplies decode_vu_pair and selector
metadata; the pinned numerical audit distinguishes mathematical and
source-observed results (TriAce 7/8 vs 8/8, EFU 141/208 vs 208/208,
FDIV 1284/1284 register observations, not measured cycles).
Production ee_vu0.cpp includes ee_vu_scalar_fp.h and ee_vu_fmac_fp.h;
VU1 ee_vu1_ir.cpp uses dependency/ready-plan, helper and FMAC IR
components. These are inspected entry points, not exhaustive support
claims. Next ER5.1b enumerate actual pinned numerical/execution
APIs, VU0 macro/micro and VU1 interpreter/native boundaries and
existing differential tests; then ER5.2 directed integer/lane fixtures.


## ER5.1b — Pinned VU capability inventory

Source inspection at the exact reference and R5900 pins; distinguish
bounded execution, source-derived and mathematical projections, and
hosted observations. No dependency update.

| Area | Independent reference API | Existing production/test path |
| --- | --- | --- |
| VI/VF and masks | vu_state.hpp: specified_vu_integer, specified_vu_vector_write, specified_vf0 | ee_vu0.cpp IALU/transfer helpers; ee_vu1.cpp bounded interpreter; existing vu0_runtime_test and VU1 integer IR runtime |
| FMAC/conversions | vu_state.hpp evaluate_vu_vector_candidate, evaluate_vu_fixed_candidate, evaluate_vu_outer_candidate; vu_observed_fp.hpp and vu_observed_arithmetic.hpp | ee_vu_fmac_fp.h, ee_vu_fmac_ir.h, ee_vu0_macro_ir.h, ee_vu1_ir.cpp; existing vu0_macro_fmac_test |
| FDIV/EFU | evaluate_vu_fdiv_candidate / evaluate_vu_observed_fdiv, evaluate_vu_efu_candidate / evaluate_vu_efu_observed_candidate; explicit Q/P pipeline helpers | ee_vu_scalar_fp.h, ee_vu1_fp.h, c_ee_vu1::efu, VU1 pipeline test |
| Flags/ACC | specified_vu_fmac_flags, specified_vu_fdiv_flags, specified_vu_clip, specified_vu_fsset, explicit observed ACC latch | VU0 and VU1 runtime and native helper paths; directed flag/readiness tests |
| Local memory and branch | vu_local_execution.hpp execute_vu_local_memory, execute_vu_local_branch, project_vu_pair_dependencies, issue_vu_pair_clock | VU0 micro callback and bounded VU1 run/run_slice; existing VU0 memory-map/indexed-macro and VU1 pipeline tests |
| Integrated micro pair | vu_micro_execution.hpp execute_vu_micro_pair, advance_vu_micro_memory | ee_vu0_execute_ialu_callback, c_ee_vu1::begin_execution/run_slice/run |
| Macro transfer | vu_cop2_transfer.hpp decode_vu_cop2_transfer, execute_vu_cop2_transfer | ee_vu0_qmfc2/qmtc2/cfc2/ctc2 and sync; existing transfer and quadword IR runtime fixtures |
| Native VU1 | reference supplies independent candidate outcomes, not native runtime | vu1_lift_program_ir, c_ee_vu1_aot::try_run, existing ee_vu1_aot_fixture/test_vu1_aot_runtime and test_vu1_integer_ir_runtime |

Reference source-observed FP is derived from earlier R5900
5493a60a04d8483de0f90c64d47806e4b40bc755, not assumed identical to
the current pin or physical hardware. Reference local execution uses
explicit canonical/observed-wrap address policies, caller-supplied
external inputs and bounded timing; macro transfer owns neither EE
GPR publication nor the actual micro scheduler. VU1 interpreter
strictly bounds admitted microprograms and stages results; AOT is
separately admitted, with explicit fallbacks. Do not infer full
opcode execution or physical timing from decoder inventory, native IR
emission or source inspection. Existing optional PCSX2 differential
and retail replay are separate evidence; no new execution of those
suites in this batch. Parent tests and existing REFERENCE consumer
remain the preferred infrastructure. ER5.1 source inventory complete
within these stated boundaries.

## ER5.2a — VU0 micro IALU independent differential

Extend existing tests_reference/vu_runtime_test.cpp (same CMake target,
actual pinned ee_vu0.cpp, no new target). Compare seven admitted integer
operations against specified_vu_integer using raw words, eight layouts,
eight directed register values, all 32 signed Imm5 values, and twelve
split Imm15 boundary values per unsigned immediate operation.
Expected 2048 binary + 2048 IADDI + 1536 IADDIU/ISUBIU = 5632 cases,
including 1408 zero destinations. Some aliased/zero-register inputs
repeat architectural states; counts are invocations, not unique states.
Reference reads are taken from the actual initialized snapshot before
production execution. Compare every ordinary VI backing word, preserve
upper halfwords and dirty VI0, check reference selector name, completion,
byte PC, pair TPC and no branch. No flag/timing/forwarding, macro or
VU1 execution qualification yet. Existing fetch/literal/branch
checks unchanged. Source-reviewed only: new hosted REFERENCE Linux/
Windows run required. No production or pin changes. Next ER5.2b
VU1 VI comparison and lane/transfer boundaries.


## ER5.2b — Shared VI corpus and VU1 interpreter lane transfers

Extract the exact ER5.2a corpus generator into vu_integer_corpus.h;
the VU0 consumer retains its initialization, expected-state calculation
and assertions. Reuse its 5632 invocations and 1408 zero destinations
in the bounded production VU1 interpreter, with canonical VI0/VF0
backing (not the dirty VU0 sidecar policy). Explicit begin_execution
and run_slice bypass AOT dispatch. The first pair carries E, followed
by one inert delay pair; check completed outcome, two steps, final
byte TPC 16, unchanged data RAM and empty PATH1. Compare all VI and
VF registers and ACC. No physical cycle, dirty VU1 zero-register,
native AOT or flag timing claim.

Add 192 MOVE/MR32 comparisons (six register layouts, all sixteen masks,
two selectors). Use specified_vu_vector_write and the MR32 x/y/z/w
rotation inspected in pinned vu_micro_execution.hpp. Check complete VF,
VI and ACC preservation including VF0, source=destination, zero mask
and high register cases. This is a state projection plus real interpreter
execution, not a complete execution of the reference micro scheduler.
Expected VU1 invocations 5824. Register/lane arithmetic and transfer
checks retain exact raw-word comparisons. Integrate separate CTest
ee_reference_vu1_execution in existing ee_core build, explicitly build
and run in REFERENCE on both platforms; no new workflow or dependency.
Prior VU0 test still in foundation consumer. No production or pin edits.
New code source reviewed, compilation and hosted execution pending.
Next ER5.2c VU0 lane/transfer comparison and VU1 MFIR/MTIR.


## ER5.2c — VU0 and VU1 lower register transfers

Shared vu_transfer_corpus.h projects the pinned micro-execution
MOVE/MR32/MFIR/MTIR rules using specified_vu_vector_write and
sign_extend. Exact selector values verified against pinned
vu-micro-leaves.json (8000033c/33d/3fd/3fc). No timed reference
scheduler is implied. Six vector layouts and all masks yield 192
MOVE/MR32 cases, four layouts x eight raw samples x 16 masks yield
512 MFIR cases, four layouts x eight samples x four components
yield 128 MTIR cases. VU0 runs all 832; VU1 adds the 640 MFIR/MTIR
cases to its prior 192 MOVE/MR32 checks. Compare all 32 VF registers,
16 ordinary VI registers and ACC; VU0 additionally preserves dirty
VF0/VI0 backing and VI high halfwords, with architectural zero source
values. VU1 uses canonical zero backing and existing E-delay,
data-memory and empty PATH1 checks. Isolated pairs, no dual-issue
conflict, forwarding, flag or timing qualification. Expected new
invocations 1472, combined VU1 6464 including integer cases.
Same CMake/CI registrations as ER5.2b, no production or pin changes.
New source reviewed, not compiled/executed. Next ER5.2d random
register and conversion boundaries (separate from FMAC numerical
qualification).


## ER5.2d — Random register and exact fixed-point conversion boundaries

REFERENCE workflow repair is prerequisite: ER5.2b insertion
interpreted a dollar-apostrophe as a replacement token and duplicated
the trailing workflow text into the CTest command. Restore the last
accepted 142-line workflow plus exactly five lines for the VU1 CTest
and one build-target change; require actual Linux and Windows jobs.
Missing REFERENCE run at 5e715cf3 is not acceptance.

Shared vu_special_corpus.h: expected 640 RINIT/RXOR/RGET/RNEXT
invocations per unit, eight R seeds, VF0/VF31, all source components
and destination masks. Compare reference specified_vu_r* projections
with production VU0 exponent-bearing R backing and VU1 mantissa-only
R backing. Pinned VU0 lower RNEXT skips R update for VF0 destination
while VU1 advances R; reference advances R regardless. 128 explicit
VU0 RNEXT VF0 observations, separately count exact unchanged-R
differences (source predicts 112); accept only the exact known source
alternative, not arbitrary discrepancies. Keep production unchanged
until independently adjudicated. Includes zero mask with nonzero
destination; not a hardware verdict.

Expected 1024 fixed conversion comparisons per unit: ITOF/FTOI
scales 0/4/12/15, four layouts, two four-lane snapshots, all masks.
ITOF inputs exactly representable; FTOI includes signed zero,
subnormal, fractional and saturation boundaries. Use pinned
evaluate_vu_fixed_candidate and specified_vu_vector_write.
Preserve ordinary VI, all VF, ACC and R; VU1 same E-delay, RAM and
PATH1 checks. VU0 isolated upper pair writes forward immediately.
No rounding-sensitive ITOF claim or new native/timing assertion.
3328 expected additional invocations across both units; ER5.2 total
16256 (including explicit random-register residual observations).
Source-reviewed, no local build or hosted validation. Next ER5.2
combined acceptance once actual CI executes, then ER5.3 numerical FMAC.


## ER5.3a — Exact normal FMAC vector and broadcast results

Start numerical work independently while ER5.2 validation is active.
Shared vu_fmac_corpus.h uses pinned evaluate_vu_vector_candidate:
17 selectors (ADD/SUB/MUL/MAX/MINI vectors, ADD/SUB/MUL x/y/z/w
broadcasts), four destination layouts (distinct, Fs, Ft, VF0),
two signed operand snapshots, all 16 masks. 2176 expected calls
per unit, 4352 combined. Normal dyadic exact values only: arithmetic
outcomes are exactly representable, no cancellation-to-zero,
underflow or overflow. Compare selector name, all 32 VF and all
16 ordinary VI, unchanged ACC, actual VU0 isolated callback
and bounded VU1 interpreter completion. No flags comparison at
this stage: physical publication, sticky flags and ACC updates
are separate ER5.3/ER5.5 work. VU1 retains E-delay/data/PATH1
checks. No AOT/native or physical timing qualification.
Next ER5.3b rounding-sensitive raw words against mathematical
and explicitly source-observed models; then ACC/MAC chains,
I/Q operands, ABS and min/max boundary words. No production,
dependency or workflow edits. Source-review only; unpublished.
ER5.2 acceptance still requires both actual repaired REFERENCE jobs.


## ER5.3b — Raw-word FMAC mathematical versus observed models

At dca8c94b actual REFERENCE 48312398844 both platforms passed
all 8 foundation, 3 scalar and 1 VU1 CTests. ER5.2 per unit
8128 invocations; VU0 RNEXT VF0 128 observations and 112 exact
unchanged-R differences, zero unexpected failures; VU1 all
8128 matched. Linux/Windows identical counters. Keep the
RNEXT disposition unresolved, no production change.

New source-observed corpus: ordered 16 x 16 input-word grid
for vector ADD/SUB/MUL, six masks (0,1,5,10,14,15), four
rotated lanes. 4608 cases and 9216 selected lanes per unit.
Raw signed zeros, denormals, cancellation, exponent boundaries,
saturation and rounding-sensitive normal words. Strict actual
result against pinned vu_observed_fp add/multiply (SUB negates
Ft sign); separately count mathematical candidate differences
on active lanes. The observed model is source-derived from
older R5900 5493a60, not independent hardware evidence; keep
Fs/Ft order and no error tolerance. Full VF/VI and unchanged
ACC checks, existing VU0 callback and VU1 interpreter completion.
No flag/ACC timing or native qualification. ER5.3a and b
source-reviewed, no local compile/execute. Next ER5.3c ACC
and staged MAC chains; historical TriAce and native separately.


## ER5.3c — Two-pair ACC and staged MAC chains

Shared vu_acc_corpus.h projects pinned source-observed arithmetic:
ADDA/SUBA/MULA/MADDA/MSUBA producer followed by MADD/MSUB/MADDA/MSUBA
consumer, three raw operand snapshots, four explicit initial overflow
latches, four masks each for producer and consumer. 3840 expected
chains per unit, 7680 executed pairs per unit. Exact upper selectors
checked in vu-micro-leaves.json. Explicit latch initialization
distinguishes ordinary saturated words from latched overflow; masked
lanes preserve previous ACC words and latch bits. Product overflow,
underflow, cancellation and staged rounding included. Source-observed
evaluate_vu_observed_mac_lane and add_word/multiply_word are not
independent hardware claims. Compare all VF/VI, ACC words and
overflow latch after consecutive pairs; actual VU0 two-cycle callback
and VU1 E-bit pair with active delay pair. VU1 checks RAM and PATH1,
completion and byte TPC. No intermediate-state, flag publication,
physical timing or native execution assertion. Source-reviewed only,
not compiled or executed. No production or pin changes.
Next ER5.3d I/Q and broadcast ACC operands, ABS/MIN/MAX raw boundaries.


## ER5.3d — Scalar/broadcast ACC and raw extrema

Shared vu_scalar_fmac_corpus.h: 53 upper selectors verified
from pinned vu-micro-leaves.json (20 I/Q arithmetic forms,
20 broadcast ACC forms, 12 MAX/MINI forms, one ABS). Three
raw snapshots, two layouts, all 16 masks: 5088 expected
invocations per VU. Distinct I and Q seed words, no pending Q
producer; scalar visibility only, no Q scheduling assertion.
Arithmetic uses pinned observed add/multiply/MAC projections,
ABS/MAX/MINI use mathematical candidate raw-word ordering.
Full VF/VI, ACC, explicit overflow latch, unchanged I/Q and
completion checks. VF0 destination for vector forms and
VF0 source for ACC forms included. No flags/native/timing
qualification, no production/pin edits. Source-reviewed only.
Next ER5.3e outer product, broadcast VF MAC and historical
numerical corpus reconciliation.
