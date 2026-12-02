"""Parse existing read-only EE horizon and VU1 native-overlap diagnostics."""
import re


def horizon_evidence(raw):
    rows = re.findall(rb"(?m)^EE horizon: shadow_only=1 ([^\r\n]+)\r?$", raw)
    if len(rows) != 1:
        raise ValueError("missing or duplicate shadow horizon summary")
    fields = {}
    for field in rows[0].decode("ascii").split():
        key, value = field.split("=")
        if key in fields or not re.fullmatch(r"(?:[0-9]+|0x[0-9a-fA-F]+)", value):
            raise ValueError("invalid horizon summary field")
        fields[key] = int(value, 16 if value.startswith("0x") else 10)
    sources = {}
    for name, total, before, reached in re.findall(
            rb"(?m)^EE horizon: source=(\w+) samples=(\d+) before=(\d+) reached=(\d+)\r?$", raw):
        name = name.decode("ascii")
        total, before, reached = map(int, (total, before, reached))
        if name in sources or before + reached != total:
            raise ValueError("invalid horizon source accounting")
        sources[name] = {"samples": total, "before": before, "reached": reached}
    if set(sources) != {"barrier", "timer", "scanout", "cop0", "iop", "none"}:
        raise ValueError("incomplete horizon source inventory")
    samples = sum(row["samples"] for row in sources.values())
    required = ("normal_before", "normal_before_without_iop",
                "normal_before_iop_lookahead", "lookahead_mmio_free",
                "lookahead_mmio_touched", "mmio_free_direct_touched",
                "mmio_free_direct_quiet", "alu_bound_candidates",
                "alu_bound_matched", "alu_bound_mismatch",
                "alu_owner_known", "alu_owner_matched",
                "alu_certified", "alu_certified_matched", "unknown",
                "dmac_sif0_only", "dmac_passive_sif0",
                "gs_worker_barriers", "iop_rpc_barriers", "clock_barriers")
    if not samples or any(key not in fields for key in required):
        raise ValueError("missing horizon accounting")
    if (fields["normal_before"] > sum(row["before"] for row in sources.values()) or
            fields["normal_before_iop_lookahead"] !=
            fields["lookahead_mmio_free"] + fields["lookahead_mmio_touched"] or
            fields["lookahead_mmio_free"] !=
            fields["mmio_free_direct_touched"] + fields["mmio_free_direct_quiet"] or
            fields["alu_bound_candidates"] !=
            fields["alu_bound_matched"] + fields["alu_bound_mismatch"]):
        raise ValueError("inconsistent horizon summary")
    return {"samples": samples, "summary": fields, "sources": sources,
            "source_sample_percent": {name: row["samples"] / samples * 100
                                      for name, row in sources.items()},
            "quiet_lookahead_sample_percent":
                fields["mmio_free_direct_quiet"] / samples * 100}


def overlap_evidence(worker):
    if worker["native_overlap_profile"] is not True:
        raise ValueError("native overlap profile not enabled")
    keys = ("ee_native_overlap_wall_ns", "ee_native_overlap_intervals",
            "ee_native_pending_boundaries", "ee_native_completed_at_entry",
            "ee_native_completed_at_exit", "worker_execution_ns",
            "worker_queue_ns", "controller_wait_ns", "controller_wait_calls",
            "submitted_jobs", "collected_jobs")
    result = {key: worker[key] for key in keys}
    if any(type(value) is not int or value < 0 for value in result.values()):
        raise ValueError("invalid native overlap counter")
    if (not result["worker_execution_ns"] or
            not result["ee_native_pending_boundaries"] or
            not result["ee_native_overlap_intervals"] or
            not result["ee_native_overlap_wall_ns"] or
            result["ee_native_completed_at_entry"] + result["ee_native_completed_at_exit"] >
            result["ee_native_pending_boundaries"]):
        raise ValueError("native overlap not exercised or inconsistent")
    # A pending final transaction may have overlap already recorded but
    # no collected execution time yet. This is a descriptive ratio,
    # not exact utilization, critical-path attribution or CPU time.
    result["overlap_to_collected_worker_wall_percent"] = (
        result["ee_native_overlap_wall_ns"] / result["worker_execution_ns"] * 100)
    result["pending_at_terminal_report"] = worker["pending"]
    return result
