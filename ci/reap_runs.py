"""Cancel this branch's older non-terminal runs of the named workflows.

The ci-<ref> and synth-gate-<ref> concurrency groups cancel a run that is still
pending, but a run whose jobs have already materialised and are waiting for a
runner survives both the group's cancel and a plain cancel request. It keeps
its queue slots behind a long nightly until somebody force-cancels it -- a
Synth Gate job waits half an hour for the runner a CI cell waits for -- so the
run that supersedes it does the force from a hosted runner, since clearing work
that waits for the self-hosted runner cannot itself queue for that runner.

Runs at this commit are left alone, in either workflow. The push and the
pull_request run of one commit are separate pieces of work -- see the
pr-coverage job -- so cancelling either for the other would drop that coverage.

Requests are reported, never assumed: a run that does not reach `completed` is
named in a warning, and an API failure warns and lets this run continue, since
the run this job belongs to gains nothing from failing over housekeeping it
could not do.
"""

import argparse
import json
import os
import time
import urllib.error
import urllib.parse
import urllib.request

TERMINAL = "completed"
POLL_SECONDS = 5


def superseded(runs, own):
    """The runs of this branch that `own` replaces, oldest first."""
    picked = []
    for run in runs:
        if run["id"] == own["id"] or run["status"] == TERMINAL:
            continue
        if run["head_sha"] == own["head_sha"]:
            continue
        if (run["created_at"], run["id"]) >= (own["created_at"], own["id"]):
            continue
        picked.append(run)
    return sorted(picked, key=lambda r: (r["created_at"], r["id"]))


class Client:
    """The small slice of the Actions API this needs."""

    def __init__(self, api, repo, token, timeout=30):
        self.api = api.rstrip("/")
        self.repo = repo
        self.token = token
        self.timeout = timeout

    def request(self, method, path):
        req = urllib.request.Request(
            "%s/repos/%s%s" % (self.api, self.repo, path), method=method)
        req.add_header("Authorization", "Bearer " + self.token)
        req.add_header("Accept", "application/vnd.github+json")
        with urllib.request.urlopen(req, timeout=self.timeout) as response:
            payload = response.read().decode()
        return json.loads(payload) if payload.strip() else {}

    def run(self, run_id):
        return self.request("GET", "/actions/runs/%d" % run_id)

    def runs(self, workflow, branch):
        found, page = [], 1
        while True:
            body = self.request(
                "GET",
                "/actions/workflows/%s/runs?branch=%s&per_page=50&page=%d"
                % (urllib.parse.quote(workflow, safe="/"),
                   urllib.parse.quote(branch, safe="/"), page))
            batch = body.get("workflow_runs", [])
            found += batch
            if len(batch) < 50:
                return found
            page += 1

    def cancel(self, run_id, force=False):
        verb = "force-cancel" if force else "cancel"
        return self.request("POST", "/actions/runs/%d/%s" % (run_id, verb))


def warn(message):
    print("::warning::" + message, flush=True)


def quiet(message):
    print(message, flush=True)


def await_completion(client, runs, seconds, sleep, log):
    """The runs still not `completed` after `seconds`.

    Every run is read at least once, so nothing is force-cancelled on the
    strength of the request alone.
    """
    deadline = time.monotonic() + seconds
    waiting = list(runs)
    while waiting:
        sleep(POLL_SECONDS)
        still = []
        for run in waiting:
            try:
                if client.run(run["id"])["status"] != TERMINAL:
                    still.append(run)
                else:
                    log("%d concluded" % run["id"])
            except (OSError, ValueError) as err:
                log("reading %d failed: %s" % (run["id"], err))
                still.append(run)
        waiting = still
        if time.monotonic() >= deadline:
            break
    return waiting


def main(argv=None, client=None, sleep=time.sleep, log=quiet):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--workflow", action="append", default=None,
                        help="workflow file to reap, repeatable; default ci.yml")
    parser.add_argument("--branch", default=os.environ.get("GITHUB_HEAD_REF")
                        or os.environ.get("GITHUB_REF_NAME", ""))
    parser.add_argument("--run-id", type=int,
                        default=int(os.environ.get("GITHUB_RUN_ID", "0")))
    parser.add_argument("--grace", type=int, default=45,
                        help="seconds a plain cancel gets before the force")
    args = parser.parse_args(argv)

    if client is None:
        client = Client(os.environ.get("GITHUB_API_URL", "https://api.github.com"),
                        os.environ["GITHUB_REPOSITORY"],
                        os.environ["GITHUB_TOKEN"])
    workflows = args.workflow or ["ci.yml"]
    try:
        own = client.run(args.run_id)
        stale = []
        for workflow in workflows:
            stale += superseded(client.runs(workflow, args.branch), own)
    except (OSError, ValueError) as err:
        warn("could not read the runs of %s on %s: %s"
             % (", ".join(workflows), args.branch, err))
        return 0
    stale.sort(key=lambda run: (run["created_at"], run["id"]))
    if not stale:
        log("no superseded run of %s on %s"
            % (", ".join(workflows), args.branch))
        return 0

    for run in stale:
        log("cancelling %d (%s %s %s, created %s)"
            % (run["id"], run.get("name", "?"), run["event"],
               run["head_sha"][:9], run["created_at"]))
        try:
            client.cancel(run["id"])
        except (OSError, ValueError) as err:
            warn("cancel of %d did not register: %s" % (run["id"], err))

    waiting = await_completion(client, stale, args.grace, sleep, log)
    for run in waiting:
        log("forcing %d after a plain cancel that did not conclude" % run["id"])
        try:
            client.cancel(run["id"], force=True)
        except (OSError, ValueError) as err:
            warn("force-cancel of %d did not register: %s" % (run["id"], err))
    waiting = await_completion(client, waiting, args.grace, sleep, log)

    for run in stale:
        try:
            state = client.run(run["id"])
            log("%d %s/%s" % (run["id"], state["status"], state.get("conclusion")))
        except (OSError, ValueError) as err:
            warn("could not read %d back: %s" % (run["id"], err))
    for run in waiting:
        warn("run %d did not reach completed after a force-cancel" % run["id"])
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
