# Native C++23 refactor roadmap

Baseline: merged PR #205, main 55a1858. The native launcher already has no
Python execution dependency. This refactor removes remaining useful Python
production/maintenance logic, consolidates native interfaces, and avoids
rewriting independent reference implementations solely to reduce file counts.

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
