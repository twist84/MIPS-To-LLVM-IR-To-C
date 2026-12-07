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

C1.1 accepted at a5d7d16, all 15 BACKEND jobs passed (47932892528).
C1.2 at 0612d04 now in BACKEND 47934844665. C1.3 isolates patch
projection and certification, guarded tables, wrapper/trampoline and
structural ownership checks into native_patch_certification.cpp, with a
source-private native_patch_detail.h. All helper bodies retained; no
certification policy, guest code or public header change. Queue behind C1.2.

C1.4 prepared after C1.3: isolate patch raw lift caching, paired lowering,
live-group plan construction, stage cache authentication and code linking
into native_patch_compilation.cpp. Source-private header preserves required
state/return types and argument defaults. Body-token comparison passed.
Activation retains run_active_generation and run_direct_preparation.
Both C1.3 and C1.4 require their own BACKEND validation; do not bypass
C1.2 or C1.3 acceptance to advance C1.4.

C1.5 prepared after C1.4: move run_direct_preparation to
native_direct_session.cpp, retaining the exact public signature and body.
Direct Boot expansion and final replay orchestration remain independent
of active-generation session supervision. C1.3 BACKEND 47936426459 pending
at preparation time; validate queued revisions in order.

C1.3 accepted at a105f81 (BACKEND 47936426459, 15/15 jobs).
C1.4 at 0860c50 pushed; C1.5 remains queued. C1.6 prepared behind
C1.5: extract named private supervisor functions for overlay admission
validation, live-control writes/acks and original discovery evidence/journal
reads. Explicit const inputs and mutable acknowledgement references;
callbacks retain original invocation points and capture lifetimes. No
changes to validation ordering, lock scope or receipts. Validate each
queued revision in order.

C1.7 prepared behind C1.6: extract stopped-session replacement chain
verification and locked persistent append publication as named functions.
The original guards, acknowledgement parsing, receipt and selection steps
remain unchanged. The caller continues owning both locks. C1.4 CI was
active at preparation time; validate queued revisions in order.

C1.4 accepted at 0860c50 (BACKEND 47938520222, 15/15).
C1.5 beb478c advanced. C1.8 queued after C1.7: separate pre-lock request
validation, locked typed plan validation and patch selection/certification
into named functions with explicit result aggregates. Preserve lock
acquisition points, check order and deferred admission. Validate each
queued revision in order.
