# Native runtime performance — A5

## A5.3.1 — GS packed-direct

Opt-in typed P40 selection. Do not promote the renderer option by default.
Private deterministic retail evidence retained locally: cold and warm control
and recovered-generation packed-direct candidate all reproduced the same
40 million dispatches, 2,509 fields, 382,637 native VU1 runs, 446,587,399
native pairs, zero fallbacks, 91 admissions, exact sampled dispatch traces
and four exact framebuffer captures. Report differences were confined to
three host worker timing counters. Runner and bridge hashes matched. The
candidate reused canonical IR but had a different native generation and
cold ORC object cache (91 misses). On the identical 35,004,416 to
39,493,632 progress-sample window, warm control 21.405026 Hz and candidate
21.412818 Hz: no meaningful gain demonstrated. Compare warm OFF/ON on the
recovered generation before performance attribution.

## A5.3.2 — Host ThinLTO (opt-in)

Reuse the pinned R5900 `EE_HOST_RUNTIME_IPO` Release configuration for
`ee_core`, `iop_cpu`, and `ee_game_runner`. The SDK Clang GNU driver
uses ThinLTO for IPO; retain actual Ninja command/build logs to verify
`-flto=thin` at compile and link. Host PGO explicitly OFF. No change to
guest IR, static VU1 objects, renderer policy or production defaults.

From the existing native SDK developer prompt, with the current baseline
host tools and static VU1 manifest intact:

```bat
call scripts_r5900\build_ps2_cpp23.bat --thinlto "%VU1_MANIFEST%"
ninja -C build-ps2-native-thinlto -t commands ee_game_runner > "%EVIDENCE%\thinlto-commands.txt"
set "PS2_CPP23_CLI=%CD%\build-ps2-native\ps2_backend\ps2_backend_llvm_cli.exe"
set "PS2_CPP23_BUILD=%CD%\build-ps2-native-thinlto\replay"
call scripts_r5900\run_ps2_game_cpp23.bat "%GAME_RUNTIME%\a5-discovery.json" "%EVIDENCE%\thinlto-warmup" 5 8 128
```

The baseline LLVM CLI and the explicit baseline bridge in the existing
settings remain selected. The isolated replay directory holds the
candidate runner and byte-compared copies of baseline translation tools;
the canonical guest IR and immutable generations must remain intact.
Do not rebuild or select a different emitter, recompiler or bridge just
for the host experiment. Run an initial candidate warm-up if runner
identity causes a new ORC namespace; require matching generation, bridge,
controller, VU1 and admission identities and warm cache counters before
timing. Compare exact dispatch trace, four framebuffer captures and raw
guest report against the matched baseline. Collect repeated rotated
control/candidate runs using the same packed-direct-disabled setting.
A configured or built candidate is not a performance acceptance result.

## A5.3 follow-up — native emission identity separation

The native generation and batch receipt currently authenticate the entire
LLVM CLI executable hash. Configuration-only session-planner changes
therefore invalidate otherwise reusable emission outputs. Investigate
a dedicated emission component or executable and exact emission-relevant
source, compiler, LLVM, ABI, optimisation and link identities; distinguish
generation, object-cache, runtime supervision and runner identities.
Require explicit versioned compatibility, immutable receipts, verified
reuse and fail-closed validation. Never replace the current executable
digest with an unauthenticated version string. Test planner-only reuse and
invalidation for changed lowering, optimisation, ABI, compiler and
emitter implementation. Schedule independently of retail comparisons.

## Remaining sequence

Host PGO, full EE IR PGO (including newly admitted ORC modules), combined
acceptance, then fresh EE/VU1/IOP/GS attribution. Keep profiling runs
separate from throughput runs and compare sustained gameplay using the
same dispatch sample window. Target 59.94/60 Hz, preferably 72 Hz.
