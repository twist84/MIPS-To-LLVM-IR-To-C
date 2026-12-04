# CI selection policy

Default CI: R5900 build and three short CTest shards; R3000A build/tests and integrated smoke checks retain their existing path filters. The four long game-runner shards and specialised workflows are opt-in.

| Tag | Suite |
| --- | --- |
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
