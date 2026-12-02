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
