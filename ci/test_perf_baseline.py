"""Tests for the perf-baseline loader's failure paths.

An absent or unreadable baseline set used to come back as an empty dict, so
every `perf_gate` case claimed "no perf baseline" and a mis-resolved source
root looked like a broken gate instead of a broken path. Each test below pins
one of those paths to a BaselineError that names what is missing, plus the two
behaviours that must keep working: a valid entry, and the record-mode write
into a category that does not exist yet.

They run against a temporary baseline directory, so the checked-in goldens are
never written. The last two only read them, through the same validated path: one
catches a corrupted or half-written file reaching the repository, the other
catches a case whose run config no longer matches the goldens that record it.

Run directly:  python3 -m pytest ci/test_perf_baseline.py -q
"""

import collections
import json
import sys
from pathlib import Path
from types import SimpleNamespace

import pytest

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "ci"))

import perf_baseline as pb  # noqa: E402
import testcase as tc  # noqa: E402

CASE = SimpleNamespace(category="cat", id="cat:case:rtlsim", app="app", args="",
                       configs="", shape={})


@pytest.fixture
def goldens(tmp_path, monkeypatch):
    """Point the loader at a throwaway baseline directory."""
    monkeypatch.setattr(pb, "BASELINE_DIR", str(tmp_path))
    monkeypatch.setattr(pb, "_pending", collections.defaultdict(dict))
    return tmp_path


def _write(directory, entries):
    (directory / "cat.json").write_text(json.dumps(entries))


def _entry(cycles=10, instrs=20):
    return {"32": {"cycles": cycles, "instrs": instrs}, "config_hash": "abc"}


def test_missing_directory_is_an_error(goldens):
    absent = goldens / "absent"
    pb.BASELINE_DIR = str(absent)
    with pytest.raises(pb.BaselineError) as err:
        pb.load("cat")
    assert str(absent / "cat.json") in str(err.value)
    assert "no baseline file" in str(err.value)


def test_missing_category_file_is_an_error(goldens):
    with pytest.raises(pb.BaselineError) as err:
        pb.load("cat")
    assert str(goldens / "cat.json") in str(err.value)


def test_missing_entry_is_an_error(goldens):
    _write(goldens, {"cat:other:rtlsim": _entry()})
    with pytest.raises(pb.BaselineError) as err:
        pb.golden(CASE, 32)
    assert CASE.id in str(err.value)
    assert "no entry in" in str(err.value)


def test_invalid_json_is_an_error(goldens):
    (goldens / "cat.json").write_text("{not json")
    with pytest.raises(pb.BaselineError) as err:
        pb.load("cat")
    assert "not valid JSON" in str(err.value)


def test_unreadable_file_is_an_error(goldens):
    # A directory where the category file belongs: open() fails for a reason
    # other than absence, on every platform.
    (goldens / "cat.json").mkdir()
    with pytest.raises(pb.BaselineError) as err:
        pb.load("cat")
    assert "cannot read" in str(err.value)


@pytest.mark.parametrize("record", [
    {"cycles": "fast", "instrs": 20},
    {"cycles": 10},
    {"cycles": 10.5, "instrs": 20},
    {"32": None},
])
def test_entry_without_integer_numbers_is_an_error(goldens, record):
    _write(goldens, {CASE.id: {"32": record, "config_hash": "abc"}})
    with pytest.raises(pb.BaselineError) as err:
        pb.golden(CASE, 32)
    assert "no integer cycles/instrs" in str(err.value)


def test_valid_entry_returns_its_record(goldens):
    _write(goldens, {CASE.id: _entry(cycles=1234, instrs=5678)})
    entry, ref = pb.golden(CASE, 32)
    assert ref == {"cycles": 1234, "instrs": 5678}
    assert entry["config_hash"] == "abc"


def test_record_mode_creates_an_absent_directory(goldens):
    fresh = goldens / "fresh"
    pb.BASELINE_DIR = str(fresh)
    pb.record(CASE, 32, cycles=42, instrs=7)
    pb.flush()
    written = json.loads((fresh / "cat.json").read_text())
    assert written[CASE.id]["32"] == {"cycles": 42, "instrs": 7}


def test_checkout_baselines_load_and_are_well_formed():
    """The goldens in this checkout parse through the validated reader."""
    directory = Path(pb.BASELINE_DIR)
    assert directory.is_dir(), "resolved baseline directory: {}".format(directory)
    categories = sorted(p.stem for p in directory.glob("*.json"))
    assert categories, "no baseline files under {}".format(directory)
    for category in categories:
        entries = pb.load(category)
        assert entries, "{} has no entries".format(category)
        for case_id, entry in entries.items():
            assert isinstance(entry.get("config_hash"), str), case_id
            for key, record in entry.items():
                if not key.isdigit():
                    continue
                assert isinstance(record.get("cycles"), int), case_id
                assert isinstance(record.get("instrs"), int), case_id


def test_every_perf_gate_case_matches_its_golden_config_hash():
    """A case whose run config changed must fail here, not in its cell.

    The harness compares this hash before it runs anything, but only after the
    cell has queued, built that config's model and started the app. A config
    pin that lands without re-recorded goldens is visible from the YAML and the
    JSON alone, so it belongs in the toolchain-free checks job.
    """
    stale = []
    total = 0
    for case in tc.load_all():
        if case.check != "perf_gate":
            continue
        total += 1
        try:
            entry, _ = pb.golden(case, 32)
        except pb.BaselineError as exc:
            stale.append("{}: {}".format(case.id, exc))
            continue
        recorded, current = entry.get("config_hash"), pb.config_hash(case)
        if recorded != current:
            stale.append("{}: configs {!r} hash to {}, goldens were recorded "
                         "for {}".format(case.id, case.configs, current, recorded))
    assert not stale, (
        "{}/{} perf_gate cases have stale goldens (config hash mismatch or no "
        "entry):\n  {}\nre-record them with: pytest ci -m perf_gate "
        "--update-baselines".format(len(stale), total, "\n  ".join(stale)))
