"""Focused tests for exact Windows fixture routing and bundle refusal."""

import copy
import unittest

from backend_fixture_bundle import require_identity, reuse_windows_bundle


class FixtureBundleTest(unittest.TestCase):
    def setUp(self):
        self.producer = {"revision": "parent", "r5900": "child",
                         "image": {"ImageOS": "win25-vs2026", "ImageVersion": "20261207.335.1",
                                   "RUNNER_ARCH": "X64", "RUNNER_OS": "Windows"}}
        self.consumer = copy.deepcopy(self.producer)

    def test_same_image_reuses_exact_bundle(self):
        self.assertTrue(reuse_windows_bundle(self.producer, self.consumer))

    def test_different_image_requires_rebuild(self):
        self.consumer["image"]["ImageVersion"] = "20261129.326.1"
        self.assertFalse(reuse_windows_bundle(self.producer, self.consumer))

    def test_revision_or_platform_mismatch_refused_even_on_different_image(self):
        for field, change in (("revision", "other-parent"), ("r5900", "other-child"),
                              ("ImageOS", "other-os"), ("RUNNER_ARCH", "ARM64")):
            with self.subTest(field=field):
                consumer = copy.deepcopy(self.consumer)
                consumer["image"]["ImageVersion"] = "20261129.326.1"
                target = consumer if field in consumer else consumer["image"]
                target[field] = change
                with self.assertRaisesRegex(ValueError, field):
                    reuse_windows_bundle(self.producer, consumer)

    def test_invalid_runner_refused(self):
        self.consumer["image"]["ImageVersion"] = ""
        with self.assertRaisesRegex(ValueError, "Invalid Windows fixture runner record"):
            reuse_windows_bundle(self.producer, self.consumer)

    def test_bundle_identity_stays_exact(self):
        expected = {"schema": "ps2-ci-backend-inputs-v1", "revision": "parent",
                    "fixture_key": "fixture", "compiler_sha256": "compiler"}
        require_identity(expected, dict(expected), "Fixture bundle identity")
        for field in expected:
            with self.subTest(field=field):
                changed = dict(expected)
                changed[field] = "different"
                with self.assertRaisesRegex(ValueError, field):
                    require_identity(expected, changed, "Fixture bundle identity")
        missing = dict(expected)
        del missing["fixture_key"]
        with self.assertRaisesRegex(ValueError, "fixture_key"):
            require_identity(expected, missing, "Fixture bundle identity")


if __name__ == "__main__":
    unittest.main()
