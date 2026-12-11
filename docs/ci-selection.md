# CI selection policy

Default CI: R5900 build and three short CTest shards; R3000A and integrated smoke builds select relevant paths in the current before/after update, with conservative fallback if the comparison is unavailable. Explicit tags also select them independently of paths. The four long game-runner shards and specialised workflows are opt-in.

| Tag | Suite |
| --- | --- |
| `[BACKEND]` | Linux native backend and LLVM SDK fixtures (7 jobs plus selector) |
| `[WINDOWS]` | Windows native backend and LLVM SDK fixtures (7 jobs plus selector) |
| `[R3000A]` | R3000A build/tests regardless of incremental paths |
| `[INTEGRATION]` | Integrated two-architecture smoke build regardless of incremental paths |
| `[ARITHMETIC]` | Original console arithmetic/shortcut qualification (alias for AUTOTEST) |
| `[NATIVEPOLICY]` | Focused Linux parent strict/V5 native qualification and cross-policy admission |
| `[NATIVEPOLICYALL]` | Native policy qualification plus V6, V7, V8r1 and V9r1 parent consumers |
| `[GAME]` | Four long R5900 game-runner CTest shards |
| `[C23]` | LLVM-to-C foundation matrix |
| `[JIT]` | Native ORC bridge, discovery, hybrid patch execution and toggles |
| `[PATCH]` | PS2 patch tooling and GUI |
| `[AUTOTEST]` | Original PS2 console transcript tests |
| `[BIOS]` | OpenPS2BIOS ROM0 execution |
| `[GPU]` | Native WebGPU Linux, Windows MSVC and Clang |
| `[SIF]` | SIF DMA acceptance |
| `[TIMING]` | Console timing ELF |
| `[DISCOVERY]` | EE discovery audit |
| `[RUNTIME]` | Runtime baseline evidence |
| `[VU0]` | PCSX2 differential |
| `[ALL]` | Every optional suite |

Tags must be uppercase consecutive leading prefixes, e.g. `[JIT][PATCH] Fix launcher` or `[JIT] [PATCH] Fix launcher`. PR title and actual head commit tags are combined; PR title edits re-evaluate selection. Main pushes use only the tip commit subject. Manual workflow dispatch explicitly opts into that workflow. Lightweight selection jobs run even without path changes, so title-only requests work. Unselected expensive jobs and dependent summaries skip. The R5900 build runs on all main pushes and PR updates so `[GAME]` works independently of path changes. No tests have been deleted and no branch protection settings changed. Repository rules should require core checks, not optional matrix members that may not be instantiated.

## Incremental and milestone validation

`[BACKEND]` alone selects Linux; `[WINDOWS]` alone selects Windows.
Combine both tags for both platforms. `[ALL]`, `[C6]`, and manual
dispatch of the backend workflow retain both platforms and every existing
fixture shard. C6 still requires the explicit C6 tag, not ALL, for the
one-time equivalence gate. No test assertions or existing job names were
removed. The R5900 build and fast shards share one selector for GAME and C6.
Other optional workflows retain their own selectors to preserve existing
check identities; repository branch protection must be audited before
consolidating them into a single caller.

R3000A and integrated smoke checks use the exact update's before/HEAD
tree difference when available, rather than repeatedly building all
historical changes in a long-lived PR. On missing/invalid before,
forced push, or failed fetch/diff, run conservatively. Full milestone
tags and manual dispatch override the incremental selection; record actual
executed jobs and do not treat a skipped check as acceptance of an earlier
failure. Use `[ALL]` for full acceptance before merging. No ruleset or branch
protection changes are made here.

The inexpensive repository-wide title-coupling audit also runs in the
default R5900 build, so deferring the integrated build does not defer
that check. Incremental integration scope includes its smoke fixture
sources. Scoped selectors first use local shallow history and fetch the
previous commit only when necessary with a read-only token. Embedded
selection and mocked scope tests cover unchanged, relevant, unknown and
forced-update paths.

Windows fixture shards reuse the same-run binary bundle only on the
producer's exact runner image version. Hosted image rollouts can assign
different versions within a single workflow. In that case the consumer
checks parent/submodule revision and runner platform, builds its own
native emitter and headless fixture executables, verifies the exact local
cache receipt, and executes the same shard. It does not download or admit
the foreign-image bundle. Same-image bundle admission still requires exact
revision, fixture key, compiler digest, file inventory and content digests.
An unrelated identity mismatch is an error, not a rebuild shortcut.

The first parent native policy qualification is deliberately separate from
BACKEND and ARITHMETIC. NATIVEPOLICY (also ALL or backend manual dispatch)
selects one V5 consumer job, with a fresh explicitly configured R5900 build.
It runs the existing generation and VU1 static execution fixtures, checking
the requested identity rather than only mutual producer/consumer agreement.
It does not select historical standalone profitability experiments. Other
policies and actual cross-policy refusal remain separate follow-up batches.

The NATIVEPOLICY job also builds an independent strict consumer for
real bidirectional strict/V5 cross-policy admission tests before the V5
static manifest rebuild. No additional hosted job or standalone matrix.

NATIVEPOLICYALL enables the existing strict/V5 job and four independent
additional-policy Linux jobs with fail-fast disabled. ALL and backend
manual dispatch also select these jobs. Ordinary NATIVEPOLICY remains a
single focused job; BACKEND, WINDOWS and ARITHMETIC do not select the
additional matrix. Each additional policy uses a fresh build directory,
its exact expected metadata token, existing native generation/activation/
session checks and the existing static VU1 preparation and replay test.
This qualifies matching-policy consumers, not all-pairs cross-policy
refusal or retail performance. No historical standalone matrix is added.

For the A6.20.3 corrective pass, [NATIVEPOLICYRETRY] selects only the
strict/V5 job and native-efu (V9r1) additional-policy job. The full
NATIVEPOLICYALL or ALL tag and backend manual dispatch override this
narrow selection. Do not count skipped V6/V7/V8r1 jobs as validation of
the new revision; their earlier successful evidence is retained.
