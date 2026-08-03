# B2 — CI full smoke test (model: Sonnet)

Read [README.md](README.md) — D3–D10 and D12 define what must be proven.
Requires B1's workflow. Adds a `smoke` job (needs: build, same matrix) to
`.github/workflows/build.yml`; test fixtures/scripts may live under `ci/`.

## Goal

Per matrix version, on the runner:

1. Download the matching Windows embeddable amd64 zip from python.org
   (matrix var → full patch version; pin exact versions in the workflow).
2. Assemble a throwaway runtime dir: embeddable contents (DELETE
   `python3XX._pth` and `python.exe` per README "Requirements on the runtime
   build"), plus `Lib\site-packages\sitecustomize.py` fixture implementing
   D4/D10 (addsitedir(<exedir>\app), then append base.zip), plus a `base.zip`
   containing a marker module.
3. Assemble a fake app dir: `app\testmod\__main__.py` + `__init__.py`,
   `app\app.pth` (adds `app.zip`), `app.zip` with a shadow-marker module,
   `runtime` junction (`New-Item -ItemType Junction`), hard links
   `testmod.exe` → pym.exe, `testmod_gui.exe` → pymw.exe.
4. Assert (fail the job on any miss):
   - `testmod.exe a b c` runs `testmod.__main__`, prints sys.argv tail
     `a b c`, exits 0.
   - Printed `sys.path` order == D10's exact sequence.
   - Shadowing: a module present in both app.zip and base.zip resolves to the
     app.zip copy.
   - multiprocessing: `__main__` runs a `ProcessPoolExecutor` round-trip
     (worker returns pid + a computed value) — proves spawn re-entry (D6).
   - Bare `pym.exe` exits non-zero with the usage message on stderr.
   - `testmod_gui.exe` (headless GUI subsystem): module writes a sentinel
     file; wait + assert the file exists and process exit code is 0.
   - Env isolation: run with `PYTHONPATH` set to a poison dir; assert it does
     not appear in sys.path.

## Acceptance check

Both matrix legs green; each assertion is a distinct, named step or clearly
labelled in script output so a failure identifies which behaviour regressed.
