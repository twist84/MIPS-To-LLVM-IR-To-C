# Continuation — native C++23 refactor

Repository: https://github.com/twist84/MIPS-To-LLVM-IR-To-C
Branch: `feature/cpp23-refactor`, base `main` (55a1858).
Read [AGENTS.md](AGENTS.md), [refactor roadmap](docs/native-backend-refactor.md),
[backend reference](ps2_backend/README.md) and the active PR before acting.
Previous migration PR #205 was squash-merged; see its validation record and
[historical handoff](docs/native-backend-migration-history.md).

R1.1 verification passed 14/15 BACKEND jobs at 24bd673 (47854920959).
The Windows standalone fixture used an 8.3 TEMP alias and was correctly
refused by existing path guards. Resolve the fixture root, not the backend
guard. R1.2 adds read-only inventory planning for an already isolated
IR-only backup directory, sharing the allowlist, traversal and full hashes.
Combined CI pending. Archive audit: legacy 7-Zip extracts selected old object
payloads and compresses displaced backups; do not parse textual archive
listings as a trusted extraction boundary. Native archive ingestion and
restoration remain unimplemented. Next verify combined CI and design a
bounded archive/staging interface without a new dependency or implicit
restore. No user data or cache changes, no submodule changes, no merge
without approval. Do not remove Python provenance inputs or reference
implementations merely to reduce the Python count.
