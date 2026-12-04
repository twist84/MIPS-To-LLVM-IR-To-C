"""P28: identify the actual late combat EE hot owners with the P20 exact runner."""
import csv
import hashlib
import json
from pathlib import Path
import re
import statistics
import zipfile

import ee_transfer_replay as feedback
import replay_ps2_patch_host_pgo as host

FIRST, LAST = 35000000, 39500000
HEADER = ("pc,calls,dispatches,instructions,idle_charged,native_boundary_ns,nested_ns").split(",")
FIELDS = HEADER[1:]
EXACT = feedback.EXACT
P27_SHA = "858915e486130dc5d23750ca1eaf9f95092cf50006ad5bbebdde020a55659baf"
P28_SHA = "7ae522b042ef18a126fc3ea9c079b7c4e6650ed79988193e60c30b791f61054b"
require = feedback.require


def restore_runner(archive_path, prior, out):
    identity = prior["runners"][EXACT]
    folder = out / "runner-retained-exact"
    folder.mkdir()
    files = {"ee_game_runner.exe": identity["sha256"], **identity["dependencies"]}
    require(all(Path(name).name == name for name in files), "invalid runner dependency name")
    with zipfile.ZipFile(archive_path) as archive:
        for name, value in files.items():
            data = archive.read("runner-" + EXACT + "/" + name)
            require(hashlib.sha256(data).hexdigest() == value, "P20 retained runner differs")
            (folder / name).write_bytes(data)
    runner = folder / "ee_game_runner.exe"
    verify_runner(runner, identity)
    return runner, identity


def verify_runner(runner, identity):
    require(feedback.digest(runner) == identity["sha256"] and
            host.dependencies(runner) == identity["dependencies"], "retained runner identity differs")


def parse_u32(value):
    n = int(value, 0) if isinstance(value, str) else value
    require(isinstance(n, int) and not isinstance(n, bool) and 0 <= n <= 0xffffffff and n % 4 == 0,
            "invalid PC")
    return n


def owner_index(metadata):
    owners = {}
    functions = metadata["functions"]
    require(len(functions) == metadata["function_count"] and functions, "invalid owner metadata")
    for fn in functions:
        owner = parse_u32(fn["vaddr"])
        name = Path(fn["ir_path"]).name
        require(name.endswith(".ll") and owner != 0, "invalid function owner")
        for pc in fn["block_pcs"]:
            owners.setdefault(parse_u32(pc), (owner, name))
    return owners


def parse_profile(path, stderr, owners, first=FIRST, last=LAST, *, nested_enabled=False):
    header = re.findall(r"(?m)^EE profile: (\d+) entry PCs, (\d+) guest instructions "
                        r"\(ranked by inclusive native boundary time; compilation excluded\) "
                        r"idle_charged=(\d+) nested_profile=(\d+) nested_ns=(\d+) native_ns=(\d+)\r?$", stderr)
    require(len(header) == 1, "missing or ambiguous PC profile summary")
    count, instructions, idle, nested_profile, nested, native = map(int, header[0])
    require(nested_profile == int(nested_enabled) and
            (0 < nested <= native if nested_enabled else nested == 0) and
            native > 0 and 0 < count <= 1000000,
            "unexpected PC profile accounting")
    rows = {}
    by_owner = {}
    with path.open(encoding="ascii", newline="") as stream:
        reader = csv.DictReader(stream)
        require(reader.fieldnames == HEADER, "PC profile columns differ")
        for row in reader:
            pc = parse_u32(row["pc"])
            data = {k: int(row[k]) for k in FIELDS}
            require(pc not in rows and data["calls"] > 0 and
                    all(n >= 0 for n in data.values()) and
                    data["idle_charged"] <= data["instructions"] and
                    0 <= data["nested_ns"] <= data["native_boundary_ns"] and
                    (nested_enabled or data["nested_ns"] == 0), "invalid PC profile row")
            owner, module = owners.get(pc, (0, "unresolved"))
            data.update(pc=pc, owner=owner, module=module)
            rows[pc] = data
            group = by_owner.setdefault((owner, module), dict.fromkeys(FIELDS, 0))
            for k in FIELDS:
                group[k] += data[k]
    totals = {k: sum(row[k] for row in rows.values()) for k in FIELDS}
    require(len(rows) == count and totals["instructions"] == instructions and
            totals["idle_charged"] == idle and totals["native_boundary_ns"] == native and
            totals["nested_ns"] == nested and totals["dispatches"] > 0 and
            totals["calls"] >= totals["dispatches"], "PC profile CSV totals differ")
    # Zero-dispatch retries may increase calls; do not assume one call per
    # ordinal. The native dispatch total must cover almost the entire window.
    require(last - first - 1024 <= totals["dispatches"] <= last - first + 1025,
            "late PC profile dispatch coverage differs")
    ranked = sorted((dict(data, owner=owner, module=module)
                     for (owner, module), data in by_owner.items()),
                    key=lambda row: (-row["native_boundary_ns"], row["owner"], row["module"]))
    return {"sha256": feedback.digest(path), "first": first, "last": last,
            "totals": totals, "unique_pcs": count, "unique_owners": len(ranked),
            "count_identity": count_identity(rows.values()),
            "nested_enabled": nested_enabled,
            "non_idle_instructions": instructions - idle,
            "unresolved_native_ns": sum(row["native_boundary_ns"] for row in ranked if not row["owner"]),
            "top_entries": sorted(rows.values(), key=lambda row: (-row["native_boundary_ns"], row["pc"]))[:100],
            "owners": ranked, "ownership_is_lookup_candidate": True}


def aggregate(profiles):
    require(len(profiles) == 2, "two late profiles required")
    joined = {}
    for index, profile in enumerate(profiles):
        for row in profile["owners"]:
            key = (row["owner"], row["module"])
            values = joined.setdefault(key, [None, None])
            values[index] = row
    result = []
    for (owner, module), rows in joined.items():
        times = [row["native_boundary_ns"] if row else 0 for row in rows]
        nested = [row["nested_ns"] if row else 0 for row in rows]
        residual = [t - n for t, n in zip(times, nested, strict=True)]
        attempts = [row["instructions"] - row["idle_charged"] if row else 0 for row in rows]
        result.append({"owner": owner, "module": module, "native_ns": times,
                       "non_idle_instructions": attempts,
                       "nested_ns": nested, "remaining_ns": residual,
                       "mean_nested_ns": statistics.mean(nested),
                       "mean_remaining_ns": statistics.mean(residual),
                       "mean_native_ns": statistics.mean(times)})
    return sorted(result, key=lambda row: (-row["mean_native_ns"], row["owner"], row["module"]))


def count_identity(rows):
    """Hash deterministic counts, not measured wall or nested time."""
    counts = [(parse_u32(row["pc"]), *(int(row[key]) for key in
               ("calls", "dispatches", "instructions", "idle_charged")))
              for row in rows]
    return hashlib.sha256(json.dumps(sorted(counts), separators=(",", ":")).encode()).hexdigest()


def read_p28(path, p20):
    import io
    require(feedback.digest(path) == P28_SHA, "P28 archive identity differs")
    with zipfile.ZipFile(path) as archive:
        require(len(archive.namelist()) == len(set(archive.namelist())) == 21 and
                archive.testzip() is None, "P28 archive integrity differs")
        report = json.loads(archive.read("relaxed-runtime.json"))
        require(report["error"] is None and
                report["p20_prior_sha256"] == feedback.P20_SHA and
                report["source"]["parent"] == "ae537f1fad1152cb8a8031551cde719f81109198" and
                report["runners"]["retained-exact"] == p20["runners"][EXACT] and
                report["exact_inventory"] == p20["native_shortcut"]["candidates"][EXACT]["inventory_sha256"] and
                all(report[key] == p20[key] for key in
                    ("inputs", "native_inventory", "library_sha256", "environment", "profile_sha256")),
                "P28 workload or runner identity differs")
        runs = report["late_profile_runs"]
        require([r["arm"] for r in runs] == ["control", "profile-1", "profile-2"] and
                all(r["exact"] for r in runs), "P28 exact gates incomplete")
        identities = []
        for row in runs[1:]:
            raw = archive.read(row["folder"] + "/report.json.pc-profile.csv")
            require(hashlib.sha256(raw).hexdigest() == row["profile"]["sha256"],
                    "P28 raw profile digest differs")
            reader = csv.DictReader(io.StringIO(raw.decode("ascii")))
            require(reader.fieldnames == HEADER, "P28 raw profile header differs")
            rows = list(reader)
            require(len(rows) == len({r["pc"] for r in rows}) == 2574 and
                    {k: sum(int(r[k]) for r in rows) for k in FIELDS} == row["profile"]["totals"],
                    "P28 raw profile counts differ")
            identities.append(count_identity(rows))
        require(identities[0] == identities[1], "P28 repeat counts differ")
        return identities[0]
