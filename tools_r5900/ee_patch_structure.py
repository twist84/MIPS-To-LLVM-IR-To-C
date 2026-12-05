"""Authenticated bounded structural rewrites of uniquely owned native EE code."""
import hashlib
import json
from pathlib import Path

from common.elf_patch_projection import load_segments
from r5900_layout import WORKSPACE_DIR


def region_bytes(image, start, end):
    segments, _ = load_segments(image)
    matches = [s for s in segments if s.flags & 1 and
               s.address <= start < end <= s.address + s.filesz]
    if len(matches) != 1:
        raise ValueError("structural rewrite is not a uniquely mapped executable span")
    segment = matches[0]
    offset = segment.offset + start - segment.address
    return image[offset:offset + end - start]


def certified_structure(original, projected, receipt, inventory):
    """Return a restart-only split certificate, or None for ordinary patches.

    No arbitrary CFG contraction is permitted. The exact original and
    projected region hashes, original instruction/dispatch inventory, hook
    instruction identity and timing must match an audited manifest.
    """
    manifest = json.loads((WORKSPACE_DIR / "common" / "ps2_patch_structural_rewrites.json")
                          .read_text(encoding="utf-8"))
    if manifest.get("schema") != "ps2-structural-rewrites-v1":
        raise ValueError("invalid structural rewrite manifest")
    candidates = manifest["images"].get(receipt.get("original_elf", {}).get("sha256"), [])
    rows = {int(row["address"], 0): row for row in receipt["writes"]}
    masks = {int(span["address"], 0): int(span["byte_mask"], 0)
             for span in receipt.get("executable_spans", ())}
    owners, all_blocks, all_words = inventory
    found = None
    for spec in candidates:
        owner, helper, tail, tail_end, end, hook_owner, hook_pc = (
            int(spec[key], 0) for key in ("owner", "helper", "tail", "tail_end", "end",
                                         "hook_owner", "hook_pc"))
        if (not 0 < owner < helper < tail < tail_end <= end <= 0x02000000 or
                any(pc & 3 for pc in (owner, helper, tail, tail_end, end, hook_owner, hook_pc)) or
                end - owner > 4096):
            raise ValueError("invalid structural rewrite range")
        words = set(range(owner, end, 4))
        if not words & rows.keys():
            continue
        if found is not None or original is None or projected is None:
            raise ValueError("structural rewrite requires one authenticated original/projected pair")
        expected_blocks = {int(pc, 0) for pc in spec["original_blocks"]}
        if (owner not in owners or owners[owner][1] != words or
                owners[owner][2] != expected_blocks or owners[owner][0]["unsupported_count"] or
                any(all_words.get(pc) != {owner} for pc in words) or
                any(all_blocks.get(pc) != {owner} for pc in expected_blocks) or
                all_words.get(hook_pc) != {hook_owner} or hook_owner not in owners):
            raise ValueError(f"structural rewrite original ownership differs at 0x{owner:08X}")
        old = region_bytes(original, owner, end)
        new = region_bytes(projected, owner, end)
        if hashlib.sha256(old).hexdigest() != spec["original_sha256"]:
            raise ValueError("structural rewrite original bytes differ")
        variant = spec["variants"].get(hashlib.sha256(new).hexdigest())
        if variant is None:
            raise ValueError("structural rewrite projected bytes are not certified")
        for pc in (words & rows.keys()) | {hook_pc}:
            row = rows.get(pc)
            if (row is None or row["timing"] != 1 or row["status"] != "file_backed" or
                    row.get("executable") is not True or masks.get(pc) != 0xffffffff):
                raise ValueError("structural rewrite requires explicit timing-1 word writes")
            if pc in words:
                offset = pc - owner
                if (int(row["old_word"], 0) != int.from_bytes(old[offset:offset+4], "little") or
                        int(row["new_word"], 0) != int.from_bytes(new[offset:offset+4], "little")):
                    raise ValueError("structural rewrite projection word differs")
        if (int(rows[hook_pc]["old_word"], 0) != int(spec["hook_old_word"], 0) or
                int(rows[hook_pc]["new_word"], 0) != int(variant["hook_word"], 0)):
            raise ValueError("structural rewrite hook identity differs")
        borrowed = set(range(tail, tail_end, 4)) if variant["borrow_tail"] else set()
        padding = set(range(tail_end if borrowed else tail, end, 4))
        if (padding & all_blocks.keys() or
                any(pc not in rows or int(rows[pc]["new_word"], 0) != 0 for pc in padding) or
                borrowed & all_blocks.keys()):
            raise ValueError("structural rewrite retired tail is not explicit non-entry storage")
        found = {"owner": owner, "roots": {owner: set(range(owner, helper, 4)),
                                            helper: set(range(helper, tail, 4))},
                 "hook_owner": hook_owner, "hook_pc": hook_pc,
                 "borrowed": borrowed, "padding": padding,
                 "original_blocks": expected_blocks}
    return found


def certify_split_record(record, entry, structure, inventory):
    """The two lifts must partition the entire active rewritten routine."""
    owner = structure["owner"]
    _, all_blocks, all_words = inventory
    expected = structure["roots"][entry]
    words = {pc for pc, _ in record["words"]}
    blocks = set(record["blocks"])
    if (record["entry"] != entry or words != expected or entry not in blocks or
            not blocks <= words or any(all_words.get(pc) != {owner} for pc in words) or
            any(all_blocks.get(pc, set()) - {owner} for pc in blocks)):
        raise ValueError(f"structural split lift coverage differs at 0x{entry:08X}")
    return blocks - all_blocks.keys()
