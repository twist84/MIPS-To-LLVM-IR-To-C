"""Profile coverage and matched cold-object reuse accounting."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from ee_ir_pgo import exercised_guest_modules, profile_use_entries, validate_thinlto_records


from vu1_ir_pgo import profile_program_symbols, training_link_config, symbol_evidence, vu1_build_plan


from ee_host_guest_pgo import combined_order, require_full_pgo_inventory, async_reference_evidence, async_group_result, scheduling_policies, scheduling_order


class FullGuestPgoTest(unittest.TestCase):
    def test_observation_confirmation(self):
        from ee_host_guest_pgo import observation_order, native_overlap_diagnostic
        order = observation_order()
        self.assertEqual(len(order), 12)
        self.assertEqual(len({folder for _, _, folder, _ in order}), 12)
        for group in (1, 2, 3):
            self.assertEqual({(variant, diagnostic) for g, variant, _, diagnostic in order if g == group},
                             {("baseline", "none"), ("control", "none"), ("candidate", "none")})
        self.assertEqual({(variant, diagnostic) for g, variant, _, diagnostic in order if g == 0},
                         {("baseline", "ee"), ("candidate", "ee"), ("candidate", "overlap")})
        zero = {key: 0 for key in ("ee_native_overlap_wall_ns", "ee_native_overlap_intervals",
                                   "ee_native_pending_boundaries", "ee_native_completed_at_entry",
                                   "ee_native_completed_at_exit")}
        self.assertEqual(native_overlap_diagnostic(dict(zero, native_overlap_profile=True)), zero)
        # Real P30 case: two jobs complete at exit after submission by native MMIO.
        inside = dict(zero, ee_native_overlap_wall_ns=7100, ee_native_overlap_intervals=4,
                      ee_native_completed_at_exit=2)
        self.assertEqual(native_overlap_diagnostic(dict(inside, native_overlap_profile=True)), inside)
        with self.assertRaises(ValueError):
            native_overlap_diagnostic(dict(zero, native_overlap_profile=True, ee_native_completed_at_entry=1))

    def test_worker_attribution(self):
        from ee_host_guest_pgo import worker_attribution_order, worker_profile_diagnostic
        order = worker_attribution_order()
        self.assertEqual(len(order), 4)
        self.assertEqual(len({folder for _, _, folder in order}), 4)
        for policy in ("observation-join", "first-service-join"):
            self.assertEqual({variant for name, variant, _ in order if name == policy},
                             {"baseline", "candidate"})
        worker = {"compiled_attempted_pairs": 10, "attempted_pairs": 11,
                  "compiled_exclusive_ns": 5, "xgkick_exclusive_ns": 2, "worker_execution_ns": 8}
        self.assertEqual(worker_profile_diagnostic(worker), 10)
        with self.assertRaises(ValueError):
            worker_profile_diagnostic(dict(worker, compiled_attempted_pairs=12))
        with self.assertRaises(ValueError):
            worker_profile_diagnostic(dict(worker, compiled_exclusive_ns=8))

    def test_scheduling_isolation(self):
        policies = scheduling_policies()
        base = policies["field-batch-off"]
        self.assertEqual(len(policies), 5)
        self.assertEqual(base["PS2_GS_ASYNC"], "1")
        self.assertEqual(base["PS2_VU1_JOIN_AT_FIELD"], "1")
        self.assertEqual(base["PS2_VIF1_BATCH_VU1_LAUNCHES"], "0")
        for name in ("observation-join", "first-service-join"):
            self.assertEqual(set(policies[name]), set(base))
            self.assertEqual(sum(value != base[key] for key, value in policies[name].items()), 1)
        for name, parent in (("observation-gs-sync", "observation-join"),
                             ("deterministic", "first-service-join")):
            self.assertEqual(policies[name], dict(policies[parent], PS2_GS_ASYNC="0"))
        for policy in policies.values():
            self.assertEqual(policy["PS2_VU1_JOIN_AT_FIELD"], "1")
            self.assertEqual(policy["PS2_VIF1_BATCH_VU1_LAUNCHES"], "0")
            self.assertFalse(policy["PS2_VU1_DETERMINISTIC_JOIN"] ==
                             policy["PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN"] == "1")
        order = scheduling_order()
        self.assertEqual(len(order), 10)
        self.assertEqual(len({folder for _, _, folder in order}), 10)
        for policy in policies:
            self.assertEqual({variant for name, variant, _ in order if name == policy},
                             {"baseline", "candidate"})

    def test_async_reference_gates(self):
        reference = {"image_sha256": "same", "final_fields": 2509, "pad_polls": 2446,
                     "scripted_polls": 582, "script_steps": 43, "vif1_starts": 382637,
                     "native_pairs": 446587399}
        self.assertTrue(async_reference_evidence(reference, reference)["reference_work_match"])
        changed = dict(reference, final_fields=2510, image_sha256="other")
        self.assertFalse(async_reference_evidence(changed, reference)["reference_image_match"])
        self.assertFalse(async_reference_evidence(changed, reference)["reference_work_match"])
        window = {"guest_fields_per_second": 40, "presents_per_second": 40}
        row = dict(reference, **async_reference_evidence(reference, reference),
                   wall_seconds=40, host_core={"ee_cpu_100ns": 20, "vu1_cpu_100ns": 10,
                                               "process_cpu_100ns": 30},
                   window=window, final_dispatch_window=window)
        self.assertTrue(async_group_result([row, row], row)["performance_comparable"])
        self.assertFalse(async_group_result([row, row], dict(row, reference_image_match=False))[
                         "performance_comparable"])
        self.assertFalse(async_group_result([row, row], dict(row, vif1_starts=382638))[
                         "performance_comparable"])

    def test_combined_host_ee_schedule(self):
        order = combined_order()
        self.assertEqual(len(order), 15)
        self.assertEqual(len({folder for _, _, folder in order}), 15)
        for group in (1, 2, 3):
            self.assertEqual({variant for g, variant, _ in order if g == group},
                             {"baseline", "control", "host_pgo", "ee_pgo", "candidate"})

    def test_combined_host_ee_full_inventory(self):
        data = {"full_inventory": True,
                "builds": {"control": {"selected_objects": {"a": {}, "b": {}}},
                           "use": {"selected_objects": {"a": {}}, "unchanged_objects": 1,
                                   "unchanged_object_source": "matched-clang-control"}},
                "profile_coverage": {"exercised_module_names": ["a"], "instrumented_modules": 2,
                                     "exercised_modules": 1, "unexercised_modules": 1}}
        self.assertEqual(require_full_pgo_inventory(data, ["a", "b"]), (2, 1))
        with self.assertRaises(ValueError):
            require_full_pgo_inventory(data, ["a", "c"])
        data["builds"]["use"]["unchanged_object_source"] = "production-o5"
        with self.assertRaises(ValueError):
            require_full_pgo_inventory(data, ["a", "b"])

    def test_vu1_profile_identity_and_link_isolation(self):
        self.assertEqual(profile_program_symbols(2),
                         {"program_0.ll": "ee_vu1_program_0", "program_1.ll": "ee_vu1_program_1"})
        with self.assertRaises(ValueError):
            profile_program_symbols(0)
        base = ["cmake", "-DEE_HOST_RUNTIME_PGO=OFF", "-DCMAKE_EXE_LINKER_FLAGS=-foo"]
        self.assertEqual(training_link_config(base), [
            "cmake", "-DEE_HOST_RUNTIME_PGO=OFF", "-DCMAKE_EXE_LINKER_FLAGS=-foo -fprofile-generate"])
        with self.assertRaises(ValueError):
            training_link_config(["-DCMAKE_CXX_FLAGS=-fprofile-generate"])

    def test_vu1_source_abi_vs_native_symbols(self):
        abi = {"ee_vu1_program_14", "ee_vu1_aot_info_14", "ee_vu1_aot_code_14"}
        original = abi | {"__real@3f800000", "__xmm@0000000000000000"}
        defined = abi | {"__real@40000000"}
        result = symbol_evidence(abi, original, defined, defined | {"__profc_guest"}, "generate")
        self.assertTrue(result["accepted"])
        self.assertEqual(result["removed_native_symbols"], sorted(original - abi))
        self.assertEqual(result["added_native_symbols"], ["__real@40000000"])
        self.assertTrue(symbol_evidence(abi, original, defined, defined, "use")["accepted"])
        self.assertFalse(symbol_evidence(abi, original, defined - {"ee_vu1_program_14"},
                                         defined, "generate")["accepted"])
        self.assertFalse(symbol_evidence(abi, original, defined | {"ee_vu1_program_15"},
                                         defined, "generate")["accepted"])
        self.assertFalse(symbol_evidence(abi, original, defined,
                                         defined | {"__profc_guest"}, "use")["accepted"])

    def test_vu1_thinlto_cold_reuse(self):
        exercised = {"program_0.ll"}
        for mode in ("control", "generate", "thinlto", "use", "use-thinlto"):
            self.assertIsNone(vu1_build_plan(mode, "program_0.ll", exercised))
        self.assertEqual(vu1_build_plan("use", "program_1.ll", exercised), "control")
        self.assertEqual(vu1_build_plan("use-thinlto", "program_1.ll", exercised), "thinlto")
        self.assertIsNone(vu1_build_plan("thinlto", "program_1.ll", exercised))

    def test_counts(self):
        raw = (b"Counters:\r\n  guest_a:\r\n    Hash: 0x1\r\n"
               b"    Counters: 2\r\n    Block counts: [0, 7]\r\n"
               b"  helper:\r\n    Block counts: [100]\r\n"
               b"  guest_b:\r\n    Block counts: [0, 0]\r\n")
        symbols = {"a.ll": "guest_a", "b.ll": "guest_b"}
        self.assertEqual(exercised_guest_modules(raw, symbols), ["a.ll"])
        with self.assertRaises(ValueError):
            exercised_guest_modules(raw, dict(symbols, c="guest_c"))
        with self.assertRaises(ValueError):
            exercised_guest_modules(raw + b"  guest_a:\n    Block counts: [1]\n", symbols)
        with self.assertRaises(ValueError):
            exercised_guest_modules(raw.replace(b"[0, 7]", b"[bad]"), symbols)

    def test_thinlto_reuse_identity(self):
        records = {"a.ll": {"ir_sha256": "a"}}
        symbols = {"a.ll": ["guest_a"]}
        row = {"object": "a.ll.o", "experimental_ir_pgo": "thinlto",
               "ir_sha256": "a", "defined_symbols": ["guest_a"]}
        validate_thinlto_records(records, {"a.ll": row}, symbols)
        for change in ({"ir_sha256": "b"}, {"object": "../a.ll.o"},
                       {"experimental_ir_pgo": "use"}, {"defined_symbols": ["other"]}):
            with self.assertRaises(ValueError):
                validate_thinlto_records(records, {"a.ll": dict(row, **change)}, symbols)
        with self.assertRaises(ValueError):
            validate_thinlto_records(records, {}, symbols)

    def test_cold_reuse(self):
        original = {"a": {"object": "old-a.o"}, "b": {"object": "old-b.o"}}
        control = {"a": {"object": "new-a.o", "sha256": "a"},
                   "b": {"object": "new-b.o", "sha256": "b"}}
        replacement = {"a": {"object": "pgo-a.o", "sha256": "c"}}
        root = Path("control").resolve()
        self.assertEqual(profile_use_entries(original, control, replacement, root),
                         [replacement["a"], dict(control["b"], object=str(root / "new-b.o"))])
        with self.assertRaises(ValueError):
            profile_use_entries(original, {"a": control["a"]}, replacement, root)


if __name__ == "__main__":
    unittest.main()
