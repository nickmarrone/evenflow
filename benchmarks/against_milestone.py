#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""PERF-7, PERF-12, PERF-19, PERF-26: a Project with nothing newer than milestone 1 (or 2, 3, 4)
in it costs within 5 % of what it did then.

    benchmarks/against_milestone.py [--jobs N] 1|2|3|4

Checks the milestone's last commit out into build/milestone-1 (or -2, -3, -4), builds earlier_project.cpp in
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

LAST = {
    1: "77ea7572f40c404113a59c375eefb707090ef5b9",  # the merge just before milestone 2's spec
    2: "abea721e72834d6c28fba5c12f4d2849a9bef090",  # the merge just before milestone 3's first
    3: "a6a3759c76d72fdf827c8f3db4e60c66be60842a",  # the merge just before milestone 4's spec
    4: "cae3a919c079e4082c495ea4531c5c10abc27f78",  # the merge just before milestone 5's spec
}
REQUIREMENT = {1: "PERF-7", 2: "PERF-12", 3: "PERF-19", 4: "PERF-26"}
TARGET = 5.0  # %
ROUNDS = 7
BLOCKS = 3000  # 8 s of sound at 128 frames
SOURCE = Path(__file__).resolve().parent.parent
PROGRAM = "evenflow_earlier_project"


def run(*command, cwd=SOURCE):
    subprocess.run([str(part) for part in command], cwd=cwd, check=True, stdout=sys.stderr)


def old_source(milestone):
    """The milestone's sources, with this version of the program that measures."""
    folder = SOURCE / "build" / f"milestone-{milestone}"
    if not (folder / "CMakeLists.txt").exists():
        run("git", "clone", "--quiet", "--no-checkout", SOURCE, folder)
        run("git", "checkout", "--quiet", LAST[milestone], cwd=folder)
        # From here, as they are there already.
        for line in (folder / ".gitmodules").read_text().splitlines():
            if line.strip().startswith("path = "):
                path = line.split("=")[1].strip()
                shutil.copytree(SOURCE / path, folder / path, dirs_exist_ok=True,
                                ignore=shutil.ignore_patterns(".git"))
        lists = folder / "benchmarks" / "CMakeLists.txt"
        text = lists.read_text()
        if PROGRAM not in text:  # milestone 1 had none yet
            lists.write_text(text + f"""
add_executable({PROGRAM} earlier_project.cpp)
target_include_directories({PROGRAM} PRIVATE "${{PROJECT_SOURCE_DIR}}/tests/engine")
target_link_libraries({PROGRAM} PRIVATE evenflow::engine)
""")
    shutil.copy(SOURCE / "benchmarks" / "earlier_project.cpp", folder / "benchmarks")
    return folder


def built(source, jobs):
    run("cmake", "--preset", "release", cwd=source)
    run("cmake", "--build", "--preset", "release", "--target", PROGRAM, "-j", jobs, cwd=source)
    return source / "build" / "release" / "benchmarks" / PROGRAM


def cost(program, milestone):
    with tempfile.TemporaryDirectory(dir=SOURCE / "build") as folder:
        done = subprocess.run([program, Path(folder) / "work", str(BLOCKS), str(milestone)],
                              check=True, capture_output=True, text=True)
    return float(done.stdout)


def main():
    parser = argparse.ArgumentParser(description="this version against an earlier one")
    parser.add_argument("milestone", type=int, choices=sorted(LAST))
    parser.add_argument("--jobs", type=int, default=4, help="compilers at a time")
    arguments = parser.parse_args()
    old = built(old_source(arguments.milestone), arguments.jobs)
    new = built(SOURCE, arguments.jobs)
    before, now = [], []
    for _ in range(ROUNDS):
        before.append(cost(old, arguments.milestone))
        now.append(cost(new, arguments.milestone))
    was, is_now = statistics.median(before), statistics.median(now)
    more = 100.0 * (is_now / was - 1.0)
    passed = more <= TARGET
    print(f"{'PASS' if passed else 'FAIL'} {REQUIREMENT[arguments.milestone]} against-milestone-"
          f"{arguments.milestone}: {is_now:.2f} % of one core, then {was:.2f} %: {more:+.1f} % (target: at most +{TARGET:.0f} %)")
    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main())
