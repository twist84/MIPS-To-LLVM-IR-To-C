#!/usr/bin/env python3
"""Observation-only P5s IR probes; no result substitution, no ABI changes."""
import json
from pathlib import Path
import re
import shutil
import subprocess

from build_vu1_aot import table_ir, digest
from vu1_register_pilot import receipt

COUNTERS = {
    "mul-reuse": ("vector_mul_calls", "exact_hits_64", "exact_hits_1024"),
    "memory-footprint": ("invocations", "read_before_write_words", "unique_written_words"),
}
# The existing diagnostic export transports exactly three uint64_t counters.
# Its historical JSON field names are decoded only against this experiment receipt.
TRANSPORT_FIELDS = ("mul4_calls", "correction_calls", "correction_lanes")


def code_identity(ir):
    match = re.search(r'(?m)^@vu1_code = private constant \[(\d+) x i8\] c"((?:\\[0-9A-Fa-f]{2})+)"', ir)
    if not match:
        raise ValueError("missing exact embedded VU1 code")
    data = bytes.fromhex(match[2].replace("\\", ""))
    if len(data) != int(match[1]):
        raise ValueError("embedded code size differs")
    result = 14695981039346656037
    for byte in data:
        result = ((result ^ byte) * 1099511628211) & ((1 << 64) - 1)
    return f"{result:016x}"


def counter(index, tag, amount="1"):
    return (f"  %{tag}_ptr = getelementptr [3 x i64], ptr @p5s_counts, i32 0, i32 {index}\n"
            f"  %{tag}_old = load i64, ptr %{tag}_ptr, align 8\n"
            f"  %{tag}_new = add i64 %{tag}_old, {amount}\n"
            f"  store i64 %{tag}_new, ptr %{tag}_ptr, align 8\n")


def accessor(index):
    lines = [f"define dso_local hidden void @ee_vu1_mul_profile_{index}(ptr %out) nounwind {{",
             "entry:"]
    for i in range(3):
        lines += [f"  %p{i} = getelementptr [3 x i64], ptr @p5s_counts, i32 0, i32 {i}",
                  f"  %v{i} = load i64, ptr %p{i}, align 8",
                  f"  %o{i} = getelementptr i64, ptr %out, i32 {i}",
                  f"  store i64 %v{i}, ptr %o{i}, align 8"]
    return "\n".join(lines + ["  ret void", "}", ""])


def mul_probe(ir):
    anchor = re.search(
        r"(?m)^define internal [^\n]* @vu_mul4\(<4 x i32> %lhs, <4 x i32> %rhs\) alwaysinline \{\nentry:\n", ir)
    if not anchor:
        raise ValueError("expected exact vector multiply entry")
    ir = ir[:anchor.end()] + "  call void @p5s_mul_observe(<4 x i32> %lhs, <4 x i32> %rhs)\n" + ir[anchor.end():]
    prefix = []
    body = ["define internal void @p5s_mul_observe(<4 x i32> %a, <4 x i32> %b) noinline nounwind {",
            "entry:", counter(0, "calls").rstrip(),
            "  %ak = bitcast <4 x i32> %a to i128",
            "  %bk = bitcast <4 x i32> %b to i128",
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
            "  %hash = xor i64 %x2, %x3"]
    for slot, size in enumerate((64, 1024), 1):
        prefix.append(f"@p5s_cache{slot} = internal global [{size} x {{i128, i128, i8}}] zeroinitializer, align 16")
        q = f"s{slot}"
        body += [
            f"  %{q}_idx = and i64 %hash, {size - 1}",
            f"  %{q}_a = getelementptr [{size} x {{i128, i128, i8}}], ptr @p5s_cache{slot}, i64 0, i64 %{q}_idx, i32 0",
            f"  %{q}_b = getelementptr [{size} x {{i128, i128, i8}}], ptr @p5s_cache{slot}, i64 0, i64 %{q}_idx, i32 1",
            f"  %{q}_valid = getelementptr [{size} x {{i128, i128, i8}}], ptr @p5s_cache{slot}, i64 0, i64 %{q}_idx, i32 2",
            f"  %{q}_old_a = load i128, ptr %{q}_a, align 1",
            f"  %{q}_old_b = load i128, ptr %{q}_b, align 1",
            f"  %{q}_old_valid = load i8, ptr %{q}_valid, align 1",
            f"  %{q}_eq_a = icmp eq i128 %{q}_old_a, %ak",
            f"  %{q}_eq_b = icmp eq i128 %{q}_old_b, %bk",
            f"  %{q}_eq = and i1 %{q}_eq_a, %{q}_eq_b",
            f"  %{q}_v = icmp ne i8 %{q}_old_valid, 0",
            f"  %{q}_hit = and i1 %{q}_eq, %{q}_v",
            f"  %{q}_inc = zext i1 %{q}_hit to i64",
            counter(slot, q + "_count", f"%{q}_inc").rstrip(),
            f"  store i128 %ak, ptr %{q}_a, align 1",
            f"  store i128 %bk, ptr %{q}_b, align 1",
            f"  store i8 1, ptr %{q}_valid, align 1"]
    return "\n".join(prefix) + "\n" + "\n".join(body + ["  ret void", "}", ""]) + ir, {
        "vector_mul_entry_sites": 1, "static_vector_mul_call_sites": ir.count("call { <4 x i32>, <4 x i1>, <4 x i1> } @vu_mul4("),
        "cache_policy": "direct-mapped, ordered raw 256-bit operand keys, exact equality"}


def memory_probe(ir, index):
    # Instrument every emitter-generated direct memory access. Refuse any
    # unexpected use of the data base or a derived pointer. XGKICK reads
    # through the host callback are explicitly outside this footprint.
    start = re.search(r"(?m)^define dso_local (?:hidden )?i32 @ee_vu1_program_" + str(index) +
                      r"\([^\n]*\) \{\nentry:\n", ir)
    if not start:
        raise ValueError("missing packaged program entry")
    end = ir.find("\n}\n", start.end())
    if end < 0:
        raise ValueError("missing program end")
    body = ir[start.end():end]
    pointers = {}
    reads = writes = 0
    output = []
    for line in body.splitlines():
        match = re.fullmatch(r"  (%[-\w.]+) = getelementptr i8, ptr %data, i32 (%[-\w.]+|\d+)", line)
        if match:
            if match[1] in pointers:
                raise ValueError("duplicate memory pointer")
            pointers[match[1]] = [match[2], 0]
        elif re.search(r"%data(?![-\w.])", line):
            raise ValueError("unclassified data-base use")
        used = [name for name in re.findall(r"%[-\w.]+", line) if name in pointers]
        if not match and used:
            access = re.fullmatch(
                r"  (?:(?:%[-\w.]+ = load (i32|<4 x i32>)), ptr (%[-\w.]+), align 1|"
                r"store (i32|<4 x i32>) .+, ptr (%[-\w.]+), align 1)", line)
            if not access or len(used) != 1:
                raise ValueError("unclassified derived memory-pointer use: " + line)
            read = access[1] is not None
            ty, pointer = (access[1], access[2]) if read else (access[3], access[4])
            offset, count = pointers[pointer]
            pointers[pointer][1] = count + 1
            words = 1 if ty == "i32" else 4
            output.append(f"  call void @p5s_mem_observe(i32 {offset}, i32 {words}, i1 {'false' if read else 'true'})")
            reads += int(read)
            writes += int(not read)
        output.append(line)
    if not pointers or any(count != 1 for _, count in pointers.values()) or not reads:
        raise ValueError("incomplete direct memory footprint")
    reset = "  store [4096 x i8] zeroinitializer, ptr @p5s_mem_flags, align 16\n" + counter(0, "invocation")
    ir = ir[:start.end()] + reset + "\n".join(output) + ir[end:]
    helper = """@p5s_mem_flags = internal global [4096 x i8] zeroinitializer, align 16
define internal void @p5s_mem_observe(i32 %offset, i32 %words, i1 %write) noinline nounwind {
entry:
  %first = lshr i32 %offset, 2
  br label %loop
loop:
  %i = phi i32 [0, %entry], [%next, %loop]
  %word = add i32 %first, %i
  %ptr = getelementptr [4096 x i8], ptr @p5s_mem_flags, i32 0, i32 %word
  %old = load i8, ptr %ptr, align 1
  %seen = icmp eq i8 %old, 0
  %not_write = xor i1 %write, true
  %new_read = and i1 %not_write, %seen
  %written_bits = and i8 %old, 2
  %not_written = icmp eq i8 %written_bits, 0
  %new_write = and i1 %write, %not_written
  %read_inc = zext i1 %new_read to i64
  %write_inc = zext i1 %new_write to i64
""" + counter(1, "read", "%read_inc") + counter(2, "write", "%write_inc") + """  %bit = select i1 %write, i8 2, i8 1
  %flags = or i8 %old, %bit
  store i8 %flags, ptr %ptr, align 1
  %next = add i32 %i, 1
  %done = icmp eq i32 %next, %words
  br i1 %done, label %exit, label %loop
exit:
  ret void
}
"""
    return helper + ir, {"direct_load_sites": reads, "direct_store_sites": writes,
                         "unique_pointer_sites": len(pointers),
                         "xgkick_callback_reads_excluded": True}


def instrument(ir, index, mode):
    if mode not in COUNTERS:
        raise ValueError("unknown IR probe mode")
    if "@p5s_" in ir or "@ee_vu1_mul_profile_" in ir:
        raise ValueError("expected uninstrumented packaged IR")
    source, detail = mul_probe(ir) if mode == "mul-reuse" else memory_probe(ir, index)
    return "@p5s_counts = internal global [3 x i64] zeroinitializer, align 8\n" + source + "\n" + accessor(index), detail


def mixed_table(count, selected):
    # Keep all other registration entries and objects byte-identical.
    source = table_ir(count, False, False)
    for index in sorted(selected):
        row = f"ptr @ee_vu1_program_{index}, ptr null"
        if source.count(row) != 1:
            raise ValueError("unexpected static registration table")
        source = source.replace(row, f"ptr @ee_vu1_program_{index}, ptr @ee_vu1_mul_profile_{index}")
        source = f"declare hidden void @ee_vu1_mul_profile_{index}(...)\n" + source
    return source


def build_inventory(control, out, targets, mode, clang):
    data = receipt(control)
    if data["register_pilots"] or data["interpreter_only"]:
        raise ValueError("unmodified static control required")
    if subprocess.check_output([clang, "--version"], text=True) != data["compiler"]:
        raise ValueError("diagnostic compiler differs from control")
    out.mkdir()
    (out / "ir").mkdir()
    selected = {}
    for index, row in enumerate(data["programs"]):
        source = control.parent / "ir" / f"program_{index}.ll"
        ir = source.read_text(encoding="utf-8")
        identity = (row["entry_pc"], code_identity(ir))
        dest = out / "ir" / source.name
        obj = out / row["object"]
        if identity in targets:
            if identity in (tuple(x["identity"]) for x in selected.values()):
                raise ValueError("duplicate target identity")
            changed, detail = instrument(ir, index, mode)
            dest.write_text(changed, encoding="utf-8")
            subprocess.run([clang, *data["compiler_flags"], "-c", str(dest), "-o", str(obj)], check=True)
            selected[index] = {"identity": identity, "detail": detail, "ir_sha256": digest(dest),
                               "object_sha256": digest(obj), "original_ir_sha256": row["ir_sha256"],
                               "original_object_sha256": row["object_sha256"]}
        else:
            shutil.copy2(source, dest)
            shutil.copy2(control.parent / row["object"], obj)
            if digest(dest) != row["ir_sha256"] or digest(obj) != row["object_sha256"]:
                raise ValueError("untouched object or IR differs")
    if {tuple(x["identity"]) for x in selected.values()} != targets:
        raise ValueError("both exact hot program identities required")
    ext = Path(data["programs"][0]["object"]).suffix
    table = out / "ir" / "table.ll"
    table.write_text(mixed_table(len(data["programs"]), selected), encoding="utf-8")
    subprocess.run([clang, *data["compiler_flags"], "-c", str(table), "-o", str(out / ("table" + ext))], check=True)
    shutil.copy2(control.parent / "vu1-objects.cmake", out / "vu1-objects.cmake")
    manifest = (out / "vu1-objects.cmake").read_text(encoding="utf-8")
    if any(f"${{CMAKE_CURRENT_LIST_DIR}}/{name}" not in manifest
           for name in ["table" + ext, *[row["object"] for row in data["programs"]]]):
        raise ValueError("static manifest not relocatable")
    result = {"mode": mode, "counter_names": COUNTERS[mode], "transport_fields": TRANSPORT_FIELDS,
              "control_receipt_sha256": digest(control), "selected": selected,
              "unchanged_program_objects": len(data["programs"]) - len(selected),
              "table_sha256": digest(out / ("table" + ext))}
    (out / "p5s-inventory.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    return result
