# Native C++23 refactor — historical checkpoints

Archived chronological handoff through a1b417c. Pending statuses and next actions below describe the time each entry was recorded, not current instructions. See [current continuation](../CONTINUATION.md) and [refactor roadmap](native-backend-refactor.md) for final acceptance.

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
R1.6 CI exposed a command-local UTF-8 lambda scope error in both LLVM
builds (47865651647). Promote it to a shared argument helper; no change
to admission semantics. R2.1 exposes existing prepare/existing/reuse/
relink/recover policies through prepare-disc without guest execution.
At 3ae360a both LLVM builds and standalone jobs passed, but both
initial-preparation fixtures failed at the original whole-cache snapshot
comparison (run 47866954510): the new maintenance test created profile-1
before the matched-replay immutability check. Move the profile creation
and relink test after that original assertion, and verify all prior paths
remain byte-identical and additions belong solely to profile-1.
Corrected CI accepted: all 15 BACKEND jobs passed at 9365f11
(47868832432), including both initial-preparation shards. R1.6 and R2.1
accepted. Continue R2.2 and audit remaining maintenance callers. Intentional lowering-source changes in the old refresh script
remain unsupported; never overwrite canonical IR or silently substitute
a recovery. No user cache changes, submodule changes or merge without
approval. Preserve Python provenance inputs and independent references.

R2.2 first increment: configuration-aware prepare-disc-config shares the
native build selector and prepare-disc policy path, with no runner
requirement. See roadmap for remaining caller audit and legacy boundaries.
R2.2 configuration maintenance accepted at 1e475f9 (47871172551):
15/15 BACKEND jobs passed. Do not remove historical callers or provenance inputs.

R2.2 capture inspection increment: extract the VU1 builder's capture
validation into the standalone backend and expose vu1-capture-plan.
Keep the same sorted filename/entry/FNV/full SHA-256 inventory, with
builder closing revalidation unchanged. Standalone and SDK CI required.

R3 first independent increment (after R2.2 capture reader): native
binary-accounting guest/native/coff-payload reuses the existing guest
ELF mapping and consolidates historical executable-section and COFF
payload accounting. Keep the Python oracle and callers until hosted
validation; diagnostic only. See roadmap for strict input bounds.

R2.2 VU1 capture inspection and R3.1 binary accounting accepted at 8a92f77
(47873462857), all 15 BACKEND jobs passed. R3.2 extracts the existing strict
patch inventory and PC parser into the shared backend, with standalone
function-ownership summary/query diagnostics and independent fixtures.
Existing patch admission callers use the same unchanged validation.

R3.2 shared function ownership accepted at c5b012d (47875655794), all 15
BACKEND jobs passed. R3.3 ports per-module emitted EE IR textual scan and
graph diagnostics from audit_ee_function_overlap.py; retain Python oracle
and higher-level audit until validated. No runtime semantics inferred.

R3.3 emitted IR diagnostics accepted at 94e9f15 (47878063643), 15/15
BACKEND jobs passed. R3.4 adds standalone ir-overlap coverage accounting
and closed shared-tail candidate enumeration using the shared scanner.
Keep the Python audit for discovery provenance, native object sizes,
ranked reports and independent differential testing. CI pending.

R3.4 overlap and shared tails accepted at 71d60ff (47881252538), 15/15
BACKEND jobs passed. R3.5 extends the overlap command with explicit
metadata, optional static source snapshot, ELF-bound historical ledger
and positive runtime log evidence; independent attribution parity tests.
Unbound logs are identified as such; no evidence recording or publication.

R3.5 discovery attribution accepted at da55dde (47883929672), all 15
BACKEND jobs passed. R3.6 adds flat complete object receipt accounting and
IR coverage joins, optional descriptive ELF/library accounting, hash and
inventory rechecks. Content-addressed storage is not supported by this
first diagnostic increment; existing cache verification is unchanged.

R3.6 flat object receipt audit accepted at 973920a (47885930718), all 15
BACKEND jobs passed. R3.7 reuses the existing matched-inventory verifier
for content-addressed paths, preserves logical names, and permits combined
discovery and object reporting. No new admission policy. CI pending.

R3.7 accepted at 74bf3b6 (47888214039), all 15 BACKEND jobs passed.
R3.8 adds explicit bounded --top=N rankings to overlap and object audit,
with unchanged aggregate counts and default report compatibility. Python
oracle comparisons, combined attribution and compacted parity fixtures.
CI pending. Next R3.9 runtime report/receipt reader inventory audit; retain
legacy callers and independent references until qualified.

R3.8 accepted at c656125 (47890706162), all 15 BACKEND jobs passed.
R3.9 first increment extracts the native stopped-report reader and
projection, shares exact-byte evidence hashing with runtime-observation
for historical report/provenance counters, and adds oracle/refusal fixtures.
CI pending. Keep timing/PPM/archive and M2 trace readers independent until
R4; audit remaining session and replay receipt consumers before removal.

R3.9 accepted at 2af6be8 (47892907964), all 15 BACKEND jobs passed.
R3 complete within implemented scope. R4.1 migrates the historical timing
record parser and sampled throughput calculation into runtime-timing,
reusing runtime-observation and exact-byte input evidence. CI pending.
Next R4.2 PPM/capture accounting and remaining archive/trace/profile audit;
retain independent Python evidence tools. No retail performance claim.

R4.1 accepted at 128767e (47895149407), all 15 BACKEND jobs passed.
R4.2 adds runtime-capture: shared timing and canonical P6 RGB8 receipts,
raw report consistency, optional independent display capture and aspect
markers (including ultrawide). Python differential/refusal fixtures.
CI pending. Next R4.3 archive-based runtime observation via the existing
optional libarchive target, without weakening recovery archive rules.

R4.2 accepted at 861a8f2 (47897525848), all 15 BACKEND jobs passed.
R4.3 runtime-archive uses optional libarchive ZIP central-directory
reader, full entry reads, fixed evidence staging and shared capture
analysis with expected archive digest. Independent ZIP differential and
refusal fixtures. CI pending. Next R4.4 EE PC profile/owner attribution.

R4.3 accepted at 9426e02 (47909238640), all 15 BACKEND jobs passed after
Actions recovery. R4.4 first increment ee-pc-profile ports historical
inclusive native boundary accounting, metadata-order candidate owner
attribution, count identity and ranked rows; flags ambiguous/unresolved
ownership. Independent Python pure-analysis differential fixtures. CI
pending. Next R4.4 paired aggregation or R4.5 worker profile audit; retain
experiment orchestration and provenance gates.

R4.4 first increment accepted at 485ab02 (47911467902), all 15 BACKEND
jobs passed. R4.4 paired aggregation reuses checked raw profiles, joins
candidate owners with zero for missing arms, ranks overflow-safe means,
reports count identity agreement and retains both evidence summaries.
Independent aggregate differential fixtures. CI pending. Next R4.5
packed VU1 worker comparison; preserve experiment authentication.

R4.4 paired aggregation accepted at 37cfde9 (47914145699), all 15
BACKEND jobs passed. R4.5 worker comparison ports registration-slot
accounting, rates and original P8 target gates (explicit packed-p8 mode),
with general slots mode for unrelated profiles and independent Python
fixtures. CI pending. Next R4.6 trace comparisons; retain matched replay
and experiment authentication.

R4.5 accepted at 1be0b19 (47916090785), all 15 BACKEND jobs passed.
R4.6 first increment adds m2-dispatch-trace: native last-record-per-
ordinal accounting, bounded PC/edge ranks, historical phases and event
annotations, optional catalogue evidence and exact input hashes. Python
differential fixtures. R4.6 CI pending. Next audit EE/VU0 trace comparators and
retain independent acceptance oracles.

R4.6 M2 analysis accepted at 23c3ba9 (47917938997), all 15 BACKEND jobs
passed. R4.6 EE instruction-order comparison adds bounded CSV/footer,
loop/terminal validation and explicitly labelled reference alignment;
no synthesized cycles. Independent Python differential fixtures. CI
pending. Next VU0 architectural trace comparison, then R5 tooling audit.

R4.6 EE instruction trace accepted at d5dc2f4 (47920095755), all 15
BACKEND jobs passed. Both submodules unchanged. Native vu0-trace-compare
adds streaming bounded JSONL comparison with exact architectural field
and register/lane diagnostics, program and initial-state identity checks,
full mismatch counts and 100 retained messages. Independent Python oracle
and existing PCSX2 workflow remain unchanged. CI pending. Next R4
acceptance review and R5 build/developer caller audit.

VU0 CI at 78e75af (47922390688) passed 13/15; both SDK builds and all
shards/aggregates passed. Standalone Linux refused historical numeric
m_bit=0; Windows refused the hosted short TEMP alias before parsing.
Support only boolean or binary integer m_bit with equivalent comparison
(including initial state), and resolve fixture TEMP paths. Keep all
ordinary-path and digest protections. Corrected CI pending.

R5.1 independent implementation: read-only LLVM 22 SDK verify-ir for an
explicit textual IR file or flat directory. Reuses the LLVM verifier,
ordinary-path digests and existing native emitter fixture. No object
emission, retargeting, cache changes or runtime admission. Keep historical
verify_ir.py unchanged for independent emission, C23 and provenance.
R4 VU0 acceptance still requires corrected CI. R5.1 CI pending.

R4 accepted: corrected VU0 comparison at adccef9 (47924055329), all 15
BACKEND jobs passed. R4 includes timing, PPM/capture, archive, individual
and paired EE PC, worker, M2 dispatch, EE instruction and VU0 trace tools.
Retain historical experiment authentication, independent trace oracles,
provenance, and cycle/retail qualification responsibilities. Diagnostic
migrations do not establish runtime speedups. R5.1 at 5935054 now in CI.
R5.2 independent artifact-inventory all|ir uses existing ordinary-path and
parallel digest checks, recursive inventory and exact closing rechecks.
Keep C23 audit/build orchestration independent. CI pending.

R5.1 accepted at 5935054 (47925947720), all 15 BACKEND jobs passed.
R5.2 now on branch at 7f141e5, BACKEND 47927838031 pending.
R5.3 adds verify-artifact-inventory with caller-supplied receipt SHA-256,
strict complete comparison and read-only refusal fixtures; no admission.
R6 preliminary caller audit found legacy batch/patch/ROM0 paths still
executing Python, independent launcher/LLVM-to-C/PCSX2 oracles, and five
production provenance inputs. No file removals justified by the current
scope. See roadmap for exact caller families and required retirement gates.
