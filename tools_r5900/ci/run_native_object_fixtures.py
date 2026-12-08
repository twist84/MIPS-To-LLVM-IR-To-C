#!/usr/bin/env python3
"""Require executed passes from all three SDK native-object fixtures."""
import subprocess
import sys
from pathlib import Path

from c6_ctest_evidence import require_executed

REQUIRED = {"ps2_backend_native_emit", "ps2_backend_native_batch",
            "ps2_backend_native_link"}


def main():
    build = Path(sys.argv[1]).resolve()
    report = build / "native-object-fixtures.xml"
    report.unlink(missing_ok=True)
    subprocess.run(
        ["ctest", "--test-dir", str(build), "--output-on-failure",
         "--no-tests=error", "-R", "^ps2_backend_native_(emit|batch|link)$",
         "--output-junit", str(report)],
        check=True,
    )
    count = require_executed(report, REQUIRED, required_tests=REQUIRED)
    print(f"Native object fixture executed passes: {count}/{len(REQUIRED)}")


if __name__ == "__main__":
    main()
