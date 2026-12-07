# Continuation — C++23 structural refactor

Repository: https://github.com/twist84/MIPS-To-LLVM-IR-To-C
Branch: `feature/cpp23-structural-cleanup`; baseline main `6cb1b5f`.

Read [AGENTS.md](AGENTS.md), [structural roadmap](docs/cpp23-structural-refactor.md)
and the active PR. Verify live HEAD, pins and actual CI jobs. Prior Python
migration acceptance remains in [refactor roadmap](docs/native-backend-refactor.md)
and [history](docs/native-backend-refactor-history.md).

C1.1: split native activation selection and disc preparation into separate
translation units. Shared private helpers preserve their definitions and
lock contracts. No guest/runtime changes, public ABI changes or new dependencies.
BACKEND CI pending. Next: separate staged miss linking and patch certification
only at verified ownership boundaries; continue independent structural audit
while CI runs. Keep submodule pins unchanged until separately scoped.
No squash merge without explicit authorisation.

C1.2 queued: staged AOT miss replacement linking is extracted into
native_replacement.cpp, with the existing public lock-owning wrapper and
private locked helper/prefix. No change to append validation, compilation,
receipt publication, cleanup or lock lifetime. C1.1 CI must finish before
advancing this commit. C1.2 BACKEND validation required.
