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

The next audit stage adds `owned_instruction_pcs` to each emitted function record. The recompiler derives this set from the decoded instruction map while walking the actual emitted CFG blocks, so the audit can report unique instruction PCs, per-PC function owner multiplicity, duplicate ownership assignments, and per-function count consistency without inferring block lengths from machine words.

The previous retail production inventory is not suitable for an exact ownership baseline: its `block_count` total (173,333) differs from the 160,161 PCs listed in `block_pcs`, across 390 function records. The new audit reports missing ownership evidence explicitly. A fresh retail inventory must be generated with this change before publishing D5 ownership totals or selecting a residual target family.

A strict post-delay indexed-offset scan found four bounded retail sites (BEQ/BEQL guard, post-delay SLL, LUI/ADDU base, offset LW, JR). Their 36 unique executable targets are already present in the supplied production block-PC set, and none of the four sites has both the baseline fallthrough and dispatch block anchors. This family adds no supported CFG recovery and remains audit-only.

The exact ownership totals are pending a fresh retail inventory generated by the updated recompiler. The supplied inventory predates the new `owned_instruction_pcs` field, so the updated audit reports ownership as unavailable rather than estimating it.
