"""P32 host-only join reason accounting regression."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from replay_vif1_join_attribution import COUNTERS, verify_profile, verify_dependency, reconcile_batched_worker


class JoinProfileTest(unittest.TestCase):
    def test_overlapping_reasons(self):
        profile = dict.fromkeys(COUNTERS, 0)
        profile.update(idle_calls=4, pending_calls=3, requested_waits=1,
                       effective_waits=2, ready_at_entry=1, completed=2,
                       still_pending=1, controller_wait_ns=30, combinations=[
                           {"source": 1, "mask": 12, "calls": 1, "controller_wait_ns": 20},
                           {"source": 2, "mask": 63, "calls": 1, "controller_wait_ns": 10},
                           {"source": 1, "mask": 0, "calls": 1, "controller_wait_ns": 0}])
        result = verify_profile(profile, {"controller_wait_ns": 31})
        self.assertEqual(result["reason_counts_overlapping"]["dmac18"], 2)
        self.assertEqual(result["reason_counts_overlapping"]["intc0"], 2)
        self.assertEqual(result["reason_counts_overlapping"]["requested"], 1)
        self.assertEqual(sum(result["source_counts_exclusive"].values()), 3)
        self.assertEqual(result["not_ready_at_entry"], 2)
        self.assertEqual(result["unattributed_controller_wait_ns"], 1)
        self.assertEqual(result["controller_wait_ns_by_source"]["background"], 20)
        for bad in (dict(profile, pending_calls=4),
                    dict(profile, requested_waits=2),
                    dict(profile, effective_waits=3),
                    dict(profile, ready_at_entry=4),
                    dict(profile, completed=3),
                    dict(profile, combinations=profile["combinations"] + profile["combinations"][:1])):
            with self.assertRaises(ValueError):
                verify_profile(bad, {"controller_wait_ns": 31})
        with self.assertRaises(ValueError):
            verify_profile(profile, {"controller_wait_ns": 29})

    def test_dependency_partition(self):
        join = {"pending_calls": 2, "completed": 2, "controller_wait_ns": 100}
        worker = {"collected_jobs": 500, "controller_wait_calls": 500}
        first = {"mask": 57, "calls": 1, "completed": 1, "collected_jobs": 400,
                 "wait_calls": 400, "wait_ns": 80, "max_jobs": 400}
        second = {"mask": 55, "calls": 1, "completed": 1, "collected_jobs": 100,
                  "wait_calls": 100, "wait_ns": 20, "max_jobs": 100}
        result = verify_dependency({"buckets": [first, second]}, join, worker)
        self.assertEqual(result["max_jobs_per_service"], 400)
        self.assertEqual(result["collected_jobs"], 500)
        for bad in (dict(second, mask=57), dict(second, max_jobs=101),
                    dict(second, collected_jobs=99), dict(second, wait_calls=99),
                    dict(second, wait_ns=19), dict(second, completed=0)):
            with self.assertRaises(ValueError):
                verify_dependency({"buckets": [first, bad]}, join, worker)

    def test_batch_transport_exact_guest_count(self):
        baseline = {"submitted_jobs": 100, "collected_jobs": 100,
                    "controller_wait_calls": 100, "attempted_pairs": 12345,
                    "pending": False, "rejected_jobs": 0, "discarded_jobs": 0,
                    "host_failures": 0, "controller_poll_calls": 0, "controller_empty_polls": 0}
        worker = dict(baseline, submitted_jobs=40, collected_jobs=40, controller_wait_calls=40)
        row = {"batched_jobs": 20, "extra_launches": 60, "vif1_starts": 100}
        actual = {"vu1_worker": dict(worker)}
        expected = {"vu1_worker": baseline}
        result = reconcile_batched_worker(actual, expected, row, 8)
        self.assertEqual(result["saved_handoffs"], 60)
        self.assertEqual(actual, expected)
        for bad in (dict(row, extra_launches=59), dict(row, vif1_starts=99),
                    dict(row, batched_jobs=0), dict(row, batched_jobs=41)):
            with self.assertRaises(ValueError):
                reconcile_batched_worker({"vu1_worker": dict(worker)}, expected, bad, 8)
        for bad in (dict(worker, collected_jobs=39), dict(worker, controller_wait_calls=39),
                    dict(worker, rejected_jobs=1), dict(worker, pending=True)):
            with self.assertRaises(ValueError):
                reconcile_batched_worker({"vu1_worker": bad}, expected, row, 8)
        changed_pairs = {"vu1_worker": dict(worker, attempted_pairs=12344)}
        reconcile_batched_worker(changed_pairs, expected, row, 8)
        self.assertNotEqual(changed_pairs, expected)

    def test_batch_comparison_order_and_noise_gate(self):
        from replay_vif1_join_attribution import batch_comparison_order, summarize_batch_comparison
        order = batch_comparison_order()
        self.assertEqual(len(order), 12)
        rows = []
        for group, arm, limit in order:
            self.assertEqual(limit, {"a": 0, "a2": 0, "b8": 8, "b32": 32}[arm])
            hz = {"a": 20, "a2": 20.2, "b8": 20.21, "b32": 22}[arm]
            rows.append({"comparison_group": group, "comparison_arm": arm,
                         "wall_seconds": 1000 / hz,
                         "window": {"guest_fields_per_second": hz},
                         "final_dispatch_window": {"guest_fields_per_second": hz}})
        result = summarize_batch_comparison(rows)
        self.assertFalse(result["all_groups_above_noise"]["b8"])
        self.assertTrue(result["all_groups_above_noise"]["b32"])
        with self.assertRaises(ValueError):
            summarize_batch_comparison(rows[:-1])

    def test_matched_pgo_comparison_order_and_gates(self):
        from replay_vif1_join_attribution import pgo_comparison_order, summarize_pgo_comparison
        order = pgo_comparison_order()
        self.assertEqual(len(order), 15)
        rows = []
        for group, arm, limit in order:
            self.assertEqual(limit, 32 if arm in ("a", "a2", "b") else 0)
            hz = {"a": 20, "a2": 20.2, "c": 24, "c2": 24.2, "b": 26}[arm]
            rows.append({"comparison_group": group, "comparison_arm": arm,
                         "wall_seconds": 1000 / hz,
                         "window": {"guest_fields_per_second": hz},
                         "final_dispatch_window": {"guest_fields_per_second": hz}})
        result = summarize_pgo_comparison(rows)
        self.assertTrue(result["all_groups_above_noise"]["host_pgo"])
        self.assertTrue(result["all_groups_above_noise"]["batch32"])
        changed = [dict(row) for row in rows]
        candidate = next(row for row in changed if row["comparison_arm"] == "b")
        candidate["window"] = {"guest_fields_per_second": 24.21}
        result = summarize_pgo_comparison(changed)
        self.assertTrue(result["all_groups_above_noise"]["host_pgo"])
        self.assertFalse(result["all_groups_above_noise"]["batch32"])
        with self.assertRaises(ValueError):
            summarize_pgo_comparison(rows[:-1])
        with self.assertRaises(ValueError):
            summarize_pgo_comparison(rows[:-1] + [rows[-2]])

    def test_repeat_pgo_batch_order_and_noise_gate(self):
        from replay_vif1_join_attribution import repeat_pgo_batch_order, summarize_repeat_pgo_batch
        order = repeat_pgo_batch_order()
        self.assertEqual(len(order), 9)
        for position in range(3):
            self.assertEqual({order[group * 3 + position][1] for group in range(3)}, {"a", "a2", "b"})
        rows = []
        for group, arm, limit in order:
            self.assertEqual(limit, 32 if arm == "b" else 0)
            hz = {"a": 25, "a2": 25.2, "b": 27}[arm]
            rows.append({"comparison_group": group, "comparison_arm": arm,
                         "wall_seconds": 1000 / hz,
                         "window": {"guest_fields_per_second": hz},
                         "final_dispatch_window": {"guest_fields_per_second": hz}})
        result = summarize_repeat_pgo_batch(rows)
        self.assertTrue(result["all_groups_above_noise"])
        changed = [dict(row) for row in rows]
        next(row for row in changed if row["comparison_arm"] == "b")["window"] = {
            "guest_fields_per_second": 25.21}
        self.assertFalse(summarize_repeat_pgo_batch(changed)["all_groups_above_noise"])
        with self.assertRaises(ValueError):
            summarize_repeat_pgo_batch(rows[:-1])
        with self.assertRaises(ValueError):
            summarize_repeat_pgo_batch(rows[:-1] + [rows[-2]])

    def test_hot_vu1_rank_and_source_capture(self):
        import hashlib
        import json
        import tempfile
        import zipfile
        from replay_vif1_join_attribution import rank_hot_programs, capture_ranked_ir

        def program(i, attempts, pairs, ns):
            return dict(library_index=i, pc=0, code_fnv1a64="same-pc-hash",
                        attempts=attempts, attempted_pairs=pairs, native_runs=attempts, native_pairs=pairs,
                        profiled_attempts=attempts, profiled_pairs=pairs, compiled_exclusive_ns=ns)

        def aot(rows):
            return dict(programs=len(rows), program_profiles=rows,
                        native_runs=sum(row["native_runs"] for row in rows),
                        native_pairs=sum(row["native_pairs"] for row in rows))

        before = aot([program(0, 1, 10, 100), program(1, 1, 10, 50)])
        after = aot([program(0, 3, 30, 200), program(1, 3, 30, 350)])
        terminal = aot([program(0, 4, 40, 500), program(1, 4, 40, 400)])
        report = dict(vu1_aot=terminal, gs_fields_started=2509, runtime_profile={"enabled": False},
                      vu1_worker=dict(compiled_attempted_pairs=80, attempted_pairs=80,
                                      compiled_exclusive_ns=900, xgkick_exclusive_ns=50,
                                      worker_execution_ns=1000))
        def stderr(first, last):
            return ("\n".join(["[vu1] worker_profile=1",
                               "[vu1] worker profile snapshot dispatch=35000000 fields=2250 aot=" + json.dumps(first),
                               "[vu1] worker profile snapshot dispatch=39500000 fields=2480 aot=" + json.dumps(last)]) +
                    "\n").encode()

        ranking = rank_hot_programs(report, stderr(before, after), 40000000)
        self.assertEqual([row["library_index"] for row in ranking["full"]], [0, 1])
        self.assertEqual([row["library_index"] for row in ranking["late"]], [1, 0])
        self.assertEqual(ranking["late"][0]["compiled_exclusive_ns"], 300)
        self.assertEqual(ranking["late"][0]["ns_per_pair"], 15)
        duplicate = aot([program(0, 3, 30, 200), program(0, 3, 30, 350)])
        with self.assertRaises(ValueError):
            rank_hot_programs(report, stderr(before, duplicate), 40000000)
        invalid = aot([program(0, 3, 30, 501), program(1, 3, 30, 350)])
        with self.assertRaises(ValueError):
            rank_hot_programs(report, stderr(before, invalid), 40000000)
        mismatch = dict(report, vu1_worker=dict(report["vu1_worker"], compiled_exclusive_ns=899))
        with self.assertRaises(ValueError):
            rank_hot_programs(mismatch, stderr(before, after), 40000000)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "ir").mkdir()
            files = {"p5t-inventory.json": b"{}", "vu1-objects.cmake": b"# test\n"}
            rows = []
            for index in range(2):
                rows.append(f"[4 x ptr] [ptr @ee_vu1_aot_info_{index}, ptr @ee_vu1_aot_code_{index}, "
                            f"ptr @ee_vu1_program_{index}, ptr null]")
                files[f"ir/program_{index}.ll"] = f"define hidden i32 @ee_vu1_program_{index}() {{ ret i32 0 }}\n".encode()
                files[f"program_{index}.obj"] = f"object{index}".encode()
            files["ir/table.ll"] = (",\n".join(rows) + "\n").encode()
            hashes = {name: hashlib.sha256(data).hexdigest() for name, data in files.items()}
            for name, data in files.items():
                (root / name).write_bytes(data)
            captured = capture_ranked_ir(root, hashes, ranking, root / "hot.zip")
            self.assertEqual(len(captured["selected"]), 2)
            with zipfile.ZipFile(root / "hot.zip") as archive:
                self.assertEqual(archive.read("ir/program_0.ll"), files["ir/program_0.ll"])
                self.assertEqual(json.loads(archive.read("selection.json")), captured)
            bad_table = (",\n".join(reversed(rows)) + "\n").encode()
            (root / "ir/table.ll").write_bytes(bad_table)
            hashes["ir/table.ll"] = hashlib.sha256(bad_table).hexdigest()
            with self.assertRaises(ValueError):
                capture_ranked_ir(root, hashes, ranking, root / "bad.zip")

    def test_clz_transform_guard_and_single_helper(self):
        import hashlib
        from unittest.mock import patch
        import vu1_clz_experiment as clz
        old = """define internal <4 x i32> @vu_clz26_4(<4 x i32> %magnitude) alwaysinline {
entry:
  ret <4 x i32> %magnitude
}"""
        caller = """define internal <4 x i32> @vu_add4(<4 x i32> %magnitude) alwaysinline {
entry:
  %leading = call <4 x i32> @vu_clz26_4(<4 x i32> %magnitude)
  ret <4 x i32> %leading
}"""
        raw = (old + "\n" + caller + "\n").replace("\n", "\r\n").encode()
        digest = lambda data: hashlib.sha256(data).hexdigest()
        with self.assertRaises(ValueError):
            clz.transform(raw)
        with patch.object(clz, "PROGRAM_SHA", digest(raw)), \
                patch.object(clz, "HELPER_SHA", digest(old.encode())), \
                patch.object(clz, "CALLER_SHA", digest(caller.encode())):
            result, original = clz.transform(raw)
            self.assertEqual(original, old)
            ir = result.decode().replace("\r\n", "\n")
            self.assertEqual(clz.function(ir, "vu_add4"), caller)
            self.assertEqual(clz.function(ir, "vu_clz26_4"), clz.CANDIDATE)
            self.assertEqual(ir.count(clz.DECL), 1)
            self.assertIn("i1 false", ir)
            with self.assertRaises(ValueError):
                clz.transform(result)
            with patch.object(clz, "CALLER_SHA", "0" * 64):
                with self.assertRaises(ValueError):
                    clz.transform(raw)
        with self.assertRaises(ValueError):
            clz.function(old + "\n" + old, "vu_clz26_4")

    def test_zen2_target_detection(self):
        from vu1_clz_experiment import zen2_target_evidence
        log = '"-target-cpu" "znver2" "-target-feature" "+avx2" "-target-feature" "-avx512f"'
        self.assertEqual(zen2_target_evidence(log)["cpu"], "znver2")
        for invalid in (log.replace("znver2", "znver4"),
                        log.replace("+avx2", "-avx2"),
                        log.replace("-avx512f", "+avx512f"),
                        log.replace("-avx512f", "+avx512cd"),
                        log + ' "-target-cpu" "znver2"'):
            with self.assertRaises(ValueError):
                zen2_target_evidence(invalid)

    def test_native_host_configuration_is_cxx_only(self):
        from host_native_target import native_host_config
        control = ["cmake", "-DCMAKE_C_FLAGS=-O2", "-DCMAKE_CXX_FLAGS=-g",
                   "-DCMAKE_CXX_FLAGS_RELEASE=-O3", "-DEE_HOST_RUNTIME_PGO=USE"]
        candidate = native_host_config(control)
        self.assertEqual(set(candidate) - set(control), {"-DCMAKE_CXX_FLAGS=-g -march=native"})
        self.assertEqual(set(control) - set(candidate), {"-DCMAKE_CXX_FLAGS=-g"})
        self.assertEqual(native_host_config(["cmake"]), ["cmake", "-DCMAKE_CXX_FLAGS=-march=native"])
        for extra in ("-DCMAKE_CXX_FLAGS_RELEASE=-O3 -march=znver2",
                      "-DCMAKE_CXX_FLAGS=-mavx2", "-DCMAKE_CXX_FLAGS=/arch:AVX2",
                      "-DCMAKE_CXX_FLAGS=-mtune=znver2"):
            with self.assertRaises(ValueError):
                native_host_config([*control, extra])

    def test_host_repeat_order_counterbalances_previous(self):
        from replay_vif1_join_attribution import host_repeat_order, repeat_pgo_batch_order
        prior = repeat_pgo_batch_order()
        repeat = host_repeat_order()
        self.assertEqual(len(repeat), 9)
        for group in range(1, 4):
            original = [arm for g, arm, _ in prior if g == group]
            new = [arm for g, arm, limit in repeat if g == group]
            self.assertEqual(new, list(reversed(original)))
        self.assertTrue(all(limit == 32 for _, _, limit in repeat))

    def test_avx2_alignment_shift_guard(self):
        import hashlib
        from unittest.mock import patch
        import vu1_alignment_shift as shift
        clz = "define internal <4 x i32> @vu_clz26_4(<4 x i32> %v) {\n  ret <4 x i32> %v\n}"
        add = "define internal " + shift.RET + " @vu_add4() {\n" + shift.OLD + "\n}"
        raw = (clz + "\n" + add + "\n").replace("\n", "\r\n").encode()
        digest = lambda value: hashlib.sha256(value).hexdigest()
        with self.assertRaises(ValueError):
            shift.transform_shift(raw)
        with patch.object(shift, "PROGRAM_SHA", digest(raw)), \
                patch.object(shift, "CALLER_SHA", digest(add.encode())), \
                patch.object(shift, "HELPER_SHA", digest(clz.encode())):
            candidate, original, changed, clz_out = shift.transform_shift(raw)
            self.assertEqual(original, add)
            self.assertEqual(clz_out, clz)
            self.assertEqual(changed, add.replace(shift.OLD, shift.NEW))
            self.assertEqual(candidate.decode().replace("\r\n", "\n"),
                             clz + "\n" + changed + "\n\n" + shift.DECL + "\n")
            with self.assertRaises(ValueError):
                shift.transform_shift(candidate)
        for count in range(256):
            for magnitude in (0, 1, (1 << 24), (1 << 25) - 2, (1 << 25) - 1):
                self.assertEqual(magnitude >> min(count, 25),
                                 magnitude >> count if count < 32 else 0)

    def test_native_hot_capture_receipts(self):
        from replay_vu1_native_hot_capture import verify_inventory_receipts, verify_runner_identity
        control = {str(i): "original" for i in range(112)}
        control.update({"ir/program_52.ll": "ir", "program_52.obj": "obj"})
        candidate = dict(control)
        candidate.update({"ir/program_52.ll": "new-ir", "program_52.obj": "new-obj"})
        verify_inventory_receipts(control, candidate)
        for bad in (control, dict(candidate, **{"0": "changed"}), dict(candidate, extra="file")):
            with self.assertRaises(ValueError):
                verify_inventory_receipts(control, bad)
        receipt = {"alignment_build": {"control_sha256": "control", "candidate_sha256": "candidate"},
                   "runner_dependency_sha256": {"wgpu_native.dll": "original"}}
        verify_runner_identity("control", {"wgpu_native.dll": "original"}, receipt)
        with self.assertRaises(ValueError):
            verify_runner_identity("candidate", {"wgpu_native.dll": "original"}, receipt)
        with self.assertRaises(ValueError):
            verify_runner_identity("control", {"wgpu_native.dll": "changed"}, receipt)

    def test_booth_signed_digit_rows(self):
        from vu1_booth_signed_digit import transform_booth
        with self.assertRaises(ValueError):
            transform_booth(b"not the authenticated program")
        mask = 0xffffffff
        for code in range(8):
            digit = (code & 1) + ((code >> 1) & 1) - ((code >> 1) & 2)
            for shift in range(0, 16, 2):
                pos = 1 << shift
                for a in (0, 1, 0x7fff, 0x800000, 0xffffff, 0x80000000, mask):
                    base = (a << shift) & mask
                    magnitude = (base << (code in (3, 4))) & mask
                    negative = 4 <= code <= 6
                    original = (magnitude ^ (-pos & mask)) if negative else magnitude
                    if code in (0, 7):
                        original = 0
                    carry = pos if digit < 0 else 0
                    self.assertEqual(carry, pos if negative else 0)
                    self.assertEqual((base * digit - carry) & mask, original)

    def test_helper_benchmark_receipts(self):
        from replay_vu1_helper_benchmark import parse_benchmark, narrow_vectors
        self.assertEqual(narrow_vectors("add <4 x i32> %a, <i32 1, i32 1, i32 1, i32 1>"),
                         "add <4 x i16> %a, <i16 1, i16 1, i16 1, i16 1>")
        lines = ["mode,block,variant,calls,seconds,checksum"]
        for mode in range(3):
            for block in range(4):
                for variant in range(4):
                    lines.append(f"{mode},{block},{variant},2097152,0.1,{mode}")
        self.assertEqual(len(parse_benchmark("\n".join(lines))), 48)
        for bad in (lines[:-1], lines + [lines[-1]], lines[:-1] + ["2,3,3,2097152,nan,2"],
                    lines[:-1] + ["2,3,3,2097152,0.1,9"]):
            with self.assertRaises(ValueError):
                parse_benchmark("\n".join(bad))

    def test_native_ee_pc_ranking(self):
        from replay_native_ee_attribution import rank_pc_csv
        header = b"pc,calls,dispatches,instructions,idle_charged,native_boundary_ns,nested_ns\n"
        first = b"0x1000,2,2,20,0,100,90\n"
        second = b"0x2000,1,1,10,0,60,0\n"
        rank = rank_pc_csv(header + first + second)
        self.assertEqual(rank["total_exclusive_ns"], 70)
        self.assertEqual(rank["top_by_exclusive"][0]["pc"], 0x2000)
        self.assertEqual(rank["top_by_calls"][0]["pc"], 0x1000)
        for raw in (header, header + first + first,
                    header + b"0x1000,2,2,20,0,100,101\n",
                    header + b"0x1000,2,2,20,21,100,0\n"):
            with self.assertRaises(ValueError):
                rank_pc_csv(raw)

    def test_runner_only_profile_mode(self):
        from replay_ee_graphics_profile import validate_vu1_profile_mode
        program = {"profiled_attempts": 0, "profiled_pairs": 0, "compiled_exclusive_ns": 0}
        worker = {"compiled_attempted_pairs": 0, "compiled_exclusive_ns": 0,
                  "xgkick_exclusive_ns": 0}
        report = {"vu1_aot": {"program_profiles": [program]}, "vu1_worker": worker}
        self.assertEqual(validate_vu1_profile_mode(report, False), [program])
        with self.assertRaisesRegex(ValueError, "no profiled VU1"):
            validate_vu1_profile_mode(report, True)
        for key in program:
            program[key] = 1
            with self.assertRaisesRegex(ValueError, "unexpected VU1 program"):
                validate_vu1_profile_mode(report, False)
            program[key] = 0
        for key in worker:
            worker[key] = 1
            with self.assertRaisesRegex(ValueError, "unexpected VU1 worker"):
                validate_vu1_profile_mode(report, False)
            worker[key] = 0
        program["profiled_attempts"] = 1
        self.assertEqual(validate_vu1_profile_mode(report, True), [program])

    def test_squashed_r5900_source_identity(self):
        from vu1_register_pilot import (VALIDATED_R5900_COMMITS, VALIDATED_R5900_TREE,
                                       validate_r5900_source_identity, validated_r5900_source)
        from unittest.mock import patch
        for pin in VALIDATED_R5900_COMMITS:
            for expected in VALIDATED_R5900_COMMITS:
                validate_r5900_source_identity(pin, VALIDATED_R5900_TREE, expected)
            with self.assertRaises(ValueError):
                validate_r5900_source_identity(pin, "different-tree", pin)
            with self.assertRaises(ValueError):
                validate_r5900_source_identity(pin, VALIDATED_R5900_TREE, "unknown")
        with self.assertRaises(ValueError):
            validate_r5900_source_identity("unknown", VALIDATED_R5900_TREE,
                                           next(iter(VALIDATED_R5900_COMMITS)))
        with patch("vu1_register_pilot.subprocess.check_output",
                   side_effect=["44eeb851100d987bcabbc1104440b863a2155814\n", VALIDATED_R5900_TREE + "\n"]), \
                patch("vu1_register_pilot.subprocess.run") as check_clean:
            self.assertEqual(validated_r5900_source(Path("r5900")), "44eeb851100d987bcabbc1104440b863a2155814")
            check_clean.assert_called_once_with(
                ["git", "-C", "r5900", "diff", "--quiet", "HEAD", "--"], check=True)


if __name__ == "__main__":
    unittest.main()
