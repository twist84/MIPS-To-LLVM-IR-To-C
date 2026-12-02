"""Host CPU placement and endpoint CPU accounting evidence."""
import re


def host_core_evidence(raw, mode):
    rows = re.findall(rb"(?m)^Host core placement: mode=(\S+) ee=0x([0-9a-fA-F]+) vu1=0x([0-9a-fA-F]+) l3=0x([0-9a-fA-F]+)\r?$", raw)
    times = re.findall(rb"(?m)^Host CPU time: ee_100ns=(\d+) vu1_100ns=(\d+) process_100ns=(\d+)\r?$", raw)
    if len(rows) != 1 or len(times) != 1 or rows[0][0] != mode.encode("ascii"):
        raise ValueError("missing or mismatched host core placement/accounting")
    ee, vu1, l3 = (int(value, 16) for value in rows[0][1:])
    if mode == "shared-l3":
        if (not ee or not vu1 or ee & (ee - 1) or vu1 & (vu1 - 1) or
                ee & vu1 or (ee | vu1) & l3 != (ee | vu1)):
            raise ValueError("invalid shared-L3 placement receipt")
    elif mode != "unrestricted" or ee or vu1 or l3:
        raise ValueError("unexpected unrestricted placement receipt")
    ee_ticks, vu1_ticks, process_ticks = map(int, times[0])
    if not min(ee_ticks, vu1_ticks, process_ticks):
        raise ValueError("host CPU accounting not exercised")
    # Endpoints are sampled separately; residual is not a precise
    # measurement of other threads, and may include sampling skew.
    return {"mode": mode, "ee_mask": hex(ee), "vu1_mask": hex(vu1),
            "l3_mask": hex(l3), "ee_cpu_100ns": ee_ticks,
            "vu1_cpu_100ns": vu1_ticks, "process_cpu_100ns": process_ticks,
            "other_cpu_100ns_approx": process_ticks - ee_ticks - vu1_ticks}
