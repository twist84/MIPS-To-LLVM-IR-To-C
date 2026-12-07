# Native C++23 refactor roadmap

Baseline: merged PR #205, main 55a1858. The native launcher already has no
Python execution dependency. This refactor removes remaining useful Python
production/maintenance logic, consolidates native interfaces, and avoids
rewriting independent reference implementations solely to reduce file counts.

## Final acceptance

All R1–R5 implementation milestones are accepted; R6's scoped caller
audit is complete without deletions. Final tested source revision
`a1b417c80ac0cfc876ff60ab76f11b69dd256889` passed all 15 actual jobs in
[BACKEND 47929550545](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47929550545).
R5.1 and R5.2 separately passed all 15 jobs in
[47925947720](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47925947720)
and [47927838031](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47927838031).
The original Python references remain independent, and no legacy default
or provenance identity changed. No new retail or performance claims.
See [current checkpoint](../CONTINUATION.md) and
[historical checkpoints](native-backend-refactor-history.md).
The following milestone entries describe implementation and validation
chronologically; earlier pending statements are historical.

## Audit scope

The parent tree has 374 tracked Python files, 192 in tools_r5900 (including
CI helpers). Counts exclude files inside the pinned Git submodules. This is
an initial tree inventory, not a call-graph or line-count classification.
Most tooling is historical research, diagnostic evidence or regression code.
The five Python provenance inputs remain required until a versioned,
backward-compatible source identity migration is explicitly validated.

| Stage | Priority | Scope |
| --- | --- | --- |
| R1 | First | Native recovery backup inventory, archive inspection and safe restoration prerequisites |
| R2 | High | Native CLI ergonomics and standalone maintenance: known IR refresh, explicit recovery/prepare operations, batch replay, capture management |
| R3 | High | Consolidate duplicate ELF, IR ownership, provenance, receipt and runtime-report readers; shared read-only diagnostics |
| R4 | Medium | Performance and profiling analysis, trace comparison and evidence reporting where reused or expensive |
| R5 | Medium | Native build/dependency and developer workflow tools where platform-independent code adds value |
| R6 | After coverage | Remove redundant production wrappers only after compatible native replacement and actual caller audit |

Keep Python test drivers, differential oracles, experiment scripts and CI
glue where they are simpler or deliberately independent. Do not remove the
legacy launcher or historical workflows by implication. Audit submodule
sources/callers before separate changes; do not move pins speculatively.

## R1.1 — unpacked IR backup inventory verification

Port the read-only verifier from tools_r5900/cache_backup.py into the native
inventory implementation. Reuse strict JSON, ordinary-path checks and
parallel SHA-256. The command accepts an unpacked ee-recovery-ir-backup-v1
inventory, verifies every actual file against its size/hash record and the
historical recovery-layout allowlist, and refuses extra/missing files,
unsupported payloads and redirected entries. It reads no path supplied by
the manifest itself. Strict types and duplicate-key refusal are intentional.
Re-enumerate and recheck the manifest after verification. Use a quiescent,
trusted backup tree; this is not protection against concurrent malicious
writes, proof of original ELF provenance, or permission to restore/execute.

```bat
build-ps2-native\ps2_backend\ps2_backend_cli.exe verify-ir-backup PATH_TO_UNPACKED_BACKUP
```

No archive extraction, rename, deletion, cache admission or restoration is
performed. The legacy Python verifier remains the independent oracle.
Next R1 increment: audit archive format handling and explicit safe read-only
staging. No new archive dependency or automatic restoration without review.

## R1.2 — native IR backup inventory planning

R1.1 CI at 24bd673: 14/15 passed; Windows standalone fixture was refused
because the hosted TEMP path used an 8.3 alias. Canonicalize the fixture
path and retain existing ordinary-directory checks. Explicit UTF-8 decoding
also avoids Windows locale-dependent JSON comparisons.

`plan-ir-backup DIRECTORY` produces the same legacy inventory schema on
stdout for an already isolated IR-only tree. It shares the verification
allowlist and redirected-entry checks, fully hashes the files in parallel,
and checks for changed path inventory or an appearing receipt. It refuses
an existing backup-inventory.json. No writes, moves or cleanup. Redirect
stdout to a file **outside** the input tree, then verify a separately
published receipt before any later recovery use. Do not point it at a
live canonical cache containing native artifacts. The differential fixture
checks exact size/hash records, read-only operation and refusal of extra
payloads, existing receipts and links.

The legacy backup code uses external 7-Zip for compression, test and
selective historical object extraction. The compressed object format and
old llvmlite object identity are not native SDK admission evidence. A
textual 7-Zip listing alone is not sufficient to establish safe extraction
paths, reparse/link behavior or resource bounds; retain compressed archive
handling as a separate design step. No new dependency, extraction or
restoration in this commit. Combined CI pending.

## R1.3 — non-destructive creation and staging

R1.1/R1.2 passed all 15 BACKEND jobs at d060242
([47857407636](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47857407636)).
The C++23 CLI now provides:

- `create-ir-backup SOURCE FRESH_DIRECTORY`: copy only legacy recovery
  files from an already displaced, quiescent tree, require at least one
  LLVM IR module, verify the copy and publish a matching inventory. Keep
  all native objects, libraries and diagnostics in the original tree.
- `stage-ir-backup SOURCE FRESH_DIRECTORY`: verify a complete unpacked
  backup, copy its exact allowlisted files and inventory, and verify
  source and destination again. Preserve original receipt bytes.

Both require an ordinary, existing destination parent outside the source
and a fresh output directory; refuse redirects, existing outputs and
unexpected files in verified backups. Source and selected payload hashes
are compared before and after copying. No existing path is overwritten,
and the operation removes only its own fresh staging directory on error.
Run in a trusted, quiescent workspace, not concurrently with cache
publication or hostile filesystem changes. No archive extraction, atomic
active-cache publication, automatic restore or native admission is implied.
Unlike the historical Python partition, these operations deliberately
retain all source files and never move displaced native objects. This
costs additional disk space but does not risk existing recovery evidence.
The legacy 7-Zip archive path remains explicit and unchanged. CI pending.

## R1.4 — optional native archive reader

The maintainer explicitly authorized an archive library. Use libarchive
(>=3.7, installed development package with LZMA support) for native ZIP
and 7-Zip streaming. A separate optional executable avoids linking
archiving dependencies into the launcher, emitter or ordinary backend.
Initial Windows standalone CI uses the runner's vcpkg package with
`core,lzma` and static-md; Linux uses its maintained distribution package.
These package versions are supplied by the CI environment, not yet a
pinned unified-host dependency. No Python or 7-Zip executable is used by
the production archive command; independent Python/7-Zip fixture
generation remains in tests.

```
cmake -S . -B build-archive -G Ninja -DCMAKE_BUILD_TYPE=Release -DMIPS_BUILD_R5900=OFF -DMIPS_BUILD_R3000A=OFF -DMIPS_BUILD_PS2_BACKEND=ON -DMIPS_BUILD_PS2_BACKEND_ARCHIVE=ON
cmake --build build-archive --target ps2_backend_archive_cli
ps2_backend_archive_cli stage-ir-archive ARCHIVE EXPECTED_SHA256 FRESH_DIRECTORY
```

On Windows provide the existing package's CMake toolchain and matching
CRT if necessary. The caller supplies a trusted expected archive SHA-256.
The command uses libarchive's streaming read API, never its general
filesystem extraction API. It accepts only regular recovery payloads and
the existing inventory, with portable ASCII names, no links/encryption,
sparse entries, traversal, duplicate or case-colliding paths, and no
arbitrary output modes/ownership. Bound path depth/length, entry count,
per-file bytes (256 MiB) and total expanded regular-file bytes (16 GiB).
Verify the source digest again and the complete staged backup inventory.
Failure removes only the newly created staging tree. No active-cache
publication, restore or current ELF provenance claim. Require a trusted,
quiescent workspace; output quotas are not a hard decoder memory/time
sandbox. Unicode archived names and older non-IR-only archives are
intentionally refused. Directory staging from R1.3 remains available.

Combined CI pending. Next: verify ZIP and independent solid LZMA2 fixture
coverage on Windows/Linux, then native archive writing and round-trip
verification. Retain old archive tools until full parity is qualified.

## R1.5 — native archive creation and compression

R1.1–R1.4 passed all 15 BACKEND jobs at 4faf9c1
([47860488343](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47860488343)).
The Windows/Linux standalone tests required independent solid 7-Zip/LZMA2
fixtures. Native writing uses the same optional libarchive dependency.

```
ps2_backend_archive_cli create-ir-archive BACKUP zip 3 FRESH_DIRECTORY
ps2_backend_archive_cli create-ir-archive BACKUP 7z 1 FRESH_DIRECTORY
```

The input is an already verified unpacked IR-only backup. ZIP uses
deflate; 7z uses LZMA2; explicit compression level 1–9. Apply the same
portable filename/collision and expanded-size rules as the reader.
Require an existing ordinary parent outside the source and an absent
output directory. Write a private pending archive, extract it using the
bounded native reader into a fresh verification subdirectory, compare
the complete inventory and original receipt bytes by SHA-256, reverify
the source, remove verification files, then rename and hash the final
backup.zip or backup.7z. Emit ps2-ir-archive-v1 JSON with archive digest,
size, compression level, receipt digest and expanded file count/bytes
on stdout. The count includes the receipt. The caller can retain that
report separately. No source deletion, replacement or active-cache
publication. Requires temporary disk space for round-trip verification;
compression ratio/performance and byte-for-byte equivalence with 7-Zip
are not promised. No power-loss durability claim.

Tests independently read native ZIP output with Python zipfile and native
7z output with 7-Zip, check exact contents, native round-trip, output
refusals, invalid format/level and corrupted source. The archive package
is optional; no extra runtime dependency for the launcher. Combined CI
pending. Next: integrate verified backup inputs with existing known-IR
recovery, preserving all source and generation admission checks.

## R1.6 — authenticated backup reconstruction input

R1.5 passed all 15 BACKEND jobs at d0718e3
([47863082445](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47863082445)),
including independent ZIP/7-Zip readers of native-written archives.

```
ps2_backend_llvm_cli reconstruct-ir-backup ELF RECOMP SOURCE TOOLS BACKUP INVENTORY_SHA256 MANIFEST_RELATIVE FRESH_DIRECTORY TIMEOUT_MS
```

Select one legacy translation-cache.json by its exact relative path from
an unpacked, verified IR backup (including archive staging output).
Independently provide its backup-inventory.json SHA-256. Verify the entire
backup and selected manifest record, enforce the recovery layout and
historical profile/pipeline where present, refuse an output inside the
backup, and call the existing exact-known-entry reconstruction. It lowers
from the current ELF and verifies current lowering source, executable
entry ownership, ordered entries and reproduced IR hashes. Reverify the
backup before emitting backup-reconstruction.json, which binds the backup
inventory, selected receipt and existing reconstruction receipt. Neither
receipt authorizes runtime execution. Private reconstruction evidence may
remain on a failed reconstruction, matching the existing engine; no
canonical IR, native generation, history or active pointer is changed.
Do not automatically select an archive or trust its stored IR/object bytes
as executable authority. The existing automatic repair path remains
unchanged; explicit reconstruction is the integration boundary for R1.

Combined CI pending. Added fixture with a nested historical profile
receipt, exact reconstruction parity, wrong inventory digest, wrong
manifest selection, nested destination, changed backup bytes and a
self-consistent receipt with the wrong ELF. Next R2 maintenance and CLI
consolidation after acceptance unless further R1 requirements are found.

## R2.1 — native standalone maintenance policy

R1.6 initial CI (47865651647) failed both LLVM builds because the new
command used a UTF-8 conversion lambda declared in the patch-command
branch. Share the conversion helper across commands; retain the original
UTF-8 conversion semantics.

The existing SDK `prepare-disc` command accepts an optional final mode:
`prepare` (default), `existing`, `reuse`, `relink`, or `recover`.
These map directly onto the locked preparation engine's existing policies.
Existing requires authenticated canonical IR and may build a missing
profile; reuse requires an existing authenticated profile; relink forces
a new immutable generation from verified IR and retains the prior pointer;
recover uses the existing explicit known-entry repair policy. None
starts a guest or defers warm authentication. Default positional calls
remain unchanged. Invalid modes fail before preparation. The older
Python prepare_runtime_cache.py supports legacy llvmlite layouts and
entry-only seeds; those are not silently mapped to the native SDK.
refresh_known_ir.py also supports intentional lowering-source changes;
that operation remains explicitly outside this refactor's accepted
recovery scope. No Python deletion or canonical IR overwrite.
Combined R1.6/R2.1 CI pending; tests exercise cold refusal, warm modes,
missing profile reuse refusal and relink on a separate profile.

### R2.1 fixture correction

The 3ae360a run ([47866954510](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47866954510))
compiled both LLVM targets but failed initial-preparation on both platforms.
The new profile-1 creation/relink ran before the existing matched replay
whole-cache snapshot assertion. Move it after that assertion; keep the
original immutability comparison intact and assert every original path
has the original digest, with additions restricted to profile-1. No
production changes or weakened admission checks. All 15 BACKEND jobs
passed at 9365f11 ([47868832432](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47868832432)),
including both initial-preparation shards. R1.6 and R2.1 accepted.

## R2.2 — configuration-aware native maintenance

`prepare-disc-config WORKSPACE DISC BUILD CONFIG SOURCE TOOLS COMPILER PROFILE WORKERS TIMEOUT_MS [mode]`
uses the same native build-selection rules as run-disc-config and the
same maintenance policy dispatch as prepare-disc. Resolve BUILD relative
to WORKSPACE, select single/multi-config recompiler from CMakeCache.txt,
and authenticate the recompiler. Unlike replay, no runner is needed.
The existing explicit executable interface remains unchanged; no new cache
identity, implicit recovery, or guest execution. Fixtures compare warm
selection and full-cache immutability with the explicit interface, use an
isolated multi-config recompiler-only build, and reject bad configuration
and missing build paths. CI required.

Caller audit: build_sdbz_all_native.bat and probe_sdbz_all_native.bat use
prepare_runtime_cache.py and the historical llvmlite library and ISO/ROM0
probe. trace_sdbz_vblank.bat also uses that cache, and run_ps2_game.bat
retains its explicit historical overwrite/recovery workflow. Do not
redirect these callers to a different native SDK identity or alter their
historical probe semantics. run_ps2_game_cpp23.bat already delegates typed
replay to the native CLI, and matched neutral/Cross has a native path.
run_known_replays.py retains historical archive/trace comparison and
llvmlite semantics; refresh_known_ir.py permits intentional lowering-source
changes and is not equivalent to native exact reconstruction.

### R2.2 — VU1 capture inspection consolidation

`ps2_backend_cli vu1-capture-plan CAPTURE_DIRECTORY` exposes the existing
static VU1 builder's typed capture inventory without LLVM or a compiler.
Validate the 16 KiB microcode images, aligned in-range entry PCs, filename
FNV-1a64 identity and full SHA-256; retain the existing filename order,
slot bounds and maximum record count. Non-.bin evidence is ignored as
before. The static builder reuses the same reader for its opening and
closing inventories; no runtime admission, compilation or output writes
are performed by the standalone command. The report does not authorize
execution. Independent Python fixtures cover exact inventory, invalid
names/ranges/slots, changed or shortened bytes, redirected files where
supported, and read-only operation. Existing runtime VU1 tests retained.
Legacy build_vu1_aot.py also supports profiled/shared/diagnostic builds and
receipt-selected subsets; these are not replaced by the native static
builder or inspection command. CI pending.

## R3.1 — shared executable binary accounting

`ps2_backend_cli binary-accounting guest|native|coff-payload FILE`
provides the read-only accounting used by historical ee_ownership_binary.py.
Guest executable PT_LOAD bytes reuse the existing validated MIPS ELF32
mapping (stricter than the historical oracle). Native executable section
bytes support little-endian ELF32/64, ordinary COFF, Microsoft bigobj and
PE, including separate PE virtual bytes. COFF payload mode counts raw
initialized, executable, excluded and remaining object bytes, not a
prediction of linked image size. Require bounded header/table/section
ranges, refuse impossible aggregate raw byte totals, preserve the
256 MiB input limit of the existing binary reader, and bind output to
full SHA-256 observed before/after reading. No source writes, runtime
admission or guest execution. Python remains the independent oracle;
fixtures cover each format and malformed/truncated inputs. CI pending.

## R3.2 — shared function ownership reader

R2.2 configuration maintenance accepted at 1e475f9 (47871172551), and
VU1 capture inspection plus R3.1 binary accounting accepted at 8a92f77
(47873462857): all 15 BACKEND jobs passed in each run.

Move the existing strict patch PC parser and instruction/block ownership
inventory out of native_activation.cpp into the standalone backend,
preserving all checks, owner sets and error messages. Expose
`function-ownership METADATA [PC ...]` with SHA-256-bound function count,
unique PC/owner-reference/multi-owner PC counts, and sorted owners for
requested PCs (including unowned queries). Shared instruction and dispatch
ownership remain separate; duplicates within a function, incomplete
records, invalid PCs and inconsistent counts are refused. Older metadata
without owned_instruction_pcs is unsupported rather than guessed from
function extents. Does not read IR or ELF or verify provenance, and does
not replace emitted-IR overlap/graph diagnostics. Independent fixtures
cover mixed decimal/hex PCs, shared ownership, missing queries and strict
refusals. Existing patch admission callers retain unchanged checks. CI pending.

## R3.3 — emitted EE IR diagnostics

R3.2 accepted at c5b012d ([47875655794](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47875655794)),
all 15 BACKEND jobs passed.

`ir-diagnostics FILE` ports the per-module scan_details reader from
 audit_ee_function_overlap.py into standalone C++23. Scan guest PC
annotations, counted guest instructions, actual dispatch-switch entries,
label membership, internal/external guest-label edges and terminal blocks.
Retain the historical annotation-only fallback, first guest-definition
boundary, duplicate annotation occurrence count and distinction between
emitted labels and dispatch entries. Full file SHA-256, 256 MiB read bound,
unsigned 32-bit PC bound; no LLVM SDK dependency. Python oracle fixtures
exercise CRLF, helpers, multiple guest functions, external labels, missing
cases, repeated annotations and empty inputs. This is a textual convention
reader, not a general LLVM parser, architectural CFG proof or runtime
admission. Cross-module overlap and shared-tail aggregation remain next.
CI pending.

## R3.4 — cross-module IR coverage and shared tails

R3.3 accepted at 94e9f15 ([47878063643](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47878063643)), all 15 BACKEND jobs passed.

`ir-overlap DIRECTORY` scans one flat, quiescent IR directory using the
shared emitted-IR reader. Report unique/module-scoped instruction and
block counts, duplicate annotations, exact coverage/strict containment/
partial/PC-only pair classes, terminal candidates, per-module summaries
and closed multi-block shared-tail candidates. Tail equality requires
observed membership and both internal and external edges; eliminate
nonclosed regions and terminal-free cycles, and exclude components with
edges into such cycles. Candidate evidence is not execution equivalence.
Hash every .ll input and recheck the directory inventory and file hashes
before reporting. Limit to 65,536 files and existing 256 MiB per-file read
bound; do not use against a live changing cache. All tail regions are
reported with numeric PCs, not Python's top-N hex display. This first
increment does not replace discovery provenance, object-size joins,
ranked reports or the historical full audit. No performance claim yet;
large-cache memory/time measurement is still required. Independent Python
oracle fixtures cover containment, shared/partial/PC-only coverage,
closed tails, cycles and mixed exit/cycle exclusion. CI pending.

## R3.5 — discovery evidence and attribution

R3.4 accepted at 71d60ff ([47881252538](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47881252538)), all 15 BACKEND jobs passed.

`ir-overlap DIRECTORY METADATA SNAPSHOT|- ELF|- LEDGER|- [LOG ...]`
adds historical discovery attribution to the existing coverage reader.
Require metadata filenames to match the actual IR inventory (portable
basename normalization) and unique entries; optional source snapshot must
match the static entry set. Ledger must be explicitly paired with the
original ELF and match its SHA-256. Positive runtime log markers are
ported from ee_discovery_evidence.py, keeping table siblings separate
from confirmed misses. Unbound logs and snapshot are caller-supplied
historical evidence, not authenticated runtime truth. Report nonexclusive
source counts, other emitted module coverage, earlier inventory coverage
(not necessarily compilation order), and separate dispatch owners. Bind
all read inputs to hashes and recheck before returning. Strict aligned
32-bit PCs, duplicate normalized map key refusal, 256 MiB text bound;
no ledger writes, source provenance changes or runtime admission. Python
attribution and ledger reader remain the differential oracle. CI pending.

## R3.6 — object inventory and IR coverage join

R3.5 accepted at da55dde ([47883929672](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47883929672)), all 15 BACKEND jobs passed.

`ir-object-audit DIRECTORY OBJECTS_JSON [ELF|- LIBRARY|-]` combines the
existing overlap and executable-section readers for one flat, quiescent
IR/object inventory. Require a complete receipt, exact row count and byte
total, one-to-one basename mapping, IR SHA-256 and object SHA-256/size,
ordinary local files and no extra modules. Historical input paths are
only basename labels, never opened. Recheck all evidence before report.
Include object totals even for modules without guest annotations, per-module
sizes, native executable bytes per unique guest PC and optional descriptive
ELF/library sizes and hashes. Existing 256 MiB per-file diagnostic bound
applies to the linked library too. Shared-module indexes are explicitly
unsupported by this flat reader; existing admission verification unchanged.
No claim that the supplied ELF/library corresponds to the receipt, that
native bytes can be attributed to duplicate PCs or that compiler/target
identity was admitted. Independent Python differential/refusal fixtures.
Combined discovery/object reporting and ranked output remain future work.
CI pending.

## R3.7 — shared inventories and combined reporting

R3.6 accepted at 973920a ([47885930718](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47885930718)), all 15 BACKEND jobs passed.

Extract checked physical path resolution from the existing matched-module
verifier; retain its scope, index, receipt, local duplicate and blob
verification, and keep the existing hash-returning API. Object diagnostics
support a matched generation arm's content-addressed IR/object inventories
when either index exists, using receipt IR/object digests and logical
module names. Reverify both inventories after scanning. The flat path
remains unchanged in scope. Extended command:
`ir-object-audit DIRECTORY OBJECTS_JSON ELF|- LIBRARY|- METADATA SNAPSHOT|- LEDGER|- [LOG ...]`.
Combined discovery attribution and object accounting reuse both readers.
Only a paired ledger uses the ELF for discovery identity; other ELF/library
metrics remain descriptive. No matched-generation admission or current
source verification claim. Independent compacted fixture compares logical
flat/compacted reports and rejects corrupt blobs, local copies and indexes.
Still subject to diagnostic file-size bound and quiescent workspace; no
large-cache performance claim. CI pending.

## R3.8 — ranked diagnostics

R3.7 accepted at 74bf3b6 ([47888214039](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47888214039)), all 15 BACKEND jobs passed.

Both overlap and object audit support an explicit leading --top=N (1–1000).
Retain at most N candidate rows per ranking while counting all pairs and
terminal candidates. Sort by descending shared PC count, owner count or
native byte count, with deterministic logical module/PC tie breaks and
ordered terminal-member ties. Rank multi-block tails by guest PC count
and module pair; retain traversal order on ties. Numeric PCs match native
report conventions. In ranked mode replace the unrestricted tail list
with largest_shared_tail_regions; default unranked behavior is unchanged.
Full module details, inventory hashes, object totals and discovery evidence
remain available. Native module rankings follow the Python guest-module
scope; annotation-free objects remain in the complete inventory and totals.
Independent differential fixtures cover limits, ties, aggregate preservation,
object joins and flat/compacted parity. Ranked-row count is bounded, not
analysis graph memory or individual candidate size. No performance claim,
no execution equivalence or admission changes. CI pending.

## R3.9 — shared runtime report and provenance reader

R3.8 accepted at c656125 ([47890706162](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47890706162)), all 15 BACKEND jobs passed.

First increment: extract the native finalizer's existing stopped-report
schema, dispatch bound, low GPR array length and receipt projection into
standalone C++23, used by the finalizer and stopped-report CLI. Bind parsed
bytes to full SHA-256, check ordinary files and recheck after reading;
retain the 256 MiB input bound and strict JSON parser. No new execution
or admission policy, no register element interpretation or new receipt
fields. The historical runtime-observation CLI checks stopped snapshot,
report/presentation field agreement and unsigned presentation counters,
explicit provenance schema, source revision, flags and environment.
Preserve optional worker/runtime profile JSON without interpreting it.
No timing/log/PPM matching, archive integrity, binary authentication or
replay equivalence claim. The historical Python baseline fixture is the
independent oracle for the overlapping counters and provenance fields.
Retain existing native finalizer integration tests. CI pending.

Reader audit: native session finalization is the production report consumer
being consolidated; historical audit_runtime_baseline.py additionally reads
ZIP CRC, timing samples and PPM captures; analyze_m2_dispatch_trace.py
consumes final-report dispatch/clock evidence and optional IOP catalogue;
packed_profile_compare.py compares experiment-specific registration slots.
The latter timing/trace/profile work belongs to R4. Keep historical
archive and replay workflows, CI glue and differential oracles intact.

## R4.1 — historical timing and throughput analysis

R3.9 accepted at 2af6be8 ([47892907964](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47892907964)), all 15 BACKEND jobs passed.

`runtime-timing REPORT PROVENANCE LOG [FIRST_DISPATCH LAST_DISPATCH]`
reuses runtime-observation for report/provenance checks, parses historical
EE progress/timing lines and verifies one terminal sample against final
dispatch and field counts. Retain cumulative counter monotonicity, exact
unsigned counts, finite nonnegative decimal times, positive interval time,
whole-run and sampled late-window rates, and presentation-call rate.
Default 35,000,000–39,500,000 dispatch window matches the Python oracle;
choose the first sample at or beyond each boundary, not interpolation.
Missing or same-dispatch boundaries yield null. Retain only previous,
terminal and selected samples; input bytes remain subject to the 256 MiB
bound. Refuse malformed recognized lines and rows after the terminal
(stricter than Python's regex filtering). Recheck SHA-256s of all three
inputs. Independent archive fixture tests sampled boundaries, missing
windows, CRLF, malformed and mixed-run records, and unchanged input bytes.
No capture/CRC validation, exact frame measurement, matched admission or
performance improvement claim. CI pending. R4.2 capture/PPM evidence next.

## R4.2 — runtime capture evidence

R4.1 accepted at 128767e ([47895149407](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47895149407)), all 15 BACKEND jobs passed.

`runtime-capture REPORT PROVENANCE LOG RAW_PPM|- DISPLAY_PPM|- [FIRST_DISPATCH LAST_DISPATCH]`
reuses timing analysis and the strict report reader. Canonical runtime P6
RGB8 reader verifies three header lines, positive uint64 dimensions and
exact binary payload length without multiplication overflow; hash and
recheck all explicit inputs. The per-file 256 MiB diagnostic bound still
applies. Raw capture must match gpu_display dimensions and file_written;
display-corrected capture gets an independent receipt, not an assumed
pixel or dimension relationship. Optional images use explicit '-' rather
than silently swallowing missing paths. Aspect transitions are recorded by
the timing reader, preserving historical values and recognizing 21:9/32:9
as an intentional extension. Python archive oracle covers shared fields,
missing captures, binary whitespace pixels, malformed/overflowing headers,
report mismatches, and unchanged files. No general PPM decoding, archive
integrity, matched execution or presentation equivalence claim. CI pending.
Next R4.3 runtime archive reader; retain existing recovery archive scope.

## R4.3 — historical runtime archive observations

R4.2 accepted at 861a8f2 ([47897525848](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47897525848)), all 15 BACKEND jobs passed.

`ps2_backend_archive_cli runtime-archive ARCHIVE SHA256 FRESH_SCRATCH [FIRST_DISPATCH LAST_DISPATCH]`
uses the existing optional libarchive target and ZIP seekable reader.
Require expected full archive digest and central directory; read all
entries to completion (including ignored members) for decoder/CRC checks.
Reuse portable path/collision validation and existing 256 MiB per-file,
16 GiB total expansion and 262144-entry bounds. Reject linked, encrypted,
sparse or unsupported entries. Only the exact five root-level evidence
members are staged into a fresh caller-selected scratch directory; no
arbitrary extraction. Require first-boot.json, replay-provenance.json and
boot.log; raw and display PPMs are optional. Bind staged evidence hashes
to the archive bytes read, reuse shared runtime-capture analysis, recheck
archive digest, remove scratch on success and attempt cleanup on failure.
Trusted quiescent workspace only; decoder limits are not a time/memory
sandbox. No changes to recovery reader/writer, admission or launcher.
Independent Python ZIP fixtures cover optional members, corrupt ignored
payload, duplicates, links, traversal, missing evidence, digest and
scratch refusals. Historical ZIP only; 7z runtime archive support is not
introduced. CI pending. Next R4.4 EE PC profile/owner attribution.

## R4.4 — EE PC profile accounting

R4.3 accepted at 9426e02 ([47909238640](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47909238640)), all 15 BACKEND jobs passed after Actions recovery.

`ee-pc-profile CSV LOG METADATA nested|flat [FIRST_DISPATCH LAST_DISPATCH]`
ports ee_late_profile.py pure profile accounting. Reuse patch_pc, preserve
metadata order's first block owner candidate (not minimum PC or confirmed
execution owner), report ambiguous PC count/inclusive time and unresolved
time. Metadata accepts historical block-only records; do not use patch
admission validation as a prerequisite. Check unique aligned PCs, canonical
unquoted numeric CSV, single matching summary, exact uint64 sums, overflow,
nested consistency and the historical -1024/+1025 dispatch tolerance.
Bound row count to summary (1..1,000,000) and input files to 256 MiB each;
rank all candidate owners and top 100 entries by inclusive time with
stable PC ties. Count-only identity matches compact sorted Python JSON,
not measured time. Bind CSV, log and metadata to exact input hashes and
recheck before returning. Differential fixtures execute the original pure
Python analysis functions without importing experiment orchestration.
No matched workload/runner authentication, new runtime execution,
full ownership claim or performance improvement claim. CI pending.
Retain historical experiment orchestration; paired aggregation and
worker/trace readers remain to be migrated.

### R4.4 — paired profile aggregation

R4.4 first increment accepted at 485ab02 ([47911467902](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47911467902)), all 15 BACKEND jobs passed.

`ee-pc-profile-pair CSV_A LOG_A CSV_B LOG_B METADATA nested|flat [FIRST_DISPATCH LAST_DISPATCH]`
reuses two fully validated raw profile observations with shared metadata,
window and mode. Recheck all five input hashes, join historical candidate
owners including one-sided owners, and preserve per-run native, nested,
remaining and non-idle counts. Sort means using exact integer/half-unit
parts without overflowing a uint64 sum; integral means retain uint64,
fractional means use floating-point JSON and may round at large values.
Report both profiles and count identity agreement, not a matched execution
or verified owner claim. Independent original Python aggregate fixtures
cover reordered and missing owners, unequal counts, fractional means,
large counters and malformed evidence. CI pending. R4.5 worker profile
comparison next; retain historical replay authentication and orchestration.

## R4.5 — VU1 worker profile comparison

R4.4 paired aggregation accepted at 37cfde9 ([47914145699](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47914145699)), all 15 BACKEND jobs passed.

`vu1-worker-compare CONTROL EXPANDED slots|packed-p8` reads explicit
worker delta JSON objects, checks unique uint64 registration indices,
exact corresponding PC/opaque code identity and unsigned measured counts,
retains duplicate non-target identities, and reports exclusive ns/pair
and relative rates (undefined values null). Preserve checkpoints as raw
arrays and report equality without treating it as workload proof. The
general slots mode is independent of the SDBZ experiment; packed-p8 mode
preserves the original five PC/FNV identity gates, positive measurements
and three additional-transform flags. The 1,000,000 row and 256 MiB
per-input bounds apply. Strict input types, exact-byte SHA-256 and closing
rechecks; no authentication of code bytes, runner, checkpoint identity or
matched execution. Compare shared outputs with original Python
packed_profile_compare.py and fixture, cover duplicate slots, identity
mismatch, missing/unmeasured targets, null rates and generic mode. CI
pending. R4.6 trace analysis next; retain experiment orchestration.

## R4.6 — M2 dispatch trace analysis

R4.5 accepted at 1be0b19 ([47916090785](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47916090785)), all 15 BACKEND jobs passed.

First increment: `m2-dispatch-trace LOG REPORT [TOP MAX_RECORDS [CATALOG|- [REVISION]]]`
ports analyze_m2_dispatch_trace.py's host boundary accounting, final
record per retained index, repeat and coverage counters, fixed phase
boundaries, stable hot PC/transition ranking, final invocation flags,
first/last IRQ and committed RPC annotations and optional catalogue
count comparison. Preserve historical retained-index limit behavior;
new indices beyond the limit are not retained, and repeat counts refer
to retained indices. Limit top 1..64 and retained indices 1..1,000,000
(default 12 and 200,000). Canonical ASCII tokens, unrelated/unrecognized
lines ignored; refuse overflowing matched dispatch/PC values, invalid
JSON and explicit non-stopped snapshots. Log strings emitted in JSON
must be valid UTF-8. Retain historical reports without snapshot_kind.
Exact-byte digests for all explicit inputs and closing rechecks; revision
and catalogue ELF identity are descriptive only. Python differential
fixtures cover deduplication, out-of-range records, truncated coverage,
phases, event context, flags, catalogue, empty trace and refusal cases.
No runtime admission or instruction/cycle attribution. R4.6 CI pending. Audit EE/VU0
trace comparators next, retaining independent validation tools.

### R4.6 — EE instruction order validation

M2 analysis accepted at 23c3ba9 ([47917938997](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47917938997)), all 15 BACKEND jobs passed.

`ee-instruction-trace NATIVE [REPORT|- LOOP_PCS|- [REFERENCE PROVENANCE]]`
ports compare_ee_instruction_traces.py canonical CSV validation, strict
attempt ordinals, aligned PC and exact opcode words, mandatory bounded
footer/range, optional stopped report and contiguous captured loop checks.
An explicit reference and nonempty caller provenance are paired; validate
nondecreasing external timestamps and exact PC/opcode prefix (extra rows
only for truncated native capture). Preserve cycle-neutral conclusions;
report only supplied reference cycle span, no extrapolation or hardware
verification. Bound each table to 1,000,000 rows and 256 MiB input,
accept BOM/CRLF and unquoted decimal/hex fields (not arbitrary CSV
quoting or Python integer syntax). Hash exact bytes and recheck inputs.
Python differential fixtures cover equal-cycle issue, truncated/complete
alignment, captured-loop gaps, malformed footer, bounds and mismatches.
Keep existing independent Python acceptance tool and workflow unchanged.
CI pending. Next VU0 architectural trace comparison.

### R4.6 — VU0 architectural trace comparison

EE instruction trace accepted at d5dc2f4 ([47920095755](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47920095755)), all 15 BACKEND jobs passed.

`vu0-trace-compare REFERENCE CANDIDATE` compares the existing VU0 JSONL
format, exact program digest and complete supplied initial state, sequential
steps, instruction words, VI/VF lanes, pipeline/branch/status and data-memory
digests. Exit 0 match, 1 architectural difference, 2 malformed/incompatible
input. Preserve length-mismatch precedence and retain first 100 differences
with the total count. Drain both streams before returning a result, bound
inputs to 256 MiB, lines to 1 MiB and steps to 1,000,000 per trace, and verify
exact read bytes and closing SHA-256. Strict JSON, uint32 instruction and
register words, integer counters and boolean flags; partial initial states
are permitted as in the original oracle, with supplied known fields checked.
No independent program authentication or hardware verification. Existing
candidate/PCSX2 producers, run_differential.py and vu0-differential CI retain
the independent Python comparator unchanged. Differential and refusal fixtures
included; CI pending. Next R4 acceptance and R5 caller audit.

Initial VU0 CI at 78e75af ([47922390688](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47922390688)) passed 13/15; standalone tests exposed the
historical numeric m_bit fixture and Windows 8.3 TEMP alias. Accept only
boolean or 0/1 integer m_bit, comparing equivalent flag values as the
Python oracle does; retain all other strict types and path protections.
Use resolved fixture paths. Corrected CI pending.

## R5.1 — Read-only native LLVM IR verification

Audit actual default-branch callers before migration: verify_ir.py remains
in independent LLVM-to-C tests, historical patch builds and native source
fingerprints. Do not replace that script or its provenance. Existing native
SDK emission already covers supported production preparation. C23 inventory
and bundle builders belong to separate LLVM-to-C validation; hosted fixture
cache and setup helpers remain CI orchestration. Historical cleanup and
experiment-specific build scripts are not blanket migration targets.

`ps2_backend_llvm_cli verify-ir INPUT.ll|DIRECTORY` supports one explicit
textual IR module or a nonrecursive directory of .ll modules. Reuse LLVM 22
assembly parser and verifier without initialization of a target machine,
retargeting, lowering or writing objects. Bound 100,000 modules, 64 MiB
per module and 16 GiB total. Sort filenames, verify exact read bytes and
closing inventory/digests. Return module names, sizes, hashes, SDK version
and aggregate byte count only after all inputs pass. No glob expansion,
bitcode, recursive inventory, admission, object receipt or production
cache changes. Require an ordinary quiescent input path. Extend the existing
native emit CI fixture with valid modules, exact hashes, empty inventory,
parse/verification failures and input immutability. CI pending.

## R4 acceptance

Corrected VU0 at adccef9 ([47924055329](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47924055329)) passed all 15 BACKEND jobs. R4.1–R4.6 accepted within
the implemented diagnostic scope. Timing and sampled throughput are not
hardware cycle estimates; PPM and archive observations are not rendering
parity or recovery authority; PC/worker/dispatch accounting is not matched
experiment authentication; EE trace alignment is cycle-neutral and VU0
comparison is evidence-only, not independent program or hardware proof.
Retain Python differential references, PCSX2 validation, experiment
provenance and matched replay checks. No runtime performance improvement
claimed from diagnostic migration.

## R5.2 — Native artifact inventory

`artifact-inventory DIRECTORY all|ir` reuses ordinary directory/file
checks and parallel exact-byte digests for explicit recursive developer
inventories. All mode includes every regular file; ir mode selects .ll
and .bc, as in audit_c23_inventory.discover. Refuse links/reparse points,
special entries, empty selections and excessive inventory sizes (100,000
entries, 32 components, 4096 UTF-8 path bytes, 64 GiB selected bytes).
Hash and re-enumerate with closing digest checks. Output relative generic
paths, SHA-256, sizes and totals; does not authorize admission or verify
compiler or source provenance. Require trusted quiescent input; do not
write output inside the inventory. Compare IR selection and hashes against
unchanged independent Python audit. No conversion, compiler invocation,
cleanup, or legacy wrapper removal. R5.2 CI pending.

R5.1 accepted at 5935054 ([47925947720](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47925947720)), all 15 BACKEND jobs passed.

## R5.3 — Verify a prior artifact inventory

Reuse R5.2 for a complete comparison against a previously recorded
observation. `verify-artifact-inventory DIRECTORY RECEIPT EXPECTED_SHA256`
requires an ordinary external receipt, a caller-supplied exact lowercase
SHA-256 and a complete strict JSON match with the observed inventory.
Receipt limit 256 MiB; the existing inventory limits still apply. Refuse
wrong digest, invalid/duplicate schema keys, altered or extra selected
artifacts, type differences and receipts within the input tree. Rehash
receipt at close. No automatic restore, cache admission, compiler/source
identity or new trust in an unauthenticated receipt. This ports the
reusable inventory comparison pattern from prepare_c23_aot.py and hosted
fixture cache verification without replacing their independent source,
toolchain or build-specific gates. CI pending.

## R6 — Initial caller and retirement audit

Review at 7f141e5 with default-branch code search cross-checked against
native launcher/build paths and this PR's changes. This is a scoped caller
audit, not proof of absence of external callers or a complete dynamic call graph.

| Family | Actual remaining dependency / disposition |
| --- | --- |
| Native launcher transport | launcher/CMakeLists.txt requires native CLIs; native_launcher_backend.py is retained by test_options, test_settings, test_projection, test_session and native-raylib-launcher CI as independent reference. No production fallback. |
| Native host bootstrap and replay | build_ps2_cpp23.bat disables Python discovery and BUILD_TESTING; run_ps2_game_cpp23.bat calls run-disc-config-stream. Legacy run_ps2_game.bat still selects its historical Python path unless --cpp23 is used. |
| Boot/layout and maintenance | run_ps2_game.bat invokes resolve_ps2_boot.py, r5900_layout.py, recover_translation_cache.py, refresh_known_ir.py, prepare_runtime_cache.py, run_known_replays.py and run_boot_session.py. build_sdbz_all_native.bat, run_sdbz_cdvd.bat and run_sdbz_native.bat still reference legacy preparation. Preserve distinct cache identities and historical overwrite/replay semantics. |
| Patch wrappers | launch_ps2_gui.py and launch_ps2_gui_patch.py still use legacy direct/patch options, preparation, live group control and optimized/data launch paths. Historical replay scripts and ps2-patches CI depend on those paths. |
| IOP/VU1 and LLVM-to-C | build_iop_aot.py and build_vu1_aot.py remain callers of the C23 bundle, legacy batch and original acceptance tests; verify_ir.py participates in independent LLVM/C23 tests. |
| SDK/ROM0 | ensure_wgpu_native.py remains in legacy run_ps2_game.bat; native graphical provisioning is already Python-free. ensure_openps2bios.py remains in run_sdbz_native.bat and ROM0 tests; no equivalent automatic latest-release workflow has been qualified for retirement. |
| Provenance | provenance.cpp hashes run_game.py, verify_ir.py, shared_ee_ir.py, link_native_objects.py, native_alu_certificate.py. Keep their bytes unchanged without a versioned identity migration. |
| Evidence/CI | Retain Python R1–R5 reference implementations, PCSX2 comparator, hosted fixture cache, setup helpers, C23 audit, and historical research drivers. |

Do not delete an implementation merely because a native alternative exists.
Retirement requires no remaining production/legacy/test callers, equivalent
qualified replacement for the supported use, and preservation of historical
provenance. Current native production already meets its execution-dependency
boundary; no candidate deletion is justified by this audit. Recheck R5 CI
and document final scope before declaring R6 complete. Separate retirement
of legacy defaults and historical cache formats requires explicit scope and
qualification; do not silently switch defaults.

## R5/R6 final acceptance

R5.3 at a1b417c passed all 15 BACKEND jobs. R5's bounded read-only
verification and inventory tools are accepted. R6 is complete within the
agreed retirement scope: no qualifying deletion identified. Retain the
legacy, reference, provenance and CI paths described above. No extra
implementation or local retail test required for this PR's acceptance.
