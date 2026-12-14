"""PyInstaller entry point for the standalone converter binary.

The installed distribution exposes ``brc_android_convert.__main__:main`` as a
console script (``brc-android-convert``).  PyInstaller cannot execute a console
script entry point directly, so this tiny file imports it and forwards the exit
code.  It intentionally contains no converter logic.
"""

import sys

from brc_android_convert.__main__ import main

if __name__ == "__main__":
    sys.exit(main())
