"""Entry point exercised as `testmod.exe <check> [args...]`.

testmod.exe is a hard link to pym.exe, so reaching this file at all already
proves the basename -> `python -m testmod` mapping.
"""

import sys

from testmod import checks


def main(argv):
    if len(argv) < 2:
        print("usage: testmod.exe <check> [args...]", file=sys.stderr)
        return 2
    name = argv[1]
    check = getattr(checks, "check_" + name, None)
    if check is None:
        known = sorted(a[len("check_"):] for a in dir(checks)
                       if a.startswith("check_"))
        print("no such check: %r (have: %s)" % (name, ", ".join(known)),
              file=sys.stderr)
        return 2
    check(argv[2:])
    print("PASS: %s" % name)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
