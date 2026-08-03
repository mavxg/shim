"""The individual smoke assertions (B2).

Each check raises AssertionError with a message that names the behaviour that
regressed; the workflow runs one check per named step so a red job points
straight at the broken decision.
"""

import os
import sys


def _same(a, b):
    return os.path.normcase(a) == os.path.normcase(b)


def _exe_dir():
    return os.path.dirname(sys.executable)


def _expected_sys_path():
    """D10's exact sequence, rebuilt from the launcher's own reported paths."""
    exe_dir = _exe_dir()
    runtime = os.path.join(exe_dir, "runtime")
    app = os.path.join(exe_dir, "app")
    return [
        runtime,
        os.path.join(runtime, "python%d%d.zip" % sys.version_info[:2]),
        os.path.join(runtime, "Lib"),
        os.path.join(runtime, "Lib", "site-packages"),
        app,
        os.path.join(app, "app.zip"),
        os.path.join(runtime, "base.zip"),
    ]


def check_argv(args):
    """Module mode: the exe basename picks the module, args pass through."""
    if sys.argv[0] != sys.executable:
        raise AssertionError(
            "sys.argv[0] is %r, expected the launcher path %r"
            % (sys.argv[0], sys.executable))
    tail = args[-3:]
    if tail != ["a", "b", "c"]:
        raise AssertionError(
            "sys.argv tail is %r, expected ['a', 'b', 'c']" % (tail,))
    if __name__ != "testmod.checks":
        raise AssertionError("checks module imported as %r" % __name__)
    print("sys.argv tail: %s" % " ".join(tail))


def check_syspath(args):
    """D10: exact sys.path order, app layers ahead of base layers."""
    expected = _expected_sys_path()
    actual = list(sys.path)
    for i, entry in enumerate(actual):
        print("sys.path[%d] = %s" % (i, entry))
    if len(actual) != len(expected) or not all(
            _same(a, e) for a, e in zip(actual, expected)):
        raise AssertionError(
            "sys.path does not match D10.\nexpected:\n  %s\nactual:\n  %s"
            % ("\n  ".join(expected), "\n  ".join(actual)))
    print("sys.prefix   = %s" % sys.prefix)
    print("sys.executable = %s" % sys.executable)


def check_shadow(args):
    """D10: a module in both layers resolves to the app.zip copy."""
    import basemod
    import shadowmod

    if basemod.LAYER != "base":
        raise AssertionError(
            "basemod came from %r (%s), expected base.zip"
            % (basemod.LAYER, basemod.__file__))
    if shadowmod.LAYER != "app":
        raise AssertionError(
            "shadowmod resolved to the %r layer (%s); app.zip must shadow "
            "base.zip" % (shadowmod.LAYER, shadowmod.__file__))
    print("basemod    -> %s" % basemod.__file__)
    print("shadowmod  -> %s" % shadowmod.__file__)


def check_mp(args):
    """D3/D6: ProcessPoolExecutor round-trip proves spawn re-entry."""
    from concurrent.futures import ProcessPoolExecutor

    from testmod.worker import work

    inputs = [3, 4, 5]
    parent = os.getpid()
    with ProcessPoolExecutor(max_workers=2) as pool:
        results = list(pool.map(work, inputs))

    for n, (pid, value, child_exe) in zip(inputs, results):
        if value != n * n:
            raise AssertionError(
                "worker returned %r for %r, expected %r" % (value, n, n * n))
        if pid == parent:
            raise AssertionError(
                "worker ran in the parent (pid %d); no child was spawned" % pid)
        if not _same(child_exe, sys.executable):
            raise AssertionError(
                "child sys.executable is %r, expected the launcher %r"
                % (child_exe, sys.executable))
    print("parent pid %d, worker pids %s"
          % (parent, sorted({r[0] for r in results})))


def check_env(args):
    """D8: use_environment=0 — PYTHON* vars cannot reach sys.path."""
    if not args:
        raise AssertionError("check_env needs the poison directory as an arg")
    poison = args[0]
    if not os.environ.get("PYTHONPATH"):
        raise AssertionError(
            "PYTHONPATH is unset, so this check proves nothing")
    hits = [p for p in sys.path if _same(p, poison)]
    if hits:
        raise AssertionError("PYTHONPATH entry leaked into sys.path: %r" % hits)
    try:
        import poisonmod
    except ImportError:
        pass
    else:
        raise AssertionError(
            "imported poisonmod from %s — PYTHONPATH was honoured"
            % poisonmod.__file__)
    print("PYTHONPATH=%s ignored" % os.environ["PYTHONPATH"])
