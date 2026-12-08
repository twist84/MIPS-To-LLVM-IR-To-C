#!/usr/bin/env python3
"""C6 requires executed passing fixtures, not merely registered tests."""
import json
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

REQUIRED = {
    "ee_runner_gs_capture", "vu0_runtime", "ee_alignment_ir_runtime",
    "scalar_specialize_ir_runtime", "control_flow_ir_runtime",
    "ee_trace_helper_optimizer", "ee_vu1_integer_ir_runtime",
    "ee_p5o_accounting",
}
REQUIRED.update(f"ee_p5o_vu1_registers_{mask}" for mask in (1, 2, 3, 4, 8, 16, 32, 64, 124, 128, 256))
REQUIRED.update(f"game_runner_end_to_end_{shard}" for shard in range(4))


def require_inventory(tests):
    missing = sorted(REQUIRED - set(tests))
    if missing:
        raise ValueError(f"Missing C6 acceptance tests: {missing}")


def require_executed(report: Path, selected, required_tests=REQUIRED):
    """Require exactly one executed, passing JUnit entry per required test."""
    required = set(required_tests).intersection(selected)
    if not required:
        return 0
    cases = list(ET.parse(report).getroot().iter("testcase"))
    for name in sorted(required):
        matches = [case for case in cases if case.get("name") == name]
        if len(matches) != 1:
            raise ValueError(f"C6 test {name}: expected one JUnit result, found {len(matches)}")
        case = matches[0]
        if case.get("status") != "run" or any(
                case.find(tag) is not None for tag in ("skipped", "failure", "error")):
            raise ValueError(f"C6 test {name}: not an executed pass (status={case.get('status')})")
    return len(required)


if __name__ == "__main__":
    require_inventory(entry["name"] for entry in json.load(sys.stdin)["tests"])
    print(f"C6 mandatory CTest inventory: {len(REQUIRED)} registered")
