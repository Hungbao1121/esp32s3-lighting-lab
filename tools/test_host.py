"""Run offline logic tests. Requires Python 3.10+ and a native C17 compiler."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
subprocess.run([sys.executable, "-m", "unittest", "discover", "-s", "gui",
                "-p", "test_*.py"], cwd=root, check=True)
a, b, c = [root / "firmware" / board / "main"
           for board in ("A_Lamp_Keys", "B_Sensor_Keys", "C_Gateway")]
assert (a / "demo_policy.h").read_bytes() == (b / "demo_policy.h").read_bytes()
suites = [
    ([a], [a.parent / "tests/test.c", a / "lamp.c", a / "selftest.c"]),
    ([b], [b.parent / "tests/test.c", b / "sense.c"]),
    ([c], [c.parent / "tests/test.c", c / "gateway.c", c / "selftest.c"]),
    ([a,b,c], [root / "tests/test.c", root / "tests/a_test.c", a / "lamp.c",
               b / "sense.c", c / "gateway.c"]),
]
with tempfile.TemporaryDirectory() as build:
    for index, (includes, sources) in enumerate(suites):
        exe = Path(build) / ("logic%d.exe" % index)
        subprocess.run([os.environ.get("CC", "gcc"), "-O2", "-Wall", "-Wextra",
                        "-Werror", "-std=c17", *["-I" + str(i) for i in includes],
                        *sources, "-o", exe], check=True)
        subprocess.run([exe], check=True)
print("All host logic tests passed.")
