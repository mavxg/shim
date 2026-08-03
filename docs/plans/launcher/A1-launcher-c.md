# A1 — pym.c: single-file Windows launcher (model: Opus)

Read [README.md](README.md) first — decisions D1–D11 and the
"Implementation notes" section are the contract; do not re-litigate them.

## Goal

Write `pym.c` at the repo root: one C source that compiles into both
`pym.exe` (console, `wmain`) and `pymw.exe` (GUI, `wWinMain`, selected by
`/DPYMW`), implementing:

1. Exe-basename → `python -m <basename>` semantics (D7 validation, D9 errors).
2. Spawn re-entry: trailing `--multiprocessing-fork` → python.exe emulation
   with `parse_argv=1` (D6).
3. Explicit path config relative to the exe dir (D5, D11, Implementation
   notes), delay-load hook for `runtime\python3XX.dll` (D2).
4. Interpreter defaults per D8; `executable == base_executable == exe path`
   per D3.

Version-agnostic source (D1): no literal `313` anywhere — stringize
`PY_MAJOR_VERSION`/`PY_MINOR_VERSION`.

## Constraints

- Modern PyConfig API only (`PyConfig_InitIsolatedConfig`,
  `Py_InitializeFromConfig`, `Py_RunMain`). No deprecated `Py_SetPath`/
  `Py_SetProgramName`/`PySys_SetArgv`.
- Wide-char (UTF-16) throughout; use `PyConfig_SetString` for wchar fields.
- Handle `PyStatus` failures: report via the D9 channel (stderr / MessageBoxW),
  distinguish `PyStatus_IsExit`.
- No other source files, no .rc (D12). Windows-only; no #ifdef for other OSes.
- Long-path safety: use a reasonable fixed buffer (e.g. 32K wchar) or
  document MAX_PATH acceptance — pick one and be consistent.

## Acceptance check

No compiler exists locally — correctness is by review plus B1/B2 CI. Before
committing, self-review against: every PyConfig field named in the README's
implementation notes is set; delay-load hook returns NULL on fallback; both
subsystem variants compile in your head (all Win32 headers included:
windows.h, delayimp.h, Python.h ordering). Keep the file readable — this is
the one artifact humans will maintain.
