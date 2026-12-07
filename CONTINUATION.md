# Continuation — C++23 structural refactor

Repository: https://github.com/twist84/MIPS-To-LLVM-IR-To-C
PR: #207; branch: `feature/cpp23-structural-cleanup`; baseline main `6cb1b5f`.

Read [AGENTS.md](AGENTS.md), [structural roadmap](docs/cpp23-structural-refactor.md)
and the active PR. Verify live HEAD, submodule pins and actual CI jobs.
Prior Python migration acceptance remains in [refactor roadmap](docs/native-backend-refactor.md)
and [history](docs/native-backend-refactor-history.md).

## Current checkpoint

C1.1–C1.4 individually accepted (15/15 BACKEND jobs each):
- a5d7d16: 47932892528
- 0612d04: 47934844665
- a105f81: 47936426459
- 0860c50: 47938520222

C1.5 beb478c: BACKEND 47940011781 was active, no failures reported
at last inspection. C1.6 47ece16, C1.7 715f0f5, C1.8 8b221da
and the follow-up aggregate move cleanup are included together on the
branch at maintainer request. Validate the combined HEAD with BACKEND
before accepting C1.5–C1.8. An earlier run may be superseded; do not
report individual acceptance for queued revisions.

C1.9a extracts cache-miss request/response and acknowledged journal publication.
Validate combined C1.5–C1.8 before advancing this candidate. C1.9b additionally extracts staged AOT miss handling and uses the ordered
replacement chain for final receipt fields. Validate C1.9a–c with BACKEND. C1.9c extracts ordinary ORC miss preparation,
retained lift publication and typed progress; next decompose acknowledgement
collection and initial discovery configuration. Preserve public APIs, guest semantics,
authentication, lock order, cache formats and existing dependencies.
Keep both submodule pins unchanged until separately scoped.
No squash merge without explicit authorisation.
