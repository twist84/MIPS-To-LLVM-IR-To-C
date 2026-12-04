#!/usr/bin/env python3
"""Check experimental axes without proprietary inputs or a host GPU."""
from pathlib import Path
import hashlib
import json
import tempfile
from unittest.mock import patch
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
from replay_relaxed_runtime import (compare, matrix, validate_retained_pair, runtime_pair,
                                    p5_matrix, iop_quantum_evidence)


class RelaxedMatrixTest(unittest.TestCase):
    def test_ee_late_codegen_mixed_policies(self):
        import replay_ee_late_codegen_mixed as mixed
        self.assertEqual(set(mixed.owner_policy("control-O3", mixed.OWNERS).values()), {"control-O3"})
        self.assertEqual(set(mixed.owner_policy("O2", mixed.OWNERS).values()), {"O2"})
        policy = mixed.owner_policy("mixed-main-O3", mixed.OWNERS)
        self.assertEqual({o for o, flag in policy.items() if flag == "control-O3"}, {0x001102b0})
        policy = mixed.owner_policy("secondary-O2", mixed.OWNERS)
        self.assertEqual({o for o, flag in policy.items() if flag == "O2"}, {0x001106a0})
        with self.assertRaises(ValueError):
            mixed.owner_policy("O2", mixed.OWNERS[:-1])
        with self.assertRaises(ValueError):
            mixed.owner_policy("Oz", mixed.OWNERS)
        rows = list(mixed.matrix([{"entry": 1}, {"entry": 2}], 4, mixed.ARMS))
        self.assertEqual(len(rows), 32)
        for entry in (1, 2):
            self.assertEqual({arm for _, arm, c in rows if c["entry"] == entry}, set(mixed.ARMS))

    def test_ee_late_codegen_policies(self):
        import replay_ee_late_codegen as codegen
        self.assertEqual(codegen.ARMS, ("control-O3", "O2", "Os", "Oz", "O3-no-vector"))
        for arm in codegen.ARMS:
            self.assertEqual(codegen.compile_flags(arm)[:4],
                             ["-target", "x86_64-pc-windows-msvc",
                              "-Wno-override-module", "-march=znver2"])
            self.assertEqual(sum(flag in ("-O2", "-O3", "-Os", "-Oz")
                                 for flag in codegen.compile_flags(arm)), 1)
        self.assertEqual(codegen.compile_flags("O3-no-vector")[4:],
                         ["-O3", "-fno-vectorize", "-fno-slp-vectorize"])
        with self.assertRaises(KeyError):
            codegen.compile_flags("fast-math")
        rows = list(codegen.matrix([{"entry": 1}, {"entry": 2}], 3, codegen.ARMS))
        self.assertEqual(len(rows), 30)
        for round_id in (1, 2, 3):
            for entry in (1, 2):
                self.assertEqual({arm for r, arm, c in rows if r == round_id and c["entry"] == entry},
                                 set(codegen.ARMS))

    def test_ee_late_ir_forwarding_and_barriers(self):
        import ee_late_ir_layout as passes
        source = """define i32 @ee_fn_001102b0(ptr %cpu, ptr %rt) {
entry:
  %cond = icmp eq ptr %rt, null
  br i1 %cond, label %left, label %right
left:
  %a = getelementptr %ee_cpu_state, ptr %cpu, i32 0, i32 0, i32 4, i32 0
  store i64 1, ptr %a
  br label %join
right:
  %b = getelementptr %ee_cpu_state, ptr %cpu, i32 0, i32 0, i32 4, i32 0
  store i64 2, ptr %b
  br label %join
join:
  %c = getelementptr %ee_cpu_state, ptr %cpu, i32 0, i32 0, i32 4, i32 0
  %v = load i64, ptr %c
  %n = trunc i64 %v to i32
  ret i32 %n
}
"""
        actual, counts = passes.forward(source, 0x001102b0)
        self.assertEqual(counts["phis"], 1)
        self.assertNotIn("%v = load", actual)
        self.assertIn("phi i64 [ 1, %left ], [ 2, %right ]", actual)
        self.assertEqual(actual.count("store i64"), 2)
        without_phi, _ = passes.forward(source, 0x001102b0, merge_phi=False)
        self.assertIn("%v = load", without_phi)
        for barrier in ("call void @callback(ptr %rt)", "store i64 0, ptr %rt"):
            modified = source.replace("  %v = load", "  " + barrier + "\n  %v = load")
            actual, _ = passes.forward(modified, 0x001102b0)
            self.assertIn("%v = load", actual)
        # Independent entry or a backedge invalidates incoming facts.
        bypass = source.replace("label %left, label %right", "label %left, label %join")
        self.assertIn("%v = load", passes.forward(bypass, 0x001102b0)[0])
        loop = source.replace("ret i32 %n", "br label %join")
        self.assertIn("%v = load", passes.forward(loop, 0x001102b0)[0])

    def test_ee_late_ir_branch_layout(self):
        import ee_late_ir_layout as passes
        source = """define i32 @ee_fn_001102b0(ptr %cpu, ptr %rt) {
entry:
  br i1 %cond, label %memory_alignment_fault_7, label %memory_alignment_ok_7
memory_alignment_fault_7:
  ret i32 1
memory_alignment_ok_7:
  br i1 %cond, label %fastmem_word_direct_8, label %fastmem_word_slow_8
fastmem_word_direct_8:
  ret i32 0
fastmem_word_slow_8:
  br i1 %cond, label %bb_0x1, label %bb_0x2
bb_0x1:
  ret i32 8
bb_0x2:
  ret i32 3
}
"""
        quiet, stats = passes.layout(source, 0x001102b0)
        self.assertEqual(stats, {"quiet": 1, "slow_memory": 0})
        slow, stats = passes.layout(source, 0x001102b0, slow_memory=True)
        self.assertEqual(stats, {"quiet": 1, "slow_memory": 1})
        self.assertEqual(quiet.count(", !prof"), 1)
        self.assertEqual(slow.count(", !prof"), 2)
        self.assertIn("label %bb_0x1, label %bb_0x2\n", slow)
        self.assertEqual(slow.count("ret i32"), source.count("ret i32"))
        raw = b"\x64\x86" + bytes(30)
        self.assertTrue(passes.identical_coff(raw, raw[:4] + b"abcd" + raw[8:]))
        self.assertFalse(passes.identical_coff(raw, raw[:-1] + b"X"))
        self.assertFalse(passes.identical_coff(b"not an object", b"not an object"))

    def test_ee_gpr_canonicalization(self):
        import ee_gpr_canonical as canonical
        source = """define i32 @ee_fn_001102b0(ptr %cpu, ptr %rt) {
entry:
  br label %loop
loop:
  %a = getelementptr %ee_cpu_state, ptr %cpu, i32 0, i32 0, i32 4, i32 0
  %aa = load i64, ptr %a
  call void @callback(ptr %rt)
  %b = getelementptr %ee_cpu_state, ptr %cpu, i32 0, i32 0, i32 4, i32 0
  store i64 %aa, ptr %b
  ret i32 8
}
"""
        actual, counts = canonical.canonicalize(source, 0x001102b0)
        self.assertEqual(counts, {"original_geps": 2, "canonical_geps": 1})
        self.assertEqual(actual.count("getelementptr"), 1)
        self.assertIn("entry:\n  %p33_gpr_4_0 = getelementptr", actual)
        self.assertIn("%aa = load i64, ptr %p33_gpr_4_0\n  call void @callback(ptr %rt)\n"
                      "  store i64 %aa, ptr %p33_gpr_4_0", actual)
        self.assertIn("ret i32 8", actual)
        with self.assertRaises(ValueError):
            canonical.canonicalize(source, 0x001106a0)
        with self.assertRaises(ValueError):
            canonical.canonicalize(actual, 0x001102b0)

    def test_p31_archive_identity(self):
        import ee_replay_targets as targets
        self.assertEqual(targets.P31_SHA,
                         "d172baa5182e104e64b21d480013ee536655bced9193feb6e6e6d7c154ca11d3")
        self.assertEqual(len(bytes.fromhex(targets.P31_SHA)), 32)

    def test_committed_event_yield_snapshot_guard(self):
        import ee_replay_targets as targets
        before = dict.fromkeys(targets.RUNTIME_FIELDS, 0)
        before.update(event_budget_yield_enabled=1, event_budget_slot_deadline=100,
                      reference_instruction_slots=90, scheduler_source=2, scheduler_cycle=200)
        after = dict(before, reference_instruction_slots=103)
        self.assertTrue(targets.valid_event_boundary(before, after))
        for change in ({"reference_instruction_slots": 99}, {"event_budget_yield_enabled": 0},
                       {"event_budget_slot_deadline": 101}, {"scheduler_cycle": 201},
                       {"scheduler_yields": 1}, {"scheduler_perf_capabilities": 1},
                       {"timing_observer_failed": 1}, {"idle_probe_state": 1},
                       {"fastmem_word_size": 32}):
            self.assertFalse(targets.valid_event_boundary(before, dict(after, **change)))
        self.assertFalse(targets.valid_event_boundary(dict(before, reference_instruction_slots=100), after))

    def test_late_replay_has_distinct_bounded_targets(self):
        import ee_replay_targets as targets
        self.assertEqual(len(targets.LATE_TARGETS), 8)
        self.assertEqual(len({entry for entry, _ in targets.LATE_TARGETS}), 8)
        self.assertEqual(len({owner for _, owner in targets.LATE_TARGETS}), 5)
        self.assertEqual(targets.LATE_CAPACITY, 32768)
        self.assertEqual((targets.LATE_FIRST, targets.LATE_LAST), (35000000, 39500000))
        self.assertIn((0x00110304, 0x001102B0), targets.LATE_TARGETS)
        self.assertTrue(set(targets.LATE_TARGETS).isdisjoint(targets.TARGETS))

    def test_p30_static_hot_owner_selection_and_ir(self):
        import replay_ee_hot_owner_source as hot
        ranked = [{"owner": i, "module": f"{i}.ll",
                   "mean_remaining_ns": 100 - i,
                   "non_idle_instructions": [i, i]} for i in range(1, 31)]
        selected = hot.select_targets(ranked)
        self.assertEqual(len(selected), 30)
        self.assertEqual(selected[0]["remaining_rank"], 1)
        self.assertEqual(selected[20]["work_rank"], 1)
        source = (
            "define internal void @helper() {\nentry:\n  ret void\n}\n"
            "define i32 @ee_fn_00001000(ptr %cpu, ptr %rt) {\nentry:\n"
            "  ; 0x1000: addiu\n"
            "  %p = getelementptr %ee_cpu_state, ptr %cpu, i32 0, i32 0, i32 2, i32 0\n"
            "  %v = load i64, ptr %p\n"
            "  store i64 %v, ptr %p\n"
            "  call void @helper()\n  ret i32 0\n}\n")
        row = hot.inspect_ir(source, "ee_fn_00001000")
        self.assertEqual(row["gpr_direct_loads"], 1)
        self.assertEqual(row["gpr_direct_stores"], 1)
        self.assertEqual(row["gpr_accesses"], [{"register": 2, "lane": 0, "loads": 1, "stores": 1}])
        self.assertEqual(row["direct_calls"], {"helper": 1})
        self.assertEqual(row["guest_opcode_comments"], {"addiu": 1})
        with self.assertRaises(ValueError):
            hot.inspect_ir(source, "missing")

    def test_late_ee_profile_owner_accounting(self):
        import tempfile
        import ee_late_profile as profile
        metadata = {"function_count": 2, "functions": [
            {"vaddr": "0x1000", "ir_path": "first.ll", "block_pcs": ["0x1000", "0x1004"]},
            {"vaddr": "0x2000", "ir_path": "second.ll", "block_pcs": ["0x1004", "0x2000"]}]}
        owners = profile.owner_index(metadata)
        self.assertEqual(owners[0x1004], (0x1000, "first.ll"))
        header = "EE profile: 3 entry PCs, 40 guest instructions (ranked by inclusive native boundary time; compilation excluded) idle_charged=9 nested_profile=0 nested_ns=0 native_ns=600\n"
        data = (",".join(profile.HEADER) + "\n"
                "0x1000,1,1,20,9,300,0\n"
                "0x1004,1,1,10,0,200,0\n"
                "0x3000,1,1,10,0,100,0\n")
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "profile.csv"
            path.write_text(data, encoding="ascii")
            parsed = profile.parse_profile(path, header, owners, 1, 3)
            self.assertEqual(parsed["non_idle_instructions"], 31)
            self.assertEqual(parsed["unresolved_native_ns"], 100)
            self.assertEqual(parsed["owners"][0]["native_boundary_ns"], 500)
            import copy
            aggregate = profile.aggregate([parsed, copy.deepcopy(parsed)])
            self.assertEqual(aggregate[0]["mean_native_ns"], 500)
            nested_data = data.replace(",300,0", ",300,250").replace(",200,0", ",200,50")
            nested_header = header.replace("nested_profile=0 nested_ns=0", "nested_profile=1 nested_ns=300")
            path.write_text(nested_data, encoding="ascii")
            nested = profile.parse_profile(path, nested_header, owners, 1, 3, nested_enabled=True)
            self.assertEqual(nested["count_identity"], parsed["count_identity"])
            ranked = profile.aggregate([nested, copy.deepcopy(nested)])
            self.assertEqual(ranked[0]["mean_nested_ns"], 300)
            self.assertEqual(ranked[0]["mean_remaining_ns"], 200)
            path.write_text(nested_data.replace(",300,250", ",300,350"), encoding="ascii")
            with self.assertRaises(ValueError):
                profile.parse_profile(path, nested_header, owners, 1, 3, nested_enabled=True)
            for bad in (data.replace("0x3000", "0x1004"),
                        data.replace(",20,9,", ",20,99,"),
                        data.replace(",300,0", ",301,0")):
                path.write_text(bad, encoding="ascii")
                with self.assertRaises(ValueError):
                    profile.parse_profile(path, header, owners, 1, 3)

    def test_ee_count_inline_preserves_helper_body(self):
        import replay_ee_count_inline as experiment
        source = ("define internal void @ee_count_guest_instruction(ptr %rt, i32 %pc, i32 %opcode) {\n"
                  "entry:\n  ret void\n}\n"
                  "define void @caller(ptr %rt) {\n"
                  "  call void @ee_count_guest_instruction(ptr %rt, i32 4, i32 0)\n"
                  "  ret void\n}\n")
        changed = experiment.transform(source)
        self.assertEqual(changed.replace(" alwaysinline", "", 1), source)
        self.assertEqual(changed.count("alwaysinline"), 1)
        for invalid in (changed, source + source,
                        source.replace("call void @ee_count_guest_instruction", "call void @other")):
            with self.assertRaises(ValueError):
                experiment.transform(invalid)

    def test_ee_count_inline_rotation(self):
        import replay_ee_count_inline as experiment
        cases = [{"entry": i} for i in range(8)]
        rows = list(experiment.matrix(cases, 3))
        self.assertEqual(len(rows), 72)
        for case in cases:
            first = [next(arm for repeat, arm, c in rows if repeat == round_no and c == case)
                     for round_no in (1, 2, 3)]
            self.assertEqual(set(first), set(experiment.ARMS))

    def test_ee_retail_entry_overlay_coverage(self):
        import ee_retail_entries as entries
        from ee_replay_targets import TARGETS
        marker = "EE independent entries: 8 validated patched entry/owner pairs\n"
        rows = "".join(f"EE independent entry: pc={pc:08x} owner={owner:08x} invocations=7\n"
                       for pc, owner in TARGETS)
        result = entries.coverage(marker + rows, "inline")
        self.assertEqual(len(result), 8)
        self.assertEqual(sum(r["invocations"] for r in result.values()), 56)
        self.assertEqual(entries.coverage("", "retail"), {})
        for bad in (rows, marker + rows.replace("invocations=7", "invocations=0", 1),
                    marker + rows + rows.splitlines()[0] + "\n"):
            with self.assertRaises(ValueError):
                entries.coverage(bad, "control-O3")
        with self.assertRaises(ValueError):
            entries.coverage(marker + rows, "retail")
        self.assertEqual(entries.flags(Path("overlays"), "retail"), {})
        self.assertIn("PS2_EE_INDEPENDENT_LIBRARY", entries.flags(Path("overlays"), "inline"))
        matrix = list(entries.rotated())
        self.assertEqual(len(matrix), 9)
        self.assertEqual({arm for round_no, arm in matrix if round_no == 1},
                         set(entries.ARMS))

    def test_ee_entry_timing_receipt(self):
        import replay_ee_entry_timing as timing
        case = {"entry": 0x00178de8, "owner": 0x00178de8, "events": 5}
        header = ",".join(timing.offline.COLUMNS)
        values = [case["entry"], case["owner"], 5, 0] + [1] * 9
        prefix = header + "\n" + ",".join(map(str, values)) + "\n"
        prefix += ",".join(timing.TIMING_COLUMNS) + "\n"
        data = (prefix + "0,100,20\n1,200,20\n2,300,30\n").encode("ascii")
        row = timing.parse_measurement(data, case, 3)
        self.assertTrue(row["all_repetitions_exact"])
        self.assertEqual(row["resolve_invoke_ns_median"], 200)
        self.assertEqual(row["empty_clock_ns_median"], 20)
        for bad in (data.replace(b"1,200,20", b"0,200,20"),
                    data.replace(b"1,200,20", b"1,-200,20"),
                    data.replace(b"2,300,30\n", b"")):
            with self.assertRaises(ValueError):
                timing.parse_measurement(bad, case, 3)

    def test_ee_entry_timing_rotation(self):
        import replay_ee_entry_timing as timing
        cases = [{"entry": i} for i in range(8)]
        matrix = list(timing.matrix(cases, 3))
        self.assertEqual(len(matrix), 72)
        for case in cases:
            order = [[arm for r, arm, c in matrix if r == repeat and c == case]
                     for repeat in range(1, 4)]
            self.assertEqual({row[0] for row in order}, set(timing.ARMS))
            self.assertTrue(all(set(row) == set(timing.ARMS) for row in order))

    def test_ee_independent_entries(self):
        import ee_independent_entries as entries
        source = """%ee_cpu_state = type { i32, i32, i32, i32, i32, i32, i32 }
define i32 @ee_fn_00001000(ptr %cpu, ptr %rt) {
entry:
  %t0 = getelementptr %ee_cpu_state, ptr %cpu, i32 0, i32 6
  %t1 = load i32, ptr %t0
  switch i32 %t1, label %dispatch_unknown [
    i32 4096, label %bb_0x1000
    i32 0, label %bb_0x1000
    i32 4100, label %bb_0x1004
  ]
dispatch_unknown:
  ret i32 3
bb_0x1000:
  ret i32 0
bb_0x1004:
  ret i32 2
}
"""
        for policy, attribute in (("shared", "noinline"), ("inline", "alwaysinline")):
            changed = entries.transform(source, 0x1000, [0x1000, 0x1004], policy)
            self.assertIn(f"i32 %selector) {attribute}", changed)
            self.assertEqual(changed.count("bb_0x1004:"), 1)
            self.assertEqual(changed.count("switch i32 %selector"), 1)
            self.assertIn("i32 0, label %bb_0x1000", changed)
            self.assertIn("define i32 @ee_fn_00001000(ptr %cpu, ptr %rt)", changed)
            self.assertIn("icmp eq i32 %pc, 4100", changed)
            self.assertIn("@ee_fn_00001000_entry_body(ptr %cpu, ptr %rt, i32 4100)", changed)
            self.assertEqual(changed.count("tail call i32 @ee_fn_00001000(ptr %cpu, ptr %rt)"), 2)
        with self.assertRaisesRegex(ValueError, "missing entry case"):
            entries.transform(source, 0x1000, [0x1008], "shared")
        with self.assertRaisesRegex(ValueError, "SSA escapes"):
            entries.transform(source.replace("ret i32 2", "ret i32 %t1"),
                              0x1000, [0x1004], "inline")
        with self.assertRaisesRegex(ValueError, "owner symbol"):
            entries.transform(source, 0x1004, [0x1004], "inline")

    def test_ee_independent_resolver_keeps_canonical_fallback(self):
        import ee_independent_entries as entries
        source = """extern "C" EE_GAME_EXPORT ee::t_ee_translated_entry ee_game_resolve_entry(
    std::uint32_t guest_pc)
{
    return ee::ee_resolve_dispatch_entry(g_dispatch_table, g_index, guest_pc);
}
extern "C" EE_GAME_EXPORT std::uint32_t ee_game_resolve_owner(
    std::uint32_t guest_pc, ee::t_ee_translated_entry entry)
{
    return ee::ee_resolve_dispatch_owner_vaddr(g_dispatch_table, g_index, guest_pc, entry);
}
"""
        changed = entries.dispatch_source(source, [(0x1004, 0x1000)])
        self.assertIn("ordinary == &ee_fn_00001000", changed)
        self.assertIn("return &ee_independent_00001004;", changed)
        self.assertIn("return ordinary;", changed)
        self.assertIn("guest_pc == 0x00001004u && entry == &ee_independent_00001004", changed)
        self.assertIn("entry = &ee_fn_00001000;", changed)
        with self.assertRaisesRegex(ValueError, "resolve body differs"):
            entries.dispatch_source(source.replace("return ee::ee_resolve_dispatch_entry", "return nullptr; //"),
                                    [(0x1004, 0x1000)])

    def test_ee_offline_fixture_receipt(self):
        import replay_ee_offline as offline
        import subprocess
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            case = {"entry": 0x00178de8, "owner": 0x00178de8,
                    "reason": 0, "events": 5}
            header = ",".join(offline.COLUMNS) + "\n"
            values = [case["entry"], case["owner"], 5, 0] + [1] * 9
            output = (header + ",".join(map(str, values)) + "\n").encode("ascii")
            completed = subprocess.CompletedProcess([], 0, stdout=output, stderr=b"")
            with patch.object(offline.subprocess, "run", return_value=completed):
                row = offline.run_fixture(root / "fixture", root / "library",
                                          root / "case", case, root / "probe")
                self.assertEqual(row["exact"], 1)
                self.assertEqual((root / "probe.stdout").read_bytes(), output)
            values[3] = 1
            bad = subprocess.CompletedProcess([], 0,
                stdout=(header + ",".join(map(str, values)) + "\n").encode("ascii"),
                stderr=b"")
            with patch.object(offline.subprocess, "run", return_value=bad):
                with self.assertRaisesRegex(ValueError, "offline replay differs"):
                    offline.run_fixture(root / "fixture", root / "library",
                                        root / "case", case, root / "probe")

    def test_ee_isolated_target_selection(self):
        import ee_replay_targets as targets
        rows = []
        for entry, owner in targets.TARGETS:
            rows.append({"entry": entry, "source_owner": owner, "source_library": 2,
                         "destination": entry, "target_owner": owner, "target_library": 2,
                         "type": 2, "rs": 31, "count": 3})
        chosen = targets.select(rows)
        self.assertEqual(len(chosen["targets"]), 8)
        self.assertFalse(chosen["chaining_allowed"])
        self.assertEqual(chosen["internal_destination_samples"], 15)
        with self.assertRaisesRegex(ValueError, "lacks bidirectional evidence"):
            targets.select(rows[:-1])

    def test_ee_isolated_snapshot_delta(self):
        import ee_replay_targets as targets
        import struct
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            entry, owner = targets.TARGETS[0]
            destination = 0x001bd58c
            for name, pc in (("cpu-before.bin", entry), ("cpu-after.bin", destination)):
                data = bytearray(1472)
                struct.pack_into("<I", data, 548, pc)
                (folder / name).write_bytes(data)
            for phase in ("before", "after"):
                (folder / f"vu0-{phase}.bin").write_bytes(bytes(8800))
                (folder / f"tlb-{phase}.bin").write_bytes(bytes(960))
                (folder / f"scratch-{phase}.bin").write_bytes(bytes(16384))
                runtime = [0] * len(targets.RUNTIME_FIELDS)
                runtime[2] = 100 + (phase == "after")
                (folder / f"runtime-{phase}.bin").write_bytes(
                    struct.pack(f"<{len(runtime)}Q", *runtime))
            with (folder / "ram-before.bin").open("wb") as out:
                out.truncate(targets.RAM_SIZE)
            changed = bytes([7]) * targets.PAGE_SIZE
            delta = struct.pack("<I", 2) + changed
            (folder / "ram-after-delta.bin").write_bytes(delta)
            (folder / "trace.csv").write_text(
                f"attempt,slot,pc,opcode,kind,service\n101,1,{entry},0,0,0\n",
                encoding="ascii")
            row = {"entry": entry, "owner": owner, "pc": destination, "events": 1,
                   "reason": 0}
            result = targets.validate_case(folder, row)
            self.assertEqual(result["changed_ram_pages"], 1)
            (folder / "ram-after-delta.bin").write_bytes(delta + delta)
            with self.assertRaisesRegex(ValueError, "duplicated or out of range"):
                targets.validate_case(folder, row)

    def test_ee_feedback_receipt(self):
        import ee_transfer_replay as feedback
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "feedback.csv"
            header = "ee_transfer_feedback_v1,1,5,1,1,5,5,2,1,2,0,0,1,1,1\n"
            columns = ",".join(feedback.HEADER) + "\n"
            row = "00001000,1,00001000,00001000,03e00008,00002000,2,00002000,2,31,255,0,3,1,2\n"
            path.write_text(header + columns + row, encoding="ascii")
            result = feedback.parse_feedback(path, 1, 5, 1)
            self.assertEqual(result["classified"], 2)
            self.assertEqual(result["known_source_owner"], 2)
            self.assertEqual(result["known_target_owner"], 2)
            self.assertEqual(result["top_transfers"][0]["opcode"], 0x03e00008)
            for invalid in (header + columns + row + row,
                            header.replace(",5,2,1,2,", ",5,3,1,2,") + columns + row,
                            header + columns + row.replace(",31,255,", ",32,255,"),
                            header + columns + row.replace(",2,00002000,", ",0,00002000,")):
                path.write_text(invalid, encoding="ascii")
                with self.assertRaises(ValueError):
                    feedback.parse_feedback(path, 1, 5, 1)

    def test_ee_feedback_inventory_restoration(self):
        import ee_transfer_replay as feedback
        import zipfile
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            base = root / "base"
            (base / "ir").mkdir(parents=True)
            names = [name for i in feedback.INDICES
                     for name in (f"program_{i}.obj", f"ir/program_{i}.ll")]
            for name in names:
                (base / name).write_bytes(name.encode())
            (base / "vu1-objects.cmake").write_bytes(b"manifest")
            inventory = feedback.hashes(base)
            expected = dict(inventory)
            archive_path = root / "p20.zip"
            with zipfile.ZipFile(archive_path, "w") as archive:
                for name in names:
                    data = (base / name).read_bytes()
                    if "program_44." not in name:
                        data += b"candidate"
                    expected[name] = hashlib.sha256(data).hexdigest()
                    archive.writestr("inventory-" + feedback.EXACT + "/" + name, data)
            receipt = {"native_inventory": inventory, "native_shortcut": {
                "candidates": {feedback.EXACT: {"inventory_sha256": expected}}}}
            out = root / "out"
            out.mkdir()
            folder, actual = feedback.restore(archive_path, receipt, base, inventory, out)
            self.assertEqual(actual, expected)
            self.assertEqual(feedback.hashes(folder), expected)
            self.assertEqual(feedback.hashes(base), inventory)
            (base / "vu1-objects.cmake").write_bytes(b"tampered")
            with self.assertRaisesRegex(ValueError, "base native inventory"):
                feedback.restore(archive_path, receipt, base, inventory, out)

    def test_order_and_isolation(self):
        rows = list(matrix())
        self.assertEqual(len(rows), 20)
        for group in ("scheduler", "presentation", "locked"):
            arms = [[(name, window, speed, flags) for g, r, name, window, speed, flags in rows
                     if g == group and r == repeat] for repeat in (1, 2)]
            self.assertEqual(arms[0], list(reversed(arms[1])))
            self.assertEqual(arms[0][0][3], {})
        for group, _, name, window, speed, flags in rows:
            if group == "scheduler":
                self.assertFalse(window)
                self.assertEqual(speed, 0)
                self.assertNotIn("PS2_GS_PRESENT_INTERVAL", flags)
            if name == "backoff32":
                self.assertEqual(flags["PS2_VU1_BACKGROUND_POLL_BACKOFF"], "32")
                self.assertNotIn("PS2_VU1_BACKGROUND_POLL_STRIDE", flags)
                self.assertEqual(flags["PS2_VIF1_DETERMINISTIC_BATCH"], "0")
            if name == "adaptive":
                self.assertTrue(window)
                self.assertEqual(speed, 100)

    def test_retained_pair_is_bound_to_accepted_receipt(self):
        pub = runtime_pair.pub
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp).resolve()
            original = b"original"
            projected = b"patched"
            projection = {
                "original_elf": {"sha256": hashlib.sha256(original).hexdigest()},
                "projected_elf": {"sha256": hashlib.sha256(projected).hexdigest()},
                "writes": [{"address": "0x00100000", "old_word": "0x12345678",
                            "new_word": "0x00000000", "timing": 1,
                            "executable": True, "status": "file_backed"}],
            }
            target = {"target_triple": "fixture"}
            link = {"sources": {"old.cpp": "old"}, "toolchain": {"id": "fixture"},
                    "linker": "same", "publisher": "same"}
            inputs = {"game": "game", "projection": projection, "target": target,
                      "opt": 0, "link": link, "preparer": "historical"}
            key = runtime_pair.digest_json(inputs)
            pair = root / ("runtime-pair-" + key[:24])
            pair.mkdir()
            for name in runtime_pair.FILES:
                path = pair / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes({"original.elf": original, "patched.elf": projected,
                                  runtime_pair.PLAN: runtime_pair.plan_bytes(projection)}
                                 .get(name, b"fixture"))
            receipt = pair / "runtime-pair.json"
            record = {"schema": runtime_pair.SCHEMA, "complete": True,
                      "runtime_launch_allowed": False, "key": key, "inputs": inputs,
                      "files": {name: pub.digest(pair, name) for name in runtime_pair.FILES}}
            receipt.write_text(json.dumps(record), encoding="utf-8")
            accepted = {"authentication": {"pair": key,
                         "pair_receipt_sha256": pub.digest(pair, receipt.name)}}
            current = dict(link, sources={"old.cpp": "new", "new.cpp": "new"})
            with patch.object(pub, "authenticate_projection", return_value=("game", projection)), \
                    patch.object(pub, "native_identity", return_value=target), \
                    patch.object(pub, "link_identity", return_value=current), \
                    patch.object(runtime_pair, "validate_link") as verify_link:
                self.assertEqual(validate_retained_pair(pair, root / "elf", root, accepted), record)
                self.assertEqual(verify_link.call_count, 2)
                # Ordinary validation must still reject the old source map.
                with self.assertRaises(ValueError):
                    runtime_pair.validate_pair(pair, root / "elf", root, runtime=True)
                with patch.object(pub, "link_identity", return_value=dict(current, linker="changed")):
                    with self.assertRaisesRegex(ValueError, "tooling or toolchain"):
                        validate_retained_pair(pair, root / "elf", root, accepted)
                archived_auth = dict(accepted["authentication"], runner_sha256="old-runner")
                with patch.object(pub, "link_identity", side_effect=AssertionError("must not inspect current link tools")):
                    self.assertEqual(validate_retained_pair(pair, root / "elf", root, accepted,
                                     archived_auth=archived_auth), record)
                    with self.assertRaisesRegex(ValueError, "archived P20 pair provenance"):
                        validate_retained_pair(pair, root / "elf", root, accepted,
                                               archived_auth=dict(archived_auth, pair="wrong"))
                    (pair / "original.elf").write_bytes(b"tampered")
                    with self.assertRaisesRegex(ValueError, "file or plan"):
                        validate_retained_pair(pair, root / "elf", root, accepted,
                                               archived_auth=archived_auth)
                    (pair / "original.elf").write_bytes(original)
                (pair / "original.elf").write_bytes(b"tampered")
                with self.assertRaisesRegex(ValueError, "file or plan"):
                    validate_retained_pair(pair, root / "elf", root, accepted)
                (pair / "original.elf").write_bytes(original)
                receipt.write_text(json.dumps(record) + "\n", encoding="utf-8")
                with self.assertRaisesRegex(ValueError, "receipt differs"):
                    validate_retained_pair(pair, root / "elf", root, accepted)

    def test_p5_matrix(self):
        rows = list(p5_matrix())
        self.assertEqual(len(rows), 8)
        first = [row[2:] for row in rows if row[1] == 1]
        second = [row[2:] for row in rows if row[1] == 2]
        self.assertEqual(first, list(reversed(second)))
        self.assertEqual([flags.get("PS2_IOP_IDLE_SERVICE_QUANTUM", "1")
                          for _, _, _, flags in first], ["1", "8", "32", "64"])
        self.assertTrue(all(window and speed == 0 and
                            flags["PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN"] == "0"
                            for _, window, speed, flags in first))
        log = ("IOP idle service quantum: 8\n"
               "IOP idle quantum totals: deferred=50 max_deferred_debt=7 terminal_debt=0\n")
        self.assertEqual(iop_quantum_evidence(log, 8)["deferred"], 50)
        with self.assertRaises(ValueError):
            iop_quantum_evidence(log.replace("terminal_debt=0", "terminal_debt=1"), 8)
        with self.assertRaises(ValueError):
            iop_quantum_evidence(log.replace("max_deferred_debt=7", "max_deferred_debt=8"), 8)

    def test_p6_coff_reproduction_timestamp_only(self):
        import struct
        import vu1_fmac_outline as outline
        retained = struct.pack("<HHIIIHH", 0x8664, 1, 123, 0, 0, 0, 0) + b"section and code"
        expected = hashlib.sha256(retained).hexdigest()
        rebuilt = retained[:4] + struct.pack("<I", 456) + retained[8:]
        result = outline.coff_reproduction(retained, rebuilt, expected)
        self.assertEqual(result["restored_sha256"], expected)
        self.assertEqual(result["retained_timestamp"], 123)
        self.assertEqual(result["rebuilt_timestamp"], 456)
        self.assertTrue(result["timestamp_only_difference"])
        self.assertFalse(outline.coff_reproduction(retained, retained, expected)["timestamp_only_difference"])
        with self.assertRaisesRegex(ValueError, "outside COFF timestamp"):
            outline.coff_reproduction(retained, rebuilt[:-1] + b"X", expected)
        with self.assertRaisesRegex(ValueError, "outside COFF timestamp"):
            outline.coff_reproduction(retained, rebuilt + b"\x00", expected)
        with self.assertRaisesRegex(ValueError, "identity differs"):
            outline.coff_reproduction(rebuilt, retained, expected)
        with self.assertRaisesRegex(ValueError, "standard AMD64 COFF"):
            outline.coff_reproduction(retained, b"\x00" + rebuilt[1:], expected)

    def test_p6_outline_reversible_and_isolated(self):
        import vu1_fmac_outline as outline
        fixture = ("define internal i32 @vu_fmac4(i32 %op, i32 %a) alwaysinline {\n"
                   "entry:\n  %result = add i32 %op, %a\n  ret i32 %result\n}\n"
                   "define i32 @caller() {\nentry:\n" +
                   "".join(f"  %r{op}_{i} = call i32 @vu_fmac4(i32 {op}, i32 1)\n"
                           for op, count in outline.OPS.items() for i in range(count)) +
                   "  ret i32 0\n}\n")
        for arm, ops in outline.ARMS.items():
            changed = outline.outline(fixture, ops)
            for op in outline.OPS:
                self.assertEqual(changed.count(f"@vu_fmac4_op{op}("),
                                 outline.OPS[op] + 1 if op in ops else 0)
            self.assertIn("define internal i32 @vu_fmac4(i32 %op, i32 %a) alwaysinline", changed)
            self.assertIn("define i32 @caller()", changed)
        with self.assertRaises(ValueError):
            outline.outline(fixture.replace("@vu_fmac4(i32 3,", "@vu_fmac4(i32 %dynamic,", 1), (3,))
        with self.assertRaises(ValueError):
            outline.transform(fixture.encode(), "outline-all")
        rows = list(outline.matrix(list(outline.ARMS)))
        self.assertEqual(len(rows), 8)
        self.assertEqual([x[2] for x in rows[:4]], list(reversed([x[2] for x in rows[4:]])))
        self.assertTrue(all(x[3] and x[4] == 0 and x[5]["PS2_IOP_IDLE_SERVICE_QUANTUM"] == "1"
                            for x in rows))
        self.assertEqual(outline.assembly_metrics(
            "ee_vu1_program_52:\n.seh_stackalloc 16\n\tmovq\t(%rsp), %rax # Reload\n# -- End function\n")
            ["stack_bytes"], 16)

    def test_p7_phase_matrix_and_coverage(self):
        import spu2_phase_experiment as phase
        arms = ["spu2-block-clock", "spu2-phase-clock"]
        rows = list(phase.matrix(arms))
        self.assertEqual(len(rows), 6)
        self.assertEqual([r[2] for r in rows[:3]], list(reversed([r[2] for r in rows[3:]])))
        for _, _, arm, window, speed, flags in rows:
            self.assertTrue(window)
            self.assertEqual(speed, 0)
            self.assertEqual(flags["PS2_IOP_IDLE_SERVICE_QUANTUM"], "1")
            self.assertEqual(flags["PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN"], "0")
            self.assertEqual(flags["PS2_SPU2_PHASE_CLOCK"], str(int(arm == arms[1])))
            self.assertEqual(flags["PS2_SPU2_CLOCK_FAST_PATH"], str(int(arm == arms[0])))
            self.assertNotIn("PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN", phase.flags(arm, False))
        base = "IOP SPU2 clock fast path: enabled=0 advances=0\n"
        self.assertEqual(phase.coverage(base, "field-join")["phase_advances"], 0)
        self.assertEqual(phase.coverage(base + "IOP SPU2 phase clock: enabled=1 advances=123\n",
                                       arms[1])["phase_advances"], 123)
        self.assertEqual(phase.coverage("IOP SPU2 clock fast path: enabled=1 advances=12\n",
                                       arms[0])["block_advances"], 12)
        with self.assertRaises(ValueError):
            phase.coverage(base, arms[1])
        with self.assertRaises(ValueError):
            phase.coverage(base + "IOP SPU2 phase clock: enabled=1 advances=0\n", arms[1])
        with self.assertRaises(ValueError):
            list(phase.matrix(["field-join"]))

    def test_p8_host_target_config_and_matrix(self):
        import host_target_experiment as target
        generic = ["cmake", "-B", "new", "-DCMAKE_CXX_FLAGS_RELEASE=-O3 -DNDEBUG",
                   "-DCMAKE_C_FLAGS_RELEASE=-O3 -DNDEBUG"]
        self.assertEqual(target.build_config(generic, "field-join"), generic)
        for arm, flag in (("host-tune", "-mtune=znver2"), ("host-zen2", "-march=znver2")):
            result = target.build_config(generic, arm)
            self.assertEqual(result[3], generic[3] + " " + flag)
            self.assertEqual(result[:3] + result[4:], generic[:3] + generic[4:])
        with self.assertRaises(ValueError):
            target.build_config(generic + ["-DCMAKE_CXX_FLAGS=-march=native"], "host-zen2")
        prior = {"build_commands": {"use": [["cmake", "-B", "old", *generic[3:],
                     "-DEE_HOST_RUNTIME_PGO=USE", "-DEE_HOST_RUNTIME_PGO_DATA=profile"]]}}
        target.verify_config(generic, prior)
        with self.assertRaises(ValueError):
            target.verify_config(generic + ["-DOTHER=ON"], prior)
        rows = list(target.matrix(["host-tune", "host-zen2"]))
        self.assertEqual(len(rows), 6)
        self.assertEqual([r[2] for r in rows[:3]], list(reversed([r[2] for r in rows[3:]])))
        self.assertTrue(all(r[5] == rows[0][5] for r in rows))
        log = "\n".join("clang++ -O3 -flto=thin -fprofile-instr-use=p "
                        "-Werror=profile-instr-out-of-date -march=znver2 -c " + name
                        for name in ("ee_game_runner_main.cpp", "iop_kernel.cpp"))
        self.assertEqual(len(target.build_evidence(log, "host-zen2")), 2)
        with self.assertRaises(ValueError):
            target.build_evidence(log, "host-tune")
        with self.assertRaises(ValueError):
            target.build_evidence(log.splitlines()[0], "host-zen2")

    def test_p9_host_fp_isolation(self):
        import host_target_experiment as target
        generic = ["cmake", "-DCMAKE_CXX_FLAGS_RELEASE=-O3 -DNDEBUG"]
        for arm, flag in target.P9_ARMS.items():
            expected = generic[1] + (" " + flag if flag else "")
            self.assertEqual(target.build_config(generic, arm, True), [generic[0], expected])
            log = "\n".join("clang++ -O3 -flto=thin -fprofile-instr-use=p "
                            "-Werror=profile-instr-out-of-date " + flag + " -c " + name
                            for name in ("ee_game_runner_main.cpp", "iop_kernel.cpp"))
            self.assertEqual(len(target.build_evidence(log, arm, True)), 2)
            with self.assertRaises(ValueError):
                target.build_evidence(log.replace(" -c ", " -ffast-math -c "), arm, True)
        with self.assertRaises(ValueError):
            target.build_config(generic + ["-DCMAKE_CXX_FLAGS=-ffp-contract=fast"], "zen2-no-contract", True)
        rows = list(target.matrix(["zen2-no-contract", "zen2-no-fma"], True))
        self.assertEqual(len(rows), 6)
        self.assertTrue(all(r[0] == "host-fp" for r in rows))
        self.assertEqual([r[2] for r in rows[:3]], list(reversed([r[2] for r in rows[3:]])))
        with self.assertRaises(ValueError):
            list(target.matrix(["host-zen2"], True))

    def test_p10_retained_host_validation(self):
        import replay_relaxed_host_validation as p10
        rows = list(p10.matrix())
        self.assertEqual(len(rows), 16)
        throughput = [r for r in rows if r[0] == "throughput"]
        self.assertEqual(len(throughput), 8)
        self.assertEqual([r[2] for r in throughput],
                         ["field-join", "zen2-no-fma", "zen2-no-fma", "field-join"] * 2)
        for suite, repeat, arm, speed, dump, flags in rows:
            self.assertEqual(flags["PS2_HOST_AUDIO"], str(int(suite == "locked-audio")))
            self.assertEqual(flags["PS2_SPEED_PERCENT"], str(speed))
            self.assertEqual(flags["PS2_GS_PRESENT_INTERVAL"], "1")
            self.assertEqual(flags["PS2_VU1_JOIN_AT_FIELD"], "1")
            self.assertEqual(flags["PS2_SPU2_PHASE_CLOCK"], "0")
            self.assertEqual(flags["PS2_IOP_IDLE_SERVICE_QUANTUM"], "1")
            self.assertEqual(dump, 120 if suite.endswith("captures") else 0)
            self.assertEqual("PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN" in flags,
                             suite != "deterministic-captures")
        self.assertEqual(p10.expected_capture_fields(2508), set(range(1, 2509, 120)))
        self.assertEqual(len(p10.expected_capture_fields(2508)), 21)
        self.assertEqual(p10.expected_capture_fields(0), set())
        comparison = {"common": 21, "exact": 21, "control_only": [], "candidate_only": []}
        self.assertTrue(p10.exact_frames(comparison))
        self.assertFalse(p10.exact_frames(dict(comparison, common=0, exact=0)))
        self.assertFalse(p10.exact_frames(dict(comparison, exact=20)))
        self.assertFalse(p10.exact_frames(dict(comparison, candidate_only=[2520])))
        self.assertTrue(p10.full_present({"fields": 2508, "presentation": {
            "window_present_succeeded": 2508, "skipped_window_fields": 0}}))
        self.assertFalse(p10.full_present({"fields": 2508, "presentation": {
            "window_present_succeeded": 2507, "skipped_window_fields": 1}}))
        samples = [{"suite": "throughput", "arm": arm, "late": {"guest_fields_per_second": rate},
                    "wall_seconds": 30.0 if arm == "field-join" else 29.0}
                   for arm, rates in (("field-join", [42, 43, 42, 43]),
                                      ("zen2-no-fma", [44, 44, 45, 44])) for rate in rates]
        self.assertTrue(p10.throughput_summary(samples)["all_candidate_rates_above_control"])
        with self.assertRaises(ValueError):
            p10.throughput_summary(samples[:-1])

    def test_p11_host_opt_isolation(self):
        import host_opt_experiment as opt
        base = ["cmake", "-DCMAKE_CXX_FLAGS_RELEASE=-O3 -DNDEBUG", "-DCMAKE_C_FLAGS_RELEASE=-O3 -DNDEBUG"]
        for arm, flag in opt.ARMS.items():
            self.assertEqual(opt.config(base, arm), [base[0],
                "-DCMAKE_CXX_FLAGS_RELEASE=" + flag + " -DNDEBUG -march=znver2 -mno-fma", base[2]])
            log = "\n".join("clang++ " + flag + " -march=znver2 -mno-fma -flto=thin "
                            "-fprofile-instr-use=p -Werror=profile-instr-out-of-date -c " + name
                            for name in ("ee_game_runner_main.cpp", "iop_kernel.cpp"))
            self.assertEqual(len(opt.compile_evidence(log, arm)), 2)
            with self.assertRaises(ValueError):
                opt.compile_evidence(log.replace(" -c ", " -O0 -c "), arm)
            with self.assertRaises(ValueError):
                opt.compile_evidence(log.replace("-mno-fma", "-mfma"), arm)
        rows = list(opt.matrix(["host-o2", "host-os"]))
        self.assertEqual(len(rows), 6)
        self.assertEqual([r[2] for r in rows[:3]], list(reversed([r[2] for r in rows[3:]])))
        self.assertTrue(all(r[5] == rows[0][5] and r[3] and r[4] == 0 for r in rows))

    def test_p12_native_mul_matrix(self):
        import native_mul_experiment as shortcut
        rows = list(shortcut.matrix([shortcut.ARM]))
        self.assertEqual(len(rows), 8)
        self.assertEqual([r[2] for r in rows], ["field-join", shortcut.ARM, shortcut.ARM, "field-join"] * 2)
        self.assertTrue(all(r[0] == "vu1-native-mul" and r[3] and r[4] == 0 and
                            r[5]["PS2_IOP_IDLE_SERVICE_QUANTUM"] == "1" for r in rows))
        with self.assertRaises(ValueError):
            list(shortcut.matrix(["unknown"]))
        combined = list(shortcut.matrix([shortcut.ARM, shortcut.ADD_ARM], True))
        self.assertEqual(len(combined), 12)
        self.assertTrue(all(r[0] == "vu1-native-add" for r in combined))
        for repeat in range(1, 5):
            self.assertEqual({r[2] for r in combined if r[1] == repeat},
                             {"field-join", shortcut.ARM, shortcut.ADD_ARM})

    def test_p14_wide_mul_matrix_and_caller_detection(self):
        import native_mul_experiment as shortcut
        from unittest.mock import patch
        rows = list(shortcut.matrix([shortcut.ARM, shortcut.WIDE_ARM], wide=True))
        self.assertEqual(len(rows), 12)
        self.assertTrue(all(row[0] == "vu1-native-wide" and row[3] and row[4] == 0 for row in rows))
        for repeat in range(1, 5):
            self.assertEqual({row[2] for row in rows if row[1] == repeat},
                             {"field-join", shortcut.ARM, shortcut.WIDE_ARM})
        with self.assertRaises(ValueError):
            list(shortcut.matrix([shortcut.ADD_ARM], wide=True))
        with patch.object(shortcut, "transform", return_value="rewritten") as transform:
            self.assertIsNone(shortcut.wide_ir("define @vu_mul4("))
            transform.assert_not_called()
            source = "define @vu_mul4(\ncall @vu_mul4("
            self.assertEqual(shortcut.wide_ir(source), "rewritten")
            transform.assert_called_once_with(source)

    def test_p20_static_round_trip_and_export_rejection(self):
        import vu1_final_retail as final
        from vu1_isolated_replay import dynamic_ir
        source = ("define dso_local hidden ptr @ee_vu1_aot_info_52() { ret ptr null }\n"
                  "define dso_local hidden ptr @ee_vu1_aot_code_52() { ret ptr null }\n"
                  "define dso_local hidden i32 @ee_vu1_program_52(ptr noalias %vi) { ret i32 0 }\n")
        isolated = dynamic_ir(source, 52, "accurate", True)
        self.assertEqual(final.static_ir(isolated, 52), source)
        self.assertEqual(final.static_ir(isolated.replace("\n", "\r\n"), 52), source)
        for invalid in (isolated.replace("dllexport", "hidden"),
                        isolated.replace("@ee_vu1_aot_code(", "@other("),
                        isolated + isolated,
                        isolated + "declare i32 @ee_vu1_program(ptr)\n"):
            with self.assertRaises(ValueError):
                final.static_ir(invalid, 52)

    def test_p20_balanced_policy_matrix(self):
        import vu1_final_retail as final
        self.assertEqual(set(final.EXACT_POLICIES), set(final.APPROX_POLICIES))
        self.assertEqual(final.EXACT_POLICIES[44], "accurate")
        self.assertEqual(final.APPROX_POLICIES[46], "flags-local-noalias-arithmetic")
        self.assertEqual(sum("noalias" in p for p in final.APPROX_POLICIES.values()), 1)
        rows = list(final.matrix([final.EXACT, final.APPROX]))
        self.assertEqual(len(rows), 9)
        names = ["field-join", final.EXACT, final.APPROX]
        for round_ in range(3):
            self.assertEqual([row[2] for row in rows if row[1] == round_ + 1],
                             names[round_:] + names[:round_])
        self.assertTrue(all(row[0] == "vu1-final-retail" and row[3] and row[4] == 0 and
                            row[5] == rows[0][5] for row in rows))
        for invalid in ([], [final.EXACT], [final.EXACT, final.EXACT, final.APPROX], ["unknown"]):
            with self.assertRaises(ValueError):
                list(final.matrix(invalid))

    def test_p20_native_coverage_requires_all_exact_code_identities(self):
        import vu1_final_retail as final
        profiles = [{"pc": pc, "code_fnv1a64": code, "library_index": index,
                     "native_pairs": 1, "native_runs": 1}
                    for (pc, code), index in final.TARGETS.items()]
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            path = folder / "report.json"
            path.write_text(json.dumps({"vu1_aot": {"program_profiles": profiles}}), encoding="utf-8")
            self.assertEqual(final.coverage(folder), profiles)
            for field, value in (("native_pairs", 0), ("native_runs", 0), ("code_fnv1a64", "0" * 16),
                                 ("library_index", -1)):
                changed = [dict(profiles[0], **{field: value}), *profiles[1:]]
                path.write_text(json.dumps({"vu1_aot": {"program_profiles": changed}}), encoding="utf-8")
                with self.assertRaises(ValueError):
                    final.coverage(folder)

    def test_differences_are_evidence(self):
        control = {"trace": {"samples": 1}, "raw_sha256": "a",
                   "fields": 60, "instruction_attempts": 100, "activation": "x"}
        row = dict(control, raw_sha256="b", fields=59, instruction_attempts=98)
        result = compare(row, {"pc": 2}, control, {"pc": 1})
        self.assertFalse(result["guest_report_match"])
        self.assertFalse(result["raw_image_match"])
        self.assertTrue(result["trace_match"])
        self.assertEqual(result["fields_delta"], -1)


if __name__ == "__main__":
    unittest.main()
