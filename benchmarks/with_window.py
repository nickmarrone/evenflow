#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""TEST-12: the Projects of PERF-1 and PERF-4 play without dropouts with the window open, in both
layouts and in Patch view, and the window answers within a frame or so.

    benchmarks/with_window.py [--jobs N] [--seconds N]

Builds the app and its tests in Release, and works the app on a desktop of its own, playing into
a PipeWire of its own (Linux, see docs/testing-the-window.md). That desktop has no graphics
hardware: the window is painted by the processor, which costs more than on a screen. Returns 1 if
a target is missed. Run it on an otherwise idle machine; it takes seven minutes.
"""

import argparse
import os
import subprocess
import sys
import tempfile
from pathlib import Path

SOURCE = Path(__file__).resolve().parent.parent
BUILD = SOURCE / "build" / "release"


def main():
    parser = argparse.ArgumentParser(description="TEST-12: the targets with the window open")
    parser.add_argument("--jobs", type=int, default=4, help="compilers at a time")
    parser.add_argument("--seconds", type=int, default=60, help="how long each is played")
    arguments = parser.parse_args()
    for command in (["cmake", "--preset", "release"],
                    ["cmake", "--build", "--preset", "release", "-j", str(arguments.jobs)]):
        subprocess.run(command, cwd=SOURCE, check=True, stdout=sys.stderr)
    with tempfile.TemporaryDirectory(dir=BUILD) as folder:
        projects = Path(folder) / "projects"
        projects.mkdir()
        subprocess.run([BUILD / "benchmarks" / "evenflow-benchmarks", "--write", projects],
                       check=True)
        done = subprocess.run(
            [BUILD / "tests" / "evenflow_tests", "The targets hold with the window open"],
            env=os.environ | {"EVENFLOW_BENCHMARK_PROJECTS": str(projects),
                              "EVENFLOW_BENCHMARK_SECONDS": str(arguments.seconds)},
            check=False)
    return 0 if done.returncode == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
