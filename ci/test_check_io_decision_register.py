"""Tests for ci/check_io_decision_register.py.

Each case copies the real register into a throwaway path and mutates that copy,
so the tracked register is never edited.

Run directly:  python3 -m pytest ci/test_check_io_decision_register.py -q
"""

import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CHECKER = ROOT / "ci/check_io_decision_register.py"
REGISTER = ROOT / "docs/proposals/g100_io_decision_register.md"


def run(path):
    return subprocess.run([sys.executable, str(CHECKER), str(path)],
                          capture_output=True, text=True)


def write_copy(tmp_path, text):
    path = tmp_path / "register.md"
    path.write_text(text, encoding="utf-8")
    return path


def test_invalid_status_rejected(tmp_path):
    text = REGISTER.read_text(encoding="utf-8")
    assert "| Open | — |" in text
    path = write_copy(tmp_path, text.replace("| Open | — |", "| Waiting | — |", 1))
    result = run(path)
    assert result.returncode == 1, result.stdout + result.stderr
    assert "invalid status" in result.stdout
    assert "Waiting" in result.stdout


def test_closed_row_without_evidence_rejected(tmp_path):
    text = REGISTER.read_text(encoding="utf-8")
    path = write_copy(tmp_path, text.replace("| Open | — |", "| Closed | — |", 1))
    result = run(path)
    assert result.returncode == 1, result.stdout + result.stderr
    assert "closed row D-01 needs evidence" in result.stdout


def test_summary_mismatch_rejected(tmp_path):
    text = REGISTER.read_text(encoding="utf-8")
    assert "| Open | 48 |" in text
    path = write_copy(tmp_path, text.replace("| Open | 48 |", "| Open | 47 |", 1))
    result = run(path)
    assert result.returncode == 1, result.stdout + result.stderr
    assert "summary says Open = 47, rows have 48" in result.stdout


def test_duplicate_id_rejected(tmp_path):
    text = REGISTER.read_text(encoding="utf-8")
    assert "| D-02 |" in text
    path = write_copy(tmp_path, text.replace("| D-02 |", "| D-01 |", 1))
    result = run(path)
    assert result.returncode == 1, result.stdout + result.stderr
    assert "duplicate row ID D-01" in result.stdout


def test_valid_closed_row_passes(tmp_path):
    text = REGISTER.read_text(encoding="utf-8")
    text = text.replace("| Open | — |", "| Closed | 2026-12-22 review.md §2 |", 1)
    text = text.replace("| Open | 48 |", "| Open | 47 |", 1)
    text = text.replace("| Closed | 0 |", "| Closed | 1 |", 1)
    path = write_copy(tmp_path, text)
    result = run(path)
    assert result.returncode == 0, result.stdout + result.stderr
    assert "OK - 48 rows (47 open, 0 in progress, 1 closed)" in result.stdout
