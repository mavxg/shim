"""Smoke-test stand-in for the runtime build's sitecustomize.py (D4/D10).

Lives in <runtime>\\Lib\\site-packages, so `site` imports it *after* it has
processed that directory's .pth files. Layer ordering is owned here, not by a
base.pth: the app layer is added first (with full .pth semantics, so app.pth
pulls in app.zip), then base.zip is appended behind it. Result:

    ... runtime\\Lib\\site-packages, app, app\\app.zip, runtime\\base.zip

i.e. loose app files beat app.zip beat base.zip.

The real runtime ships its own copy of this file; this one only has to be
faithful enough to prove the launcher's half of the contract.
"""

import os
import site
import sys

# sys.executable is the launcher (D3), and the app layer sits beside it.
_app_dir = os.path.join(os.path.dirname(sys.executable), "app")
if os.path.isdir(_app_dir):
    site.addsitedir(_app_dir)

# sys.prefix is the runtime dir (the launcher sets prefix == home == runtime).
_base_zip = os.path.join(sys.prefix, "base.zip")
if os.path.exists(_base_zip) and _base_zip not in sys.path:
    sys.path.append(_base_zip)
