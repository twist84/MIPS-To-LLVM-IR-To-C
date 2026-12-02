"""Exact, opt-in tail split of the generated EE instruction counter."""

import re


# Match the entire unshadowed counter, including the observation order.
# A changed generator, shadow accounting or alternate layout is ineligible.
COUNTER = b"""define internal void @ee_count_guest_instruction(ptr %rt, i32 %pc, i32 %opcode) {
entry:
  %valid_rt = icmp ne ptr %rt, null
  br i1 %valid_rt, label %count, label %done
count:
  %counter_ptr = getelementptr i8, ptr %rt, i64 ATTEMPT
  %old_count = load i64, ptr %counter_ptr
  %new_count = add i64 %old_count, 1
  store i64 %new_count, ptr %counter_ptr
  %ref_counter_ptr = getelementptr i8, ptr %rt, i64 SLOT
  %ref_old = load i64, ptr %ref_counter_ptr
  %ref_new = add i64 %ref_old, 1
  store i64 %ref_new, ptr %ref_counter_ptr
  %observer_ptr = getelementptr i8, ptr %rt, i64 OBSERVER
  %trace_ptr = getelementptr i8, ptr %rt, i64 TRACE
  %observer = load ptr, ptr %observer_ptr
  %trace = load ptr, ptr %trace_ptr
  %has_observer = icmp ne ptr %observer, null
  %has_trace = icmp ne ptr %trace, null
  %enabled = or i1 %has_observer, %has_trace
  br i1 %enabled, label %publish, label %done
publish:
  %published_count = load i64, ptr %counter_ptr
  %published_slot = load i64, ptr %ref_counter_ptr
  call void @ee_publish_instruction_observation(ptr %rt, i32 %pc, i32 %opcode, i32 0, i64 %published_count, i64 %published_slot)
  br label %done
done:
  ret void
}
"""

PUBLISH = b"define internal void @ee_publish_instruction_observation(ptr %rt, i32 %pc, i32 %opcode, i32 %kind, i64 %attempt, i64 %slot) noinline cold {"
TAIL = b"ee_publish_count_tail"
PATTERN = re.compile(
    b"^" + re.escape(COUNTER)
    .replace(b"ATTEMPT", rb"(?P<attempt>[0-9]+)")
    .replace(b"SLOT", rb"(?P<slot>[0-9]+)")
    .replace(b"OBSERVER", rb"(?P<observer>[0-9]+)")
    .replace(b"TRACE", rb"(?P<trace>[0-9]+)"),
    re.M,
)


def counter_tail(raw):
    """Leave counter increments, gates, and observer/trace semantics intact."""
    if re.search(rb"@ee_publish_count_tail(?![\w.$])", raw):
        return raw, []
    matches = list(PATTERN.finditer(raw))
    if len(matches) != 1 or raw.count(PUBLISH) != 1:
        return raw, []
    match = matches[0]
    if len({int(value) for value in match.groupdict().values()}) != 4:
        return raw, []
    original = match[0]
    start = original.index(b"publish:\n")
    end = original.index(b"done:\n", start)
    publication = original[start + len(b"publish:\n"):end]
    fast = (original[:start] +
            b"publish:\n"
            b"  musttail call void @ee_publish_count_tail(ptr %rt, i32 %pc, i32 %opcode)\n"
            b"  ret void\n" + original[end:])
    cold = (b"define internal void @ee_publish_count_tail(ptr %rt, i32 %pc, i32 %opcode) noinline cold {\n"
            b"entry:\n"
            b"  %counter_ptr = getelementptr i8, ptr %rt, i64 " + match["attempt"] + b"\n"
            b"  %ref_counter_ptr = getelementptr i8, ptr %rt, i64 " + match["slot"] + b"\n" +
            publication.replace(b"  br label %done\n", b"  ret void\n") +
            b"}\n")
    return raw[:match.start()] + fast + b"\n" + cold + raw[match.end():], [
        "ee_count_guest_instruction"]
