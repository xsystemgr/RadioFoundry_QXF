# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
"""Stand-alone entry point for PyInstaller / direct python execution.

PyInstaller bundles this file as the top-level script.  It adds the
tools/rfoundry directory to sys.path so the rfoundry package is found,
then delegates to loader_gui.main().
"""

import sys
import os

# When running as a frozen exe, __file__ is inside the temp extraction
# folder; the rfoundry package lives next to this script in the source
# tree.  Add the directory that contains the rfoundry/ package to the
# path so "from rfoundry import anytonecdc" works in both cases.
_here = os.path.dirname(os.path.abspath(__file__))
if _here not in sys.path:
    sys.path.insert(0, _here)

from rfoundry import loader_gui

if __name__ == "__main__":
    loader_gui.main()
