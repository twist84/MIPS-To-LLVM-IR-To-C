# C++23 structural cleanup

Baseline: main 6cb1b5f after PR #206. Prior native Python migration is accepted.
This is behaviour-preserving cleanup of parent-owned C++ code, not changes
to guest execution or a blanket rewrite. Keep C++23, Allman, snake_case,
c_/s_/m_ naming, warnings as errors, and existing dependencies.

## Roadmap

| Stage | Scope |
| --- | --- |
| C1 | Split oversized backend translation units by responsibility |
| C2 | Consolidate duplicated utilities and private interfaces without changing semantics |
| C3 | Simplify CLI dispatch and typed argument handling; preserve protocol/output |
| C4 | Separate launcher UI, session state, platform/process and viewport concerns |
| C5 | Review common IR lifting and LLVM-to-C structure independently |
| C6 | Audit R5900 and R3000A at pinned revisions; separate submodule changes/PRs |
| C7 | Remove only demonstrably unused interfaces/dead code and redundant dependencies |
| C8 | Final validation, docs and acceptance |

Parent inventory at baseline: native_activation.cpp 309324 bytes / about 5498
lines; launcher/main.cpp 119189 bytes; direct.cpp 84387 bytes;
c_backend.cpp 81594 bytes; inventory.cpp 72480 bytes;
native_emit_main.cpp 55547 bytes; session.cpp 51090 bytes.
File sizes are triage, not a complexity or quality metric. Preserve existing
public signatures, JSON schemas, CLI output, error behaviour, source identities,
locks, authentication and guest ABI/order; no guest IR or cache format changes.

## C1.1 — Separate generation selection and disc preparation

Move selection/authentication and active pointer publication into
native_selection.cpp. Move disc preparation/recovery and historical
inventory publication into native_preparation.cpp. Keep session execution,
patch handling and staged replacement in native_activation.cpp for now.
A source-private header provides common helper definitions and explicitly
documents internal cross-TU lock preconditions. No public header changes.
Function bodies are mechanically moved, not redesigned; CMake lists the
new translation units. Validate existing BACKEND Linux/Windows builds,
all native fixture shards and differential tests. No new performance claim.

## C1.2 — Separate staged AOT replacement linking

Move link_staged_miss and its locked implementation out of activation into
native_replacement.cpp. Preserve the exact prefix type, argument defaults
at the private declaration, all checks, progress messages, cleanup and
public wrapper lock acquisition order. The activation supervisor calls the
same helper under its existing locks. No public API, JSON or guest changes.
C1.2 is queued behind C1.1 CI.

C1.1 accepted: a5d7d16, [BACKEND 47932892528](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47932892528), 15/15 actual jobs passed.

## C1.3 — Isolate executable patch certification

Move the complete patch projection/certification section (including
file-backed word mapping, guarded tables, immediate/boot/sparse replacement
eligibility, structural rewrite, trampoline/wrapper and ownership checks)
into native_patch_certification.cpp. Preserve body tokens and static
assertions; expose only required private types and functions through
native_patch_detail.h. Keep patch cache/lowering/linking and execution
supervision in activation for the next independent split. No changes to
certificate rules, patch eligibility, receipt or guest ABI. C1.3 requires
BACKEND validation after C1.2 acceptance.

## C1.4 — Separate patch compilation and stage management

Move raw lift cache and paired lowering, live ownership/plan construction,
patch stage cache receipt/restore/publication and code linking into
native_patch_compilation.cpp. Keep internal helpers private and declare
only existing cross-TU dependencies in native_patch_compilation.h.
Verify body tokens unchanged aside from linkage/default argument placement.
Keep every path check, cache identity, receipt, progress message, lock
lifetime and certification call intact. No new public interfaces. Queued
behind C1.3, with BACKEND validation required.

## C1.5 — Separate Direct Boot/Game orchestration

Move run_direct_preparation verbatim into native_direct_session.cpp.
The existing public API remains unchanged. Keep Direct planning and build
selection, preparation, link-only output, expansion passes, replay,
IOP catalogue evidence, session receipts and publication order identical.
The remaining activation translation unit owns run_active_generation only.
Further decomposition of that function requires explicit lifetime and
state-boundary review, not merely relocating its captured lambdas.
BACKEND validation required after C1.4 acceptance.

## C1.6 — Decompose active-session validation helpers

Extract five local lambda bodies as private named functions with explicit
inputs: overlay validation, fresh live-control file publication, live
acknowledgement collection, original ELF discovery record validation and
journal reading. Keep callback adapters at the original invocation sites
and preserve reference lifetimes; only acknowledgement collection mutates
caller-provided acknowledgement state. No runner or lock ownership moves.
Preserve exact validation conditions, refusal messages and write sequence.
Validate BACKEND after C1.5.

## C1.7 — Separate stopped-session append publication

Extract replacement chain verification and persistent append publication
from run_active_generation. Preserve the original stopped-session guards,
ordered log acknowledgement checks, artifact copies, guest-only append,
known-inventory snapshot, receipt write and authenticated activation order.
Keep the log lifetime inside publication and both locks in the caller.
No new public API or validation policy. BACKEND after C1.6 acceptance.

## C1.8 — Separate session admission and patch selection

Extract pre-lock request validation (bridge/runner authentication, bounded
limits and fresh session paths), typed Direct/replay plan checks, and
combined patch/toggle selection into private functions returning typed
aggregates. Keep shared IR and active pointer locks in the caller, and
preserve deferred preparation and fresh generation authentication between
the original stages. No admission policy changes. BACKEND required after C1.7.

### Combined validation checkpoint

At maintainer request, advance C1.6–C1.8 together with the aggregate return
move cleanup rather than waiting for individual intermediate runs. C1.5
was still in CI at the checkpoint; the combined HEAD must pass BACKEND
before acceptance. Avoid copies of the patch image, JSON plans and paths
by moving the local values into the returned result aggregates. Callers
retain const structured bindings. C1.1–C1.4 acceptance is unchanged.

C1.5–C1.8 and the aggregate move cleanup collectively accepted at
`04574e76ce96b07a7681081da4adc21af1bc5335`:
[BACKEND 47941109657](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47941109657),
15/15 actual jobs passed, including all Windows and Linux fixture shards.
This is combined acceptance, not separate intermediate acceptance.

## C1.9a — Separate cache-miss protocol and discovery journal publication

Extract request parsing, response publication and acknowledged journal
replacement into private named helpers. Keep request absence detection,
sequence and PC validation, exact input digest recheck, temporary file
publication and output order unchanged. Journal replacement retains the
original staging/cleanup and Windows/Linux rename semantics; the caller
still owns both locks and acknowledgement ordering. The poll callback
retains the ordinary/AOT compilation branches. No new public interface,
cache schema or test expectations. BACKEND validation required.

## C1.9b — Separate staged AOT miss handling

Extract sibling lookup, bounded miss staging, replacement linking and
cumulative prefix authentication into a private helper. The poll callback
keeps request ordering, budget decisions, response publication and counters.
Use the existing ordered replacement chain as the sole retained receipt
and digest source; the final session receipt still contains the latest
replacement or null when no replacement was admitted. Preserve lock ownership,
provenance anchors, output and all existing refusal conditions. BACKEND
validation required; do not claim retail qualification.

## C1.9c — Separate ordinary ORC miss preparation and retained lift publication

Move the ordinary lift cache key/existence checks, acknowledged retained
lift publication and request preparation into private named helpers. A
session-local typed progress record owns pending admission, timing and
cache hit/miss counters. The original synchronous input validator stays
in the caller and runs at the same two points; no type-erased callback or
new ownership is introduced. Preserve evidence, dispatch filtering,
plan bytes, acknowledgement gating, counters and all artifact guards.
BACKEND validation required.

## C1.9d — Separate ordinary ORC acknowledgement collection

Extract acknowledgement authentication, journal update, retained lift
publication, admitted block tracking and pending reset into one private
function. Keep the synchronous validator and collection call sites in the
supervisor, maintaining runner, guard and lock lifetimes. No protocol,
receipt, source identity or refusal policy changes. Validate C1.9a–d as a
combined BACKEND batch; no intermediate validation claim.

C1.9a–d collectively accepted at `49137d244544eb7af453c036b2c9f8b234aaba0a`:
[BACKEND 47942734390](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47942734390),
15/15 actual jobs passed, including every Windows and Linux fixture shard.
No separate intermediate acceptance is claimed.

## C1.9e — Separate ordinary discovery initialisation

Separate the immutable artifact guard acquisition, original/patch ownership
reservation and authenticated journal initialisation into private helpers.
Use typed aggregates for guard ownership, block reservations and journal
state; keep the ELF image and mapping in the caller and hold the guards
through final receipt publication under the existing locks. Preserve all
checks, initialisation order, cache keys, counters and receipt fields.
BACKEND validation required.

## C1.9f — Separate stopped-session patch/cache finalisation

Extract closing patch reauthentication, generation revalidation and cache
publication, and final receipt writing. Keep the same stopped-run sequence:
collect acknowledgements, authenticate patch and overlay/object-cache state,
validate sources and closing generation, publish caches, verify replacement
chain and report, publish append, hash log and publish the final receipt.
The existing locks, guard lifetime, stage flags, stop classification and
callback invocation remain unchanged. No receipt changes. BACKEND required.

## C1.9g — Separate native session admission translation unit

Move the three existing typed admission helpers and result aggregates into
source-private native_session_admission.h/.cpp. The request validation,
Direct/replay plan authentication and patch selection bodies remain unchanged.
Call sites and lock acquisition order stay in native_activation.cpp. The
new translation unit is part of ps2_backend_llvm; no installed headers,
public API, guest behaviour, dependencies or test expectations change.
BACKEND validation required.

## C1.9h — Separate discovery protocol and authenticated state

Move the non-template cache-miss protocol, journal and retained lift helpers,
artifact guards, initial ownership/journal authentication and staged AOT miss
helper into private native_session_discovery.h/.cpp. The two ordinary miss
helpers that use the caller's synchronous validator remain in activation;
no type erasure or new callback lifetime is introduced. Keep both lock
ownership and all poll call sites in the supervisor. Add the new TU to
ps2_backend_llvm. No public header or schema changes. BACKEND required.

## C1.9i — Separate native session finalisation translation unit

Move closing generation/cache verification, final receipt writing, replacement
chain validation and persistent append publication to source-private
native_session_finalisation.h/.cpp. Keep the stopped-session patch validator
in activation because it uses the existing synchronous caller closure.
Explicitly declare the discovery record validator used across the discovery
boundary. Preserve all bodies, lock ownership, publication sequence and
existing output. BACKEND validation required.

## C1.9j — Separate runner request construction and ORC object cache setup

Use the existing typed process request for initial arguments and paths.
Separate ORC object cache identity creation, environment configuration and
closing authentication into private named helpers with one typed cache record.
Keep environment setup and object cache creation at the original call sites,
including the original bridge digest and namespace checks. Remove only
unused using declarations left after the preceding extractions. No change
to runner arguments, environment, cache identity or output. BACKEND required.

C1.9e–j collectively accepted at `859d367d135ac84444732b47e8a6fdc8e7f068ef`:
[BACKEND 47944495519](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47944495519),
15/15 actual jobs passed. No separate intermediate acceptance is claimed.

## C1.9k — Separate authenticated patch-session preparation

Move patch plan writing, stage lookup/linking, opening generation recheck,
full-pair ownership validation and combined RAM authentication to a private
native_session_patch translation unit. Return the existing stage state in a
typed aggregate without copying its raw lift inventory. Keep generation locks,
request ownership and the combined-RAM validator's later call sites in the
supervisor. Preserve all admission gates, argument order, cache identities,
receipt fields and failure messages. BACKEND validation required.

## C1.9l — Separate scheduled and live patch control preparation

Move overlay authentication, scheduled toggle validation, live control
publication and acknowledgement collection to native_session_patch.cpp.
Use a typed live control record for the existing paths, hashes, status and
acknowledgements. Keep callback registration and process lifetime in the
supervisor; retain existing plan bytes, atomic writes, sequence checks,
mask checks, runner arguments, order and receipt fields. BACKEND required.

C1.9k–l collectively accepted at `2241684f13a2d29db349496af5f7ef6d6244e28c`:
[BACKEND 48018175878](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48018175878),
15/15 actual jobs passed, including every Windows and Linux fixture shard.
No separate intermediate acceptance is claimed.

## C1.10a — Separate Direct diagnostic output publication

Move the existing output identity checks, reserved diagnostic policy and
locked publication/retirement transaction into direct_outputs.cpp. Keep
Direct session planning as a consumer of the same source-private diagnostic
helpers; share the existing preferred UTF-8 path spelling helpers without
changing their semantics. The public output publication signature, lock,
Windows/POSIX atomic replacement, sidecar naming and backup policy remain
unchanged. No launcher/CLI behaviour changes. BACKEND required.

## C1.10b — Separate Direct option catalogue

Move the immutable Direct descriptors, option tables and tool lookup into
private direct_options.cpp. Share descriptor types and exact legacy tool
names through direct_detail.h; all parsing, defaults and settings consumers
use the same ordered tables. No option strings, defaults, ordering, help
text or public interfaces change. BACKEND required.

## C1.11a — Separate historical IR backup inventory and staging

Move the recovery allowlist, backup enumeration, plan/verify, copy and staging
transaction into inventory_backup.cpp. The original filesystem authentication
functions remain implemented once in inventory.cpp, declared in the private
inventory_detail.h for both consumers. Preserve all reparse-point and ancestor
checks, freshness, filtering, receipt verification, cleanup and refusal
messages. No change to public inventory signatures or recovery authority.
BACKEND validation required.

## C1.11b — Separate matched module and generation inventory verification

Move matched module path/scope and hash-map helpers together with the
shared/local module resolver and matched generation verification into
inventory_matched.cpp. Reuse the existing private filesystem authentication
functions and public digest functions. Preserve content-addressed paths,
SHA-256 identity, ownership/size checks, all receipt rechecks and public
signatures. No change in verification authority or schema. BACKEND required.

## C1.11c — Separate incremental inventory proof storage

Move the complete c_incremental_inventory implementation, its private
state, DPAPI proof persistence and bounded parallel verification into
inventory_incremental.cpp. Retain the original individual file guard and
NTFS journal observation in inventory.cpp. Share filesystem checks via the
private inventory detail interface. No proof identity, checkpoint policy,
worker count, exception behaviour, trust or publication change. BACKEND
validation required on Windows and Linux.

## C1.10c — Separate Direct argument encoding and settings adaptation

Keep option catalogue, defaults, legacy settings adaptation, help and
argument transport together in direct_options.cpp. Direct execution and
planning call the same private UTF-8 line splitting, packed-field, control
validation and transport functions. Preserve Unicode whitespace handling,
argument byte order, limits, all help text and legacy migration semantics.
This is a responsibility split, not an argument protocol redesign. BACKEND required.

C1.10a–c/C1.11a–c collectively accepted at `2cba50a14b69c9396dbb9b3da188a97b18a632fa`:
[BACKEND 48019763169](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48019763169),
15/15 actual jobs passed, including every Windows and Linux fixture shard.
No separate intermediate acceptance is claimed.

## C1.10d — Separate Direct preparation planning

Move Direct preparation argument interpretation, bounded numeric and input
path checks, authenticated IRX list reading and preparation plan construction
into direct_preparation.cpp. Keep runner invocation, session projection and
process execution in direct.cpp. Preserve the option catalogue, exact plan
fields, input authentication, argument ordering, defaults and errors.
BACKEND validation required.

## C1.11d — Separate individual file authentication

Move the existing platform SHA-256 provider, regular-file hashing, immutable
file handle guard, NTFS journal observations and incremental single-file
verification into inventory_file.cpp. Keep directory observation, manifest
reading and ordered batch digest orchestration in inventory.cpp. Use the
same private filesystem checks and keep file, guarded-handle and receipt
hashing on the same provider through inventory_hash.h. The inline provider
constructor retains one process-wide function-local static provider. No changes to handle lifetime, USN fallback, bytes hashed, expected
identity, error handling or public interfaces. BACKEND validation required.

## C1.12a — Separate authenticated patch-stage cache

Move patch cache keys, directory validation, receipt rebasing, artifact
inventory checks, staged restore and publication into native_patch_stage.cpp.
Use the existing private compilation interface and shared certification
helpers. Keep exactly the same cache schemas, keys, file and provenance
checks, restoration/publication order and cleanup. Raw lifts and code
compilation retain their original implementation. BACKEND required.

## C1.12b — Separate live patch ownership and group planning

Move the authenticated live owner inventory/plan parser, group membership
and immediate-write eligibility checks, group plan encoding and catalogue
field encoding into native_patch_live.cpp. Preserve the same owner/word
sets, membership and refusal rules, plan bytes and bounds. Existing private
interface and callers remain unchanged. BACKEND required.

## C1.12c — Separate raw and paired patch lifts

Move individual paired/ordinary lift execution, raw-lift authentication and
publication, instruction-occurrence validation and its retail regression
static assertions into native_patch_lift.cpp. Compilation retains pair
selection and linking; the existing private interfaces preserve all caller
behaviour, budgets, cache identity, provenance checks and error handling.
BACKEND validation required.

## C1.13 — Separate typed replay request decoding

Move native replay JSON request decoding and P40 preset projection into
session_request.cpp. Share the existing UTF-8 conversion, ASCII trimming
and membership predicates through source-private session_detail.h. Session
planning and presentation validation remain in session.cpp. Preserve all
settings, accepted values, numeric bounds, path checks, errors and defaults.
No public interface or request format change. BACKEND validation required.

## C1.14 — Separate sparse patch ownership certification

Move direct jump and injected instruction predicates, wrapper and trampoline
certificates, split-record checks and sparse owner admission into
native_patch_ownership.cpp. The existing straight-replacement predicate
is declared once in the private patch detail interface and implemented in
native_patch_certification.cpp. Preserve all certificate bodies, ownership
sets, diagnostics and refusal policy. BACKEND validation required.

C1.10d/C1.11d/C1.12a–c/C1.13–14 collectively accepted at `6887d1d9cdfcd7e75699ee393fae6b4ddf1751d9`:
[BACKEND 48021528346](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48021528346),
15/15 actual jobs passed, including every Windows and Linux fixture shard.
No separate intermediate acceptance is claimed.

## C1 acceptance

C1 is complete within the scoped backend decomposition. Activation, Direct,
inventory, patch compilation/certification and replay decoding have separate
responsibilities. CLI dispatch, launcher structure and common IR lifting remain
in C3–C5. Remaining coherent linking/session orchestration is not split merely
to reduce line counts. All ten combined or individual BACKEND acceptance runs
passed their 15 actual jobs (150 jobs total). This is fixture/build acceptance,
not new retail qualification or a performance claim.

## C2 preliminary utility review

Source review at the C1.14 candidate identifies the first bounded utility
consolidations. The runtime_error-based require predicate is identical in
native_activation_detail.h, inventory.cpp, provenance.cpp, process.cpp,
live_miss.cpp, append_publication.cpp and link_plan.cpp. Consolidate only
exactly equivalent implementations; preserve each diagnostic string.

Path encoding requires separate policies: native u8string in activation,
session and live miss; generic_u8string in provenance, link plans and append
publication; preferred separators in Direct. Do not replace these with a
single implicit spelling policy. Checked decoders reject empty/NUL inputs
with different diagnostics; preserve those checks and messages at each
caller. Session decoding currently constructs the UTF-8 string byte by byte;
review equivalence independently before consolidation. Digest validation
and directory checks also have distinct admission rules and must not be
merged merely because names match. C2 follows accepted C1 validation.

## C2.1 — Consolidate equivalent validation predicates

Four commits replace 29 exactly equivalent runtime_error-based require
implementations with one source-private backend_detail.h implementation.
Retain the caller namespace imports, exception type, condition and message.
The distinct string_view predicate is unchanged. No public API changes.
BACKEND validation required.

## C2.2a–b — Explicit UTF-8 path spelling policies

Ten existing encoders delegate to backend_path_detail.h with explicit native,
generic or preferred separator semantics. Compare original conversion bodies
before replacement; preserve native/generic/preferred byte spelling, existing
caller names and path argument validation. The preferred-path wrapper moves
its already-owned path into the helper. The different iterator-based encoders
and checked/unchecked decoders are reserved for a separate review. No receipt,
cache identity or path normalisation change. BACKEND validation required.

C2.1/C2.2a–b collectively accepted at `4960ee13dd7f5b1a43f0d05d40b0a12afa99640d`:
[BACKEND 48023127949](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48023127949),
15/15 actual jobs passed, including all Windows/Linux fixture shards.
No separate intermediate acceptance is claimed.

## C2.3a–b — Share exact UTF-8 path decoding

Ten conversion sites in backend implementation files and private headers,
and three CLI conversion sites now delegate to the source-private
path_from_utf8 helper. The exact existing byte-counted char8_t conversion
is retained. Checked callers keep their existing empty/NUL checks,
exception messages and check ordering; unchecked callers remain unchecked
at the conversion boundary. Byte-iteration decoders remain unchanged
pending independent review. No path normalization or admission changes.
Combined BACKEND validation required.

C2.3a–b collectively accepted at `446fb7fc35d880cfde5849298da09cd016fd9026`:
[BACKEND 48024816597](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48024816597),
15/15 actual jobs passed, including all Windows/Linux fixture shards.
No separate intermediate acceptance is claimed.

## C2.3c–e — Complete bounded path conversion consolidation

Share one remaining checked decoder and exact native encoder. Reuse the
existing unsigned-byte loop to construct char8_t objects rather than reading
char storage through char8_t pointers. Session and provenance byte loops
delegate to this implementation; provenance continues to check its inputs
in the original order. Nine iterator-based encoders delegate to the existing
native/generic helpers: C++23 integral conversion preserves the byte
representation on supported hosts. Preserve caller-specific validation,
separator spelling, and existing filesystem conversion exceptions. Leave
direct char8_t processing, non-owning views and CLI-specific parsing alone.

## C2.4a–b — ASCII trimming and private utility fixtures

Four equivalent trim bodies share exactly the six ASCII whitespace
characters. Preserve PNACH Unicode trimming, extended SYSTEM.CNF whitespace
and one-sided timing trimming. The independent C++23 CTest fixture checks
Unicode, embedded zero, non-terminated views, separator spelling and ASCII
boundaries. The initial fixture at b1f8960d passed standalone GCC 14 and
Clang 17 Linux builds/runs with -O2, warnings-as-errors and both signed
and unsigned char. Source blobs matched the remote commit. This does not
establish full backend or Windows acceptance.

## C2.5a — Equivalent filesystem predicates

Four lexical containment implementations and five presence/absence check
sites share private helpers. Preserve short-circuit ordering and exact
caller arguments. Lexical containment is not a filesystem security proof.
The ordinary presence predicate includes dangling symlinks; stricter
inventory reparse-point, ordinary file, and canonical-directory admission
are intentionally unchanged. Extend the utility fixture with lexical
equality, descendant, ancestor, sibling-prefix and mixed-path boundaries.

## C2.6a — Equivalent JSON receipt writers

Five existing wrappers delegate to one indented JSON writer. Keep binary
stream mode, indentation, final newline, explicit close and original error
messages. Freshness checks remain at their original sites; transaction,
locking and publication order are unchanged. Inline transactional writers
remain separate for lifetime review.

The combined C2.3c–e/C2.4a–b/C2.5a/C2.6a batch requires BACKEND validation.
No public API, guest semantics, new dependencies or submodule changes.
Membership audit found the existing session membership helper already
shared, and ordinary container searches need no generic wrapper.

C2.3c–e/C2.4a–b/C2.5a/C2.6a collectively accepted at
`e37b282a838acbf3e321a65a103a137c9e0ed61f`:
[BACKEND 48026868604](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48026868604),
15/15 actual jobs passed, including every Windows/Linux fixture shard.
No separate intermediate acceptance is claimed.

## C2.6b — Explicitly closed transactional receipt writes

Fourteen inline binary open/write/close/check sequences across eight
translation units now reuse the indented JSON writer. All prior streams
were explicitly closed and checked before subsequent actions; no open
handle or guard moves across a publication boundary. Keep freshness,
staging paths, hard links, renames, cleanup and verification at the original
sites. Receipt bytes and diagnostic messages are unchanged.

## C2.7a–c — Digest and authenticated diagnostic input reuse

Four identical one-shot text digest implementations and the existing
native patch byte helper use source-private SHA-256 primitives; the
replacement merged-map digest shares the text helper. Preserve canonical
JSON and existing streaming SHA-256 and file admission implementations.

Eight diagnostic input readers share the existing initial regular-file
digest, bounded byte read, size/hash comparison and owned byte snapshot.
Keep format admission, caller-specific error messages, lifetime of text
views and every closing digest recheck. Move the owned digest string
instead of copying it. Do not treat a diagnostic snapshot as native
generation admission or a substitute for a publication lock. Extend the
private utility fixture with independently known SHA-256 digests of empty,
bounded ASCII and binary input containing zero and high bytes.

## C2.8a–b — Preserve existing typed session state

Pass the session-owned live control aggregate to acknowledgement collection
(nine arguments become two). Preserve reference capture, acknowledgement
sequence and receipt fields. Pass the existing const patch-stage aggregate
to cache finalisation (21 arguments become 17) and stopped patch
validation (15 become 12). The stopped validation calls the same combined
validation directly rather than accepting a callback for it. The live
callback remains in place. No state ownership, public interface,
admission, lock lifetime or publication change.

Combined C2.6b/C2.7a–c/C2.8a–b requires fresh BACKEND validation.
No intermediate acceptance or new retail/performance claim.

C2.6b/C2.7a–c/C2.8a–b collectively accepted at
`094d2d1204ffc67b5a40112ad4d7d1613ddec4be`:
[BACKEND 48028711894](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48028711894),
15/15 actual jobs passed, including every Windows/Linux fixture shard.
No separate intermediate acceptance is claimed.

## C2.8c–d — Borrow shared generation inputs and preserve patch selection

Four session-stage helpers reuse a source-private borrowed aggregate of
seven existing path references and the profile value. Construct it once
under the existing locks. Keep the caller's original ELF path and its
canonical executable ELF path explicit rather than hiding their distinct
uses in the aggregate. The aggregate neither owns paths nor certifies
authentication or locks. All references remain within the supervisor's
lifetime. No public API or file admission change.

Retain the existing const admitted patch selection through preparation
and stopped validation. The live-control producer uses named aggregate
members instead of destructuring unused acknowledgement fields. No copies
of patch images or receipts, and no callback, lock or publication reordering.

| Private interface | Before C2.8c–d | After |
| --- | ---: | ---: |
| prepare_session_patch_locked | 27 | 18 |
| stage_session_aot_miss | 20 | 13 |
| finalise_session_caches_locked | 17 | 10 |
| publish_session_append_locked | 17 | 10 |
| validate_stopped_patch_inputs | 12 | 10 |

## C2 exit criteria

The scoped duplicate utility and private interface audit is complete when
the final C2.8c–d batch passes BACKEND. Keep the independent private
utility fixture and original differential fixtures enabled. Preserve
distinct stronger inventory/reparse/canonical admission, streaming hashes,
Unicode and SYSTEM.CNF whitespace policies, direct char8_t processing,
caller-specific path checks and public interfaces. Do not wrap every
standard algorithm or gather unrelated flags into a catch-all context.
Remaining CLI argument conversion belongs to C3; broad public API and
component dependency review remain C4–C7. No separate intermediate
acceptance or retail/performance claim.

## C3 initial scope

Inventory all accepted native_emit_main.cpp command names and arities.
Start by extracting read-only NTFS diagnostic command bodies into private
handlers, retaining the existing argc/command guards and exception boundary.
Then separate emission/linking, preparation, and runtime session commands
in bounded groups. Preserve original command order and usage text,
numeric argument error distinctions, path and hash spelling, stdout/stderr,
streaming and exit status. Audit main.cpp and archive_main.cpp separately.
Keep Windows wmain and Unix main entry paths. No changes to protocol,
guest execution or existing public library signatures. Validate each
combined implementation batch with BACKEND.

C2.8c–d collectively accepted at `f9da4991e3219203c0285dbfdcdaa51069b5d360`:
[BACKEND 48031609841](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48031609841),
15/15 actual jobs passed. C2 is complete within scope.

## C3.1–7 — CLI handler decomposition and numeric domains

LLVM CLI: move 21 command bodies into diagnostic, emission, maintenance
and session translation units. Retain all 22 original command guards,
ordering, usage/catch and recursive configured-session adapter. Source
comparison matched each extracted body apart from indentation, before
subsequent typed-limit changes. Seven named numeric limit domains replace
26 numeric literals without changing the parser or its failure distinctions.
Extend the existing native emission fixture with help/arity/refusal and
Unicode diagnostic cases. Dispatcher: 922 to 196 lines.

Standalone CLI: move all 46 guarded command bodies plus the boot resolver
into four private translation units. Source comparison matches every moved
guarded body apart from indentation, all guards and their ordering, and the
entire original usage/arity/rank preamble. Preserve standalone narrow-byte
and Windows wide argument conversion, VU0-specific exit/error behaviour,
process supervision and output protocols. Dispatcher: 922 to 348 lines.
No public interface, guest IR, cache format or dependency changes.

Combined C3.1–7 requires fresh BACKEND validation. Next: archive CLI audit,
remaining typed parsing and CLI exit criteria. No new retail or performance
claim, nor individual intermediate acceptance.

C3.1–7 collectively accepted at `7244969b54ba19941ba7cc1829c73abd5ec91f0c`:
[BACKEND 48033579046](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48033579046),
15/15 actual jobs passed.

## C3.8–13 — Archive CLI, shared parsers and named session arguments

Separate archive recovery/create and runtime observation into private
translation units. Original operation bodies matched byte-for-byte after
extraction. Keep path registration, size/entry limits, extraction policies,
transactional cleanup, round-trip authentication, platform archive opening
and existing usage/exception behaviour. The archive dispatcher retains
its distinct generic UTF-8 spelling.

Share equivalent unsigned decimal and decimal/hexadecimal PC parsers,
preserving full-consumption/overflow checks and caller-specific messages.
Retain distinct native bounded, single-digit emission profile and rank
admission policies. Eight standalone positional-list collectors retain
their argument offsets, encoding and ordering. Private utility tests
exercise numeric limits, overflow, invalid characters, embedded NUL and
Unicode/empty arguments.

Direct and configured replay now share a source-private named aggregate
of fourteen borrowed native character arguments. Direct replay borrows
the original argv storage; the configured adapter borrows its local
filesystem paths, preserving the previous native spelling and tool
resolution/hash order. The synchronous handler retains all original
validation points and output mode choices. No synthetic argv arrays or
recursive dispatch. Extend the existing configured execution fixture with
refusal parity for invalid profile, worker and miss-budget inputs through
both streaming and non-streaming aliases.

## C3 exit criteria

C3 is scoped complete when the combined C3.8–13 batch passes BACKEND,
including standalone, archive, native CLI and configured replay fixtures.
Keep exact command names, arity gates, help and refusal distinctions,
platform entry points, existing protocol bytes and lock/validation order.
Do not invent a universal argument parser or change public APIs merely to
remove positional arguments. No new retail or performance claim.

Next C4: inventory launcher/session ownership and separate cohesive UI,
settings and process lifecycle responsibilities. Preserve embedding,
input routing, settings persistence and native backend transport. Scope
implementation and validation independently; do not start C4 acceptance
until C3 is accepted.

C3.8–13 collectively accepted at `2a57ef0740865fcfe15ace41c4c81609a19d0618`:
[BACKEND 48035538248](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48035538248),
15/15 actual jobs passed. C3 scoped complete.

## C4.1–2 — Launcher responsibility separation

Extract drawing, font lifetime, DPI rounding and hover helpers with the
same shared state for normal frames and modal resize repaints. Separate
47 launcher methods into lifecycle, settings, patch, Direct, view and
output translation units. Retain one launcher owner, original member
declaration order, and the template helper in the private class header.
All 47 moved bodies matched apart from indentation. Main function body
identical; main.cpp 2702 to 76 lines. No public interface, UI protocol,
rendering behavior, process/viewport ownership or dependency change.

Combined C4.1–2 requires BACKEND and GPU launcher validation. The GPU
opt-in workflow builds the unified native host and tests production
replay and launcher transport. Hosted acceptance does not qualify
interactive Windows rendering, focus, resizing or input behavior.
Next: process-completion handlers and narrower private interfaces.

C4.1–2 at `377a7453c4d1074299b3a6afe67fbe002eaffa10`:
[BACKEND 48037624129](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48037624129)
15/15 passed. [GPU 48037624109](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48037624109)
compiled the unified Windows production host but failed the production
source guard at `"launcher-catalogue"`. It still inspected only main.cpp.
Cold/warm production replay and launcher protocol acceptance remain pending.

## C4.3–7 — Process completion, typed state and CI guard

Separate the four process completion cases without changing poll priority
or state mutation order. Replace private Direct request and scrollbar
sentinels with scoped enums. Use named launch flags at the four call
sites. Group the ten contiguous output fields and two published
presentation fields, retaining defaults and member order.

Update the production source guard to inspect all launcher C++ sources
and headers except test translation units. All five forbidden markers
remain forbidden everywhere, and all six required native call markers
must remain in production implementation files. The existing cold/warm
replay, Python-disabled environment, Direct preview/launch and protocol
checks remain enabled. Run the source guard before the expensive Windows
build to expose future stale assumptions early. Default-branch code
search found no other direct references to relocated CLI/launcher source
files in test scripts; CMake source lists already updated. This is a
targeted audit, not proof that all future structural checks are covered.

Combined C4.1–7 requires fresh BACKEND and GPU validation; no full C4
acceptance or new Windows visual qualification yet.

C4.1–7 collectively accepted for hosted validation at
`d8b0c8462871779f84ed920827fe57e22ce21b8c`:
[BACKEND 48039402217](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48039402217)
15/15 actual jobs passed; [GPU 48039402317](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48039402317)
2/2 actual jobs passed. The corrected early source guard, unified
Windows production build, cold/warm native replay, launcher protocol and
transport checks all succeeded. Cumulative BACKEND: 285/285 actual jobs
across 19 successful runs.

## C4.8–13 — Private launcher interfaces and ownership

Narrow implementation-only includes to their owning translation units.
Share the identical native path UTF-8 encoder without importing backend
replay dependencies into the Direct view. Extract the Direct argument
settings codec preserving indexed slots, defaults, duplicates and empty
arguments, restore count and serialized byte limits. Extend the existing
protocol fixture with 256/257 argument and 8192/8193 byte boundaries,
malformed/missing slots and native Unicode path spelling.

Use a scoped enum for the eight tab identities; retain historical visual
ordering and runtime/diagnostic page mapping. Group the eleven contiguous
Direct fields in a private state aggregate, preserving member order and
defaults. Restrict font, DPI, input gate and hover storage to the UI
implementation; expose font/input queries, frame begin/end and hover
reset operations. Keep font lifetime and modal repaint ordering.

Source audit of all changed production files found no forbidden fallback
markers, all six native invocation markers retained, and no residual
external references to hidden UI globals or replaced Direct fields.
Existing recursive production guard and protocol target cover the changes;
no further workflow adjustment required.

Final scoped C4 batch requires fresh BACKEND and GPU validation. On success
record hosted C4 acceptance and proceed to C5 common IR lifting and
LLVM-to-C structural cleanup. Audit CI source assumptions and build
manifests for every subsequent source move. Retain existing guest/ABI,
protocol and provenance guarantees. Interactive Windows visual and
retail/performance qualification are not established by hosted tests.

## C5 — Source audit and initial decomposition

At the C4 candidate checkpoint the common IR lifter contains 977 source
lines, including instruction classification, simple and control-flow
lowering, textual runtime helpers, region dispatch and table generation.
The LLVM-to-C emitter contains 1848 source lines; emit_instruction spans
about 759 lines and combines control flow, vector/aggregate lowering,
calls/intrinsics, memory/GEP and scalar operations. Global memory layouts
and SSA aggregate representations are intentionally distinct.

C5.1 isolates the fixed C23 target ABI and arithmetic prelude into a
source-private emitter with no LLVM headers. The original stream insertion
sequence is unchanged; the existing differential fixture now additionally
checks the fixed prelude length and pre-refactor byte fingerprint. The
converter CMake target explicitly lists the new source. Audited C23,
R5900/R3000A, integration and native backend/launcher workflow definitions,
converter/backend CMake manifests, and the converter and IOP fixtures:
the C23 workflow directly compiles common/src/ir_lifter.cpp for its IOP
fixture, but does not directly compile c_backend.cpp. The common lifter
and submodule pins are unchanged in this batch.

Next independently scoped work: separate call/intrinsic emission and
memory/GEP from instruction dispatch, then scalar/vector lowering; review
private type/global emission boundaries without conflating SSA and memory
layouts; split common lifter helper templates and dispatch/table emission
only after auditing the direct IOP build and pinned submodule manifests.
Retain existing C23 differential, refusal, IOP registration and runtime
bundle tests; use baseline CPU and BACKEND gates where shared lifter
changes require them. C5.1 requires fresh C23 hosted validation; no
acceptance or performance improvement claimed.

C4.8–13 collectively accepted for hosted validation at `77699fee3f7747f4d17da591d3c680fbe62a1284`:
[BACKEND 48041427655](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48041427655)
15/15 actual jobs passed; [GPU 48041427670](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48041427670)
2/2 actual jobs passed, including the early recursive source guard, unified
Windows production host, cold/warm replay without executable Python
references, launcher protocol build and transport tests. Cumulative BACKEND:
300/300 jobs across 20 successful runs. C4 hosted scope is accepted;
interactive Windows visual and retail/performance validation remain separate.

C5.2 separates call/intrinsic emission from the instruction dispatcher.
The complete overflow, vector/integer intrinsic, direct and indirect call
body is moved without changing branch order, refusal text, attributes,
operand evaluation or generated expressions. No source path changed in
this increment; the C23 differential suite remains the validation gate.
C5.1–2 require combined C23 hosted acceptance after publication.

C5.3 separates load, store and GEP emission into private methods. Keep
DataLayout acquisition and dispatch order unchanged; preserve each
layout check, refusal, byte normalization, memcpy/memset and pointer
expression. All moved bodies roundtrip exactly apart from indentation.
No source relocation, manifest or fixture-path change in this batch.
Validate against the existing C23 scalar/vector memory, layout, GEP and
refusal differential fixtures; C5.3 is not yet hosted-validated.

C5.4 separates vector element extraction/insertion, shuffle, bitcast,
integer/binary32 conversions, and aggregate extraction/insertion into
private methods. Keep the original instruction dispatch order, the
shared scalar/vector conversion paths, poison/undef refinement, overflow
aggregate handling, layout/refusal checks and generated C expressions.
All eight original bodies roundtrip exactly apart from indentation;
the integer-to-float helper retains the same local opcode alias.
No source relocation or manifest/fixture path change. Existing C23
vector, floating, aggregate and refusal fixtures remain the gate.
C5.3–4 require fresh hosted validation after publication.

C5.5 separates integer/pointer comparison, select, integer casts and binary
arithmetic into four private methods. Preserve shared scalar/vector paths,
width and signedness handling, pointer refusal, opcode alias, narrowing,
shift/division helper selection and unsupported-opcode diagnostics. All
four original bodies roundtrip exactly apart from indentation. Dispatch
order and fallback remain unchanged. Instruction dispatcher is now
136 lines including trailing separation (previously 289).
No source relocation or manifest/fixture path change. Existing C23
arithmetic/vector/cast and refusal differentials remain required.
C5.3–5 require fresh hosted validation after publication.

C5.6 separates global and SSA type emission and their existing shared
scalar type/literal/layout/symbol utilities into source-private
c_type_emission.h/.cpp. The nine member bodies and thirteen helper bodies
are relocated without semantic edits; default argument for wide remains
at its declaration, and constructor initialization/order is unchanged.
Global memory layout and SSA wrappers remain distinct classes with their
original maps, numbering, assertions and refusal text. The public API and
module emission order are unchanged. CMake explicitly lists the new TU.
Audited C23 Linux/Windows build paths, Windows foundation input/object
scripts, foundation SDK script, converter/IOP/runtime fixtures and CPU,
integration and BACKEND workflows: none compiles c_backend.cpp directly.
The C23 direct common lifter compile remains unchanged for later work.
C5.3–6 need fresh C23 validation after publication; source checks alone
are not compiler or fixture acceptance.

C5.7a separates the fixed bootstrap runtime IR template and prefix
substitution into source-private ir_runtime_helpers.cpp/.h. The raw
IR and substitution loop are byte-identical to the original; both
monolithic and split calls retain their consumer prefix and placement.
No instruction or dispatcher logic changes. The common CMake target and
C23 direct IOP compile now include the new TU. The existing IOP discovery
shared-memory fixture reads the template from its new owner; no original
assertions are removed. The converter differential additionally checks
the emitted IOP helper bytes against the original 3635-byte FNV-1a
fingerprint 0xd7985a8595d42743 (normalizing stdout CRLF on Windows).
Pinned R5900 and R3000A CMake manifests link mips_ir_lifter rather than
compiling the common source directly; both standalone workflows use CMake.
R5900's MIPS_COMMON_SOURCE_DIR test now resolves the updated parent fixture.
Both submodule gitlinks and public headers are unchanged. Fresh C23,
R5900/R3000A baseline and BACKEND validation required as applicable.
No hosted candidate acceptance claimed. Next separate table/dispatcher
responsibilities and audit remaining instruction emitter boundaries.

C5.1–2 collectively accepted at `ee49ec8a3c5feed0ec62e29da4beeea26d88f74a`:
[C23 48043390044](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48043390044)
63/63 actual jobs passed; [BACKEND 48043390094](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48043390094)
15/15 actual jobs passed. Cumulative BACKEND 315/315 across 21 successful
runs. C5.3–7a published at `fbbca974f22121e21b2cfebf67d3aa792bf2173c`; fresh C23 and BACKEND
plus applicable baseline CPU validation pending. No intermediate acceptance claimed.

C5.7b separates module table emission and region dispatcher body into
source-private ir_module_dispatch.cpp/.h. The public table function,
region dispatcher body, name and integer-text helpers are unchanged.
Context offsets now have a single private inline constexpr definition;
existing values, ABI and symbol names are retained. Region validation,
ordered region lowering/declaration emission and output assignment remain
in the original lifter. The new dispatcher function appends after the
same declarations, preserving output ordering and fallback semantics.
Update common CMake and C23 direct IOP compiler source list. Pinned CPU
manifests continue linking mips_ir_lifter, and the shared-memory fixture
still reads ir_runtime_helpers.cpp; no other source-path edit identified.
Existing C23 split replay and table registration fixtures remain intact;
repeat the split lift and compare all four IR files byte-for-byte.
No public API or submodule changes. Candidate awaits compilation and
fresh relevant hosted validation. Next audit instruction emitter
responsibilities and remaining common/LLVM-to-C boundaries.

C5.7c moves instruction decoding/classification, simple instruction
lowering and control/delay-slot lowering into ir_instruction_emitter.cpp.
The private ir_instruction_emitter.h declares the same emitter state and
methods, with the existing small temporary/label generators inline.
The original lifter retains context emission, ownership checks, resume
state, budget transfer, entry/function and module orchestration. All
21 relocated/outlined method bodies (including the original one-line
immediate formatter) are preserved apart from indentation; constructor
member order and default argument remain unchanged. Instruction
classification, temporary allocation order, guest PC ownership, delay
slot execution, guard and budget behaviour are unchanged.
Update common CMake and C23 direct IOP source list; rechecked pinned
CPU target manifests and the existing helper-template source fixture.
Add repeated monolithic IOP IR byte comparison to the existing C23
fixture alongside C5.7b's four-file split comparison. No existing
assertion or public API change; no submodule changes. Candidate not
compiled or hosted-validated. Next review common emitter boundaries
and remaining LLVM-to-C orchestration for focused cleanup.

C5.8 isolates LLVM-to-C module type declaration, prototype emission and
function definition emission as three private orchestration functions.
The original traversal loops roundtrip after indentation changes; the
identical unused/supported-intrinsic declaration predicate is shared.
Retain verifier, module/layout refusal, prelude, global construction,
type/prototype/global/definition output ordering, per-function exception
context, and final transactional output assignment. Restrict the common
private emitter's PC ownership/iteration/read methods to its private
section (only constructor and emit_function needed externally).
Add byte-for-byte repeated IOP C conversion in the existing differential
fixture. Existing assertions unchanged. No TU relocation or CMake/CI
source-list changes needed; existing converter and common lifter CMake
and direct IOP source entries audited. Both gitlinks unchanged.
No candidate compile or hosted acceptance claimed. C5 acceptance needs
all queued work published and validated before C6 submodule changes.

C5.9 acceptance preparation: extend the existing common IOP fixture with
an optional --r3000a target selector, preserving default invocations.
Assert that monolithic IR and all four split/table IR files match across
target modes after only their documented target label/prefix substitution.
This directly covers the second consumer of the shared lifter without
adding a new test dependency or changing production code. Existing
execution, determinism and ABI assertions remain intact. The fixture is
already linked to mips_ir_lifter and C23 already invokes it; no new build
source or CI path changes needed. New assertions await hosted execution.

## C6 — Preliminary pinned-source inventory (no implementation yet)

R5900 pin f1766b9ce3851f1471fb4dfb36668c4c5d3600aa: 194 C++ source/header
files under src, 356 C++ files/headers repository-wide (recursive tree
not truncated). Largest implementation files by bytes: runner 642241,
LLVM module_builder 331897, WebGPU GS gpu 176662, ee_vu0 119292,
ee_vu1_ir 106580. These are audit priorities, not automatic split targets;
read actual responsibilities, private interfaces, ownership, fixtures,
and build constraints before proposing bounded changes. Separate runner,
lowering and runtime/device changes; require corresponding regression
and differential suites. The IOP adapter is already a thin forwarding
wrapper over all three common lifter entry points.
R3000A pin b9133c7cd7ab4685ccc1c3c8e6f9cf011b708a4c: two implementation
files and two public headers. The 783-byte lifter adapter forwards all
three entry points; the 2699-byte CLI validates inputs and emits IR.
No decomposition target justified from these two implementations alone.
Both CPU manifests link mips_ir_lifter and standalone builds use CMake.
Do not create CPU branches, modify submodules or move gitlinks until C5
has been published and accepted. Then audit R5900 responsibilities in
small independently validated batches; inspect the R3000A public ABI and
CLI contract before deciding whether any R3000A change is justified.

## C5.3–7a accepted; C5 final validation and C6 audit

At fbbca974f22121e21b2cfebf67d3aa792bf2173c the following workflows
completed successfully: C23 48046154305 (63/63), BACKEND 48046154299
(15/15), R5900 48046154370 (5 successful, 1 skipped), R3000A
48046154239 (2/2), integration 48046154242 (2/2). Total 87 successful
executed jobs, cumulative BACKEND 330/330 across 22 successful runs.
C5.7b–9 and AGENTS.md queue policy published by checked fast-forward
at 7df84e2b395cbcee24597aea13d6c81e363af00a. Fresh validation:
C23 48048634020, BACKEND 48048634060, R5900 48048634107,
R3000A 48048634050, integration 48048633944. C5 final acceptance pending.

### C6.0 — Read-only responsibility and dependency audit

Pinned R5900 sources:
- src/tools/ee_game_runner_main.cpp: 13,770 lines; main starts at
  line 1974 and spans almost 11,800 lines. Existing separate headers
  already cover host timers, idle skip, live JIT, patch protocols,
  pacing and other boundaries. Candidate first extraction: report
  serialization (write_report, GS/GIF/VIF diagnostic writers and their
  small dependencies), keeping identical schema, error handling,
  profiling scope and snapshot cadence. Inspect complete dependencies
  and call sites first. Do not move the scheduler, IRQ/DMA ordering,
  VU publication, guest context lifetimes or live cache activation
  in the initial batch.
- src/llvm/module_builder.cpp: 7,234 lines. Candidate first extraction:
  terminal IR text optimisation section (is_pure_binop_def and
  optimize_ir, approximately 220 lines) into a separate TU of ee_core.
  No optimiser algorithm, output byte, cache key or ABI change.
  Later review discrete existing member definitions: header/helper
  declarations, memory lowering, register tracking, MMI lowering,
  scalar specialisation, CFG and block orchestration. Keep existing
  private state and preserve exact IR and temporary numbering.
- CMake currently builds the runner from ee_game_runner_main.cpp and
  module_builder.cpp into ee_core. Preserve target names, target-wide
  options and host PGO/ThinLTO flags. Audit source inventory/provenance
  and every direct compiler or source-text fixture before splitting.
- Parent tests_r5900/tools/test_boot_session.py reads runner source to
  enforce guest RPC snapshot guards and diagnostic strings. If moving
  those functions, update fixture to check their actual implementation
  and call site; do not merely weaken/remove assertions.
- host_native_target.py inventories runtime compiler commands;
  host_opt_experiment.py and host_target_experiment.py authenticate
  runner and IOP kernel compile log evidence. Retain runner entry TU,
  and verify any new TUs have required options/provenance. Matching
  test_relaxed_runtime.py fixtures must remain meaningful.
- test_cache_recovery.py uses module_builder.cpp as a synthetic source
  identity key. Preserve its rejection checks. Actual native and
  legacy source inventory/provenance paths still require inspection
  before moving lowering code. Do not bypass invalidation or reuse
  stale IR because an extraction is intended to be semantic-neutral.
- R3000A public headers explicitly describe the bootstrap ABI, not a
  complete PS1 CPU contract. Both implementation files already have
  small focused responsibilities. No structural change justified
  presently; retain its public ABI, CLI and pins. Cross-target C5.9
  tests are not PS1 runtime qualification.

Only audit preparation in this batch. No CPU branch created, no
submodule source or gitlink changed. C6 implementation remains blocked
by C5 acceptance. First planned C6 change is the bounded text optimiser
extraction, after full provenance/build dependency audit, on a separate
R5900 branch/PR. Then review runner report extraction independently.
Use appropriate baseline and C23 tests plus host evidence as applicable;
do not assume all gated suites execute merely because a workflow exists.

### C6.1a — Guest lowering source provenance guard (parent preparation)

Native provenance.cpp fingerprint_tree and legacy run_game.py
ir_generation_inputs both recursively inventory .h/.hpp/.cpp files
under src/llvm, src/architecture, src/lift and src/elf, in addition to
their existing explicit inputs. Adding an optimiser translation unit
under src/llvm therefore changes the guest source inventory without
requiring a production fingerprint algorithm change. The host map
includes the compiler binary identity; source-only synthetic scans
with an unchanged compiler fixture should leave that map unchanged.
Strict source-map equality and existing legacy hash normalization
must remain intact. No migration exemption for a semantic-neutral
source extraction. Rebuild/re-authenticate against the changed source
inventory before using cached guest IR. Windows foundation receipts
authenticate revision and complete built-file hashes, not individual
source files; preserve the existing target outputs.

Extend ps2_backend/tests/test_provenance.py: use the existing native/
Python source-map differential to verify adding, modifying and
removing a proposed src/llvm/module_builder_optimize.cpp. Exercise
the existing cache verifier before and after publishing a fresh synthetic
matching source receipt. Explicitly assert that the old receipt cannot
be replaced across source identities; only remove it in the disposable
fixture before creating a fresh receipt. Include rejection with unchanged IR bytes
when the source map changes. Restore the original cache and receipt
and retain every original assertion. No production code or build
manifest change; existing BACKEND fixture target already runs the
test. Fresh BACKEND validation required; no test execution claimed
for this unpublished candidate. No CPU source/branch/gitlink changes
until final C5 acceptance.

## C5 final acceptance and C6.1b candidate

C5 accepted at 7df84e2b395cbcee24597aea13d6c81e363af00a:
C23 48048634020 (63/63), BACKEND 48048634060 (15/15),
R5900 48048634107 (5 successful, 1 skipped), R3000A 48048634050
(2/2), integration 48048633944 (2/2). Total 87 executed jobs
successful; cumulative BACKEND 345/345 across 23 runs.
C6.0 and C6.1a published at e43b13f86f1c65c453559aa69f20881481651097;
fresh BACKEND 48051326821 and baseline checks are pending.

C6.1b: prepare the R5900 optimiser extraction as an unpublished
direct descendant of the authenticated parent gitlink:
R5900 candidate 533f5dd8ef51008af5f519a20bf9882c6e03e797,
tree 80b54cfcccef8378f8da3e4555356581c33bc48c, base f1766b9ce3851f1471fb4dfb36668c4c5d3600aa.
Move the entire 224-line terminal text-optimiser section, including
is_pure_binop_def and module_builder::optimize_ir, byte-for-byte into
src/llvm/module_builder_optimize.cpp. Register it in ee_core; no
algorithm, public header, caller, runtime or emitted IR intent change.
Source roundtrip verified. Existing CMake-linked IR fixtures, standalone
build and source inventory cover the new TU; search of parent/submodule
compiler references found no direct compilation of module_builder.cpp.
The parent trace-helper optimiser fixture already checks named SSA and
LLVM verification at O0–O3; add repeat-lift byte parity at each level
without changing existing assertions. Require baseline R5900 fixture
and C23 representative IR validation against the actual new gitlink
once integration is authorised; BACKEND provenance must also pass.
Repeat-lift checks are determinism tests, not cross-revision equivalence.

R5900 main currently 5493a60a04d8483de0f90c64d47806e4b40bc755,
four commits behind the parent pin. Do not inadvertently include or
merge those four commits as part of a new structural PR. Resolve the
appropriate base branch and ancestry before publishing a separate
R5900 branch/PR. No CPU branch or gitlink moved in this queued batch;
both candidate source and parent test changes await validation.

### C6.2 — Runner report serialization candidate

Unpublished R5900 candidate 6afe9ea2c2882d6986082d13094b299f083ff35d,
tree 87701b67745e1cc24b432532f47eb19b347a01f1, direct descendant of
C6.1b 533f5dd8ef51008af5f519a20bf9882c6e03e797. Move report writers,
exit/cycle labels, report sample records and the existing host CRT
file-open helper to source-private ee_runner_report.cpp/.h and
ee_runner_host_file.h. Original writer and helper bodies checked for
byte-preserving relocation. Same 64-entry history, original format
strings, report call sites, profile stop/serialization ordering,
WebGPU compile guard, published counter reads and file error checks.
No scheduler, worker, timing, IRQ/DMA or guest ABI change intended.
Runner entry TU shrinks from 13,770 to 13,150 lines. CMake explicitly
adds report TU to ee_game_runner, inheriting its existing feature
defines, libraries and target-wide compilation options. Do not reuse
an old host PGO profile without validation; new TU/symbol identities
may require recapture. No new dependencies.

Parent source-text RPC guard remains in the original runner; existing
host compiler evidence checks still reference the retained entry TU
and inventory the runtime target's compilation commands. New report
TU is under src/tools (not guest lowering sources); preserve existing
runner binary hash authentication. Parent test_native_generation.py
now checks schema, final snapshot kind and required diagnostic sections
for both actual supervised/direct reports, retaining all existing
architectural comparison assertions. Runtime timing/profile values
are not compared as deterministic data. No new fixture source path
or build manifest needed in parent. Require R5900 baseline, C23,
BACKEND native generation and native WebGPU build on the actual
integrated candidate (GPU opt-in as applicable); no validation claimed.
The current R5900 parent pin is the tip of feature/cpp23-backend-wgpu,
four commits ahead of main. Resolve dependent PR base before publishing
CPU work. No CPU refs or gitlinks changed. Continue with bounded
memory lowering audit or cross-revision IR evidence, not broader
scheduler refactoring until the current candidate is validated.

### Submodule PR workflow

User authorised independent submodule PRs while parent pins remain fixed.
R5900 PR #15: https://github.com/twist84/R5900-LLVM-IR/pull/15
Base feature/cpp23-backend-wgpu at f1766b9ce3851f1471fb4dfb36668c4c5d3600aa;
head feature/cpp23-structural-cleanup at 1050efb9abba54df82bd6253a36ec40ac5e857cd,
tree 7cffc77362611861d4fee00931262eebdc973e22. Three commits:
533f5dd8 optimiser, 6afe9ea2 report extraction, 1050efb9 standalone
workflow pull_request branch-filter removal (push remains main-only).
The stacked PR contains only three new commits, not the four pinned
commits missing from main. Standalone build is necessary but insufficient
for parent integration. Track its CI independently; hold parent gitlink
until relevant acceptance and explicit integration/merge instructions.
No R3000A PR needed without a justified change. Parent fixture changes
remain queued, no parent CI restart or published pin change.

### C6.3 — LLVM memory lowering

R5900 PR #15 published candidate
`0904cbab03c27000f5bc8dc9b986a11285a3b72a`,
tree `59ae6e95c52b6fe16652656297393c2904b172f9`,
direct descendant of `1050efb9abba54df82bd6253a36ec40ac5e857cd`.
Relocate the six complete effective-address, scalar fastmem, store trace,
quadword fastmem gate/read/store definitions into
`src/llvm/module_builder_memory.cpp` (317 original lines).
Original builder: 7,010 -> 6,693 lines. Reconstructed source and retrieved
candidate bodies match exactly; no file-local helper dependency, public
interface or call-site change. CMake registers the new TU in ee_core;
legacy scripts/build.sh now lists both extracted memory and optimiser
sources. The legacy direct compiler route is not independently validated.

Prior standalone production build 48052549463 succeeded; new standalone
build 48054633541 is pending. Parent gitlinks must remain fixed during
independent development. Parent alignment fixture now checks 36 memory
modes for exact repeated emitted modules and LLVM verification, retaining
all architectural assertions. Its optional third argument is a distinct
baseline fixture executable, enabling exact whole-module comparisons
against a pre-refactor build with the same host ABI, fixture and options:

`python tests_r5900/smoke/test_ee_alignment_ir_runtime.py <candidate_fixture> <candidate_exception_lib> <baseline_fixture>`

Use ee_vu0_transfer_ir_fixture binaries built against the old/new R5900
revisions with identical parent fixture sources, compiler, ABI and flags.
Record both source revisions and fixture identities. Ordinary CI performs
the deterministic comparison, not cross-revision evidence unless a
baseline is explicitly supplied. No cross-revision run or integration
acceptance claimed yet. Require R5900, C23, BACKEND and GPU validation
against the eventual new gitlink. Parent changes are queued while its
current C23/BACKEND runs remain active. Next C6.4: audit register/SSA
tracking dependencies before relocating complete member definitions.

### C6.4 — Register and SSA tracking

Backend correction: R5900 PR #16 passed standalone CI 48055668042 and
was squash merged to `4d75137e0633e69eb34da29b0bf936675f7c1bc2`.
Its tree `0732a6be4d819fe9123610cfb390c59a22cfb390` exactly equals
the parent pin f1766b9ce3851f1471fb4dfb36668c4c5d3600aa; the original
backend branch is retained. PR #15 now targets main. Historical
pre-rebase hashes above are superseded by:
533f5dd8 -> 20470c0304b964574700586a3358c5b6e18c56f5;
6afe9ea2 -> 1165f466450925f8d280b2f9bd46ac3203162c6d;
1050efb9 -> c44788af1e7c5f07f79542625ba224121fc9f8d8;
0904cbab -> a9fc8fc6abffb289f044df8e12eea987be51835d.
Every replayed tree is identical. Rebased standalone run 48056368710
passed. C6.3 standalone run 48054633541 also passed.

R5900 C6.4 candidate published:
`4c95ae501a1fa0891a411e079b740aca7fbff0fc`,
tree `7380d0141404dcddda2e62b60c70092ccd9079bb`.
Move 30 complete member definitions and three TU-private helpers
into src/llvm/module_builder_registers.cpp. Preserve all original
register/SSA and COP1 cache logic, zero suppression, dirty upper
half publication, known bits, V0 trace and temporary allocation.
Retain block_label with CFG orchestration. Remote source comparison
exact except removal of now-unused charconv include from original TU.
Original builder 6,693 -> 6,335 lines. CMake and direct compiler list
updated, no header or call site changes. New CI required.

Parent trace-helper fixture retains O0-O3 repeat and LLVM verification
and now optionally compares full IR to a distinct baseline fixture:
`python tests_r5900/smoke/test_trace_helper_optimizer.py <candidate_mmi_fixture> <baseline_mmi_fixture>`.
Both executables must use identical fixture sources, options and host ABI.
Existing MMI/half-register, scalar facts, COP1 and alignment runtime
fixtures remain required. Cross-revision evidence not yet executed.
Parent published 67274ecb validation: BACKEND 15/15, C23 63/63,
R5900 5 successful (one skipped), R3000A 2/2, integration 2/2.
No parent gitlink change; cumulative BACKEND 375/375 before next batch.
Next C6.5 MMI lowering; audit its file-local formatting helper before
moving definitions. Keep independent standalone and integrated
acceptance distinct.

### C6.5 and C6.6 — MMI, scalar and instruction lowering queue

R5900 PR #15 published HEAD remains 4c95ae501a1fa0891a411e079b740aca7fbff0fc.
Standalone C6.4 run 48056754489 passed. At user direction, prepare two
unpublished direct-descendant batches without moving the published refs:

- C6.5 `6207ee31912f68959f424ec28d92d7a600fa2bb0`,
  tree `1ba37af63b280cccad671fe61783a225dd362a5a`.
  Move 1,511 lines (including section comment and separators) into
  module_builder_mmi.cpp. Original emitter byte-identical; share u32hex
  via source-private inline module_builder_detail.h with unchanged body
  and call sites. Original builder 6,335 -> 4,816 lines.
- C6.6 `86ec56c0dca1299a97586b83d95278620164cc34`,
  tree `be89e38ffb3ee366cdba608c2f77c9d39627a89f`.
  Move try_specialize_scalar (414 lines including comment/separators)
  into module_builder_scalar.cpp; move emit_guest_instruction_count and
  emit_insn (1,976 lines including separators) into
  module_builder_instruction.cpp. Preserve instruction scope restore,
  exception gates, guest accounting, SSA and memory helper calls.
  Keep counted ALU run orchestration and CFG/liveness helpers in builder.
  Original builder 4,816 -> 2,423 lines. Remote retrieval verified all
  relocated definitions byte-identical. No public declaration changes.

CMake ee_core and legacy direct compiler manifests include all new TUs.
Recursive source fingerprints already cover the new cpp/h files.
No additional dependency. Existing MMI, scalar, control-flow, alignment,
checked arithmetic, COP1/VU0 and runtime fixtures remain required.
Parent scalar specialization fixture now additionally compares repeated
whole-module emission and accepts an optional distinct baseline binary
for exact cross-revision IR comparison. Retain all existing execution,
resume, accounting and register assertions; exercise default and existing
pilot variants under identical environment settings.
`python tests_r5900/smoke/test_scalar_specialize_ir_runtime.py <candidate_fixture> <baseline_fixture>`.
No new CI or emitted-IR comparisons executed for either queued candidate.
Legacy direct compiler route remains unverified.

Parent published HEAD f9c6c97ac640c8010ce9746df8bf2d754d490860 remains
unchanged; queue companion test/docs commit separately. Both gitlinks
must remain f1766b9ce3851f1471fb4dfb36668c4c5d3600aa and
b9133c7cd7ab4685ccc1c3c8e6f9cf011b708a4c. Require standalone build
after R5900 publication and actual new-pin parent R5900/C23/BACKEND/GPU
integration; do not reuse unverified cache or profile evidence.
Next C6.7: audit CFG and block orchestration boundaries, including
liveness, helper/observation boundaries and guest entry/resume.

### C6.7 — CFG and block orchestration

Unpublished R5900 direct descendant of C6.6:
`f562e5e64204948740c1bd0def968855bc7cf2ec`,
tree `2886aa11d381688fbe7b14a73153e4b471e6bd59`.
Extract block_label, counted-run eligibility and emission, and emit_block
into module_builder_block.cpp (916 lines including comments/separators).
Move the two file-local block liveness helpers, emit_function and
emit_function_cfg into module_builder_cfg.cpp (1,017 lines). Keep
liveness helpers private to the CFG driver and counted-run eligibility
private to block emission. Original module builder retains constructor,
optimisation selection, module framing and helper declaration emission:
2,423 -> 490 lines, compared with original 7,234. Existing includes
retained in the original TU for now to avoid unrelated cleanup.

Retrieved source checked for exact relocation of all definitions and
remaining text. Preserve guest entry/resume, instruction count fast/slow
PHIs, branch/delay ordering, exception/helper observations, register
liveness, loop safepoints, idle probes, guest PC labels and module
finalisation. CMake ee_core and direct compiler manifests updated;
no header changes or extra dependencies. No scheduler/runtime changes.

Parent control-flow runtime fixture now performs exact repeated emission
for every existing case, including nested/re-entry cases, and optionally
compares against a distinct baseline fixture built with identical source,
options and host ABI:
`python tests_r5900/smoke/test_control_flow_ir_runtime.py <candidate_fixture> <baseline_fixture>`.
Existing JIT/SSA/liveness, delay-slot and dispatcher/resume assertions
unchanged. Cross-revision evidence and queued candidate compilation
remain unexecuted. Existing legacy compiler route remains unverified.

Parent published f9c6c97a CI complete: BACKEND 15/15 (run 48056974900),
C23 63/63 (48056974971), R5900 5 successful and one skipped
(48056974894), R3000A 2/2 (48056974914), integration 2/2 (48056975004).
Cumulative BACKEND 390/390 across 26 runs. C6.5-C6.7 remain unpublished
as requested; keep parent gitlinks unchanged. Require fresh standalone
and eventual new-pin parent R5900/C23/BACKEND/GPU validation.
Next audit remaining runner responsibilities and GS/VU ownership
boundaries; avoid refactoring scheduler or publication ordering without
specific architectural justification.

### C6.8a — Runner IOP RPC diagnostics

C6.5-C6.7 published after successful prior CI. R5900 HEAD
f562e5e64204948740c1bd0def968855bc7cf2ec, parent HEAD
1af02cfb0e76ba6629b46ed90d70e94ab44cbf50. Both gitlinks unchanged.
Fresh standalone run 48064318650, parent BACKEND 48064328800 and
C23 48064328811 started; no new acceptance yet.

Unpublished R5900 direct descendant:
`ae24b9b1f4cdf873fe3eebc8f0f5ef9397cf4909`,
tree `26a684f01e346e503c85f31155db285ac5788172`.
Move dump_iop_rpc_wait_threads and dump_pending_iop_guest_rpc into
src/tools/ee_runner_iop_diagnostics.cpp with a source-private header.
213 lines relocated exactly; runner 13,150 -> 12,940 lines. Preserve
all format strings, guest reads, highest-priority selection, two sampled
windows maximum, 129-word bounds, stack sampling and caller cadence.
No scheduler, RPC transport, reboot validation or guest state changes.
CMake ee_game_runner target explicitly adds new TU; same flags and
runner binary authentication. Parent source guard in test_boot_session.py
keeps the original cadence assertions against runner main and checks
diagnostic text/limits in its actual owner, supporting the unchanged
parent pin as well as future integrated pin. Existing host compiler
evidence continues to check original runner TU and target inventory.

Remote relocation/source checks passed; queued candidate build and
runtime fixtures not executed. Require standalone, parent BACKEND,
R5900 and actual integrated pin validation; do not claim retail parity.
Next C6.8b: GS PPM and bounded field capture audit, keep GPU readback
order, presentation ownership and compile-time feature guards intact.

### C6.8b — Runner GS capture diagnostics

Unpublished R5900 direct descendant of C6.8a:
`16daf8e226ff5d0ab54ec73080d90f31776706be`,
tree `44cfad088f3b3d720f64cce392d9e4e0d0aee73d`.
Move write_gs_ppm and capture_gs_field into
src/tools/ee_runner_gs_capture.cpp, with s_gs_field_probe and declarations
in its source-private header. 202 lines relocated; runner 12,940 ->
12,744 lines. Retrieved definitions, state layout and retained caller
text verified exactly (apart from new include/using declarations).
PPM serialization stays unconditional; field capture and GPU headers
remain EE_ENABLE_WEBGPU guarded. Preserve 64-capture bound, start
dispatch gating, selected display/frame ordering, readback/digest
sequence, first/first-nonblack PPM policy, JSON fields and flush/error
handling. File ownership, scanout clock and GPU submission/synchronization
stay in the original runner. No GS register or presentation behavior change.

Parent-owned GPU-independent C++ fixture
tests_r5900/smoke/ee_runner_gs_capture_test.cpp checks exact P6 header
and RGB bytes, alpha omission, invalid dimensions/count/null path,
64-bit dimension product, preexisting output preservation and failed
open. Registered in R5900 CMake only when BUILD_TESTING and the parent
fixture exists; no GPU or runner runtime dependencies. Old pinned
R5900 does not register this new fixture. Parent full CTest sharding
will discover it on the integrated pin. Require native WebGPU runner
build and existing graphics tests on that same pin; no field-readback
or retail replay equivalence claim from the PPM fixture alone.

R5900 published f562e5e6 standalone run 48064318650 passed. Keep
published HEADs and both gitlinks fixed while queueing. Both C6.8
candidate builds and the new PPM fixture remain unexecuted.
Next C6.9: audit the remaining host-only runner boundaries and the
GS/VU0/VU1 ownership map; do not move scheduler/publication code solely
to reduce line counts.

### C6.9 — Runner boot image loading and device-boundary audit

Unpublished R5900 direct descendant of C6.8b:
`2a734ca3c9e3c8002ac202f411f7fcdd3419c845`,
tree `7709dab7191ded1a6d7946a39691cf24f11d133c`.
Move load_kernel_ram_snapshot and load_segments (94 lines) into
ee_runner_boot_image.cpp with a source-private header; move the
512 KiB constant with its only consumer. Runner 12,744 -> 12,652
lines. Remote retrieval confirms exact original function bodies,
constant and remaining text except the include/using additions.
Keep raw snapshot loading before PT_LOAD, the existing validation,
zero-initialized BSS assumption, address aliases, error messages,
caller-owned memory and native module loading order unchanged.
No new dependency, CMake runner manifest updated.

Parent game_runner end-to-end fixture now exercises the native loader
directly with missing, short, oversized and ZIP-impostor raw snapshots
before loading a native module, retaining wrapper rejection and valid
snapshot register-value checks. This directly tests errors otherwise
masked by the wrapper. It works with the current pin; no result yet.

Device ownership audit of queued source:
- ee_gs.cpp (1,971 lines): swizzle tables and six address helpers form
  a candidate boundary, but CPU read/write hot paths call them in the
  same TU. Defer until inlining/cost can be measured; keep transaction,
  CLUT, staged VRAM, readback and committed observers together.
- gpu.cpp (4,307 lines): TU-local device/queue/cache state, batching,
  upload/feedback hazards and timestamp publication are tightly coupled.
  Do not distribute globals or split submission/flush for line count.
- ee_vu0.cpp (3,619 lines): decode and arithmetic helpers are possible
  boundaries; retain issue/retire, readiness, scalar Q/clip, scheduler
  callbacks and COP2 synchronization together until differential gates.
- ee_vu1_ir.cpp (2,747 lines): private straight-line emitter and
  dynamic CFG share readiness, scalar state, helper text and lowering.
  Audit embedded IR helper ownership next; preserve generated bytes
  and module fingerprint provenance before considering emitter split.
- Runner native module lifetime, hot-expand polling, VU0/VU1 callbacks
  and main scheduling remain in place. No device code was changed.

R5900 C6.5-C6.7 standalone passed; parent integration and R5900
workflows completed successfully, BACKEND/C23 pending at audit.
No new publication or pin movement; C6.8a/C6.8b/C6.9 candidate builds
remain unexecuted. Next C6.10: audit VU1 IR text/dependency boundaries
and scope any extraction using actual generated-module comparisons.

### C6.10 — VU1 embedded IR helper ownership

Unpublished R5900 direct descendant of C6.9:
`5721e11c91e9566ef1620bdbc17f34c1b38ae66e`,
tree `b7e64d0cbd580f1ff6d0fddd793eeb9666bbd5ea`.
Move the entire k_fp_ir raw string and its comment into private
src/runtime/ee_vu1_helper_ir.h as an inline constexpr definition
in ee::vu1_ir_detail. 154 lines relocated, ee_vu1_ir.cpp 2,747 ->
2,594 lines. Ten internal LLVM functions covering flag history,
DIV/SQRT/RSQRT, scalar scheduling and Q synchronization. Raw
literal bytes and concatenation order checked exactly after remote
retrieval; no new TU or CMake source list needed. Leave readiness,
dynamic/straight-line emitter, issue/retire and publication untouched.

Fingerprint audit: native provenance.cpp and legacy run_game.py
recursively inventory src/runtime .h/.hpp/.cpp for host identity.
The new VU1-only header is not an EE lowering input; shared
ee_vu_fmac4_ir.h remains explicitly included in EE IR fingerprints.
VU1 static and ordinary AOT receipts in build_vu1_aot.py record
vu1_recomp SHA256 and actual IR/object/library hashes as applicable.
Use a fresh authenticated recompiler and rebuild receipts when
identity changes; source relocation does not authorize reuse.
No fingerprint algorithm change required. Parent native provenance
fixture checks addition, modification and removal of the new header,
native/legacy agreement, host cache refusal and unchanged EE guest
fingerprints.

Parent test_vu1_integer_ir_runtime.py now checks exact repeat IR and
interpreter output for all 13 existing cases, with optional distinct
baseline executable:
`python tests_r5900/smoke/test_vu1_integer_ir_runtime.py <candidate_fixture> <baseline_fixture>`.
Use identical fixture source, host ABI, options and pilot environment;
existing CTest register-pilot variants and O0/O3 JIT differential
assertions retained. No cross-revision emitted module, compile or
runtime evidence yet. Both published refs and pins remain fixed.
Next review VU0 decoder dependency boundary and actual validation
coverage before any additional extraction.

### C6.11 — VU0 microinstruction decoder ownership

C6.8a-C6.10 published: R5900 5721e11c91e9566ef1620bdbc17f34c1b38ae66e,
parent ff1052fda96bf6a19b8604e3c4d127630b38604e. Previous BACKEND
15/15, C23 63/63, R5900 5 executed successful (1 skipped), R3000A 2/2,
integration 2/2; cumulative BACKEND 405/405 across 27 runs.
R5900 standalone C6.8a-C6.10 run 48067293354 passed. Parent candidate
workflows run against the unchanged original gitlinks.

Unpublished R5900 direct descendant:
`2507828b8cd599ddb3a8956d7caaf1b8be9e6df5`,
tree `55c3c9c89165b61f2de6cc7c05dd639abfe50b22`.
Move six private functions (read_le32, lower/upper primary and
secondary decode, decode_micro_op_fields) to ee_vu0_micro_decode.h.
312 lines relocated, ee_vu0.cpp 3,619 -> 3,308 lines. Retain the
unnamed namespace and same translation unit; only ee_vu0.cpp includes
the private implementation fragment. This avoids a separate hot
fetch/decode call boundary and preserves the direct ee_vu0_jit_helpers
shared-library build. Exact retrieved source comparison passed.
Public ee_vu0_fetch_micro_instruction and all callers unchanged.
No opcode table, operand extraction, issue/retire, scheduling, cycle
accounting, ABI, or synchronization changes. Existing recursive host
fingerprints cover the new header; no EE lowering-source change.

Parent vu0_runtime_test.cpp adds a 262,144-pair sweep (128 primary x
64 selectors x 32 FD values) for independently constructed decoded
operand fields, upper flags, little-endian word order, final-slot PC
wrap and unchanged cycle count. Existing selected opcode-classification
and runtime execution checks remain. The sweep is not an independent
oracle for every opcode classification; retain the existing VU0
interpreter/PCSX2 differential gates. Candidate build and expanded test
not executed. Both published branches and gitlinks remain fixed.
Next review C6 acceptance boundaries: actual new-pin integrated builds,
cross-revision IR evidence, GPU build and remaining source manifests;
do not split additional device hot paths without a concrete benefit.

### C6.12 — Integrated acceptance preparation

C6.11 published via checked fast-forwards: R5900
2507828b8cd599ddb3a8956d7caaf1b8be9e6df5, parent
4b17d0debe176cd78c398af774d0adf51e57e461. Prior standalone
48067293354 passed; parent BACKEND 48067306668 15/15, R5900
48067306697 5 successful/1 skipped, R3000A 2/2, integration 2/2.
Cumulative BACKEND 420/420 across 28 runs. Important correction:
C23 run 48067306349 was selector-only (1 success, 6 skipped), not
63 executed jobs; 48069200242 on C6.11 likewise selector-only.
Last fully executed C23 was 48064328811 (63/63). Enable C23
explicitly on the next validation-requiring parent batch.

Manifest audit: all eight extracted module_builder TUs are in
ee_core and scripts/build.sh; all four runner TUs are in
ee_game_runner. VU0 decoder and VU1 helper headers remain single
consumer; recursive host source fingerprints cover them. Both old
and candidate CMake expose the five fixture targets. Baseline
R5900 has no nested gitlinks. No additional source relocation
needed for C6; defer hot-path splits.

Prepare optional [C6] acceptance step in ci_r5900.yml using the
existing suite selector and tools_r5900/ci/verify_c6_ir_equivalence.sh.
On an explicitly selected integrated-pin run, verify actual
checkout matches the parent gitlink and differs from the original
f1766b9ce3851f1471fb4dfb36668c4c5d3600aa. Fail closed on old pin
or missing extracted source. Build the exact original revision in
a detached temporary worktree with identical parent fixture/shared
sources, compiler, Release configuration and Ninja. Compare the
five existing harnesses (MMI O0-O3, 36 memory modes, scalar default
and accounting pilot 4, CFG cases, VU1 13 cases at masks 0/124/256).
Retain their LLVM verification and existing runtime assertions.
Full candidate CTest still exercises all registered pilot variants.
No cross-revision runs executed yet. This is CI-only validation,
not a production Python dependency. Manual workflow dispatch requires
its explicit c6_equivalence checkbox (default false); ordinary manual
runs retain existing behavior. Select it only on an integrated pin.

Acceptance sequence: finish C6.11 standalone and parent baseline
validation; publish this parent CI preparation with [BACKEND] [C23],
leaving [C6] disabled until real integration. Obtain maintainer
authorization for submodule merge/pin update. After standalone
success, verify squash tree identity if merged, pin the accepted
exact revision and select [BACKEND] [C23] [GPU] [VU0] [C6] on
the integrated parent commit. Require actual job outcomes, PPM and
VU0 field-sweep registration/execution, baseline equivalence,
native WebGPU builds and differential validation. Confirm legacy
direct compiler route and retail replay only where required;
no claim of runtime/performance equivalence from source relocation.
Keep both existing published pins and branches stationary now;
no integration commit or merge authorized in this batch.

### C6.13 — Acceptance guard hardening

Keep C6.12 queued; no published refs or gitlinks moved. Standalone
C6.11 run 48069187856 passed. Bind C6 acceptance to its exact tree
55c3c9c89165b61f2de6cc7c05dd639abfe50b22, allowing an identical
squash tree but not an unqualified revision. Reject tracked changes,
mismatched CMake source/common roots and mismatched effective
Release C/C++ flags or relevant GPU/profiling feature toggles.
Require the configured inventory to contain PPM, VU0 runtime,
alignment, scalar, CFG, MMI, VU1 and every existing pilot variant
plus all four game runner shards. Explicit [C6] now also selects
the existing four game-runner jobs (native boot rejection and
runner behavior checks); [GAME] need not be separately specified.
Ordinary non-C6 selection and manual checkbox default unchanged.
No duplicate CTest execution added. Gate remains disabled until
the actual qualified integrated tree is pinned.

The legacy scripts/build.sh source manifest includes the extracted
builder TUs, but its independent compiler route is not demonstrated
by CMake acceptance. Do not count it as tested. No further code
extraction or submodule changes needed; prioritize actual acceptance.
Next publication of the combined parent queue requires prior
baseline green; retain [BACKEND] [C23] on head. Obtain explicit
authorization for R5900 merge/integration before selecting [C6].

### C6.14 — Acceptance-tool regression and one-time gate selection

No further R5900 extraction. Queue a parent-only regression batch.
The C6 gate is bound to a specific historical candidate tree and
must not be implicitly selected by [ALL] on unrelated future pins.
Extend the existing reusable selector with include_all (default
true for every existing suite); only C6 sets it false. Explicit
[C6] still selects the equivalence and game-runner jobs; manual
dispatch retains the explicit default-off checkbox. Existing DOCS,
BASELINE, normal [ALL] and other optional suite rules preserved.
Add selector assertions for ALL-only refusal, explicit C6 selection
and DOCS precedence.

Add tools_r5900/ci/test_c6_acceptance_guards.sh to the ordinary
R5900 build job before configuration. Bash syntax-check the real
gate; create disposable real Git parent/submodule histories and
verify exact exit-1 diagnostics for mismatched gitlink and
unqualified tree. On the original actual checkout additionally
verify original-pin rejection. Tests require no compilation,
network, mocked successful result or new dependency. Negative
checks do not constitute positive cross-revision acceptance.
Keep [BACKEND] [C23] on combined queue head; no [C6] until actual
integration. No publication, merge or pin update in this batch.

### C6.15 — Independent legacy compiler validation

C6.12-C6.14 published at parent
768e54b862d2198b326e28869472044a43bea7ad following successful
prior parent CI. R5900 stays 2507828b8cd599ddb3a8956d7caaf1b8be9e6df5
(standalone 48069187856 passed). Prior BACKEND 48069200221 15/15;
cumulative 435/435 across 29 runs. Prior C23 was selector-only.
New parent BACKEND 48071365491, C23 48071365515, R5900 48071365484
include the published acceptance preparation, not an integrated pin.

Queue parent-only addition to [C6] acceptance. Audit original and
candidate legacy scripts/build.sh, local tests and decoder ownership
lookup source: the legacy manifest already links recompiled_functions.cpp
for the decoder, and the candidate adds all eight relocated builder TUs.
The supported CMake build does not prove this separate route links.
After positive baseline IR comparisons, make a second detached worktree
at the exact integrated candidate, verify its tree, run the original
candidate scripts/build.sh with g++, require all three legacy binaries,
execute the existing smoke and decoder tests from its root. Do not
modify the configured candidate build, baseline worktree or CTest
artifacts. Clean up both temporary worktrees. Distinguish the IR PASS,
legacy PASS and combined build-check PASS; the ordinary negative-path
guard must reject all success markers. Any direct-build/test failure
blocks the C6 job; investigate rather than bypass, distinguishing
pre-existing baseline issues if encountered.

No additional R5900 code change, no new dependency and no source
manifest duplication. No actual legacy build or new-pin IR run has
executed; this is queued preparation. Parent subject [BACKEND] [C23]
preserves current CI selection; [C6] remains disabled on original pin.
Do not merge or move either gitlink without maintainer authorization.

### C6.16 — Require executed mandatory CTest results

Parent C6.15 remains unpublished. CTest may report successful exit
despite skipped or disabled tests. Confirmed with a disposable local
CTest 3.31.6 fixture: pass status=run, skipped status=notrun with
skipped element, disabled status=disabled; exit zero.
Factor the existing 23-test inventory into CI-only c6_ctest_evidence.py.
On explicit C6 acceptance, each of the seven existing shards requires
exactly one JUnit entry with status=run and no skipped/failure/error
element for each mandatory test assigned to that shard. Remove stale
reports first. Missing/duplicate results fail closed. Unrelated
permitted skips and ordinary baseline jobs keep existing behavior.
No extra CTest invocation or production dependency. Add parser unit
tests to the ordinary refusal-guard step before compilation; cover
missing inventory/report, duplicate/missing result, skip, disabled,
failure/error, unknown status and valid passing result with unrelated
skip. New tests prepared, not yet executed on the repository candidate.
No additional R5900 work or pin changes. Head retains [BACKEND] [C23].

### C6.17 — Complete VU0 decode classification comparison

C6.11 field sweep checks operands, flags, raw words, PC wrap and
cycle preservation but does not independently check all operation
classification enums. Reuse that exact sweep in a fixture-private
helper, with an optional --decode-sweep mode that emits one ordered
text row for each primary/selector/FD tuple and both decoded opcode
classification enum values. Normal no-argument CTest retains every
existing assertion and does not emit the rows. Fail on validation
or output errors. No production code or ABI changes.

Add the baseline ee_vu0_runtime_test target to C6 build and compare
the 262,144 emitted rows exactly between original and integrated
candidate (524,288 classifications). Require both processes succeed
and exact row counts before cmp. No padding, hash collision or
partial-prefix acceptance. This establishes equivalence to the
original decoder for this matrix, not independent ISA correctness.
Keep selected opcode assertions and VU0/PCSX2 differential gates.
Reject the additional PASS marker in negative guard tests.
No candidate compile, cross-revision run, merge or pin change.
Parent head retains [BACKEND] [C23], R5900 queue remains empty.

### C6.18 — Direct runtime cache provenance coverage

C6.15-C6.17 published at 385278f0b122dce9b45e03bd6aef02310cafcfeb
after successful parent BACKEND 48071365491 (15/15) and full C23
48071365515 (63/63). Cumulative BACKEND 450/450 across 30 runs.
R5900 remains 2507828b8cd599ddb3a8956d7caaf1b8be9e6df5.
New BACKEND 48074285039, C23 48074284950, R5900 48074284926.

Audit both native and legacy direct link source manifests:
ee_vu0.cpp remains a directly compiled TU; its new private header
is included by that TU, not a new separate compiler input. Native
link uses exact preprocessed per-object hashes and rechecks runtime
header inventory before publication. Legacy runtime_cache_key
recursively includes include, src/runtime and src/ee headers.
Neither VU header should enter the EE guest lowering fingerprint.

Extend existing BACKEND provenance fixture to both extracted VU
headers. Require host map addition/change/removal and unchanged
guest map, native/reference map agreement, stale translation receipt
refusal and restored acceptance. Also exercise legacy aggregate
runtime object key and reproducible legacy variants: addition and
content change invalidate; CRLF canonical key equals LF; removal
restores original keys. Use the real legacy key function, no cache
algorithm edits or synthetic compilation claims. Native per-object
preprocessing behavior source-audited only, not newly executed.
No additional R5900 changes, merge or pin update. New tests queued
under [BACKEND] [C23]; actual integrated acceptance remains pending.

### C6.19 — Actual legacy runtime object-cache regression

C6.18 remains queued at 45995395f98731b8da9fa815986ea61828fc78bc.
Published parent remains 385278f0b122dce9b45e03bd6aef02310cafcfeb;
R5900 companion remains 2507828b8cd599ddb3a8956d7caaf1b8be9e6df5.
Extend the existing LLVM-backed native-link fixture with a separate
minimal C++23 translation unit and both named private VU headers in a
disposable source tree. Invoke the real legacy cached_runtime_objects
implementation and existing configured clang++ driver. Count actual
compiler invocations via a wrapping observer (never a fake compiler).
Assert cold compilation, warm reuse, CRLF reuse, independent header
content changes requiring a real new object and key, restored canonical
keys requiring recompilation, and damaged object refusal/recompilation.
Authenticate each returned object against the actual receipt. Do not
require deterministic object bytes across independent compilations.
No production changes, additional CTest registration or dependencies.
This tests the legacy aggregate cache with synthetic source, not native
per-object preprocessing of the extracted R5900 implementation. New
fixture unexecuted; retain [BACKEND] [C23] for publication. No ref or
submodule changes; integrated [C6] acceptance remains outstanding.

### C6.20 — Native per-object VU header cache regression

C6.18 and C6.19 remain queued through
3a3593db6cb0d53b936f88d3ba578f4dd3cd90dc. Published parent
385278f0b122dce9b45e03bd6aef02310cafcfeb unchanged. Extend the
existing SDK native-link fixture to work on a disposable copy of the
R5900 include/src trees. On the original pin only, supply the missing
private headers and include the VU0 fragment from ee_vu0.cpp. When
integrated, use the actual extracted headers without source additions.
After the existing warm and changed-guest links, independently append
a harmless static_assert to each header and relink against the same
previous receipt. Require changed VU0 preprocessing and exactly one
miss (six hits); require seven hits for VU1 IR-only header changes.
Check header inventory, unchanged compile/source/batch identity, exact
object digests, reused flags, unchanged prior receipt and guest export
execution. Restore fixture header bytes after each case. No changes to
checkout, production cache algorithms, dependencies or test inventory.
Adds two links to the existing SDK fixture; no extra CTest job. Actual
integrated header coverage depends on the qualified R5900 pin. New
fixture unexecuted; retain [BACKEND] [C23], no ref or gitlink moves.

### C6.21 — Failed native header compilation and recovery

C6.18-C6.20 remain queued through
e730763e28c4c90405cc5d97ed107c66e4797d8c; published parent
385278f0b122dce9b45e03bd6aef02310cafcfeb unchanged. Parent R5900
48074284926 passed; BACKEND 48074285039 and C23 48074284950 active
at last check. Extend the disposable native-link fixture to append a
deterministically failing static_assert to the included VU0 header.
This must reach the real compiler rather than reuse its old object.
Require exit 1, exact diagnostic marker, no receipt on stdout and
removal of the entire failed destination. Verify the previous receipt,
library and all seven objects retain their hashes. Restore exact header
bytes in finally; link against the same previous receipt and require
seven authenticated reused objects, unchanged header/source/compiler
identity and successful guest exports. Recheck prior artifact hashes.
No synthetic compiler results, production changes, extra CTest jobs
or gitlink updates. Adds one expected failed link and one warm link.
Source review only; new regression unexecuted. On original pin uses
synthetic private VU0 header, on qualified integration uses real header.
Keep [BACKEND] [C23] at publication and [C6] for integrated acceptance.

### C6.22 — Mandatory SDK object-fixture execution

C6.18-C6.21 published at 53449fc944542fc36b5800120ff9a3d48085717a
following BACKEND 48074285039 (15/15), C23 48074284950 (63/63),
R5900 48074284926 (6 successful jobs, optional game matrix skipped).
Cumulative BACKEND 465/465 across 31 runs. New BACKEND 48077181364,
C23 48077181605, R5900 48077181336. Both gitlinks unchanged.
The previous SDK CTest regex and --no-tests=error only require at
least one selected fixture, not every required test. Replace the
Windows/Linux SDK steps with one shared CI-only wrapper: remove stale
JUnit evidence, run the same CTest selection once and require exactly
one executed passing result for each emit, batch and link fixture.
Reuse the C6 evidence parser with an explicit required inventory;
ordinary C6 semantics remain unchanged. Add parser coverage for a
missing native-link fixture and a complete passing inventory. Mark
native-link copied-source fixture mode as synthetic or actual and
reject a partial private-header pair. The qualified integrated C6
gate already requires both real files; no new production dependency,
no additional CTest execution, no pin or ref move. Source-reviewed
only; new wrapper/tests not yet executed. Retain [BACKEND] [C23].

### C6.23 — Exercise SDK evidence wrapper against real CTest

C6.22 remains queued at c6f2bc391b076d96c3f89f38aefc617faef59506.
Published parent 53449fc944542fc36b5800120ff9a3d48085717a unchanged.
Add a CI-only integration test to the existing C6 refusal guard step.
Use a disposable CTestTestfile.cmake with the three mandatory SDK
fixture names and real cmake -E true/false commands; no C++ build,
network or mocked CTest/JUnit output. Execute the actual wrapper with
a valid inventory, then independently omit, skip, disable or fail the
link fixture. Before each rejection obtain a genuine passing report
in the same directory. Require nonzero exit, absence of the 3/3
success marker, expected diagnostics and replacement of stale report.
Finally restore the inventory and require success. Local disposable
CTest 3.31.6/Python 3.13.5 experiment using the new test and equivalent
copies of the wrapper/parser logic passed (nine wrapper invocations).
Hosted candidate validation still pending. No additional production
fixture invocations, new CI jobs, production edits or dependencies.
Retain [BACKEND] [C23]. No published ref or gitlink changes.

### C6.24 — Select required companion acceptance gates

C6.22-C6.23 remain queued through b1cb6a4e86e54de20ea9b5d918ddd0320580718d.
Published parent 53449fc944542fc36b5800120ff9a3d48085717a unchanged.
C6.12 documents BACKEND, C23, GPU, VU0 and C6 as mandatory for
the actual integrated candidate. The shared opt-in selector previously
required separately spelling every tag. Explicit leading [C6] now
selects those four companion suites on the same PR or push revision,
in addition to the existing C6 equivalence and game-shard jobs.
This does not select unrelated suites or make [ALL] implicitly select
the one-time C6 gate. DOCS precedence and ordinary/manual selections
remain unchanged; manually dispatching only the R5900 workflow does
not dispatch other workflows. Add inline selector assertions for both
tag sources, push, DOCS precedence, nonleading tags and unrelated
suites. No production changes or new workflow jobs. Existing C6
candidate-tree guard still required; no integration or pin update
authorised. Source review only; hosted selector validation pending.
Keep [BACKEND] [C23] for the current queue; no [C6] until integration.

### C6.25 — Bind synthetic header fallback to original pin

C6.22-C6.24 remain queued through 9093696945408c951dd7cf826c21001030749438.
Published parent 53449fc944542fc36b5800120ff9a3d48085717a unchanged.
The native-link fixture previously allowed synthetic private VU
headers whenever both were absent, regardless of the source revision.
Require Git HEAD of the original source to equal the exact pre-C6
pin before supplying synthetic headers. On other revisions both
real headers must be present; partial inventory still rejected.
No production admission change. Retain native-object JUnit reports
from both SDK jobs as separate seven-day artifacts on success or
failure. Missing evidence still fails the C6.22 wrapper; artifact
upload warnings do not replace test validation. Reports preserve
fixture diagnostics for inspection of synthetic versus actual mode.
No extra compilation, CTest run, workflow job or dependency.
Source-reviewed, not executed; hosted validation remains pending.
No ref or pin changes. Retain [BACKEND] [C23] at publication.

### C6.26 — Preflight integrated source before expensive compilation

C6.22-C6.25 remain queued through f570768938e4ba2d3c34a4a258b9f06422cbbb10.
Published parent 53449fc944542fc36b5800120ff9a3d48085717a unchanged.
BACKEND 48077181364 and R5900 48077181336 successful; C23 48077181605
still active at last check. Explicit C6 now runs the same qualified-tree,
gitlink, tracked-source and required-file guard immediately after checkout,
before CMake setup or configuration. The full equivalence gate rechecks
the same conditions after compilation. Add --preflight mode to the
existing script, not a second implementation or an alternate acceptance
route. Negative fixture invokes both modes for mismatched gitlink,
unqualified tree and actual original pin when present; rejects preflight
success marker as well as existing acceptance markers. Preflight PASS
means source admission only, never compiled or runtime equivalence.
No new CI jobs, compilation, production changes or dependencies.
Source-reviewed, unexecuted; no ref or pin moves. Retain [BACKEND] [C23].

### C6.27 — Retain cross-revision acceptance transcript

C6.22-C6.26 published at ad6a87191bbf6302d7d458d3767a52eb61b38830
after BACKEND 48077181364 (15/15), C23 48077181605 (63/63),
R5900 48077181336 (6 executed successes, optional game matrix skipped).
Cumulative BACKEND 480/480 across 32 runs; both SDK native-object
fixture steps executed successfully at the previous parent revision.
New BACKEND 48080329481, C23 48080329566, R5900 48080329555.
Queue a CI-only evidence change: print the exact baseline and candidate
tree identities and SHA256 of both complete VU0 decoder sweep outputs
after exact row-count and cmp checks. Keep the comparison itself
unchanged; the digest is additional evidence, not a replacement.
Capture stdout/stderr of the existing C6 equivalence command using tee
with explicit pipefail so compiler/test failures cannot become success.
Retain transcript for 30 days on explicitly selected C6, including
failed comparisons where the step ran; preflight/build failure may
leave no transcript, so upload warns rather than inventing evidence.
No extra build, test execution, CI job, dependency or production edit.
Source-reviewed, not executed. No branch or gitlink changes in this
batch. Retain [BACKEND] [C23], and [C6] only upon authorized integration.

### C6.28 — Exercise all seven CTest shards

C6.27 remains queued at 0e14d3e61b5f337bc6bc36c288863727bdb99c6b.
Published parent ad6a87191bbf6302d7d458d3767a52eb61b38830 unchanged.
Remove any previous shard JUnit report before metadata/inventory
validation in both ordinary and C6 modes. Require --no-tests=error
when executing the selected CTest regex, so an empty execution cannot
silently pass. Add a real CTest disposable inventory regression to
the existing R5900 acceptance guard step. All seven shards must
execute exactly once across the 23 mandatory fixture names and one
extra fixture; game shards retain their exclusive assignment.
Reject a disabled mandatory game fixture in C6 mode. Reject a
missing game fixture in both ordinary and C6 modes and verify stale
JUnit removal even on early inventory rejection. Restore and rerun
the fixture to establish recovery. No C++ compilation, new CI job
or production change; synthetic fixture execution tests the CI
orchestration only, not the actual guest behavior. Source-reviewed;
hosted candidate validation outstanding. No ref or gitlink moves.
Retain [BACKEND] [C23] when publishing.

### C6.29 — Bind equivalence inputs to the parent revision

C6.27-C6.28 remain queued through 772452307ea2f0cd1d5bce06c943381aec6acb35.
Published parent ad6a87191bbf6302d7d458d3767a52eb61b38830 unchanged.
The C6 source guard previously checked R5900 cleanliness but did not
reject modified parent-owned comparison fixtures and shared code.
Capture the exact parent HEAD and require a clean tracked parent diff
at admission and before the final acceptance marker; ignore submodule
worktree dirt in this parent check only, not changed gitlinks. Retain
the separate R5900 tracked-status check and repeat it at completion.
Require configured CMake test, tool, workspace, Python and common-root
paths to match the exact parent inputs used for baseline configuration.
Extend the existing disposable Git rejection fixture to cover staged
and unstaged parent changes in both invocation modes and restoration.
No new build, job, dependency or production change. Source review only;
new checks not executed. Tracked-input check is not a claim about all
untracked or external toolchain inputs. No published ref or pin moves.
Retain [BACKEND] [C23] for publication.

### C6.30 — Match host build configuration

C6.27-C6.29 remain queued through c9d289b38b5169b823cde899deb547ea3e5ff2d3.
Published parent ad6a87191bbf6302d7d458d3767a52eb61b38830 unchanged.
Both pinned R5900 CMake revisions declare the same host IPO and
warning-policy options. Extend the C6 cache comparison to require
compiler paths, build type/generator, C/C++ and linker flags,
BUILD_TESTING, IPO and warning options and existing GPU toggles.
Compare optional toolchain, compiler-target, launcher, sysroot and
generic IPO settings when present; distinguish absent versus empty
values and refuse duplicate entries. Print matched values to the
existing C6 evidence transcript. The shared shell comparator is
exercised by the existing guard fixture with disposable cache files:
equal, missing required option, changed IPO, one-sided launcher and
duplicate entry, followed by restored equality. No additional build,
CI job or production changes. Source-reviewed only; new checks not
executed, and this is a cache-level comparison rather than complete
compiler command-line equivalence. Both pins unchanged.
Retain [BACKEND] [C23] when publishing.

### C6.31 — Correct shard regression and integrate the qualified R5900

Maintainer explicitly authorised closing C1-C6 as PR #207, squash-merging
R5900 PR #15 and opening a separate C7 cleanup PR after parent acceptance.
C6.27-C6.30 published at 912a33a4959e123e72f604e680d18ad66f881798.
Previous BACKEND 48080329481 (15/15), C23 48080329566 (63/63),
R5900 48080329555 (6 executed successes, optional matrix skipped).
Cumulative BACKEND 495/495 across 33 completed runs.
R5900 parent run 48083265264 failed in the new disposable CTest shard
regression before production configure/build: --no-tests=error returns
nonzero for a disabled-only shard before the parser emits its diagnostic.
The shell refusal fixture, evidence parser and native wrapper regression
passed. Require nonzero exit, no acceptance marker and an actual disabled
JUnit entry; accept either CTest's no-tests diagnostic or the executed-pass
parser diagnostic. Reproduced locally with CTest 3.31.6 and Python 3.13.5;
the corrected disposable regression with equivalent copies of the runner
and parser passed (all seven shards, rejection paths and recovery).
R5900 standalone run 48069187856 passed at 2507828b8cd599ddb3a8956d7caaf1b8be9e6df5.
R5900 #15 squash-merged to main at 75d7273324a2873b2ab36db254e7d6e8130a24e5.
Its tree is exactly the qualified 55c3c9c89165b61f2de6cc7c05dd639abfe50b22.
Update only the R5900 gitlink to this merged revision. R3000A remains
b9133c7cd7ab4685ccc1c3c8e6f9cf011b708a4c. Publish the CI fix and integrated
pin together to avoid a redundant full build; supersede the incomplete
old-pin runs, do not claim acceptance from them. Select [C6] [BACKEND]
[C23] [GPU] [VU0] and require actual executed companion suites and
seven CTest shards plus the cross-revision/legacy checks. No additional
structural work in C6. Parent remains unmerged until integrated acceptance
passes. C7/C8 cleanup and final review belong to a new PR based on
the actual C1-C6 parent squash commit; no new unrelated work in #207.
