# Continuation — native C++23 PS2 backend migration

Read [AGENTS.md](AGENTS.md), [backend README](ps2_backend/README.md),
[launcher guide](docs/native-raylib-launcher.md) and
[retail qualification](docs/native-retail-qualification.md).
Earlier implementation checkpoints, recovery results and performance
experiments are retained in the [migration history](docs/native-backend-migration-history.md).
Live repository and actual CI state take precedence over this handoff.

## Active work — 2026-12-07

- Repository: https://github.com/twist84/MIPS-To-LLVM-IR-To-C
- [PR #205](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/pull/205),
  branch `feature/cpp23-backend`, base `main`.
- Implementation checkpoint: [bef0c51](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/commit/bef0c519e59ec46fcb19b92b5c6086697b8abc16).
- Pinned R5900: `f1766b9ce3851f1471fb4dfb36668c4c5d3600aa`.
- Pinned R3000A: `b9133c7cd7ab4685ccc1c3c8e6f9cf011b708a4c`.

| Stage | State |
| --- | --- |
| B1–B9 | Accepted (historical retained optimized pairs deferred) |
| B10 | Retail accepted; visual live-patch effect explicitly deferred |
| Startup consolidation | CI and short retail timing smoke accepted |
| B11 | Native-only launcher accepted (22/22 required CI jobs) |
| Merge | Explicit approval required |

Last accepted backend implementation before B11: [ae137f8](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/commit/ae137f8ef3a2c4b8c433a5e55d69b10656af1381),
[BACKEND 15/15](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47845034627).
B11 [BACKEND](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47851172757),
[GPU](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47851172872)
and [launcher](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/47851173101)
all passed at bef0c51: BACKEND 15/15, GPU 5/5, launcher 2/2. All 22
actual jobs completed successfully. No further implementation work is required
for the agreed migration scope.

## Next actions

1. Await explicit squash-merge authorization. The maintainer approved the
   native-only launcher implementation, not the merge.
2. Verify the live PR head, mergeability and documentation-only gate before
   merging. Preserve the validated bef0c51 implementation and submodule pins.
3. No further retail test for the accepted scope unless a regression or
   uncovered requirement justifies it. Keep unrelated LLVM-to-C work separate.

## Accepted local evidence

- Retail unpatched P40 ORC and warm persistent discovery passed 40M dispatches.
- Embedded Full replay and progressive Hybrid JIT accepted with graceful
  shutdown; see `18200.7z`. `13332.7z` acknowledged seven interactive
  transitions with 42,188,797 dispatches and 2,602 successful presentations.
  The maintainer did not observe a camera change and deferred visual live
  patch support. Do not claim that the visual effect is qualified.
- `2860.7z`: profile-5 generation-6, startup admission 37.970 s plus
  post-patch 26.944 s, total 64.914 s; closing validation 27.028 s.
  Prior omitted phases mean the approximately 50 s saving is estimated,
  not a matched end-to-end measurement. Final receipt authenticated,
  3,956,737 dispatches, 58/58 presentations, zero ordinary discovery,
  graceful exit 0. This short test did not exercise VU1 gameplay;
  separate recovery receipt not included.
- NTFS V3 incremental validation is deferred: full SHA-256 was faster
  than the all-file pilot and the selective arm gave no material gain.
  Leave `PS2_CPP23_INCREMENTAL_VALIDATION` unset.
- The user confirmed the empty `slot1.ps2` used in qualification was
  disposable; do not generalize this permission to other cards.

## Production boundary and safe refusals

The native launcher uses the C++23 backend for catalogue, import, replay,
recovery and Direct Boot/Game/raw runner. No Python path or opt-out toggle
is saved. The old Direct tool transport identifiers are kept for compatibility.
The standalone legacy Python scripts remain available separately and five
reference scripts remain required as provenance bytes, not executable
dependencies. Historical retained optimized pairs require standalone legacy
tools; the launcher refuses rather than silently substituting another mode.

Keep exact source, toolchain, environment (including PATH/INCLUDE/LIB/LIBPATH),
ownership and artifact checks. Use the same successful x64 developer prompt;
do not repeatedly prepend the LLVM SDK to PATH. Preserve existing generation
directories, canonical IR, discovery journal and recovery receipts. Rebuild or
explicitly recover only when actual tool/source identity requires it.

Recovery exceptions remain ZIP ingestion, intentional lowering-source changes,
arbitrary legacy pointer migration, historical native artifact reuse,
unverifiable provenance, nonreproducible inventories, and guaranteed
power-loss durability. Injected/mixed patch groups retain restart-only
restrictions. Use `[BACKEND]`, `[BACKEND][GPU]` and `[DOCS]` as appropriate.
Prefer CI and precise evidence over repeated local testing.
