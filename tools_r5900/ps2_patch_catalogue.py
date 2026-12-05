"""Read-only PNACH catalogue for the guarded GUI selection preview.

ELF mapping is only a candidate classification, not native ownership or
authentication. Nothing in this module prepares or launches a game.
"""
from dataclasses import dataclass, replace
import hashlib
from pathlib import Path
import re
import sys

from r5900_layout import WORKSPACE_DIR, game_identity

sys.path.insert(0, str(WORKSPACE_DIR))
from common.elf_patch_projection import load_segments, normalize_executable_writes
from common.ps2_patches import PatchFile, discover_pnach, parse_pnach, select_groups


@dataclass
class PatchCatalogue:
    game: str
    identity: dict
    path: Path
    patch: PatchFile
    groups: list[dict]

    @property
    def key(self):
        return self.identity["sha256"] + ":" + self.patch.sha256


def classify_write(data, segments, write):
    """Map a single write conservatively; an ELF segment is not proof of code."""
    if write.timing not in (0, 1):
        return "review"
    start, end = write.address, write.address + write.width
    matches = [s for s in segments if start < s.address + s.memsz and end > s.address]
    if not matches:
        return "ram" if write.timing == 1 else "review"
    if len(matches) != 1:
        return "review"
    segment = matches[0]
    if not segment.address <= start or end > segment.address + segment.memsz:
        return "review"
    if start >= segment.address + segment.filesz:
        return "ram" if write.timing == 1 else "review"
    if end <= segment.address + segment.filesz and segment.flags & 1:
        try:
            normalize_executable_writes(data, [write])
        except ValueError:
            return "review"
        return "executable"
    return "review"


def classify_group(data, segments, patch, group):
    if not group.writes:
        return "empty"
    try:
        kinds = {classify_write(data, segments, write)
                 for write in select_groups(patch, [group.name])}
        if "review" in kinds:
            return "review"
        return "mixed" if len(kinds) > 1 else next(iter(kinds))
    except ValueError:
        return "review"


def partition_mixed_selection(data, patch, executable_groups, data_groups):
    """Split selected groups internally, preserving their exact identity and order.

    This is only the ELF-map partition. The supervisor must still authenticate
    every code owner and independently certify all RAM writes.
    """
    selected = select_groups(patch, executable_groups + data_groups)
    segments, _ = load_segments(data)
    executable_names = set(executable_groups)
    data_names = set(data_groups)
    code_groups, ram_writes, mixed = [], [], []
    for group in patch.groups:
        if group.name not in executable_names | data_names:
            continue
        code, ram = [], []
        for write in group.writes:
            kind = classify_write(data, segments, write)
            if kind == "executable" and group.name in executable_names:
                code.append(write)
            elif kind == "ram":
                ram.append(write)
            else:
                raise ValueError(f"unsupported write at 0x{write.address:08X} in {group.name}")
        if group.name in executable_names:
            if not code:
                raise ValueError(f"no executable writes in {group.name}")
            code_groups.append(replace(group, writes=code))
            if ram:
                mixed.append(group.name)
        ram_writes.extend(ram)
    if len(selected) != sum(len(g.writes) for g in code_groups) + len(ram_writes):
        raise ValueError("mixed selection partition coverage differs")
    return replace(patch, groups=code_groups), ram_writes, mixed


def inspect_catalogue(elf, directory):
    elf = Path(elf)
    directory = Path(directory)
    game, identity = game_identity(elf)
    data = elf.read_bytes()
    if hashlib.sha256(data).hexdigest() != identity["sha256"]:
        raise ValueError("ELF changed during patch inspection")
    path = discover_pnach(directory, identity["crc"])
    if path is None:
        return None
    raw = path.read_bytes()
    patch = parse_pnach(raw)
    segments, _ = load_segments(data)
    groups = [{"name": group.name, "metadata": dict(group.metadata),
               "write_count": len(group.writes),
               "kind": classify_group(data, segments, patch, group)}
              for group in patch.groups]
    if game_identity(elf)[1] != identity or path.read_bytes() != raw:
        raise ValueError("patch inspection inputs changed")
    return PatchCatalogue(game, identity, path, patch, groups)


PROGRESSIVE_GROUPS = ("Native progressive 480p", "Native progressive 480p - Experimental")
NO_INTERLACING_GROUP = "No Interlacing"
WIDESCREEN_GROUPS = ("Widescreen 16:9", "Widescreen 21:9", "Widescreen 32:9")
CONSOLIDATED_VIDEO_GROUPS = tuple(
    f"Native progressive {resolution} - {prefix}{aspect}"
    for resolution in ("512x448", "640x480")
    for aspect in ("4:3", "16:9", "21:9", "32:9")
    for prefix in (("", "Widescreen ") if aspect != "4:3" else ("",))
)
LEGACY_VIDEO_GROUPS = WIDESCREEN_GROUPS + PROGRESSIVE_GROUPS + (NO_INTERLACING_GROUP,)


def incompatible_video_groups(name):
    if name in CONSOLIDATED_VIDEO_GROUPS:
        return tuple(group for group in CONSOLIDATED_VIDEO_GROUPS + LEGACY_VIDEO_GROUPS
                     if group != name)
    if name in WIDESCREEN_GROUPS:
        return tuple(group for group in WIDESCREEN_GROUPS if group != name) + CONSOLIDATED_VIDEO_GROUPS
    if name == NO_INTERLACING_GROUP:
        return PROGRESSIVE_GROUPS + CONSOLIDATED_VIDEO_GROUPS
    if name in PROGRESSIVE_GROUPS:
        return (NO_INTERLACING_GROUP,) + tuple(group for group in PROGRESSIVE_GROUPS if group != name) + CONSOLIDATED_VIDEO_GROUPS
    return ()


def preview_selection(catalogue, names):
    # Select in file order, reject duplicates, empty groups and overlaps.
    names = list(names)
    if any(other in names for name in names for other in incompatible_video_groups(name)):
        raise ValueError("Incompatible video patches are mutually exclusive; select one widescreen and one scanout mode")
    select_groups(catalogue.patch, names)
    selected = [row for row in catalogue.groups if row["name"] in names]
    if any(row["kind"] in ("empty", "review") for row in selected):
        raise ValueError("selection contains an empty or unsupported/review group")
    aspects = {row["metadata"]["gsaspectratio"] for row in selected
               if "gsaspectratio" in row["metadata"]}
    if len(aspects) > 1:
        raise ValueError("conflicting aspect-ratio metadata")
    return {"groups": [row["name"] for row in selected],
            "aspect": next(iter(aspects), None), "runtime_launch_allowed": False}


def sanitize_selections(value):
    if not isinstance(value, dict):
        return {}
    return {key: names for key, names in value.items()
            if isinstance(key, str) and re.fullmatch(r"[0-9a-f]{64}:[0-9a-f]{64}", key)
            and isinstance(names, list) and all(isinstance(name, str) and name for name in names)
            and len(names) == len(set(names))}
