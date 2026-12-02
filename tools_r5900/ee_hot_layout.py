"""Opt-in EE guest object layout experiment; never change dispatcher ordering."""
from pathlib import Path
import re


def prioritize_guest_objects(functions, objects, requested):
    if len(functions) != len(objects) or not isinstance(requested, list):
        raise ValueError("invalid guest link order")
    names = [Path(fn["ir_path"].replace("\\", "/")).name for fn in functions]
    if (not requested or any(not isinstance(name, str) for name in requested)
            or len(set(names)) != len(names) or len(set(requested)) != len(requested)
            or not set(requested) <= set(names)):
        raise ValueError("unknown or duplicate guest link order module")
    by_name = dict(zip(names, objects))
    hot = set(requested)
    return [by_name[name] for name in requested] + [
        obj for name, obj in zip(names, objects) if name not in hot]


def map_addresses(text, symbols):
    # MSVC and lld-link /MAP public-symbol rows (x64 undecorated names).
    addresses = {}
    pattern = re.compile(r"^\s*[0-9a-fA-F]{4}:[0-9a-fA-F]{8,16}\s+(\S+)\s+([0-9a-fA-F]{8,16})(?:\s|$)", re.M)
    for name, address in pattern.findall(text):
        if name in symbols:
            if name in addresses:
                raise ValueError("duplicate mapped guest entry: " + name)
            addresses[name] = int(address, 16)
    if set(addresses) != set(symbols):
        raise ValueError("missing mapped guest entries: " + ", ".join(sorted(set(symbols) - set(addresses))))
    return addresses


def layout_metrics(addresses):
    if not addresses:
        raise ValueError("empty layout address set")
    values = list(addresses.values())
    return {"entry_span_bytes": max(values) - min(values),
            "entry_pages_4k": len({value // 4096 for value in values}),
            "entry_pages_64k": len({value // 65536 for value in values}),
            "addresses": {name: hex(value) for name, value in sorted(addresses.items())}}
