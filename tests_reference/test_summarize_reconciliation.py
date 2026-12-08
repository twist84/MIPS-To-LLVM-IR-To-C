"""Synthetic aggregate-review contracts, without executable input files."""
import copy
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

import reconcile_discovery as rd
import summarize_reconciliation as sr


def fixture():
    counts = dict.fromkeys(rd.KEYS, 0)
    counts.update(production_entries=10, reference_records=14, shared_retained=5,
                  shared_withheld=1, shared_conflicting=1, reference_only_retained=4,
                  reference_only_withheld=2, reference_only_conflicting=1,
                  production_only_mapped=2, production_only_unmapped=1,
                  reference_only_retained_reference_pointer_only=3,
                  reference_only_retained_reference_mixed_pointer=3,
                  reference_only_withheld_reference_path_hint=2,
                  production_only_mapped_runtime_cache_miss=1,
                  production_only_mapped_runtime_table_sibling=1,
                  production_only_mapped_multiple_sources=1,
                  production_only_unmapped_unattributed=1,
                  historical_records=2, historical_matched=1,
                  historical_outside_inventory=1)
    return {'schema': sr.SCHEMA, 'scope': sr.SCOPE,
            'builds': {key: dict(counts) for key in rd.BUILD_IDS}}


class ReviewTests(unittest.TestCase):
    def test_partitions(self):
        review = sr.summarize(fixture())['builds']['usa_retail']
        self.assertEqual((review['shared_entries'], review['reference_only_records'],
                          review['production_only_entries'], review['union_records']), (7, 7, 3, 17))
        self.assertEqual(review['review_records'], 12)
        self.assertEqual(sum(review['review_buckets'].values()), 12)
        self.assertEqual(review['coverage']['production_shared'], sr.fraction(7, 10))
        self.assertEqual(review['coverage']['reference_shared'], sr.fraction(7, 14))
        self.assertEqual(review['coverage']['retained_reference_shared'], sr.fraction(5, 9))
        self.assertEqual(review['coverage']['union_shared'], sr.fraction(7, 17))

    def test_overlapping_evidence(self):
        review = sr.summarize(fixture())['builds']['usa_retail']
        evidence = review['reference_review_evidence_nonexclusive']['reference_only_retained']
        self.assertEqual(evidence['pointer_only'], 3)
        self.assertEqual(evidence['mixed_pointer'], 3)
        self.assertEqual(review['review_buckets']['reference_only_retained'], 4)
        self.assertEqual(review['historical_observations']['historical_outside_inventory'], 1)
        self.assertEqual(review['production_review_evidence_nonexclusive']['production_only_mapped']['multiple_sources'], 1)

    def test_empty_denominator(self):
        report = fixture()
        report['builds']['europe_beta'] = dict.fromkeys(rd.KEYS, 0)
        builds = sr.summarize(report)['builds']
        self.assertEqual(tuple(builds), rd.BUILD_IDS)
        self.assertEqual(builds['europe_beta']['review_records'], 0)
        self.assertTrue(all(value is None for value in builds['europe_beta']['coverage'].values()))
        self.assertEqual(builds['usa_retail']['review_records'], 12)

    def test_invalid_format(self):
        for key, value in [('schema', 'other'), ('scope', 'cross_image'), ('builds', {})]:
            with self.subTest(key=key), self.assertRaises(ValueError):
                sr.summarize({**fixture(), key: value})
        with self.assertRaises(ValueError):
            sr.summarize({**fixture(), 'private_path': 'not allowed'})

    def test_invalid_counts(self):
        for key, value in [('production_entries', True), ('production_entries', 10.0),
                           ('production_entries', -1), ('production_entries', 11),
                           ('reference_only_retained_reference_pointer_only', 5),
                           ('historical_matched', 2), ('unknown', 0)]:
            report = fixture()
            report['builds']['usa_retail'][key] = value
            with self.subTest(key=key, value=value), self.assertRaises(ValueError):
                sr.summarize(report)
        report = fixture()
        del report['builds']['usa_retail']['reference_records']
        with self.assertRaises(ValueError):
            sr.summarize(report)

    def test_determinism_and_no_input_mutation(self):
        report = fixture()
        before = copy.deepcopy(report)
        reordered = dict(reversed(list(report['builds'].items())))
        self.assertEqual(json.dumps(sr.summarize(report)),
                         json.dumps(sr.summarize({**report, 'builds': reordered})))
        self.assertEqual(report, before)

    def test_cli_and_duplicate_property_refusal(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'report.json'
            path.write_text(json.dumps(fixture()), encoding='utf-8')
            command = [sys.executable, '-W', 'error', sr.__file__, str(path)]
            result = subprocess.run(command, capture_output=True, check=True)
            self.assertEqual(json.loads(result.stdout), sr.summarize(fixture()))
            self.assertNotIn(str(path).encode(), result.stdout)
            path.write_text('{"schema":"one","schema":"two"}', encoding='utf-8')
            rejected = subprocess.run(command, capture_output=True, check=False)
            self.assertEqual(rejected.returncode, 1)
            self.assertEqual(rejected.stdout, b'')


if __name__ == '__main__':
    unittest.main(verbosity=2)
