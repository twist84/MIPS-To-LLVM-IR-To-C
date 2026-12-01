"""Exact registration-slot comparison for windowed packed VU1 profiles."""

# Authenticated exact microprogram identities from the late-game attribution
# and P7 native inventory. Do not select by entry PC alone.
P6_TARGETS = {(0x0730, "80e18246ed4922d9"), (0x0620, "a915d89f3ba0632f")}
P8_EXTRA_TARGETS = {(0x0130, "d24243d85623a7b6"),
                    (0x0420, "98852bb5a156b5ea"),
                    (0x05a0, "bf5c11d796155398")}



def compare_packed_profiles(control, expanded):
    """Compare authenticated registration slots, not assumed unique PC/hash pairs."""
    def keyed(profile):
        rows = profile["program_deltas"]
        result = {row["library_index"]: row for row in rows}
        if len(result) != len(rows):
            raise ValueError("duplicate worker registration index")
        for index, row in result.items():
            if type(index) is not int or index < 0:
                raise ValueError("invalid worker registration index")
            for key in ("profiled_pairs", "profiled_attempts", "compiled_exclusive_ns"):
                if type(row[key]) is not int or row[key] < 0:
                    raise ValueError("invalid worker profile counter")
        return result

    before, after = keyed(control), keyed(expanded)
    if set(before) != set(after):
        raise ValueError("packed worker profile registration indices differ")
    targets = P6_TARGETS | P8_EXTRA_TARGETS
    seen_targets = set()
    rows = []
    for index in sorted(before):
        x, y = before[index], after[index]
        identity = (x["pc"], x["code_fnv1a64"])
        if identity != (y["pc"], y["code_fnv1a64"]):
            raise ValueError("packed worker profile registration identity changed")
        pairs_x, pairs_y = x["profiled_pairs"], y["profiled_pairs"]
        ns_x, ns_y = x["compiled_exclusive_ns"], y["compiled_exclusive_ns"]
        if identity in targets:
            if identity in seen_targets or min(pairs_x, pairs_y, ns_x, ns_y) <= 0:
                raise ValueError("ambiguous or unmeasured hot packed identity")
            seen_targets.add(identity)
        rate_x = ns_x / pairs_x if pairs_x else None
        rate_y = ns_y / pairs_y if pairs_y else None
        rows.append({
            "library_index": index, "pc": identity[0], "code_fnv1a64": identity[1],
            "additional_transform": identity in P8_EXTRA_TARGETS,
            "control_pairs": pairs_x, "expanded_pairs": pairs_y,
            "control_attempts": x["profiled_attempts"], "expanded_attempts": y["profiled_attempts"],
            "control_ns": ns_x, "expanded_ns": ns_y,
            "control_ns_per_pair": rate_x, "expanded_ns_per_pair": rate_y,
            "ns_per_pair_change_percent": (
                (rate_y / rate_x - 1) * 100 if rate_x and rate_y is not None else None),
        })
    if seen_targets != targets:
        raise ValueError("missing hot packed identity")
    return {"control_checkpoints": control["checkpoints"],
            "expanded_checkpoints": expanded["checkpoints"], "programs": rows}
