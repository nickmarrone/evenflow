# SPDX-License-Identifier: AGPL-3.0-or-later
"""Patch view: jacks at Sources and Destinations, and the mappings as cables."""
from math import hypot

from kit import text_width

KINDS = {'L': 'LFO', 'E': 'Envelope', 'Q': 'Sequencer', 'F': 'Follower', 'R': 'Random', 'M': 'Macro', 'N': 'Note'}
D = 18  # a jack; a plug is 20


class Patch:
    """to: Destination -> the tag plugged in. away: (tag, name) of Destinations out of sight."""

    def __init__(self, c, tag, to, away=(), all=False, opacity=.6, drag=None, stub_at=None):
        self.c, self.tag, self.to, self.away, self.all, self.opacity, self.drag, self.stub_at = c, tag, to, away, all, opacity, drag, stub_at
        self.sources, self.jacks = {}, {}

    def source(self, x, cy, tag, kind, used):
        self.sources[tag] = (x, cy, kind, used)
        self.c.target(x - 12, cy - 12, 24, 24, tag + ' jack')

    def jack(self, x, cy, name):
        while name in self.jacks:  # two Devices may each have a setting of this name
            name += "'"
        self.jacks[name] = (x, cy)
        self.c.target(x - 12, cy - 12, 24, 24, name + ' jack')

    def cable(self, a, b, kind, n=0, strong=False):
        """Hangs from both its plugs, as a cable on a rack does: the further apart they are, the lower."""
        c, o = self.c, min(1, self.opacity + (.3 if strong else 0))
        dx, dy = b[0] - a[0], b[1] - a[1]
        sag = (20 + .2 * hypot(dx, dy)) * (1 + .05 * (n % 4))  # how far its middle is under the straight line
        # A parabola, which a hanging cable is close to, as a cubic curve.
        x, y = dx / 2, dy / 2 + 2 * sag
        d = f'M0 0C{x * 2 / 3:.1f} {y * 2 / 3:.1f} {dx + (x - dx) * 2 / 3:.1f} {dy + (y - dy) * 2 / 3:.1f} {dx:.1f} {dy:.1f}'
        for col, sw in (('well', 7), ('source ' + kind, 4)):
            c.path(a[0], a[1], d, stroke=col, sw=sw, name='Cable' if sw == 4 else "Cable's edge", opacity=o)

    def ring(self, x, cy, name, wanted=False):
        c = self.c
        c.dot(x - D / 2, cy - D / 2, D, 'nickel', name=name + ' jack', edge=True)
        c.dot(x - 5, cy - 5, 10, 'well', name='Hole')
        if wanted:
            c.dot(x - 12, cy - 12, 24, None, 'source ' + KINDS[self.tag[0]], 2, 'Can be moved')

    def plug(self, x, cy, tag):
        c = self.c
        c.dot(x - 12, cy - 12, 24, 'well', name='Plug edge')
        c.dot(x - 10, cy - 10, 20, 'source ' + KINDS[tag[0]], name=tag + ' plug', edge=True)
        c.text(x, cy, tag, 12, 700, 'ink on light', 'centre')

    def finish(self):
        c = self.c
        if isinstance(self.drag, str):  # it hangs just beside that jack
            x, y = self.jacks[self.drag]
            self.drag = (x + 3, y + 5)
        shown = lambda tag: self.all or tag == self.tag
        stubs = []
        if self.stub_at:
            x, cy = self.stub_at(c) if callable(self.stub_at) else self.stub_at
            for tag, name in self.away:
                if shown(tag):
                    w = text_width(name, 13) + 50
                    stubs.append((x, cy, w, tag, name))
                    x += w + 8
        n = 0
        ends = [(self.jacks[k], t) for k, t in self.to.items() if k in self.jacks and shown(t)] + [((x + 13, cy), t) for x, cy, w, t, _ in stubs]
        for x, cy, w, t, name in stubs:  # the labels lie under the cables' ends
            c.box(x, cy - 13, w, 26, 'field', r=13, stroke='edge', name='Goes to ' + name, edge=True)
            c.text(x + 28, cy, name, 13)
            c.path(x + w - 13, cy - 4, 'M0 0L4 4L0 8', stroke='ink', sw=1.6, name='Go there')
            c.target(x, cy - 13, w, 26, 'Go to ' + name)
        for b, t in ends:
            a = self.sources[t]
            self.cable(a, b, a[2], n, t == self.tag and self.all)
            n += 1
        if self.drag:
            a = self.sources[self.tag]
            self.cable(a, self.drag, a[2], strong=True)
        for k, (x, cy) in self.jacks.items():
            if k in self.to:
                self.plug(x, cy, self.to[k])
            else:
                self.ring(x, cy, k, bool(self.drag))
        for t, (x, cy, kind, used) in self.sources.items():
            self.ring(x, cy, t)
            if used or self.drag and t == self.tag:
                c.dot(x - 6, cy - 6, 12, 'source ' + kind, name=t + ' plug')
        for x, cy, w, t, name in stubs:
            self.plug(x + 13, cy, t)
        if self.drag:
            x, y = self.drag
            self.plug(x, y, self.tag)
            c.path(x + 6, y + 5, 'M0 0V15L4 11.5L6.5 17L9 16L6.5 10.5H11.5Z', 'white', stroke='ink on light', sw=1, name='Pointer')
