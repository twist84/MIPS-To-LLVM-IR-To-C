"""Evidence for existing bounded physical-RAM fast-memory paths."""
import re
import hashlib
from pathlib import Path


KINDS = ("word", "scalar", "quad")
POLICIES = {
    "baseline": (False, False, False),
    "control": (False, False, False),
    "word": (True, False, False),
    "scalar": (False, True, False),
    "quad": (False, False, True),
}


def fastmem_environment(arm):
    return {"PS2_EE_FASTMEM_" + kind.upper(): str(int(enabled))
            for kind, enabled in zip(KINDS, POLICIES[arm])}


def fastmem_evidence(raw, arm):
    markers = {
        "word": b"EE fastmem word: enabled (direct physical RAM only)",
        "scalar": b"EE fastmem scalar: enabled (8/16/32/64-bit physical RAM)",
        "quad": b"EE fastmem quad: enabled (128-bit physical RAM)",
    }
    word, scalar, quad = POLICIES[arm]
    expected = (word or scalar, scalar, quad)
    lines = raw.splitlines()
    actual = tuple(lines.count(markers[kind]) for kind in KINDS)
    if actual != tuple(map(int, expected)):
        raise ValueError("requested fastmem policy not selected")
    return {"requested": dict(zip(KINDS, POLICIES[arm])),
            "enabled": dict(zip(KINDS, expected))}


def static_fastmem_inventory(archive, receipt, ir_dir):
    """Authenticate captured source and count static sites, not dynamic hits."""
    counts = {kind: 0 for kind in KINDS}
    modules = {kind: 0 for kind in KINDS}
    rows = {}
    for name, digest in receipt["modules"].items():
        if Path(name).name != name or not name.endswith(".ll"):
            raise ValueError("invalid captured module basename")
        raw = archive.read("ir/" + name)
        if (hashlib.sha256(raw).hexdigest() != digest or
                hashlib.sha256((ir_dir / name).read_bytes()).hexdigest() != digest):
            raise ValueError("fastmem capture source differs: " + name)
        row = {}
        for kind in KINDS:
            count = len(re.findall(rb"(?m)^fastmem_" + kind.encode("ascii") + rb"_direct_", raw))
            counts[kind] += count
            modules[kind] += int(count > 0)
            row[kind] = count
        rows[name] = row
    if not all(counts.values()):
        raise ValueError("capture does not demonstrate all requested fastmem IR paths")
    return {"static_direct_sites": counts, "modules_with_sites": modules,
            "module_sites": rows, "dynamic_hit_counts_measured": False}


def quad_confirmation_order(arms, repeat, candidate="quad"):
    """Latin rotation puts each arm in each serial position exactly once."""
    if [arm[0] for arm in arms] != ["baseline", "control", candidate] or repeat not in (1, 2, 3):
        raise ValueError("invalid quad confirmation schedule")
    offset = repeat - 1
    return arms[offset:] + arms[:offset]


def fastmem_comparability(controls, candidate):
    """Other candidates cannot contaminate this candidate's reference gate."""
    if [row["arm"] for row in controls] != ["baseline", "control"]:
        raise ValueError("invalid fastmem controls")
    rows = [*controls, candidate]
    images = all(row["reference_image_match"] for row in rows)
    work = all(row["reference_work_match"] for row in rows)
    launches = [row["vif1_starts"] for row in rows]
    vif_match = all(type(value) is int and value > 0 for value in launches) and len(set(launches)) == 1
    return {"reference_images_match": images, "reference_work_matches": work,
            "control_vif_starts_match": vif_match,
            "performance_comparable": images and work and vif_match}
