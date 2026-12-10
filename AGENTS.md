# AGENTS.md

Repository-wide guidance for coding agents working on MIPS-To-LLVM-IR-To-C.
Read this file before making changes, together with any applicable nested
AGENTS.md files, component documentation and current task instructions.
Keep transient PR numbers, commit hashes, CI links and implementation
checkpoints in the active PR or continuation prompt, not in this file.

## Working on the repository

- Verify the active branch, PR, HEAD, submodule revisions and relevant CI
  results before continuing existing work. Do not assume an old checkpoint
  still represents HEAD.
- Work on the assigned branch and within the agreed PR scope. Do not create
  unrelated PRs, switch targets or merge without explicit approval. Use a
  squash merge when approved unless instructed otherwise.
- Implement the next actionable stage rather than stopping at a plan.
  Commit and push coherent changes, and keep the active PR description and
  checkpoint comments accurate.
- Prefer PR comments while CI is running; editing the PR description can
  retrigger workflows and cancel the active run. Update the description at
  completed milestones.
- Continue with independent, useful work while CI runs where possible.
  Request user intervention only when genuinely necessary.
- Reuse existing implementations, interfaces, runtime protocols and
  dependencies before introducing new ones. Avoid unrelated research,
  speculative capabilities and unnecessary scope expansion.
- Check the actual workflow definitions and opt-in requirements. Do not
  enable unrelated CI suites merely to increase coverage.
- Prefix documentation-only commits or PR titles with [DOCS] to suppress
  baseline and optional CI, including [ALL] and other opt-in tags. Put
  [DOCS] first in the PR title (or push commit subject) to skip even the
  selector runner. A PR head commit tag alone requires the lightweight
  selector because GitHub does not expose that commit subject in the PR
  event payload. Remove [DOCS] from both title and latest commit before
  requesting normal validation. Never use this gate for code changes
  requiring validation.

## Queue independent work during CI

- Keep the published PR branch at the exact revision being validated while
  relevant CI is active. Do not push incremental changes, edit the PR
  title or description, or otherwise restart that validation merely to
  publish progress. Use PR checkpoint comments instead.
- Continue useful, independent work within the agreed scope. Prepare
  coherent, unpublished Git commits as direct descendants of the live
  HEAD or the last queued commit. Do not move the published branch to
  create a queue. Keep each batch reviewable and independently
  attributable, and include its required tests and build manifest changes.
- Record the published HEAD, ordered queued commit hashes, candidate HEAD
  and tree hash, changed paths, expected submodule pins, relevant CI
  suites, completed source checks and outstanding validation in the active
  PR checkpoint. Preserve these details in continuation prompts so the
  queue can be recovered without relying on local state or chat history.
- Before publication, re-read live HEAD and the queued commit ancestry.
  Verify the candidate is a direct-descendant chain with no divergence,
  review the changed paths and submodule pins, and check the actual
  conclusions of all relevant workflows against the published revision.
  If HEAD has changed unexpectedly, reconcile the queue before proceeding.
- Once relevant CI passes, record the actual executed job outcomes and
  tested revision. Publish the reviewed batch with an expected-HEAD,
  non-force fast-forward (or an equivalent checked fast-forward operation).
  Never overwrite concurrent work or force-push to recover a queue.
  If validation fails, investigate the failure and keep acceptance blocked;
  do not hide it by publishing unrelated queued changes.
- Select the required CI gates for the entire published batch, not just
  the newest commit's changes. A documentation-only commit still uses
  [DOCS], but never publish a mixed code/documentation queue with a [DOCS]
  head or title that suppresses required validation. Arrange the
  documentation commit before a validation-requiring commit, or use a
  verified explicit validation mechanism that covers the entire batch.
  Confirm that the intended workflows run against the new published HEAD.
- Keep published, queued and accepted revisions distinct. Source review,
  mechanical equivalence checks and unpublished commits are not hosted
  validation. Count only actual executed validation jobs; do not count
  skipped jobs or transfer acceptance from an earlier HEAD to a candidate.
  Continue preparing the next independent batch while the new gates run.
- Develop submodule changes on separate scoped branches and pull requests
  based on the exact parent-pinned revision. Run their CI independently;
  do not move parent gitlinks or restart parent CI simply to expose progress.
  Record companion PRs and candidate hashes in parent checkpoints, and
  validate the actual integrated pins before claiming parent acceptance.
  For stacked PRs, ensure the base excludes unrelated existing commits and
  standalone validation covers the selected base. Merge only when authorised.
- Respect explicit hold, publication and merge instructions. A request to
  queue work does not authorise merging or bypassing CI. Audit relocated
  source paths, CMake manifests, CI compiler commands and fixtures in the
  same batch as implementation changes; preserve or strengthen assertions.

## C/C++ conventions

- Use C++23 for native C++ work; respect existing language requirements for
  C sources and other component-specific targets.
- Use Allman braces, snake_case identifiers, c_ class prefixes, s_ structure
  prefixes and m_ class-member prefixes.
- Always use braces around conditional bodies. Prefer single-return
  functions where practical.
- Treat warnings as errors. Fix the underlying issue rather than disabling
  warnings or weakening build settings.
- Avoid unnecessary third-party tooling and dependencies. Use the existing
  pinned single-header nlohmann/json dependency through FetchContent in
  the build's _deps directory where JSON is needed by the native backend.

## Correctness and compatibility

- Preserve existing ABI, guest execution semantics, instruction and
  dispatch ownership, runtime ordering and provenance guarantees.
- Use existing reference implementations and differential tests to establish
  parity. Do not change an expected result merely to make a test pass;
  correct invalid test assumptions using authenticated evidence.
- Preserve working production behaviour until its replacement has achieved
  the required feature parity and validation.
- Never bypass authentication, cache identity, ownership, runtime admission
  or supported-operation checks. Fail safely for unsupported cases.
- Preserve existing baseline IR. Do not overwrite native libraries that may
  be loaded by a running process.
- Keep native SDK object identities distinct from historical llvmlite
  caches. Authenticate source, ELF, metadata, IR/object/library hashes and
  applicable toolchain identities before reuse.
- Preserve immutable generations, atomic activation, cooperative locking,
  and ownership/provenance history during persistent discovery publication.
  Do not claim power-loss durability without evidence.

## PS2 backend and patch work

- See ps2_backend/README.md and existing component sources for current
  commands, architecture, supported features and limitations.
- Reuse the existing Python PS2 tooling as the development and differential
  reference for native migration. The completed production preparation and
  supervision backend and native launcher must not execute Python or require
  llvmlite. Retain standalone legacy scripts and differential references;
  do not restore a Python fallback inside the native launcher. Preserve
  existing reference-source provenance checks.
- Reuse the existing LLVM SDK, ORC bridge, runner formats and admission
  semantics. Do not invent an incompatible protocol just to migrate an
  implementation. Keep the LLVM-to-C converter separate.
- Use full projected recompilation as the patch differential reference.
  Reference unchanged IR directly where possible; sparse AOT overlays
  should link only affected owners, and supported ORC replacements should
  not require an additional native library.
- Preserve supported patch timing, dispatch and instruction ownership,
  certification rules, admission acknowledgements and safe refusal gates.
  Do not relax these gates merely to broaden a pilot.
- Live discovery and live patch controls must preserve guest execution
  continuity and existing restart-only restrictions. Do not substitute
  process restarts or replay for supported live operations.
- Preserve compatible group selection, independent executable/RAM
  membership, VBlank activation, numbered requests, acknowledgements and
  actual active masks.
- Maintain the existing launcher UI, graphical/embedded execution,
  controller input, memory cards, cancellation, process ownership,
  progress/output and presentation behaviour during backend integration.

## Validation and CI

- Keep tests focused on the current change and acceptance requirements.
  Fix regressions and stop expanding validation when those requirements
  have been satisfied.
- Use [BACKEND] for incremental Linux native backend and SDK validation,
  [WINDOWS] for Windows-specific validation, and [ALL] for complete
  milestone acceptance. Combine tags for both platforms. [C6] and manual
  backend dispatch retain both platforms. Use [R3000A] and [INTEGRATION]
  to explicitly request the corresponding builds. Do not treat skipped
  jobs or suite selection alone as proof of validation. See
  docs/ci-selection.md for incremental scope and gate semantics.
- Distinguish implemented, tested, and retail-qualified functionality.
  Synthetic fixtures may terminate before VBlank: admission and bounded
  report parity do not by themselves establish active-patch gameplay
  parity or retail qualification.
- Record the tested commit, relevant CI run, actual outcomes, limitations
  and outstanding work in the PR. Never report unverified tests as passed.
- Prefer available remote CI to requesting local testing. When retail or
  hardware-dependent validation genuinely requires the user, provide
  complete copy-pasteable Windows CMD commands, including checkout,
  pull, recursive submodule updates, configuration, build and execution.

## Reference development environment

- Windows repository: C:\Dev\MIPS-To-LLVM-IR-To-C
- Visual Studio 2026 Developer Command Prompt, CMake, Ninja, C++23
- LLVM 22 SDK: C:\Dev\llvm-sdk-22
- Primary retail validation target: Super Dragon Ball Z (USA),
  SLUS_214.42, CRC DE2DF62D, disc directory PS2_GAME.
- Treat local paths as reference environment details, not hard-coded
  production defaults. Keep supported Linux builds functional.
