"""Perf-regression baselines: golden rtlsim cycle counts per benchmark.

Baselines live in the SOURCE tree at ci/perf/baselines/<category>.json (canonical
sorted JSON, one file per category). They are read by ci/test_runner.py's
perf_gate check and (re)written only by `pytest --update-baselines`; CI
never writes them. See docs/designs/continuous_integration.md §3.4.

The harness runs from a build tree, so the source root is resolved from the
build tree's config.mk (VORTEX_HOME) — baselines are source data, not copied
into build/, so an update lands directly on the golden a human then reviews.
That value holds the shell that configured the build, so _source_root tries the
spellings it can take and accepts only one that is a source tree.
"""

import collections
import hashlib
import json
import os
import re

# Perf-regression tolerance: cycles must stay within +/-2% of baseline. The
# upper bound is the regression gate; the lower bound is the ratchet — an
# improvement beyond it must update the baseline so the gain is locked in and a
# later silent regression back toward the old number is still caught.
TOLERANCE = 0.02


def _is_source_root(path):
    """config.mk's own probe for a VORTEX_HOME that holds a source tree."""
    return os.path.exists(os.path.join(path, "VX_config.toml"))


def _shell_spellings(raw):
    """One drive path as MSYS, WSL and Windows Python each write it."""
    posix = raw.replace("\\", "/")
    m = re.match(r"^(?:/([A-Za-z])|([A-Za-z]):)(/.*)?$", posix)
    if not m:
        return [posix]
    drive, rest = (m.group(1) or m.group(2)).lower(), m.group(3) or ""
    return [posix, "/mnt/" + drive + rest, drive.upper() + ":" + rest]


def _source_root():
    """Source repo root: the config.mk VORTEX_HOME spelling that is a tree.

    config.mk records the VORTEX_HOME of the shell that configured the build, so
    its path can be meaningless to the run that reads it — an MSYS /c/... path
    does not exist under WSL — and an unreadable one leaves the baseline set
    silently empty. Try each spelling, accept only a source tree, and fall back
    to the build tree's parent for a build configured without config.mk.
    """
    candidates = []
    try:
        with open("config.mk") as fh:
            for line in fh:
                m = re.match(r"\s*VORTEX_HOME\s*(?:\?=|:=|=)\s*(\S+)", line)
                if m:
                    candidates += _shell_spellings(m.group(1))
    except OSError:
        pass
    candidates.append(os.path.dirname(os.path.abspath(os.getcwd())))
    here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    for cand in candidates + [here]:
        root = os.path.normpath(os.path.abspath(cand))
        if _is_source_root(root):
            return root
    return os.path.normpath(here)


BASELINE_DIR = os.path.join(_source_root(), "ci", "perf", "baselines")


class BaselineError(Exception):
    """A baseline directory, file or entry is missing, unreadable or malformed."""


def _path(category):
    return os.path.join(BASELINE_DIR, category + ".json")


def config_hash(case):
    """Fingerprint the run inputs; a change invalidates the stored cycles."""
    key = "|".join([case.app, case.args, case.configs,
                    repr(sorted(case.shape.items()))])
    return hashlib.sha256(key.encode()).hexdigest()[:16]


def _read(category, required):
    path = _path(category)
    try:
        with open(path) as fh:
            return json.load(fh)
    except FileNotFoundError:
        if required:
            raise BaselineError(
                "no baseline file at {} — the goldens are source data, so a "
                "missing one is a broken checkout, not an empty gate; restore "
                "it, or record it with pytest --update-baselines".format(path))
        return {}
    except OSError as exc:
        raise BaselineError("cannot read {}: {}".format(path, exc))
    except ValueError as exc:
        raise BaselineError("{} is not valid JSON: {}".format(path, exc))


def load(category, required=True):
    """This category's goldens. A missing set is an error by default."""
    if required and not os.path.isdir(BASELINE_DIR):
        raise BaselineError(
            "baseline directory {} does not exist (source root {}) — the "
            "goldens are source data, so an absent set would silently disable "
            "the perf gate; restore it, or record it with pytest "
            "--update-baselines".format(BASELINE_DIR, _source_root()))
    return _read(category, required)


def golden(case, xlen):
    """The case's recorded entry, validated, or a BaselineError."""
    path = _path(case.category)
    entry = load(case.category).get(case.id)
    if entry is None:
        raise BaselineError("{}: no entry in {} — record it with pytest "
                            "--update-baselines".format(case.id, path))
    ref = entry.get(str(xlen))
    if not isinstance(ref, dict) or not all(
            isinstance(ref.get(key), int) for key in ("cycles", "instrs")):
        raise BaselineError("{}: the xlen {} entry in {} has no integer "
                            "cycles/instrs — regenerate it with pytest "
                            "--update-baselines".format(case.id, xlen, path))
    return entry


# --update-baselines accumulates here across the session; conftest flushes once.
_pending = collections.defaultdict(dict)


def record(case, xlen, cycles, instrs):
    entry = _pending[case.category].setdefault(case.id, {
        "app": case.app, "args": case.args, "configs": case.configs,
        "config_hash": config_hash(case),
    })
    entry["app"], entry["args"] = case.app, case.args
    entry["configs"], entry["config_hash"] = case.configs, config_hash(case)
    entry[str(xlen)] = {"cycles": int(cycles), "instrs": int(instrs)}


def flush():
    """Merge pending records into the per-category files (preserving other xlens)."""
    for category, entries in _pending.items():
        merged = load(category, required=False)
        for cid, entry in entries.items():
            cur = merged.setdefault(cid, {})
            cur.update(entry)  # entry carries this-run's xlen key + metadata
        os.makedirs(BASELINE_DIR, exist_ok=True)
        with open(_path(category), "w") as fh:
            json.dump(merged, fh, indent=2, sort_keys=True)
            fh.write("\n")
    _pending.clear()
