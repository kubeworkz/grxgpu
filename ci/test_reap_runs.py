"""Tests for ci/reap_runs.py.

The job cancels workflow runs, so the selection rule and the escalation are
driven against a recording client rather than the API: what matters is which
runs are picked -- never this run, never another run of the same commit -- and
that a run ignoring a plain cancel is force-cancelled.

Run directly:  python3 -m pytest ci/test_reap_runs.py -q
"""

import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import reap_runs  # noqa: E402

OWN_SHA = "1" * 40
OTHER_SHA = "2" * 40


def own_run(run_id=100, status="in_progress", event="push",
            created_at="2026-11-30T22:00:00Z"):
    return make_run(run_id, sha=OWN_SHA, status=status, created_at=created_at,
                    event=event)


def make_run(run_id, sha=OTHER_SHA, status="queued", created_at=None, event="push"):
    return {
        "id": run_id,
        "head_sha": sha,
        "status": status,
        "conclusion": None,
        "created_at": created_at or "2026-11-30T21:%02d:00Z" % (run_id % 60),
        "event": event,
    }


class FakeClient:
    """Serves run state and records what was asked of it."""

    def __init__(self, own, runs, conclude_plain=None, per_workflow=None):
        self.requests = []
        self.listed = list(runs)
        self.per_workflow = per_workflow or {}
        # Every run the client can be asked about, however it was listed.
        known = list(runs) + [run for batch in self.per_workflow.values()
                              for run in batch]
        self.state = {run["id"]: dict(run) for run in known}
        self.state[own["id"]] = dict(own)
        # Which plain cancels conclude; the rest need the force.
        self.conclude_plain = (set(self.state) if conclude_plain is None
                               else set(conclude_plain))

    def run(self, run_id):
        return dict(self.state[run_id])

    def runs(self, workflow, branch):
        return list(self.per_workflow.get(workflow, self.listed))

    def cancel(self, run_id, force=False):
        self.requests.append(("force-cancel" if force else "cancel", run_id))
        if force or run_id in self.conclude_plain:
            self.state[run_id] = dict(self.state[run_id], status="completed",
                                      conclusion="cancelled")
        return {}


def no_sleep(_seconds):
    return None


def call(client, *extra):
    return reap_runs.main(["--run-id", "100", "--branch", "feature", "--workflow",
                           "ci.yml"] + list(extra), client=client,
                          sleep=no_sleep, log=lambda _message: None)


def test_selects_only_older_runs_of_other_commits():
    own = own_run()
    runs = [
        make_run(80, created_at="2026-11-30T20:00:00Z", status="completed"),
        make_run(90, created_at="2026-11-30T21:00:00Z"),
        make_run(95, sha=OWN_SHA, created_at="2026-11-30T21:30:00Z"),
        make_run(110, created_at="2026-11-30T23:00:00Z"),
    ]
    picked = reap_runs.superseded(runs + [own], own)
    assert [run["id"] for run in picked] == [90]


def test_same_commit_push_and_pull_request_never_cancel_each_other():
    own = own_run()
    sibling = make_run(99, sha=OWN_SHA, event="pull_request",
                       created_at="2026-11-30T21:59:00Z")
    older = make_run(98, created_at="2026-11-30T21:00:00Z")
    picked = reap_runs.superseded([sibling, older, own], own)
    assert [run["id"] for run in picked] == [98]


def test_equal_creation_stamp_falls_back_to_the_lower_id():
    own = own_run()
    same_stamp_newer = make_run(101, created_at="2026-11-30T22:00:00Z")
    same_stamp_older = make_run(99, created_at="2026-11-30T22:00:00Z")
    picked = reap_runs.superseded(
        [same_stamp_newer, same_stamp_older, own], own)
    assert [run["id"] for run in picked] == [99]


def test_plain_cancel_is_escalated_only_for_the_run_that_needs_it():
    own = own_run()
    runs = [make_run(90, created_at="2026-11-30T20:00:00Z"),
            make_run(91, created_at="2026-11-30T21:00:00Z")]
    client = FakeClient(own, runs, conclude_plain={90})
    assert call(client, "--grace", "0") == 0
    assert client.requests == [("cancel", 90), ("cancel", 91),
                               ("force-cancel", 91)]
    assert client.state[91]["conclusion"] == "cancelled"


def test_no_force_when_the_plain_cancel_concludes():
    own = own_run()
    runs = [make_run(90, created_at="2026-11-30T20:00:00Z")]
    client = FakeClient(own, runs, conclude_plain={90})
    assert call(client, "--grace", "30") == 0
    assert client.requests == [("cancel", 90)]


def test_nothing_superseded_makes_no_requests():
    own = own_run()
    client = FakeClient(own, [make_run(99, sha=OWN_SHA)])
    assert call(client, "--grace", "0") == 0
    assert client.requests == []


def test_unreadable_run_list_warns_and_keeps_the_run_green(monkeypatch):
    warnings = []
    monkeypatch.setattr(reap_runs, "warn", warnings.append)

    class Broken(FakeClient):
        def runs(self, workflow, branch):
            raise OSError("HTTP 502")

    own = make_run(100, status="in_progress")
    assert call(Broken(own, []), "--grace", "0") == 0
    assert len(warnings) == 1
    assert "502" in warnings[0]


def test_reaps_superseded_runs_of_every_named_workflow():
    own = own_run()
    ci_old = make_run(90, created_at="2026-11-30T20:00:00Z")
    gate_old = dict(make_run(91, event="pull_request",
                             created_at="2026-11-30T20:30:00Z"),
                    name="Synth Gate")
    gate_sibling = dict(make_run(92, sha=OWN_SHA, event="pull_request"),
                        name="Synth Gate")
    client = FakeClient(own, [ci_old],
                        per_workflow={"ci.yml": [ci_old],
                                      "synth-gate.yml": [gate_old,
                                                         gate_sibling]})
    # call() already names ci.yml; the extra names the second workflow.
    assert call(client, "--grace", "0", "--workflow", "synth-gate.yml") == 0
    assert [run_id for _, run_id in client.requests] == [90, 91]


def test_defaults_to_ci_only():
    own = own_run()
    ci_old = make_run(90, created_at="2026-11-30T20:00:00Z")
    gate_old = make_run(91, event="pull_request",
                        created_at="2026-11-30T20:30:00Z")
    client = FakeClient(own, [ci_old],
                        per_workflow={"ci.yml": [ci_old],
                                      "synth-gate.yml": [gate_old]})
    assert call(client, "--grace", "0") == 0
    assert [run_id for _, run_id in client.requests] == [90]
