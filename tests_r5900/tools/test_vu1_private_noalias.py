import unittest

from vu1_flag_local import ABI_ARGS
from vu1_private_noalias import PRIVATE, transform


class Vu1PrivateNoaliasTests(unittest.TestCase):
    def fixture(self):
        return f"define dso_local hidden i32 @ee_vu1_program_52({ABI_ARGS}) {{\nentry:\n  ret i32 1\n}}\n"

    def test_exact_private_arguments(self):
        source = self.fixture()
        result, evidence = transform(source)
        self.assertEqual(result.count("ptr noalias %"), len(PRIVATE))
        for name in PRIVATE:
            self.assertRegex(result, r"ptr noalias %" + name + r"[,)]")
        for name in ("data", "kick", "kick_context", "efu"):
            self.assertRegex(result, r"ptr %" + name + r"[,)]")
        self.assertEqual(evidence["private_noalias"], list(PRIVATE))
        self.assertEqual(result.split("entry:\n")[1], source.split("entry:\n")[1])

    def test_line_endings_and_dynamic_export(self):
        source = self.fixture().replace("hidden", "dllexport").replace("_52(", "(")
        self.assertEqual(transform(source), transform(source.replace("\n", "\r\n")))

    def test_refuse_changed_signature_and_double_transform(self):
        source = self.fixture()
        with self.assertRaises(ValueError):
            transform(source.replace("ptr %data", "ptr %other"))
        with self.assertRaises(ValueError):
            transform(transform(source)[0])


if __name__ == "__main__":
    unittest.main()
