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
