#!/usr/bin/env python3
"""Exact isolated LLVM IR multiply memoisation; unchanged arithmetic on misses."""
import json
from pathlib import Path
import re
import shutil
import subprocess

from build_vu1_aot import digest
from vu1_register_pilot import receipt
from vu1_reuse_probe import code_identity, counter, accessor, mixed_table, TRANSPORT_FIELDS

MODES = ("mul-cache-64", "mul-cache-256", "mul-cache-1024", "booth-cache-1024", "scalar-reuse")
P5U_MODES = ("scalar-cache-16", "scalar-cache-64", "scalar-cache-256",
             "mul-cache-256", "mul-cache-shared-256", "mul-cache-packed-256", "site-reuse")
from vu1_site_analysis import instrument_site, SITE_COUNTERS

SCALAR_COUNTERS = ("scalar_mul_calls", "exact_hits_64", "exact_hits_1024")
MUL_TYPE = "{ <4 x i32>, <4 x i1>, <4 x i1> }"
MUL_ARGS = "<4 x i32> %lhs, <4 x i32> %rhs"
BOOTH_ARGS = "<4 x i32> %ma, <4 x i32> %mb, <4 x i64> %full, <4 x i1> %needs"


def key_hash(a, b):
    # Same ordered 256-bit hash as the P5s recurrence profiler.
    return [
        f"  %ak = bitcast <4 x i32> %{a} to i128",
        f"  %bk = bitcast <4 x i32> %{b} to i128",
        "  %al = trunc i128 %ak to i64",
        "  %ah0 = lshr i128 %ak, 64",
        "  %ah = trunc i128 %ah0 to i64",
        "  %bl = trunc i128 %bk to i64",
        "  %bh0 = lshr i128 %bk, 64",
        "  %bh = trunc i128 %bh0 to i64",
        "  %h0 = mul i64 %al, 6364136223846793005",
        "  %h1 = mul i64 %ah, 1442695040888963407",
        "  %h2 = mul i64 %bl, 3935559000370003845",
        "  %h3 = mul i64 %bh, 2862933555777941757",
        "  %x0 = xor i64 %h0, %h1", "  %x1 = xor i64 %h2, %h3",
        "  %x2 = xor i64 %x0, %x1", "  %x3 = lshr i64 %x2, 33",
        "  %hash = xor i64 %x2, %x3",
    ]


def wrap_cache(ir, entries, booth=False):
    if entries not in (64, 256, 1024):
        raise ValueError("unsupported capacity")
    name = "vu_mul_correct4" if booth else "vu_mul4"
    ty, args = ("<4 x i64>", BOOTH_ARGS) if booth else (MUL_TYPE, MUL_ARGS)
    attr = "noinline" if booth else "alwaysinline"
    definition = f"define internal {ty} @{name}({args}) {attr} {{\nentry:\n"
    if ir.count(definition) != 1 or "@p5t_exact_" in ir or "@p5t_cache" in ir:
        raise ValueError("unexpected original exact multiply helper")
    exact = "p5t_exact_" + name
    # Only the definition is renamed. Existing callers now use the wrapper.
    ir = ir.replace(definition, definition.replace("@" + name + "(", "@" + exact + "("), 1)
    # The full product and mask are also compared in the correction cache.
    # No assumptions about the relationship between helper arguments.
    fields = ([("a", "i128", "%ak"), ("b", "i128", "%bk"),
               ("full", "<4 x i64>", "%full"), ("mask", "i8", "%mask8"),
               ("valid", "i8", "1"), ("result", "<4 x i64>", "%computed")]
              if booth else
              [("a", "i128", "%ak"), ("b", "i128", "%bk"),
               ("valid", "i8", "1"), ("bits", "<4 x i32>", "%bits"),
               ("overflow", "i8", "%overflow8"), ("underflow", "i8", "%underflow8")])
    entry_type = "{" + ", ".join(field[1] for field in fields) + "}"
    table = f"[{entries} x {entry_type}]"
    lines = [
        # Isolated per native thread, even if a diagnostic object is reused
        # by more than one backend. No shared mutable cache state.
        f"@p5t_cache = internal thread_local global {table} zeroinitializer, align 16",
        f"define internal {ty} @{name}({args}) {attr} {{",
        "entry:",
        *key_hash("ma" if booth else "lhs", "mb" if booth else "rhs"),
    ]
    if booth:
        lines += ["  %mask4 = bitcast <4 x i1> %needs to i4",
                  "  %mask8 = zext i4 %mask4 to i8",
                  "  %mask64 = zext i8 %mask8 to i64",
                  "  %combined_hash = xor i64 %hash, %mask64"]
    lines.append(f"  %slot = and i64 %{ 'combined_hash' if booth else 'hash' }, {entries - 1}")
    for i, (field, field_ty, _) in enumerate(fields):
        lines.append(f"  %{field}_ptr = getelementptr {table}, ptr @p5t_cache, i64 0, i64 %slot, i32 {i}")
    keys = fields[:4] if booth else fields[:2]
    conditions = []
    for field, field_ty, value in keys:
        lines.append(f"  %{field}_old = load {field_ty}, ptr %{field}_ptr, align 1")
        if field_ty == "<4 x i64>":
            lines += [f"  %{field}_old_bits = bitcast <4 x i64> %{field}_old to i256",
                      f"  %{field}_new_bits = bitcast <4 x i64> {value} to i256",
                      f"  %{field}_eq = icmp eq i256 %{field}_old_bits, %{field}_new_bits"]
        else:
            lines.append(f"  %{field}_eq = icmp eq {field_ty} %{field}_old, {value}")
        conditions.append(f"%{field}_eq")
    lines += ["  %valid_old = load i8, ptr %valid_ptr, align 1",
              "  %valid_eq = icmp eq i8 %valid_old, 1"]
    conditions.append("%valid_eq")
    prior = conditions[0]
    for i, condition in enumerate(conditions[1:]):
        current = f"%all{i}"
        lines.append(f"  {current} = and i1 {prior}, {condition}")
        prior = current
    lines += [f"  br i1 {prior}, label %hit, label %miss", "hit:"]
    if booth:
        lines += ["  %cached = load <4 x i64>, ptr %result_ptr, align 1",
                  "  ret <4 x i64> %cached"]
    else:
        lines += ["  %cached_bits = load <4 x i32>, ptr %bits_ptr, align 1"]
        for flag in ("overflow", "underflow"):
            lines += [f"  %cached_{flag}8 = load i8, ptr %{flag}_ptr, align 1",
                      f"  %cached_{flag}4 = trunc i8 %cached_{flag}8 to i4",
                      f"  %cached_{flag} = bitcast i4 %cached_{flag}4 to <4 x i1>"]
        lines += [f"  %c0 = insertvalue {ty} poison, <4 x i32> %cached_bits, 0",
                  f"  %c1 = insertvalue {ty} %c0, <4 x i1> %cached_overflow, 1",
                  f"  %c2 = insertvalue {ty} %c1, <4 x i1> %cached_underflow, 2",
                  f"  ret {ty} %c2"]
    lines += ["miss:", f"  %computed = call {ty} @{exact}({args})"]
    if not booth:
        lines.append(f"  %bits = extractvalue {ty} %computed, 0")
        for i, flag in enumerate(("overflow", "underflow"), 1):
            lines += [f"  %{flag} = extractvalue {ty} %computed, {i}",
                      f"  %{flag}4 = bitcast <4 x i1> %{flag} to i4",
                      f"  %{flag}8 = zext i4 %{flag}4 to i8"]
    # Valid is set last; the original arithmetic result is returned on miss.
    for field, field_ty, value in sorted(fields, key=lambda field: field[0] == "valid"):
        lines.append(f"  store {field_ty} {value}, ptr %{field}_ptr, align 1")
    lines += [f"  ret {ty} %computed", "}", ""]
    return "\n".join(lines) + ir, {
        "helper": name, "entries": entries, "exact_ordered_key": True,
        "key_bits": 516 if booth else 256,
        "preserved_outputs": ["corrected_products"] if booth else ["result_bits", "overflow", "underflow"],
        "thread_local": True, "instrumented_counters": False,
        "miss": exact,
    }


def scalar_probe(ir, index):
    anchor = "product:\n  %p = call { i32, i1, i1 } @ee_cop1_mul_bits(i32 %a, i32 %b)\n"
    if ir.count(anchor) != 1:
        raise ValueError("unexpected scalar VU FMAC multiply site")
    ir = ir.replace(anchor, anchor.replace("product:\n", "product:\n  call void @p5t_scalar_observe(i32 %a, i32 %b)\n"), 1)
    lines = ["@p5s_counts = internal global [3 x i64] zeroinitializer, align 8"]
    for n, size in enumerate((64, 1024), 1):
        lines.append(f"@p5t_scalar{n} = internal global [{size} x {{i64, i8}}] zeroinitializer, align 8")
    lines += ["define internal void @p5t_scalar_observe(i32 %a, i32 %b) noinline nounwind {",
              "entry:", counter(0, "calls").rstrip(),
              "  %a64 = zext i32 %a to i64", "  %b64 = zext i32 %b to i64",
              "  %upper = shl i64 %a64, 32", "  %key = or i64 %upper, %b64",
              "  %hash0 = mul i64 %key, 6364136223846793005",
              "  %hash1 = lshr i64 %hash0, 33", "  %hash = xor i64 %hash0, %hash1"]
    for n, size in enumerate((64, 1024), 1):
        q = f"s{n}"
        table = f"[{size} x {{i64, i8}}]"
        lines += [f"  %{q}_slot = and i64 %hash, {size - 1}",
                  f"  %{q}_key = getelementptr {table}, ptr @p5t_scalar{n}, i64 0, i64 %{q}_slot, i32 0",
                  f"  %{q}_valid = getelementptr {table}, ptr @p5t_scalar{n}, i64 0, i64 %{q}_slot, i32 1",
                  f"  %{q}_old = load i64, ptr %{q}_key, align 1",
                  f"  %{q}_v = load i8, ptr %{q}_valid, align 1",
                  f"  %{q}_eq = icmp eq i64 %{q}_old, %key",
                  f"  %{q}_ok = icmp eq i8 %{q}_v, 1",
                  f"  %{q}_hit = and i1 %{q}_eq, %{q}_ok",
                  f"  %{q}_inc = zext i1 %{q}_hit to i64",
                  counter(n, q + "_count", f"%{q}_inc").rstrip(),
                  f"  store i64 %key, ptr %{q}_key, align 1",
                  f"  store i8 1, ptr %{q}_valid, align 1"]
    return "\n".join(lines + ["  ret void", "}", ""]) + ir + "\n" + accessor(index), {
        "diagnostic_only": True, "ordered_key_bits": 64, "entries": [64, 1024]}


def scalar_cache(ir, entries):
    """Wrap only the scalar VU FMAC product, not unrelated COP1 callers."""
    if entries not in (16, 64, 256):
        raise ValueError("unsupported scalar capacity")
    anchor = "product:\n  %p = call { i32, i1, i1 } @ee_cop1_mul_bits(i32 %a, i32 %b)\n"
    if ir.count(anchor) != 1:
        raise ValueError("unexpected scalar VU FMAC multiply site")
    ir = ir.replace(anchor, anchor.replace("@ee_cop1_mul_bits", "@p5u_scalar_mul"), 1)
    table = f"[{entries} x {{i64, i64}}]"
    ty = "{ i32, i1, i1 }"
    lines = [
        f"@p5u_scalar_table = internal thread_local global {table} zeroinitializer, align 16",
        f"define internal {ty} @p5u_scalar_mul(i32 %a, i32 %b) noinline {{",
        "entry:",
        "  %a64 = zext i32 %a to i64",
        "  %b64 = zext i32 %b to i64",
        "  %upper = shl i64 %a64, 32",
        "  %key = or i64 %upper, %b64",
        "  %hash0 = mul i64 %key, 6364136223846793005",
        "  %hash1 = lshr i64 %hash0, 33",
        "  %hash = xor i64 %hash0, %hash1",
        f"  %slot = and i64 %hash, {entries - 1}",
        f"  %slot_ptr = getelementptr {table}, ptr @p5u_scalar_table, i64 0, i64 %slot",
        "  %key_ptr = getelementptr {i64, i64}, ptr %slot_ptr, i32 0, i32 0",
        "  %payload_ptr = getelementptr {i64, i64}, ptr %slot_ptr, i32 0, i32 1",
        "  %old_key = load i64, ptr %key_ptr, align 8",
        "  %old_payload = load i64, ptr %payload_ptr, align 8",
        "  %eq = icmp eq i64 %old_key, %key",
        "  %valid_bits = and i64 %old_payload, 17179869184",
        "  %valid = icmp ne i64 %valid_bits, 0",
        "  %matched = and i1 %eq, %valid",
        "  br i1 %matched, label %hit, label %miss",
        "hit:",
        "  %bits = trunc i64 %old_payload to i32",
        "  %oshift = lshr i64 %old_payload, 32",
        "  %ushift = lshr i64 %old_payload, 33",
        "  %o = trunc i64 %oshift to i1",
        "  %u = trunc i64 %ushift to i1",
        f"  %r0 = insertvalue {ty} poison, i32 %bits, 0",
        f"  %r1 = insertvalue {ty} %r0, i1 %o, 1",
        f"  %r2 = insertvalue {ty} %r1, i1 %u, 2",
        f"  ret {ty} %r2",
        "miss:",
        f"  %computed = call {ty} @ee_cop1_mul_bits(i32 %a, i32 %b)",
        f"  %result = extractvalue {ty} %computed, 0",
        f"  %overflow = extractvalue {ty} %computed, 1",
        f"  %underflow = extractvalue {ty} %computed, 2",
        "  %bits64 = zext i32 %result to i64",
        "  %o64 = zext i1 %overflow to i64",
        "  %u64 = zext i1 %underflow to i64",
        "  %opack = shl i64 %o64, 32",
        "  %upack = shl i64 %u64, 33",
        "  %flags = or i64 %opack, %upack",
        "  %raw = or i64 %bits64, %flags",
        "  %payload = or i64 %raw, 17179869184",
        "  store i64 %key, ptr %key_ptr, align 8",
        "  store i64 %payload, ptr %payload_ptr, align 8",
        f"  ret {ty} %computed",
        "}", "",
    ]
    return "\n".join(lines) + ir, {
        "helper": "vu_fmac product", "entries": entries, "entry_bytes": 16,
        "exact_ordered_key": True, "key_bits": 64, "thread_local": True,
        "preserved_outputs": ["result_bits", "overflow", "underflow"],
        "instrumented_counters": False, "miss": "ee_cop1_mul_bits",
    }


def vector_layout_candidate(ir, mode):
    transformed, detail = wrap_cache(ir, 256)
    if mode == "mul-cache-shared-256":
        signature = f"define internal {MUL_TYPE} @vu_mul4({MUL_ARGS}) alwaysinline"
        if transformed.count(signature) != 1:
            raise ValueError("unexpected vector cache wrapper")
        transformed = transformed.replace(signature, signature.replace("alwaysinline", "noinline"), 1)
        detail["experiment"] = "shared wrapper; unchanged layout and hash"
    elif mode == "mul-cache-packed-256":
        original = "{i128, i128, i8, <4 x i32>, i8, i8}"
        table = f"[256 x {original}]"
        if transformed.count(table) != 7:
            raise ValueError("unexpected vector cache table references")
        transformed = transformed.replace(table, f"[256 x <{original}>]")
        detail["experiment"] = "packed entry; unchanged hash and wrapper"
        detail["entry_bytes"] = 51
    else:
        raise ValueError("unsupported vector layout experiment")
    return transformed, detail


def instrument(ir, index, mode, selector=None):
    if mode == "packed-correction":
        from vu1_packed_correction import packed_correction
        return packed_correction(ir)
    if mode not in (*MODES, *P5U_MODES) or any(marker in ir for marker in
            ("@p5t_", "@p5s_", "@p5u_", "@ee_vu1_mul_profile_")):
        raise ValueError("unexpected mode or previously instrumented IR")
    if mode == "scalar-reuse":
        return scalar_probe(ir, index)
    if mode == "site-reuse":
        return instrument_site(ir, index, selector)
    if mode.startswith("scalar-cache-"):
        return scalar_cache(ir, int(mode.rsplit("-", 1)[1]))
    if mode in ("mul-cache-shared-256", "mul-cache-packed-256"):
        return vector_layout_candidate(ir, mode)
    return wrap_cache(ir, int(mode.rsplit("-", 1)[1]), mode.startswith("booth-"))


def build_inventory(control, out, targets, mode, clang, selectors=None):
    data = receipt(control)
    if data["register_pilots"] or data["interpreter_only"]:
        raise ValueError("unmodified native static control required")
    if subprocess.check_output([clang, "--version"], text=True) != data["compiler"]:
        raise ValueError("compiler differs from control")
    out.mkdir()
    (out / "ir").mkdir()
    selected = {}
    for index, row in enumerate(data["programs"]):
        source = control.parent / "ir" / f"program_{index}.ll"
        ir = source.read_text(encoding="utf-8")
        identity = (row["entry_pc"], code_identity(ir))
        dest, obj = out / "ir" / source.name, out / row["object"]
        if identity in targets:
            if identity in (tuple(x["identity"]) for x in selected.values()):
                raise ValueError("duplicate program identity")
            transformed, detail = instrument(ir, index, mode, (selectors or {}).get(identity))
            dest.write_text(transformed, encoding="utf-8")
            subprocess.run([clang, *data["compiler_flags"], "-c", str(dest), "-o", str(obj)], check=True)
            selected[index] = {"identity": identity, "detail": detail, "ir_sha256": digest(dest),
                               "object_sha256": digest(obj), "original_ir_sha256": row["ir_sha256"],
                               "original_object_sha256": row["object_sha256"],
                               "object_bytes": obj.stat().st_size,
                               "original_object_bytes": (control.parent / row["object"]).stat().st_size}
        else:
            shutil.copy2(source, dest)
            shutil.copy2(control.parent / row["object"], obj)
            if digest(dest) != row["ir_sha256"] or digest(obj) != row["object_sha256"]:
                raise ValueError("untouched object or IR differs")
    if {tuple(x["identity"]) for x in selected.values()} != targets:
        raise ValueError("all selected exact program identities required")
    ext = Path(data["programs"][0]["object"]).suffix
    table = out / "ir" / "table.ll"
    if mode in ("scalar-reuse", "site-reuse"):
        table.write_text(mixed_table(len(data["programs"]), selected), encoding="utf-8")
        subprocess.run([clang, *data["compiler_flags"], "-c", str(table), "-o", str(out / ("table" + ext))], check=True)
    else:
        shutil.copy2(control.parent / "ir" / "table.ll", table)
        shutil.copy2(control.parent / ("table" + ext), out / ("table" + ext))
        if digest(out / ("table" + ext)) != data["table_sha256"]:
            raise ValueError("registration table differs")
    shutil.copy2(control.parent / "vu1-objects.cmake", out / "vu1-objects.cmake")
    manifest = (out / "vu1-objects.cmake").read_text(encoding="utf-8")
    if any(f"${{CMAKE_CURRENT_LIST_DIR}}/{name}" not in manifest
           for name in ["table" + ext, *[row["object"] for row in data["programs"]]]):
        raise ValueError("static manifest not relocatable")
    result = {"mode": mode, "control_receipt_sha256": digest(control), "selected": selected,
              "unchanged_program_objects": len(data["programs"]) - len(selected),
              "table_sha256": digest(out / ("table" + ext)),
              "counter_names": SITE_COUNTERS if mode == "site-reuse" else SCALAR_COUNTERS if mode == "scalar-reuse" else [],
              "transport_fields": TRANSPORT_FIELDS if mode in ("scalar-reuse", "site-reuse") else []}
    (out / "p5t-inventory.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    return result
