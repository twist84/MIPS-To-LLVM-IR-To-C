# Continuation — native C++23 refactor

Repository: https://github.com/twist84/MIPS-To-LLVM-IR-To-C
Branch: `feature/cpp23-refactor`, base `main` (55a1858).
Read [AGENTS.md](AGENTS.md), [refactor roadmap](docs/native-backend-refactor.md),
[backend reference](ps2_backend/README.md) and the active PR before acting.
Previous migration PR #205 was squash-merged; see its validation record and
[historical handoff](docs/native-backend-migration-history.md).

R1.1/R1.2 accepted: all 15 BACKEND jobs passed at d060242 (47857407636).
R1.3 adds non-destructive creation from displaced legacy trees and staging
of unpacked verified backups into fresh sibling/external directories. All
source bytes and native payloads stay in place; only recovery files are copied.
The existing legacy inventory schema, full content digests, final source and
destination verification and ordinary-path guards remain mandatory. R1.3 CI
pending at the start of the next increment. Maintainer explicitly approved
an archive library. R1.4 adds an optional isolated libarchive CLI for ZIP
and 7z/LZMA2 verified recovery staging. Standalone BACKEND CI enables the
feature and uses independent ZIP/7-Zip fixtures. Production launcher and
LLVM emitter builds remain unchanged. Next validate CI, then implement
native archive creation and inspect known-IR recovery admission.
No user cache modifications, submodule changes, or merge without approval.
Retain Python provenance inputs and independent references.
