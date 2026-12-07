# Continuation — native C++23 refactor

Repository: https://github.com/twist84/MIPS-To-LLVM-IR-To-C
Branch: `feature/cpp23-refactor`, base `main` (55a1858).
Read [AGENTS.md](AGENTS.md), [refactor roadmap](docs/native-backend-refactor.md),
[backend reference](ps2_backend/README.md) and the active PR before acting.
Previous migration PR #205 was squash-merged; see its validation record and
[historical handoff](docs/native-backend-migration-history.md).

R1.1–R1.5 accepted: all 15 BACKEND jobs passed at d0718e3
(47863082445), including independent native archive writer/reader fixtures.
R1.6 adds reconstruct-ir-backup: explicitly select a historical translation
receipt from an unpacked verified backup bound by the expected inventory
digest, and reuse exact-known-entry reconstruction from the current ELF.
No copying recovered IR into canonical cache or automatic activation.
Combined CI pending. Next: validate R1.6, assess whether further archive
or recovery migration is needed, then proceed to R2 native maintenance
and shared CLI ergonomics. Keep automatic recovery selection unchanged
until an explicit integration design is validated. No user cache changes,
submodule changes or merge without approval. Preserve Python provenance
inputs and independent references.
