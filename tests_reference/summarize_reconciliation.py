"""Summarize four-build aggregate reconciliation without private entry inventories."""
import argparse
import json
from pathlib import Path
import sys

import reconcile_discovery as rd

SCHEMA = 'ee-four-build-reconciliation-v1'
SCOPE = 'same_image_entry_reconciliation'


def validate_report(report):
    if (not isinstance(report, dict) or set(report) != {'schema', 'scope', 'builds'}
            or report['schema'] != SCHEMA or report['scope'] != SCOPE
            or not isinstance(report['builds'], dict)
            or set(report['builds']) != set(rd.BUILD_IDS)):
        raise ValueError('Unexpected four-build report format')
    result = {}
    for build in rd.BUILD_IDS:
        counts = report['builds'][build]
        if (not isinstance(counts, dict) or set(counts) != set(rd.KEYS)
                or any(type(value) is not int or not 0 <= value <= rd.MAX_ENTRIES
                       for value in counts.values())):
            raise ValueError('Invalid aggregate fields')
        result[build] = rd.read_aggregate(f'{key}={value}' for key, value in counts.items())
    return result


def fraction(numerator, denominator):
    # A zero denominator means unavailable, not zero coverage.
    return None if denominator == 0 else {'numerator': numerator, 'denominator': denominator}


def summarize_build(counts):
    shared = sum(counts[key] for key in rd.SHARED)
    reference_only = sum(counts[key] for key in rd.REFERENCE[3:])
    production_only = sum(counts[key] for key in rd.PRODUCTION[3:])
    union = shared + reference_only + production_only
    review = {key: counts[key] for key in (*rd.SHARED[1:], *rd.REFERENCE[3:], *rd.PRODUCTION[3:])}
    # Review buckets are disjoint, but their evidence columns are not.
    reference_evidence = {
        bucket: {label: counts[f'{bucket}_reference_{label}'] for label in rd.REF_LABELS}
        for bucket in (*rd.SHARED[1:], *rd.REFERENCE[3:])
    }
    production_evidence = {
        bucket: {label: counts[f'{bucket}_{label}'] for label in rd.PROD_LABELS}
        for bucket in (*rd.SHARED[1:], *rd.PRODUCTION[3:])
    }
    return {
        'production_entries': counts['production_entries'],
        'reference_records': counts['reference_records'],
        'union_records': union,
        'shared_entries': shared,
        'shared_retained': counts['shared_retained'],
        'reference_only_records': reference_only,
        'production_only_entries': production_only,
        'review_records': sum(review.values()),
        'review_buckets': review,
        'coverage': {
            'production_shared': fraction(shared, counts['production_entries']),
            'reference_shared': fraction(shared, counts['reference_records']),
            'retained_reference_shared': fraction(counts['shared_retained'],
                counts['shared_retained'] + counts['reference_only_retained']),
            'union_shared': fraction(shared, union),
        },
        'reference_review_evidence_nonexclusive': reference_evidence,
        'production_review_evidence_nonexclusive': production_evidence,
        'historical_observations': {key: counts[key] for key in rd.HISTORY},
    }


def summarize(report):
    validated = validate_report(report)
    return {'schema': 'ee-four-build-review-v1', 'scope': SCOPE,
            'builds': {key: summarize_build(counts) for key, counts in validated.items()}}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('report', type=Path)
    args = parser.parse_args()
    try:
        report = rd.parse_json(rd.read_limited(args.report, rd.MAX_LIST))
        result = summarize(report)
    except (ValueError, OSError, UnicodeError, RecursionError):
        print('Invalid or unreadable reconciliation report', file=sys.stderr)
        return 1
    print(json.dumps(result, indent=2))
    return 0


if __name__ == '__main__':
    sys.exit(main())
