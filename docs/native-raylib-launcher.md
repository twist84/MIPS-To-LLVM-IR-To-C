# Native raylib launcher

The Windows C++23 frontend uses the native PS2 backend exclusively. The
standalone legacy Tk launcher and Python scripts remain separate tools.
The launcher uses the existing pinned raylib/GLFW and WebGPU dependencies,
with local Segoe UI/Consolas fonts and system/default fallbacks. No fonts
are distributed.

## Build and run

From an x64 Visual Studio developer command prompt at the workspace root:

```bat
set "PS2_CPP23_SDK=C:\Dev\llvm-sdk-22"
call scripts_r5900\build_ps2_cpp23.bat
build-ps2-native\launcher\ps2_launcher.exe
```

An installed LLVM 22 development SDK, CMake and Ninja are required.
The unified build enables both native backend options, the ORC bridge
and WebGPU/raylib, disables Python discovery, and binds the actual built
CLI/runner paths and compiler. The launcher cannot be configured without
the native SDK emitter. Pass a verified static VU1 manifest to the
bootstrap if using static VU1. Use the same toolchain environment when
launching existing authenticated generations. See
[backend build and commands](../ps2_backend/README.md).

The Game tab exposes disc, PNACH, runner, ORC bridge and memory-card paths,
presentation controls, embedding and profiles 0–5. There is no Python
executable setting or C++23 On/Off control. Old saved Python/backend
selection keys are ignored; other supported saved settings remain.

The Patches tab supports Hybrid JIT, Sparse AOT and Authenticated launch
modes with the existing eligibility rules. Historical retained optimized
pairs are not a selectable native mode. A saved retained mode is refused
until the user selects a supported mode. The Direct tab has native Boot
session, Game runner and raw Native runner choices. Legacy settings import
uses the native catalogue CLI to read the existing JSON without executing
Python. See [retail evidence](native-retail-qualification.md) for accepted
execution and limitations. The B11 native-only UI change is implemented;
consult the current PR/CI checkpoint for validation.

## Frontend design and migration record

The sections below preserve design decisions and earlier validation
observations. Historical stage descriptions are not outstanding tasks.
The current build and execution instructions above take precedence.

### Settings, navigation and paths

The native launcher has Game, Game view, Patches, Performance, Runtime, Diagnostics, Direct and Output tabs, native Windows file/folder pickers, and a compact patch table with a separate description area. The log fills the remaining space. Settings are stored independently in `runtime/raylib-launcher-settings.txt` with atomic replacement. First startup imports supported values from the legacy JSON if present; the Game tab can explicitly repeat the import. Supported legacy selections are imported through the native validator; incompatible or unverifiable selections must be reselected. The legacy JSON is never rewritten. Native settings are saved explicitly, before launch and on normal exit. The performance tab exposes unpatched speed, Hybrid JIT discovery budget and idle skip; Hybrid JIT remains unlimited. All ten deinterlace choices are available at launch. Embedded game presentation and native runtime/diagnostic controls are implemented as described below.

## Stage 3 — native game viewport

The Game view tab hosts a dedicated Win32 child window. The existing runner owns its WebGPU surface, aspect fitting and fullscreen reparenting. The launcher only sizes/shows the parent viewport and uses the existing fullscreen request/ack mailboxes; the child must belong to the launcher process job and advertise that exact viewport. F11 works when the launcher or game has foreground focus, including detached fullscreen. The embedded option is persisted and migrated; turn it off for a separate game window. Close game requests normal WM_CLOSE; force termination requires holding the stop button for two seconds. The Output tab remains available during gameplay. This stage requires Windows visual validation of clipping, focus, resize and fullscreen, and does not change the runtime renderer.

### Embedded launch diagnostics

The launcher prepares a visible, nonzero-sized parent viewport before starting the supervisor. Launch, fullscreen requests and viewport geometry changes execute outside the raylib drawing pass. Geometry and visibility changes are coalesced; the renderer retains ownership of its child HWND. Per-process `runtime/raylib-launcher/<pid>/launcher.log` records startup, viewport preparation, supervisor launch and authenticated child connection/disconnection; `session.log` reports the forwarded parent HWND and supervisor exit code. These changes address a lifecycle risk reported during embedded launch; Windows runtime validation is still required.

### Cross-process GLFW input queues

The bundled pinned GLFW's Win32 event loop formerly dereferenced the active HWND's process-local `GLFW` property. Cross-process SetParent can join input queues, making that HWND belong to the other executable. The shared CMake integration generates a guarded copy of the Win32 translation unit that searches only GLFW's own local window list. The original fetched source is not modified, and configuration refuses an unexpected dependency source layout. Rebuild **both** the launcher and existing game runner, since either event pump could encounter a foreign GLFW pointer. Embedded attachment checkpoints are written to the runner log. This addresses a concrete defect, but the original exception has not yet been independently captured; retail visual retest is required.

### Live move and resize

Windows enters a modal message loop when moving or sizing a native window, blocking the ordinary raylib frame loop. The launcher now subclasses its own HWND, forwards messages to GLFW first, and redraws at the new dimensions during size/paint messages and the end of the modal loop. The repaint uses the existing OpenGL context on its owning thread, updates the parent viewport, flushes and swaps without calling EndDrawing or recursively polling input. UI interactions and log polling are suppressed during these repaints; the normal loop retains a 60 Hz cap. The host viewport uses a black background brush rather than the system-color STATIC control. No game renderer or guest changes are required. Windows visual validation remains necessary.

### Single scrollable output tab

Runtime output is displayed only in Output. Logs are read incrementally even while another tab is selected, retaining the most recent 20,000 complete lines in memory; the complete original log stays on disk. Vertical and horizontal scrollbars, wheel scrolling, Shift+wheel horizontal scrolling and keyboard navigation (while hovering over the log) support inspection. Following the latest output is enabled by default, pauses when scrolling back, and resumes with Latest or End. Successful catalogue refreshes and settings imports no longer overwrite the displayed session history with their machine-readable transport. Failed operations display their diagnostic log in Output. Very long individual lines are bounded in the GUI only.

### Multi-group launch

The Patches tab accepts multiple checked groups. Selecting an incompatible video
preset clears the conflicting selection using the catalogue's existing rules.
Cycle the launch-mode button to select Hybrid JIT, Sparse AOT or Authenticated.
Authenticated mode optionally prepares a missing full pair.
Unpatched clears the selection. All patched sessions re-inspect the exact ELF and
PNACH, validate the complete selection, and use the existing authenticated
supervisor. Historical optimized pairs remain standalone legacy-only.
When ordinary discovery is zero and the selection is eligible for Hybrid JIT or
Sparse AOT live control, a fresh session directory is created. The Patches tab
shows the certified group capability and acknowledged active mask. Mixed groups
and consolidated video presets remain restart-only. Only one mask request is
outstanding; checkboxes do not change until the runner acknowledges the exact
requested mask at VBlank. Live toggles never change the saved boot selection. Retail acknowledgement
and continuous execution were verified, but visual camera effect was not;
the maintainer deferred that qualification.

### Runtime and diagnostic settings

The scrollable Runtime and Diagnostics tabs expose the native unpatched session,
input, cache expansion, execution limit, IOP AOT/capture, tracing and dump controls.
The same headless option validator is shared by both frontends. The native default
remains full replay with the existing long dispatch and timeout limits. Unpatched
ORC JIT requires Full replay, the game window, cache-miss resume and fast overlays.
Headless modes do not attach a renderer HWND. Patched modes retain the authenticated
supervisor's runtime configuration. Scheduled patch toggles are available on the
Performance tab and are incompatible with acknowledged live control.

### Direct command and live presentation

The Direct tab runs native Boot session, Game preparation or raw Native runner
using an editable literal argument vector. Load defaults derives the same batch
paths and options used by the legacy launcher. Each tool retains its own argument
list; Preview returns the actual Windows command line and Copy copies it intact.
Tool help is routed through the normal process job and Output tab. Direct commands
are launched without a shell; both structured options and literal argv can be
edited.

Graphical sessions expose live aspect and deinterlace settings through the existing
atomic presentation files. Changes use the renderer's current polling interface;
resolution scale and texture upscaling still require a new session.

### Native control help, editing and session status

Hover over a control or patch row for about 650 ms to see its contextual help.
Tooltips also explain unavailable controls, wrap at the window edge and disappear
when the pointer leaves. All Runtime and Diagnostics controls have descriptions
based on the shared option validator.

Editable fields support a UTF-8 caret, mouse selection, Shift+arrow selection,
Home/End, Backspace/Delete, and Ctrl+A/C/X/V. Ctrl+A selects rather than
immediately clearing the field. Long values scroll horizontally with the caret.
The normal window rectangle and maximized state are stored with the native
settings; the Python settings file remains unchanged.

Session stage and available progress appear at the top of the launcher, even
outside Output. The header uses the runner's existing guest-clock speed lines
when streamed. Boot-session capture buffers the native output, so its existing
report watcher instead estimates guest-clock speed from consecutive in-progress
report snapshots and their write timestamps, only when a usable EE clock is
reported. Estimates are labelled and stale samples expire. A disabled report
snapshot interval, headless tools or buffered direct output may leave speed
unavailable. Guest speed is not rendering FPS. All diagnostic text still uses
the single Output tab; no guest/runtime source or runner rebuild is required.

The Windows build/protocol tests cover hover timing, text editing, status
parsing and window settings. Windows visual validation of the actual controls,
restored placement and live retail status remains necessary.

### Structured Direct options and high-DPI layout

Direct has two views of the same command. The structured form is the default;
click the View control to switch to literal argv. The selected view is persisted. The structured view loads the current shared option
metadata without requiring an installed game, and groups the fields using the
same metadata as the Python launcher. Click the group name or the previous-group
arrow to navigate; scroll the rows using the wheel or the minus/plus buttons.
It supports required and optional values,
flags, choices, repeated arguments, file/folder pickers and output save pickers.
Load defaults resolves the game-specific paths; unspecified options are omitted
rather than silently inserting defaults. Editing preserves the exact order of
existing arguments and does not delete unrecognised switches. The form refuses
ambiguous positional layouts, duplicate non-repeat options or split value
switches; use Literal argv for those commands. Both views share persistence,
preview and execution.

The native launcher scales its logical UI from the current monitor's reported
DPI, bounded by its minimum logical content size. Drawing, clipping, hit testing,
text selection, tooltips and viewport placement use the same logical coordinate
space. The default window is sized within the monitor work area; saved native
placement still takes precedence. DPI awareness flags and the existing renderer
embedding contract are unchanged. Unit coverage checks scale and coordinate
round trips; mixed-DPI monitor movement and the embedded HWND still need a
Windows visual test.

### Native backend startup and command-line alternative

The native catalogue CLI is mandatory for inspection and settings import.
The LLVM backend CLI is mandatory for typed replay and preparation-backed
Direct Boot/Game. The raw Native runner uses the existing C++ process
supervisor with literal arguments; it is distinct from the authenticated
generation-preparation path. Historical Direct tool identifiers are
preserved internally. The typed command-line entry point is documented in
[the backend README](../ps2_backend/README.md).

### Python-independent WebGPU configuration (native backend)

The pinned R5900 CMake configuration can provision the existing Windows WebGPU
SDK without executing Python. Configure with `-DCMAKE_DISABLE_FIND_PACKAGE_Python3=TRUE`
to explicitly exclude interpreter-dependent test registration. Existing complete
SDK layouts are reused; incomplete nonempty installs must be repaired explicitly.
Standalone legacy launcher execution remains separate.

### Unified native host build

Follow the build instructions at the beginning of this guide. For Direct
Boot/Game select the `build-ps2-native/r5900` build directory. Saved runner
and bridge paths can override the compiled defaults; verify them after
switching build directories. See the backend README for static inventory
selection.

The Direct raw Native runner also uses the C++ supervisor; no Python
wrapper is invoked. Tool help, preview, execution, presentation and
embedding retain their native transport paths. Unsupported legacy
requests refuse without an automatic fallback.

## C4 structural decomposition

The launcher entry point retains the existing frame/event loop. Private
implementation files separate UI primitives, lifecycle, settings, patch
selection, Direct commands, view rendering and output. The launcher
continues to own the same process, viewport and live patch controller in
the same member order. The C4.1–2 checkpoint requires hosted BACKEND and
GPU launcher validation; interactive Windows visual qualification is
separate. No new production dependencies or transport formats.

C4.1–7 hosted acceptance: BACKEND 48039402217 (15/15) and GPU
48039402317 (2/2), including production cold/warm replay and protocol
transport. C4.8–13 narrow private dependencies, share native path
encoding, isolate Direct settings codec and state, type navigation and
encapsulate drawing state. New protocol boundary tests and recursive
production source checks remain enabled. Final combined validation
pending; no interactive Windows visual qualification claimed.

C4.8–13 collectively accepted for hosted validation at `77699fee3f7747f4d17da591d3c680fbe62a1284`:
[BACKEND 48041427655](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48041427655)
15/15 actual jobs passed; [GPU 48041427670](https://github.com/twist84/MIPS-To-LLVM-IR-To-C/actions/runs/48041427670)
2/2 actual jobs passed, including the early recursive source guard, unified
Windows production host, cold/warm replay without executable Python
references, launcher protocol build and transport tests. Cumulative BACKEND:
300/300 jobs across 20 successful runs. C4 hosted scope is accepted;
interactive Windows visual and retail/performance validation remain separate.
