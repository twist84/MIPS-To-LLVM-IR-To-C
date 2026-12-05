"""Read-only PNACH catalogue for the guarded GUI selection preview.

ELF mapping is only a candidate classification, not native ownership or
authentication. Nothing in this module prepares or launches a game.
"""
from dataclasses import dataclass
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


def classify_group(data, segments, patch, group):
    if not group.writes:
        return "empty"
    try:
        writes = select_groups(patch, [group.name])
        kinds = set()
        for write in writes:
            if write.timing not in (0, 1):
                return "review"
            start, end = write.address, write.address + write.width
            matches = [s for s in segments if start < s.address + s.memsz and end > s.address]
            if not matches:
                if write.timing == 0:
                    return "review"
                kinds.add("ram")
            elif len(matches) == 1:
                s = matches[0]
                if not s.address <= start or end > s.address + s.memsz:
                    return "review"
                if start >= s.address + s.filesz:
                    if write.timing == 0:
                        return "review"
                    kinds.add("ram")
                elif end <= s.address + s.filesz and s.flags & 1:
                    normalize_executable_writes(data, [write])
                    kinds.add("executable")
                else:
                    return "review"
            else:
                return "review"
        return "mixed" if len(kinds) > 1 else next(iter(kinds))
    except ValueError:
        return "review"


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


def incompatible_video_groups(name):
    if name in WIDESCREEN_GROUPS:
        return tuple(group for group in WIDESCREEN_GROUPS if group != name)
    if name == NO_INTERLACING_GROUP:
        return PROGRESSIVE_GROUPS
    if name in PROGRESSIVE_GROUPS:
        return (NO_INTERLACING_GROUP,) + tuple(group for group in PROGRESSIVE_GROUPS if group != name)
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
