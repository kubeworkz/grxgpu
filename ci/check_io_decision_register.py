#!/usr/bin/env python3
"""Validate the IO decision register status table.

Checks that every decision row uses Open, In progress or Closed, that a closed
row has evidence, that IDs are unique, and that the status summary matches the
rows.

Run: python3 ci/check_io_decision_register.py
"""

import argparse
import re
import sys
from pathlib import Path

DEFAULT = "docs/proposals/g100_io_decision_register.md"
STATUSES = ("Open", "In progress", "Closed")
PLACEHOLDERS = {"", "—", "–", "-", "tbd", "n/a", "na", "none", "nil", "todo", "done"}
SUMMARY_RE = re.compile(
    r"^\|\s*(?:\*\*)?(Open|In progress|Closed|Total)(?:\*\*)?\s*"
    r"\|\s*(?:\*\*)?(\d+)(?:\*\*)?\s*\|$"
)


def check(path):
    errors = []
    seen = {}
    counts = {status: 0 for status in STATUSES}
    summary = {}

    lines = path.read_text(encoding="utf-8").splitlines()
    for lineno, line in enumerate(lines, 1):
        text = line.strip()

        summary_match = SUMMARY_RE.match(text)
        if summary_match:
            label, count = summary_match.groups()
            if label in summary:
                errors.append((lineno, "duplicate status summary row for {}".format(label)))
            summary[label] = int(count)
            continue

        if not text.startswith("| D-"):
            continue

        cells = [cell.strip() for cell in text.strip("|").split("|")]
        if len(cells) != 7:
            errors.append((lineno, "expected 7 columns, found {}".format(len(cells))))
            continue

        key, status, evidence = cells[0], cells[5], cells[6]
        if key in seen:
            errors.append((lineno, "duplicate row ID {} (first at line {})".format(key, seen[key])))
        else:
            seen[key] = lineno

        if status not in STATUSES:
            errors.append((lineno, "invalid status {!r} for {}; use Open, In progress or Closed".format(status, key)))
            continue

        counts[status] += 1
        if status == "Closed" and evidence.casefold() in PLACEHOLDERS:
            errors.append((lineno, "closed row {} needs evidence in Evidence and date".format(key)))

    if not seen:
        errors.append((1, "no decision rows found"))

    expected_total = sum(counts.values())
    for status in STATUSES:
        if summary.get(status) != counts[status]:
            errors.append((1, "summary says {} = {}, rows have {}".format(status, summary.get(status), counts[status])))
    if summary.get("Total") != expected_total:
        errors.append((1, "summary says Total = {}, rows have {}".format(summary.get("Total"), expected_total)))

    return errors, seen, counts


def main(argv=None):
    parser = argparse.ArgumentParser(description="Validate the IO decision register status table.")
    parser.add_argument("path", nargs="?", default=DEFAULT, help="register Markdown file")
    args = parser.parse_args(argv)

    path = Path(args.path)
    if not path.is_file():
        print("check_io_decision_register: {} does not exist".format(args.path), file=sys.stderr)
        return 2

    errors, seen, counts = check(path)
    for lineno, problem in errors:
        print("{}:{}: {}".format(path, lineno, problem))
    if errors:
        print("check_io_decision_register: FAIL - {} problem(s)".format(len(errors)), file=sys.stderr)
        return 1

    print("check_io_decision_register: OK - {} rows ({} open, {} in progress, {} closed)".format(
        len(seen), counts["Open"], counts["In progress"], counts["Closed"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
