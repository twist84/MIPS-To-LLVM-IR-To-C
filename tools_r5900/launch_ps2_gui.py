"""Configure and run the Windows native PS2 launcher."""

import json
import os
from pathlib import Path
import subprocess
import sys
import shutil
from tempfile import NamedTemporaryFile, mkdtemp
import tkinter as tk
from tkinter import filedialog, messagebox, ttk

from ps2_direct_options import TOOL_OPTIONS, tool_arguments
from ps2_patch_catalogue import (CONSOLIDATED_VIDEO_GROUPS, incompatible_video_groups, inspect_catalogue,
                                 preview_selection, sanitize_selections)
from r5900_layout import game_directory, game_runtime_dir
from resolve_ps2_boot import resolve_boot_elf

ROOT = Path(__file__).resolve().parents[1]
LOG_PATH = ROOT / "runtime" / "ps2-launcher.log"
SETTINGS_PATH = ROOT / "runtime" / "ps2-launcher-settings.json"
FORCE_CLOSE_HOLD_MS = 2000


SPEEDS = {"50%": 50, "100%": 100, "150%": 150, "200%": 200, "Unlimited": 0}
RESOLUTION_SCALES = {f"{scale}x": str(scale) for scale in range(1, 5)}
TEXTURE_UPSCALES = {"Off": "0", "2x (Scale2x)": "2"}


def patch_stripe_colour(background, foreground):
    """Blend 7% of the theme foreground into its field background (Tk RGB16)."""
    return "#" + "".join(f"{round((base * 0.93 + ink * 0.07) / 257):02x}"
                         for base, ink in zip(background, foreground))


def scroll_patch_canvas(canvas, event):
    if event.num == 4:
        steps = -3
    elif event.num == 5:
        steps = 3
    elif event.delta:
        steps = max(1, abs(event.delta) // 120) * (3 if event.delta < 0 else -3)
    else:
        return "break"
    # Shift-wheel scrolls horizontally; the ordinary wheel scrolls vertically.
    horizontal = bool(event.state & 0x0001)
    view = canvas.xview if horizontal else canvas.yview
    scroll = canvas.xview_scroll if horizontal else canvas.yview_scroll
    first, last = view()
    # A fully visible axis must not move, including with a short catalogue.
    if (steps < 0 and first > 0.0) or (steps > 0 and last < 1.0):
        scroll(steps, "units")
    return "break"


PATCH_COLUMN_MINS = (240, 110, 48, 65, 55, 240, 180)
PATCH_DESCRIPTION_COLUMN = 5
PATCH_CELL_PAD_X = 4
PATCH_CELL_PAD_Y = 2


def patch_table_widths(viewport_width, fixed_width):
    """Give all remaining space to the description, retaining a readable minimum."""
    description_width = max(PATCH_COLUMN_MINS[PATCH_DESCRIPTION_COLUMN],
                            viewport_width - fixed_width)
    return fixed_width + description_width, description_width - 2 * PATCH_CELL_PAD_X


def resize_patch_canvas(canvas, table, window_id):
    # Tk can centre a scrollregion smaller than the viewport when confining
    # its origin. Keep the region at least as large as the drawable area,
    # so a short list stays anchored at the upper-left instead.
    inset = int(canvas.cget("borderwidth")) + int(canvas.cget("highlightthickness"))
    viewport_width = max(1, canvas.winfo_width() - 2 * inset)
    viewport_height = max(1, canvas.winfo_height() - 2 * inset)
    # Measure only non-description columns. Using the previous requested
    # table width would prevent shrinking after a wide description reflow.
    widths = list(PATCH_COLUMN_MINS)
    descriptions = []
    for child in table.grid_slaves():
        info = child.grid_info()
        if int(info.get("columnspan", 1)) != 1:
            continue  # Decorative full-row stripe.
        column = int(info["column"])
        if column == PATCH_DESCRIPTION_COLUMN:
            if int(info["row"]) > 0:
                descriptions.append(child)
            else:
                widths[column] = max(widths[column], child.winfo_reqwidth())
        else:
            padding = info.get("padx", 0)
            # All table cells use symmetric pixel padding.
            widths[column] = max(widths[column], child.winfo_reqwidth() + 2 * int(padding))
    fixed_width = sum(width for column, width in enumerate(widths)
                      if column != PATCH_DESCRIPTION_COLUMN)
    width, wrap = patch_table_widths(viewport_width, fixed_width)
    for label in descriptions:
        if int(float(label.cget("wraplength"))) != wrap:
            label.configure(wraplength=wrap)
    if int(float(canvas.itemcget(window_id, "width"))) != width:
        canvas.itemconfigure(window_id, width=width)
    height = max(1, table.winfo_reqheight())
    canvas.configure(scrollregion=(0, 0, width, max(height, viewport_height)))
    if width <= viewport_width:
        canvas.xview_moveto(0.0)
    if height <= viewport_height:
        canvas.yview_moveto(0.0)


def bind_patch_wheel(widget, canvas):
    # Bind only the catalogue and its children; other launcher tabs keep
    # their own wheel handling, and refresh never leaves global bindings.
    for sequence in ("<MouseWheel>", "<Button-4>", "<Button-5>"):
        widget.bind(sequence, lambda event: scroll_patch_canvas(canvas, event), add="+")


DISPLAY_ASPECTS = {"4:3 (PS2)": "4:3", "16:9": "16:9", "21:9": "21:9", "32:9": "32:9", "Native pixels": "native", "1:1": "1:1"}
DEINTERLACE_MODES = {
    "Automatic": "0", "Off": "1",
    "Weave (TFF)": "2", "Weave (BFF)": "3",
    "Bob (TFF)": "4", "Bob (BFF)": "5",
    "Blend (TFF)": "6", "Blend (BFF)": "7",
    "Adaptive (TFF)": "8", "Adaptive (BFF)": "9",
}

SESSION_MODES = {
    "Full replay": "--full",
    "Automatic": None,
    "Quick probe": "--quick",
    "Matched neutral/Cross": "--matched",
    "Recover translation cache": "--recover-cache",
}
PAD_PROFILES = {"Neutral": "--neutral", "Cross replay": "--cross", "Custom": None, "Scripted": None}
NUMERIC_SETTINGS = {
    "Cross first poll": ("PS2_PAD0_CROSS_FIRST_POLL", 1, 0xFFFFFFFF),
    "Cross poll count": ("PS2_PAD0_CROSS_POLL_COUNT", 1, 120),
    "Expansion dispatch limit": ("MAX_EXPANSION_DISPATCHES", 1, 0xFFFFFFFF),
    "Replay dispatch limit": ("MAX_REPLAY_DISPATCHES", 1, 0xFFFFFFFF),
    "Timeout (seconds)": ("BOOT_TIMEOUT_SECONDS", 1, None),
    "Expansion passes": ("EXPANSION_PASSES", 1, 64),
    "Functions per expansion": ("EXPANSION_PER_PASS", 1, 1024),
    "Compile jobs": ("EMIT_JOBS", 1, None),
    "SIF poll limit": ("SIF_POLL_LIMIT", 1, 0xFFFFFFFF),
    "Loop watchdog resumes": ("LOOP_YIELD_RESUMES", 0, 0xFFFFFFFF),
    "Trace every N dispatches": ("PS2_DISPATCH_TRACE_EVERY", 1, 0xFFFFFFFF),
    "Report snapshot interval (ms)": ("PS2_REPORT_SNAPSHOT_MS", 0, 60000),
}
COMMAND_TOOLS = ("Boot session", "Game runner (Python)", "Native runner")

PATCH_LAUNCH_MODES = {
    "Unpatched": None,
    "Authenticated": "authenticated",
    "Optimized (retained)": "optimized",
    "Hybrid JIT": "hybrid-jit",
    "Sparse AOT": "sparse-aot",
    "Unpatched (ORC JIT)": None,
}
HYBRID_PATCH_MODES = ("Hybrid JIT", "Sparse AOT")


class c_live_patch_control:
    """One outstanding state request; immutable numbered files in a fresh session."""
    def __init__(self, folder):
        self.folder = Path(folder)
        self.sequence = 0
        self.active = None
        self.pending = True

    def poll(self):
        if not self.pending:
            return False
        receipt = self.folder / f"ack-{self.sequence}.txt"
        if not receipt.is_file():
            return False
        data = receipt.read_bytes()
        if data not in (b"0\n", b"1\n"):
            raise ValueError("Invalid live patch acknowledgement.")
        self.active = data == b"1\n"
        self.pending = False
        return True

    def request(self, active):
        if self.pending or self.active is None:
            raise ValueError("Wait for the current VBlank acknowledgement.")
        sequence = self.sequence + 1
        target = self.folder / f"request-{sequence}.txt"
        if target.exists():
            raise ValueError("Live patch request already exists.")
        temporary = target.with_suffix(".tmp")
        temporary.write_bytes(b"1\n" if active else b"0\n")
        temporary.rename(target)
        self.sequence = sequence
        self.pending = True


class c_live_group_control:
    """Acknowledged per-group mask; one outstanding request per session."""
    def __init__(self, folder, names):
        self.folder = Path(folder)
        self.names = set(names)
        self.sequence = 0
        self.active = None
        self.pending = True
        self.groups = {}
        self.allowed = 0
        self.expected = None

    def poll(self):
        if not self.pending:
            return False
        receipt = self.folder / f"ack-{self.sequence}.txt"
        if not receipt.is_file():
            return False
        if self.sequence == 0:
            metadata = json.loads((self.folder / "groups.json").read_bytes())
            if metadata.get("schema") != "ee-patch-groups-v1":
                raise ValueError("Invalid patch group metadata.")
            groups = {}
            allowed = 0
            for row in metadata["groups"]:
                name, bit = row["name"], row["bit"]
                if (name not in self.names or name in groups or type(bit) is not int or
                        not 0 <= bit <= 0xffffffff or (bit and (bit & (bit - 1) or allowed & bit))):
                    raise ValueError("Invalid patch group identity.")
                if row["kind"] not in ("executable", "ram") or not isinstance(row["reason"], str):
                    raise ValueError("Invalid patch group capability.")
                groups[name] = row
                allowed |= bit
            if set(groups) != self.names or allowed != metadata["allowed"]:
                raise ValueError("Prepared patch group selection differs.")
            self.groups, self.allowed, self.expected = groups, allowed, allowed
        raw = receipt.read_bytes()
        if len(raw) > 11 or not raw.endswith(b"\n") or not raw[:-1].isdigit():
            raise ValueError("Invalid live group acknowledgement.")
        mask = int(raw[:-1])
        if mask & ~self.allowed or mask != self.expected:
            raise ValueError("Live group acknowledgement differs from requested state.")
        self.active = mask
        self.pending = False
        return True

    def request(self, name, enabled):
        if self.pending or self.active is None:
            raise ValueError("Wait for the current VBlank acknowledgement.")
        bit = self.groups.get(name, {}).get("bit", 0)
        if not bit:
            raise ValueError("This group requires a restart.")
        desired = self.active | bit if enabled else self.active & ~bit
        sequence = self.sequence + 1
        target = self.folder / f"request-{sequence}.txt"
        if target.exists():
            raise ValueError("Live group request already exists.")
        temporary = target.with_suffix(".tmp")
        temporary.write_bytes(f"{desired}\n".encode("ascii"))
        temporary.rename(target)
        self.sequence, self.expected, self.pending = sequence, desired, True


def parse_hybrid_fields(value):
    if not value.strip():
        return []
    parts = [part.strip() for part in value.split(",")]
    if any(not part.isascii() or not part.isdecimal() for part in parts):
        raise ValueError("Toggle fields must be comma-separated whole numbers.")
    fields = [int(part) for part in parts]
    if (len(fields) > 64 or any(not 2 <= field <= 0xffffffff for field in fields)
            or fields != sorted(set(fields))):
        raise ValueError("Toggle fields must be strictly increasing, from 2 to 4294967295 (maximum 64).")
    return fields


def configure_unpatched_jit(env, bridge, mode, window, resume, overlays):
    if mode != "Full replay" or not window or not resume or not overlays:
        raise ValueError("Unpatched ORC JIT requires Full replay, game window and live cache-miss resume with fast overlays.")
    bridge = Path(bridge).expanduser().resolve(strict=True)
    if not bridge.is_file():
        raise ValueError("Choose an existing native ORC bridge.")
    env.update(PS2_EE_JIT_LIBRARY=str(bridge), PS2_EE_DIRECT_DISPATCH="1",
               PS2_SKIP_HEADLESS_EXPANSION="1")


DIAGNOSTIC_SETTINGS = {
    "Watch guest word": ("PS2_WATCH_WORD", "word"),
    "Trace guest stores": ("PS2_TRACE_STORE", "word"),
    "Trace V0 writes": ("PS2_TRACE_V0", "range"),
}

 
RUNTIME_SETTINGS = {
    "idle_skip": ("PS2_IDLE_SKIP", True, "Accelerate idle polling loops"),
    "pad_script": ("PS2_PAD0_SCRIPT", "200:8:cross", "Pad script"),
    "iop_aot": ("PS2_IOP_AOT", str(ROOT / "generated" / "iop" / "aot" / "modules"), "IOP AOT library or directory"),
    "iop_capture": ("PS2_IOP_AOT_CAPTURE", str(ROOT / "generated" / "iop" / "capture"), "Capture linked IRX modules"),
    "iop_verify": ("PS2_IOP_AOT_VERIFY", False, "Verify IOP AOT (diagnostic only)"),
    "trace_ipu": ("PS2_TRACE_IPU", False, "Trace IPU"),
    "trace_cdvd": ("PS2_TRACE_CDVD", False, "Trace CDVD"),
    "trace_rpc_reject": ("PS2_TRACE_RPC_REJECT", False, "Trace rejected RPC commands"),
    "trace_iop_threads": ("PS2_TRACE_IOP_THREADS", False, "Dump IOP threads at exit"),
    "trace_iop_sema": ("PS2_TRACE_IOP_SEMA", "128", "IOP semaphore trace limit"),
    "trace_rpc_args": ("PS2_TRACE_RPC_ARGS", "0x80000593", "Trace RPC server ID"),
    "frame_dir": ("PS2_FRAME_DUMP", str(ROOT / "runtime" / "frames"), "Frame dump directory"),
    "frame_interval": (None, "60", "Frame dump interval (fields)"),
    "dump_ram": ("PS2_DUMP_RAM", str(ROOT / "runtime" / "ee-ram.bin"), "EE RAM dump file"),
}

# A populated value is not an opt-in. These switches are persisted separately
# from the parameters so a fresh install never starts tracing or writing files.
RUNTIME_GATED_FIELDS = (
    "iop_aot", "iop_capture", "trace_iop_sema", "trace_rpc_args",
    "frame_dir", "dump_ram",
)
RUNTIME_SETTINGS.update({
    f"{key}_enabled": (None, False, RUNTIME_SETTINGS[key][2])
    for key in RUNTIME_GATED_FIELDS
})

PAD_BUTTONS = frozenset(
    "select l3 r3 start up right down left l2 r2 l1 r1 triangle circle cross square".split()
)


def validate_pad_script(raw):
    steps = [step for step in raw.replace(";", ",").split(",") if step]
    if not 1 <= len(steps) <= 256:
        raise ValueError("Pad script requires 1–256 steps.")
    for step in steps:
        parts = step.split(":")
        if len(parts) != 3:
            raise ValueError("Pad script: expected FIRST:HOLD:BUTTON[+BUTTON].")
        first, hold, buttons = parts
        if (not first.isascii() or not first.isdecimal() or len(first) > 9 or
                not hold.isascii() or not hold.isdecimal() or len(hold) > 9 or
                int(first) < 1 or not 1 <= int(hold) <= 600 or
                any(button.lower() not in PAD_BUTTONS for button in buttons.split("+"))):
            raise ValueError(f"Invalid pad script step: {step}")
    return ",".join(steps)


def runtime_overrides(mode, pad, window, snapshot, values):
    """Translate persisted runtime controls into explicit, per-launch environment."""
    if mode == "Recover translation cache":
        return {}
    values = {**{key: default for key, (_, default, _) in RUNTIME_SETTINGS.items()}, **values}
    env = {"PS2_IDLE_SKIP": str(int(values["idle_skip"]))}
    if mode != "Matched neutral/Cross" and pad == "Scripted":
        env["PS2_PAD0_SCRIPT"] = validate_pad_script(values["pad_script"].strip())
    for key in ("trace_ipu", "trace_cdvd", "trace_rpc_reject", "trace_iop_threads"):
        if values[key]:
            env[RUNTIME_SETTINGS[key][0]] = "1"
    for key, minimum, maximum in (("trace_iop_sema", 0, 0xffffffff),
                                   ("trace_rpc_args", 0, 0xffffffff)):
        if not values[f"{key}_enabled"]:
            continue
        raw = values[key].strip()
        if not raw:
            raise ValueError(f"Enter a value for {RUNTIME_SETTINGS[key][2]}.")
        if raw:
            try:
                number = int(raw, 16 if raw.lower().startswith("0x") else 10)
                if not minimum <= number <= maximum:
                    raise ValueError
            except ValueError:
                raise ValueError(f"{RUNTIME_SETTINGS[key][2]} must be a 32-bit unsigned integer.") from None
            env[RUNTIME_SETTINGS[key][0]] = str(number)
    aot = values["iop_aot"].strip() if values["iop_aot_enabled"] else ""
    if values["iop_aot_enabled"]:
        if not aot:
            raise ValueError("Choose an IOP AOT library or directory.")
        path = Path(aot).expanduser().resolve()
        suffix = ".dll" if os.name == "nt" else ".so"
        capture_enabled = values["iop_capture_enabled"] and mode != "Matched neutral/Cross"
        # Both boxes enabled is the normal first-run workflow. No DLL can
        # exist until the game has captured and linked its IRX modules.
        has_libraries = path.is_file() or (
            path.is_dir() and any(p.is_file() for p in path.glob(f"*{suffix}"))
        )
        if has_libraries:
            env["PS2_IOP_AOT"] = str(path)
        elif capture_enabled and path.name == "modules" and (not path.exists() or path.is_dir()):
            if values["iop_verify"]:
                raise ValueError("Disable IOP AOT verification until the first capture has been compiled.")
            env["PS2_IOP_AOT_BUILD_OUT"] = str(path.parent)
        else:
            raise ValueError("No IOP AOT libraries found. Enable IRX capture and use an OUT/modules directory for the first build.")
    if values["iop_verify"]:
        if "PS2_IOP_AOT" not in env:
            raise ValueError("IOP AOT verification requires an existing AOT library.")
        env["PS2_IOP_AOT_VERIFY"] = "1"
    # Output-producing probes are excluded from matched runs to avoid one
    # replay overwriting the other. Capture is supported in ordinary sessions.
    if mode != "Matched neutral/Cross":
        for key in ("iop_capture", "dump_ram"):
            if not values[f"{key}_enabled"]:
                continue
            raw = values[key].strip()
            if not raw:
                raise ValueError(f"Choose a destination for {RUNTIME_SETTINGS[key][2]}.")
            if raw:
                path = Path(raw).expanduser().resolve()
                if key == "iop_capture":
                    if path.exists() and not path.is_dir():
                        raise ValueError("IRX capture destination must be a directory.")
                elif path.is_dir():
                    raise ValueError("RAM dump requires a file, not a directory.")
                env[RUNTIME_SETTINGS[key][0]] = str(path)
        raw = values["frame_dir"].strip()
        if values["frame_dir_enabled"] and mode in ("Full replay", "Automatic") and (window or snapshot):
            if not raw:
                raise ValueError("Choose a frame dump directory.")
            path = Path(raw).expanduser().resolve()
            if path.exists() and not path.is_dir():
                raise ValueError("Frame dump destination must be a directory.")
            interval = values["frame_interval"].strip()
            if not interval.isascii() or not interval.isdecimal() or not 1 <= int(interval) <= 0xffffffff:
                raise ValueError("Frame dump interval must be 1–4294967295 fields.")
            env["PS2_FRAME_DUMP"] = f"{path}:{int(interval)}"
    return env


def prepare_runtime_outputs(env):
    """Create only the directories requested by enabled output probes."""
    for key in ("PS2_IOP_AOT_CAPTURE", "PS2_FRAME_DUMP", "PS2_DUMP_RAM"):
        if key not in env:
            continue
        path = env[key]
        if key == "PS2_FRAME_DUMP":
            path = path.rsplit(":", 1)[0]
        directory = Path(path)
        if key == "PS2_DUMP_RAM":
            directory = directory.parent
        directory.mkdir(parents=True, exist_ok=True)


def diagnostic_overrides(values):
    """Validate optional read-only native guest diagnostics."""
    result = {}
    for label, (key, kind) in DIAGNOSTIC_SETTINGS.items():
        raw = values.get(label, "").strip()
        if not raw:
            continue
        try:
            if kind == "word":
                address = int(raw, 0)
                if not 0 <= address <= 0xffffffff or (address & 3):
                    raise ValueError
                result[key] = f"0x{address:08x}"
            else:
                first, last = raw.split(":", 1)
                start = int(first, 0)
                end = int(last, 0)
                if (start < 0 or end > 0xffffffff or
                        start > end or end - start > 0x2000 or
                        (start & 3) or (end & 3)):
                    raise ValueError
                result[key] = f"0x{start:08x}:0x{end:08x}"
        except (ValueError, TypeError):
            requirement = (
                "a 4-byte-aligned 32-bit address" if kind == "word" else
                "an aligned START:END range no larger than 0x2000 bytes"
            )
            raise ValueError(f"{label} must be {requirement}.") from None
    return result


OPTION_HELP = {
    "Extracted disc": "Folder containing the extracted game files and SYSTEM.CNF.",
    "Memory card": "Optional raw 8,650,752-byte PS2 card image for slot 1. Game writes may be saved to this file.",
    "Session mode": (
        "Full replay runs the traced boot. Automatic uses the launcher’s normal selection. "
        "Quick probe checks cached coverage. Matched replay runs neutral and Cross inputs "
        "with the same cached code. Cache recovery reconstructs known IR without running the game."
    ),
    "Controller profile": (
        "Neutral leaves the controller free of scripted presses. Cross replay injects "
        "eight polls starting at poll 200. Custom uses Limits and diagnostics; Scripted uses the Runtime tab."
    ),
    "WebGPU window": "Open the raylib game window with live controller input. Available for Full replay and Automatic.",
    "Deinterlacing": "Reconstruct interlaced fields at presentation: weave, bob, blend or motion-adaptive. TFF/BFF selects top/bottom field first. Changes apply during gameplay; raw captures are unchanged.",
    "Texture upscaling": "Reconstruct eligible decoded textures at twice their native dimensions. Experimental; may increase GPU cost. Independent of resolution scale. Applies on the next launch.",
    "Resolution scale": "Native GS render resolution multiplier (PS2_SCALE). 1x is native; higher values require more GPU memory and work. The renderer may reduce the scale to fit device limits. Applies on the next launch.",
    "Display aspect": "Host presentation aspect ratio. 4:3 corrects PS2 non-square pixels; Native pixels preserves raw GS dimensions. Changes apply during gameplay; raw captures are unchanged and display captures use the selected aspect.",
    "Speed": "Target emulation speed for the game window. Headless expansion remains unpaced.",
    "WebGPU snapshot": "Save a WebGPU-rendered display snapshot. Available for Full replay and Automatic.",
    "Show game in launcher tab": (
        "Embed the native raylib/WebGPU window in the Game window tab rather than "
        "opening it separately. The Game tab's WebGPU window option must also be enabled. "
        "Windows only; this does not emulate a video stream or restart the game."
    ),
    "Resume after cache miss": (
        "Keep the current game process and guest state alive while an absent EE function "
        "is compiled and hot-loaded. Available during Automatic, Full replay and Quick probe. "
        "This is not a persistent savestate: closing the process loses its state. "
        "Uncheck to restart each replay after compiling a missing function. "
        "The Performance tab selects fast overlays or full relinks for live misses."
    ),
    "Precompile all functions on a cold cache": (
        "On a genuinely cold translation, compile all statically discovered EE functions "
        "before boot instead of repeatedly pausing for them. Existing valid caches are reused "
        "without retranslating. Uncheck to compile the entry point first."
    ),
    "Fast live overlays": (
        "After a live cache miss, compile and load only the newly discovered EE functions "
        "as an overlay DLL. This is PR #152's fast path, enabled by default. "
        "Uncheck to use the legacy whole-library relink on each live miss. "
        "Requires Resume after cache miss on the Game tab."
    ),
    "Accept changed IR hashes": "Allow cache recovery to accept IR hashes that differ from the saved manifest.",
    "Cross first poll": "The first port 1 controller poll that receives scripted Cross. Select the Custom profile to use it.",
    "Cross poll count": "How many consecutive polls hold Cross. Select the Custom profile to use it.",
    "Expansion dispatch limit": "Maximum translated EE dispatches in each headless expansion pass or quick probe.",
    "Replay dispatch limit": "Maximum translated EE dispatches in the final traced replay (including the game window), or each matched replay.",
    "Timeout (seconds)": "Wall-clock timeout for a replay or probe, in seconds.",
    "Expansion passes": "Maximum auto-expansion passes. Range 1–64.",
    "Functions per expansion": (
        "Maximum newly compiled EE functions per pass (1–1024). With live resume, "
        "the guest keeps running until this limit is reached or another stop occurs."
    ),
    "Compile jobs": "Number of parallel jobs used to compile translated guest code.",
    "SIF poll limit": "Maximum polling iterations allowed at a SIF wait boundary.",
    "Loop watchdog resumes": "How many times to resume the native loop watchdog between progress events. Zero stops on the first watchdog hit.",
    "Trace every N dispatches": "Sample ordinary verbose dispatch lines at this interval. One logs every dispatch.",
    "Report snapshot interval (ms)": "Interval between periodic JSON reports, in milliseconds. Zero uses dispatch-based checkpoints.",
    "Watch guest word": "Track changes between native dispatches. Example: 0x0044081c (sound-object handle).",
    "Trace guest stores": "Capture the exact guest STORE PCs and operands modifying this word (first 64 events). Example: 0x0044081c.",
    "Trace V0 writes": "Trace low-64-bit V0 assignments within an aligned guest PC range START:END (first 64 events). Example: 0x00137970:0x00137d18.",
    "Accelerate idle polling loops": "Enable the runtime idle-loop accelerator. Uncheck for baseline comparisons.",
    "Pad script": "Select Scripted on the Game tab. Example: 740:8:cross,2900:8:cross,3500:4:start. Combine buttons with +.",
    "IOP AOT library or directory": "Load an IRX library or OUT/modules directory. With capture enabled, missing libraries are built after the first replay.",
    "Capture linked IRX modules": "Capture relocated and linked IRX bytes for tools_r5900/build_iop_aot.py. Directory created when enabled.",
    "Verify IOP AOT (diagnostic only)": "Replay translated calls on the interpreter; expensive and may repeat MMIO side effects. Do not use for normal play.",
    "Trace IPU": "Log IPU commands and MMIO activity.",
    "Trace CDVD": "Log disc searches and reads.",
    "Trace rejected RPC commands": "Dump refused SIF RPC command words.",
    "Dump IOP threads at exit": "Print IOP thread state when the runner exits.",
    "IOP semaphore trace limit": "Tick to override the bounded semaphore event count (runtime default: 128).",
    "Trace RPC server ID": "Dump requests for this server ID (decimal or 0x hexadecimal).",
    "Frame dump directory": "Directory for periodic WebGPU PPM output; created when enabled. Only used in graphical replay modes.",
    "Frame dump interval (fields)": "Number of GS fields between frame dumps.",
    "EE RAM dump file": "Write the 32 MiB EE RAM image at exit. Existing files may be overwritten.",
    "Tool": "Choose the boot session orchestrator, Python game runner, or native executable for a direct command.",
    "Native executable": "Path to ee_game_runner.exe for the Native runner tool.",
    "Arguments": "Enter one argument per line. Keep paths containing spaces on one line without surrounding quotes.",
    "Show --help": "Print the selected tool’s command-line help in the output pane.",
    "Launch": "Launch or close the running session. Hold Force close for two seconds only if normal shutdown is stuck.",
    "Fullscreen": "Show only the embedded game on the entire screen. Press F11 to enter or exit fullscreen.",
}


class Tooltip:
    def __init__(self, widget, text):
        self.widget = widget
        self.text = text
        self.pending = None
        self.popup = None
        widget.bind("<Enter>", self.schedule, add="+")
        for event in ("<Leave>", "<ButtonPress>", "<Unmap>", "<Destroy>"):
            widget.bind(event, self.hide, add="+")

    def schedule(self, _event):
        self.hide()
        self.pending = self.widget.after(500, self.show)

    def show(self):
        self.pending = None
        popup = tk.Toplevel(self.widget)
        self.popup = popup
        popup.withdraw()
        popup.overrideredirect(True)
        ttk.Label(
            popup, text=self.text, wraplength=320, padding=(8, 5), relief="solid"
        ).pack()
        popup.update_idletasks()
        x = self.widget.winfo_rootx()
        y = self.widget.winfo_rooty() + self.widget.winfo_height() + 3
        popup.geometry(f"{x:+d}{y:+d}")
        popup.deiconify()

    def hide(self, _event=None):
        if self.pending is not None:
            self.widget.after_cancel(self.pending)
            self.pending = None
        if self.popup is not None:
            self.popup.destroy()
            self.popup = None



def replay_limits(mode):
    if mode == "Quick probe":
        return "100000", "120"
    if mode in ("Full replay", "Matched neutral/Cross"):
        return "6000000", "600"
    return "", ""


def default_settings():
    dispatches, timeout = replay_limits("Full replay")
    runner = ROOT / "build" / "ee_game_runner.exe"
    release_runner = runner.parent / "Release" / runner.name
    if not runner.is_file() and release_runner.is_file():
        runner = release_runner
    return {
        "disc": str(ROOT / "PS2_GAME"),
        "card": "",
        "mode": "Full replay",
        "pad": "Neutral",
        "accept_ir": False,
        "window": True,
        "embed_game_window": True,
        "snapshot": True,
        "speed": "100%",
        "resolution_scale": "1x",
        "texture_upscale": "Off",
        "display_aspect": "4:3 (PS2)",
        "patch_directory": str(ROOT / "runtime" / "patches"),
        "patch_preview_selections": {},
        "patch_launch_mode": "Unpatched",
        "patch_prepare_missing": False,
        "hybrid_bridge": str(ROOT / "build-ee-orc" / "ee_orc" / "ee_orc_native.dll"),
        "hybrid_discovery": "0",
        "hybrid_toggle": "",
        "hybrid_data_toggle": "",
        "hybrid_idle": True,
        "deinterlace": "Automatic",
        "cache_miss_resume": True,
        "precompile_all": True,
        "fast_overlays": True,
        **{key: default for key, (_, default, _) in RUNTIME_SETTINGS.items()},
        "diagnostics": {label: "" for label in DIAGNOSTIC_SETTINGS},
        "tool": COMMAND_TOOLS[0],
        "executable": str(runner),
        "arguments": "",
        "tool_options": {},
        "numeric": {
            "PS2_PAD0_CROSS_FIRST_POLL": "200",
            "PS2_PAD0_CROSS_POLL_COUNT": "8",
            "MAX_EXPANSION_DISPATCHES": dispatches,
            "MAX_REPLAY_DISPATCHES": dispatches,
            "BOOT_TIMEOUT_SECONDS": timeout,
            "EXPANSION_PASSES": "8",
            "EXPANSION_PER_PASS": "128",
            "EMIT_JOBS": "",
            "SIF_POLL_LIMIT": "2048",
            "LOOP_YIELD_RESUMES": "16",
            "PS2_DISPATCH_TRACE_EVERY": "1024",
            "PS2_REPORT_SNAPSHOT_MS": "2000",
        },
    }


def batch_tool_defaults(disc):
    """Map the batch launcher's full-replay defaults to each tool's CLI."""
    numeric = default_settings()["numeric"]
    disc = Path(disc).expanduser()
    work = Path("generated") / "<ELF_ID>" / "ee"
    session = Path("runtime") / "<ELF_ID>"
    try:
        elf = resolve_boot_elf(disc)
        work = game_directory(elf) / "ee"
        session = game_runtime_dir(work)
    except (OSError, ValueError):
        pass
    common = {
        "--disc-folder": str(disc),
        "--report": str(session / "first-boot.json"),
        "--gs-snapshot": str(session / "gs-display.ppm"),
        "--gs-upload-snapshot": str(session / "gs-upload.ppm"),
        "--gs-webgpu-snapshot": str(session / "gs-webgpu.ppm"),
        "--gs-webgpu-window": True,
        "--max-dispatches": numeric["MAX_REPLAY_DISPATCHES"],
        "--loop-budget": "1000000",
        "--loop-yield-resumes": numeric["LOOP_YIELD_RESUMES"],
        "--sif-poll-limit": numeric["SIF_POLL_LIMIT"],
        "--hle-startup": True,
        "--kseg-ram": True,
    }
    try:
        common["elf"] = str(resolve_boot_elf(disc))
    except (OSError, ValueError):
        pass
    python_defaults = {
        **common,
        "--build-dir": "build",
        "--config": "Release",
        "--work-dir": str(work),
        "--emit-jobs": numeric["EMIT_JOBS"] or str(min(32, os.cpu_count() or 8)),
        "--emit-opt": "0",
        "--functions": "all",
        "--timeout-seconds": numeric["BOOT_TIMEOUT_SECONDS"],
    }
    defaults = {
        "Boot session": {
            **python_defaults,
            "--disc-root": str(disc),
            "--expansion-passes": numeric["EXPANSION_PASSES"],
            "--expansion-per-pass": numeric["EXPANSION_PER_PASS"],
            "--replay-after-expand": False,
            "--live-full-relink": False,
            "--ll-progress": True,
        },
        "Game runner (Python)": {
            **python_defaults,
            "--auto-expand": numeric["EXPANSION_PER_PASS"],
            "--replay-after-expand": False,
            "--live-full-relink": False,
            "--trace": True,
        },
        "Native runner": {
            **common,
            "library": str(work / "game-translated.dll"),
            "--trace": True,
        },
    }
    for tool, values in defaults.items():
        for option in TOOL_OPTIONS[tool]["Trace"]:
            if option.kind != "flag":
                values[option.name] = option.default
    return defaults


def load_settings(path):
    settings = default_settings()
    try:
        saved = json.loads(path.read_text(encoding="utf-8"))
    except FileNotFoundError:
        return settings, ""
    except (OSError, ValueError):
        return settings, f"Could not read {path.name}. Loaded defaults."
    if not isinstance(saved, dict):
        return settings, f"Invalid {path.name}. Loaded defaults."
    for key, default in settings.items():
        value = saved.get(key)
        if type(value) is type(default) and key not in ("numeric", "tool_options", "diagnostics"):
            settings[key] = value
    settings["patch_preview_selections"] = sanitize_selections(saved.get("patch_preview_selections"))
    # Older versions used a nonempty field as the opt-in. Preserve those
    # choices while filling previously blank fields with the new defaults.
    for key in RUNTIME_GATED_FIELDS:
        enabled = f"{key}_enabled"
        if enabled not in saved:
            settings[enabled] = isinstance(saved.get(key), str) and bool(saved[key].strip())
        if not settings[key].strip():
            settings[key] = RUNTIME_SETTINGS[key][1]
    if not settings["pad_script"].strip():
        settings["pad_script"] = RUNTIME_SETTINGS["pad_script"][1]
    if not settings["frame_interval"].strip():
        settings["frame_interval"] = RUNTIME_SETTINGS["frame_interval"][1]
    for key, choices in (("mode", SESSION_MODES), ("pad", PAD_PROFILES), ("tool", COMMAND_TOOLS), ("speed", SPEEDS), ("resolution_scale", RESOLUTION_SCALES), ("texture_upscale", TEXTURE_UPSCALES), ("display_aspect", DISPLAY_ASPECTS), ("deinterlace", DEINTERLACE_MODES), ("patch_launch_mode", PATCH_LAUNCH_MODES)):
        if settings[key] not in choices:
            settings[key] = default_settings()[key]
    saved_diagnostics = saved.get("diagnostics")
    if isinstance(saved_diagnostics, dict):
        for label in DIAGNOSTIC_SETTINGS:
            if isinstance(saved_diagnostics.get(label), str):
                settings["diagnostics"][label] = saved_diagnostics[label]
    saved_numeric = saved.get("numeric")
    numeric = settings["numeric"]
    dispatches, numeric["BOOT_TIMEOUT_SECONDS"] = replay_limits(settings["mode"])
    numeric["MAX_EXPANSION_DISPATCHES"] = dispatches
    numeric["MAX_REPLAY_DISPATCHES"] = dispatches
    if isinstance(saved_numeric, dict):
        # Preserve the previous shared setting when migrating old settings.
        legacy_limit = saved_numeric.get("MAX_DISPATCHES")
        if isinstance(legacy_limit, str):
            numeric["MAX_EXPANSION_DISPATCHES"] = legacy_limit
            numeric["MAX_REPLAY_DISPATCHES"] = legacy_limit
        for key in numeric:
            if isinstance(saved_numeric.get(key), str):
                numeric[key] = saved_numeric[key]
    saved_tools = saved.get("tool_options")
    if isinstance(saved_tools, dict):
        for tool, groups in TOOL_OPTIONS.items():
            raw = saved_tools.get(tool)
            if not isinstance(raw, dict):
                continue
            typed = {
                option.name: raw[option.name]
                for options in groups.values() for option in options
                if type(raw.get(option.name)) is (bool if option.kind == "flag" else str)
            }
            if isinstance(raw.get("extra"), str):
                typed["extra"] = raw["extra"]
            settings["tool_options"][tool] = typed
    if settings["arguments"]:
        selected_options = settings["tool_options"].setdefault(settings["tool"], {})
        selected_options.setdefault("extra", settings["arguments"])
        # Old manual argv already contains its own positionals and flags.
        for options in TOOL_OPTIONS[settings["tool"]].values():
            for option in options:
                selected_options.setdefault(option.name, False if option.kind == "flag" else "")
        settings["arguments"] = ""
    return settings, ""


def save_settings(path, settings):
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = None
    try:
        with NamedTemporaryFile(
            mode="w", encoding="utf-8", dir=path.parent, delete=False
        ) as output:
            temporary = Path(output.name)
            json.dump(settings, output, indent=2, ensure_ascii=False)
            output.write("\n")
        temporary.replace(path)
    finally:
        if temporary is not None:
            temporary.unlink(missing_ok=True)


def launcher_options(mode, pad, accept_new_ir, window, snapshot, values,
                     resume_on_cache_miss=True, precompile_all=True,
                     fast_overlays=True, diagnostics=None, runtime=None):
    args = []
    mode_flag = SESSION_MODES[mode]
    if mode_flag:
        args.append(mode_flag)
    if mode == "Recover translation cache" and accept_new_ir:
        args.append("--accept-new-ir")
    supports_expansion = mode not in (
        "Matched neutral/Cross", "Recover translation cache"
    )
    if not resume_on_cache_miss and supports_expansion:
        args.append("--replay-after-expand")
    if resume_on_cache_miss and supports_expansion and not fast_overlays:
        args.append("--live-full-relink")
    env = {}
    if supports_expansion:
        env["PRECOMPILE_ALL"] = str(int(precompile_all))
        env.update(diagnostic_overrides(diagnostics or {}))
    if mode in ("Automatic", "Full replay"):
        env["EE_WEBGPU_WINDOW"] = str(int(window))
        env["EE_WEBGPU_SNAPSHOT"] = str(int(snapshot))
    uses_pad_profile = mode not in ("Matched neutral/Cross", "Recover translation cache")
    if uses_pad_profile and PAD_PROFILES[pad]:
        args.append(PAD_PROFILES[pad])

    for label, (key, minimum, maximum) in NUMERIC_SETTINGS.items():
        value = values[label].strip()
        if key.startswith("PS2_PAD0_CROSS_") and not (uses_pad_profile and pad == "Custom"):
            continue
        if not value:
            continue
        if not value.isascii() or not value.isdecimal():
            raise ValueError(f"{label} must be a whole number.")
        number = int(value)
        if number < minimum or (maximum is not None and number > maximum):
            limit = f"{minimum}–{maximum}" if maximum is not None else f"{minimum} or more"
            raise ValueError(f"{label} must be {limit}.")
        env[key] = str(number)
    if uses_pad_profile and pad == "Custom":
        if not all(key in env for key in ("PS2_PAD0_CROSS_FIRST_POLL", "PS2_PAD0_CROSS_POLL_COUNT")):
            raise ValueError("Set both values for the custom Cross pulse.")
    env.update(runtime_overrides(mode, pad, window, snapshot, runtime or {}))
    return args, env


def configure_game_window_environment(env, parent_handle=None):
    """Pass an optional live Tk Win32 parent HWND to the native game runner.

    Batch/Python boot layers inherit the environment and do not need an
    additional CLI argument. Never inherit a stale handle from a prior run.
    """
    env.pop("PS2_GS_PARENT_HWND", None)
    if parent_handle is not None:
        if isinstance(parent_handle, bool) or not isinstance(parent_handle, int) or parent_handle <= 0:
            raise ValueError("Game window parent must be a valid Win32 HWND.")
        env["PS2_GS_PARENT_HWND"] = str(parent_handle)


def direct_command(tool, executable, arguments, help_only=False):
    if tool == "Native runner":
        path = Path(executable).expanduser().resolve()
        if not path.is_file():
            raise ValueError("Choose an existing native runner executable.")
        command = [str(path)]
    else:
        script = "run_boot_session.py" if tool == "Boot session" else "run_game.py"
        command = [sys.executable, str(ROOT / "tools_r5900" / script)]
    if help_only:
        return command + ["--help"]
    # One argument per line keeps Windows paths and whitespace literal.
    return command + arguments


def write_presentation_setting(path, value):
    """Publish one complete presentation setting to the current native session."""
    temporary = None
    try:
        with NamedTemporaryFile(mode="w", encoding="ascii", dir=path.parent,
                                delete=False) as output:
            temporary = Path(output.name)
            output.write(value)
        temporary.replace(path)
    finally:
        if temporary is not None:
            temporary.unlink(missing_ok=True)


def write_deinterlace_mode(path, selection):
    write_presentation_setting(path, DEINTERLACE_MODES[selection])


def write_display_aspect(path, selection):
    write_presentation_setting(path, DISPLAY_ASPECTS[selection])


class c_detached_fullscreen:
    """Asynchronous native-window mailbox; never reparent from Tk's thread."""
    def __init__(self, host):
        self.host = host
        self.handle = None
        self.sequence = 0
        self.pending = None
        if os.name == "nt":
            import ctypes
            from ctypes import wintypes

            user32 = ctypes.WinDLL("user32", use_last_error=True)

            def api(name, result, *args):
                fn = getattr(user32, name)
                fn.restype = result
                fn.argtypes = args
                return fn

            self.find_window = api("FindWindowExW", wintypes.HWND, wintypes.HWND,
                                   wintypes.HWND, wintypes.LPCWSTR, wintypes.LPCWSTR)
            self.is_window = api("IsWindow", wintypes.BOOL, wintypes.HWND)
            self.get_property = api("GetPropW", wintypes.HANDLE, wintypes.HWND, wintypes.LPCWSTR)
            self.set_property = api("SetPropW", wintypes.BOOL, wintypes.HWND,
                                    wintypes.LPCWSTR, wintypes.HANDLE)

    def child(self):
        if os.name != "nt":
            return None
        parent = self.host.winfo_id()
        if self.handle and self.is_window(self.handle) and (
                self.get_property(self.handle, "MipsEmbeddedViewport") == parent):
            return self.handle
        handle = self.find_window(parent, None, None, "PlayStation 2 - native WebGPU")
        self.handle = handle if handle and (
            self.get_property(handle, "MipsEmbeddedViewport") == parent) else None
        return self.handle

    def request(self, enabled):
        handle = self.child()
        if not handle:
            raise OSError("Native fullscreen control unavailable; rebuild the runner")
        self.sequence += 1
        value = self.sequence * 8 + (2 if enabled else 1)
        if not self.set_property(handle, "MipsFullscreenRequest", value):
            raise OSError("Could not send native fullscreen request")
        self.pending = (value, enabled)

    def poll(self):
        if self.pending is None:
            return None
        handle = self.child()
        if not handle:
            return None
        value, enabled = self.pending
        ack = self.get_property(handle, "MipsFullscreenAck")
        if ack not in (value, value | 4):
            return None
        self.pending = None
        return enabled, ack == value

    def reset(self):
        self.handle = None
        self.pending = None
        self.sequence = 0


def fullscreen_key_reader(window, virtual_key=0x7A, native_window=lambda: None):
    """Read a key only while the launcher or native child owns foreground focus."""
    if os.name != "nt":
        return lambda: False
    import ctypes
    from ctypes import wintypes

    user32 = ctypes.WinDLL("user32", use_last_error=True)
    foreground = user32.GetForegroundWindow
    foreground.argtypes = ()
    foreground.restype = wintypes.HWND
    ancestor = user32.GetAncestor
    ancestor.argtypes = (wintypes.HWND, wintypes.UINT)
    ancestor.restype = wintypes.HWND
    key_state = user32.GetAsyncKeyState
    key_state.argtypes = (ctypes.c_int,)
    key_state.restype = ctypes.c_short

    def pressed():
        active = foreground()
        # GA_ROOT includes the Tk Win32 wrapper and the embedded raylib HWND.
        if not active:
            return False
        root = ancestor(active, 2)
        if root != ancestor(window.winfo_id(), 2) and root != native_window():
            return False
        return bool(key_state(virtual_key) & 0x8000)

    return pressed


def game_context_input_reader(window, host, native_window=lambda: None):
    """Observe right-clicks over the native child HWND, not the whole desktop."""
    if os.name != "nt":
        return lambda: (False, None)
    import ctypes
    from ctypes import wintypes

    user32 = ctypes.WinDLL("user32", use_last_error=True)
    foreground = user32.GetForegroundWindow
    foreground.argtypes = ()
    foreground.restype = wintypes.HWND
    ancestor = user32.GetAncestor
    ancestor.argtypes = (wintypes.HWND, wintypes.UINT)
    ancestor.restype = wintypes.HWND
    key_state = user32.GetAsyncKeyState
    key_state.argtypes = (ctypes.c_int,)
    key_state.restype = ctypes.c_short
    get_cursor = user32.GetCursorPos
    get_cursor.argtypes = (ctypes.POINTER(wintypes.POINT),)
    get_cursor.restype = wintypes.BOOL
    get_rect = user32.GetWindowRect
    get_rect.argtypes = (wintypes.HWND, ctypes.POINTER(wintypes.RECT))
    get_rect.restype = wintypes.BOOL
    was_down = False

    def read():
        nonlocal was_down
        down = bool(key_state(0x02) & 0x8000)  # VK_RBUTTON
        changed = down != was_down
        was_down = down
        active = foreground()
        if not active:
            return False, None
        root = ancestor(active, 2)
        detached = native_window()
        if root == ancestor(window.winfo_id(), 2):
            target = host.winfo_id() if host.winfo_ismapped() else None
        elif detached and root == detached:
            target = detached
        else:
            return False, None
        if not changed:
            return down, None
        # Read the relevant viewport only on mouse-button transitions.
        # The detached game owns its top-level HWND and is not topmost.
        point = wintypes.POINT()
        rect = wintypes.RECT()
        if (target and get_cursor(ctypes.byref(point)) and
                get_rect(target, ctypes.byref(rect)) and
                rect.left <= point.x < rect.right and rect.top <= point.y < rect.bottom):
            return down, (point.x, point.y)
        return down, None

    return read


def request_embedded_close(parent_handle, native_handle=None):
    """Request a normal close of the native child so the runner can finalize."""
    if os.name != "nt" or not parent_handle:
        return False
    import ctypes
    from ctypes import wintypes

    user32 = ctypes.WinDLL("user32", use_last_error=True)
    find_window = user32.FindWindowExW
    find_window.argtypes = (wintypes.HWND, wintypes.HWND, wintypes.LPCWSTR, wintypes.LPCWSTR)
    find_window.restype = wintypes.HWND
    post_message = user32.PostMessageW
    post_message.argtypes = (wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM)
    post_message.restype = wintypes.BOOL
    child = native_handle or find_window(parent_handle, None, None, "PlayStation 2 - native WebGPU")
    return bool(child and post_message(child, 0x0010, 0, 0))  # WM_CLOSE


def stop_process_tree(process):
    """Stop the batch/Python/native/compile tree, not just its cmd.exe root."""
    if process.poll() is not None:
        return None
    return subprocess.Popen(
        ["taskkill.exe", "/PID", str(process.pid), "/T", "/F"],
        stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
        stderr=subprocess.STDOUT, creationflags=subprocess.CREATE_NO_WINDOW,
    )


class Launcher(ttk.Frame):
    def __init__(self, window):
        super().__init__(window, padding=18)
        self.grid(sticky="nsew")
        self.columnconfigure(1, weight=1)
        self.rowconfigure(0, weight=2)
        self.rowconfigure(4, weight=1)
        settings, warning = load_settings(SETTINGS_PATH)
        self.fields = {
            key: (tk.BooleanVar if isinstance(value, bool) else tk.StringVar)(value=value)
            for key, value in settings.items() if key not in (
                "numeric", "arguments", "tool_options", "diagnostics", "patch_preview_selections")
        }
        self.patch_selections = settings["patch_preview_selections"]
        self.patch_catalogue = None
        # Restore the configured mode, but never launch or apply patches
        # until the user explicitly launches an authenticated selection.
        self.patch_launch_mode = self.fields["patch_launch_mode"]
        self.patch_prepare_missing = self.fields["patch_prepare_missing"]
        self.hybrid_bridge = self.fields["hybrid_bridge"]
        self.hybrid_discovery = self.fields["hybrid_discovery"]
        self.hybrid_toggle = self.fields["hybrid_toggle"]
        self.hybrid_data_toggle = self.fields["hybrid_data_toggle"]
        self.hybrid_idle = self.fields["hybrid_idle"]
        self.settings_save_timer = None
        self.patch_preview_source = None
        self.live_patch_status = tk.StringVar(value="Live capability is verified at launch")
        self.live_patch_control = None
        self.patch_rows = {}
        self.patch_run_selection = None
        self.patch_status = tk.StringVar(value="Refresh to inspect the selected game's PNACH.")
        self.disc = self.fields["disc"]
        self.card = self.fields["card"]
        self.mode = self.fields["mode"]
        self.pad = self.fields["pad"]
        self.accept_ir = self.fields["accept_ir"]
        self.window = self.fields["window"]
        self.embed_game_window = self.fields["embed_game_window"]
        self.snapshot = self.fields["snapshot"]
        self.speed = self.fields["speed"]
        self.speed_status = tk.StringVar()
        self.cache_miss_resume = self.fields["cache_miss_resume"]
        self.precompile_all = self.fields["precompile_all"]
        self.fast_overlays = self.fields["fast_overlays"]
        self.diagnostics = {
            label: tk.StringVar(value=settings["diagnostics"][label])
            for label in DIAGNOSTIC_SETTINGS
        }
        self.performance_description = tk.StringVar()
        self.tool = self.fields["tool"]
        self.executable = self.fields["executable"]
        self.status = tk.StringVar(value=warning)
        self.process = None
        self.stop_process = None
        self.close_requested = False
        self.force_close_timer = None
        self.force_close_press = False
        self.deinterlace_file = None
        self.aspect_file = None
        self.log = None
        self.embedded_running = False
        self.fullscreen_active = False
        self.fullscreen_transition = None
        self.fullscreen_pending = False
        self.compile_paused = False
        self.output_line_tail = ""
        self.fullscreen_key_down = False
        self.escape_key_down = False
        self.native_game_handle = lambda: self.fullscreen_window.child() if self.embedded_running else None
        self.read_fullscreen_key = fullscreen_key_reader(window, native_window=self.native_game_handle)
        self.read_escape_key = fullscreen_key_reader(window, 0x1B, self.native_game_handle)
        self.previous_mode = self.mode.get()
        self.numeric = {
            label: tk.StringVar(value=settings["numeric"][key])
            for label, (key, _, _) in NUMERIC_SETTINGS.items()
        }
        self.tabs = ttk.Notebook(self)
        self.tabs.grid(row=0, column=0, columnspan=3, sticky="nsew", pady=(0, 10))
        self.setup = ttk.Frame(self.tabs, padding=10)
        self.game_view = ttk.Frame(self.tabs, padding=6)
        self.performance = ttk.Frame(self.tabs, padding=10)
        self.limits = ttk.Frame(self.tabs, padding=10)
        self.runtime = ttk.Frame(self.tabs, padding=10)
        self.direct = ttk.Frame(self.tabs, padding=10)
        self.patches = ttk.Frame(self.tabs, padding=10)
        for tab, title in (
            (self.setup, "Game"), (self.game_view, "Game window"),
            (self.performance, "Performance"),
            (self.limits, "Limits and diagnostics"),
            (self.runtime, "Runtime"), (self.patches, "Patches"),
            (self.direct, "Direct command"),
        ):
            tab.columnconfigure(1, weight=1)
            self.tabs.add(tab, text=title)
        self.create_patch_preview()
        # Other form tabs use a second column, but the game viewport
        # occupies the full width of this tab.
        self.game_view.columnconfigure(1, weight=0)
        self.game_view.columnconfigure(0, weight=1)
        self.game_view.rowconfigure(0, weight=1)
        self.game_viewport = ttk.Frame(self.game_view, width=800, height=450)
        self.game_viewport.grid(row=0, column=0, sticky="nsew")
        # A real Win32 child HWND is parented to this black Tk viewport.
        # tk.Frame, rather than a canvas image, keeps controller input and
        # native WebGPU presentation in the game's own process.
        # Parent to the launcher itself. Use the same geometry manager
        # in both modes: never explicitly unmap the native child viewport.
        self.game_host = tk.Frame(
            self, background="black", width=800, height=450,
            highlightthickness=0, borderwidth=0,
        )
        self.game_host.place(in_=self.game_viewport, x=0, y=0, relwidth=1, relheight=1)
        self.game_host.tkraise()
        self.context_pressed = False
        self.context_armed = False
        self.context_open = False
        self.fullscreen_window = c_detached_fullscreen(self.game_host)
        self.read_context_input = game_context_input_reader(window, self.game_host, self.native_game_handle)
        self.create_game_context_menu()
        self.game_hint = ttk.Label(
            self.game_view,
            text="The native game will appear here after Launch. "
                 "Right-click for display settings. F11 toggles fullscreen.",
        )
        self.game_hint.grid(row=1, column=0, sticky="w", pady=(6, 0))
        self.game_speed = ttk.Label(self.game_view, textvariable=self.speed_status)
        self.game_speed.grid(row=2, column=0, sticky="w")

        self.path_row(self.setup, 0, "Extracted disc", self.disc, filedialog.askdirectory)
        self.path_row(self.setup, 1, "Memory card", self.card, filedialog.askopenfilename)
        self.choice_row(self.setup, 2, "Session mode", self.mode, SESSION_MODES)
        self.pad_picker = self.choice_row(self.setup, 3, "Controller profile", self.pad, PAD_PROFILES)
        self.window_picker = ttk.Checkbutton(self.setup, text="WebGPU window", variable=self.window)
        self.window_picker.grid(row=4, column=1, sticky="w")
        Tooltip(self.window_picker, OPTION_HELP["WebGPU window"])
        self.embed_picker = ttk.Checkbutton(
            self.setup, text="Show game in launcher tab", variable=self.embed_game_window
        )
        self.embed_picker.grid(row=5, column=1, sticky="w")
        Tooltip(self.embed_picker, OPTION_HELP["Show game in launcher tab"])
        self.snapshot_picker = ttk.Checkbutton(self.setup, text="WebGPU snapshot", variable=self.snapshot)
        self.snapshot_picker.grid(row=6, column=1, sticky="w")
        Tooltip(self.snapshot_picker, OPTION_HELP["WebGPU snapshot"])
        self.cache_miss_picker = ttk.Checkbutton(
            self.setup, text="Resume after cache miss", variable=self.cache_miss_resume
        )
        self.cache_miss_picker.grid(row=7, column=1, sticky="w")
        Tooltip(self.cache_miss_picker, OPTION_HELP["Resume after cache miss"])
        ttk.Label(
            self.setup, text="Preserves live state during compilation; not a disk savestate.",
            foreground="gray"
        ).grid(row=8, column=1, columnspan=2, sticky="w", pady=(0, 5))
        self.ir_picker = ttk.Checkbutton(self.setup, text="Accept changed IR hashes", variable=self.accept_ir)
        self.ir_picker.grid(row=9, column=1, sticky="w")
        Tooltip(self.ir_picker, OPTION_HELP["Accept changed IR hashes"])
        self.speed_picker = self.choice_row(self.setup, 10, "Speed", self.speed, SPEEDS)
        self.aspect_picker = self.choice_row(self.setup, 11, "Display aspect", self.fields["display_aspect"], DISPLAY_ASPECTS)
        self.deinterlace_picker = self.choice_row(self.setup, 12, "Deinterlacing", self.fields["deinterlace"], DEINTERLACE_MODES)
        ttk.Label(self.setup, textvariable=self.speed_status).grid(row=13, column=1, sticky="w")
        self.choice_row(self.setup, 14, "Resolution scale", self.fields["resolution_scale"],
                        RESOLUTION_SCALES)
        self.choice_row(self.setup, 15, "Texture upscaling", self.fields["texture_upscale"],
                        TEXTURE_UPSCALES)
        ttk.Label(
            self.performance,
            text="Native dispatch uses the indexed guest-PC lookup from PR #152.",
            wraplength=670,
        ).grid(row=0, column=0, columnspan=3, sticky="w", pady=(0, 10))
        self.precompile_picker = ttk.Checkbutton(
            self.performance, text="Precompile all functions on a cold cache",
            variable=self.precompile_all,
        )
        self.precompile_picker.grid(row=1, column=0, columnspan=3, sticky="w", pady=4)
        Tooltip(self.precompile_picker, OPTION_HELP["Precompile all functions on a cold cache"])
        self.overlay_picker = ttk.Checkbutton(
            self.performance, text="Fast live overlays (instead of full DLL relinks)",
            variable=self.fast_overlays,
        )
        self.overlay_picker.grid(row=2, column=0, columnspan=3, sticky="w", pady=4)
        Tooltip(self.overlay_picker, OPTION_HELP["Fast live overlays"])
        compile_caption = ttk.Label(self.performance, text="Compile jobs")
        compile_caption.grid(row=3, column=0, sticky="w", pady=(12, 0), padx=(0, 12))
        Tooltip(compile_caption, OPTION_HELP["Compile jobs"])
        self.compile_jobs_entry = ttk.Entry(
            self.performance, textvariable=self.numeric["Compile jobs"]
        )
        self.compile_jobs_entry.grid(row=3, column=1, sticky="ew", pady=(12, 0))
        Tooltip(
            self.compile_jobs_entry,
            "Leave blank to let the batch launcher use the CPU count. "
            "Enter a number to override it.",
        )
        ttk.Label(
            self.performance,
            text="Blank uses the batch launcher's automatic CPU count. "
                 "Direct command has independent translation options.",
            foreground="gray", wraplength=670,
        ).grid(row=4, column=0, columnspan=3, sticky="w", pady=(4, 14))
        ttk.Label(
            self.performance, textvariable=self.performance_description,
            wraplength=670,
        ).grid(row=5, column=0, columnspan=3, sticky="w")
        ttk.Label(
            self.performance,
            text="Optional guest memory / return-value probes (blank = off)",
        ).grid(row=6, column=0, columnspan=3, sticky="w", pady=(18, 8))
        for offset, (label, variable) in enumerate(self.diagnostics.items(), 7):
            caption = ttk.Label(self.performance, text=label)
            caption.grid(row=offset, column=0, sticky="w", padx=(0, 12), pady=3)
            entry = ttk.Entry(self.performance, textvariable=variable)
            entry.grid(row=offset, column=1, columnspan=2, sticky="ew", pady=3)
            Tooltip(caption, OPTION_HELP[label])
            Tooltip(entry, OPTION_HELP[label])

        self.cross_entries = []
        for row, (label, variable) in enumerate(self.numeric.items()):
            if label == "Compile jobs":
                continue
            caption = ttk.Label(self.limits, text=label)
            caption.grid(row=row, column=0, sticky="w", padx=(0, 12))
            Tooltip(caption, OPTION_HELP[label])
            entry = ttk.Entry(self.limits, textvariable=variable)
            entry.grid(row=row, column=1, sticky="ew", pady=2)
            Tooltip(entry, OPTION_HELP[label])
            if row < 2:
                self.cross_entries.append(entry)
        ttk.Label(self.limits, text="Blank fields use the batch launcher defaults.").grid(
            row=len(self.numeric), column=0, columnspan=2, sticky="w", pady=(6, 0)
        )
        ttk.Label(
            self.runtime, text="Runtime options for Game launches. Tick a parameter to enable it.",
        ).grid(row=0, column=0, columnspan=3, sticky="w", pady=(0, 8))
        visible_runtime = [(key, spec) for key, spec in RUNTIME_SETTINGS.items()
                           if not key.endswith("_enabled")]
        for row, (key, (_, default, label)) in enumerate(visible_runtime, 1):
            variable = self.fields[key]
            enabled = self.fields[f"{key}_enabled"] if key in RUNTIME_GATED_FIELDS else None
            if isinstance(default, bool):
                widget = ttk.Checkbutton(self.runtime, text=label, variable=variable)
                widget.grid(row=row, column=0, columnspan=3, sticky="w", pady=2)
                Tooltip(widget, OPTION_HELP[label])
            elif key in ("iop_aot", "iop_capture", "frame_dir", "dump_ram"):
                picker = filedialog.asksaveasfilename if key == "dump_ram" else filedialog.askdirectory
                self.path_row(self.runtime, row, label, variable, picker, enabled=enabled)
                if key == "iop_aot":
                    button = ttk.Button(
                        self.runtime, text="File…",
                        command=lambda: self.browse_aot_file(),
                    )
                    button.grid(row=row, column=3, padx=(4, 0))
            else:
                caption = (ttk.Checkbutton(self.runtime, text=label, variable=enabled)
                           if enabled is not None else ttk.Label(self.runtime, text=label))
                caption.grid(row=row, column=0, sticky="w", padx=(0, 12))
                entry = ttk.Entry(self.runtime, textvariable=variable)
                entry.grid(row=row, column=1, columnspan=2, sticky="ew", pady=2)
                Tooltip(caption, OPTION_HELP[label])
                Tooltip(entry, OPTION_HELP[label])
        ttk.Label(
            self.runtime, text="AOT: enable loading and capture together to build missing DLLs after the first replay. Next launch loads them. "
            "Matched runs suppress scripted input and output dumps. Cache recovery ignores runtime options.",
            wraplength=670,
        ).grid(row=len(visible_runtime) + 1, column=0, columnspan=4, sticky="w", pady=(8, 0))
        self.choice_row(self.direct, 0, "Tool", self.tool, COMMAND_TOOLS)
        self.path_row(self.direct, 1, "Native executable", self.executable, filedialog.askopenfilename)
        self.tool_forms = {}
        self.tool_values = {}
        self.tool_extra = {}
        tool_defaults = batch_tool_defaults(self.disc.get())
        for tool, groups in TOOL_OPTIONS.items():
            form = ttk.Notebook(self.direct)
            self.tool_forms[tool] = form
            saved = {**tool_defaults[tool], **settings["tool_options"].get(tool, {})}
            values = self.tool_values[tool] = {}
            for group, options in groups.items():
                page = ttk.Frame(form, padding=8)
                page.columnconfigure(1, weight=1)
                form.add(page, text=group)
                for row, option in enumerate(options):
                    self.option_row(page, row, option, saved, values)
                if group == "Trace":
                    general_trace = (
                        "The boot session enables tracing for its final replay."
                        if tool == "Boot session" else "Batch defaults enable --trace."
                    )
                    ttk.Label(
                        page, text=general_trace + " Blank fields disable targeted traces.",
                        wraplength=480,
                    ).grid(row=len(options), column=0, columnspan=3, sticky="w", pady=(8, 0))
            additional = ttk.Frame(form, padding=8)
            additional.columnconfigure(0, weight=1)
            form.add(additional, text="Extra arguments")
            ttk.Label(additional, text="One additional argument per line").grid(sticky="w")
            extra = tk.Text(additional, height=5, width=48, wrap="none")
            extra.grid(sticky="ew")
            extra.insert("1.0", saved.get("extra", ""))
            Tooltip(extra, OPTION_HELP["Arguments"])
            self.tool_extra[tool] = extra
        self.tool.trace_add("write", self.show_tool)
        self.show_tool()
        self.help_button = ttk.Button(self.direct, text="Show --help", command=lambda: self.launch(True))
        self.help_button.grid(row=3, column=1, sticky="w", pady=(6, 0))
        Tooltip(self.help_button, OPTION_HELP["Show --help"])
        defaults_button = ttk.Button(self.direct, text="Apply batch defaults", command=self.apply_batch_defaults)
        defaults_button.grid(row=3, column=2, sticky="e", pady=(6, 0))
        Tooltip(defaults_button, "Apply the full-replay defaults from scripts_r5900/run_ps2_game.bat to this tool.")
        self.mode.trace_add("write", self.change_mode)
        self.window.trace_add("write", self.update_fields)
        self.cache_miss_resume.trace_add("write", self.update_fields)
        self.precompile_all.trace_add("write", self.update_fields)
        self.fast_overlays.trace_add("write", self.update_fields)
        window.protocol("WM_DELETE_WINDOW", self.close)
        window.bind("<Escape>", self.cancel_fullscreen, add="+")
        self.pad.trace_add("write", self.update_fields)
        self.fields["deinterlace"].trace_add("write", self.change_deinterlace)
        self.fields["display_aspect"].trace_add("write", self.change_display_aspect)
        self.update_fields()
        self.action_bar = ttk.Frame(self)
        self.action_bar.grid(row=3, column=0, sticky="w", pady=(0, 10))
        self.play = ttk.Button(self.action_bar, text="Launch", command=self.toggle_launch)
        self.play.pack(side="left")
        Tooltip(self.play, OPTION_HELP["Launch"])
        self.play.bind("<ButtonPress-1>", self.begin_force_close_hold, add="+")
        self.play.bind("<ButtonRelease-1>", self.end_force_close_hold, add="+")
        for event in ("<Leave>", "<FocusOut>", "<Unmap>", "<Destroy>"):
            self.play.bind(event, self.cancel_force_close_hold, add="+")
        self.fullscreen_button = ttk.Button(
            self.action_bar, text="Fullscreen", command=self.toggle_fullscreen
        )
        Tooltip(self.fullscreen_button, OPTION_HELP["Fullscreen"])
        self.status_label = ttk.Label(self, textvariable=self.status)
        self.status_label.grid(row=3, column=1, columnspan=2, sticky="w")
        self.output = tk.Text(self, height=16, width=80, wrap="word", state="disabled")
        self.output.grid(row=4, column=0, columnspan=2, sticky="nsew")
        self.scrollbar = ttk.Scrollbar(self, command=self.output.yview)
        self.scrollbar.grid(row=4, column=2, sticky="ns")
        self.output.configure(yscrollcommand=self.scrollbar.set)
        self.tabs.bind("<<NotebookTabChanged>>", self.update_fullscreen_button)
        self.tabs.bind("<<NotebookTabChanged>>", self.refresh_saved_patch_tab, add="+")
        self.update_fullscreen_button()
        self.watch_settings()
        if os.name == "nt":
            self.after(25, self.poll_fullscreen_hotkey)
            self.after(15, self.poll_game_context_input)
        if os.name != "nt":
            self.play.state(["disabled"])
            self.help_button.state(["disabled"])
            if not warning:
                self.status.set("The native raylib window is available on Windows.")

    def create_patch_preview(self):
        page = self.patches
        page.rowconfigure(2, weight=1)
        ttk.Label(page, text="Tick the patch groups to prepare for the next launch. Eligible prepared groups can be switched independently during play.",
                  wraplength=720).grid(row=0, column=0, columnspan=3, sticky="w", pady=(0, 8))
        ttk.Label(page, text="PNACH directory").grid(row=1, column=0, sticky="w")
        ttk.Entry(page, textvariable=self.fields["patch_directory"]).grid(
            row=1, column=1, sticky="ew", padx=6)

        def browse():
            directory = filedialog.askdirectory(parent=self)
            if directory:
                self.fields["patch_directory"].set(directory)
                self.refresh_patch_preview()

        ttk.Button(page, text="Browse", command=browse).grid(row=1, column=2)
        list_frame = ttk.Frame(page)
        list_frame.grid(row=2, column=0, columnspan=3, sticky="nsew", pady=(8, 0))
        list_frame.rowconfigure(0, weight=1)
        list_frame.columnconfigure(0, weight=1)
        # Match the previous Treeview's field colours, not the notebook background.
        style = ttk.Style(page)
        background = (style.lookup("Treeview", "fieldbackground") or
                      style.lookup("Treeview", "background") or "white")
        foreground = style.lookup("Treeview", "foreground") or "black"
        style.configure("PatchList.TFrame", background=background)
        self.patch_row_backgrounds = (background, patch_stripe_colour(
            page.winfo_rgb(background), page.winfo_rgb(foreground)))
        for index, colour in enumerate(self.patch_row_backgrounds):
            prefix = f"PatchRow{index}"
            style.configure(f"{prefix}.TLabel", background=colour, foreground=foreground)
            style.configure(f"{prefix}.TCheckbutton", background=colour, foreground=foreground)
            style.map(f"{prefix}.TCheckbutton",
                      background=[("active", colour), ("!active", colour)])
        style.configure("PatchHeading.TLabel", font="TkHeadingFont")
        self.patch_canvas = tk.Canvas(list_frame, height=200, background=background,
                                      borderwidth=1, relief="sunken", highlightthickness=0,
                                      xscrollincrement=16, yscrollincrement=16)
        self.patch_canvas.grid(row=0, column=0, sticky="nsew")
        scroll = ttk.Scrollbar(list_frame, orient="vertical", command=self.patch_canvas.yview)
        scroll.grid(row=0, column=1, sticky="ns")
        horizontal = ttk.Scrollbar(list_frame, orient="horizontal", command=self.patch_canvas.xview)
        horizontal.grid(row=1, column=0, sticky="ew")
        self.patch_canvas.configure(yscrollcommand=scroll.set, xscrollcommand=horizontal.set)
        self.patch_list = ttk.Frame(self.patch_canvas, style="PatchList.TFrame")
        for widget in (self.patch_canvas, self.patch_list):
            bind_patch_wheel(widget, self.patch_canvas)
        for column, width in enumerate(PATCH_COLUMN_MINS):
            self.patch_list.columnconfigure(column, minsize=width,
                                            weight=int(column == PATCH_DESCRIPTION_COLUMN))
        window_id = self.patch_canvas.create_window((0, 0), window=self.patch_list, anchor="nw")

        def resize_patch_list(_event=None):
            resize_patch_canvas(self.patch_canvas, self.patch_list, window_id)

        self.resize_patch_list = resize_patch_list
        self.patch_list.bind("<Configure>", resize_patch_list)
        self.patch_canvas.bind("<Configure>", resize_patch_list)
        ttk.Button(page, text="Refresh", command=self.refresh_patch_preview).grid(
            row=4, column=0, sticky="w", pady=6)
        ttk.Button(page, text="Save selection", command=self.save_patch_preview).grid(
            row=4, column=1, sticky="w", pady=6)
        ttk.Label(page, textvariable=self.patch_status, wraplength=720).grid(
            row=5, column=0, columnspan=3, sticky="w")
        ttk.Label(page, text="Patch launch mode").grid(row=6, column=0, sticky="w", pady=(6, 0))
        ttk.Combobox(page, textvariable=self.patch_launch_mode,
                     values=tuple(PATCH_LAUNCH_MODES),
                     state="readonly").grid(row=6, column=1, sticky="ew", pady=(6, 0))
        ttk.Label(page, text="Authenticated: existing runner (Direct command executable). "
                  "Optimized: accepted retained experiment binaries. Hybrid JIT: sparse cached IR and ORC objects. "
                  "Sparse AOT: cached native libraries, executable-only without injected code. "
                  "Unpatched (ORC JIT): Full replay with existing cache. Patched modes use live input, "
                  "unlimited speed, disabled audio and discard memory card writes.",
                  wraplength=720).grid(row=7, column=0, columnspan=3, sticky="w", pady=(4, 0))
        ttk.Checkbutton(page, text="Prepare missing executable selections (Authenticated mode only)",
                        variable=self.patch_prepare_missing).grid(
            row=8, column=0, columnspan=3, sticky="w", pady=(4, 0))
        ttk.Label(page, text="Native ORC bridge").grid(row=9, column=0, sticky="w")
        ttk.Entry(page, textvariable=self.hybrid_bridge).grid(row=9, column=1, sticky="ew")

        def browse_bridge():
            selected = filedialog.askopenfilename(parent=self)
            if selected:
                self.hybrid_bridge.set(selected)

        ttk.Button(page, text="Browse", command=browse_bridge).grid(row=9, column=2)
        for row, label, value in (
            (10, "Ordinary discovery budget (JIT only)", self.hybrid_discovery),
         ):
            ttk.Label(page, text=label).grid(row=row, column=0, sticky="w")
            ttk.Entry(page, textvariable=value).grid(row=row, column=1, sticky="ew")
        ttk.Checkbutton(page, text="Accelerate unaffected AOT polling loops (hybrid modes)",
                        variable=self.hybrid_idle).grid(row=11, column=0, columnspan=3, sticky="w")
        ttk.Label(page, text="Hybrid modes automatically certify individual live-safe groups when "
                  "ordinary discovery is disabled. Injected code, shared owners and unprepared "
                  "groups require a restart. RAM toggles pause future writes; they do not roll back RAM.",
                  wraplength=720).grid(row=12, column=0, columnspan=3, sticky="w")
        ttk.Label(page, textvariable=self.live_patch_status, wraplength=720).grid(
            row=13, column=0, columnspan=3, sticky="w")

    def sync_patch_rows(self):
        running = self.process is not None
        control = self.live_patch_control
        prepared = set(self.patch_run_selection or ())
        for name, (variable, checkbox, status, supported) in self.patch_rows.items():
            if not running:
                checkbox.state(["!disabled"] if supported else ["disabled"])
                status.set("Check to prepare" if supported else "Unsupported")
            elif control is not None and control.active is not None and name in control.groups:
                row = control.groups[name]
                bit = row["bit"]
                variable.set(not bit or bool(control.active & bit))
                checkbox.state(["!disabled"] if bit and not control.pending and
                               not self.close_requested else ["disabled"])
                status.set(row["reason"] if bit else "Restart required: " + row["reason"])
            else:
                checkbox.state(["disabled"])
                if self.patch_run_selection is not None:
                    variable.set(name in prepared)
                status.set("Authenticating…" if name in prepared and control is not None else
                           "Restart required")

    def request_patch_group(self, name):
        if self.process is None:
            if self.patch_rows[name][0].get():
                for other in incompatible_video_groups(name):
                    if other in self.patch_rows:
                        self.patch_rows[other][0].set(False)
            self.update_patch_preview()
            if self.patch_catalogue is not None:
                # Keep even an invalid draft visible; launch still checks
                # conflicts and exact ELF/PNACH identity before execution.
                self.patch_selections[self.patch_catalogue.key] = [
                    group for group, (variable, _, _, supported) in self.patch_rows.items()
                    if supported and variable.get()]
                self.queue_settings_save()
            return
        control = self.live_patch_control
        if control is None or self.close_requested:
            self.sync_patch_rows()
            return
        try:
            control.request(name, self.patch_rows[name][0].get())
            self.live_patch_status.set("Waiting for VBlank acknowledgement")
        except (OSError, ValueError) as error:
            self.live_patch_status.set(str(error))
        self.sync_patch_rows()

    def poll_live_patch(self):
        control = self.live_patch_control
        if control is None or self.close_requested:
            return
        try:
            if control.poll():
                self.sync_patch_rows()
                self.live_patch_status.set("Live group state acknowledged" if control.allowed else
                                           "All prepared groups require restart")
        except (OSError, ValueError, KeyError, TypeError) as error:
            for _, checkbox, _, _ in self.patch_rows.values():
                checkbox.state(["disabled"])
            self.live_patch_status.set(str(error))

    def clear_live_patch(self):
        control = getattr(self, "live_patch_control", None)
        if control is not None:
            shutil.rmtree(control.folder, ignore_errors=True)
            self.live_patch_control = None
        if self.patch_run_selection is not None:
            for name, (variable, _, _, _) in self.patch_rows.items():
                variable.set(name in self.patch_run_selection)
        self.patch_run_selection = None
        self.sync_patch_rows()
        self.live_patch_status.set("Live capability is verified at launch")

    def inspect_current_patches(self):
        directory = self.fields["patch_directory"].get().strip()
        if not directory:
            raise ValueError("Choose a PNACH directory.")
        elf = resolve_boot_elf(Path(self.disc.get()).expanduser().resolve())
        return inspect_catalogue(elf, Path(directory).expanduser().resolve())

    def refresh_saved_patch_tab(self, _event=None):
        source = (self.disc.get(), self.fields["patch_directory"].get())
        if (self.process is None and self.tabs.select() == str(self.patches) and
                source != self.patch_preview_source):
            self.refresh_patch_preview()

    def refresh_patch_preview(self):
        if self.process is not None:
            self.patch_status.set("Close the current game before changing its prepared selection.")
            return
        self.patch_preview_source = (self.disc.get(), self.fields["patch_directory"].get())
        self.patch_catalogue = None
        for child in self.patch_list.winfo_children():
            child.destroy()
        self.patch_rows.clear()
        for column, heading in enumerate(("Group", "Candidate type", "Writes", "Author",
                                          "Aspect", "Description", "Status")):
            label = ttk.Label(self.patch_list, text=heading, style="PatchHeading.TLabel",
                              padding=(4, 3))
            label.grid(row=0, column=column, sticky="nsew")
            bind_patch_wheel(label, self.patch_canvas)
        try:
            catalogue = self.inspect_current_patches()
            if catalogue is None:
                self.patch_status.set("No CRC-matched PNACH found. Patched launch unavailable.")
                return
            self.patch_catalogue = catalogue
            saved = self.patch_selections.get(catalogue.key, [])
            for index, row in enumerate(catalogue.groups):
                name, meta = row["name"], row["metadata"]
                supported = row["kind"] in ("executable", "ram", "mixed")
                variable = tk.BooleanVar(value=supported and name in saved)
                status = tk.StringVar()
                stripe = index % 2
                prefix = f"PatchRow{stripe}"
                # Fill the whole row, including the gaps and unused space in
                # wrapped cells, without changing the shared column geometry.
                backing = tk.Frame(self.patch_list, background=self.patch_row_backgrounds[stripe],
                                   borderwidth=0, highlightthickness=0)
                backing.grid(row=index + 1, column=0, columnspan=7, sticky="nsew")
                bind_patch_wheel(backing, self.patch_canvas)
                checkbox = ttk.Checkbutton(self.patch_list, text=name, variable=variable,
                                           style=f"{prefix}.TCheckbutton",
                                           command=lambda name=name: self.request_patch_group(name))
                checkbox.grid(row=index + 1, column=0, sticky="nw",
                              padx=PATCH_CELL_PAD_X, pady=PATCH_CELL_PAD_Y)
                bind_patch_wheel(checkbox, self.patch_canvas)
                for column, (value, wrap) in enumerate((
                        (row["kind"], 100), (str(row["write_count"]), 40),
                        (meta.get("author", ""), 57), (meta.get("gsaspectratio", ""), 47),
                        (meta.get("description", ""),
                         PATCH_COLUMN_MINS[PATCH_DESCRIPTION_COLUMN] - 2 * PATCH_CELL_PAD_X)), start=1):
                    label = ttk.Label(self.patch_list, text=value, wraplength=wrap,
                                      style=f"{prefix}.TLabel", justify="left")
                    label.grid(row=index + 1, column=column, sticky="nw",
                               padx=PATCH_CELL_PAD_X, pady=PATCH_CELL_PAD_Y)
                    bind_patch_wheel(label, self.patch_canvas)
                label = ttk.Label(self.patch_list, textvariable=status, wraplength=240,
                                  style=f"{prefix}.TLabel", justify="left")
                label.grid(row=index + 1, column=6, sticky="nw",
                           padx=PATCH_CELL_PAD_X, pady=PATCH_CELL_PAD_Y)
                bind_patch_wheel(label, self.patch_canvas)
                Tooltip(checkbox, f"{row['kind']}; {row['write_count']} writes. " +
                        meta.get("description", ""))
                self.patch_rows[name] = (variable, checkbox, status, supported)
            self.patch_list.after_idle(self.resize_patch_list)
            self.sync_patch_rows()
            self.update_patch_preview()
        except (OSError, ValueError) as error:
            self.patch_status.set(f"Patch inspection refused: {error}")

    def selected_patch_preview(self):
        if self.patch_catalogue is None:
            raise ValueError("Refresh the patch catalogue first.")
        names = [name for name, (variable, _, _, _) in self.patch_rows.items()
                 if variable.get()]
        return preview_selection(self.patch_catalogue, names)

    def update_patch_preview(self, _event=None):
        if self.patch_catalogue is None:
            return
        try:
            selected = self.selected_patch_preview()
            aspect = selected["aspect"] or "unchanged"
            self.patch_status.set(
                f"{self.patch_catalogue.game}: {len(selected['groups'])} selected; "
                f"aspect preview: {aspect}. Ownership and artifacts are authenticated at patched launch.")
        except ValueError as error:
            self.patch_status.set(f"Selection refused: {error}")

    def save_patch_preview(self):
        if self.process is not None:
            self.patch_status.set("Close the game before saving the next-launch selection.")
            return
        try:
            selected = self.selected_patch_preview()
            current = self.inspect_current_patches()
            if current is None or current.key != self.patch_catalogue.key:
                raise ValueError("ELF or PNACH changed; refresh the catalogue.")
            self.patch_selections[current.key] = selected["groups"]
            self.persist_settings()
            self.patch_status.set("Settings and selection saved for these exact ELF/PNACH bytes.")
        except (OSError, ValueError) as error:
            self.patch_status.set(f"Could not save patch preview: {error}")

    def create_game_context_menu(self):
        # Bind the radio entries to the exact variables used by the Game tab.
        # Their existing traces publish changes to the running renderer.
        self.game_context_menu = tk.Menu(self, tearoff=False)
        for label, key, options in (
            ("Display aspect", "display_aspect", DISPLAY_ASPECTS),
            ("Deinterlacing", "deinterlace", DEINTERLACE_MODES),
        ):
            submenu = tk.Menu(self.game_context_menu, tearoff=False)
            for option in options:
                submenu.add_radiobutton(
                    label=option, value=option, variable=self.fields[key]
                )
            self.game_context_menu.add_cascade(label=label, menu=submenu)
        self.game_context_menu.add_separator()
        self.game_context_menu.add_command(
            label="Fullscreen", accelerator="F11", command=self.toggle_fullscreen
        )
        self.game_context_menu.add_separator()
        self.game_context_menu.add_command(label="Close game", command=self.close_session)

    def poll_game_context_input(self):
        # Tk cannot receive mouse events sent to the separate native process.
        # Open on release only if both ends of the click are in the viewport.
        down, position = self.read_context_input()
        available = self.embedded_running and (self.fullscreen_active or
            self.fullscreen_transition is not None or self.tabs.select() == str(self.game_view))
        show = False
        if not available or self.context_open:
            self.context_armed = False
        elif down and not self.context_pressed:
            self.context_armed = position is not None
        elif not down and self.context_pressed:
            show = self.context_armed and position is not None
            self.context_armed = False
        self.context_pressed = down
        if show:
            self.show_game_context_menu(*position)
        self.after(15, self.poll_game_context_input)

    def show_game_context_menu(self, x, y):
        if (self.context_open or not self.embedded_running or
                (not self.fullscreen_active and self.fullscreen_transition is None and
                 self.tabs.select() != str(self.game_view))):
            return
        self.game_context_menu.entryconfigure(
            3, label="Exit fullscreen" if self.fullscreen_active else "Fullscreen"
        )
        self.game_context_menu.entryconfigure(
            5, label="Force close… (hold in launcher)" if self.close_requested else "Close game",
            state="disabled" if self.stop_process is not None else "normal",
        )
        self.context_open = True
        try:
            self.game_context_menu.tk_popup(x, y)
        finally:
            self.game_context_menu.grab_release()
            self.context_open = False

    def update_fullscreen_button(self, *_):
        visible = self.tabs.select() == str(self.game_view)
        if visible:
            if not self.fullscreen_button.winfo_manager():
                self.fullscreen_button.pack(side="left", padx=(8, 0))
            self.fullscreen_button.state(
                ["!disabled"] if self.embedded_running else ["disabled"]
            )
        else:
            self.fullscreen_button.pack_forget()

    def poll_fullscreen_hotkey(self):
        # The game is a child HWND in another process, so Tk's ordinary key
        # bindings cannot see keyboard events while raylib owns focus.
        self.poll_fullscreen_transition()
        pressed = self.read_fullscreen_key()
        if pressed and not self.fullscreen_key_down:
            self.toggle_fullscreen()
        self.fullscreen_key_down = pressed
        escape = self.read_escape_key() if (self.fullscreen_active or
            self.fullscreen_pending or self.fullscreen_transition is not None) else False
        if escape and not self.escape_key_down:
            self.cancel_fullscreen()
        self.escape_key_down = escape
        self.after(25, self.poll_fullscreen_hotkey)

    def cancel_fullscreen(self, _event=None):
        if self.fullscreen_pending or self.fullscreen_active or self.fullscreen_transition is True:
            self.fullscreen_pending = False
            self.set_fullscreen(False)
            return "break"
        return None

    def toggle_fullscreen(self):
        if self.fullscreen_active or self.fullscreen_pending or self.fullscreen_transition is True:
            self.cancel_fullscreen()
        elif self.fullscreen_transition is False:
            return
        elif self.embedded_running and self.tabs.select() == str(self.game_view):
            if self.compile_paused:
                self.fullscreen_pending = True
                self.status.set("Fullscreen queued until guest execution resumes; F11/Escape cancels")
            else:
                self.set_fullscreen(True)

    def poll_fullscreen_transition(self):
        if self.fullscreen_transition is None:
            return
        result = self.fullscreen_window.poll()
        if result is None:
            return
        enabled, success = result
        self.fullscreen_transition = None
        if success:
            self.fullscreen_active = enabled
        else:
            self.status.set("Native fullscreen transition failed; see runner log")
        self.update_fullscreen_button()

    def set_fullscreen(self, enabled):
        if (self.fullscreen_transition == enabled or
                (self.fullscreen_transition is None and self.fullscreen_active == enabled)):
            return
        if not self.embedded_running:
            return
        try:
            self.fullscreen_window.request(enabled)
        except OSError as error:
            self.status.set(f"Fullscreen transition failed: {error}")
            return
        self.fullscreen_transition = enabled

    def show_tool(self, *_):
        for tool, form in self.tool_forms.items():
            if tool == self.tool.get():
                form.grid(row=2, column=0, columnspan=3, sticky="ew")
            else:
                form.grid_remove()

    def apply_batch_defaults(self):
        tool = self.tool.get()
        for key, default in batch_tool_defaults(self.disc.get())[tool].items():
            self.tool_values[tool][key].set(default)

    def option_row(self, parent, row, option, saved, values):
        label = option.name + (" *" if option.required else "")
        if option.kind == "flag":
            value = tk.BooleanVar(value=saved.get(option.name, False))
            widget = ttk.Checkbutton(parent, text=label, variable=value)
            widget.grid(row=row, column=0, columnspan=2, sticky="w")
        else:
            caption = ttk.Label(parent, text=label)
            caption.grid(row=row, column=0, sticky="nw", padx=(0, 12), pady=2)
            Tooltip(caption, option.help)
            initial = saved.get(option.name, option.default)
            if option.kind == "repeat":
                widget = tk.Text(parent, height=3, width=40, wrap="none")
                widget.insert("1.0", initial)
                value = widget
            else:
                value = tk.StringVar(value=initial)
                if option.choices:
                    widget = ttk.Combobox(parent, values=("", *option.choices),
                                          textvariable=value, state="readonly")
                else:
                    widget = ttk.Entry(parent, textvariable=value)
            widget.grid(row=row, column=1, sticky="ew", pady=2)
            pickers = {
                "positional": filedialog.askopenfilename,
                "file": filedialog.askopenfilename,
                "directory": filedialog.askdirectory,
                "required-directory": filedialog.askdirectory,
                "output": filedialog.asksaveasfilename,
                "required-output": filedialog.asksaveasfilename,
            }
            if option.kind in pickers:
                def browse():
                    selected = pickers[option.kind](parent=self)
                    if selected:
                        value.set(selected)

                button = ttk.Button(parent, text="Browse", command=browse)
                button.grid(row=row, column=2, padx=(8, 0))
                Tooltip(button, option.help)
        Tooltip(widget, option.help)
        values[option.name] = value

    def direct_values(self, tool):
        return {
            key: value.get("1.0", "end-1c") if isinstance(value, tk.Text) else value.get()
            for key, value in self.tool_values[tool].items()
        }

    def change_mode(self, *_):
        mode = self.mode.get()
        previous_dispatches, previous_timeout = replay_limits(self.previous_mode)
        current_dispatches, current_timeout = replay_limits(mode)
        for label, previous, current in (
            ("Expansion dispatch limit", previous_dispatches, current_dispatches),
            ("Replay dispatch limit", previous_dispatches, current_dispatches),
            ("Timeout (seconds)", previous_timeout, current_timeout),
        ):
            if self.numeric[label].get() == previous:
                self.numeric[label].set(current)
        self.previous_mode = mode
        self.update_fields()

    def change_deinterlace(self, *_):
        if self.deinterlace_file is not None:
            try:
                write_deinterlace_mode(self.deinterlace_file, self.fields["deinterlace"].get())
            except OSError as error:
                self.status.set(f"Could not update deinterlacing: {error}")

    def clear_deinterlace_file(self):
        if self.deinterlace_file is not None:
            try:
                self.deinterlace_file.unlink(missing_ok=True)
            except OSError:
                pass
            self.deinterlace_file = None

    def change_display_aspect(self, *_):
        if self.aspect_file is not None:
            try:
                write_display_aspect(self.aspect_file, self.fields["display_aspect"].get())
            except OSError as error:
                self.status.set(f"Could not update display aspect: {error}")

    def clear_aspect_file(self):
        if self.aspect_file is not None:
            try:
                self.aspect_file.unlink(missing_ok=True)
            except OSError:
                pass
            self.aspect_file = None

    def watch_settings(self):
        for variable in (*self.fields.values(), *self.numeric.values(),
                         *self.diagnostics.values()):
            variable.trace_add("write", self.queue_settings_save)
        for tool, values in self.tool_values.items():
            for value in (*values.values(), self.tool_extra[tool]):
                if isinstance(value, tk.Text):
                    value.edit_modified(False)
                    value.bind("<<Modified>>", self.text_settings_modified, add="+")
                else:
                    value.trace_add("write", self.queue_settings_save)

    def text_settings_modified(self, event):
        if event.widget.edit_modified():
            event.widget.edit_modified(False)
            self.queue_settings_save()

    def queue_settings_save(self, *_):
        if self.settings_save_timer is not None:
            self.after_cancel(self.settings_save_timer)
        self.settings_save_timer = self.after(350, self.autosave_settings)

    def autosave_settings(self):
        self.settings_save_timer = None
        try:
            self.persist_settings()
        except OSError as error:
            self.status.set(f"Could not save settings: {error}")

    def persist_settings(self):
        if self.settings_save_timer is not None:
            self.after_cancel(self.settings_save_timer)
            self.settings_save_timer = None
        settings = {key: variable.get() for key, variable in self.fields.items()}
        settings["patch_preview_selections"] = self.patch_selections
        settings["numeric"] = {
            key: self.numeric[label].get() for label, (key, _, _) in NUMERIC_SETTINGS.items()
        }
        settings["diagnostics"] = {
            label: var.get() for label, var in self.diagnostics.items()
        }
        settings["tool_options"] = {
            tool: dict(self.direct_values(tool), extra=extra.get("1.0", "end-1c"))
            for tool, extra in self.tool_extra.items()
        }
        save_settings(SETTINGS_PATH, settings)

    def close(self):
        if self.process is not None and self.embedded_running:
            if not messagebox.askokcancel(
                "Close embedded game?",
                "Closing the launcher also closes the embedded game window. "
                "Unsaved game state may be lost. Close anyway?",
                parent=self,
            ):
                return
        try:
            self.persist_settings()
        except OSError as error:
            messagebox.showerror("Could not save settings", str(error), parent=self)
        self.cancel_force_close_hold()
        if self.fullscreen_active or self.fullscreen_transition is not None:
            # Destroying the launcher no longer destroys a detached HWND.
            self.interrupt_shutdown()
        self.clear_deinterlace_file()
        self.clear_aspect_file()
        self.winfo_toplevel().destroy()

    def interrupt_shutdown(self):
        try:
            self.persist_settings()
        except OSError as error:
            print(f"Launcher: could not save settings: {error}", file=sys.stderr)
        try:
            if self.process is not None and self.process.poll() is None:
                killer = self.stop_process or stop_process_tree(self.process)
                if killer is not None and killer.wait(timeout=5) != 0:
                    print("Launcher: could not stop the process tree", file=sys.stderr)
        except (OSError, subprocess.TimeoutExpired) as error:
            print(f"Launcher: process tree shutdown failed: {error}", file=sys.stderr)
        finally:
            if self.log is not None:
                self.log.close()
                self.log = None
            self.clear_deinterlace_file()
            self.clear_aspect_file()

    def update_fields(self, *_):
        mode = self.mode.get()
        special = mode in ("Matched neutral/Cross", "Recover translation cache")
        self.pad_picker.configure(state="disabled" if special else "readonly")
        graphics_state = ["!disabled"] if mode in ("Automatic", "Full replay") else ["disabled"]
        self.window_picker.state(graphics_state)
        self.embed_picker.state(
            ["!disabled"] if os.name == "nt" and self.window.get() and
            mode in ("Automatic", "Full replay") else ["disabled"]
        )
        self.snapshot_picker.state(graphics_state)
        self.speed_picker.configure(state="readonly" if self.window.get() and
                                    mode in ("Automatic", "Full replay") else "disabled")
        self.aspect_picker.configure(state="readonly" if self.aspect_file is not None or (
            self.window.get() and mode in ("Automatic", "Full replay")) else "disabled")
        self.deinterlace_picker.configure(state="readonly" if self.deinterlace_file is not None or (
            self.window.get() and mode in ("Automatic", "Full replay")) else "disabled")
        self.ir_picker.state(["!disabled"] if mode == "Recover translation cache" else ["disabled"])
        self.cache_miss_picker.state(
            ["disabled"] if special else ["!disabled"]
        )
        self.precompile_picker.state(["disabled"] if special else ["!disabled"])
        overlays_available = not special and self.cache_miss_resume.get()
        self.overlay_picker.state(
            ["!disabled"] if overlays_available else ["disabled"]
        )
        if special:
            self.performance_description.set(
                "This session uses existing cached code; cold precompilation "
                "and live overlay settings do not apply."
            )
        elif not self.cache_miss_resume.get():
            self.performance_description.set(
                "Cache misses restart the replay (legacy mode); "
                "the overlay setting is not used."
            )
        else:
            self.performance_description.set(
                "Live cache misses: " +
                ("fast overlay DLLs" if self.fast_overlays.get()
                 else "whole-library relinks") +
                ". Cold cache: " +
                ("precompile all discovered functions." if self.precompile_all.get()
                 else "translate entry first.")
            )
        cross_state = ["!disabled"] if not special and self.pad.get() == "Custom" else ["disabled"]
        for entry in self.cross_entries:
            entry.state(cross_state)

    def choice_row(self, parent, row, label, variable, choices):
        caption = ttk.Label(parent, text=label)
        caption.grid(row=row, column=0, sticky="w", padx=(0, 12))
        Tooltip(caption, OPTION_HELP[label])
        picker = ttk.Combobox(parent, textvariable=variable, values=list(choices), state="readonly")
        picker.grid(row=row, column=1, columnspan=2, sticky="ew", pady=4)
        Tooltip(picker, OPTION_HELP[label])
        return picker

    def path_row(self, parent, row, label, variable, picker, enabled=None):
        def browse():
            selected = picker(parent=self)
            if selected:
                variable.set(selected)

        caption = (ttk.Checkbutton(parent, text=label, variable=enabled)
                   if enabled is not None else ttk.Label(parent, text=label))
        caption.grid(row=row, column=0, sticky="w", padx=(0, 12))
        Tooltip(caption, OPTION_HELP[label])
        entry = ttk.Entry(parent, textvariable=variable)
        entry.grid(row=row, column=1, sticky="ew", pady=4)
        button = ttk.Button(parent, text="Browse", command=browse)
        button.grid(row=row, column=2, padx=(10, 0))
        Tooltip(entry, OPTION_HELP[label])
        Tooltip(button, OPTION_HELP[label])

    def browse_aot_file(self):
        selected = filedialog.askopenfilename(parent=self, filetypes=[("Native library", "*.dll *.so"), ("All files", "*")])
        if selected:
            self.fields["iop_aot"].set(selected)

    def game_command(self, env):
        disc = Path(self.disc.get()).expanduser().resolve()
        if not (disc / "SYSTEM.CNF").is_file():
            raise ValueError("Choose the extracted disc folder containing SYSTEM.CNF.")
        game = game_directory(resolve_boot_elf(disc))
        runtime = {key: self.fields[key].get() for key in RUNTIME_SETTINGS}
        canonical_paths = {
            "iop_aot": game / "iop" / "aot" / "modules",
            "iop_capture": game / "iop" / "capture",
            "frame_dir": game_runtime_dir(game / "ee") / "frames",
            "dump_ram": game_runtime_dir(game / "ee") / "ee-ram.bin",
        }
        for key, path in canonical_paths.items():
            if runtime[key] == RUNTIME_SETTINGS[key][1]:
                runtime[key] = str(path)
        args, overrides = launcher_options(
            self.mode.get(), self.pad.get(), self.accept_ir.get(), self.window.get(),
            self.snapshot.get(), {label: value.get() for label, value in self.numeric.items()},
            resume_on_cache_miss=self.cache_miss_resume.get(),
            precompile_all=self.precompile_all.get(),
            fast_overlays=self.fast_overlays.get(),
            diagnostics={label: var.get() for label, var in self.diagnostics.items()},
            runtime=runtime,
        )
        env.pop("MAX_DISPATCHES", None)
        for key, _, _ in NUMERIC_SETTINGS.values():
            env.pop(key, None)
        for key, _ in DIAGNOSTIC_SETTINGS.values():
            env.pop(key, None)
        for key, _, _ in RUNTIME_SETTINGS.values():
            if key is not None:
                env.pop(key, None)
        env.pop("PS2_IOP_AOT_BUILD_OUT", None)
        prepare_runtime_outputs(overrides)
        env.update(overrides, PS2_DISC_ROOT=str(disc),
                   PS2_SPEED_PERCENT=str(SPEEDS[self.speed.get()]),
                   PS2_SCALE=RESOLUTION_SCALES[self.fields["resolution_scale"].get()],
                   PS2_TEXTURE_UPSCALE=TEXTURE_UPSCALES[self.fields["texture_upscale"].get()],
                   EE_WEBGPU_ASPECT=DISPLAY_ASPECTS[self.fields["display_aspect"].get()],
                   EE_WEBGPU_DEINTERLACE=DEINTERLACE_MODES[self.fields["deinterlace"].get()])
        return ["cmd.exe", "/d", "/c", r"scripts_r5900\run_ps2_game.bat", *args]

    def patched_game_command(self):
        if self.mode.get() not in ("Automatic", "Full replay") or not self.window.get():
            raise ValueError("Patched launch requires Full replay or Automatic and the game window.")
        if self.patch_catalogue is None:
            self.refresh_patch_preview()
        selected = self.selected_patch_preview()
        current = self.inspect_current_patches()
        if current is None or current.key != self.patch_catalogue.key:
            raise ValueError("ELF or PNACH changed; refresh the patch catalogue.")
        if not selected["groups"]:
            raise ValueError("Select patch groups or choose Unpatched launch mode.")
        mixed = any(row["kind"] == "mixed" and row["name"] in selected["groups"]
                    for row in getattr(current, "groups", ()))
        if mixed and self.patch_launch_mode.get() != "Hybrid JIT":
            raise ValueError("Mixed executable/RAM selections require Hybrid JIT and a fresh boot.")
        aspect = selected.get("aspect")
        if aspect is not None:
            self.fields["display_aspect"].set(next(name for name, value in DISPLAY_ASPECTS.items()
                                                   if value == aspect))
        self.patch_selections[current.key] = selected["groups"]
        disc = Path(self.disc.get()).expanduser().resolve()
        directory = Path(self.fields["patch_directory"].get()).expanduser().resolve()
        command = [sys.executable, str(ROOT / "tools_r5900" / "launch_ps2_gui_patch.py"),
                   "--disc-folder", str(disc), "--patch-dir", str(directory),
                   "--catalogue-key", current.key, "--mode",
                   PATCH_LAUNCH_MODES[self.patch_launch_mode.get()],
                   "--runner", str(Path(self.executable.get()).expanduser().resolve())]
        if self.patch_launch_mode.get() in HYBRID_PATCH_MODES:
            budget = self.hybrid_discovery.get().strip()
            if not budget.isascii() or not budget.isdecimal() or not 0 <= int(budget) <= 128:
                raise ValueError("Ordinary discovery budget must be 0–128.")
            command += ["--discover-misses", str(int(budget))]
            if self.patch_launch_mode.get() == "Hybrid JIT":
                command += ["--bridge", str(Path(self.hybrid_bridge.get()).expanduser().resolve())]
            for field in parse_hybrid_fields(self.hybrid_toggle.get()):
                command += ["--toggle-field", str(field)]
            for field in parse_hybrid_fields(self.hybrid_data_toggle.get()):
                command += ["--data-toggle-field", str(field)]
            if self.hybrid_idle.get():
                command.append("--idle-skip")
        if self.patch_launch_mode.get() == "Authenticated" and self.patch_prepare_missing.get():
            command.append("--prepare-missing")
        for group in selected["groups"]:
            command.append("--group=" + group)
        if self.card.get().strip():
            command += ["--memcard", str(Path(self.card.get()).expanduser().resolve())]
        return command

    def toggle_launch(self):
        if self.process is None:
            self.launch()
        else:
            self.close_session()

    def close_session(self):
        self.fullscreen_pending = False
        if self.process is None or self.process.poll() is not None or self.stop_process is not None:
            return
        if self.close_requested:
            # Menu and keyboard activation must not bypass the hold.
            if self.fullscreen_active:
                self.set_fullscreen(False)
            self.play.focus_set()
            self.status.set("Hold Force close for 2 seconds to stop the process tree")
            return
        # A running embedded game can exit normally, allowing boot logs,
        # snapshots and the optional post-capture IOP build to finish.
        if self.embedded_running:
            try:
                if self.fullscreen_active or self.fullscreen_transition is not None:
                    native = self.native_game_handle()
                    requested = request_embedded_close(self.game_host.winfo_id(), native)
                else:
                    requested = request_embedded_close(self.game_host.winfo_id())
                if requested:
                    self.close_requested = True
                    self.play.configure(text="Hold to force close")
                    self.status.set("Closing game; finalizing session and diagnostics. Hold for 2 seconds only if stuck.")
                    return
            except OSError:
                pass
        # No graceful HWND close is available (e.g. compilation/headless).
        # Require the same deliberate hold before terminating the tree.
        self.close_requested = True
        self.play.configure(text="Hold to force close")
        if self.fullscreen_active:
            self.set_fullscreen(False)
        self.status.set("Hold Force close for 2 seconds to stop the process tree")

    def begin_force_close_hold(self, _event=None):
        if not self.close_requested or self.process is None or self.stop_process is not None:
            return None
        if self.play.instate(["disabled"]) or self.process.poll() is not None:
            return "break"
        self.cancel_force_close_hold()
        self.force_close_press = True
        process = self.process
        self.play.configure(text="Keep holding…")
        self.status.set("Hold for 2 seconds to force close; release to cancel")
        self.force_close_timer = self.after(
            FORCE_CLOSE_HOLD_MS, lambda: self.finish_force_close_hold(process)
        )
        return "break"

    def cancel_force_close_hold(self, _event=None):
        if self.force_close_timer is not None:
            self.after_cancel(self.force_close_timer)
            self.force_close_timer = None
            if self.close_requested and self.stop_process is None:
                self.play.configure(text="Hold to force close")

    def end_force_close_hold(self, _event=None):
        if self.force_close_press:
            self.cancel_force_close_hold()
            self.force_close_press = False
            # Suppress the normal ttk release command, even if the
            # old process exited while the mouse was still held.
            return "break"
        return None

    def finish_force_close_hold(self, process):
        self.force_close_timer = None
        if (not self.force_close_press or self.process is not process or
                not self.close_requested or self.stop_process is not None or
                process.poll() is not None):
            return
        try:
            self.stop_process = stop_process_tree(process)
        except OSError as error:
            self.play.configure(text="Hold to force close")
            self.status.set(f"Could not close session: {error}")
            return
        if self.stop_process is not None:
            self.close_requested = True
            self.play.configure(text="Closing…")
            self.play.state(["disabled"])
            self.status.set("Stopping the running process tree")

    def launch(self, help_only=False):
        if self.process is not None:
            return
        try:
            env = os.environ.copy()
            env["PS2_LAUNCHER_LIVE_PROGRESS"] = "1"
            is_direct = self.tabs.select() == str(self.direct)
            if is_direct:
                numeric = default_settings()["numeric"]
                for key in ("PS2_DISPATCH_TRACE_EVERY", "PS2_REPORT_SNAPSHOT_MS"):
                    env.setdefault(key, numeric[key])
                tool = self.tool.get()
                arguments = [] if help_only else tool_arguments(
                    tool, self.direct_values(tool), self.tool_extra[tool].get("1.0", "end-1c")
                )
                command = direct_command(tool, self.executable.get(), arguments, help_only)
            elif self.patch_launch_mode.get() == "Unpatched (ORC JIT)":
                command = self.game_command(env)
                configure_unpatched_jit(env, self.hybrid_bridge.get(), self.mode.get(),
                                        self.window.get(), self.cache_miss_resume.get(),
                                        self.fast_overlays.get())
            elif self.patch_launch_mode.get() != "Unpatched":
                command = self.patched_game_command()
            else:
                command = self.game_command(env)
            embed_game = (
                not help_only and os.name == "nt" and
                self.embed_game_window.get() and
                (
                    (not is_direct and self.window.get() and
                     self.mode.get() in ("Automatic", "Full replay"))
                    or (is_direct and "--gs-webgpu-window" in command)
                )
            )
            if embed_game:
                # The parent HWND must exist before the child starts.
                self.tabs.select(self.game_view)
                self.game_host.update_idletasks()
                configure_game_window_environment(env, self.game_host.winfo_id())
            else:
                configure_game_window_environment(env)
            if not help_only:
                card_text = self.card.get().strip()
                env.pop("PS2_MEMCARD", None)
                if card_text and (is_direct or self.mode.get() != "Recover translation cache"):
                    card = Path(card_text).expanduser().resolve()
                    if not card.is_file() or card.stat().st_size != 8_650_752:
                        raise ValueError("Choose an 8,650,752-byte raw PS2 memory card image.")
                    env["PS2_MEMCARD"] = str(card)
                self.persist_settings()
            LOG_PATH.parent.mkdir(parents=True, exist_ok=True)
            env.pop("EE_WEBGPU_DEINTERLACE_FILE", None)
            env.pop("EE_WEBGPU_ASPECT_FILE", None)
            graphical = not help_only and (
                (not is_direct and self.window.get() and
                 self.mode.get() in ("Automatic", "Full replay"))
                or (is_direct and "--gs-webgpu-window" in command)
            )
            if graphical:
                if not is_direct:
                    env["PS2_SCALE"] = RESOLUTION_SCALES[self.fields["resolution_scale"].get()]
                    env["PS2_TEXTURE_UPSCALE"] = TEXTURE_UPSCALES[self.fields["texture_upscale"].get()]
                selection = self.fields["deinterlace"].get()
                with NamedTemporaryFile(mode="w", encoding="ascii", dir=LOG_PATH.parent,
                                        prefix="deinterlace-", suffix=".mode", delete=False) as output:
                    self.deinterlace_file = Path(output.name)
                    output.write(DEINTERLACE_MODES[selection])
                env["EE_WEBGPU_DEINTERLACE"] = DEINTERLACE_MODES[selection]
                env["EE_WEBGPU_DEINTERLACE_FILE"] = str(self.deinterlace_file)
                aspect = DISPLAY_ASPECTS[self.fields["display_aspect"].get()]
                with NamedTemporaryFile(mode="w", encoding="ascii", dir=LOG_PATH.parent,
                                        prefix="aspect-", suffix=".mode", delete=False) as output:
                    self.aspect_file = Path(output.name)
                    output.write(aspect)
                env["EE_WEBGPU_ASPECT"] = aspect
                env["EE_WEBGPU_ASPECT_FILE"] = str(self.aspect_file)
            if not is_direct and not help_only and self.patch_launch_mode.get() not in (
                    "Unpatched", "Unpatched (ORC JIT)"):
                self.patch_run_selection = [arg[len("--group="):] for arg in command
                                            if arg.startswith("--group=")]
                mixed = any(row["kind"] == "mixed" and row["name"] in self.patch_run_selection
                            for row in self.patch_catalogue.groups)
                restart_only = mixed or any(name in CONSOLIDATED_VIDEO_GROUPS
                                            for name in self.patch_run_selection)
                if (not restart_only and self.patch_launch_mode.get() in HYBRID_PATCH_MODES and
                        int(self.hybrid_discovery.get()) == 0 and
                        not self.hybrid_toggle.get().strip() and
                        not self.hybrid_data_toggle.get().strip()):
                    folder = Path(mkdtemp(prefix="ps2-live-patch-")).resolve()
                    self.live_patch_control = c_live_group_control(folder, self.patch_run_selection)
                    command += ["--live-control-kind", "groups", "--live-control-dir", str(folder)]
                    self.live_patch_status.set("Waiting for initial VBlank acknowledgement")
            with LOG_PATH.open("wb") as output:
                self.process = subprocess.Popen(
                    command,
                    cwd=ROOT,
                    env=env,
                    stdin=subprocess.DEVNULL,
                    stdout=output,
                    stderr=subprocess.STDOUT,
                    creationflags=(subprocess.CREATE_NO_WINDOW |
                                   subprocess.CREATE_NEW_PROCESS_GROUP),
                )
            self.log = LOG_PATH.open(encoding="utf-8", errors="replace")
            self.embedded_running = embed_game
            self.sync_patch_rows()
            self.update_fields()
            self.update_fullscreen_button()
        except (OSError, ValueError) as error:
            self.clear_deinterlace_file()
            self.clear_aspect_file()
            if self.process is None:
                self.clear_live_patch()
            self.status.set(str(error))
            return

        self.output.configure(state="normal")
        self.output.delete("1.0", tk.END)
        self.output.configure(state="disabled")
        self.close_requested = False
        self.stop_process = None
        self.play.configure(text="Close")
        self.play.state(["!disabled"])
        self.help_button.state(["disabled"])
        self.speed_status.set("")
        self.fullscreen_pending = False
        self.compile_paused = False
        self.output_line_tail = ""
        self.status.set("Running command")
        self.read_output()

    def read_output(self):
        if getattr(self, "live_patch_control", None) is not None:
            self.poll_live_patch()
        chunk = self.log.read(32768)
        if chunk:
            # Preserve split lines and process status transitions in order.
            # A resumed and a subsequent paused event can share one read.
            lines = (self.output_line_tail + chunk).split("\n")
            self.output_line_tail = lines.pop()
            for line in lines:
                if line.startswith("EE speed: "):
                    self.speed_status.set(line.removeprefix("EE speed: "))
                if self.close_requested:
                    continue
                if "Preparing sparse patch selection" in line:
                    self.compile_paused = True
                    self.status.set("Authenticating and preparing sparse patch cache")
                elif ("live cache-miss: PC=" in line or
                        "EE ordinary discovery preparing:" in line or
                        "EE hot-expand: paused at missing guest pc=" in line or
                        "EE JIT admission begin:" in line):
                    self.compile_paused = True
                    self.status.set("Compiling missing EE code; game state paused")
                elif ("EE hot-expand: resumed guest pc=" in line or
                        "EE JIT: resumed guest pc=" in line or
                        "EE patch VSync: activated" in line):
                    self.compile_paused = False
                    self.status.set("Guest execution running")
            if (self.fullscreen_pending and not self.compile_paused and
                    not self.close_requested and self.embedded_running):
                self.fullscreen_pending = False
                if self.tabs.select() == str(self.game_view) and self.process.poll() is None:
                    self.set_fullscreen(True)
            self.output.configure(state="normal")
            self.output.insert(tk.END, chunk)
            lines = int(self.output.index("end-1c").split(".")[0])
            if lines > 2000:
                self.output.delete("1.0", f"{lines - 2000}.0")
            self.output.see(tk.END)
            self.output.configure(state="disabled")

        result = self.process.poll()
        if self.stop_process is not None and self.stop_process.poll() is not None:
            stop_result = self.stop_process.returncode
            self.stop_process = None
            if stop_result != 0 and result is None:
                self.play.configure(text="Hold to force close")
                self.play.state(["!disabled"])
                self.status.set(f"Could not stop process tree ({stop_result}); hold to retry")
        if chunk or result is None or self.stop_process is not None:
            self.after(150, self.read_output)
        else:
            self.cancel_force_close_hold()
            self.log.close()
            self.log = None
            self.process = None
            self.clear_live_patch()
            self.clear_deinterlace_file()
            self.clear_aspect_file()
            self.embedded_running = False
            self.fullscreen_pending = False
            self.fullscreen_transition = None
            self.fullscreen_active = False
            self.fullscreen_window.reset()
            self.compile_paused = False
            self.update_fullscreen_button()
            self.close_requested = False
            self.play.configure(text="Launch")
            self.update_fields()
            self.play.state(["!disabled"])
            self.help_button.state(["!disabled"])
            self.status.set(f"Launcher exited ({result}). Log: {LOG_PATH.name}")


def main():
    window = tk.Tk()
    window.title("Native PS2 Launcher")
    window.geometry("1080x920")
    window.minsize(800, 650)
    window.columnconfigure(0, weight=1)
    window.rowconfigure(0, weight=1)
    launcher = Launcher(window)
    try:
        window.mainloop()
    except KeyboardInterrupt:
        # Ctrl+C is an explicit request to stop the launcher. Do not
        # leave a detached native runner or compilation supervisor alive.
        try:
            launcher.interrupt_shutdown()
        finally:
            window.destroy()


if __name__ == "__main__":
    main()
