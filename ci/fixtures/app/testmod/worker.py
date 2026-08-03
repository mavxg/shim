"""Worker for the multiprocessing round-trip (D3/D6).

Deliberately *not* in __main__: spawn children pickle functions by
qualified name, and the child's __main__ is multiprocessing's own stub.
Living in the app layer also means the child only finds this module if it
inherited the parent's sys.path, which is part of what we are proving.
"""

import os
import sys


def work(n):
    """Return enough state for the parent to prove this ran in a real child."""
    return (os.getpid(), n * n, sys.executable)
