# Vortex Continuous Integration — Catalog-Driven, Driver-Sliceable Test Architecture

Vortex tests are **declarative data** run by **pytest**, replacing the imperative,
driver-pinned bash that used to live in `ci/regression.sh`. `blackbox.sh` stays the
unchanged executor. `ci/regression.sh` is now slim and serves two roles: the **local
entry point** into the catalog (`--all` / `--test <selector>`, thin wrappers over
`pytest [-m …] ci`) and the **host/multi-step backend** for the four categories that
don't fit the common shape (`dtm`, `sst`, `gem5`, `cupbop`), which the catalog's
`via: script` cases reach through the internal `--run <flow>`. This document covers both
halves: the **engine** (test cases + pytest harness) and the **workflow** (GitHub fan-out
+ planner).

---

## 1. Problem

`ci/regression.sh.in` *was* the core CI engine: ~1400 lines of imperative bash, ~30
category functions, **415 driver-pinned invocations** in three execution styles —
326 `./ci/blackbox.sh --driver=<d> …`, 63 `make -C … run-<d>`, and 26 standalone
`make -C sim/<d>` builds (counted per line, one style per line unless chained). The
driver (`simx`/`rtlsim`/`xrtsim`/`opaesim`) is hard-coded into every line. That single
fact is the root of every limitation:

| # | Pathology | Consequence |
|---|-----------|-------------|
| P1 | Driver baked into every line | Can't run "simx only" without editing 415 invocations — yet `rtlsim` (197 of them: 168 blackbox, 29 `make run-rtlsim`, the Verilator long pole) dominates cost. |
| P2 | Three execution styles, no single seam | No one place to filter, time, or report a test. |
| P3 | Tests are code, not data | Coverage is unqueryable; path-selection must be a hand-kept regex; no per-test report. |
| P4 | Build/run entangled | A `(driver, CONFIGS)` sim is re-elaborated whenever the config changes between adjacent lines: 569 cases span 321 distinct sim builds — riscv's 12 cases alone rebuild a sim that 3 builds would cover. |
| P5 | `CONFIGS` as repeated env prefixes | The documented footgun: app and driver must be built with matching `CONFIGS` or results are silently wrong. |
| P6 | Category = coarse unit | One function = one CI job = all its drivers + configs, serially. |
| P7 | No metadata | No `tier`, `needs`, `touches`, `xlen`-applicability per test. |
| P8 | `set -e` fragility | Inline driver-gating must dance around errexit. |

Every attempt to *retrofit* a driver filter onto this (a blackbox gate, a `run_test`
wrapper, `make run-` guards, `set -e` workarounds) fights P1–P3. Making tests **data**
dissolves the problem: the slice becomes a query.

---

## 2. Model: a test case is a point in an N-dimensional space

Axes that today are flattened into one bash line, kept explicit so any one can become a
*filter* or a *matrix dimension*:

```
category   amo, cache, tensor, graphics, …
driver     simx | rtlsim | xrtsim | opaesim          (cost axis)
xlen       32 | 64                                    (build-tree axis)
config     CONFIGS="-DVX_CFG_…"                        (rebuild axis)
shape      cores/warps/threads/l2/l3, args
tier       smoke | full | nightly                     (when-to-run axis)
needs      (none) | mpi | sst | gem5                  (env axis)
touches    source paths this case exercises           (selection axis)
```

---

## 3. Engine

Three things we own — **test-case data + thin pytest glue + the unchanged executor**;
everything else (selection, parallelism, reporting) is pytest.

```
   ci/testcases/*.yaml        markers/-m, -k, --changed     ┌──────────────┐
   (data: cases)  ───────────────────────────────────────▶ │    pytest    │
                     testcase.py + conftest.py + test_runner.py  (the runner)│
                                                            └──────┬───────┘
                                              fixture: build│once per build-key
                                                       ┌────▼────────┐  run many
                                                       │  executor   │  per case
                                                       │ blackbox.sh │  (UNCHANGED)
                                                       └────┬────────┘
                                            --junitxml ┌────▼────────┐
                                                       │  reporter   │ → GitHub test report
                                                       └─────────────┘
```

### 3.1 Test cases (`ci/testcases/<category>.yaml`)

One file per category; fields map 1:1 to existing `blackbox.sh` flags, so it is a
faithful transcription, not a reinterpretation. An entry with `drivers: [...]` expands
to one case per driver. `xlen` is an **outer** dimension — a collection-time filter
against the ambient build tree, never expanded here (build32/ and build64/ are separate
trees).

```yaml
category: amo
defaults:
  configs: "-DVX_CFG_EXT_A_ENABLE"
  xlen: [32, 64]
  tier: smoke
  touches: [hw/rtl/cache, sim/simx/amo, sim/simx/mem]
tests:
  - id: base
    app: amo
    drivers: [simx, rtlsim]                 # -> 2 cases

  - id: wb-dirtybytes1
    app: amo
    drivers: [rtlsim]
    configs+: "-DVX_CFG_DCACHE_WRITEBACK=1 -DVX_CFG_DCACHE_DIRTYBYTES=1 -DVX_CFG_DCACHE_NUM_WAYS=4"

  - id: mc-l3
    app: amo
    drivers: [simx]
    configs+: "-DVX_CFG_L2_WRITEBACK=0"
    shape: {cores: 4, l2cache: true, l3cache: true}
    args: "-n8"
    tier: full
```

The three execution styles collapse into one `via` field:

```yaml
  # make-run (riscv ISA, vulkan, hip, rvc, vm). {driver}/{xlen} are substituted.
  - {id: isa, via: make-run, dir: tests/riscv/isa, target: "run-{driver}-{xlen}a", drivers: [simx, rtlsim]}

  # script — the host/python categories (unittest, synthesis, vector, dtm, sst, gem5,
  # cupbop). Driverless cases self-build. `needs:` records the env a cell must
  # provision (it drives the workflow profile); it does NOT skip — a missing dep fails.
  - {id: legacy, via: script, run: "./ci/regression.sh --sst", needs: [sst]}
```

`configs` overrides the default; `configs+` appends. Metadata absent today —
`tier`/`needs`/`touches`/`xlen` — is first-class.

### 3.2 The runner is pytest, not a hand-rolled engine

A test runner — load, select, run, report — is a solved problem, so we **adopt the
industry standard** (`ctest` is ruled out: it is CMake's, and Vortex is GNU-Make-only).
pytest supplies the machinery; we write three small files of glue and **no config
file** — pytest's own conventions (a `conftest.py`, `test_`-prefixed test module,
markers) carry it.

| Need | pytest mechanism |
|------|------------------|
| case → test matrix | `pytest_generate_tests` parametrizes from the data |
| selection (driver/tier/category) | one **marker per value** + `-m "cache and simx and smoke"` |
| build-once-run-many | a fixture scoped to the `(driver, CONFIGS)` build-key |
| report | `--junitxml` (the universal CI interchange format) |
| parallelism | across GitHub matrix cells (serial within a cell — see §6) |
| dry-run "what would run" | `--collect-only` |

**Three files, all in `ci/`** — the conventional pytest layout (support module +
`conftest.py` + test module):
- `ci/testcase.py` — the `Spec` model + loaders + the planner **CLI** (`lint`/`matrix`/
  `select`). No pytest dependency, so the lightweight plan job imports it freely.
- `ci/conftest.py` — the hooks/fixtures: `pytest_configure` registers **markers derived
  from the data** (so adding a category/driver needs no edit, and `--strict-markers`
  catches `-m` typos), `pytest_generate_tests` parametrizes + applies one marker per
  value + the ambient-XLEN filter, and the `sim_build` fixture builds each
  `(driver,CONFIGS)` once (the P4 fix). Cases run **serially within a cell** — the
  parallelism is across GitHub matrix cells, each its own build tree — so successive
  `CONFIGS` never clobber a `sim/` build that is still in use (see §6).
- `ci/test_runner.py` — the single `test_case` that shells out to `blackbox.sh`/`make`
  and asserts a clean exit. Every failure (and every build warning escalated to an
  error) is a real, red failure — except a case carrying a `known_issue:` reason in
  the catalog, which `conftest.py` turns into a tracked `xfail`: it still builds and
  runs, but its failure is expected and does not fail CI (an unexpected pass surfaces
  as `XPASS`). Reserve it for triaged, documented breakage.

Every command the runner starts also has a wall-clock budget:
`--command-timeout` (default 3600 s or `$VX_CI_COMMAND_TIMEOUT`; `0` disables)
applies separately to the standard run (a blackbox build+run is one command),
each parity/perf leg, and each fixture clean/build command. It is a per-command
limit, not a shared case deadline, so a parity/perf case can use up to two
budgets. On expiry the runner kills the whole process group (POSIX hosts,
including CI) and reports a normal red failure, so a livelocked simulation
cannot hold the cell forever.

No `pyproject.toml`/`pytest.ini`: markers register dynamically in `conftest.py`,
`test_runner.py` is auto-discovered by the `test_` prefix, and the run passes `ci` as the
path. `blackbox.sh` is untouched; `regression.sh` is reduced to the four host/multi-step
backends (§5).

Selection is idiomatic pytest:

```
VX_XLEN=32 pytest ci -m "cache and simx and smoke" --strict-markers
pytest ci --collect-only -q -m "simx"      # dry-run
```

### 3.3 Cross-driver checks (`check: model_parity`)

SimX is the timing model of the RTL, not just a functional oracle. A case with
`check: model_parity` validates that: it is **not** driver-expanded — the runner
executes the same app/args/configs on **simx and rtlsim** as two legs of one case
(pinned to the rtlsim driver for build/matrix placement, since it elaborates the
RTL) and compares the runtime's final `PERF: instrs=…, cycles=…` summary:

- **instrs must match exactly** — both drivers are deterministic ISA-level
  executions, so any delta is functional divergence, not a timing gap;
- **cycles must agree within `tolerance`** (default 5%, per-case override);
- optionally, `cycles:` / `rtl_cycles:` **pin a leg exactly and replace the gap
  check**: `cycles` pins the SimX leg, `rtl_cycles` the rtlsim leg. Both models
  are deterministic, so a count is a stable identity and a stricter assertion
  than any tolerance. Use them when the behaviour under test *is* the cycle
  counter — removing the model change then fails the pin, even though the case's
  unrelated residual gap could never meet 5% (which is precisely why widening
  that tolerance is not an option). Pin **both** legs whenever the case skips
  the gap, or one side loses its cycle coverage. A pinned case may not also set
  `tolerance:` (lint rejects it), and its measured gap is still printed on the
  `PARITY:` line next to the gap its pins imply (and a failed pin reports the
  resulting gap too), so a pin movement shows the divergence trend rather than
  only the new count. `instrs:` pins the retired count the same way.

Every case also prints a `PARITY:` line with both counts and the measured gap, so
green runs still leave a trend trail in the logs. The general-pipeline matrix
(vecadd, sgemm) lives in `ci/testcases/model_parity.yaml`; each extension
(tensor*, raytracing, graphics TEX/RASTER/OM, dxa) carries its own
`model_parity-*` case in its category file, with only that extension enabled so a
regression is attributable. Workloads are sized so steady state dominates
(>=~300k cycles for the pipeline cases) — a tiny kernel is all boot/dispatch skew
and makes the gap ratio noisy. A `model_parity` marker selects them all:
`pytest ci -m model_parity`. Use `known_issue:` (not a loosened tolerance) for a
tracked gap under investigation.

The `model_parity` category (`ci/testcases/model_parity.yaml`) is a **dedicated
cell**: because every `check: model_parity` case also carries the `model_parity`
marker, the `model_parity` cell runs `-m "model_parity and rtlsim"` and thereby
sweeps *every* parity case catalog-wide — one centralized simx↔RTL gate across
`{xlen 32, xlen 64}`. It runs at **`full`** tier (rtlsim-heavy → PR + nightly).
So a parity case never double-runs: category cells exclude the check markers
(`… and not model_parity and not perf_gate`); the check cells own them.

### 3.4 Perf-regression checks (`check: perf_gate`)

Same gating shape as §3.3 (its own dedicated cell driven by the `perf_gate`
marker, `full` tier, rtlsim-pinned) but a different assertion: instead of
comparing SimX vs RTL, it compares **this commit's rtlsim cycles against a
checked-in golden baseline** within ±2% (`ci/perf_baseline.py`). Because rtlsim
cycle counts are deterministic and host-independent, there is no noise to handle —
the threshold only absorbs benign, intended micro-changes.

- **Baselines** live in the source tree at `ci/perf/baselines/<category>.json`
  (canonical sorted JSON, one file per category). Each entry stores the measured
  `cycles`/`instrs` per xlen, plus a `config_hash` (of app/args/configs/shape)
  and the workload's `instrs` as **staleness guards**: if the run config changes
  (`config_hash` mismatch) or the workload changes (`instrs` mismatch), the check
  errors "regenerate" instead of comparing stale numbers.
- **Direction**: cycles above baseline by >tolerance = **regression** (hard fail);
  cycles below by >tolerance = an unlocked **improvement** — also fails, asking
  you to update the baseline so the gain is ratcheted in and a later silent
  regression back toward the old number is still caught.
- **Updating** is script-generated + human-reviewed, never done by CI:
  `pytest ci -m perf_gate --update-baselines` (a `conftest.py` option that
  flips `_perf_gate` from assert- to record-mode and flushes on session
  finish). A human runs it only for an intended perf change, reviews the JSON
  diff (`cycles: 999027 → 918400` = an explicit, reviewable perf delta), and
  commits. **CI must never pass `--update-baselines`** — an auto-updated baseline
  would silently absorb every regression. Same discipline as a golden image.
- Benchmarks **reuse the steady-state model_parity workloads** (base pipeline in
  `ci/testcases/perf_gate.yaml`; extensions as `perf_gate-*` cases in
  their category files) — one run, its own gate.

#### Regenerating baselines after a change of basis

A baseline is only meaningful against the hardware config it was measured on,
and `config_hash` covers `app/args/configs/shape` — **not** `VX_config.toml`
defaults. A default that decides the measured core shape therefore re-bases
every case that inherits it with no hash mismatch to warn anyone (e.g.
`VX_CFG_ISSUE_WIDTH` moving `up(NUM_WARPS/16)` → `min(NUM_WARPS,4)`, 1 → 4 at
the default 4 warps). Every `perf_gate` case pins those knobs, and a deliberate
basis change follows this checklist:

1. **Re-`configure` before recording.** Cases are loaded from
   `<build>/ci/testcases/`, a copy `configure` makes; recording from a stale
   copy computes `config_hash` from the old configs while `perf_baseline`
   writes into `VORTEX_HOME` (the source tree), so every entry lands stale.
2. **Record** in the RV32 build tree (the JSON carries `"32"` only):
   `VX_XLEN=32 python3 -m pytest ci -m perf_gate --update-baselines`.
   `-k` subsets are safe — the flush merges per category — but the write
   happens once in `pytest_sessionfinish`, so a killed process writes nothing.
3. **Review the diff**, expecting nothing else:
   - one file per touched category, one entry per re-based case;
   - `configs` gains the pin, `config_hash` and `cycles` change, and `instrs`
     does **not** (a basis change cannot alter retired instructions);
   - no reformat churn — the writer is `indent=2, sort_keys=True`, so unrelated
     churn means the checked-in file was not canonical.
4. **Prove it green** in assert mode:
   `VX_XLEN=32 python3 -m pytest ci -m perf_gate`.
5. **Commit** naming the cause (the default that moved and the pins that freeze
   it), so the cycle delta is attributable in review.

---

## 4. Workflow

### 4.1 `ci.yml` — catalog-driven

`plan` reads the data (via `testcase.py matrix`, no build env) and emits the
`(category × driver × xlen)` cell list for this event; each cell runs
`pytest ci -m "<category> and <driver>"` in its build tree, emits JUnit, and the run is
gated by a single `complete` job.

```
plan:  event × driver-policy × tier × (touches[] ∩ diff)  ->  cells JSON
setup: warm toolchain + third_party caches once (setup-vortex prepare=true)
build: one build tree per xlen, needs setup (restores the warmed caches)
tests: matrix = cells  ->  pytest ci -m "<cat> and <driver>" per cell  ->  JUnit
complete: single green gate (needs plan+setup+build+tests)
```

`setup` exists so a cold cache prepares the toolchain (a prebuilt-tarball download)
and third_party **once**, not once per xlen: the two `build` jobs `needs: setup` and
only restore. On a cache hit it is a fast no-op.

Driver/tier policy by event:

| Trigger | Drivers | Tier |
|---------|---------|------|
| push | simx | smoke |
| pull_request | simx, rtlsim | smoke,full |
| schedule (nightly/weekly) | all | all |
| workflow_dispatch | (inputs) | (inputs) |

This is the whole point: a push runs `simx` (the cheap, high-signal driver) and defers
the ~290 `rtlsim` cases to PR-gate/nightly — `--drivers=simx` is now `-m "simx"`.

Scheduled runs can have ~185 test cells, and every run shares the same 20-job
GitHub-hosted pool with every other repository on the account. The `tests` matrix
caps `max-parallel` at 10 on every event, so one run cannot fill the pool and block
other repositories for hours; the cap trades wall time for headroom and drops no
coverage.

### 4.2 `setup-vortex` composite action

The cache/deps boilerplate (`read-version-pins + cache toolchain + cache third-party +
install deps + pip`) is one local composite action, parameterized by `profile`
(lite/full), used by every job. A `prepare` input (true only in the `setup` job) makes
it additionally **populate** the caches on a miss — building the toolchain + third_party
once — so build/test jobs (`prepare: false`) only ever restore. Prep logic lives in the
action, not duplicated across jobs.

### 4.3 `apptainer-ci.yml` — share setup, not orchestration

The Apptainer flow validates the build/test works **inside the `vortex.sif` container** —
an *environmental* signal, not functional coverage the host run already provides.
It is deliberately **not** folded into `ci.yml` (different intent → the wrong
abstraction). It stays a separate, minimal workflow that:
- **reuses** the `setup-vortex` composite action (genuinely identical host-side work), and
- runs a representative `pytest ci -m "regression and simx"` slice inside the container, not the
  full matrix.

Recommended triggers: weekly **offset** from the host weekly (so a failure is attributable
to the container, not the code) plus `paths:` on the container-definition files.

### 4.4 `reap` — clear what the concurrency group cannot

`ci-<ref>` and `synth-gate-<ref>` keep one run per ref, but `cancel-in-progress`
only reaches a run whose jobs do not exist yet. Once a run's jobs are queued
for a runner, neither the group's cancel nor a plain cancel request removes
them — §6.1 records both on `46492313239` — so the run keeps its queue
position. `reap` clears those at the start of every push and pull_request run.

What it clears: every non-terminal run of `ci.yml` and `synth-gate.yml` on the
same branch that is older than this run by `(created_at, id)`
(`ci/reap_runs.py:33-44` "The runs of this branch that `own` replaces, oldest
first."). A run that never materialised a job is selected too — it is
non-terminal and older, and a plain cancel does conclude a `pending` run.

What it leaves: this run, and any run at this run's `head_sha`. The push and
pull_request runs of one commit are separate pieces of work — see `pr-coverage`
— so cancelling either for the other would drop that coverage. The exemption is
per run, so it holds in both workflows.

Why both workflows: a `Synth Gate` gate job requests the same `ubuntu-22.04`
label a CI cell requests, so a superseded gate run waits for the same single
runner. Run `46513154637` (`Synth Gate`, pull_request, head `bf71a424a`) was
created at 21:06:21Z and its `gate` job queued 31 minutes for that label,
longer than a CI cell of the same period waited.

Why a hosted runner: a job that clears work waiting for the self-hosted runner
cannot itself queue for that runner, so `reap` runs on `ubuntu-latest`.

Escalation: each selected run gets a plain cancel and `--grace` 45 s
(`ci/reap_runs.py:129-130`) to reach `completed`; whatever has not reached it
is force-cancelled, each run being read again first
(`ci/reap_runs.py:95-100` "Every run is read at least once", `:162-169`).
A force-cancel bypasses `always()`, so a reaped run's own `complete` never
runs. That is the point rather than a cost: `complete` gates only its own run,
and a reaped run's results are used by nothing.

**Advisory, and deliberately not in `complete`'s `needs`.** The job warns and
exits 0 on an API error (`ci/reap_runs.py:143-146`), so housekeeping that could
not be done cannot redden or hold the run it belongs to, and no gate consumes
its result: the gates run against this commit's tree, and a superseded run is
stale by definition.

**What the log reports.** The workflows and branch it read, and whether anything
matched — `no superseded run of ci.yml, synth-gate.yml on <branch>`
(`ci/reap_runs.py:148-151`); one line per selected run naming its id, workflow,
event, short SHA and `created_at` (`:153-156`); each selected run's final
`status/conclusion` read back at the end (`:171-174`); and a warning for a
cancel that did not register or for a run still non-terminal after its force.

What the first observed run showed. Run `46532171434` (`CI`, push, head
`623bb3a8b`) was created at 22:57:52Z and its jobs did not materialise until
23:06:32Z, when `reap`, `checks` and `pr-coverage` appeared together:

| Job | Result | Queued before start | Started (UTC) | Finished (UTC) | Runner |
|---|---|---|---|---|---|
| `reap` | success | 2 min 55 s | 23:09:27 | 23:09:38 | `GitHub Actions 1000023685` |
| `checks` | success | 3 min 53 s | 23:10:25 | 23:10:39 | `GitHub Actions 1000023690` |
| `pr-coverage` | queued | 8 min 10 s and counting at 23:14:42Z | — | — | none assigned |

So the job ran on a hosted runner and finished in 11 s, while `pr-coverage` of
the same run was still waiting for a runner: clearing work that waits for
`ubuntu-16gb-fsn1-1` did not itself wait for it. Its log read

```
no superseded run of ci.yml, synth-gate.yml on ci/runner-health-retries
```

at 23:09:37Z — both workflow names, so both were read, and nothing was
selected because every older run of either workflow on this branch was already
`completed`. On that run no cancel and no force was issued. The `Synth Gate` run
of the same push, `46532177805`, had its `gate` on `ubuntu-16gb-fsn1-1` from
23:05:58Z to 23:06:25Z after an 8 min queue, again on the same single runner.

Not recorded here: how many runs of each workflow were read, or how many were
skipped by the same-commit exemption; a cancel or a force issued by `reap`, since
none was needed on the run observed and the escalation is covered only by
`ci/test_reap_runs.py`; and the outcome of the reap job in the `pull_request`
run of the same commit, `46532177742`, whose jobs were still `queued` at
23:14:42Z. Nor does the log name a cause when a run it did not select is
cancelled by the concurrency group: `46525858321` (`CI`, pull_request, head
`fb6c845c2`) recorded `completed/cancelled` at 23:09:31Z, six seconds before
this job reported nothing to cancel, and the run carries no reason.

---

## 5. Migration — done

The catalog is now the **single source of truth**; `ci/regression.sh.in` no longer
duplicates any cataloged test. Final shape:

- **29 categories native** in the catalog (`via: blackbox`/`make-run`/`script`), including
  the host categories `unittest`, `synthesis`, `runtime` and `t0_cluster` (self-contained
  `via: script` cases that call `make` directly — no `regression.sh`). The other 6 of the
  35 are the 4 `regression.sh` delegates below and the 2 gate categories (`model_parity`,
  `perf_gate`), whose check cases run in their own dedicated cells.
- **MX coverage is first-class:** `tensor_mx` (transcribed from the legacy `tensor_mx()`,
  incl. a `-DTCU_MX_TLS` tensor-level-scale variant) and `tensor_sp_mx` are catalog
  categories. `TCU_MX_TLS` is a **sw/test macro** passed per-case in `configs`, **not** a
  hardware `VX_CFG_` knob (it is not in `VX_config.toml`).
- **4 host/multi-step categories** (`dtm`, `sst`, `gem5`, `cupbop`) stay `via: script`
  delegating to `./ci/regression.sh --<cat>`. These are genuinely multi-step host flows
  (special builds: `USE_SST=1`/`USE_GEM5=1`, the gem5 ARM matrix, a cupbop download) that
  don't fit the common shape, so `regression.sh.in` is **kept on purpose** — slimmed from
  ~1400 lines to ~380, holding only those four functions. This is the documented
  steady state, not a pending deletion.
- **569 test cases / 35 categories**; `ci/testcase.py lint` + `pytest --collect-only` clean.
- Local runs go through `ci/regression.sh` against the **same** catalog CI runs, so
  they can never drift from it: `./ci/regression.sh --all` runs every category for the
  build tree's XLEN, and `./ci/regression.sh --test "<selector>"` runs a slice, where
  `<selector>` is a pytest marker expression — a category (`tensor`), a driver
  (`rtlsim`), or a combo (`"tensor and simx"`). Both wrap `pytest [-m …] ci`.

Real per-category sim execution runs on CI, not locally.

### 5.1 Graphics / Vulkan fixed-function coverage

The graphics stack is swept along the **fixed-function (FF) axis** — each of TEX /
RASTER / OM either present in hardware or emulated in SIMT software — because the
FF↔SIMT boundary is the recurring graphics bug surface:

- **Native FF units** (`graphics`): `gfx_tex` / `gfx_raster` / `gfx_om` each drive
  one FF unit; `gfx_draw3d` drives all three (TEX+RASTER+OM).
- **Early-Z** (`graphics`, `gfx_earlyz-*`): `gfx_draw3d` built with
  `-DVX_CFG_RASTER_EARLYZ` — the opt-in occlusion-cull knob (legal only with
  OM+RASTER; off by default → raster byte-identical). Bit-identical to the
  no-early-Z golden on box@128 / evilskull@32 (simx + rtlsim) and on
  evilskull@128, whose cull relaxes the depth func reflexively — it drops only
  strictly-behind fragments — and so matches the ROP-only path.
- **FF/SW mix + full software emulation** (`vulkan`, `ff-*`): the vortexpipe 3D
  pipeline (`draw3d`) with per-unit drop knobs — `NO_TEX` / `NO_RASTER` / `NO_OM`
  (`tests/vulkan/common.mk`) — sweeps every FF/SW combination
  (`ff-raster-tex-om` … `ff-om-only`, and `ff-all-sw` = whole pipeline in SIMT
  software). vortexpipe routes each dropped unit to the `gfx_*_sw` ABI, validated
  against the same golden as the all-hardware path. The combos that need SW-TEX
  or SW-RASTER routing are required-pass cases, not `known_issue`: the remaining
  vortexpipe dependency on those stages is noted in the yaml (the SW ABI already
  exists).
- **Ray tracing + hybrid** (`vulkan`): `rt-raytrace` / `rt-rtquery` (VK_KHR_ray_query
  benchmarks on the PRISM RTU), `gfx-rt-rtquery-id` (rasterized fragment shader +
  inline ray query — gfx + RT in one frame), and `gfx-multidraw` (multi-drawcall
  rasterization). The blanket `vulkan` `isa-*` cases still run the whole suite per
  driver; these track the individual scenarios and add the FF/SW-mix builds the
  suite does not produce.

New cases in these yaml files are auto-included in the plan (§4.1) — no workflow
edit needed. `known_issue` cases still build and run (surfacing an `XPASS` when the
underlying support lands), so aspirational coverage is tracked, not silently absent.

---

## 6. Risks & mitigations

- **Build-dedup vs. parallelism (resolved).** Successive `CONFIGS` build into the same
  `sim/` output, so building different keys concurrently in one tree clobbers them — this
  was confirmed on the first CI run (an in-tree `pytest -n auto` raced multiple Verilator
  builds and most cells errored). Resolution: **cases run serially within a cell**, and
  parallelism is taken **across GitHub matrix cells** (each cell is its own runner +
  build tree). A future intra-cell speedup would need per-worker isolated trees
  (`git worktree`); not worth it now.
- **Data drifts from reality.** `testcase.py lint` runs in CI; each migrated category is
  parity-diffed against its legacy function once before the bash is deleted.
- **Script categories.** `via: script` lets the special categories delegate to legacy
  without forcing them into the common shape; their `needs` deps must be provisioned by
  the workflow (a missing dep is a real failure — nothing is skipped).
- **pytest dependency.** Industry standard; Python is already on the CI path; pinned like
  any dev tool. The harness only orchestrates and shells out.
- **Catalog format: YAML** — list-of-records ergonomics, PyYAML/Actions-native; TOML is
  awkward for record arrays, JSON loses comments.

### 6.1 Measured: a 185-cell PR queue behind one runner (run 46492313239)

Run `46492313239` (`CI`, `pull_request`, head `7d2ed0278`) is a measurement of
the capacity constraint above, read at 19:45Z on 2026-11-30 while the run still
reported `queued` (its run-level `updated_at` had not moved since 19:17:21Z).

| Stage | Jobs | Which |
|---|---|---|
| scheduled | 192 | the whole `pull_request` matrix for this SHA |
| completed | 6 | `checks`, `plan`, `setup`, `build (32)`, `build (64)`, and `pr-coverage` (skipped) |
| in progress | 1 | `tests (config2, rtlsim, 32, 3, 4)`, the only test cell started |
| queued | 185 | every remaining `tests (*)` cell |

Wall time of the completed jobs:

| Job | Result | Started (UTC) | Finished (UTC) | Wall |
|---|---|---|---|---|
| `checks` | success | 19:11:03 | 19:11:15 | 12 s |
| `plan` | success | 19:11:03 | 19:11:28 | 25 s |
| `pr-coverage` | skipped | — | — | — |
| `setup` | success | 19:11:30 | 19:13:16 | 106 s |
| `build (32)` | success | 19:13:19 | 19:17:02 | 223 s |
| `build (64)` | success | 19:13:18 | 19:17:20 | 242 s |

The first test cell started at 19:27:48Z, ten minutes after the last build
finished. Its setup steps (`Set up job`, `Clean workspace`,
`Run actions/checkout`, `Setup Vortex`, artifact download, `Per-category deps`)
completed by 19:29:09Z, and `Run cell` was still executing at 19:45Z, 16 minutes
after it began. At each reading of the run (19:27Z, 19:35Z, 19:45Z) exactly one
`tests` job was in progress.

All 185 queued jobs are `tests (*)` cells, and all of them request the
`ubuntu-22.04` label. The repository had one registered runner,
`ubuntu-16gb-fsn1-1`, `online` and `busy`, whose labels include `ubuntu-22.04`.
Nothing in the queue was waiting on a label no runner carries; the 185 cells
were waiting for the one runner, which held a single test cell at a time.

The runner count is a live reading only: `/actions/runners` reports the current
registry and keeps no history, so this state cannot be re-derived from it. Job
records survive, though, and three jobs of the earlier run `46456453826` carry
`runner_name: ubuntu-16gb-fsn1-1`.

The previous run of the same event, `46456453826` (head `ddb9a7211`, 193 jobs),
was created at 15:58:29Z and cancelled at 19:11:01Z, 3 h 13 min later. The run
records that it was cancelled and records no cause for it.

The push of `ef4e3e057` at 19:56:53Z, 46 minutes into this run, left the new
runs with nothing to execute:

| Run | Workflow / event | At 20:20:05Z | Jobs |
|---|---|---|---|
| `46500747472` | `CI` / push | `queued` | 2 (`pr-coverage`, `checks`), both queued, neither started |
| `46500757388` | `Synth Gate` / pull_request | `queued` | 1 (`gate`), queued, not started |
| `46500757371` | `CI` / pull_request | `pending` | none materialised |

At every reading after the push (20:02Z, 20:06Z, 20:14Z, 20:20Z) no job of
these three runs had started, so none has a start or finish time to report.
GitHub stamps `startedAt` when a job is created, so the 19:56:54Z and 19:56:58Z
values on the queued jobs are queue-entry times, not execution.

Run `46492313239` reported `cancelled` only at 21:28:41Z, after every reading
below. Before that it reported `status: queued` with `conclusion: null` and an
unchanged `updated_at` of 19:57:16Z at every reading through 20:20:05Z, while the
single runner stayed `online` and `busy=true`. Its
job list was readable, but not at full page size:
`/actions/runs/46492313239/jobs` with `per_page=100` returned HTTP 502 on each
attempt between 20:06Z and 20:20Z, while the same endpoint at `per_page=50`
returned the list, and at `per_page=1` reported `total_count: 193` with its
first job `completed`. The 502s came from the page size requested, not from
the run being unreadable.

The run object has no field for a cancellation cause: its key list is identical
before and after the push, and `conclusion` is the only cancellation signal it
carries.

Both cancel paths were recorded on this run. A plain cancel was accepted at
20:38:55Z and again at 21:18:29Z; each request was answered as submitted, and
each moved `updated_at` alone, to 20:38:56Z and then 21:18:31Z. The run still
reported `status: queued` with `conclusion: null` at 21:14:01Z, 21:18:51Z,
21:22:01Z and 21:26:04Z.

Its `complete` job held that state through 21:26:04Z: `queued` with `started_at`
19:57:16Z, no `completed_at`, and an empty `runner_name`, so no runner was ever
assigned to it and there was no execution for a cancel to interrupt.

The force-cancel concluded it in one second. Submitted at 21:28:40Z, the run
reported `status: completed` with `conclusion: cancelled` and `updated_at`
21:28:41Z, and held that at every reading through 21:30:34Z. The `complete` job
went with it: `completed` with `conclusion: cancelled` and `completed_at`
21:28:40Z, still with no `runner_name`, so its 91 minutes from `started_at` to
`completed_at` are queue time. The run's 193 jobs are then 5 `success`,
1 `skipped` and 187 `cancelled`, none of them left non-terminal.

Not recorded here: a completion time for the 185 queued cells, a per-cell wall
time under load, and the state of any job of the three `ef4e3e057` runs,
because no test cell had finished when this was first read and no job of the
new runs had started by the last reading. Nor does the run report why the two
accepted cancels left it `queued`: neither request was answered with anything
but its acceptance, and the run carries no reason for either and no cause for
the cancellation it finally recorded.
