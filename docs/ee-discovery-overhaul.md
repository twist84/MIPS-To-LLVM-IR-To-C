# EE discovery overhaul

D3a is a read-only evidence audit for one bounded absolute switch idiom.
Run tools_r5900/audit_ee_jump_tables.py with the original ELF, cold
ee_functions.json, and production ee_functions.json in that order.
The report distinguishes candidate addresses from existing block entries,
including gameplay-expanded entries. Matching a block start is positive
evidence, not proof that the entire guard dominates the dispatch.

The recognizer intentionally accepts only a tightly constrained instruction
sequence with matching register dependencies, an unsigned bounds check,
a valid default target, and aligned file-backed executable table targets.
It is not a general jump-table analysis or a proof of immutable data.
Writable tables require dynamic target evaluation and a safe fallback.
Do not turn candidate targets into function boundaries or remove runtime
expansion based on this report. No runtime, lifting, or production caches
are modified. The next stage is R5900 CFG integration with exact ownership
and safe fallback, followed by comparative validation.

No retail ELF, metadata, or generated IR is included.

## D3b — isolated native pilot

The R5900 submodule now provides `--jump-table-pilot`, an opt-in cold full-ELF emission mode requiring a fresh output directory. It anchors initial-image jump-table hints to baseline CFG ownership, decodes case targets, and adds case block ownership without replacing the actual runtime JR target or host-dispatch exit. It refuses discovery-cache reuse, partial emission and persistent sessions; it does not publish a pilot discovery snapshot. Default mode remains unchanged.

The parent synthetic end-to-end test is `python -W error tests_r5900/tools/test_ee_jump_table_cfg.py <ee_recomp>` (also registered with CTest). Focused Linux C++23 Werror build, 25 existing discovery checks and this test passed. The retail experiment recovered 1,118 additional block PCs, including 55 of 473 missing gameplay entry PCs and 218 of 1,513 missing production block PCs. No baseline blocks lost; 43 changed IR modules passed LLVM verification. Default mode: all 15,601 IR hashes identical. Matched widescreen projection changes four modules, not three. This is not proof of runtime correctness. Next: expand bounded indirect patterns, establish exact instruction ownership, and validate complete build/test and gameplay before normal cache integration. No retail assets committed.


## D4 — bounded indexed-offset switch tables

D4 adds a separately counted recognizer for this exact R5900 sequence: `sltiu` bounds check, `beq` to an executable fallback, scaled index in the branch delay slot, `lui` plus `addu` table address, a `lw` with a nonzero signed offset, `jr`, and a NOP delay slot. It requires every table word to be uniquely file-backed and every initial target to be aligned, executable, and decodable. CFG integration also requires the complete sequence and its fallthrough block to have baseline ownership. The table contents remain hints: runtime JR evaluation and the dynamic host-dispatch exit are unchanged. This remains behind `--jump-table-pilot`.

The USA retail audit matched three sites in this family; two had a baseline CFG anchor. Those two sites contained 29 unique targets and directly recovered 26 of the remaining gameplay entry PCs and 27 of the remaining production block PCs. Full D3 versus D4 generation recovered 81/473 gameplay entries and 375/1,513 production block PCs, with no cold baseline blocks lost. Function modules remained 15,601; unique dispatch block PCs rose from 159,766 to 159,923; reported instruction PCs rose from 776,064 to 776,498. Duplicate block ownership remained 829. Two IR modules changed; both passed LLVM 19 parse and verification. IR grew by 294,669 bytes to 918,121,925 bytes.

The audit and C++ synthetic regressions passed locally, and the full synthetic native recompiler regression passed. Full retail gameplay and ps2autotests validation remain outstanding. Exact per-instruction ownership is not available in the current inventory; the overlap count is therefore not claimed here. No retail ELF, metadata, or generated IR is committed.


## D5 — exact instruction ownership evidence

The recompiler now emits a sorted, unique `owned_instruction_pcs` list for every function, derived by walking the actual emitted CFG blocks against the decoded instruction map. The audit uses those lists to report unique instruction PCs, per-PC owner multiplicity, duplicate owner assignments, invalid/missing ownership, and per-function count consistency. No block lengths are inferred from machine words.

A fresh matched run used the CI-built `ee_recomp` from parent commit `43bc450e321fee9e9d08f367714a8ef72a3a525a` and the supplied USA ELF (SHA-256 `1b213a85a2c305dc0f893c007a502c93e0851d1bb7db6164f9e0b72adb074a16`). Both default baseline and full jump-table pilot emitted 15,601 functions. The baseline had 772,283 unique instruction PCs and 776,393 function-owner assignments; the pilot had 776,498 unique instruction PCs and 780,608 assignments. Both inventories have zero missing or invalid instruction-PC entries, zero duplicate entries within a function, and zero functions whose instruction count disagrees with its emitted ownership list. Across both, 2,149 instruction PCs have multiple function owners, with 4,110 duplicate owner assignments and a maximum of 11 function owners for one PC.

The full pilot adds 1,275 unique block starts over the default baseline and loses no baseline block starts. Exact target ownership classifies the candidates: among 327 absolute-table targets, 86 are baseline block starts and all 327 become pilot block starts; among 35 indexed-offset targets, 2 are baseline block starts and 29 become pilot block starts.

The audit now mirrors the recompiler's actual anchor contract: a known baseline fallthrough block plus an owned JR instruction. An earlier scan incorrectly required the JR itself to be a block start. Under the correct contract, all four post-delay indexed-offset sites and all three store-delay absolute sites are anchored. The four post-delay sites have 36 targets: 20 are baseline block starts, 28 are baseline instruction-owned, and the remaining 8 are interior instruction PCs plus 8 with no baseline instruction owner. These findings support the isolated D6 pilot below. The store-delay sites have 16 targets, all tables writable, and 6 targets without instruction ownership; those remain audit-only.

These are static CFG results only; they do not establish runtime gameplay correctness. The prior D3→D4 paired comparison remains as recorded above; the fresh default→full-pilot run is a separate comparison basis. No retail ELF, metadata, or generated IR is committed.

## D6 — anchored post-delay indexed-offset pilot

The R5900 pilot recognizes the bounded form with index scaling after the conditional branch delay slot. It accepts BEQ/BEQL, validates that the slot preserves the index and control flow, requires ownership of the complete sequence plus the baseline fallthrough block and JR instruction, and adds initial table targets as CFG hints. Runtime JR evaluation and dynamic host-dispatch exits are unchanged. The recompiler synthetic fixture covers positive recovery and rejection of an index-clobbering slot.

The matched retail comparison used the `ee_recomp` artifact built by the parent R5900 workflow at commit `5f0911c9019254ed2f1d43b3bf1a7288808bb002` and the supplied USA ELF (SHA-256 `1b213a85a2c305dc0f893c007a502c93e0851d1bb7db6164f9e0b72adb074a16`). Default and full-pilot outputs each emitted 15,601 functions. Unique block starts grew from 158,648 to 160,066 (+1,418, with none lost); unique owned instruction PCs grew from 772,283 to 776,943 (+4,660). Both inventories have complete, valid instruction ownership, no within-function duplicates, and no instruction-count mismatches. The pilot reported 46 absolute, 2 indexed-offset, and 6 post-delay indexed-offset sites. The ownership-matched audit finds all 6 post-delay sites anchored. Their 49 unique targets include 26 baseline block starts and 34 baseline instruction-owned PCs; the full pilot resolves all 49 to block starts and instruction owners, adding 23 block starts for this family. No runtime gameplay result is claimed.

### A2.1 — Zero-delay address-taken entry recovery

The old admission scan skipped a return's NOP delay and missed pointer-backed leaves. Initial candidate recovered 1425 entries across four SDBZ images but failed existing post-delay jump-table CFG ownership. The corrective revision c78408f9 preserves all legacy admissions and withholds only new zero-delay hypotheses conflicting with existing bounded table recognisers. Local source-extracted comparison on the four images retained all gains: 360/357/354/354 entries, 2560/2547/2526/2526 additional owned PCs, no loss of entries, blocks, decoded PCs or owner-PC associations; total 2507 added blocks. No new invalid decoded PCs. Existing switch test retained unchanged; actual corrected binary CI pending. Standalone EEIDXC02 snapshots require cold regeneration across algorithm changes; native and legacy translation fingerprints already include ee_recomp.cpp. See CONTINUATION.md and PR #209 for exact acceptance and limitations.


A2.1 final validation: corrected actual CI artifact 16297027895 reproduced all four-image gains with unchanged decoded inventories. Full USA emission added 360 modules, 2560 owned PCs and 632 block starts; all 15601 common IR files byte-identical and zero ownership losses or invalid records. Parent candidate passed all 16 workflows, including original jump-table regression. R5900 #18 squash merged at 5dc244aa210d30a94ea09e5d8e52c827fdaa8585 (same tested tree). Parent repin pending its normal integration gates. No gameplay claim.
