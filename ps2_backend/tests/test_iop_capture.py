"""Native capture naming and FNV/SHA identity differential."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "tools_r5900"), str(ROOT / "tests_r5900/tools")]
from test_iop_aot_names import capture, prepare_captures


def fnv(data):
    result = 14695981039346656037
    for byte in data:
        result = ((result ^ byte) * 1099511628211) & ((1 << 64) - 1)
    return f"{result:016x}"


def main():
    cli = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="native-iop-capture-") as temp:
        root = Path(temp).resolve()
        inputs = root / "capture"
        inputs.mkdir()
        capture(inputs, "a", "CRI_ADX_Driver", 0x513b0)
        capture(inputs, "b", "verbose", 0x60000, export="ARKD_DVD", binary=bytes(16))
        capture(inputs, "c", "no exports", 0x70000, binary=bytes(16))
        capture(inputs, "d", "other", 0x60000, export="cri_adxi")
        capture(inputs, "e", "other", 0x60000, export="CRI_ADXI")
        capture(inputs, "f", "old title", 0x80000, binary=bytes(16))
        capture(inputs, "g", "recovered", 0x90000)
        capture(inputs, "h", "CON", 0x91000, binary=bytes(16))
        capture(inputs, "i", "雪 test", 0x92000, binary=bytes(16))
        for path in inputs.glob("*.json"):
            meta = json.loads(path.read_text())
            meta["hash"] = fnv(path.with_suffix(".bin").read_bytes())
            if path.stem == "f":
                meta["source_name"] = "ORIGINAL"
            path.write_text(json.dumps(meta), encoding="utf-8")

        def invoke(ok=True):
            run = subprocess.run([str(cli), "iop-capture-plan", str(inputs)],
                                 capture_output=True, text=True, encoding="utf-8")
            assert run.returncode == (0 if ok else 1), run
            if not ok:
                assert not run.stdout
                return None
            return json.loads(run.stdout)

        reference = root / "reference"
        assert prepare_captures(inputs, reference) == 9
        before = {p.name: p.read_bytes() for p in inputs.iterdir()}
        plan = invoke()
        assert plan == invoke() and not plan["runtime_launch_allowed"]
        assert plan["schema"] == "ps2-native-iop-capture-plan-v1"
        assert {row["stem"] for row in plan["modules"]} == {p.stem for p in reference.glob("*.json")}
        for row in plan["modules"]:
            binary = Path(row["binary_path"]).read_bytes()
            metadata = Path(row["metadata_path"]).read_bytes()
            assert row["hash"] == fnv(binary)
            assert row["binary_sha256"] == hashlib.sha256(binary).hexdigest()
            assert row["metadata_sha256"] == hashlib.sha256(metadata).hexdigest()
            assert row["staged_metadata"] == json.loads((reference / (row["stem"] + ".json")).read_text())
            assert binary == (reference / (row["stem"] + ".bin")).read_bytes()
        assert before == {p.name: p.read_bytes() for p in inputs.iterdir()}

        meta_path = inputs / "a.json"
        baseline = json.loads(meta_path.read_bytes())
        for key, invalid in (("base", -1), ("base", 3), ("text_size", 8), ("hash", "0"), ("hash", "x")):
            meta_path.write_text(json.dumps(dict(baseline, **{key: invalid})), encoding="utf-8")
            invoke(False)
        meta_path.write_bytes(before["a.json"])
        binary = inputs / "a.bin"
        binary.write_bytes(b"\x01" + before["a.bin"][1:])
        invoke(False)
        binary.unlink()
        invoke(False)
        binary.write_bytes(before["a.bin"])
        assert invoke() == plan
    print("Native IOP capture inventory differential: PASS")


if __name__ == "__main__":
    main()
