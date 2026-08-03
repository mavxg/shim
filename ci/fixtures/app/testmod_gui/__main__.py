"""GUI-subsystem entry point, run headless as testmod_gui.exe (a hard link to
pymw.exe).

pymw has no usable stderr by design (D9), so the only evidence it can leave
behind is a file: write a sentinel beside the launcher and exit 0.
"""

import os
import sys

sentinel = os.path.join(os.path.dirname(sys.executable), "gui-sentinel.txt")

with open(sentinel, "w", encoding="utf-8") as fh:
    fh.write("module: %s\n" % __spec__.name)
    fh.write("executable: %s\n" % sys.executable)
    fh.write("prefix: %s\n" % sys.prefix)
    fh.write("sys.path entries: %d\n" % len(sys.path))
