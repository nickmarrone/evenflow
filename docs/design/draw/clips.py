# SPDX-License-Identifier: AGPL-3.0-or-later
"""The Clip tab for audio and for notes, and the Scene tab."""
import math

from devices import grid_of
from kit import text_width
from parts import button, field, param, play_sign, segments, slider, switch


def next_action(c, x, y, w, on=True, a='Next', chance='75 %', b='Again'):
    """Three rows of 34 px: A with its chance, B, and when."""
    c.text(x, y + 17, 'A', 13, fill='muted')
    field(c, x + 16, y + 5, w - 16 - 56, 24, a, menu=True, name='Next Action A')
    field(c, x + w - 52, y + 5, 52, 24, chance, name='Chance of A')
    c.text(x, y + 49, 'B', 13, fill='muted')
    field(c, x + 16, y + 37, w - 16, 24, b, menu=True, name='Next Action B')
    field(c, x, y + 69, 80, 24, 'Played', menu=True, name='Next Action time')
    field(c, x + 86, y + 69, w - 86, 24, '2 times', name='Times played')


def launching(c, x, y, w):
    c.text(x, y + 11, 'Launch', 14, 600)
    param(c, x, y + 20, w, ('Mode', 'Trigger', 'menu'))
    param(c, x, y + 52, w, ('At', 'Global, 1 bar', 'menu'))
    param(c, x, y + 82, 74, ('Legato', '', 'off'))
    param(c, x + w - 102, y + 82, 102, ('Next Action', '', 'on'))
    next_action(c, x, y + 112, w)


def group(c, x, y, w, title, ps, top=20, row=32):
    c.text(x, y + 11, title, 14, 600)
    for i, q in enumerate(ps):
        param(c, x, y + top + i * row, w, q)


def placed(c, x, y, w, audio):
    """On the Timeline, in place of launching: where the clip is, and its fades."""
    c.text(x, y + 11, 'On the Timeline', 14, 600)
    half = (w - 12) / 2
    param(c, x, y + 20, w, ('Position', '33.1.1', 'field'))
    param(c, x, y + 52, w, ('Length', '4 bars', 'field'))
    if not audio:
        return
    param(c, x, y + 84, half, ('Fade in', '0', 'field'))
    param(c, x + half + 12, y + 84, half, ('out', '1 bar', 'field'))
    param(c, x, y + 116, w, ('Shape', 'Equal power', 'menu'))
    param(c, x, y + 148, half, ('Reversed', '', 'off'))


def curve(c, x, y, w, h, what, kind, on_timeline):
    """The curve under the waveform or the notes: which one, and its line."""
    tag, name, colour, points = what
    c.text(x, y + 13, 'Curve', 13, fill='muted')
    field(c, x + 38, y + 1, 178, 24, f'{tag}  {name}' if tag else name, menu=True, name='Which curve')
    bx = x + 222
    for s in ([] if on_timeline else ['+ Clip Automation']) + ['+ Clip Modulation']:
        bw = text_width(s, 13) + 18
        button(c, bx, y + 1, bw, 24, s)
        bx += bw + 6
    if w - (bx - x) > 150:
        c.text(bx + 6, y + 13, 'Length', 13, fill='muted')
        field(c, bx + 48, y + 1, 92, 24, "The clip's", menu=True, name='Length of the curve')
    wy, wh = y + 30, h - 30
    c.box(x, wy, w, wh, 'well', name='Curve ground')
    if tag:
        c.box(x, wy + wh / 2, w, 1, 'line', name='Zero')
    P = [(x + w * a, wy + 5 + (wh - 10) * (1 - v)) for a, v in points]
    d = f'M0 {P[0][1] - wy:.1f}' + ''.join(f'L{a - x:.1f} {b - wy:.1f}' for a, b in P) + f'H{w:.1f}'
    c.path(x, wy, d, stroke=colour, sw=2, name='Line')
    for a, b in P:
        c.dot(a - 4, b - 4, 8, colour, colour, 1.6, 'Point')
        c.target(a - 12, b - 12, 24, 24, 'Point')


MODULATION = ('C1', 'Breath', 'source Random', [(.05, .5), (.25, .85), (.5, .3), (.75, .7), (.95, .5)])
AUTOMATION = ('', 'Filter: Frequency', 'ink', [(.0, .2), (.5, .75), (.52, .3), (1, .6)])


def panel(c, x, y, H, audio, name, tint, on_timeline=False, stretch=None):
    """The settings at the left. Returns where the picture of the clip starts."""
    w = 140
    clip = [('Name', name, 'field'), ('Colour', "Track's", 'menu'), ('Signature', "Project's", 'menu'), ('Active', '', 'on')] + ([('Declick', '', 'on')] if audio else [])
    region = [('Start', '1.1.1', 'field'), ('End', '3.1.1', 'field'), ('Loop', '', 'on'), ('from', '1.1.1', 'field'), ('for', '2 bars', 'field')]
    cols = 4 if audio else 3
    full = cols * (w + 16) + 48 + (42 if audio else 0)
    with c.area('Clip settings', x, y, full, H, 'panel', r=4):
        group(c, x + 12, y + 6, w, 'Clip', clip)
        X = x + 12 + w + 16
        group(c, X, y + 6, w - 20, 'Plays', region)
        X += w - 4
        if audio:
            ww = w + 42
            c.text(X, y + 17, 'Stretch', 14, 600)
            switch(c, X + ww - 28, y + 17, True, 'Stretch')
            c.target(X + ww - 32, y + 5, 32, 24, 'Stretch')
            field(c, X, y + 31, ww, 24, stretch or 'High quality', menu=True, name='Stretch mode')
            c.text(X, y + 73, 'Tempo', 13, fill='muted')
            field(c, X + 42, y + 61, 58, 24, '172.00', name='Source tempo')
            button(c, X + 104, y + 61, 28, 24, '/2', name='Halve the tempo')
            button(c, X + 136, y + 61, 28, 24, 'x2', name='Double the tempo')
            if stretch == 'Slices':
                slices(c, X, y, ww)
            else:
                field(c, X, y + 89, 86, 24, 'Fit to bars', menu=True)
                c.text(X + 92, y + 101, 'Formants', 13, fill='muted')
                switch(c, X + ww - 28, y + 101, False, 'Keep formants')
                c.target(X + 88, y + 89, ww - 88, 24, 'Keep formants')
            for i, q in enumerate([('Transpose', '0 st', .5), ('Detune', '0 ct', .5), ('Gain', '-1.5 dB', .66)]):
                param(c, X, y + (146 if stretch == 'Slices' else 114) + i * 32, ww, q)
            X += ww + 16
        (placed(c, X, y + 6, w + 44, audio) if on_timeline else launching(c, X, y + 6, w + 44))
    return x + full + 6


def slices(c, X, y, ww):
    """What Slices have in place of Fit to bars and formants."""
    c.text(X, y + 101, 'Cut at', 13, fill='muted')
    field(c, X + 42, y + 89, ww - 42, 24, 'Transients', menu=True, name='Cut at')
    c.text(X, y + 129, 'Length', 13, fill='muted')
    field(c, X + 42, y + 117, 52, 24, '100 %', name='Length of the slices')
    c.text(X + 110, y + 129, 'Fill', 13, fill='muted')
    switch(c, X + ww - 28, y + 129, True, 'Fill')
    c.target(X + 106, y + 117, ww - 106, 24, 'Fill')


def ruler(c, x, y, w, bars, loop):
    c.box(x, y, w, 20, 'bar', name='Ruler')
    for i in range(bars * 4 + 1):
        xx = x + w * i / (bars * 4)
        if i < bars * 4:
            c.box(xx, y + (4 if i % 4 == 0 else 13), 1, 16 if i % 4 == 0 else 7, 'muted', name='Beat')
            c.text(xx + 5, y + 10, f'{i // 4 + 1}' if i % 4 == 0 else f'{i // 4 + 1}.{i % 4 + 1}', 12, 600 if i % 4 == 0 else 400, 'ink' if i % 4 == 0 else 'muted')
    c.target(x, y - 4, w, 24, 'Ruler')
    a, b = loop
    c.box(x + w * a, y + 25, w * (b - a), 12, 'ink', r=2, name='Loop')
    c.target(x + w * a, y + 20, w * (b - a), 24, 'Loop')


HITS = [(0, 1, 9), (.063, .35, 20), (.125, .95, 11), (.188, .3, 24), (.22, .5, 18), (.25, .9, 9), (.313, .4, 20), (.375, .95, 11), (.44, .5, 18), (.5, 1, 9), (.563, .35, 22), (.625, .95, 11), (.69, .6, 15), (.72, .5, 18), (.75, .85, 9), (.81, .4, 20), (.875, 1, 10), (.94, .7, 14)]


def sound(t):
    v = 0
    for a, h, d in HITS:
        if t >= a:
            v = max(v, h * math.exp(-(t - a) * d * 5))
    return v


def with_curve(kind, what, on_timeline):
    return lambda *a: kind(*a, what=what, on_timeline=on_timeline)


def audio(c, x, y, W, H, pr, t, room, what=None, on_timeline=False):
    X = panel(c, x, y, H, True, 'Amen cut', 'Amber', on_timeline)
    w = x + W - X
    with c.area('Waveform', X, y, w, H, 'panel', r=4, clip=True):
        c.text(X + 12, y + 16, 'Anchor', 13, fill='muted')
        c.text(X + 56, y + 16, '3 of 5, at 2.1.1', 14, 600)
        bx = X + 156
        for s in ('Add Anchor here', 'Set downbeat here', 'Delete Anchor'):
            bw = text_width(s, 13) + 18
            button(c, bx, y + 4, bw, 24, s)
            bx += bw + 5
        ox, ow = X + 8, w - 16
        ruler(c, ox, y + 30, ow, 2, (0, 1))
        low = 116 if what else 0
        wy, wh = y + 74, H - 82 - low
        if what:
            curve(c, ox, y + H - low - 2, ow, low - 6, what, 'audio', on_timeline)
        c.box(ox, wy, ow, wh, 'well', name='Waveform')
        mid = wy + wh / 2
        n = int(ow / 3)
        d = ''
        for i in range(n):
            q = i / n
            a = max(.6, sound(q) * (wh / 2 - 16) * (.75 + .25 * math.sin(i * 2.3)))
            d += f'M{i * 3 + 1} {wh / 2 - a:.1f}V{wh / 2 + a:.1f}'
        c.path(ox, wy, d, stroke='track Amber', sw=2, name='Sound')
        c.box(ox, mid, ow, 1, 'edge', name='Middle')
        for i, q in enumerate((0, .25, .5, .755, .985)):
            ax = ox + ow * q
            on = i == 2
            c.box(ax - .75, wy, 2.5 if on else 1.5, wh, 'ink' if on else 'muted', name='Anchor line')
            c.path(ax - 7, wy, 'M0 0H14L7 11Z', 'ink' if on else 'panel', stroke='ink', sw=1.5, name='Anchor')
            c.target(ax - 12, wy, 24, 24, f'Anchor {i + 1}')
        c.box(ox + ow * .27, wy, 2, wh, 'live', name='Playhead')
        c.text(ox + ow - 6, wy + wh - 11, 'Ctrl-click plays from there', 12, fill='muted', align='right')


NOTES = [(0, 3, 63, 100), (0, 3, 66, 84), (0, 3, 70, 90), (4, 1, 61, 70), (6, 2, 63, 104), (6, 2, 68, 96), (10, 1.5, 66, 62), (12, 3, 70, 110), (12, 3, 73, 90), (16, 4, 61, 98), (16, 4, 65, 80), (16, 4, 68, 88), (22, 1, 73, 60), (24, 2, 70, 112), (24, 2, 66, 100), (28, 3, 63, 92), (28, 3, 58, 85)]
CHOSEN = (7, 8)
BLACK = (1, 3, 6, 8, 10)
NAMES = 'C C# D D# E F F# G G# A A# B'.split()


def notes(c, x, y, W, H, pr, t, room, under=None):
    X = panel(c, x, y, H, False, 'Stabs', 'Blue')
    w = x + W - X
    with c.area('Notes', X, y, w, H, 'panel', r=4, clip=True):
        cx = X + 12
        c.text(cx, y + 16, 'Grid step', 13, fill='muted')
        field(c, cx + 56, y + 4, 106, 24, 'Follows zoom', menu=True, name='Grid step')
        c.text(cx + 178, y + 16, 'Snap', 13, fill='muted')
        switch(c, cx + 210, y + 16, True, 'Snap')
        c.target(cx + 176, y + 4, 64, 24, 'Snap')
        c.text(cx + 256, y + 16, 'Preview', 13, fill='muted')
        switch(c, cx + 304, y + 16, False, 'Preview')
        c.target(cx + 254, y + 4, 80, 24, 'Preview')
        c.text(cx + 352, y + 16, 'Velocity', 13, fill='muted')
        field(c, cx + 400, y + 4, 44, 24, '110', name='Velocity')
        c.text(cx + 456, y + 16, '2 notes chosen: A#4 and C#5', 13)
        kx, kw = X + 8, 44
        ox, ow = kx + kw, w - 16 - kw
        ruler(c, ox, y + 30, ow, 2, (0, 1))
        gy = y + 74
        vh = 70 if under else 44
        gh = H - 74 - vh - 14 - (28 if under else 0)
        lo, hi = 56, 75
        rh = gh / (hi - lo)
        Y = lambda n: gy + (hi - 1 - n) * rh
        for n in range(lo, hi):
            b = n % 12 in BLACK
            c.box(ox, Y(n), ow, rh - .8, 'well' if b else 'ground', name='Row ' + NAMES[n % 12])
            c.box(kx, Y(n), kw - 2, rh - .8, 'well' if b else 'ink', name='Key ' + NAMES[n % 12])
        for n in (60, 72):
            c.text(kx + kw - 6, Y(n) + rh / 2 - .4, f'C{n // 12 - 1}', 12, 600, 'ink on light', 'right')
        for i in range(1, 8):
            c.box(ox + ow * i / 8, gy, 1, gh, 'edge' if i == 4 else 'line', name='Beat line')
        vy = gy + gh + 6
        if under:
            under(c, kx, vy, w - 16, ox, ow, vh)
        else:
            c.text(kx, vy + vh / 2, 'Velocity', 12, fill='muted')
            c.box(ox, vy, ow, vh, 'well', name='Velocity lane')
        for i, (a, l, n, v) in enumerate(NOTES):
            nx, nw = ox + ow * a / 32, ow * l / 32 - 2
            on = i in CHOSEN
            c.box(nx, Y(n), nw, rh - .8, 'track Blue', r=2, name=f'Note {NAMES[n % 12]}{n // 12 - 1}')
            if on:
                c.box(nx - 1, Y(n) - 1.5, nw + 2, rh + 2, None, r=3, stroke='ink', sw=2, name='Chosen')
                c.text(nx + 6, Y(n) + rh / 2 - .4, f'{NAMES[n % 12]}{n // 12 - 1}', 12, 600, 'ink on light')
            vx = nx + [0, 5, 10][sum(1 for q in NOTES[:i] if q[0] == a)]
            if not under:
                c.box(vx, vy + vh * (1 - v / 127), 3, vh * v / 127, 'ink' if on else 'track Blue', name='Velocity')
        if not under:
            c.target(ox, vy, ow, vh, 'Velocity lane')
        c.box(ox + ow * .3, gy, 2, gh, 'live', name='Playhead')


def scene(c, x, y, W, H, pr, t, room):
    w = 640
    with c.area('Scene settings', x, y, w, H, 'panel', r=4):
        group(c, x + 12, y + 6, 180, 'Scene', [('Name', 'Drop wide', 'field'), ('Colour', 'Default', 'menu')])
        button(c, x + 12, y + 100, 180, 28, '', name='Launch Scene')
        play_sign(c, x + 24, y + 114, 11, 'ink')
        c.text(x + 42, y + 114, 'Launch', 14, 600)
        button(c, x + 12, y + 136, 180, 26, 'Capture playing clips')
        c.text(x + 12, y + 180, 'Makes a new Scene below', 13, fill='muted')
        c.text(x + 12, y + 197, 'from what plays now.', 13, fill='muted')
        X, ww = x + 214, 196
        c.text(X, y + 17, 'As it starts', 14, 600)
        param(c, X, y + 26, ww, ('Sets the tempo', '', 'on'))
        field(c, X, y + 61, 80, 24, '126.00', name='Scene tempo')
        c.text(X + 88, y + 73, 'BPM', 13, fill='muted')
        param(c, X, y + 92, ww, ('Sets the time signature', '', 'on'))
        field(c, X, y + 127, 40, 24, '4', name='Scene beats in a bar')
        c.text(X + 48, y + 139, '/', 14)
        field(c, X + 58, y + 127, 50, 24, '4', menu=True, name='Scene beat length')
        c.text(X, y + 171, 'While a clock is followed,', 13, fill='muted')
        c.text(X, y + 188, 'the Scene tempo is ignored.', 13, fill='muted')
        X += ww + 24
        c.text(X, y + 17, 'Next Action', 14, 600)
        switch(c, X + 154, y + 17, True, 'Next Action')
        c.target(X + 150, y + 5, 32, 24, 'Next Action')
        next_action(c, X, y + 30, 182, a='Next Scene', chance='100 %', b='None')
    X = x + w + 6
    W2 = W - w - 6
    with c.area('What it does', X, y, W2, H, 'panel', r=4):
        c.text(X + 12, y + 17, 'Launching it does this', 14, 600)
        ts = [q for q in pr.tracks if q.kind != 'Group']
        cw = (W2 - 24) / 2
        per = (len(ts) + 1) // 2
        for i, q in enumerate(ts):
            xx, cy = X + 12 + (i // per) * cw, y + 46 + (i % per) * 28
            clip = q.clips[4]
            now = q.clips[q.playing[0]] if q.playing else ''
            c.box(xx, cy - 9, 4, 18, 'track ' + q.colour, name='Colour')
            c.text(xx + 12, cy, q.name, 13, 600, width=70)
            if clip:
                play_sign(c, xx + 90, cy, 9, 'ink')
                c.text(xx + 106, cy, clip, 13, width=100)
            else:
                c.box(xx + 90, cy - 4, 8, 8, 'ink', name='Stops')
                c.text(xx + 106, cy, 'stops' if now else 'stays silent', 13, width=100)
            c.text(xx + 210, cy, f'now {now}' if now else '', 13, fill='muted', width=cw - 220)
