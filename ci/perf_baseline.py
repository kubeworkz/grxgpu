"""Perf-regression baselines: golden rtlsim cycle counts per benchmark.

Baselines live in the SOURCE tree at ci/perf/baselines/<category>.json (canonical
sorted JSON, one file per category). They are read by ci/test_runner.py's
perf_gate check and (re)written only by `pytest --update-baselines`; CI
never writes them. See docs/designs/continuous_integration.md §3.4.

The harness runs from a build tree, so the source root is resolved from the
build tree's config.mk (VORTEX_HOME) — baselines are source data, not copied
into build/, so an update lands directly on the golden a human then reviews.
That value is written by whichever shell configured the build, so it is tried
in each spelling the path can take and only accepted if it is a real source
tree; see _source_root.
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


# What makes a directory the Vortex source root. config.mk itself probes
# VX_config.toml to decide whether its VORTEX_HOME is a source tree (see its
# `ifeq (,$(wildcard $(VORTEX_HOME)/VX_config.toml))` fallback), so we use the
# same marker plus the test data this module reads.
_ROOT_MARKERS = ("VX_config.toml", os.path.join("ci", "testcases"))


def _looks_like_source_root(path):
    try:
        return all(os.path.exists(os.path.join(path, m)) for m in _ROOT_MARKERS)
    except (OSError, ValueError):
        return False


def _drive_path_variants(raw):
    """Equivalent spellings of a drive-anchored path across shells.

    The same absolute location is written /c/Users/me by MSYS (Git Bash, which
    is what configures the build on Windows), /mnt/c/Users/me by WSL, and
    C:/Users/me by Windows Python. config.mk holds whichever shell configured
    the build, so a test run under a different shell needs the translation.
    """
    posix = raw.replace("\\", "/")
    variants = [posix]
    m = re.match(r"^/([A-Za-z])(/.*)$", posix)      # MSYS: /c/Users/me
    if m:
        drive, rest = m.group(1).lower(), m.group(2)
        variants += ["/mnt/" + drive + rest, drive.upper() + ":" + rest]
    m = re.match(r"^([A-Za-z]):(/.*)$", posix)      # Windows: C:/Users/me
    if m:
        drive, rest = m.group(1).lower(), m.group(2)
        variants += ["/" + drive + rest, "/mnt/" + drive + rest]
    return variants


def _config_mk_roots():
    """Candidate roots spelled by VORTEX_HOME in the build tree's config.mk."""
    roots = []
    try:
        with open("config.mk") as fh:
            for line in fh:
                m = re.match(r"\s*VORTEX_HOME\s*(?:\?=|:=|=)\s*(\S+)", line)
                if not m:
                    continue
                value = m.group(1)
                if "$(" in value:   # make-time fallback expression, not a path
                    continue
                roots.extend(_drive_path_variants(value))
    except OSError:
        pass
    return roots


def _source_root():
    """Source repo root: the first candidate that is actually a source tree.

    The harness runs from a build tree, so config.mk is the authority on where
    the source lives — but its VORTEX_HOME is only meaningful to the shell that
    configured the build. Reading the string and returning it blindly sends
    baselines to a path that does not exist in the current environment (MSYS
    spelling under WSL), which makes an update write nowhere useful and a read
    look like an empty baseline set. So every spelling is tried and only a
    directory that carries the source tree's markers is accepted; the build
    tree's own parent and this file's parent are the fallbacks.
    """
    here = os.path.dirname(os.path.abspath(__file__))
    candidates = _config_mk_roots()
    candidates += [os.getcwd(),
                   os.path.dirname(os.path.abspath(os.getcwd())),
                   os.path.dirname(here)]
    seen = set()
    for cand in candidates:
        root = os.path.normpath(os.path.abspath(cand))
        if root in seen:
            continue
        seen.add(root)
        if _looks_like_source_root(root):
            return root
    # Nothing validated: fall back to the compiled-in layout (ci/ -> repo root)
    # rather than a build-tree path, so errors still name a source path.
    return os.path.normpath(os.path.dirname(here))


BASELINE_DIR = os.path.join(_source_root(), "ci", "perf", "baselines")


def _path(category):
    return os.path.join(BASELINE_DIR, category + ".json")


def config_hash(case):
    """Fingerprint the run inputs; a change invalidates the stored cycles."""
    key = "|".join([case.app, case.args, case.configs,
                    repr(sorted(case.shape.items()))])
    return hashlib.sha256(key.encode()).hexdigest()[:16]


def load(category):
    try:
        with open(_path(category)) as fh:
            return json.load(fh)
    except OSError:
        return {}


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
        merged = load(category)
        for cid, entry in entries.items():
            cur = merged.setdefault(cid, {})
            cur.update(entry)  # entry carries this-run's xlen key + metadata
        os.makedirs(BASELINE_DIR, exist_ok=True)
        with open(_path(category), "w") as fh:
            json.dump(merged, fh, indent=2, sort_keys=True)
            fh.write("\n")
    _pending.clear()
