"""Native registration-slot worker comparison against the original P8 oracle."""
import copy
import hashlib
import json
import math
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools_r5900"))
sys.path.insert(0, str(ROOT / "tests_r5900" / "tools"))
from packed_profile_compare import compare_packed_profiles
from test_packed_profile_compare import profile


def main():
    cli = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="vu1-worker-profile-") as temp:
        root = Path(temp).resolve()
        control, expanded = root / "control.json", root / "expanded.json"
        cmd = [str(cli), "vu1-worker-compare", str(control), str(expanded)]

        def invoke(a, b, mode="packed-p8", ok=True):
            control.write_text(json.dumps(a), encoding="utf-8")
            expanded.write_text(json.dumps(b), encoding="utf-8")
            before = {p: p.read_bytes() for p in root.iterdir()}
            result = subprocess.run([*cmd, mode], capture_output=True)
            assert (result.returncode == 0) == ok, result
            assert {p: p.read_bytes() for p in root.iterdir()} == before
            if not ok:
                assert not result.stdout
                return None
            actual = json.loads(result.stdout)
            assert actual["schema"] == "ps2-vu1-worker-comparison-v1"
            assert actual["mode"] == mode
            assert not actual["runtime_launch_allowed"] and not actual["matched_execution_proven"]
            assert actual["control_sha256"] == hashlib.sha256(before[control]).hexdigest()
            assert actual["expanded_sha256"] == hashlib.sha256(before[expanded]).hexdigest()
            assert actual["checkpoints_match"] == (a["checkpoints"] == b["checkpoints"])
            return actual

        a = profile()
        b = copy.deepcopy(a)
        b["program_deltas"].reverse()
        b["program_deltas"][0]["compiled_exclusive_ns"] = 80
        b["program_deltas"][1]["profiled_pairs"] = 0
        b["program_deltas"][2]["compiled_exclusive_ns"] = 0
        b["checkpoints"][0]["dispatch"] = 2
        actual = invoke(a, b)
        expected = compare_packed_profiles(a, b)
        for key in ("control_checkpoints", "expanded_checkpoints"):
            assert actual[key] == expected[key]
        for got, want in zip(actual["programs"], expected["programs"], strict=True):
            assert got.keys() == want.keys()
            for key, value in want.items():
                if isinstance(value, float):
                    assert math.isclose(got[key], value, rel_tol=1e-12, abs_tol=1e-12)
                else:
                    assert got[key] == value, key
        assert sum(row["additional_transform"] for row in actual["programs"]) == 3

        for mutation in (
                lambda b: b["program_deltas"].append(copy.deepcopy(b["program_deltas"][0])),
                lambda b: b["program_deltas"][0].update(code_fnv1a64="different"),
                lambda b: b["program_deltas"][0].update(profiled_pairs=-1),
                lambda b: b["program_deltas"][0].update(profiled_pairs=True),
                lambda b: b["program_deltas"][0].update(compiled_exclusive_ns=1 << 64),
                lambda b: b["program_deltas"][0].update(library_index=1.0),
                lambda b: b["program_deltas"][0].update(pc=True),
                lambda b: b["program_deltas"].pop()):
            b = copy.deepcopy(a)
            mutation(b)
            invoke(a, b, ok=False)
            invoke(a, b, "slots", ok=False)

        for mutate in (
                lambda p: p["program_deltas"][0].update(profiled_pairs=0),
                lambda p: p["program_deltas"][0].update(compiled_exclusive_ns=0),
                lambda p: p["program_deltas"].pop(0),
                lambda p: p["program_deltas"].append(
                    {**p["program_deltas"][0], "library_index": 99})):
            p = copy.deepcopy(a)
            mutate(p)
            invoke(p, p, ok=False)
            invoke(p, p, "slots")

        # General mode works with unrelated slots, including duplicate
        # identities and unmeasured registrations; no P8 transformations.
        p = copy.deepcopy(a)
        p["program_deltas"] = p["program_deltas"][-3:]
        p["program_deltas"][0]["compiled_exclusive_ns"] = 0
        p["program_deltas"][1]["profiled_pairs"] = 0
        general = invoke(p, p, "slots")
        assert len(general["programs"]) == 3
        assert all(not row["additional_transform"] for row in general["programs"])
        assert general["programs"][0]["ns_per_pair_change_percent"] is None
        assert general["programs"][1]["control_ns_per_pair"] is None
        invoke(p, p, ok=False)
        invoke(p, p, "unknown", ok=False)
        control.write_bytes(b'{"program_deltas":[],"program_deltas":[],"checkpoints":[]}')
        invalid = subprocess.run([*cmd, "slots"], capture_output=True)
        assert invalid.returncode != 0 and not invalid.stdout
    print("VU1 worker profile differential passed")


if __name__ == "__main__":
    main()
