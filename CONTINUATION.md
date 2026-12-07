# Continuation — native C++23 refactor

Repository: https://github.com/twist84/MIPS-To-LLVM-IR-To-C
Branch: `feature/cpp23-refactor`, base `main` (55a1858).
Read [AGENTS.md](AGENTS.md), [refactor roadmap](docs/native-backend-refactor.md),
[backend reference](ps2_backend/README.md) and the active PR before acting.
Previous migration PR #205 was squash-merged; see its validation record and
[historical handoff](docs/native-backend-migration-history.md).

R1.1 implements native read-only IR backup inventory verification, with a
legacy differential test. BACKEND CI pending. Next: verify actual jobs,
repair failures, then audit archive inspection and staging before any
restoration. No user data or cache changes, no submodule changes, no merge
without approval. Do not remove Python provenance inputs or reference
implementations merely to reduce the Python count.
