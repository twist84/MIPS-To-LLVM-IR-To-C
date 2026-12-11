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

## A5.3.3 — Host PGO (opt-in)

The matched packed-direct and ThinLTO retail runs reproduced exact traces,
framebuffers, admissions and guest reports apart from three worker timings.
Warm late rates: control 21.439 Hz, packed-direct 21.645 Hz, ThinLTO 21.677 Hz.
No performance promotion from single comparisons.

Use the same static VU1 manifest, baseline emitter and bridge, generation,
settings, controller and discard-write memory card as A5.3.2. Build the
instrumented host in a separate directory (atomic Clang instrumentation,
ThinLTO on). The native supervisor strips inherited LLVM_PROFILE_FILE;
the runner's working directory is the fresh session, so default.profraw
is retained there on normal termination. Do not set a global override.
Exclude training from throughput comparisons.

```bat
call scripts_r5900\build_ps2_cpp23.bat --pgo-generate "%VU1_MANIFEST%"
set "PS2_CPP23_CLI=%CD%\build-ps2-native\ps2_backend\ps2_backend_llvm_cli.exe"
set "PS2_CPP23_BUILD=%CD%\build-ps2-native-pgo-generate\replay"
call scripts_r5900\run_ps2_game_cpp23.bat "%GAME_RUNTIME%\a5-discovery.json" "%EVIDENCE%\pgo-training-01" 5 8 128
python tools_r5900\merge_host_pgo.py --sdk "%PS2_CPP23_SDK%" --build "%CD%\build-ps2-native-pgo-generate" --reference "%EVIDENCE%\thinlto-02" --training "%EVIDENCE%\pgo-training-01" --output "%EVIDENCE%\host-01.profdata"
call scripts_r5900\build_ps2_cpp23.bat --pgo-use "%VU1_MANIFEST%" "%EVIDENCE%\host-01.profdata"
set "PS2_CPP23_BUILD=%CD%\build-ps2-native-pgo-use\replay"
call scripts_r5900\run_ps2_game_cpp23.bat "%GAME_RUNTIME%\a5-discovery.json" "%EVIDENCE%\pgo-use-01" 5 8 128
call scripts_r5900\run_ps2_game_cpp23.bat "%GAME_RUNTIME%\a5-discovery.json" "%EVIDENCE%\pgo-use-02" 5 8 128
set "PS2_CPP23_BUILD=%CD%\build-ps2-native\r5900"
```

The offline development-only Python merger verifies the completed retained
workload, session digests, exact normalized reports, dispatch traces,
four images, admission records and input policies, plus the recorded
instrumented runner and SDK hashes. Require nonempty profile counts.
The USE build checks the merged profile digest and exact build identity
including pinned R5900, clean tracked runtime sources, parent CMake and
common tree, compiler/profdata versions and hashes, training command
inventory, runner and VU1 manifest/receipt. Existing stale-profile errors
remain fatal. The local receipt is evidence from a trusted development
workspace, not a cryptographic signature or proof against hostile edits.
Do not commit private training artifacts. Retain both build directories’ host-pgo-commands.txt, the training
host-pgo-build.identity, build logs, training receipt/profile and both PGO
candidate sessions. USE rechecks the qualified profile and training identity
after compilation and requires the expected ThinLTO/profile-use flags. Verify strict flags and compare warm PGO to the matched warm
ThinLTO control; repeat rotated arms during combined acceptance.

## A5.3.4a — Full EE IR PGO input inventory

Host PGO matched all retained guest observables. Warm 25.197 Hz versus
21.677 Hz for ThinLTO (+16.23%); leave opt-in pending rotated comparisons.
Prepare the full AOT and admitted ordinary ORC input inventory from the
same stopped, unpatched replay. The development-only inventory helper
verifies the generation/library, ELF, metadata, provenance, batch/link
receipts and every canonical source digest; the ORC arm verifies exact
journal records, admitted sequence, plans, acknowledgements and IR bytes.
No guest bytes, addresses or inventory are committed. The manifest is
local, observational and confers no launch permission.

```bat
python tools_r5900\prepare_ee_ir_pgo.py --session "%EVIDENCE%\pgo-use-02" --output "%EVIDENCE%\ee-ir-pgo-inputs.json"
```

Run only against stopped evidence and intact retained inputs. This is an
input inventory, not a replacement for production admission: it does not
reauthenticate all native object bytes or establish current toolchain
compatibility. The later build must recheck its exact source and toolchain
identities. No retail input capture is required until the training path
is ready.

The previous Clang IR PGO experiment used IR-level instrumentation and
matched Clang O2 controls, not host front-end PGO. Keep these profiles
separate. The native SDK AOT path currently uses selective IR O2 at
profile 5; a new matched control/generate/use pipeline must be opt-in.
The current ORC bridge deliberately rejects mutable globals and unbound
imports before compilation. Do not relax that validation to accept
instrumented guest input. Any ORC instrumentation must occur after the
canonical input checks, with isolated profile lifetime and cache
identities, and must demonstrate correct counts, branch weighting and
cold/warm equivalence. Continue with isolated training/use preflight,
then versioned generation/ORC admission and matched retail comparisons.

## A5.3.4b.1 — Isolated IR instrumentation and profile use preflight

Enable `EE_ORC_ENABLE_IR_PGO_PREFLIGHT` in a separate LLVM 22 ORC build.
The CMake probe uses Clang IR instrumentation (atomic counters) in a
synthetic guest ABI DLL, runs a native C++23 loader for 90 hot and 10 cold
calls under both process exit and explicit unload, merges each raw profile,
requires exact branch weights and strict profile-use diagnostics, then
runs optimized AOT and profile-weighted IR through the unchanged ORC
bridge with cold and warm object-cache checks. The probe does not require
the game, does not change production input validation and does not use
a Python process for runtime training. It retains output files for
inspection and refuses an existing preflight output directory.

This is an AOT-generated profile / ORC-use compatibility probe, not
direct ORC training or proof of full EE IR PGO. Direct ORC instrumentation
and profile identity integration remain separate follow-up work. The
preflight is explicitly opt-in so ordinary native builds retain their
existing dependencies and defaults.

## A5.3.4b.2 — Direct ORC counter training probe

The opt-in preflight bridge exposes an explicit training constructor and
indexed-profile export. It applies LLVM 22's PGOInstrumentationGen only
after normal guest admission, then replaces the generated increment
intrinsics with atomic additions to bounded session-owned counter buffers.
No process-global profiling runtime, mutable input globals, new guest
imports or disk object caching is needed. Counter buffers outlive the
JIT. Export requires quiescent guest execution and a complete session;
existing profile files cannot be overwritten. Indirect-call/value
profiling is deliberately omitted in this counter-only pilot.

The synthetic ORC arm checks direct execution, exact measured counter
distribution, IR-level indexed profile readability, disabled object cache
and overwrite refusal. The new entry points and LLVM pass dependencies
are compiled only when the existing preflight option is enabled. They
are not yet exposed through production replay settings. Matching ORC
profile-use pass placement, complete real-module coverage and multi-module
identity qualification remain subsequent work.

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

## Automatic evidence ZIPs

The Windows native replay wrapper packages each fresh session directory
into a sibling ZIP after the supervisor returns, including raw training
profiles and partial session evidence if execution fails after directory
creation. The ZIP contains the session directory itself, preserves the
original files, refuses an existing ZIP, and prints its SHA-256.
Archive work occurs after execution and does not affect measured gameplay.
An archive failure is reported without masking a nonzero replay status.
No upload, game cache collection or production executable rebuild occurs.

CMake's existing ZIP support is used; no Python, PowerShell or extra
archive dependency is needed at runtime. For a full experiment bundle
including separately retained compiler inventories and merged profiles,
disable individual ZIP creation and invoke the same packager once at
the end of a batch:

```bat
set "PS2_CPP23_ARCHIVE=0"
rem Run the selected experiment sessions and collect extra evidence.
call scripts_r5900\archive_ps2_evidence.bat "%EVIDENCE%"
set "PS2_CPP23_ARCHIVE=1"
```

The sibling experiment ZIP must not already exist. A fresh experiment
directory or new batch name is preferred for each bundle. The packager
is for trusted, stopped local evidence directories, not arbitrary live
trees or automatic public sharing.

## Remaining sequence

Host PGO, full EE IR PGO (including newly admitted ORC modules), combined
acceptance, then fresh EE/VU1/IOP/GS attribution. Keep profiling runs
separate from throughput runs and compare sustained gameplay using the
same dispatch sample window. Target 59.94/60 Hz, preferably 72 Hz.

### Linux profile-weighted ORC preflight correction

Published JIT preflight at 74cb88c passed Windows but failed Linux ORC
materialisation with JITLink's x86-64 SHT_REL refusal. LLVM 22.1.8
CGProfile adds the CG Profile module flag; ELFObjectWriter emits implicit
addends for the call-graph-profile section. Clang's textual IR emission
with -fno-integrated-as disables CGProfile without changing measured
branch weights. A local LLVM 17 probe reproduced .rel.llvm.call-graph-profile
and verified its removal with unchanged 90:10 weights. Apply the flag only
to Linux/ELF profile-weighted IR for the synthetic ORC arm; require absence
of CG Profile and exact branch weights. Keep AOT flags, normal bridge and
runtime/cache authentication unchanged. LLVM 22 hosted acceptance pending.

## A5.3.4c.1 — Candidate profile receipt identity

The native backend introduces the strict `ps2-ee-ir-profile-v1` structure.
AOT Clang IR and direct SDK ORC counter-only profiles are separate domains.
The identity contains LLVM version and SDK digest, exact target triple/CPU/
features, pipeline and instrumentation policy, authenticated source inventory,
ELF and generation digests, training library/bridge/runner digests, and
sorted per-module canonical IR hashes and per-function PGO names, unsigned
CFG hashes and bounded counter counts. The receipt carries reference and
training session hashes, raw profile digests (AOT only), and the indexed
profile digest. The compatibility key covers all identity fields and the
reference session, but not per-run evidence digests. Reject repeated training
session identities, conflicting names, malformed fields, missing inputs,
non-IR domains and cross-pipeline merging.

This is structural/compatibility groundwork, not profile qualification.
The stopped-session collector must compute and independently authenticate
every field against source/module inventories, actual LLVM profile records,
instrumentation layouts, and replay evidence. AOT and ORC stay separate
until actual compatibility is established. No profile use, launch authority,
or native defaults changed. C++23 regression target added; hosted validation
pending.

### A5.3.4c.2 — Indexed record inspection

The separate LLVM SDK-linked C++23 profile reader authenticates the supplied
indexed byte digest, checks the exact reader version, uses
IndexedInstrProfReader (not human-readable profdata output), rejects non-IR
and unsupported profile variants, conflicting/unknown function records,
CFG/count mismatches and unsupported bitmap data. Direct ORC requires the
counter-only kind and no value sites. AOT value-site counts are observed,
not discarded from the retained original profile. Sorted function counts
and per-module coverage distinguish missing records from zero counts;
cold AOT records are allowed but every ORC module must be exercised for
coverage eligibility. Coverage is not session qualification or launch
authority. The expected layout must still be independently derived from
the actual instrumented modules; raw/indexed linkage, SDK identity and
stopped-session replay qualification are not yet established.

The reader is in its own SDK-linked target; the existing native emission CLI
does not link it. A writer-generated regression target is explicitly run
on both SDK BACKEND producers and covers record counts, coverage, incompatible
hashes/counts, conflicting names, unknown records, wrong profile kind,
digest/version mismatch and invalid bytes. Hosted execution pending.

### A5.3.4c.2b — Independent direct ORC counter inventory

Share the exact default SDK PGOInstrumentationGen pass and generated
counter-layout checks between the opt-in bridge and offline profile
reader. Derive expected function names, CFG hashes and counter counts from
canonical hashed IR, using the bridge's target triple/data layout before
instrumentation, not from a training profile. Reject invalid, duplicate,
conflicting or incomplete counter indices and duplicate profile names
across live modules. The offline call does not execute the module or
replace guest ABI/import/admission checks. Its target parameters must
still be authenticated against the actual training bridge/session.
Synthetic branch layout derivation and writer-record comparison extend
the SDK regression target; LLVM 22 execution pending. Clang AOT layouts
require their own exact pipeline observation; do not substitute this ORC
pass for Clang. Raw linkage and stopped-session collection remain open.

### A5.3.4c.2c — Clang lowered AOT layout observation

Read the actual Clang profile-generate lowered module's encoded name table
and LLVM 22 profile-data descriptors. Match name hashes, CFG hashes,
64-bit counter arrays, relative counter references, zero initializers
and value-site layouts; reject duplicate/unowned/missing descriptors
and unsupported bitmap/counter forms. AOT receipt rows now additionally
bind the lowered IR digest; direct ORC rows explicitly carry null.
Both domains bind three LLVM 22 value-site counts (all zero for ORC);
indexed inspection checks actual layouts before coverage classification.
The candidate receipt is still unpublished, so the draft v1 schema is
updated in place. Both SDK CI producers execute a real Clang lowered-IR
fixture and compare the derived layout to an SDK writer-generated record.
This does not establish compilation provenance from canonical IR through
object/link output: the actual training emitter must retain and consume
the exact observed lowered bytes and bind their compiler/target/flags and
object receipts. Raw/indexed and stopped-session evidence authentication
remain pending. No native launcher change; LLVM 22 execution pending.

### A5.3.4c.2d — Stopped replay workload observation

Native standalone C++23 comparison binds the reference and training session
receipts to exact hashes, the stopped-report projection and runner-log
digests, exact retained 40-million-dispatch workload and 169,587 normalized
trace lines, the four framebuffer hashes, ordinary discovery admissions and
journal, and reference generation/training binary identities. Compare the
complete guest report after excluding only the three established worker
timing fields. Compare runner arguments and environment after the existing
narrow output/cache normalization and substitution of the selected library
argument. Require distinct AOT training library or ORC training bridge.
Closing hashes recheck the same evidence files. The result is an
observation, explicitly not a qualified profile or runtime admission.

This is the existing retained replay policy, not yet an instrumented launch
policy. New training-specific environment/arguments must be explicitly bound
when the actual training launcher exists; do not broaden normalization to
make a comparison pass. Actual artifact hashes, independent admission plans
and acknowledgements, profile export provenance and raw/indexed linkage
remain separate prerequisites. Synthetic C++23 regression target covers
matching stopped evidence, timeout/budget, altered admissions, policy,
arguments, binary identity, framebuffer and log mismatch; hosted execution
pending.

### A5.3.4c.2e — Isolated training object emission

The experimental SDK-linked C++23 training object emitter retains exact
canonical bytes in a fresh directory, verifies the caller-supplied source
and compiler hashes, checks the Clang version against the compiled SDK,
generates atomic IR instrumentation with an explicit conservative x86-64
ELF/COFF target, derives the expected layout from the actual lowered bytes,
then compiles those same bytes without rerunning LLVM IR optimization passes.
It records exact generate/emit arguments, policy and pipeline digest,
compiler/environment, canonical/lowered/object hashes and command logs.
A failed directory has no completion receipt and cannot be overwritten.
The object is not a profile-5 production emission and has no launch
authority. This is an isolated training path, not a claim of matched
native profile-5 control performance. The existing profile-5 emitter,
launcher and native caches are untouched.

An LLVM 17 local command-line analogue emitted the guest symbol and profile
counter/data/name sections from the lowered module with -disable-llvm-passes.
The new C++23 emitter and LLVM22 regression have not yet executed.
The existing SDK AOT CTest now exercises actual two-stage emission and
refuses stale destination, source hash and compiler hash. Complete SDK
identity, independent object-section validation, batch/link integration
including compiler-rt, actual training library identity and stopped replay
profile export remain outstanding. No merge or retail testing yet.

### A5.3.4c.2f — AOT object inspection and batch inventory

Verify actual x86-64 ELF/COFF relocatable object bytes with LLVM Object,
using the SDK's platform profile section names. Require the complete
zero-initialized 64-bit counter section extent, nonempty profile data
and names, no bitmap data and exactly one defined global guest entry.
The observation does not prove machine-code equivalence or decode
all native descriptor relocations.

Emit an isolated AOT-only batch from a hash-bound reference input
inventory, preserving its reference session, ELF and generation identity.
Sort module symbols, enforce disjoint AOT/ORC names and counts, reject
duplicate profile names, enforce a cumulative counter budget and one
compiler/pipeline/environment, and recheck all canonical/lowered/object
and module receipt bytes before publishing the batch completion marker.
No ORC inputs are compiled as AOT. Serial emission is deliberate for this
initial pilot; bounded parallel execution is a later improvement.
The SDK fixture exercises one AOT module and excludes an ORC module,
checks the section extent and refuses wrong layout/digests or reuse.
LLVM22 compilation/execution remains pending. Complete retail linking
and compiler-rt provenance are not implemented by this batch; the existing
dispatch data/runtime support link must be retained in the isolated
training generation. No cache admission or production default change.

### A5.3.4c.2g — Training link planning

Add a separate read-only SDK training linker planner, retaining the normal
native data-dispatch planner as the source of dispatch data, metadata order,
runtime support source inventory and compile commands. Authenticate the
reference generation/link chain and training batch, rederive each lowered
layout, verify each object again and substitute only the verified training
guest objects in the response file. Require an explicitly supplied profile
runtime archive digest; record its path and retention argument in the link
command rather than silently selecting an implicit archive. This is a
planning contract, not proof of SDK archive origin or successful link.
The synthetic planner fixture uses a real emitted guest training object and
planning-only reference objects/archive; checks dispatch/support preservation
and wrong archive digest refusal. Actual library linking, compiler-rt SDK
provenance, link environment/headers, runtime registration and stopped
profile export remain pending. The production emitter/linker are unchanged.
LLVM22 compilation/execution pending. No launch authority.

### A5.3.4c.2h — Isolated training library link execution

Published c14c3a3 SDK BACKEND builds exposed one shared compile error
in Clang profile name decoding (lambda deduction of Error versus
ErrorSuccess); correct the explicit llvm::Error return type. Linux JIT
passed on the published revision; other CI outcomes remain separate.

Execute the training link in a newly reserved directory using the
authenticated plan, explicit Clang resource-directory archive selection
and hash guards, reference runtime header comparison, unchanged support
source list and dispatch data, explicit no-default-config driver policy,
and retained support object/command/log, link plan and output digests.
Replan and recheck inputs before completing the receipt. The SDK fixture
now attempts a real synthetic shared-library link with compiler-rt and
two guest helper definitions. This is not the actual retail link, a
matched profile-5 experiment, or a stopped runtime/profile-export test.
No runtime admission or profile qualification; existing production
linker unchanged. New C++23/LLVM22 link path not yet executed.

### A5.4.9a — Policy-enabled source identity preparation

Before advancing the R5900 pin, distinguish policy-enabled guest lowering
from a strict-only checkout. C++ and the legacy Python fingerprint reference
bind the exact translator binary digest into guest provenance when the
policy header is present. Identical source builds with different translator
binaries cannot reuse one another's shared guest IR, and the existing
native generation admission compares that guest fingerprint. Strict-only
legacy maps remain unchanged. This is a conservative intermediate boundary:
it also rejects equivalent rebuilt translator binaries. The explicit policy
query/receipt, EE/VU1 agreement, runtime ABI and build flag wiring remain
separate work after standalone qualification. No pin change or gameplay
acceptance in this batch.

### A5.4.9b — Explicit EE session identity preparation

Policy-enabled source generations retain the known policy from the
hash-bound EE metadata in their input receipt. At native session admission,
query the exact authenticated EE translator and runner in the new session
directory, require both tokens to match the receipt, and provide the
expected token to the runner before guest initialization. Legacy strict-only
sources remain on the old receipt path. The translator digest boundary
remains intentionally conservative. VU1 translator/build-receipt agreement,
legacy guest-provenance caller audit, patch/append metadata preservation,
ORC cache integration and final parent repin require follow-up qualification.
No runtime or retail acceptance claim before the integrated tests run.

### A5.4.9c — Qualified R5900 arithmetic/ORC integration preparation

R5900 arithmetic PR #21 and stopped ORC training export PR #20 have been
squash-merged; the combined tree matches the standalone CI #247 candidate.
Retain the parent-specific VU1 static fixture, apply the three changed
fixture hunks and mirror the three new CMake-required smoke sources.
Explicit translator identity is supplied in the native-generation, cache
fingerprint and LLVM-to-C fixture calls. The opt-in policy remains off by
default. Legacy developer caller migration and VU1 static identity must
be completed before publishing a policy-enabled parent pin. No real ORC
training or retail performance claim.

### A5.4.9d — Parent pin and VU1 identity

Advance R5900 to the combined qualified arithmetic and ORC export tree.
The separate parent test fixtures retain their existing static-table paths.
All identified developer source-fingerprint callers now provide the exact
translator; read-only audit tools accept --ee-recomp or a build/config
selection. Native and legacy static VU1 builders extract and require a
single known ABI from the emitted metadata, retain policy/ABI in receipts,
and the session queries the authenticated runner ABI before execution.
Legacy static receipts are only eligible in strict mode and must still
pass the runner's existing actual-object ABI admission. Existing ORC
object cache identity already includes authenticated generation, runner
and bridge; arithmetic generations are distinct through the translator
binary fingerprint and policy receipt. Do not reuse strict/approximate
IR, VU1 static bundles or PGO profiles. The default remains strict.
Parent integrated CI and actual retail training remain pending.

## A6.20.1 — Combined retail integration: policy identity preparation

Authorised parent integration. Exact independent R5900 PR #22 code candidate
`8bab324ea26b8d35d67a195a6beb28e2622c4e18` passed nine standalone CI jobs.
Parent PR #211 starts from `484515480be9d37f88a0c3def2b26131dd1d9d2c`.
Its R5900 pin is still `96f7ac087720f6101f6e7eb1aa557aa315f77c2e`.
Before changing that pin, replace the strict/V5 binary choice in parent
metadata verification, static VU1 packaging and session admission with
one exact six-policy mapping. The standalone development Python packager
and existing test expectations mirror it. Retain the existing translator,
runner, static object, source/generation and policy query guards. Unknown
or reserved values fail closed; legacy receipts still require strict.
No production setting, default, cache schema or pin change in this batch.
The mapping is independent of the configured R5900 policy, with compile-time
round-trip/refusal checks; integrated compiled validation remains pending.

| CMake policy | Exact metadata token | VU1 AOT ABI |
| --- | --- | --- |
| strict | `strict-booth-v1` | `20` |
| v5 | `full-significand-native-root-conversion-add-mac-v5` | `0x80000018` |
| aggressive | `native-direct-mul-v6` | `0x80000019` |
| mixed-add | `native-mixed-add-v7` | `0x8000001a` |
| estimate-x86-64 | `native-estimate-x86-64-v8r1` | `0x8000001d` |
| native-efu | `native-efu-x86-64-v9r1` | `0x8000001e` |

A6.20.2 must reconcile the parent-owned test source mirror against the
qualified child CMake and fixture changes (preserving parent-specific
static fixture behavior), then repin only the accepted code revision and
validate actual [BACKEND] consumers and normal integrated gates. Include
strict and explicit selected-policy builds; never reuse strict/V5/other
policy native objects or guest IR across identities. Keep bit 8192,
bit 512 and unselected bit 4096 off. Qualify 256/1024/2048 separately
only through an authenticated, explicitly wired VU1 builder option;
the existing default native builder emits register_pilots=0.
No full EE IR PGO or new JIT cache in this batch.

After integrated acceptance, run matched local SDBZ replay arms against
fresh separately identified native generations, same disc/controller/RTC,
stop and dispatch window. First compare old strict pin versus new strict
pin, then individual arithmetic policies and selected combined pilots,
using matched host compiler/optimisation/PGO settings (no cross-policy
profile reuse). Record gameplay Hz, EE/VU1/IOP/GS/process CPU,
guard/compile/load attribution, guest state and graphics evidence;
profiled attribution separate from throughput. Retain exact replay inputs,
build identities, receipts and automatic evidence ZIPs. No retail
performance or compatibility result exists yet.

### A6.20.2 — Parent test mirror and accepted code pin

Advance only R5900 to exact standalone CI #318 code HEAD
`8bab324ea26b8d35d67a195a6beb28e2622c4e18` (tree `6d580236e263c6d03a115d1b8f86775a8971652c`).
R3000A unchanged. Reconcile 20 parent smoke files: 14 exact child
blobs (including four new required IALU and fixture dependencies)
and six parent-specific reconciliations. Retain the parent static table
runner, VU0 decode sweep, explicit EE/VU1 execution pilot controls,
extra signed-zero and flag cases, and repeat/baseline assertions.
Retain the child's scalar readiness and per-case options. Standalone-only
qualification tools remain in the submodule; do not duplicate the
already executed standalone matrix. Optional unrelated CMake test sources
not previously mirrored are left unchanged. No merge, default arithmetic
change or retail result. Source-reviewed only; parent integrated compilation
and actual SDK BACKEND consumers remain outstanding.

### A6.20.2a — Integrated CI correction

At parent `49bd4b723969559fd9744a8d4b50ed960e3ebd8e`, fast-0 and fast-1 each
passed 73/74 tests and failed only VU1 register masks 16 and 124,
respectively: the merged packed MAC assertion used the explicit option
but not the inherited pilot mask. Fast-2 log reports 74/74 tests passed
even while its job status remained in progress. Preserve the structural
and full-state checks; derive expected deferral from the effective
option/mask and the specific dynamic no-MAC-history case. Require
the deferred MAC allocation to match that expectation.

Windows SDK producer built successfully but failed at the final
static-table replay subprocess with no stdout/stderr; the Linux producer
passed. The new expanded fixture uses multiple large state/code/data
and replay temporaries. Set its Windows stack reserve to the same
8 MiB already used by the runner, and report the actual subprocess
exit status in decimal and hexadecimal if it fails again. Stack
exhaustion is a hypothesis, not a confirmed diagnosis from that log.
Keep static and dynamic replay coverage intact, retain all ABI and
state assertions, and use Ninja -k 0 for the nested fixture build.
No pin or runtime semantics change. Corrective source changes pending
hosted validation.


### A6.20.3a — Explicit V5 parent qualification

Add opt-in NATIVEPOLICY to the existing native backend selector and one
Linux V5 parent consumer job. Build the LLVM emitter independently and
configure a clean R5900 build with EE_ARITHMETIC_POLICY=v5; require the
exact V5 token from the translator, runner, generated metadata and VU1
lifter, plus existing static receipt ABI and session provenance checks.
Reuse existing generation/activation/runtime and static VU1 differential
fixtures, and recheck policy/ABI after the static manifest rebuild. Do
not repeat the standalone arithmetic profitability matrix. Default
strict and all production policy selection remain unchanged. Cross-policy
real binary refusal and other policy consumers are follow-up work; no
hosted or retail qualification claimed until actual execution.


### A6.20.3b — Actual strict/V5 cross-policy refusal

Within the existing opt-in native-policy job, independently build strict
and V5 binaries. Use exact binary queries and distinct digests, authentic
IR and generation receipts, matching activation and session controls, and
both directions of foreign translator preparation/check/activation and
foreign runner admission with its real digest. Require unchanged active
pointer, source/IR and generation evidence. Compile actual VU1 modules
from a shared capture using both lifters (no metadata rewriting), then
require both real fixtures to accept their matching library and refuse
the other ABI without replacing the admitted program. Run before the V5
static-manifest rebuild. No production admission or arithmetic changes;
other policies and retail performance remain unqualified.


### A6.20.3c — Additional parent arithmetic consumers

Extend the explicit native-policy qualification with NATIVEPOLICYALL,
which adds four independent Linux jobs for aggressive (V6), mixed-add
(V7), estimate-x86-64 (V8r1) and native-efu (V9r1). Require the exact
corresponding metadata token and ABI in the existing parent generation
and static VU1 execution fixtures. Separate fresh build directories per
policy; preserve strict/V5 job identity and focused NATIVEPOLICY gate.
All four jobs run independently even if one fails. ALL and backend
manual dispatch select the expanded matrix. No ordinary job execution
increase, production policy change, PGO reuse or historical profitability
matrix. Strict/V5 cross-policy remains the initial real mismatch control;
additional all-pairs and static-receipt refusal are not claimed. Hosted
qualification and actual retail performance remain pending.


### A6.20.3c.1 — Correct failed policy qualification controls

At d183c79c, V6/V7/V8r1 generation and static VU1 replay passed, V9r1
EE generation passed but shared-library VU1 replay exited 1, and all
222 fast tests passed. The strict/V5 test attempted to activate a folder
named generation, which violates the existing generation- prefix rule.
Use generation-0; retain all mismatch checks. V9r1 root cause is not yet
known because the Python shared replay fixture discarded captured output
on subprocess failure. Surface stdout/stderr and the exact policy/ABI,
label replay stages and report unequal state, VF lanes and first differing
data byte without changing comparison predicates. Retry only strict/V5
and V9r1 with NATIVEPOLICYRETRY; full gates still qualify all policies.
No native arithmetic changes, weakened checks, or new retail acceptance.
Defer static receipt and liveness work until these failures are resolved.


### A6.20.3c.2 — V9 bounded EFU replay and real VU1 identity test

At f46a1e05, strict/V5 matched generation and session controls and both
foreign translator/runner refusal directions passed. The remaining VU1
cross-policy test stopped on a double-escaped raw regular expression;
use the same literal ABI matcher as the standalone test. V9 generation
again passed 192/192 dispatches. The shared-table EFU replay reported
identical register state, 238 steps, 1394 cycles, and PATH1, but memory
byte 5072 differed (a5/a4). That byte is qword 317 (0x13d), the MFP
store after WAITP for ESIN(VF2.x=1), an explicitly admitted V9 input.
The V9 standalone contract is bounded, not exact: simple EFU <=16 and
polynomial EFU <=32 magnitude encoding steps with sign/zero preserved.
Apply these existing limits only to the known eligible producer results
and their next previous-P store in this exact fixture under EE_NATIVE_EFU.
Require all broadcast lanes equal, normal finite differing values,
identical final architectural state/timing, all other memory and PATH1.
Strict and other policy comparisons remain exact; capture-only exact
comparison is unchanged. No production arithmetic or ABI change.
This is a test-contract correction, not a claim of a new numerical fix;
actual shared/static/worker replay and cross-policy CI remain pending.


### A6.20.3d.1 — Real complete static-table cross-policy controls

Reuse the existing static-table wrapper/link helper rather than introduce a
second linking recipe. Build complete strict and V5 static inventories
from the same authenticated fixture capture set with the actual backend
builder and lifters, verify policy/ABI, translator digest, exact capture
coverage, manifest, table and program object/IR hashes. Link each whole
table without rewriting generated metadata. Matching full replay must pass
before and after rejecting the opposite policy table by its actual ABI
in both directions. Preserve receipt, manifest, object and capture digests.
No new hosted jobs or production changes; this is native table admission,
not yet the typed P40 receipt-policy supervisor check. Current corrective
CI must succeed before this queued batch is published. Authenticated
P40 receipt refusal and opt-in liveness builder wiring remain follow-ups.


### A6.20.3d.2 — Typed P40 real receipt-policy admission

Use the two complete canonical static inventories from A6.20.3d.1.
Temporarily bind each independently compiled runner to its own manifest
using the existing CMake setting. Run a bounded headless P40 disc fixture
through run-disc-session (automatic SDK profile 5) with explicit matching
static inventory and native VU1 requirement. Then select the intact,
independently built foreign inventory while retaining the matching EE
translator and runner. Require the exact supervisor refusal diagnostic
(static VU1 arithmetic policy differs), no guest report or session
receipt, unchanged active pointer and inventory hashes. Repeat matching
replay and verify its report fields; restore the unbound runner even on
failure so subsequent fixtures retain their original preconditions.
No production or policy changes; this tests receipt admission, not a
retail VU1 workload. Authenticated liveness builder option wiring remains
a separate follow-up. No additional hosted job; extra runner rebuilds
and bounded sessions occur only under native-policy qualification.


### A6.20.3d.2a — Isolate repeated static replay outputs

At 81e9c74e the strict/V5 EE and individual library controls passed.
The second matching full static replay (line 184) reused its first
invocation's miss-capture directory, failing the unrelated branch
change assertion that requires no pre-existing misses. Give each
matching, foreign and repeat invocation a fresh directory containing
an exact hash-verified copy of the original table library. Retain all
fixture assertions and verify the immutable inventory and library hashes.
No runtime change. Publish with the queued P40 receipt test; both require
hosted validation.


### A6.20.3d.3 — Explicit native MAC liveness builder opt-in

Pinned R5900's actual vu1_recomp CLI accepts register masks 1..511;
internal 1024/2048 implementations therefore are not currently exposed
through that CLI. Wire only the already qualified 256 MAC liveness bit
into native build-vu1-static via explicit --register-pilots=256; default
unchanged. Validate mask at CLI and builder boundary, forward it to every
lifter invocation, bind exact requested mask in receipt with existing
lifter/compiler/capture/IR/object authentication. No arbitrary flags or
implicit combination. Opt-in V5 qualification builds baseline and pilot
inventories from identical captures, validates same policy/ABI, provenance,
receipt and IR/object hashes, full shared table replay differential,
reports changed IR module count, tests refused unqualified masks, and
preserves original capture and receipt. No new job, no default policy
change, no retail performance claim. Actual static-linked pilot replay,
explicit P40 receipt-mask expectation and higher-mask CLI integration are
follow-ups, not yet qualified. Source review only.


### A6.20.3d.4 — Static-linked MAC liveness and P40 mask admission

Add optional typed P40 vu1_register_pilots (0 or 256 only). Refuse
capture-only/no inventory, missing or different mask, and unsupported
values. Store verified static receipt digest and requested mask in replay
plan, compare at supervisor admission and existing plan revalidation.
Preserve legacy unspecified-mask behavior and the runner's object/manifest
identity. In focused V5 opt-in fixture, link pilot objects into actual
runner/fixture, verify unchanged arithmetic policy and ABI, matching
identity, reject baseline identity when distinct, run full static table
replay. Typed headless P40 positive control selects actual pilot receipt;
negative controls select the real baseline with mask 256, pilot with mask 0,
and unsupported mask 512. Refusal precedes generation; matching admission
checks receipt digest and mask. No new CI job or claim of retail throughput.
Higher masks remain deferred to child CLI qualification. Source review only.
