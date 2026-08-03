"""Build a layer zip (base.zip / app.zip) for the B2 smoke test.

    python mkzip.py <source-dir> <destination.zip>

Stored, not deflated: nothing here is big enough to compress, and a stored
zip keeps the fixture independent of the runtime's zlib. __pycache__ is
skipped — a stray host-built .pyc would carry the wrong magic number for the
runtime under test.

Runs on the runner's own Python (actions/setup-python), never the assembled
runtime.
"""

import pathlib
import sys
import zipfile


def main(argv):
    if len(argv) != 3:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    src = pathlib.Path(argv[1])
    with zipfile.ZipFile(argv[2], "w", zipfile.ZIP_STORED) as z:
        for path in sorted(src.rglob("*.py")):
            if path.is_file() and "__pycache__" not in path.parts:
                z.write(path, path.relative_to(src).as_posix())
        names = z.namelist()
    if not names:
        print("no modules found under %s" % src, file=sys.stderr)
        return 1
    print("%s <- %s" % (argv[2], ", ".join(names)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
