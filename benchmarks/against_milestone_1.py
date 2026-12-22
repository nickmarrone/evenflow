#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""PERF-7: a Project with nothing of milestone 2 in it costs within 5 % of what it did.

    benchmarks/against_milestone_1.py [--jobs N]

Checks milestone 1's last commit out into build/milestone-1, builds milestone_1_project.cpp in
Release against that engine and against this one, and runs both in turns. Returns 1 if the
target is missed. Run it on an otherwise idle machine. The first run takes some minutes, for the
other engine; later ones build only what changed.
"""

import argparse
import shutil
import statistics
import subprocess
import sys
import tempfile
from pathlib import Path

MILESTONE_1 = "77ea7572f40c404113a59c375eefb707090ef5b9"  # the merge just before milestone 2's spec
TARGET = 5.0  # %
ROUNDS = 7
BLOCKS = 3000  # 8 s of sound at 128 frames
SOURCE = Path(__file__).resolve().parent.parent
PROGRAM = "evenflow_milestone_1_project"


def run(*command, cwd=SOURCE):
    subprocess.run([str(part) for part in command], cwd=cwd, check=True, stdout=sys.stderr)


def old_source():
    """Milestone 1's sources, with this version of the program that measures."""
    folder = SOURCE / "build" / "milestone-1"
    if not (folder / "CMakeLists.txt").exists():
        run("git", "clone", "--quiet", "--no-checkout", SOURCE, folder)
        run("git", "checkout", "--quiet", MILESTONE_1, cwd=folder)
        # From here, as they are there already.
        for line in (folder / ".gitmodules").read_text().splitlines():
            if line.strip().startswith("path = "):
                path = line.split("=")[1].strip()
                shutil.copytree(SOURCE / path, folder / path, dirs_exist_ok=True,
                                ignore=shutil.ignore_patterns(".git"))
        with (folder / "benchmarks" / "CMakeLists.txt").open("a") as lists:
            lists.write(f"""
add_executable({PROGRAM} milestone_1_project.cpp)
target_include_directories({PROGRAM} PRIVATE "${{PROJECT_SOURCE_DIR}}/tests/engine")
target_link_libraries({PROGRAM} PRIVATE evenflow::engine)
""")
    shutil.copy(SOURCE / "benchmarks" / "milestone_1_project.cpp", folder / "benchmarks")
    return folder


def built(source, jobs):
    run("cmake", "--preset", "release", cwd=source)
    run("cmake", "--build", "--preset", "release", "--target", PROGRAM, "-j", jobs, cwd=source)
    return source / "build" / "release" / "benchmarks" / PROGRAM


def cost(program):
    with tempfile.TemporaryDirectory(dir=SOURCE / "build") as folder:
        done = subprocess.run([program, Path(folder) / "work", str(BLOCKS)], check=True,
                              capture_output=True, text=True)
    return float(done.stdout)


def main():
    parser = argparse.ArgumentParser(description="PERF-7: this version against milestone 1")
    parser.add_argument("--jobs", type=int, default=4, help="compilers at a time")
    arguments = parser.parse_args()
    old = built(old_source(), arguments.jobs)
    new = built(SOURCE, arguments.jobs)
    before, now = [], []
    for _ in range(ROUNDS):
        before.append(cost(old))
        now.append(cost(new))
    was, is_now = statistics.median(before), statistics.median(now)
    more = 100.0 * (is_now / was - 1.0)
    passed = more <= TARGET
    print(f"{'PASS' if passed else 'FAIL'} PERF-7 against-milestone-1: {is_now:.2f} % of one core, "
          f"in milestone 1 {was:.2f} %: {more:+.1f} % (target: at most +{TARGET:.0f} %)")
    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main())
