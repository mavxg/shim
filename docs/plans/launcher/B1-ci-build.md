# B1 — CI build + publish workflow (model: Sonnet)

Read [README.md](README.md) — D1, D12, and Implementation notes. Requires A1
(`pym.c`) to exist.

## Goal

`.github/workflows/build.yml`:

- Triggers: push (all branches), pull_request, and tags `v*`.
- Job `build` on `windows-latest`, matrix `python-version: ['3.12', '3.13']`
  (x64 only).
- Steps: `actions/setup-python` with the matrix version; locate its
  `include\` and `libs\` (`python -c "import sysconfig..."`); set up MSVC
  (`ilammy/msvc-dev-cmd` or vcvars via shell) ; compile per the README's cl
  lines — console exe and `/DPYMW` GUI exe — with the version-correct
  `/DELAYLOAD:python3XX.dll` derived from the matrix version.
- Artifact names: `pym-<pyver>-amd64.exe`, `pymw-<pyver>-amd64.exe`
  (e.g. `pym-3.13-amd64.exe`), uploaded via `actions/upload-artifact`.
- On `v*` tag: create a GitHub Release and attach all four exes
  (`softprops/action-gh-release` or `gh release`).

## Acceptance check

Workflow YAML parses (`actionlint` if available, else careful review); a push
to a branch produces the four artifacts; the release step is gated on
`startsWith(github.ref, 'refs/tags/v')`. Leave a job named `smoke` out — B2
adds it to this same file.
