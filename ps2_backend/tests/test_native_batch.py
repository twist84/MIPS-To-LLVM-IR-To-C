"""Parallel native compilation and incremental reuse with real linked objects."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    cli, clang = (Path(p).resolve() for p in sys.argv[1:3])
    with tempfile.TemporaryDirectory(prefix="native-batch-") as temp:
        root = Path(temp).resolve()
        manifest = root / "inputs.json"
        a, b, c = (root / f"{name}.ll" for name in "abc")
        def module(path, value):
            path.write_text(f"define i32 @{path.stem}() {{ ret i32 {value} }}\n")
        module(a, 2)
        module(b, 3)
        module(c, 4)
        def inputs(paths):
            manifest.write_text(json.dumps([p.name for p in paths]))
        def emit(name, workers=2, previous=None, hash_override=None, profile=0, ok=True):
            out = root / name
            args = [str(cli), "emit-batch", str(manifest), str(out), str(profile), str(workers)]
            if previous:
                args += [str(previous), hash_override or digest(previous / "native-batch.json")]
            result = subprocess.run(args, capture_output=True, encoding="utf-8", errors="replace")
            assert result.returncode == (0 if ok else 1), result
            if not ok:
                assert not result.stdout and not (out / "native-batch.json").exists(), result
                return
            receipt = json.loads(result.stdout)
            assert receipt == json.loads((out / "native-batch.json").read_text())
            assert receipt["complete"] and not receipt["runtime_launch_allowed"]
            assert not (out / "objects.json").exists()
            for row in receipt["modules"]:
                path = out / row["name"] / row["receipt"]["object"]
                assert digest(path) == row["receipt"]["sha256"]
            return out, receipt
        inputs([b, a])
        first, cold = emit("cold")
        assert cold["workers"] == 2 and cold["reused_objects"] == 0
        assert [r["name"] for r in cold["modules"]] == ["b", "a"]
        second, warm = emit("warm", previous=first)
        assert warm["reused_objects"] == 2
        module(b, 7)
        inputs([a, b, c])
        third, updated = emit("updated", previous=second)
        assert updated["reused_objects"] == 1 and updated["object_count"] == 3
        assert [r["reused"] for r in updated["modules"]] == [True, False, False]
        harness = root / "main.c"
        harness.write_text("int a(void),b(void),c(void); int main(void){return a()+b()+c()!=13;}\n")
        exe = root / "test.exe"
        subprocess.run([str(clang), str(harness), *[str(third / n / (n+".o")) for n in "abc"],
                        "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)
        emit("wrong-hash", previous=third, hash_override="0"*64, ok=False)
        emit("wrong-profile", previous=third, profile=1, ok=False)
        object_path = third / "a" / "a.o"
        original = object_path.read_bytes()
        object_path.write_bytes(b"corrupted")
        emit("corrupt", previous=third, ok=False)
        object_path.write_bytes(original)
        inputs([a, a])
        emit("duplicate", ok=False)
        inputs([a, b])
        b.write_bytes(b"not LLVM IR")
        emit("invalid", ok=False)
        assert not (root / "invalid").exists()
        assert digest(first / "a" / "a.o") == cold["modules"][1]["receipt"]["sha256"]
    print("native parallel/incremental emission passed")


if __name__ == "__main__":
    main()
