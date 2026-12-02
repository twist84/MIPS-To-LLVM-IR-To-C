#!/usr/bin/env python3
"""P32: rebuild only the host runner and attribute deterministic VIF1 joins.

The P31 reference and P19 corrected inventory are authenticated before build.
The existing guest DLL and production caches are read-only. Diagnostic runs
must reproduce the exact normalized report, raw trace and framebuffer.
"""
import argparse
import hashlib
import io
import json
import os
import re
from pathlib import Path
import subprocess
import zipfile

from replay_ee_dedup_experiment import replay_environment, run_one, sha, terminal_budget
from replay_ee_graphics_profile import normalize
from run_gameplay_throughput import recording_script, validate_gameplay
from ee_fastmem_evidence import fastmem_environment
from vu1_register_pilot import host_configuration, save_runner

P31_SHA = "32c08061dab20dbaaf83e1472bfe8c2bf0e936e451f65298857e1bf12a4e5a21"
P32_SHA = "941da805bdd97cf14745039821eafd2c664e57bc5a59cc953baf1b4b254d8dc9"
P33_SHA = "c570df219c8b5dd94c07378d5aa2d8168ea37c8b5c180cd3bb39d261d46d8bbf"
P34_SHA = "03388628a5d510c9e64843341b5a217aaf93ac3f03a7aa6d261c8e31f9807f5f"
P35_SHA = "89862109d95e1affc63b200c968b2be6633040cc086a3b682620393f7ab40da9"
P36_SHA = "44b453f18baa5dbdfd14704afe145c8806fae3bacafda34521f98c39400923fd"
P37_SHA = "74b22a39cac1d7460adc0e1cc980f10fa8af5da5e88da39499aff2089d9e680b"
P39_SHA = "09b245976c504f8d1ae3f341d1634f6256ff07660565c7abced6a1d523950c8d"
P40_SHA = "f5a21856bdb6074408730e2dacb1c68ddf20b310b20772ab3628f3043b3c3a22"
P41_SHA = "fcbb5fea69e2cd3c1e3eaf933f00f61406bb19fd521fb533f130588a5b38e1ae"
P42_SHA = "bd6ba3093990d5abb87bb0ad9b7d34e02e120a1cd72cfccce2d31ff607a41e6d"
SOURCES = ("direct", "background", "field", "status_read", "ordered_read",
           "ordered_write", "crt", "dma_write", "path3_launch", "vu0_sync", "cmsar1")
REASONS = ("requested", "dmac17", "dmac18", "intc0", "intc5", "path3_active")
COUNTERS = ("idle_calls", "pending_calls", "requested_waits", "effective_waits",
            "ready_at_entry", "completed", "rejected", "still_pending",
            "controller_wait_ns", "cancelled", "cancel_wait_ns")


def require(condition, message):
    if not condition:
        raise ValueError(message)


def raw_trace(path):
    with path.open("rb") as stream:
        return [line.rstrip(b"\r\n") for line in stream if line.startswith(b"dispatch=")]


def verify_profile(profile, worker):
    require(set(profile) == set(COUNTERS) | {"combinations"}, "unknown join profile schema")
    require(all(type(profile[k]) is int and profile[k] >= 0 for k in COUNTERS),
            "invalid join counters")
    pending = profile["pending_calls"]
    require(pending > 0 and profile["ready_at_entry"] <= pending,
            "no pending join evidence or invalid readiness count")
    require(profile["completed"] + profile["rejected"] + profile["still_pending"] == pending,
            "publication outcomes do not partition pending service calls")
    require(not profile["rejected"] and not profile["cancelled"],
            "unexpected transaction rejection or cancellation")
    require(profile["completed"] > 0, "no completed transactions attributed")
    require(profile["controller_wait_ns"] + profile["cancel_wait_ns"] <= worker["controller_wait_ns"],
            "attributed waits exceed total VIF1 controller wait")
    seen = set()
    counts = {name: 0 for name in REASONS}
    sources = {name: 0 for name in SOURCES}
    wait_by_source = {name: 0 for name in SOURCES}
    total = requested = effective = wait_ns = 0
    for row in profile["combinations"]:
        require(set(row) == {"source", "mask", "calls", "controller_wait_ns"} and
                all(type(v) is int for v in row.values()), "invalid reason combination")
        source, mask, calls, wait = (row[k] for k in ("source", "mask", "calls", "controller_wait_ns"))
        require(0 <= source < len(SOURCES) and 0 <= mask < 64 and calls > 0 and wait >= 0 and
                (source, mask) not in seen, "invalid or duplicate reason combination")
        seen.add((source, mask))
        require(mask or wait == 0, "nonblocking service attributed controller wait")
        total += calls
        requested += calls if mask & 1 else 0
        effective += calls if mask else 0
        wait_ns += wait
        sources[SOURCES[source]] += calls
        wait_by_source[SOURCES[source]] += wait
        for bit, name in enumerate(REASONS):
            if mask & (1 << bit):
                counts[name] += calls
    require((total, requested, effective, wait_ns) ==
            (pending, profile["requested_waits"], profile["effective_waits"], profile["controller_wait_ns"]),
            "reason histogram does not reconcile with pending/effective/requested/wait totals")
    return {"reason_counts_overlapping": counts, "source_counts_exclusive": sources,
            "controller_wait_ns_by_source": wait_by_source,
            "not_ready_at_entry": pending - profile["ready_at_entry"],
            "unattributed_controller_wait_ns": worker["controller_wait_ns"] -
                profile["controller_wait_ns"] - profile["cancel_wait_ns"]}


def verify_dependency(profile, join, worker):
    require(set(profile) == {"buckets"}, "unknown dependency shadow schema")
    keys = {"mask", "calls", "completed", "collected_jobs", "wait_calls", "wait_ns", "max_jobs"}
    totals = dict.fromkeys(("calls", "completed", "collected_jobs", "wait_calls", "wait_ns"), 0)
    seen = set()
    max_jobs = 0
    for row in profile["buckets"]:
        require(set(row) == keys and all(type(v) is int and v >= 0 for v in row.values()),
                "invalid dependency bucket")
        mask = row["mask"]
        require(mask < 64 and mask not in seen and row["calls"] > 0 and
                row["completed"] <= row["calls"] and row["max_jobs"] <= row["collected_jobs"] <=
                row["calls"] * row["max_jobs"], "invalid dependency histogram")
        seen.add(mask)
        for key in totals:
            totals[key] += row[key]
        max_jobs = max(max_jobs, row["max_jobs"])
    require(totals["calls"] == join["pending_calls"] and
            totals["completed"] == join["completed"] and
            totals["wait_ns"] == join["controller_wait_ns"],
            "dependency buckets do not reconcile with join attribution")
    require(totals["collected_jobs"] == worker["collected_jobs"] and
            totals["wait_calls"] == worker["controller_wait_calls"],
            "dependency buckets do not account for all worker collections/waits")
    return dict(totals, max_jobs_per_service=max_jobs)


def authenticate_p32(path, reference, frozen, inventory):
    require(sha(path) == P32_SHA, "P32 archive identity mismatch")
    with zipfile.ZipFile(path) as archive:
        require(archive.testzip() is None, "P32 CRC failure")
        audit = json.loads(archive.read("join-attribution.json"))
        require(audit["error"] is None and audit["observed_equivalence"] is True and
                audit["p31_sha256"] == P31_SHA and audit["inputs"] == frozen and
                audit["inventory_sha256"] == inventory, "P32 receipts differ")
        for name in ("report.json", "stdout.log", "gs-webgpu.ppm"):
            require(archive.read("p22-reference/" + name) == (reference / name).read_bytes(),
                    "P32 archived reference differs: " + name)
        expected = normalize(json.loads((reference / "report.json").read_bytes()))
        trace = raw_trace(reference / "stdout.log")
        image = sha(reference / "gs-webgpu.ppm")
        require([row["name"] for row in audit["runs"]] ==
                ["control-observation", "profile-observation", "profile-first-service"],
                "P32 run inventory differs")
        for row in audit["runs"]:
            prefix = row["name"] + "/"
            raw = archive.read(prefix + "report.json")
            report = json.loads(raw)
            require(hashlib.sha256(raw).hexdigest() == row["report_sha256"] and
                    hashlib.sha256(archive.read(prefix + "gs-webgpu.ppm")).hexdigest() ==
                    row["image_sha256"] == image, "P32 actual report/image differs")
            require([line for line in archive.read(prefix + "stdout.log").splitlines()
                     if line.startswith(b"dispatch=")] == trace, "P32 raw trace differs")
            if row["profile_enabled"]:
                join = report.pop("vif1_join_profile")
                require(join == row["join_profile"], "P32 join report differs")
                verify_profile(join, report["vu1_worker"])
            require(normalize(report) == expected and row["returncode"] == 4 and
                    row["observed_equivalence"], "P32 architectural gate failed")
        observation = audit["runs"][1]["join_profile"]
        require(observation["pending_calls"] == observation["completed"] == 811 and
                observation["combinations"] == [{"source": 1, "mask": 2, "calls": 811,
                    "controller_wait_ns": observation["controller_wait_ns"]}],
                "P32 expected mask-17 attribution missing")
    return {"archive_sha256": P32_SHA, "revalidated_runs": 3}


def authenticate_p33(path, reference, frozen, inventory):
    require(sha(path) == P33_SHA, "P33 archive identity mismatch")
    with zipfile.ZipFile(path) as archive:
        require(archive.testzip() is None, "P33 CRC failure")
        audit = json.loads(archive.read("join-attribution.json"))
        require(audit["schema"] == "ps2-vif1-dependency-shadow-v1" and
                audit["error"] is None and audit["observed_equivalence"] is True and
                audit["p31_sha256"] == P31_SHA and audit["inputs"] == frozen and
                audit["inventory_sha256"] == inventory and
                audit["p32_revalidation"] == {"archive_sha256": P32_SHA, "revalidated_runs": 3},
                "P33 receipts differ")
        for name in ("report.json", "stdout.log", "gs-webgpu.ppm"):
            require(archive.read("p22-reference/" + name) == (reference / name).read_bytes(),
                    "P33 archived reference differs: " + name)
        expected = normalize(json.loads((reference / "report.json").read_bytes()))
        trace = raw_trace(reference / "stdout.log")
        image = sha(reference / "gs-webgpu.ppm")
        require([row["name"] for row in audit["runs"]] ==
                ["control-observation", "shadow-limit8", "shadow-limit32"], "P33 run inventory differs")
        for row in audit["runs"]:
            prefix = row["name"] + "/"
            raw = archive.read(prefix + "report.json")
            report = json.loads(raw)
            require(hashlib.sha256(raw).hexdigest() == row["report_sha256"] and
                    hashlib.sha256(archive.read(prefix + "gs-webgpu.ppm")).hexdigest() ==
                    row["image_sha256"] == image, "P33 actual report/image differs")
            require([line for line in archive.read(prefix + "stdout.log").splitlines()
                     if line.startswith(b"dispatch=")] == trace, "P33 raw trace differs")
            if row["profile_enabled"]:
                join = report.pop("vif1_join_profile")
                dep = report.pop("vif1_dependency_profile")
                require(join == row["join_profile"] and dep == row["dependency_profile"],
                        "P33 profile receipt differs")
                verify_profile(join, report["vu1_worker"])
                verify_dependency(dep, join, report["vu1_worker"])
                require(len(dep["buckets"]) == 1 and dep["buckets"][0]["mask"] == 57 and
                        dep["buckets"][0]["calls"] == 811 and dep["buckets"][0]["max_jobs"] == 614 and
                        row["batch_probe"]["relaxed_eligible"] == 331767, "P33 dependency/batch evidence differs")
            require(normalize(report) == expected and row["returncode"] == 4 and
                    row["observed_equivalence"] and not row["batched_jobs"] and not row["extra_launches"],
                    "P33 architectural gate failed")
    return {"archive_sha256": P33_SHA, "revalidated_runs": 3}


def reconcile_batched_worker(actual, expected, row, limit):
    """Only permit three independently reconciled host transport counter changes."""
    worker = actual["vu1_worker"]
    baseline = expected["vu1_worker"]
    submitted = worker["submitted_jobs"]
    collected = worker["collected_jobs"]
    waits = worker["controller_wait_calls"]
    extras = row["extra_launches"]
    batches = row["batched_jobs"]
    starts = row["vif1_starts"]
    require(all(type(v) is int and v >= 0 for v in
                (submitted, collected, waits, extras, batches, starts)), "invalid batch transport counters")
    require(starts == baseline["submitted_jobs"] == baseline["collected_jobs"] ==
            baseline["controller_wait_calls"] and 0 < batches <= submitted and
            submitted == collected == waits and batches <= extras <= batches * (limit - 1) and
            submitted + extras == starts and submitted < starts,
            "batch transport does not reconcile with exact guest launch count")
    require(not worker["pending"] and not any(worker[k] for k in
            ("rejected_jobs", "discarded_jobs", "host_failures", "controller_poll_calls", "controller_empty_polls")),
            "worker failure, pending work or polling")
    # All architectural fields and attempted/native pairs still compared exactly.
    for key in ("submitted_jobs", "collected_jobs", "controller_wait_calls"):
        worker[key] = baseline[key]
    return {"worker_jobs": submitted, "extra_launches": extras, "batched_jobs": batches,
            "saved_handoffs": starts - submitted, "guest_launches": starts}


def authenticate_p34(path, reference, frozen, inventory):
    require(sha(path) == P34_SHA, "P34 archive identity mismatch")
    with zipfile.ZipFile(path) as archive:
        require(archive.testzip() is None, "P34 CRC failure")
        audit = json.loads(archive.read("join-attribution.json"))
        require(audit["schema"] == "ps2-vif1-deterministic-batch-v1" and
                audit["error"] is None and audit["observed_equivalence"] is True and
                audit["inputs"] == frozen and audit["inventory_sha256"] == inventory and
                audit["p31_sha256"] == P31_SHA and
                audit["p32_revalidation"] == {"archive_sha256": P32_SHA, "revalidated_runs": 3} and
                audit["p33_revalidation"] == {"archive_sha256": P33_SHA, "revalidated_runs": 3},
                "P34 receipts differ")
        for name in ("report.json", "stdout.log", "gs-webgpu.ppm"):
            require(archive.read("p22-reference/" + name) == (reference / name).read_bytes(),
                    "P34 archived reference differs: " + name)
        expected = normalize(json.loads((reference / "report.json").read_bytes()))
        trace = raw_trace(reference / "stdout.log")
        image = sha(reference / "gs-webgpu.ppm")
        require([r["name"] for r in audit["runs"]] ==
                ["control-observation", "batch-limit8", "batch-limit32"], "P34 run inventory differs")
        for row, jobs, limit in zip(audit["runs"], (382637, 83075, 55730), (0, 8, 32)):
            prefix = row["name"] + "/"
            raw = archive.read(prefix + "report.json")
            report = json.loads(raw)
            require(hashlib.sha256(raw).hexdigest() == row["report_sha256"] and
                    hashlib.sha256(archive.read(prefix + "gs-webgpu.ppm")).hexdigest() ==
                    row["image_sha256"] == image, "P34 actual report/image differs")
            require([line for line in archive.read(prefix + "stdout.log").splitlines()
                     if line.startswith(b"dispatch=")] == trace, "P34 raw trace differs")
            require(report["vu1_worker"] == row["worker"] and
                    report["vu1_worker"]["submitted_jobs"] == jobs, "P34 worker receipt differs")
            if limit:
                join = report.pop("vif1_join_profile")
                dep = report.pop("vif1_dependency_profile")
                require(join == row["join_profile"] and dep == row["dependency_profile"],
                        "P34 diagnostic receipt differs")
                verify_profile(join, report["vu1_worker"])
                verify_dependency(dep, join, report["vu1_worker"])
                require(join["completed"] == join["pending_calls"] == 811 and
                        len(dep["buckets"]) == 1 and dep["buckets"][0]["mask"] == 57,
                        "P34 dependency evidence differs")
            actual = normalize(report)
            if limit:
                require(reconcile_batched_worker(actual, expected, row, limit) == row["batch_transport"],
                        "P34 batch transport receipt differs")
            require(actual == expected and row["returncode"] == 4 and row["observed_equivalence"],
                    "P34 architectural gate failed")
    return audit


def batch_comparison_order():
    # Counterbalance candidate order and distribute the duplicate controls.
    orders = (("a", "b8", "a2", "b32"),
              ("b32", "a2", "b8", "a"),
              ("a2", "b32", "a", "b8"))
    return [(group, arm, 8 if arm == "b8" else 32 if arm == "b32" else 0)
            for group, order in enumerate(orders, 1) for arm in order]


def summarize_batch_comparison(rows):
    from statistics import mean
    groups = []
    for group in (1, 2, 3):
        arms = {r["comparison_arm"]: r for r in rows if r["comparison_group"] == group}
        require(set(arms) == {"a", "a2", "b8", "b32"}, "incomplete comparison block")
        metrics = {}
        for key, getter, lower in (
                ("wall_seconds", lambda r: r["wall_seconds"], True),
                ("late_fields_per_second", lambda r: r["window"]["guest_fields_per_second"], False),
                ("final_fields_per_second", lambda r: r["final_dispatch_window"]["guest_fields_per_second"], False)):
            values = {arm: getter(row) for arm, row in arms.items()}
            require(all(v > 0 for v in values.values()), "nonpositive timing")
            baseline = mean([values["a"], values["a2"]])
            variation = abs(values["a"] - values["a2"]) / baseline
            gains = {arm: (baseline / values[arm] - 1 if lower else values[arm] / baseline - 1)
                     for arm in ("b8", "b32")}
            metrics[key] = {"values": values, "baseline": baseline, "aa_variation": variation,
                            "gains": gains, "above_noise": {arm: gain > variation for arm, gain in gains.items()}}
        groups.append({"group": group, "metrics": metrics})
    return {"groups": groups, "all_groups_above_noise": {
        arm: all(g["metrics"][key]["above_noise"][arm] for g in groups
                 for key in ("wall_seconds", "late_fields_per_second", "final_fields_per_second"))
        for arm in ("b8", "b32")},
        "mean_gains": {arm: {key: mean(g["metrics"][key]["gains"][arm] for g in groups)
                             for key in groups[0]["metrics"]} for arm in ("b8", "b32")}}


def authenticate_p35(path, reference, frozen, inventory, p34):
    require(sha(path) == P35_SHA, "P35 archive identity mismatch")
    with zipfile.ZipFile(path) as archive:
        require(archive.testzip() is None, "P35 CRC failure")
        audit = json.loads(archive.read("join-attribution.json"))
        require(audit["schema"] == "ps2-vif1-batch-comparison-v1" and
                audit["error"] is None and audit["observed_equivalence"] is True and
                audit["saved_runner_only"] is True and audit["inputs"] == frozen and
                audit["inventory_sha256"] == inventory and
                audit["runner_sha256"] == p34["runner_sha256"] and
                audit["runner_dependency_sha256"] == p34["runner_dependency_sha256"] and
                audit["p34_revalidation"] == {"archive_sha256": P34_SHA, "revalidated_runs": 3},
                "P35 receipt differs")
        for name in ("report.json", "stdout.log", "gs-webgpu.ppm"):
            require(archive.read("p22-reference/" + name) == (reference / name).read_bytes(),
                    "P35 reference differs: " + name)
        expected = normalize(json.loads((reference / "report.json").read_bytes()))
        trace = raw_trace(reference / "stdout.log")
        image = sha(reference / "gs-webgpu.ppm")
        order = batch_comparison_order()
        require(len(audit["runs"]) == len(order), "P35 run inventory differs")
        for row, (group, arm, limit) in zip(audit["runs"], order):
            name = f"g{group}-{arm}"
            require(row["name"] == name and row["comparison_group"] == group and
                    row["comparison_arm"] == arm and not row["profile_enabled"] and
                    row["returncode"] == 4 and row["observed_equivalence"], "P35 run receipt differs")
            prefix = name + "/"
            raw = archive.read(prefix + "report.json")
            report = json.loads(raw)
            require(hashlib.sha256(raw).hexdigest() == row["report_sha256"] and
                    hashlib.sha256(archive.read(prefix + "gs-webgpu.ppm")).hexdigest() ==
                    row["image_sha256"] == image and report["vu1_worker"] == row["worker"],
                    "P35 report/image/worker receipt differs")
            require([line for line in archive.read(prefix + "stdout.log").splitlines()
                     if line.startswith(b"dispatch=")] == trace, "P35 raw trace differs")
            actual = normalize(report)
            if limit:
                require(reconcile_batched_worker(actual, expected, row, limit) ==
                        row["batch_transport"] == p34["runs"][1 if limit == 8 else 2]["batch_transport"],
                        "P35 transport differs")
            require(actual == expected, "P35 architectural gate failed")
        comparison = summarize_batch_comparison(audit["runs"])
        require(comparison == audit["comparison"] and comparison["all_groups_above_noise"]["b32"],
                "P35 performance gate failed")
    return {"archive_sha256": P35_SHA, "revalidated_runs": 12}


def pgo_comparison_order():
    # A/A2: matched ThinLTO batch32. C/C2: PGO unbatched. B: PGO batch32.
    orders = (("a", "c", "b", "a2", "c2"),
              ("c2", "a2", "b", "c", "a"),
              ("b", "a", "c2", "a2", "c"))
    return [(group, arm, 32 if arm in ("a", "a2", "b") else 0)
            for group, order in enumerate(orders, 1) for arm in order]


def summarize_pgo_comparison(rows):
    from statistics import mean
    require(len(rows) == 15, "incomplete P36 comparison")
    groups = []
    for group in (1, 2, 3):
        block = [r for r in rows if r["comparison_group"] == group]
        arms = {r["comparison_arm"]: r for r in block}
        require(len(block) == 5 and set(arms) == {"a", "a2", "c", "c2", "b"},
                "incomplete or duplicate P36 comparison block")
        metrics = {}
        for key, getter, lower in (
                ("wall_seconds", lambda r: r["wall_seconds"], True),
                ("late_fields_per_second", lambda r: r["window"]["guest_fields_per_second"], False),
                ("final_fields_per_second", lambda r: r["final_dispatch_window"]["guest_fields_per_second"], False)):
            values = {arm: getter(row) for arm, row in arms.items()}
            require(all(v > 0 for v in values.values()), "nonpositive timing")
            evidence = {}
            for label, pair in (("host_pgo", ("a", "a2")), ("batch32", ("c", "c2"))):
                baseline = mean(values[x] for x in pair)
                variation = abs(values[pair[0]] - values[pair[1]]) / baseline
                gain = baseline / values["b"] - 1 if lower else values["b"] / baseline - 1
                evidence[label] = {"baseline": baseline, "aa_variation": variation,
                                   "gain": gain, "above_noise": gain > variation}
            metrics[key] = {"values": values, **evidence}
        groups.append({"group": group, "metrics": metrics})
    return {"groups": groups, "all_groups_above_noise": {
        label: all(g["metrics"][key][label]["above_noise"] for g in groups for key in g["metrics"])
        for label in ("host_pgo", "batch32")},
        "mean_gains": {label: {key: mean(g["metrics"][key][label]["gain"] for g in groups)
                              for key in groups[0]["metrics"]} for label in ("host_pgo", "batch32")}}


def build_matched_pgo(a, root, env, manifest, expected_dependencies, archived,
                      reference, prior, p34, summary):
    source = root / "r5900"
    pin = subprocess.check_output(["git", "-C", str(source), "rev-parse", "HEAD"],
                                  text=True).strip()
    require(pin == "ec08080e13040aad5a8efc68024237551449e44c",
            "P36 requires the validated P34 R5900 pin")
    subprocess.run(["git", "-C", str(source), "diff", "--quiet", "HEAD", "--"], check=True)
    summary["r5900_source_sha"] = pin
    isolated = a.out / "host-build"
    config, _ = host_configuration(root, a.build_dir, isolated)
    config += ["-DCMAKE_INTERPROCEDURAL_OPTIMIZATION=OFF",
               "-DCMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE=OFF",
               "-DEE_HOST_RUNTIME_IPO=ON", "-DEE_VU1_AOT_STATIC_MANIFEST=" + str(manifest)]
    compilers = [arg.split("=", 1)[1] for arg in config if arg.startswith("-DCMAKE_CXX_COMPILER=")]
    require(len(compilers) == 1, "host PGO requires explicit Clang compiler")
    compiler = Path(compilers[0]).resolve()
    profdata = compiler.with_name("llvm-profdata.exe" if os.name == "nt" else "llvm-profdata")
    versions = {name: subprocess.check_output([str(tool), "--version"], env=env,
                stderr=subprocess.STDOUT).decode("utf-8", errors="replace")
                for name, tool in (("clang", compiler), ("llvm-profdata", profdata))}
    numbers = [re.search(r"(?i)\bversion\s+(\d+\.\d+\.\d+)", value) for value in versions.values()]
    require(all(numbers) and numbers[0][1] == numbers[1][1], "Clang/profile tool versions differ")

    def build(mode, profile=None):
        args = [*config, "-DEE_HOST_RUNTIME_PGO=" + mode]
        if profile is not None:
            args.append("-DEE_HOST_RUNTIME_PGO_DATA=" + str(profile))
        for name, command in (("configure", args),
                              ("build", ["cmake", "--build", str(isolated), "--config", "Release",
                                         "--target", "ee_game_runner", "--parallel", str(a.jobs), "--verbose"])):
            log = a.out / ("host-pgo-" + mode.lower() + "-" + name + ".log")
            archived.append(log)
            with log.open("wb") as output:
                subprocess.run(command, env=env, stdout=output, stderr=subprocess.STDOUT, check=True)
        log = (a.out / ("host-pgo-" + mode.lower() + "-build.log")).read_bytes()
        require(b"-flto=thin" in log, "missing host ThinLTO evidence")
        if mode != "OFF":
            marker = ("Host runtime PGO: " + mode + " (Release)").encode()
            flag = b"-fprofile-instr-generate" if mode == "GENERATE" else b"-fprofile-instr-use="
            require(marker in (a.out / ("host-pgo-" + mode.lower() + "-configure.log")).read_bytes()
                    and flag in log, "missing host PGO build evidence")
        if mode != "GENERATE":
            require(b"-fprofile-instr-generate" not in log, "instrumentation leaked into measured runner")
        if mode != "USE":
            require(b"-fprofile-instr-use=" not in log, "unexpected PGO use in control/training build")
        runner = save_runner(isolated, a.out / ("runner-pgo-" + mode.lower()))
        require({x.name: sha(x) for x in runner.parent.glob("*.dll")} == expected_dependencies,
                "host PGO changed shared dependencies")
        return runner

    thin = build("OFF")
    generated = build("GENERATE")
    profile_dir = a.out / "host-pgo-profile"
    profile_dir.mkdir()
    raw = profile_dir / "training.profraw"
    merged = profile_dir / "training.profdata"
    training_env = dict(env, LLVM_PROFILE_FILE=str(raw), PS2_VU1_DETERMINISTIC_JOIN="0",
                        PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN="1",
                        PS2_VIF1_JOIN_PROFILE="0", PS2_VIF1_DETERMINISTIC_BATCH="1",
                        PS2_VIF1_BATCH_VU1_LAUNCHES="1", PS2_VIF1_BATCH_VU1_LIMIT="32",
                        PS2_VIF1_BATCH_VU1_PROBE="0")
    a.runner = generated
    folder = a.out / "host-pgo-training"
    print("P36: deterministic batch32 host PGO training (not measured)", flush=True)
    row = run_one(a, a.ee_library, folder, training_env)
    archived.extend(path for path in folder.iterdir() if path.is_file())
    summary["training"] = row
    require(row["returncode"] == 4 and terminal_budget(folder, a.max_dispatches), "training incomplete")
    row.update(validate_gameplay(folder, row, a.max_dispatches, *prior["requested_fields"],
                                 1, 1, 0, 0, False, 1, 0, 32,
                                 deterministic_join=0, observation_join=1))
    stdout = (folder / "stdout.log").read_bytes().splitlines()
    require(b"VIF1 deterministic batch: 1" in stdout and
            any(line.startswith(b"GS async: enabled") for line in stdout), "training policy differs")
    actual = normalize(json.loads((folder / "report.json").read_bytes()))
    expected = normalize(json.loads((reference / "report.json").read_bytes()))
    row["batch_transport"] = reconcile_batched_worker(actual, expected, row, 32)
    require(row["batch_transport"] == p34["runs"][2]["batch_transport"] and actual == expected and
            raw_trace(folder / "stdout.log") == raw_trace(reference / "stdout.log") and
            sha(folder / "gs-webgpu.ppm") == sha(reference / "gs-webgpu.ppm"),
            "instrumented training failed exact architectural gate")
    row["observed_equivalence"] = True
    require(raw.is_file() and raw.stat().st_size > 0, "host training profile missing")
    archived.append(raw)
    merge_log = a.out / "host-pgo-merge.log"
    archived.append(merge_log)
    with merge_log.open("wb") as log:
        subprocess.run([str(profdata), "merge", "-o", str(merged), str(raw)], env=env,
                       stdout=log, stderr=subprocess.STDOUT, check=True)
    archived.append(merged)
    counts = subprocess.check_output([str(profdata), "show", "--counts", str(merged)],
                                     env=env, stderr=subprocess.STDOUT)
    counts_log = a.out / "host-pgo-profile-counts.log"
    counts_log.write_bytes(counts)
    archived.append(counts_log)
    for pattern in (rb"Total functions:\s*([0-9]+)", rb"Maximum function count:\s*([0-9]+)"):
        match = re.search(pattern, counts)
        require(match is not None and int(match[1]) > 0, "host PGO profile has no counts")
    profile_hashes = {"raw": sha(raw), "merged": sha(merged)}
    trained = build("USE", merged)
    hashes = {label: sha(runner) for label, runner in
              (("thinlto", thin), ("generate", generated), ("pgo", trained))}
    require(len(set(hashes.values())) == 3, "host PGO binaries must differ")
    require(profile_hashes == {"raw": sha(raw), "merged": sha(merged)}, "host profile changed")
    summary["matched_host_pgo"] = {"runner_sha256": hashes, "profile_sha256": profile_hashes,
                                    "tool_versions": versions, "training_excluded": True,
                                    "training_policy": "deterministic-observation-batch32"}
    return thin, trained


def authenticate_p36(path, reference, frozen, inventory, p34):
    require(sha(path) == P36_SHA, "P36 archive identity mismatch")
    with zipfile.ZipFile(path) as archive:
        require(archive.testzip() is None, "P36 CRC failure")
        audit = json.loads(archive.read("join-attribution.json"))
        require(audit["schema"] == "ps2-vif1-combined-batch-pgo-v1" and
                audit["error"] is None and audit["observed_equivalence"] is True and
                audit["inputs"] == frozen and audit["inventory_sha256"] == inventory and
                audit["p35_revalidation"] == {"archive_sha256": P35_SHA, "revalidated_runs": 12},
                "P36 receipt differs")
        for name in ("report.json", "stdout.log", "gs-webgpu.ppm"):
            require(archive.read("p22-reference/" + name) == (reference / name).read_bytes(),
                    "P36 reference differs: " + name)
        expected = normalize(json.loads((reference / "report.json").read_bytes()))
        trace = raw_trace(reference / "stdout.log")
        image = sha(reference / "gs-webgpu.ppm")
        order = pgo_comparison_order()
        require(len(audit["runs"]) == len(order), "P36 run inventory differs")
        hashes = audit["matched_host_pgo"]["runner_sha256"]
        require(len(set(hashes.values())) == 3 and audit["matched_host_pgo"]["training_excluded"],
                "P36 build receipt differs")
        for key, filename in (("raw", "training.profraw"), ("merged", "training.profdata")):
            require(hashlib.sha256(archive.read("host-pgo-profile/" + filename)).hexdigest() ==
                    audit["matched_host_pgo"]["profile_sha256"][key], "P36 profile hash differs")
        records = [("host-pgo-training", audit["training"], 32)]
        for row, (group, arm, limit) in zip(audit["runs"], order):
            name = f"g{group}-{arm}"
            require(row["name"] == name and row["comparison_group"] == group and
                    row["comparison_arm"] == arm and not row["profile_enabled"] and
                    row["runner_sha256"] == hashes["thinlto" if arm in ("a", "a2") else "pgo"],
                    "P36 measured run receipt differs")
            records.append((name, row, limit))
        for name, row, limit in records:
            prefix = name + "/"
            raw = archive.read(prefix + "report.json")
            report = json.loads(raw)
            require(row["returncode"] == 4 and row["observed_equivalence"] and
                    hashlib.sha256(raw).hexdigest() == row["report_sha256"] and
                    hashlib.sha256(archive.read(prefix + "gs-webgpu.ppm")).hexdigest() ==
                    row["image_sha256"] == image and report["vu1_worker"] == row["worker"],
                    "P36 report/image/worker receipt differs")
            require([line for line in archive.read(prefix + "stdout.log").splitlines()
                     if line.startswith(b"dispatch=")] == trace, "P36 raw trace differs")
            actual = normalize(report)
            if limit:
                require(reconcile_batched_worker(actual, expected, row, limit) ==
                        row["batch_transport"] == p34["runs"][2]["batch_transport"],
                        "P36 transport differs")
            require(actual == expected, "P36 architectural gate failed")
        comparison = summarize_pgo_comparison(audit["runs"])
        require(comparison == audit["comparison"] and
                comparison["all_groups_above_noise"]["host_pgo"] and
                not comparison["all_groups_above_noise"]["batch32"],
                "P36 performance receipt differs")
    return audit


def repeat_pgo_batch_order():
    orders = (("a", "b", "a2"), ("b", "a2", "a"), ("a2", "a", "b"))
    return [(group, arm, 32 if arm == "b" else 0)
            for group, order in enumerate(orders, 1) for arm in order]


def summarize_repeat_pgo_batch(rows):
    from statistics import mean
    require(len(rows) == 9, "incomplete P37 comparison")
    groups = []
    for group in (1, 2, 3):
        block = [r for r in rows if r["comparison_group"] == group]
        arms = {r["comparison_arm"]: r for r in block}
        require(len(block) == 3 and set(arms) == {"a", "a2", "b"},
                "incomplete or duplicate P37 comparison block")
        metrics = {}
        for key, getter, lower in (
                ("wall_seconds", lambda r: r["wall_seconds"], True),
                ("late_fields_per_second", lambda r: r["window"]["guest_fields_per_second"], False),
                ("final_fields_per_second", lambda r: r["final_dispatch_window"]["guest_fields_per_second"], False)):
            values = {arm: getter(row) for arm, row in arms.items()}
            require(all(v > 0 for v in values.values()), "nonpositive timing")
            baseline = mean(values[x] for x in ("a", "a2"))
            variation = abs(values["a"] - values["a2"]) / baseline
            gain = baseline / values["b"] - 1 if lower else values["b"] / baseline - 1
            metrics[key] = {"values": values, "baseline": baseline, "aa_variation": variation,
                            "gain": gain, "above_noise": gain > variation}
        groups.append({"group": group, "metrics": metrics})
    return {"groups": groups, "all_groups_above_noise": all(
        m["above_noise"] for g in groups for m in g["metrics"].values()),
        "mean_gains": {key: mean(g["metrics"][key]["gain"] for g in groups)
                       for key in groups[0]["metrics"]}}


def authenticate_p37(path, reference, frozen, inventory, p34, p36):
    require(sha(path) == P37_SHA, "P37 archive identity mismatch")
    with zipfile.ZipFile(path) as archive:
        require(archive.testzip() is None, "P37 CRC failure")
        audit = json.loads(archive.read("join-attribution.json"))
        require(audit["schema"] == "ps2-vif1-repeat-pgo-batch-v1" and
                audit["error"] is None and audit["observed_equivalence"] is True and
                audit["saved_runner_only"] is True and not audit["host_pgo_retrained"] and
                audit["inputs"] == frozen and audit["inventory_sha256"] == inventory and
                audit["runner_sha256"] == p36["matched_host_pgo"]["runner_sha256"]["pgo"] and
                audit["runner_dependency_sha256"] == p36["runner_dependency_sha256"] and
                audit["p36_revalidation"] == {"archive_sha256": P36_SHA, "revalidated_runs": 15,
                                             "training_revalidated": True}, "P37 receipt differs")
        for name in ("report.json", "stdout.log", "gs-webgpu.ppm"):
            require(archive.read("p22-reference/" + name) == (reference / name).read_bytes(),
                    "P37 reference differs: " + name)
        expected = normalize(json.loads((reference / "report.json").read_bytes()))
        trace = raw_trace(reference / "stdout.log")
        image = sha(reference / "gs-webgpu.ppm")
        order = repeat_pgo_batch_order()
        require(len(audit["runs"]) == len(order), "P37 run inventory differs")
        for row, (group, arm, limit) in zip(audit["runs"], order):
            name = f"g{group}-{arm}"
            require(row["name"] == name and row["comparison_group"] == group and
                    row["comparison_arm"] == arm and not row["profile_enabled"] and
                    row["returncode"] == 4 and row["observed_equivalence"] and
                    row["runner_sha256"] == audit["runner_sha256"], "P37 run receipt differs")
            prefix = name + "/"
            raw = archive.read(prefix + "report.json")
            report = json.loads(raw)
            require(hashlib.sha256(raw).hexdigest() == row["report_sha256"] and
                    hashlib.sha256(archive.read(prefix + "gs-webgpu.ppm")).hexdigest() ==
                    row["image_sha256"] == image and report["vu1_worker"] == row["worker"],
                    "P37 report/image/worker receipt differs")
            require([line for line in archive.read(prefix + "stdout.log").splitlines()
                     if line.startswith(b"dispatch=")] == trace, "P37 raw trace differs")
            actual = normalize(report)
            if limit:
                require(reconcile_batched_worker(actual, expected, row, limit) ==
                        row["batch_transport"] == p34["runs"][2]["batch_transport"], "P37 transport differs")
            require(actual == expected, "P37 architectural gate failed")
        comparison = summarize_repeat_pgo_batch(audit["runs"])
        require(comparison == audit["comparison"] and comparison["all_groups_above_noise"],
                "P37 performance receipt differs")
    return {"archive_sha256": P37_SHA, "revalidated_runs": 9}


HOT_COUNTERS = ("profiled_attempts", "profiled_pairs", "compiled_exclusive_ns")


def indexed_programs(aot):
    rows = aot["program_profiles"]
    indexed = {row["library_index"]: row for row in rows}
    require(len(indexed) == len(rows) == aot["programs"] and
            set(indexed) == set(range(len(rows))), "invalid native program inventory")
    for row in rows:
        for key in (*HOT_COUNTERS, "attempts", "attempted_pairs", "native_runs", "native_pairs"):
            require(type(row[key]) is int and row[key] >= 0, "invalid native program counter")
        require(row["profiled_attempts"] == row["attempts"] and
                row["profiled_pairs"] == row["attempted_pairs"] and
                row["attempts"] == row["native_runs"] and
                row["attempted_pairs"] == row["native_pairs"],
                "native profiling coverage or execution differs")
        require(row["profiled_attempts"] > 0 or row["compiled_exclusive_ns"] == 0,
                "unexecuted native program has attributed time")
    return indexed


def rank_hot_programs(report, stderr, limit):
    from ee_host_guest_pgo import worker_profile_diagnostic
    worker = report["vu1_worker"]
    worker_profile_diagnostic(worker)
    require(not report["runtime_profile"]["enabled"] and
            b"[vu1] worker_profile=1" in stderr.splitlines(), "worker-only profiling not confirmed")
    terminal = indexed_programs(report["vu1_aot"])
    require(sum(row["profiled_attempts"] for row in terminal.values()) ==
            report["vu1_aot"]["native_runs"] and
            sum(row["profiled_pairs"] for row in terminal.values()) ==
            report["vu1_aot"]["native_pairs"] == worker["compiled_attempted_pairs"] ==
            worker["attempted_pairs"] and
            sum(row["compiled_exclusive_ns"] for row in terminal.values()) ==
            worker["compiled_exclusive_ns"], "terminal native profile does not reconcile")
    matches = re.findall(
        rb"(?m)^\[vu1\] worker profile snapshot dispatch=(\d+) fields=(\d+) aot=(\{[^\r\n]*\})\r?$",
        stderr)
    require(len(matches) == 2, "missing late worker checkpoints")
    checkpoints = [(int(dispatch), int(fields), indexed_programs(json.loads(payload)))
                   for dispatch, fields, payload in matches]
    for (dispatch, fields, programs), target in zip(checkpoints, (limit - 5000000, limit - 500000)):
        require(target <= dispatch <= target + 65536 and 0 <= fields <= report["gs_fields_started"] and
                set(programs) == set(terminal), "late worker checkpoint differs")
    before, after = checkpoints[0][2], checkpoints[1][2]
    require(checkpoints[0][0] < checkpoints[1][0] and checkpoints[0][1] < checkpoints[1][1],
            "empty late worker window")
    full_rows, late_rows = [], []
    for i, end in terminal.items():
        first, last = before[i], after[i]
        identity = (end["pc"], end["code_fnv1a64"])
        require(all((row["pc"], row["code_fnv1a64"]) == identity for row in (first, last)),
                "native program identity changed")
        require(all(0 <= first[k] <= last[k] <= end[k] for k in HOT_COUNTERS),
                "native profile counters regressed")
        base = dict(library_index=i, pc=identity[0], code_fnv1a64=identity[1])
        full_rows.append(dict(base, **{k: end[k] for k in HOT_COUNTERS}))
        late_rows.append(dict(base, **{k: last[k] - first[k] for k in HOT_COUNTERS}))
    for rows in (full_rows, late_rows):
        total_ns = sum(row["compiled_exclusive_ns"] for row in rows)
        require(total_ns > 0 and sum(row["profiled_pairs"] for row in rows) > 0, "empty worker profile")
        for row in rows:
            pairs, ns = row["profiled_pairs"], row["compiled_exclusive_ns"]
            require(pairs or ns == 0, "native time without instruction pairs")
            row.update(time_share=ns / total_ns, ns_per_pair=ns / pairs if pairs else None)
        rows.sort(key=lambda row: (-row["compiled_exclusive_ns"], row["library_index"]))
    return {"checkpoints": [{"dispatch": d, "fields": f} for d, f, _ in checkpoints],
            "full": full_rows, "late": late_rows}


def capture_ranked_ir(inventory, hashes, ranking, output):
    # Package the exact source, not fresh regeneration or a speculative rewrite.
    # The static table's array order is the runtime's library_index order.
    table = inventory / "ir" / "table.ll"
    count = len(ranking["full"])
    require(sha(table) == hashes["ir/table.ll"], "static registration IR changed")
    slots = re.findall(r"(?m)^\[4 x ptr\] \[ptr @ee_vu1_aot_info_(\d+), ptr @ee_vu1_aot_code_(\d+), "
                       r"ptr @ee_vu1_program_(\d+), ptr null\],?$", table.read_text(encoding="utf-8"))
    require([tuple(map(int, slot)) for slot in slots] == [(i, i, i) for i in range(count)],
            "static registration table order differs")
    chosen = {}
    for scope in ("full", "late"):
        for row in ranking[scope][:5]:
            if not row["profiled_pairs"]:
                continue
            i = row["library_index"]
            chosen.setdefault(i, dict(library_index=i, pc=row["pc"],
                                      code_fnv1a64=row["code_fnv1a64"], ranked_in=[]))["ranked_in"].append(scope)
    files = ["ir/table.ll", "p5t-inventory.json", "vu1-objects.cmake"]
    for i, row in sorted(chosen.items()):
        name = f"ir/program_{i}.ll"
        path = inventory / name
        require(sha(path) == hashes[name], "native source changed: " + name)
        require(re.search(r"(?m)^define [^\n]*@ee_vu1_program_" + str(i) + r"\(",
                          path.read_text(encoding="utf-8")) is not None, "program IR symbol differs")
        row.update(ir=name, ir_sha256=hashes[name], object_sha256=hashes[f"program_{i}.obj"])
        files.append(name)
    receipt = {"schema": "ps2-vu1-hot-ir-capture-v1", "ranking": ranking,
               "selected": [chosen[i] for i in sorted(chosen)],
               "source_sha256": {name: hashes[name] for name in files}}
    with zipfile.ZipFile(output, "x", compression=zipfile.ZIP_DEFLATED) as archive:
        for name in files:
            require(sha(inventory / name) == hashes[name], "hot capture source changed: " + name)
            archive.write(inventory / name, name)
        archive.writestr("selection.json", json.dumps(receipt, indent=2) + "\n")
    return receipt


def authenticate_p38(path, reference, frozen, inventory, p34, p36):
    from vu1_clz_experiment import P38_SHA
    require(sha(path) == P38_SHA, "P38 archive identity mismatch")
    with zipfile.ZipFile(path) as archive:
        require(archive.testzip() is None, "P38 CRC failure")
        audit = json.loads(archive.read("join-attribution.json"))
        require(audit["schema"] == "ps2-combined-vu1-hot-ir-v1" and
                audit["error"] is None and audit["observed_equivalence"] is True and
                audit["inputs"] == frozen and audit["inventory_sha256"] == inventory and
                audit["runner_sha256"] == p36["matched_host_pgo"]["runner_sha256"]["pgo"] and
                audit["runner_dependency_sha256"] == p36["runner_dependency_sha256"] and
                audit["p37_revalidation"] == {"archive_sha256": P37_SHA, "revalidated_runs": 9},
                "P38 receipt differs")
        for name in ("report.json", "stdout.log", "gs-webgpu.ppm"):
            require(archive.read("p22-reference/" + name) == (reference / name).read_bytes(),
                    "P38 reference differs: " + name)
        require(len(audit["runs"]) == 1, "P38 run inventory differs")
        row = audit["runs"][0]
        raw = archive.read("hot-vu1/report.json")
        report = json.loads(raw)
        require(row["name"] == "hot-vu1" and row["returncode"] == 4 and row["observed_equivalence"] and
                hashlib.sha256(raw).hexdigest() == row["report_sha256"] and
                hashlib.sha256(archive.read("hot-vu1/gs-webgpu.ppm")).hexdigest() ==
                row["image_sha256"] == sha(reference / "gs-webgpu.ppm") and
                report["vu1_worker"] == row["worker"], "P38 actual run receipt differs")
        require([line for line in archive.read("hot-vu1/stdout.log").splitlines()
                 if line.startswith(b"dispatch=")] == raw_trace(reference / "stdout.log"),
                "P38 raw trace differs")
        ranking = rank_hot_programs(report, archive.read("hot-vu1/stderr.log"), 40000000)
        require(ranking == row["hot_program_ranking"] == audit["hot_ir"]["ranking"] and
                ranking["full"][0]["library_index"] == ranking["late"][0]["library_index"] == 52,
                "P38 hot ranking differs")
        actual = normalize(report)
        expected = normalize(json.loads((reference / "report.json").read_bytes()))
        require(expected["vu1_worker"]["compiled_attempted_pairs"] == 0, "reference unexpectedly profiled")
        actual["vu1_worker"]["compiled_attempted_pairs"] = 0
        require(reconcile_batched_worker(actual, expected, row, 32) ==
                row["batch_transport"] == p34["runs"][2]["batch_transport"] and actual == expected,
                "P38 architectural gate failed")
        nested = archive.read("hot-vu1-ir.zip")
        require(hashlib.sha256(nested).hexdigest() == audit["hot_ir_sha256"], "P38 capture hash differs")
        with zipfile.ZipFile(io.BytesIO(nested)) as hot:
            require(hot.testzip() is None and json.loads(hot.read("selection.json")) == audit["hot_ir"],
                    "P38 nested capture differs")
            require(set(hot.namelist()) == set(audit["hot_ir"]["source_sha256"]) | {"selection.json"},
                    "P38 nested file inventory differs")
            for name, digest in audit["hot_ir"]["source_sha256"].items():
                require(hashlib.sha256(hot.read(name)).hexdigest() == digest == inventory[name],
                        "P38 captured source differs: " + name)
    return {"archive_sha256": P38_SHA, "revalidated_runs": 1, "hot_ir_sha256": audit["hot_ir_sha256"]}


def authenticate_p39(path, reference, frozen, inventory, p34, p36):
    require(sha(path) == P39_SHA, "P39 archive identity mismatch")
    with zipfile.ZipFile(path) as archive:
        require(archive.testzip() is None, "P39 CRC failure")
        audit = json.loads(archive.read("join-attribution.json"))
        require(audit["schema"] == "ps2-vu1-clz-experiment-v1" and
                audit["error"] is None and audit["observed_equivalence"] is True and
                audit["inputs"] == frozen and audit["inventory_sha256"] == inventory and
                audit["runner_dependency_sha256"] == p36["runner_dependency_sha256"],
                "P39 receipt differs")
        require(audit["clz_inventory"]["compiler_flags"] == ["-O3", "-Wno-override-module"] and
                audit["clz_probe"] == {"magnitudes_per_opt": 67108864, "optimization_levels": [0, 3],
                                       "packed_lzcnt_in_probe": False},
                "P39 target evidence differs")
        for opt in (0, 3):
            require(b"67108864 magnitudes exact" in archive.read(f"clz-probe/run-O{opt}.log"),
                    "P39 exhaustive probe receipt differs")
        require(b"vplzcntd" not in archive.read("clz-probe/compare-O3.s").lower(),
                "P39 assembly receipt differs")
        build = audit["clz_build"]
        changed = audit["clz_inventory"]["changed"]
        actual = build["candidate_inventory_sha256"]
        require(set(actual) == set(inventory) and
                {k for k in inventory if inventory[k] != actual[k]} ==
                set(changed) == {"ir/program_52.ll", "program_52.obj"} and
                all(v == {"before": inventory[k], "after": actual[k]} for k, v in changed.items()) and
                hashlib.sha256(archive.read("clz-candidate-inventory/ir/program_52.ll")).hexdigest() ==
                actual["ir/program_52.ll"] and
                hashlib.sha256(archive.read("p36-training.profdata")).hexdigest() ==
                build["profile_sha256"] == p36["matched_host_pgo"]["profile_sha256"]["merged"],
                "P39 isolated build receipt differs")
        for name in ("report.json", "stdout.log", "gs-webgpu.ppm"):
            require(archive.read("p22-reference/" + name) == (reference / name).read_bytes(),
                    "P39 reference differs: " + name)
        expected = normalize(json.loads((reference / "report.json").read_bytes()))
        trace = raw_trace(reference / "stdout.log")
        image = sha(reference / "gs-webgpu.ppm")
        order = repeat_pgo_batch_order()
        require(len(audit["runs"]) == len(order), "P39 run inventory differs")
        for row, (group, arm, _) in zip(audit["runs"], order):
            name = f"g{group}-{arm}"
            require(row["name"] == name and row["comparison_group"] == group and
                    row["comparison_arm"] == arm and not row["profile_enabled"] and
                    row["returncode"] == 4 and row["observed_equivalence"] and
                    row["runner_sha256"] == build["candidate_sha256" if arm == "b" else "control_sha256"],
                    "P39 run receipt differs")
            prefix = name + "/"
            raw = archive.read(prefix + "report.json")
            report = json.loads(raw)
            require(hashlib.sha256(raw).hexdigest() == row["report_sha256"] and
                    hashlib.sha256(archive.read(prefix + "gs-webgpu.ppm")).hexdigest() ==
                    row["image_sha256"] == image and report["vu1_worker"] == row["worker"],
                    "P39 report/image/worker receipt differs")
            require([line for line in archive.read(prefix + "stdout.log").splitlines()
                     if line.startswith(b"dispatch=")] == trace, "P39 raw trace differs")
            normalized = normalize(report)
            require(reconcile_batched_worker(normalized, expected, row, 32) ==
                    row["batch_transport"] == p34["runs"][2]["batch_transport"] and normalized == expected,
                    "P39 architectural gate failed")
        comparison = summarize_repeat_pgo_batch(audit["runs"])
        require(comparison == audit["comparison"] and not comparison["all_groups_above_noise"],
                "P39 performance receipt differs")
    return {"archive_sha256": P39_SHA, "revalidated_runs": 9, "performance_accepted": False}


def authenticate_p40(path, reference, frozen, inventory, p34, p36):
    from vu1_clz_experiment import zen2_target_evidence
    require(sha(path) == P40_SHA, "P40 archive identity mismatch")
    with zipfile.ZipFile(path) as archive:
        require(archive.testzip() is None, "P40 CRC failure")
        audit = json.loads(archive.read("join-attribution.json"))
        require(audit["schema"] == "ps2-vu1-native-target-v1" and
                audit["error"] is None and audit["observed_equivalence"] is True and
                audit["inputs"] == frozen and audit["inventory_sha256"] == inventory and
                audit["runner_dependency_sha256"] == p36["runner_dependency_sha256"] and
                audit["p39_revalidation"] == {"archive_sha256": P39_SHA, "revalidated_runs": 9,
                                              "performance_accepted": False}, "P40 receipt differs")
        detail = audit["native_target_inventory"]
        build = audit["native_target_build"]
        target = zen2_target_evidence(archive.read("native-target.log").decode("utf-8", errors="replace"))
        require(detail["target_evidence"] == target and detail["compiled_objects"] == 55 and
                detail["original_flags"] == ["-O3", "-Wno-override-module"] and
                detail["native_flags"] == [*detail["original_flags"], "-march=native"],
                "P40 native compiler evidence differs")
        actual = build["candidate_inventory_sha256"]
        objects = {f"program_{i}.obj" for i in range(55)}
        require(set(actual) == set(inventory) and
                {k for k in inventory if inventory[k] != actual[k]} == set(detail["changed_objects"]) == objects and
                detail["unchanged_files"] == len(inventory) - len(objects) and
                len(detail["programs"]) == 55 and
                hashlib.sha256(archive.read("p36-training.profdata")).hexdigest() ==
                build["profile_sha256"] == p36["matched_host_pgo"]["profile_sha256"]["merged"],
                "P40 build receipt differs")
        for i, row in enumerate(detail["programs"]):
            require(row["object"] == f"program_{i}.obj" and row["ir"] == f"ir/program_{i}.ll" and
                    set(row["guest_symbols"]) == {f"ee_vu1_{suffix}_{i}" for suffix in
                                                  ("aot_info", "aot_code", "program")} and
                    row["original_bytes"] > 0 and row["native_bytes"] > 0,
                    "P40 guest object ABI receipt differs")
        for name in ("report.json", "stdout.log", "gs-webgpu.ppm"):
            require(archive.read("p22-reference/" + name) == (reference / name).read_bytes(),
                    "P40 reference differs: " + name)
        expected = normalize(json.loads((reference / "report.json").read_bytes()))
        trace = raw_trace(reference / "stdout.log")
        image = sha(reference / "gs-webgpu.ppm")
        order = repeat_pgo_batch_order()
        require(len(audit["runs"]) == len(order), "P40 run inventory differs")
        for row, (group, arm, _) in zip(audit["runs"], order):
            name = f"g{group}-{arm}"
            require(row["name"] == name and row["comparison_group"] == group and
                    row["comparison_arm"] == arm and not row["profile_enabled"] and
                    row["returncode"] == 4 and row["observed_equivalence"] and
                    row["runner_sha256"] == build["candidate_sha256" if arm == "b" else "control_sha256"],
                    "P40 run receipt differs")
            prefix = name + "/"
            raw = archive.read(prefix + "report.json")
            report = json.loads(raw)
            require(hashlib.sha256(raw).hexdigest() == row["report_sha256"] and
                    hashlib.sha256(archive.read(prefix + "gs-webgpu.ppm")).hexdigest() ==
                    row["image_sha256"] == image and report["vu1_worker"] == row["worker"],
                    "P40 report/image/worker receipt differs")
            require([line for line in archive.read(prefix + "stdout.log").splitlines()
                     if line.startswith(b"dispatch=")] == trace, "P40 raw trace differs")
            normalized = normalize(report)
            require(reconcile_batched_worker(normalized, expected, row, 32) ==
                    row["batch_transport"] == p34["runs"][2]["batch_transport"] and normalized == expected,
                    "P40 architectural gate failed")
        comparison = summarize_repeat_pgo_batch(audit["runs"])
        require(comparison == audit["comparison"] and comparison["all_groups_above_noise"],
                "P40 performance receipt differs")
    return audit


def authenticate_p41(path, reference, frozen, inventory, p34, p36, p40):
    from host_native_target import native_host_config
    from vu1_clz_experiment import zen2_target_evidence
    require(sha(path) == P41_SHA, "P41 archive identity mismatch")
    with zipfile.ZipFile(path) as archive:
        require(archive.testzip() is None, "P41 CRC failure")
        audit = json.loads(archive.read("join-attribution.json"))
        require(audit["schema"] == "ps2-host-native-target-v1" and
                audit["error"] is None and audit["observed_equivalence"] is True and
                audit["inputs"] == frozen and audit["inventory_sha256"] == inventory and
                audit["runner_dependency_sha256"] == p36["runner_dependency_sha256"] and
                audit["p40_revalidation"] == {"archive_sha256": P40_SHA, "revalidated_runs": 9,
                                              "performance_accepted": True}, "P41 receipt differs")
        build = audit["host_target_build"]
        require(build["candidate_inventory_sha256"] == p40["native_target_build"]["candidate_inventory_sha256"] and
                build["profile_sha256"] == p36["matched_host_pgo"]["profile_sha256"]["merged"] and
                build["r5900_sha"] == p40["native_target_build"]["r5900_sha"] and
                build["control_sha256"] != build["candidate_sha256"] and
                build["candidate_config"] == native_host_config(build["control_config"]) and
                build["target_evidence"] == zen2_target_evidence(
                    archive.read("host-native-target.log").decode("utf-8", errors="replace")) and
                build["target_evidence"] == p40["native_target_inventory"]["target_evidence"],
                "P41 build receipt differs")
        for name in ("report.json", "stdout.log", "gs-webgpu.ppm"):
            require(archive.read("p22-reference/" + name) == (reference / name).read_bytes(),
                    "P41 reference differs: " + name)
        expected = normalize(json.loads((reference / "report.json").read_bytes()))
        trace = raw_trace(reference / "stdout.log")
        image = sha(reference / "gs-webgpu.ppm")
        order = repeat_pgo_batch_order()
        require(len(audit["runs"]) == len(order), "P41 run inventory differs")
        for row, (group, arm, _) in zip(audit["runs"], order):
            name = f"g{group}-{arm}"
            require(row["name"] == name and row["comparison_group"] == group and
                    row["comparison_arm"] == arm and not row["profile_enabled"] and
                    row["returncode"] == 4 and row["observed_equivalence"] and
                    row["runner_sha256"] == build["candidate_sha256" if arm == "b" else "control_sha256"],
                    "P41 run receipt differs")
            prefix = name + "/"
            raw = archive.read(prefix + "report.json")
            report = json.loads(raw)
            require(hashlib.sha256(raw).hexdigest() == row["report_sha256"] and
                    hashlib.sha256(archive.read(prefix + "gs-webgpu.ppm")).hexdigest() ==
                    row["image_sha256"] == image and report["vu1_worker"] == row["worker"],
                    "P41 report/image/worker receipt differs")
            require([line for line in archive.read(prefix + "stdout.log").splitlines()
                     if line.startswith(b"dispatch=")] == trace, "P41 raw trace differs")
            normalized = normalize(report)
            require(reconcile_batched_worker(normalized, expected, row, 32) ==
                    row["batch_transport"] == p34["runs"][2]["batch_transport"] and normalized == expected,
                    "P41 architectural gate failed")
        comparison = summarize_repeat_pgo_batch(audit["runs"])
        require(comparison == audit["comparison"] and not comparison["all_groups_above_noise"],
                "P41 performance receipt differs")
        require(all(g["metrics"][k]["above_noise"] for g in comparison["groups"]
                    for k in ("late_fields_per_second", "final_fields_per_second")),
                "P41 gameplay screening differs")
    return audit


def host_repeat_order():
    # Reverse the P41 blocks to counterbalance the prior order.
    orders = (("a2", "b", "a"), ("a", "a2", "b"), ("b", "a", "a2"))
    return [(group, arm, 32) for group, order in enumerate(orders, 1) for arm in order]


def authenticate_p42(path, reference, frozen, inventory, p34, p36, p41):
    require(sha(path) == P42_SHA, "P42 archive identity mismatch")
    with zipfile.ZipFile(path) as archive:
        require(archive.testzip() is None, "P42 CRC failure")
        audit = json.loads(archive.read("join-attribution.json"))
        require(audit["schema"] == "ps2-host-native-target-repeat-v1" and
                audit["error"] is None and audit["observed_equivalence"] is True and
                audit["saved_runner_only"] is True and not audit["host_pgo_retrained"] and
                audit["inputs"] == frozen and audit["inventory_sha256"] == inventory and
                audit["host_target_build"] == p41["host_target_build"] and
                audit["runner_dependency_sha256"] == p36["runner_dependency_sha256"] and
                audit["p41_revalidation"] == {"archive_sha256": P41_SHA, "revalidated_runs": 9,
                                              "performance_accepted": False}, "P42 receipt differs")
        for name in ("report.json", "stdout.log", "gs-webgpu.ppm"):
            require(archive.read("p22-reference/" + name) == (reference / name).read_bytes(),
                    "P42 reference differs: " + name)
        expected = normalize(json.loads((reference / "report.json").read_bytes()))
        trace = raw_trace(reference / "stdout.log")
        image = sha(reference / "gs-webgpu.ppm")
        order = host_repeat_order()
        build = audit["host_target_build"]
        require(len(audit["runs"]) == len(order), "P42 run inventory differs")
        for row, (group, arm, _) in zip(audit["runs"], order):
            name = f"g{group}-{arm}"
            require(row["name"] == name and row["comparison_group"] == group and
                    row["comparison_arm"] == arm and not row["profile_enabled"] and
                    row["returncode"] == 4 and row["observed_equivalence"] and
                    row["runner_sha256"] == build["candidate_sha256" if arm == "b" else "control_sha256"],
                    "P42 run receipt differs")
            prefix = name + "/"
            raw = archive.read(prefix + "report.json")
            report = json.loads(raw)
            require(hashlib.sha256(raw).hexdigest() == row["report_sha256"] and
                    hashlib.sha256(archive.read(prefix + "gs-webgpu.ppm")).hexdigest() ==
                    row["image_sha256"] == image and report["vu1_worker"] == row["worker"],
                    "P42 report/image/worker receipt differs")
            require([line for line in archive.read(prefix + "stdout.log").splitlines()
                     if line.startswith(b"dispatch=")] == trace, "P42 raw trace differs")
            normalized = normalize(report)
            require(reconcile_batched_worker(normalized, expected, row, 32) ==
                    row["batch_transport"] == p34["runs"][2]["batch_transport"] and normalized == expected,
                    "P42 architectural gate failed")
        comparison = summarize_repeat_pgo_batch(audit["runs"])
        require(comparison == audit["comparison"] and not comparison["all_groups_above_noise"],
                "P42 performance receipt differs")
    return {"archive_sha256": P42_SHA, "revalidated_runs": 9, "performance_accepted": False}


def inventory_hashes(directory):
    return {path.relative_to(directory).as_posix(): sha(path)
            for path in sorted(directory.rglob("*")) if path.is_file()}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("p31", "p19", "elf", "disc", "recording", "ee-library", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--build-dir", type=Path, default=Path("build"))
    parser.add_argument("--jobs", type=int, default=8)
    parser.add_argument("--inventory", type=Path, help="optional relocated P19 packed-correction directory")
    parser.add_argument("--dependency-shadow-prior", type=Path, help="P32 archive; run deterministic dependency/batch shadow")
    parser.add_argument("--deterministic-batch-prior", type=Path, help="P33 archive; test actual deterministic batching")
    parser.add_argument("--batch-comparison-prior", type=Path, help="P34 archive; reuse its retained runner for repeated A/A/B8/B32")
    parser.add_argument("--combined-batch-pgo-prior", type=Path, help="P35 archive; matched new host ThinLTO/PGO builds with deterministic batch32")
    parser.add_argument("--repeat-combined-pgo-prior", type=Path, help="P36 archive; repeat batching ablation using its saved PGO runner")
    parser.add_argument("--hot-vu1-prior", type=Path, help="P37 archive; capture combined-pipeline hot native VU1 IR")
    parser.add_argument("--clz-prior", type=Path, help="P38 archive; isolated exact vector leading-zero experiment")
    parser.add_argument("--native-target-prior", type=Path, help="P39 archive; compare native CPU targeting on unchanged VU1 IR")
    parser.add_argument("--host-target-prior", type=Path, help="P40 archive; isolate native host C++ targeting on retained native VU1 objects")
    parser.add_argument("--host-target-repeat-prior", type=Path, help="P41 archive; repeat saved host target runners without rebuilding")
    parser.add_argument("--alignment-shift-prior", type=Path, help="P42 archive; compare exact AVX2 alignment shifts on retained P40 inventory")
    a = parser.parse_args()
    require(not a.alignment_shift_prior or a.host_target_repeat_prior, "P43 requires P41 and earlier archives")
    require(not a.host_target_repeat_prior or a.host_target_prior, "P42 requires P40 and earlier archives")
    require(not a.host_target_prior or a.native_target_prior, "P41 requires P39 and earlier archives")
    require(not a.native_target_prior or a.clz_prior, "P40 requires P38 and earlier archives")
    require(not a.clz_prior or a.hot_vu1_prior, "P39 requires P37 and earlier archives")
    require(not a.hot_vu1_prior or a.repeat_combined_pgo_prior, "P38 requires P36 and earlier archives")
    require(not a.repeat_combined_pgo_prior or a.combined_batch_pgo_prior, "P37 requires P35 and earlier archives")
    require(not a.combined_batch_pgo_prior or a.batch_comparison_prior, "P36 requires P34, P33 and P32 archives")
    require(not a.batch_comparison_prior or a.deterministic_batch_prior, "P35 requires P33 and P32 archives")
    require(not a.deterministic_batch_prior or a.dependency_shadow_prior, "P34 also requires the P32 archive")
    for name in ("p31", "p19", "elf", "disc", "recording", "ee_library", "out", "build_dir"):
        setattr(a, name, getattr(a, name).resolve())
    root = Path(__file__).resolve().parents[1]
    archive_path = a.out.with_suffix(".zip")
    require(not a.out.exists() and not archive_path.exists(), "output already exists; choose a fresh directory")
    require(a.jobs > 0, "jobs must be positive")
    a.out.mkdir(parents=True)
    summary = {"schema": "ps2-vif1-join-attribution-v1", "diagnostic_only": True, "runs": [], "error": None}
    archived = []
    stage = "P43" if a.alignment_shift_prior else "P42" if a.host_target_repeat_prior else "P41" if a.host_target_prior else "P40" if a.native_target_prior else "P39" if a.clz_prior else "P38" if a.hot_vu1_prior else "P37" if a.repeat_combined_pgo_prior else "P36" if a.combined_batch_pgo_prior else "P35" if a.batch_comparison_prior else "P34" if a.deterministic_batch_prior else "P33" if a.dependency_shadow_prior else "P32"
    if a.dependency_shadow_prior:
        summary["schema"] = "ps2-vif1-dependency-shadow-v1"
    if a.deterministic_batch_prior:
        summary["schema"] = "ps2-vif1-deterministic-batch-v1"
    if a.batch_comparison_prior:
        summary["schema"] = "ps2-vif1-batch-comparison-v1"
        summary["diagnostic_only"] = False
    if a.combined_batch_pgo_prior:
        summary["schema"] = "ps2-vif1-combined-batch-pgo-v1"
    if a.repeat_combined_pgo_prior:
        summary["schema"] = "ps2-vif1-repeat-pgo-batch-v1"
    if a.hot_vu1_prior:
        summary.update(schema="ps2-combined-vu1-hot-ir-v1", diagnostic_only=True)
    if a.clz_prior:
        summary.update(schema="ps2-vu1-clz-experiment-v1", diagnostic_only=False)
    if a.native_target_prior:
        summary.update(schema="ps2-vu1-native-target-v1", diagnostic_only=False)
    if a.host_target_prior:
        summary.update(schema="ps2-host-native-target-v1", diagnostic_only=False)
    if a.host_target_repeat_prior:
        summary.update(schema="ps2-host-native-target-repeat-v1", diagnostic_only=False)
    if a.alignment_shift_prior:
        summary.update(schema="ps2-vu1-alignment-shift-v1", diagnostic_only=False)
    try:
        require(sha(a.p31) == P31_SHA, "P31 archive identity mismatch")
        with zipfile.ZipFile(a.p31) as archive:
            require(archive.testzip() is None, "P31 CRC failure")
            prior = json.loads(archive.read("host-pgo-audit.json"))
            require(prior["error"] is None and prior["observed_equivalence"] and
                    prior["p30_revalidation"]["offline_revalidation"] and
                    len(prior["runs"]) == 4, "P31 was not accepted")
            reference = a.out / "p22-reference"
            reference.mkdir()
            for name, digest in prior["combined_pgo"]["reference_sha256"].items():
                dest = reference / name
                dest.write_bytes(archive.read("p22-reference/" + name))
                archived.append(dest)
                require(sha(dest) == digest, "P31 reference hash mismatch: " + name)
        require(sha(a.p19) == prior["prior_archive_sha256"], "P19 archive identity mismatch")
        with zipfile.ZipFile(a.p19) as archive:
            require(archive.testzip() is None, "P19 CRC failure")
            p19 = json.loads(archive.read("gameplay-throughput.json"))
        build = p19["host_pgo_build"]
        require(p19["error"] is None and build["training_excluded_from_comparisons"],
                "P19 was not accepted")
        inventory = (a.inventory.resolve() if a.inventory else
                     a.p19.with_suffix("") / "packed-correction")
        frozen_inventory = inventory_hashes(inventory)
        require(bool(frozen_inventory) and frozen_inventory == build["guest_input_sha256"],
                "P19 corrected static inventory identity mismatch or missing: " + str(inventory))
        manifest = inventory / "vu1-objects.cmake"
        require(manifest.is_file(), "P19 corrected manifest missing")
        env = replay_environment(root)
        require(bool(env.get("PS2_MEMCARD")), "set PS2_MEMCARD to the original replay card")
        inputs = {"elf": a.elf, "recording": a.recording, "memcard": Path(env["PS2_MEMCARD"]).resolve(),
                  "p22_pgo_library": a.ee_library}
        frozen = {k: sha(v) for k, v in inputs.items()}
        require(all(prior["input_sha256"][k] == v for k, v in frozen.items()), "P31 input identity mismatch")
        require(p19["pad_script"] == recording_script(a.recording.read_text(encoding="utf-8", errors="replace")),
                "controller recording differs from P19")
        summary.update(p31_sha256=P31_SHA, p19_sha256=sha(a.p19), inputs=frozen,
                       inventory_sha256=frozen_inventory, host_pgo_retrained=False,
                       host_pgo_used=False, host_ipo=True)
        if a.dependency_shadow_prior:
            summary["p32_revalidation"] = authenticate_p32(a.dependency_shadow_prior, reference, frozen, frozen_inventory)
        if a.deterministic_batch_prior:
            summary["p33_revalidation"] = authenticate_p33(a.deterministic_batch_prior, reference, frozen, frozen_inventory)
        env.update(PS2_VU1_AOT="static", PS2_VU1_REQUIRE_NATIVE="1", PS2_PAD0_SCRIPT=p19["pad_script"],
                   PS2_RTC_FIXED_UTC=str(p19["reference_rtc"]), PS2_VU1_ASYNC="1", PS2_GS_ASYNC="1",
                   PS2_VU1_JOIN_AT_FIELD="1", PS2_VU1_BACKGROUND_POLL_STRIDE="1",
                   PS2_VIF1_BATCH_VU1_LAUNCHES="0", PS2_VIF1_BATCH_VU1_LIMIT="8",
                   PS2_VIF1_SKIP_UNCHANGED_CODE_COMMIT="0", PS2_RUNTIME_PROFILE="0",
                   PS2_VU1_WORKER_PROFILE="0", PS2_VU1_NATIVE_OVERLAP_PROFILE="0",
                   PS2_REPORT_CLOCK_STRIDE="256", PS2_SKIP_DISABLED_PROFILE_SCOPES="1",
                   PS2_P5Q_PRESENT_PROGRESS="1", PS2_VU1_MEMO_SHADOW="0",
                   PS2_PROFILE_PCS="0", PS2_PROFILE_HORIZON="0", PS2_REPORT_HOTSPOTS="0",
                   PS2_REPORT_BOUNDARY_TIMING="0", PS2_IOP_REUSE_READY_CACHE="0",
                   PS2_IOP_COALESCE_IDLE_TURNS="0", PS2_IOP_FAST_QUIET_TURNS="0",
                   PS2_SPU2_CLOCK_FAST_PATH="0", PS2_PROFILE_IOP_SERVICE="0", PS2_PROFILE_IOP_KERNEL="0",
                   PS2_PROFILE_EE_PHASES="0", PS2_EE_REUSE_EVENT_BUDGET="0",
                   PS2_EE_SKIP_INELIGIBLE_IDLE_LOOKUP="0", PS2_HOST_CORE_PLACEMENT="unrestricted")
        env.update(fastmem_environment("baseline"))
        for key in ("LLVM_PROFILE_FILE", "PS2_VU1_WORKER_PROFILE_WINDOW"):
            env.pop(key, None)
        a.max_dispatches = 40000000
        a.timeout_seconds = 600
        if a.batch_comparison_prior:
            p34 = authenticate_p34(a.batch_comparison_prior, reference, frozen, frozen_inventory)
            summary["p34_revalidation"] = {"archive_sha256": P34_SHA, "revalidated_runs": 3}
            if a.combined_batch_pgo_prior:
                summary["p35_revalidation"] = authenticate_p35(
                    a.combined_batch_pgo_prior, reference, frozen, frozen_inventory, p34)
                if a.repeat_combined_pgo_prior:
                    p36 = authenticate_p36(a.repeat_combined_pgo_prior, reference, frozen, frozen_inventory, p34)
                    summary["p36_revalidation"] = {"archive_sha256": P36_SHA, "revalidated_runs": 15,
                                                   "training_revalidated": True}
                    a.runner = a.repeat_combined_pgo_prior.resolve().with_suffix("") / "runner-pgo-use" / (
                        "ee_game_runner.exe" if os.name == "nt" else "ee_game_runner")
                    require(sha(a.runner) == p36["matched_host_pgo"]["runner_sha256"]["pgo"],
                            "retained P36 PGO runner differs")
                    require({x.name: sha(x) for x in a.runner.parent.glob("*.dll")} ==
                            p36["runner_dependency_sha256"], "retained P36 dependencies differ")
                    summary.update(host_pgo_retrained=False, host_pgo_used=True, saved_runner_only=True)
                    if a.hot_vu1_prior:
                        summary["p37_revalidation"] = authenticate_p37(a.hot_vu1_prior, reference, frozen,
                                                                       frozen_inventory, p34, p36)
                    if a.clz_prior:
                        from vu1_clz_experiment import prepare
                        summary["p38_revalidation"] = authenticate_p38(a.clz_prior, reference, frozen,
                                                                     frozen_inventory, p34, p36)
                        if a.native_target_prior:
                            summary["p39_revalidation"] = authenticate_p39(a.native_target_prior, reference,
                                frozen, frozen_inventory, p34, p36)
                        if a.host_target_prior:
                            from host_native_target import prepare_host_target
                            p40 = authenticate_p40(a.host_target_prior, reference, frozen,
                                                   frozen_inventory, p34, p36)
                            summary["p40_revalidation"] = {"archive_sha256": P40_SHA,
                                                           "revalidated_runs": 9, "performance_accepted": True}
                            if a.host_target_repeat_prior:
                                p41 = authenticate_p41(a.host_target_repeat_prior, reference, frozen,
                                                       frozen_inventory, p34, p36, p40)
                                summary["p41_revalidation"] = {"archive_sha256": P41_SHA, "revalidated_runs": 9,
                                                               "performance_accepted": False}
                                if a.alignment_shift_prior:
                                    summary["p42_revalidation"] = authenticate_p42(a.alignment_shift_prior,
                                        reference, frozen, frozen_inventory, p34, p36, p41)
                                    native_inventory = a.host_target_prior.resolve().with_suffix("") / "native-target-inventory"
                                    native_hashes = p40["native_target_build"]["candidate_inventory_sha256"]
                                    require(inventory_hashes(native_inventory) == native_hashes,
                                            "retained P40 native inventory differs")
                                    control, candidate, candidate_dir, profile = prepare(
                                        a, root, env, native_inventory, native_hashes, p36,
                                        build["shared_dependency_sha256"], archived, summary,
                                        shift_target=p40["native_target_inventory"])
                                    summary["ee_target_receipt"] = p41["ee_target_receipt"]
                                else:
                                    saved = a.host_target_repeat_prior.resolve().with_suffix("")
                                    control = saved / "runner-host-target-control" / "ee_game_runner.exe"
                                    candidate = saved / "runner-host-target-candidate" / "ee_game_runner.exe"
                                    candidate_dir = a.host_target_prior.resolve().with_suffix("") / "native-target-inventory"
                                    profile = a.host_target_prior.resolve().with_suffix("") / "p36-training.profdata"
                                    experiment = p41["host_target_build"]
                                    require(sha(control) == experiment["control_sha256"] and
                                            sha(candidate) == experiment["candidate_sha256"] and
                                            inventory_hashes(candidate_dir) == experiment["candidate_inventory_sha256"] and
                                            sha(profile) == experiment["profile_sha256"], "retained P41 inputs differ")
                                    for runner in (control, candidate):
                                        require({x.name: sha(x) for x in runner.parent.glob("*.dll")} ==
                                                build["shared_dependency_sha256"], "retained P41 dependencies differ")
                                    summary["host_target_build"] = experiment
                                    summary["ee_target_receipt"] = p41["ee_target_receipt"]
                            else:
                                control, candidate, candidate_dir, profile = prepare_host_target(
                                    a, root, env, p40, p36, build["shared_dependency_sha256"], archived, summary)
                        else:
                            control, candidate, candidate_dir, profile = prepare(a, root, env, inventory,
                                frozen_inventory, p36, build["shared_dependency_sha256"], archived, summary,
                                native_target=bool(a.native_target_prior))
                        summary["saved_runner_only"] = bool(a.host_target_repeat_prior and not a.alignment_shift_prior)
                        a.runner = control
                else:
                    thin, trained = build_matched_pgo(a, root, env, manifest,
                        build["shared_dependency_sha256"], archived, reference, prior, p34, summary)
                    summary.update(host_pgo_retrained=True, host_pgo_used=True, saved_runner_only=False)
                    a.runner = thin
            else:
                a.runner = a.batch_comparison_prior.resolve().with_suffix("") / "runner" / "ee_game_runner.exe"
                require(sha(a.runner) == p34["runner_sha256"], "retained P34 runner identity mismatch")
                require({x.name: sha(x) for x in a.runner.parent.glob("*.dll")} ==
                        p34["runner_dependency_sha256"], "retained P34 dependencies differ")
                summary["saved_runner_only"] = True
        else:
            isolated = a.out / "host-build"
            config, _ = host_configuration(root, a.build_dir, isolated)
            config += ["-DCMAKE_INTERPROCEDURAL_OPTIMIZATION=OFF",
                       "-DCMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE=OFF",
                       "-DEE_HOST_RUNTIME_IPO=ON", "-DEE_HOST_RUNTIME_PGO=OFF",
                       "-DEE_VU1_AOT_STATIC_MANIFEST=" + str(manifest)]
            for name, command in (("configure", config),
                                  ("build", ["cmake", "--build", str(isolated), "--config", "Release",
                                             "--target", "ee_game_runner", "--parallel", str(a.jobs)])):
                log = a.out / (name + ".log")
                archived.append(log)
                with log.open("wb") as output:
                    subprocess.run(command, env=env, stdout=output, stderr=subprocess.STDOUT, check=True)
            a.runner = save_runner(isolated, a.out / "runner")
        summary["runner_sha256"] = sha(a.runner)
        summary["runner_dependency_sha256"] = {x.name: sha(x) for x in a.runner.parent.glob("*.dll")}
        require(summary["runner_dependency_sha256"] == build["shared_dependency_sha256"],
                "isolated runner dependencies differ from P19")
        a.max_dispatches = 40000000
        a.timeout_seconds = 600
        expected_report = normalize(json.loads((reference / "report.json").read_bytes()))
        expected_trace = raw_trace(reference / "stdout.log")
        expected_image = sha(reference / "gs-webgpu.ppm")
        require(len(expected_trace) == 169591 and expected_image == prior["prior_reference_image_sha256"],
                "reference raw trace or framebuffer mismatch")
        arms = (("control-observation", 1, 0, 0, 8),
                ("profile-observation", 1, 1, 0, 8),
                ("profile-first-service", 0, 1, 0, 8))
        if a.dependency_shadow_prior:
            arms = (("control-observation", 1, 0, 0, 8),
                    ("shadow-limit8", 1, 1, 1, 8),
                    ("shadow-limit32", 1, 1, 1, 32))
        if a.deterministic_batch_prior:
            arms = (("control-observation", 1, 0, 0, 8),
                    ("batch-limit8", 1, 1, 0, 8),
                    ("batch-limit32", 1, 1, 0, 32))
        comparison = {}
        if a.batch_comparison_prior:
            order = (repeat_pgo_batch_order() if a.repeat_combined_pgo_prior else
                     pgo_comparison_order() if a.combined_batch_pgo_prior else batch_comparison_order())
            for group, arm, limit in order:
                comparison[f"g{group}-{arm}"] = (group, arm, limit)
            arms = tuple((name, 1, 0, 0, limit or 8) for name, (_, _, limit) in comparison.items())
        if a.clz_prior:
            order = host_repeat_order() if a.host_target_repeat_prior and not a.alignment_shift_prior else repeat_pgo_batch_order()
            comparison = {f"g{group}-{arm}": (group, arm, 32) for group, arm, _ in order}
            arms = tuple((name, 1, 0, 0, 32) for name in comparison)
        elif a.hot_vu1_prior:
            comparison = {}
            arms = (("hot-vu1", 1, 0, 0, 32),)
        for name, observation, enabled, probe, limit in arms:
            batch = 1 if a.hot_vu1_prior else int(bool(comparison[name][2]) if comparison else
                        bool(a.deterministic_batch_prior) and name.startswith("batch-"))
            folder = a.out / name
            arm_env = dict(env, PS2_VU1_DETERMINISTIC_JOIN=str(1 - observation),
                           PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN=str(observation),
                           PS2_VIF1_JOIN_PROFILE=str(enabled),
                           PS2_VIF1_DETERMINISTIC_BATCH=str(batch), PS2_VIF1_BATCH_VU1_LAUNCHES=str(batch),
                           PS2_VIF1_BATCH_VU1_PROBE=str(probe), PS2_VIF1_BATCH_VU1_LIMIT=str(limit))
            if a.combined_batch_pgo_prior and not a.repeat_combined_pgo_prior:
                a.runner = thin if comparison[name][1] in ("a", "a2") else trained
            if a.clz_prior:
                a.runner = candidate if comparison[name][1] == "b" else control
            elif a.hot_vu1_prior:
                arm_env.update(PS2_VU1_WORKER_PROFILE="1", PS2_VU1_WORKER_PROFILE_WINDOW="35000000,39500000")
            print(stage + ":", name, flush=True)
            row = run_one(a, a.ee_library, folder, arm_env)
            archived.extend(path for path in folder.iterdir() if path.is_file())
            summary["runs"].append(dict(row, name=name, observation=observation, profile_enabled=bool(enabled)))
            row = summary["runs"][-1]
            if comparison:
                row["comparison_group"], row["comparison_arm"], _ = comparison[name]
            if a.combined_batch_pgo_prior:
                row["runner_sha256"] = sha(a.runner)
            require(row["returncode"] == 4 and terminal_budget(folder, a.max_dispatches),
                    name + ": incomplete execution")
            row.update(validate_gameplay(folder, row, a.max_dispatches, *prior["requested_fields"],
                                         1, 1, 0, 0, False, batch, probe, limit,
                                         deterministic_join=1 - observation, observation_join=observation))
            require(any(line.startswith(b"GS async: enabled") for line in
                        (folder / "stdout.log").read_bytes().splitlines()),
                    name + ": async GS not confirmed")
            if a.deterministic_batch_prior:
                require(f"VIF1 deterministic batch: {batch}".encode() in
                        (folder / "stdout.log").read_bytes().splitlines(), "deterministic batch policy differs")
            report = json.loads((folder / "report.json").read_bytes())
            if enabled:
                profile = report.pop("vif1_join_profile")
                row["join_profile"] = profile
                row["attribution"] = verify_profile(profile, report["vu1_worker"])
                dependency = report.pop("vif1_dependency_profile")
                row["dependency_profile"] = dependency
                row["dependency_totals"] = verify_dependency(dependency, profile, report["vu1_worker"])
                if probe or batch:
                    require(profile["pending_calls"] == profile["completed"] == 811 and
                            row["attribution"]["reason_counts_overlapping"]["dmac17"] == 811 and
                            row["attribution"]["unattributed_controller_wait_ns"] == 0,
                            "P33 transaction or mask-17 attribution differs")
            else:
                require("vif1_join_profile" not in report and "vif1_dependency_profile" not in report,
                        "profiling leaked into disabled control")
            actual = normalize(report)
            if a.hot_vu1_prior and not a.clz_prior:
                ranking = rank_hot_programs(report, (folder / "stderr.log").read_bytes(), a.max_dispatches)
                require(expected_report["vu1_worker"]["compiled_attempted_pairs"] == 0,
                        "unexpected reference profiling")
                actual["vu1_worker"]["compiled_attempted_pairs"] = 0
                row["hot_program_ranking"] = ranking
            if batch:
                if enabled:
                    require(len(dependency["buckets"]) == 1 and dependency["buckets"][0]["mask"] == 57,
                            "batch changed the entry IRQ dependency histogram")
                row["batch_transport"] = reconcile_batched_worker(actual, expected_report, row, limit)
                if comparison or a.hot_vu1_prior:
                    require(row["batch_transport"] == p34["runs"][1 if limit == 8 else 2]["batch_transport"],
                            stage + " transport differs from P34")
            differences = sorted(k for k in actual.keys() | expected_report.keys()
                                 if k not in actual or k not in expected_report or actual[k] != expected_report[k])
            row["normalized_report_different_keys"] = differences
            row["raw_trace_match"] = raw_trace(folder / "stdout.log") == expected_trace
            row["image_match"] = sha(folder / "gs-webgpu.ppm") == expected_image
            row["observed_equivalence"] = not differences and row["raw_trace_match"] and row["image_match"]
            require(row["observed_equivalence"], name + ": architectural equivalence failed")
        require(frozen == {k: sha(v) for k, v in inputs.items()} and
                frozen_inventory == inventory_hashes(inventory), "input changed during experiment")
        if a.clz_prior:
            if a.alignment_shift_prior:
                require(inventory_hashes(native_inventory) == native_hashes, "P43 control inventory changed")
            experiment = summary["alignment_build" if a.alignment_shift_prior else
                                 "host_target_build" if a.host_target_prior else
                                 "native_target_build" if a.native_target_prior else "clz_build"]
            require(sha(control) == experiment["control_sha256"] and
                    sha(candidate) == experiment["candidate_sha256"] and
                    inventory_hashes(candidate_dir) == experiment["candidate_inventory_sha256"] and
                    sha(profile) == experiment["profile_sha256"], stage + " experiment inputs changed")
            for runner in (control, candidate):
                require({x.name: sha(x) for x in runner.parent.glob("*.dll")} == build["shared_dependency_sha256"],
                        stage + " runner dependencies changed")
            summary["comparison"] = summarize_repeat_pgo_batch(summary["runs"])
        elif a.repeat_combined_pgo_prior:
            require(sha(a.runner) == p36["matched_host_pgo"]["runner_sha256"]["pgo"] and
                    {x.name: sha(x) for x in a.runner.parent.glob("*.dll")} == p36["runner_dependency_sha256"],
                    "retained P36 PGO runner changed")
            if a.hot_vu1_prior:
                capture = a.out / "hot-vu1-ir.zip"
                summary["hot_ir"] = capture_ranked_ir(inventory, frozen_inventory, ranking, capture)
                archived.append(capture)
                summary["hot_ir_sha256"] = sha(capture)
            else:
                summary["comparison"] = summarize_repeat_pgo_batch(summary["runs"])
        elif a.combined_batch_pgo_prior:
            for label, runner in (("thinlto", thin), ("pgo", trained)):
                require(sha(runner) == summary["matched_host_pgo"]["runner_sha256"][label] and
                        {x.name: sha(x) for x in runner.parent.glob("*.dll")} == build["shared_dependency_sha256"],
                        "P36 measured runner changed")
            require(summary["matched_host_pgo"]["profile_sha256"] == {
                    "raw": sha(a.out / "host-pgo-profile" / "training.profraw"),
                    "merged": sha(a.out / "host-pgo-profile" / "training.profdata")}, "P36 profile changed")
            summary["comparison"] = summarize_pgo_comparison(summary["runs"])
        elif comparison:
            require(sha(a.runner) == p34["runner_sha256"] and
                    {x.name: sha(x) for x in a.runner.parent.glob("*.dll")} == p34["runner_dependency_sha256"],
                    "retained P34 runner changed during comparison")
            summary["comparison"] = summarize_batch_comparison(summary["runs"])
        summary["observed_equivalence"] = True
    except Exception as exc:
        summary["error"] = str(exc)
        summary["observed_equivalence"] = False
    finally:
        report_path = a.out / "join-attribution.json"
        report_path.write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
        archived.append(report_path)
        with zipfile.ZipFile(archive_path, "x", compression=zipfile.ZIP_DEFLATED) as archive:
            for path in archived:
                if path.is_file():
                    archive.write(path, path.relative_to(a.out).as_posix())
        print(stage + " archive:", archive_path)
    if summary["error"] is not None:
        print(stage + " refused:", summary["error"])
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
