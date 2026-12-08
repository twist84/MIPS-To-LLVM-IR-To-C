"""Real native object generation, linking and execution, no Python LLVM binding."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def main():
    cli = Path(sys.argv[1]).resolve()
    clang = Path(sys.argv[2]).resolve()
    def invoke(*args, ok=True):
        run = subprocess.run([str(cli), *map(str, args)], capture_output=True,
                             encoding="utf-8", errors="replace")
        assert run.returncode == (0 if ok else 1), run
        if ok:
            return json.loads(run.stdout)
        assert not run.stdout, run

    def raw(*args):
        return subprocess.run([str(cli), *map(str, args)], capture_output=True,
                              encoding="utf-8", errors="replace")

    help_run = raw("--help")
    assert help_run.returncode == 0 and not help_run.stdout
    assert help_run.stderr.startswith("Usage: ps2_backend_llvm_cli native-target\n")
    for args in ((), ("unknown-command",), ("native-target", "extra"),
                 ("probe-ntfs",), ("probe-ntfs-inventory",),
                 ("build-vu1-static",), ("build-iop-aot",), ("verify-ir",),
                 ("emit-one",), ("emit-batch",), ("link-batch",),
                 ("run-direct-game",), ("run-direct-game-stream",),
                 ("run-direct-boot",), ("run-direct-boot-stream",),
                 ("run-disc-config",), ("run-disc-config-stream",),
                 ("run-disc-session",), ("run-disc-session-stream",),
                 ("prepare-disc",), ("prepare-disc-config",),
                 ("prepare-generation",), ("activate-generation",),
                 ("check-active",), ("run-active",), ("run-active-live",),
                 ("run-active-live-persist",), ("run-active-data",),
                 ("run-active-code",), ("run-active-combined",),
                 ("run-active-code-sparse",), ("run-active-overlay",),
                 ("run-active-jit",), ("run-active-combined-sparse",),
                 ("run-active-combined-jit",), ("run-active-jit-discover",),
                 ("run-active-combined-jit-discover",),
                 ("run-active-jit-groups",), ("run-active-combined-jit-groups",),
                 ("reconstruct-ir-backup",), ("reconstruct-known-ir",),
                 ("recover-append",), ("stage-miss",), ("link-miss",)):
        invalid = raw(*args)
        assert invalid.returncode == 2 and not invalid.stdout, (args, invalid)
        assert invalid.stderr == help_run.stderr, (args, invalid)

    for value, message in (("", "empty numeric argument"),
                           ("x", "invalid numeric argument"),
                           ("1073741825", "numeric argument exceeds limit")):
        refused = raw("probe-ntfs-inventory", ".", value)
        assert refused.returncode == 1 and not refused.stdout, refused
        assert refused.stderr == "Native LLVM emission refused: " + message + "\n", refused

    target = invoke("native-target")
    assert target["cpu"] and target["features"] and target["llvm_version"].startswith("22.")
    assert [v[1:] for v in target["features"].split(",")] == sorted(
        v[1:] for v in target["features"].split(","))
    with tempfile.TemporaryDirectory(prefix="native-emit-") as temp:
        root = Path(temp).resolve()
        source = root / "fixture.ll"
        original = b'target triple = "mipsel-unknown-linux-gnu"\ndefine i32 @guest_add(i32 %x) {\n %r = add i32 %x, 42\n ret i32 %r\n}\n'
        source.write_bytes(original)
        # The native wide/narrow entry point must retain path spelling.
        diagnostic = root / "diagnostic-\u00e9-\u65e5.ll"
        diagnostic.write_bytes(original)
        probe = invoke("probe-ntfs", diagnostic)
        assert probe["schema"] == "ps2-ntfs-probe-v1"
        assert probe["size"] == len(original)
        assert probe["sha256"] == hashlib.sha256(original).hexdigest()
        flat = invoke("probe-ntfs-inventory", root, len(original) + 1)
        assert flat["schema"] == "ps2-ntfs-inventory-probe-v1"
        assert flat["files"] == 2 and flat["bytes"] == 2 * len(original)
        assert flat["candidate_files"] == 0 and flat["candidate_bytes"] == 0
        assert diagnostic.read_bytes() == original and source.read_bytes() == original
        diagnostic.unlink()
        # Read-only verification uses LLVM's verifier, not target emission.
        summary = invoke("verify-ir", source)
        assert summary["schema"] == "ps2-native-ir-verification-v1"
        assert summary["llvm_version"] == target["llvm_version"]
        assert summary["module_count"] == 1 and summary["total_bytes"] == len(original)
        assert summary["modules"] == [{"name": "fixture.ll", "size_bytes": len(original),
                                        "sha256": hashlib.sha256(original).hexdigest()}]
        assert not summary["runtime_launch_allowed"]
        inventory = root / "verify"
        inventory.mkdir()
        (inventory / "z.ll").write_bytes(original)
        (inventory / "a.ll").write_bytes(b"define void @empty() { ret void }\n")
        (inventory / "ignored.txt").write_bytes(b"not llvm")
        snapshot = {p.name: p.read_bytes() for p in inventory.iterdir()}
        verified = invoke("verify-ir", inventory)
        assert verified["module_count"] == 2
        assert verified["total_bytes"] == len(snapshot["a.ll"]) + len(snapshot["z.ll"])
        assert [row["name"] for row in verified["modules"]] == ["a.ll", "z.ll"]
        assert all(row["sha256"] == hashlib.sha256(snapshot[row["name"]]).hexdigest()
                   for row in verified["modules"])
        assert {p.name: p.read_bytes() for p in inventory.iterdir()} == snapshot
        bad = inventory / "bad.ll"
        for invalid_ir in (b"not llvm", b"", b"define i32 @bad(i1 %c) {\n"
                           b"entry:\n br i1 %c, label %a, label %b\n"
                           b"a:\n %x = add i32 1, 2\n br label %b\n"
                           b"b:\n ret i32 %x\n}\n"):
            bad.write_bytes(invalid_ir)
            invoke("verify-ir", inventory, ok=False)
            assert bad.read_bytes() == invalid_ir
        bad.unlink()
        empty = root / "empty"
        empty.mkdir()
        invoke("verify-ir", empty, ok=False)
        invoke("verify-ir", inventory / "ignored.txt", ok=False)
        assert source.read_bytes() == original
        harness = root / "harness.c"
        harness.write_text("extern int guest_add(int); int main(void) { return guest_add(5) != 47; }\n")
        for profile in range(6):
            out = root / f"profile-{profile}"
            receipt = invoke("emit-one", source, out, profile)
            assert receipt == json.loads((out / "native-emission.json").read_text())
            assert receipt["ir_sha256"] == hashlib.sha256(original).hexdigest()
            obj = out / receipt["object"]
            assert receipt["sha256"] == hashlib.sha256(obj.read_bytes()).hexdigest()
            assert receipt["size_bytes"] == obj.stat().st_size
            assert receipt["optimization_level"] == profile
            assert receipt["backend_optimization_level"] == (2 if profile >= 4 else profile)
            assert receipt["pipeline_applied"] == (profile == 4)
            assert receipt["native_target"] == (target if profile == 5 else None)
            assert receipt["defined_symbols"] == ["guest_add"]
            assert not receipt["runtime_launch_allowed"] and not (out / "objects.json").exists()
            exe = out / "fixture.exe"
            subprocess.run([str(clang), str(harness), str(obj), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)
            invoke("emit-one", source, out, profile, ok=False)
            assert receipt["sha256"] == hashlib.sha256(obj.read_bytes()).hexdigest()
        selective = root / "selective.ll"
        selective.write_bytes(b'define internal i32 @ee_vu0_ir_fmac_s0(i32 %x) { ret i32 %x }\ndefine i32 @guest_add(i32 %x) {\n %r = call i32 @ee_vu0_ir_fmac_s0(i32 %x)\n ret i32 %r\n}\n')
        receipt = invoke("emit-one", selective, root / "selective", 5)
        assert receipt["pipeline_applied"]
        invalid = root / "invalid.ll"
        invalid.write_bytes(b"not llvm")
        invoke("emit-one", invalid, root / "invalid", 0, ok=False)
        assert not (root / "invalid").exists()
        invoke("emit-one", source, root / "invalid-profile", 6, ok=False)
        assert source.read_bytes() == original
    print("native LLVM object emission: profiles 0-5 linked and executed; selective pipeline passed")


if __name__ == "__main__":
    main()
