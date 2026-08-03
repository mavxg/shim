# Layered Python runtime launchers (pym.exe / pymw.exe)

Single C source file that builds two Windows launcher exes for a layered Python
runtime based on the Python Windows embeddable distribution, plus a GitHub
Actions workflow that compiles them on a Windows runner (the local build
environment has no C compiler).

## Deployment model (context, fixed by the user)

Runtime deployed once, e.g. `D:\Apps\Runtime\runtime-3.13.15-alpha\`:

```
runtime-3.13.15-alpha/
    pym.exe pymw.exe          (vendored launchers, built by this repo)
    python313.dll  python313.zip  sqlite3.dll  *.pyd ...
    base.zip                  (batteries-included pure-python packages)
    Lib/site-packages/        (loose packages with DLLs: numpy, pandas, pyodbc)
```

Apps deployed beside it, e.g. `D:\Apps\MyApp\`:

```
MyApp/
    runtime/        junction -> ..\Runtime\runtime-3.13.15-alpha
    myapp.exe       hard link -> runtime\pym.exe      (== python -m myapp)
    myapp_gui.exe   hard link -> runtime\pymw.exe     (== pythonw -m myapp_gui)
    app/
        app.zip  app.pth  myapp/  myapp_gui/
```

The exe's basename (minus `.exe`) is the module run as `-m <name>`.
Search path (relative to the exe's own directory):
`runtime\`, `runtime\python<ver>.zip`, `runtime\Lib`, `runtime\Lib\site-packages`, `app\`.
Modern PyConfig initialisation API only.

## Settled decisions

### D1. Per-minor-version binaries, version-agnostic source
One C file with no hardcoded version: DLL name and `python3XX.zip` name are
derived from `PY_MAJOR_VERSION`/`PY_MINOR_VERSION` at compile time. CI builds a
pym/pymw pair per Python minor version (matrix).
**Why:** PyConfig is not stable ABI before 3.14 (struct layout changes per
minor); the import binds to `python3XX.dll` by name. Launchers are vendored
inside a versioned runtime folder, so per-version binaries cost nothing.
**Rejected:** single cross-version binary — needs PEP 741 `PyInitConfig`
(3.14+, would drop 3.13) or GetProcAddress hacks that still break on the
PyConfig struct. Revisit PEP 741 when 3.13 support is dropped.

### D2. Delay-load python3XX.dll with a notify hook
Link with `/DELAYLOAD:python3XX.dll delayimp.lib`; install a delay-load notify
hook (`__pfnDliNotifyHook2`, `dliNotePreLoadLibrary`) that does
`LoadLibraryW(L"<exedir>\\runtime\\python3XX.dll")` by absolute path.
**Why:** the exe lives in the app dir, the DLL in `runtime\`; the normal loader
would never find it. The hook is surgical — process-wide DLL search semantics
(PATH, System32, cwd) stay untouched for everything else (ODBC drivers, Oracle
clients, numpy's vendored DLLs).
**Rejected:** `SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS)` +
`AddDllDirectory` — mutates search behaviour for the whole process lifetime and
removes PATH, which can break system-installed native deps loaded later.
Manual LoadLibrary/GetProcAddress — most code, no benefit (still version-tied
via the PyConfig struct).

### D3. multiprocessing supported; runtime MUST NOT ship python.exe
(User constraint: no python.exe in the runtime; multiprocessing must work.)
The launcher is **re-entrant**: `PyConfig.executable` and
`PyConfig.base_executable` are both set to the launcher's own full path (they
must be equal, or multiprocessing's WINENV logic swaps executables —
`Lib/multiprocessing/popen_spawn_win32.py:27,64-65`). Spawn launches the child
as `"myapp.exe" <flags> -c "from multiprocessing.spawn import spawn_main; ..."
--multiprocessing-fork` — `--multiprocessing-fork` is always the last argv
(`Lib/multiprocessing/spawn.py:83-95`). When the launcher detects that spawn
invocation it must run the `-c` command (python.exe emulation) instead of the
module from its filename. The child's `sys.path` is then overwritten with the
parent's via pickled preparation data (`spawn.py:160-183` sends `sys_path`;
`prepare()` at `spawn.py:229` applies it), so path setup in the child is
handled for free.
**Rejected:** vendoring python.exe (user forbids); declaring multiprocessing
unsupported (user requires it).
Exact detection trigger: settled in batch 2 (pending).

### D4. .pth processing via sitecustomize bootstrap; launcher C stays dumb
The launcher sets `prefix`/`exec_prefix` to the runtime dir, making
`runtime\Lib\site-packages` a genuine site directory. Confirmed against
CPython 3.13 `Lib/site.py`: `main()` always calls `addsitepackages()`, which on
Windows computes `<sys.prefix>\Lib\site-packages` (`site.py:338-340`) and
processes its `.pth` files; it then imports `sitecustomize` from there; and
`sitecustomize` may call `site.addsitedir()` with full `.pth` semantics
including `import` lines.
Mechanism: `base.zip` joins `sys.path` via a `base.pth` in
`runtime\Lib\site-packages`; a generic `sitecustomize.py` there calls
`site.addsitedir(<exedir>\app)` so `app\app.pth` is processed properly.
(sitecustomize.py itself is part of the runtime build, not this repo — but the
launcher design depends on it.)
**Why:** .pth files are only processed in site directories; a plain sys.path
entry like `app\` never has its .pth read. This keeps layering logic in the
runtime, launcher C minimal.
**Rejected:** parsing .pth in C (no `import`-line support, duplicated logic);
dropping .pth entirely (loses layer flexibility the user wants).

### D6. Spawn detection: trailing `--multiprocessing-fork`
If and only if the **last** argv element is `--multiprocessing-fork`, the
launcher switches to python.exe emulation: `parse_argv=1` and the full command
line handed to PyConfig (correctly handles `-c` plus any `-X`/`-W`/`-E` flags
`util._args_from_interpreter_flags()` forwards). Otherwise: module mode,
`parse_argv=0`, args passed through untouched.
**Why:** collision-proof in practice; apps would need a literal trailing
`--multiprocessing-fork` to trigger it.
**Rejected:** treating any leading `-c`/`-<flag>` as interpreter args — steals
argument space from apps and reintroduces a general code-exec entrypoint.

### D7. Bare pym.exe / pymw.exe → usage error
When the exe basename is `pym`/`pymw` (not hard-linked as an app), print (pym)
or MessageBox (pymw) a usage message and exit non-zero. Also error if the
basename is not a valid Python module identifier. Consistent with the
no-python.exe policy: the runtime exposes no general-purpose interpreter.
Spawn-mode detection (D6) still works under any name.
**Rejected:** full python CLI emulation under the bare name — reintroduces the
general interpreter that python.exe was removed to avoid.

### D8. Interpreter defaults: isolated, UTF-8, no pyc writing, faulthandler
`use_environment=0`, `user_site_directory=0`, `pathconfig_warnings=0` (machine
PYTHON* env vars can never alter apps); `utf8_mode=1`; `write_bytecode=0`
(never litter `__pycache__` into the shared runtime — runtime build should
precompile .pyc for loose packages); `faulthandler=1` **in pym only** (native
crash tracebacks on stderr).
**Correction, found by B2's smoke test:** faulthandler is not inert in pymw, it
is fatal. `Py_InitializeFromConfig` enables it eagerly via
`faulthandler.enable()`, which defaults to `file=sys.stderr`; under the GUI
subsystem that is None, so init fails with "failed to enable faulthandler" and
pymw dies in a D9 MessageBox before the app ever runs — hanging headless CI.
pymw therefore sets `faulthandler=0`, matching stock pythonw, which does not
enable it either.

### D9. GUI error UX: MessageBox for launcher failures only
pymw shows `MessageBoxW` for launcher-level failures (missing `runtime\`
junction, DLL load failure, invalid/bare exe name, module not found at
startup). Once the app runs, stock pythonw semantics: std streams null,
unhandled exceptions die silently — the app owns its logging. pym always
prints to stderr like python.exe.
**Rejected:** traceback dialogs for unhandled app exceptions (deviates from
pythonw, leaks internals); fully-silent (undebuggable broken deployments).

### D5. `PyConfig.home` MUST be set (._pth defense)
Research finding (CPython 3.13, `Modules/getpath.py:453,755-772`,
`Python/initconfig.c:2202-2205`): path calculation always runs even with
`module_search_paths_set=1`, and a `python3XX._pth` next to the DLL
**unconditionally overrides** explicit module_search_paths and forces
`site_import=0` — unless `PyConfig.home` is non-empty, which disables the
`._pth` search entirely. Therefore: launcher sets `home = <exedir>\runtime`,
and the runtime layer must not ship a `python313._pth` (note for the separate
runtime build).

### D10. app layers beat base layers; ordering owned by sitecustomize (NO base.pth)
User requirement: app.zip must be able to shadow base.zip. But site processes
site-packages `.pth` files *before* importing sitecustomize, so a `base.pth`
would put base.zip ahead of app additions. Therefore the runtime ships **no
base.pth**; `sitecustomize.py` (runtime build, elsewhere) owns layer ordering:
first `site.addsitedir(<exedir>\app)` (processes app.pth → app.zip), then
appends `<runtime>\base.zip` itself. Final order:
`[runtime, python3XX.zip, runtime\Lib, runtime\Lib\site-packages, app, app.zip(+app.pth entries), base.zip]`
— loose app files beat app.zip beat base.zip; stdlib beats everything.
**Rejected:** natural site order via base.pth (base.zip would beat app.zip).

### D11. Keep junction paths — no canonicalization
sys.path/sys.prefix/__file__ all go through `<appdir>\runtime\...`. Everything
stays app-relative; upgrade = repoint junction; no
GetFinalPathNameByHandle code. Separate processes, so no module-identity
concerns. **Rejected:** resolving to the physical runtime dir.

### D12. CI: 3.12+3.13 x64 matrix, setup-python headers, release on tag, full smoke test
- Matrix: Python 3.12 and 3.13, x64 only (windows-latest). Headers/import libs
  from `actions/setup-python` (embeddable distro has none). ARM64 out of scope.
- Publish: workflow artifacts on every push/PR; pushing a `v*` tag creates a
  GitHub Release with `pym-<pyver>-amd64.exe` / `pymw-<pyver>-amd64.exe`
  attached — stable URLs for the (separate) runtime build to pin.
- Full smoke test per matrix version: download the matching Windows embeddable
  zip, assemble a throwaway runtime + fake app (including a minimal
  sitecustomize.py fixture mirroring D4/D10), hard-link the launchers, then
  assert: module mode runs with args passed through; sys.path order matches
  D10 exactly; a `ProcessPoolExecutor` round-trip proves spawn re-entry (D3/D6);
  bare pym.exe exits non-zero; pymw.exe (headless) runs a module that writes a
  file. **Rejected:** compile-only or hello-world-only CI (spawn re-entry is
  the riskiest part and must be tested).
- No code signing for now; no .rc/VERSIONINFO/icon (hard-linked exes share
  bytes so per-app icons are impossible anyway; keeps the single-file rule).
  Version identification = runtime folder name + release tag.

## Implementation notes (implementer's contract)

- Repo layout: `pym.c` at root; `.github/workflows/build.yml`; this plan under
  `docs/plans/launcher/`.
- Two exes, one file: pym = `wmain` + `/SUBSYSTEM:CONSOLE`; pymw = `#ifdef PYMW`
  → `wWinMain` + `/SUBSYSTEM:WINDOWS` (re-derive argv via GetCommandLineW +
  CommandLineToArgvW). Roughly:
  `cl /O2 /W4 /MT pym.c /Fe:pym.exe /link /SUBSYSTEM:CONSOLE python3XX.lib delayimp.lib user32.lib /DELAYLOAD:python3XX.dll`
  and the same with `/DPYMW /Fe:pymw.exe /SUBSYSTEM:WINDOWS`. `/MT` so the
  launcher itself has no CRT DLL dependency (python3XX.dll's vcruntime ships in
  the runtime dir).
- Version-agnostic source: build `"python3XX.dll"` / `"python3XX.zip"` strings
  with stringized `PY_MAJOR_VERSION`/`PY_MINOR_VERSION` macros. CI passes the
  matching `/DELAYLOAD:` name per matrix entry.
- Delay-load hook: `__pfnDliNotifyHook2` on `dliNotePreLoadLibrary` for the
  python DLL → `LoadLibraryW(L"<exedir>\\runtime\\python3XX.dll")`; on failure
  return NULL so the default search runs (lets a bare pym.exe sitting *inside*
  the runtime dir still find the DLL beside itself). MessageBox/stderr error
  if init later fails because the DLL is truly absent.
- Exe path via `GetModuleFileNameW` (hard link ⇒ returns the app-side path,
  which is exactly what we want). All 5 search paths + home/prefix built
  absolute from the exe dir.
- PyConfig (modern API only): `PyConfig_InitIsolatedConfig`, then set
  `home`, `prefix`, `exec_prefix`, `base_prefix`, `base_exec_prefix` =
  `<exedir>\runtime` (home non-empty is MANDATORY — D5);
  `executable` = `base_executable` = full exe path (D3);
  `module_search_paths_set=1` + the 5 paths; `site_import=1`;
  `use_environment=0`, `user_site_directory=0`, `pathconfig_warnings=0`,
  `utf8_mode=1`, `write_bytecode=0`, `faulthandler=1` (D8); leave
  `install_signal_handlers` at default.
- Mode select: last argv == `--multiprocessing-fork` → `parse_argv=1`, full
  argv to PyConfig (D6). Else `parse_argv=0`, `run_module=<basename>`,
  `config.argv = [exepath, user args...]` verbatim; do not touch cwd; no cwd
  or exe dir on sys.path beyond the 5 entries.
- Basename validation: strip `.exe`, require ASCII identifier
  `[A-Za-z_][A-Za-z0-9_]*`; reject `pym`/`pymw` with usage message (D7).
  Errors: stderr for pym, MessageBoxW for pymw (D9). Exit code from
  `Py_RunMain()`; config errors via `PyStatus` reported the same way.

## CPython facts (verified, cite-checked against 3.13 branch)

- `Modules/getpath.py:453` — `._pth` search gated by `py_setpath`/`home_was_set` only.
- `Modules/getpath.py:755-772` — `._pth` override forces isolated, site_import=0.
- `Lib/site.py:338-340` — Windows site-packages computed from sys.prefix.
- `Lib/site.py` `main()` — addsitepackages → execsitecustomize order.
- `Lib/multiprocessing/spawn.py:83-95` — child cmdline `[exe]+opts+['-c',prog,'--multiprocessing-fork']`.
- `Lib/multiprocessing/spawn.py:160-183,229` — parent sys.path pickled to child and applied.
- `Lib/multiprocessing/popen_spawn_win32.py:27,64-65` — WINENV swap when executable != _base_executable.
- `Python/pylifecycle.c:1223-1226` — `_PyFaulthandler_Init(config->faulthandler)`; an error status aborts init.
- `Modules/faulthandler.c:1362-1365` — `_PyStatus_ERR("failed to enable faulthandler")` when enabling fails.
- `Modules/faulthandler.c:1328,116-117` — `enable()` defaults to `file=sys.stderr`; None raises RuntimeError (D8).

## Deliberately not doing

- The layered runtime build itself (base.zip, site-packages population,
  pyc precompilation, sitecustomize.py authoring) — separate effort. This repo
  only ships the C launchers + CI. Requirements this design imposes on it are
  noted inline (no `._pth`, sitecustomize bootstrap, base.pth).
- App deployment tooling (junctions, hard links).
- No python.exe, pip, or venv support in deployed apps.

## Requirements this design imposes on the runtime build (separate effort)

1. No `python3XX._pth` anywhere in the runtime folder (D5 makes it inert for
   the launcher, but python.exe is absent anyway and stray ._pth files invite
   confusion).
2. No python.exe (D3 — the launcher is the spawn re-entry point).
3. `runtime\Lib\site-packages\sitecustomize.py`: derive the app dir from
   `os.path.dirname(sys.executable)` + `\app`, `site.addsitedir()` it, then
   append `<runtime>\base.zip` to sys.path (D4/D10). No base.pth.
4. Precompile .pyc at runtime build time if import speed matters
   (write_bytecode=0, D8).

## Passes

| Pass | File | Model | Scope |
|------|------|-------|-------|
| A1 | [A1-launcher-c.md](A1-launcher-c.md) | Opus | `pym.c` — the single-file launcher |
| B1 | [B1-ci-build.md](B1-ci-build.md) | Sonnet | Workflow: matrix compile + artifacts + release |
| B2 | [B2-ci-smoke.md](B2-ci-smoke.md) | Sonnet | Workflow: full smoke-test job |

Review gating each commit: Fable or Opus.
