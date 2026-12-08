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

C1.5–C1.8 collectively accepted at 04574e76ce96b07a7681081da4adc21af1bc5335:
[BACKEND 47941109657](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47941109657)
passed 15/15 actual jobs, including all Windows/Linux fixture shards.
No separate intermediate acceptance is claimed.

C1.9a e7c6f11: cache-miss request/response and journal publication.
C1.9b 64bac88: staged AOT miss and ordered replacement receipt source.
C1.9c 23885d7: ordinary ORC miss staging, retained lift and typed progress.
C1.9d 49137d2: ordinary ORC acknowledgement collection.
C1.9a–d collectively accepted at `49137d244544eb7af453c036b2c9f8b234aaba0a`:
[BACKEND 47942734390](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47942734390),
15/15 actual jobs passed, including every Windows and Linux fixture shard.
No separate intermediate acceptance is claimed.

C1.9e separates ordinary discovery guards, ownership and journal setup.
C1.9f separates closing patch/cache validation and session receipt publication.
C1.9g moves typed admission into native_session_admission.cpp.
C1.9h separates discovery protocol and authenticated state into native_session_discovery.cpp.
C1.9i separates finalisation into native_session_finalisation.cpp and completes
its private discovery record validator declaration.
C1.9j separates process request construction and ORC object cache setup/validation.
C1.9e–j collectively accepted at 859d367d135ac84444732b47e8a6fdc8e7f068ef:
[BACKEND 47944495519](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47944495519),
15/15 actual jobs passed; no separate intermediate acceptance claimed.
C1.9k separates authenticated patch-session preparation and combined RAM validation.
C1.9l separates scheduled/live patch control preparation and acknowledgement collection.
C1.9k–l collectively accepted at `2241684f13a2d29db349496af5f7ef6d6244e28c`:
[BACKEND 48018175878](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48018175878),
15/15 actual jobs passed, including every Windows and Linux fixture shard.
No separate intermediate acceptance is claimed.

C1.10a separates Direct diagnostic output publication into direct_outputs.cpp.
C1.10b separates the immutable Direct option catalogue.
C1.11a separates historical IR backup inventory and staging.
C1.11b separates matched module and generation inventory verification.
C1.11c separates incremental proof storage and batch verification.
C1.10c moves Direct argument encoding/defaults/settings adaptation into direct_options.cpp.
C1.10a–c/C1.11a–c collectively accepted at `2cba50a14b69c9396dbb9b3da188a97b18a632fa`:
[BACKEND 48019763169](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48019763169),
15/15 actual jobs passed, including every Windows and Linux fixture shard.
No separate intermediate acceptance is claimed.
C1.10d separates Direct preparation planning into direct_preparation.cpp.
C1.11d separates individual file authentication and NTFS observation into inventory_file.cpp;
private inventory_hash.h shares the unchanged file/handle/receipt SHA-256 provider.
C1.12a separates authenticated patch-stage cache operations into native_patch_stage.cpp.
C1.12b separates live patch ownership and group planning into native_patch_live.cpp.
C1.12c separates raw and paired patch lift execution and publication into native_patch_lift.cpp.
C1.13 separates typed native replay request decoding into session_request.cpp.
C1.14 separates sparse patch ownership certification into native_patch_ownership.cpp.
C1.10d/C1.11d/C1.12a–c/C1.13–14 collectively accepted at `6887d1d9cdfcd7e75699ee393fae6b4ddf1751d9`:
[BACKEND 48021528346](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48021528346),
15/15 actual jobs passed, including every Windows and Linux fixture shard.
No separate intermediate acceptance is claimed.
C1 scoped decomposition is complete; CLI/launcher/lifting responsibilities remain in C3–C5.
C2.1: consolidate 29 identical require definitions into backend_detail.h (four commits).
C2.2a–b: share ten UTF-8 encoders with distinct native/generic/preferred policies.
C2.1/C2.2a–b collectively accepted at `4960ee13dd7f5b1a43f0d05d40b0a12afa99640d`:
[BACKEND 48023127949](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48023127949),
15/15 actual jobs passed; no individual intermediate acceptance claimed.
C2.3a shares ten exact UTF-8 decoding sites in backend implementation files
and private headers; C2.3b shares the three equivalent CLI conversion sites.
Caller-specific empty/NUL rejection, diagnostics and validation order remain.
C2.3a–b collectively accepted at `446fb7fc35d880cfde5849298da09cd016fd9026`:
[BACKEND 48024816597](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48024816597),
15/15 actual jobs passed; no individual intermediate acceptance claimed.
C2.3c (91eb5c29): two remaining exact path conversion sites.
C2.4a (4ff802a9): four equivalent ASCII trimming bodies.
C2.3d (15ed1f61): consolidate byte-wise decoding without typed aliasing.
C2.3e (d9bf325a): nine iterator-based path encoders.
C2.4b (b1f8960d): focused UTF-8 and trim regression fixture.
C2.5a (f8a56a20): equivalent lexical containment and presence predicates.
C2.6a (431e55d4): five identical indented JSON receipt writers.
The private utility test also covers lexical boundaries and ordinary presence.
Combined new batch requires fresh BACKEND validation. The initial utility
fixture at b1f8960d passed isolated C++23 GCC 14 and Clang 17 builds/runs
with signed and unsigned char, -O2 and warnings-as-errors; this is not full CI.
Next: review remaining receipt and digest helpers, private argument lists
and C2 exit criteria. Keep stricter inventory/reparse and canonical admission
separate; do not wrap standard membership searches merely to reduce duplication.
Preserve public APIs,
guest semantics, authentication, lock order, cache formats and dependencies.
Keep both submodule pins unchanged until separately scoped.
No squash merge without explicit authorisation.
