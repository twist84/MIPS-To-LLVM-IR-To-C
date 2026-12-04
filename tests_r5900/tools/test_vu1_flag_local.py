"""ABI and positive admission tests for the architectural flag localization pass."""
import unittest

from vu1_flag_local import ABI_ARGS, FLAGS, transform

HELPERS = """define internal void @vu_q_sync(ptr %q, ptr %ready, ptr %pending,
    ptr %status, ptr %flags, i32 %now) alwaysinline {
entry:
  %r = load i32, ptr %ready, align 4
  %busy = icmp ne i32 %r, 0
  %due = icmp uge i32 %now, %r
  %commit = and i1 %busy, %due
  br i1 %commit, label %publish, label %done
publish:
  %v = load i32, ptr %pending, align 4
  store i32 %v, ptr %q, align 4
  %f = load i32, ptr %flags, align 4
  %old = load i32, ptr %status, align 4
  %cleared = and i32 %old, -49
  %merged = or i32 %cleared, %f
  store i32 %merged, ptr %status, align 4
  store i32 0, ptr %ready, align 4
  br label %done
done:
  ret void
}
define internal void @vu_q_wait(ptr %q, ptr %ready, ptr %pending,
    ptr %status, ptr %flags, ptr %cycle) alwaysinline {
  %now = load i32, ptr %cycle, align 4
  %r = load i32, ptr %ready, align 4
  %stall = icmp ugt i32 %r, %now
  %elapsed = select i1 %stall, i32 %r, i32 %now
  store i32 %elapsed, ptr %cycle, align 4
  %busy = icmp ne i32 %r, 0
  br i1 %busy, label %publish, label %done
publish:
  %v = load i32, ptr %pending, align 4
  store i32 %v, ptr %q, align 4
  %f = load i32, ptr %flags, align 4
  %old = load i32, ptr %status, align 4
  %cleared = and i32 %old, -49
  %merged = or i32 %cleared, %f
  store i32 %merged, ptr %status, align 4
  store i32 0, ptr %ready, align 4
  br label %done
done:
  ret void
}
"""


def fixture():
    return HELPERS + f"define dso_local hidden i32 @ee_vu1_program_52({ABI_ARGS}) {{\nentry:\n" + """
  %m = load i32, ptr %mac, align 4
  %s = load i32, ptr %status, align 4
  %c = load i32, ptr %clip, align 4
  %q_ready = alloca i32, align 4
  %q_pending = alloca i32, align 4
  %q_pending_flags = alloca i32, align 4
  store i32 0, ptr %q_ready, align 4
  call void @vu_q_sync(ptr %q, ptr %q_ready, ptr %q_pending, ptr %status, ptr %q_pending_flags, i32 %m)
  %cond = icmp eq i32 %m, 0
  br i1 %cond, label %ok, label %fail
ok:
  store i32 %c, ptr %mac, align 4
  ret i32 1
fail:
  ret i32 0
}
""".lstrip("\n")


class FlagLocalTests(unittest.TestCase):
    def test_positive_both_line_endings(self):
        for ending in ("\n", "\r\n"):
            result, evidence = transform(fixture().replace("\n", ending))
            self.assertEqual(evidence["returns"], 2)
            self.assertEqual(evidence["flags"]["status"]["q_calls"], 1)
            self.assertIn("ptr %flag_local_status, ptr %q_pending_flags", result)
            for flag in FLAGS:
                self.assertEqual(result.count(f"%flag_local_{flag} = alloca i32"), 1)
                for index in range(2):
                    self.assertIn(f"store i32 %flag_local_{flag}_out_{index}, ptr %{flag}, align 4", result)

    def test_pointer_escape_refused(self):
        with self.assertRaisesRegex(ValueError, "flag use"):
            transform(fixture().replace("  %cond =", "  call void @escape(ptr %mac)\n  %cond ="))

    def test_changed_helper_refused(self):
        with self.assertRaisesRegex(ValueError, "Q helper"):
            transform(fixture().replace("and i32 %old, -49", "and i32 %old, -17"))

    def test_unrecognized_abi_refused(self):
        with self.assertRaisesRegex(ValueError, "native ABI"):
            transform(fixture().replace("ptr %acc_overflow)", "ptr %other)"))


if __name__ == "__main__":
    unittest.main()
