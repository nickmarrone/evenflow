#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Takes the manual's pictures from the running app.

    cmake --build --preset debug
    python3 docs/manual/pictures/make.py            # all of them
    python3 docs/manual/pictures/make.py grid mixer # those of some scripts

Each *.steps file here is a script for the window (docs/testing-the-window.md)
whose `picture` steps name the pictures. A line "# with: SOUND PLUGINS CV" says
what the app starts with. The sounds and notes are made here, so nothing in a
picture belongs to anyone. Needs Pillow, and what the window's tests need.
"""

import math
import os
import pathlib
import random
import struct
import subprocess
import sys
import tempfile
import wave

from PIL import Image

HERE = pathlib.Path(__file__).resolve().parent
REPOSITORY = HERE.parents[2]
RUNNER = REPOSITORY / "build/debug/tests/evenflow_tests"
RATE = 48_000
MARGIN = 0  # pixels around a part
COLOURS = 128


def write_wav(file, samples):
    peak = max(1e-9, max(abs(s) for s in samples))
    with wave.open(str(file), "wb") as out:
        out.setnchannels(1)
        out.setsampwidth(2)
        out.setframerate(RATE)
        out.writeframes(b"".join(struct.pack("<h", int(s / peak * 0.7 * 32767)) for s in samples))


def loop(bars, bpm, hits):
    """Sums `hits`, (beat, sound) pairs, where sound(seconds) is 0 in the end."""
    frames = round(bars * 4 * 60 / bpm * RATE)
    samples = [0.0] * frames
    for beat, length, sound in hits:
        start = round(beat * 60 / bpm * RATE)
        for n in range(min(round(length * RATE), frames - start)):
            samples[start + n] += sound(n / RATE)
    return samples


def kick(t):
    return math.sin(2 * math.pi * (45 * t + 6 * (1 - math.exp(-t * 30)))) * math.exp(-t * 9)


def snare(noise):
    return lambda t: (0.6 * noise.uniform(-1, 1) + 0.3 * math.sin(2 * math.pi * 190 * t)) * math.exp(-t * 16)


def hat(noise):
    return lambda t: 0.25 * noise.uniform(-1, 1) * math.exp(-t * 60)


def bass(frequency):
    return lambda t: 0.6 * math.tanh(2 * math.sin(2 * math.pi * frequency * t)) * math.exp(-t * 4)


def chord(frequencies, length):
    def sound(t):
        shape = min(1.0, t * 3) * min(1.0, (length - t) * 3)
        return shape * sum(math.sin(2 * math.pi * f * t) for f in frequencies) / len(frequencies)
    return sound


def write_midi(file, notes):
    """notes: (start, length, pitch, velocity), times in beats."""
    events = []
    for start, length, pitch, velocity in notes:
        events.append((round(start * 96), 1, bytes([0x90, pitch, velocity])))
        events.append((round((start + length) * 96), 0, bytes([0x80, pitch, 0])))
    track = b""
    now = 0
    for at, _, message in sorted(events):
        wait = at - now
        now = at
        track += (bytes([0x80 | wait >> 7]) if wait > 127 else b"") + bytes([wait & 0x7F]) + message
    track += b"\x00\xff\x2f\x00"
    file.write_bytes(b"MThd" + struct.pack(">IHHH", 6, 0, 1, 96) + b"MTrk" + struct.pack(">I", len(track)) + track)


def write_material(folder):
    noise = random.Random(1)
    beat = [(b, 0.5, kick) for b in (0, 2.5, 4, 6.5, 7.25)]
    beat += [(b, 0.3, snare(noise)) for b in (1, 3, 5, 7)]
    beat += [(b / 2, 0.1, hat(noise)) for b in range(16)]
    write_wav(folder / "Beat.wav", loop(2, 120, beat))
    write_wav(folder / "Beat fill.wav", loop(
        2, 120, beat + [(7 + b / 4, 0.2, snare(noise)) for b in range(4)]))
    write_wav(folder / "Loop 95.wav", loop(4, 95, beat + [(b + 8, l, s) for b, l, s in beat]))
    notes = [(0, 55.0), (1.5, 55.0), (2, 65.4), (3, 73.4), (4, 55.0), (5.5, 55.0), (6, 49.0), (7, 43.7)]
    write_wav(folder / "Bass.wav", loop(2, 120, [(b, 0.6, bass(f)) for b, f in notes]))
    write_wav(folder / "Bass high.wav", loop(2, 120, [(b, 0.6, bass(2 * f)) for b, f in notes]))
    write_wav(folder / "Pad.wav", loop(4, 120, [
        (0, 4.2, chord((220, 261.6, 329.6), 4.2)), (8, 4.0, chord((174.6, 220, 261.6), 4.0))]))
    write_midi(folder / "Melody.mid", [
        (0, 0.5, 69, 100), (0.5, 0.5, 72, 80), (1, 1, 76, 110), (2, 0.5, 74, 90), (2.5, 0.5, 72, 70),
        (3, 1, 69, 100), (4, 0.5, 67, 96), (4.5, 0.5, 69, 78), (5, 1, 72, 112), (6, 1.5, 67, 88),
        (7.5, 0.5, 71, 64)])
    write_midi(folder / "Chords.mid", [
        (bar * 4, 3.5, pitch, 90) for bar, pitches in enumerate(((57, 60, 64), (53, 57, 60)))
        for pitch in pitches])


def keep(file, area):
    with Image.open(file) as screen:
        picture = screen.convert("RGB")
    if area:
        x, y, width, height = area
        picture = picture.crop((x - MARGIN, y - MARGIN, x + width + MARGIN, y + height + MARGIN))
    picture.quantize(COLOURS, dither=Image.Dither.NONE).save(HERE / file.name, optimize=True)
    print(f"{file.name}: {picture.width} x {picture.height}, {(HERE / file.name).stat().st_size // 1024} KiB")


def take(steps, folder):
    environment = dict(os.environ, EVENFLOW_UI_SCRIPT=str(steps), EVENFLOW_UI_SCALE="2")
    for line in steps.read_text().splitlines():
        if line.startswith("# with: "):
            for option in line.removeprefix("# with: ").split():
                name, _, value = option.partition("=")
                environment[f"EVENFLOW_UI_{name}"] = value or "1"
    done = subprocess.run([RUNNER, "[.explore]"], cwd=folder, env=environment, text=True,
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    areas = {}
    for line in done.stdout.splitlines():
        if line.startswith("area: "):
            name, *area = line.removeprefix("area: ").rsplit(" ", 4)
            areas[name] = tuple(map(int, area))
    print(f"== {steps.stem}")
    if done.returncode != 0 or "All tests passed" not in done.stdout:
        print(done.stdout)
        for file in folder.glob("*.png"):
            file.unlink()
        return False
    if os.environ.get("EVENFLOW_UI_SHOW_PARTS"):  # for writing a script: what its `parts` print
        print(done.stdout)
    for file in sorted(folder.glob("*.png")):
        keep(file, areas.get(file.name))
        file.unlink()
    return True


def main(names):
    scripts = [HERE / f"{name}.steps" for name in names] or sorted(HERE.glob("*.steps"))
    with tempfile.TemporaryDirectory(prefix="evenflow-manual-") as folder:
        folder = pathlib.Path(folder)
        write_material(folder)
        return all([take(steps, folder) for steps in scripts])


if __name__ == "__main__":
    sys.exit(0 if main(sys.argv[1:]) else 1)
