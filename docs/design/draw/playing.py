# SPDX-License-Identifier: AGPL-3.0-or-later
"""Playing, and the rest of the toolbox (milestone 5): the browser, controllers, Cue and the
crossfader, tools for notes, MIDI effects, seven more effects, frozen tracks, places and tempo sync."""
import copy
import math

import clips
import cv
import devices
from kit import Canvas, text_width
from parts import arrow_down, button, chip, field, param, play_sign, segments, slider, switch, tabs, warn_sign

FLAKE = 'M6 0V12M.8 3L11.2 9M11.2 3L.8 9'
FLAG = 'M0 12V0H9L6.5 3.5L9 7H1.5'


class Live:
    """What a drawing shows of this milestone."""

    def __init__(self, **k):
        self.sync = k.get('sync')            # None: off; else how many others, in words
        self.browser = k.get('browser')      # the page that is open
        self.cue = k.get('cue', False)       # a cue output is chosen
        self.fade = k.get('fade', .5)
        self.controls = k.get('controls')    # name -> what moves it, while controllers are mapped
        self.preview = k.get('preview', True)
        self.places = k.get('places')


# ---------------------------------------------------------------- the transport
def sync_button(c, x, live):
    c.text(x, 12, 'Tempo sync', 12, fill='muted')
    button(c, x, 21, 62, 24, live.sync or 'Off', on=bool(live.sync), name='Tempo sync')
    return x + 74


def map_button(c, x, live):
    """Two faders and a pad: controllers are being mapped."""
    on = live.controls is not None
    c.box(x, 10, 34, 32, 'ink' if on else 'field', r=3, stroke=None if on else 'edge', name='Map controllers', edge=True)
    fg = 'ink on light' if on else 'ink'
    for k, up in ((0, 5), (1, 11)):
        c.box(x + 9 + k * 7, 18, 2, 17, fg, name='Groove')
        c.box(x + 7 + k * 7, 18 + up - 2, 6, 4, fg, r=1, name='Fader')
    c.box(x + 22, 19, 6, 6, None, r=1, stroke=fg, sw=1.6, name='Pad')
    c.box(x + 22, 28, 6, 6, fg, r=1, name='Pad')
    c.target(x, 10, 34, 32, 'Map controllers')


# ---------------------------------------------------------------- the browser
def browser_button(c, x, y, w):
    """In the folded panel: opens the browser."""
    c.box(x, y, w, 28, 'field', r=3, stroke='edge', name='Browser', edge=True)
    c.dot(x + w / 2 - 8, y + 6, 11, None, 'ink', 2, 'Glass')
    c.path(x + w / 2 + 2, y + 16, 'M0 0L5 5', stroke='ink', sw=2, name='Handle')
    c.target(x, y, w, 28, 'Browser')


def star(c, x, cy, on, name):
    c.path(x, cy - 6, 'M6 0L7.8 4.2L12 4.6L8.8 7.4L9.8 12L6 9.5L2.2 12L3.2 7.4L0 4.6L4.2 4.2Z', 'ink' if on else None, None if on else 'muted', 1.3, 'Favourite' if on else 'No favourite')
    c.target(x - 6, cy - 12, 24, 24, name + ' favourite')


PAGES = ['Sounds', 'Devices', 'Plugins', 'Presets', 'Grooves', 'Tunings', 'This Project']
FOUND = {
    'Sounds': (['Rain 01', 'Rain 02', 'Rain on tin', 'Rainstick', 'Rain loop', 'Raindrops', 'Rain, gutter'],
               ['0:42', '1:10', '0:18', '0:03', '120.0', '96.0', '0:31'], 2,
               [('Rain on tin.wav', 600), ('0:18, 48 kHz, stereo', 400), ('Field recordings / Porch', 400)]),
    'Presets': (['Rain pad', 'Rainy tines', 'Rain delay', 'Raindrop pluck', 'Slow rain'], ['Synth', 'Synth', 'Delay', 'Arpeggiator', 'Reverb'], 1,
                [('Rainy tines', 600), ('Synth, by its maker', 400), ('Tags: keys, soft', 400)]),
}


def browser(c, p, top, H, live):
    """At the left: one field, seven kinds, what was found, and what is chosen."""
    w = p.left - 1
    X, W = 8, w - 16
    c.box(0, top, w, 34, 'bar', name='Tabs ground')
    tabs(c, 8, top + 6, ['CV', 'Browser'], 'Browser')
    from parts import fold_button
    fold_button(c, w - 33, top + 6, True)
    y = top + 42
    c.box(X, y, W, 28, 'well', r=3, stroke='edge', name='Search', edge=True)
    c.dot(X + 8, y + 7, 10, None, 'muted', 1.8, 'Glass')
    c.path(X + 17, y + 16, 'M0 0L4 4', stroke='muted', sw=1.8, name='Handle')
    c.text(X + 28, y + 14, 'rain', 14)
    c.path(X + W - 18, y + 10, 'M0 0L8 8M8 0L0 8', stroke='ink', sw=1.6, name='Clear')
    c.target(X, y, W - 28, 28, 'Search')
    c.target(X + W - 28, y, 28, 28, 'Clear the search')
    y += 36
    half = (W - 4) / 2
    for i, s in enumerate(PAGES):
        on = s == live.browser
        wide = i == len(PAGES) - 1
        xx, yy = X + (i % 2) * (half + 4), y + (i // 2) * 27
        button(c, xx, yy, W if wide else half, 24, s, on)
    y += 4 * 27 + 8
    names, facts, chosen, about = FOUND[live.browser]
    c.text(X + 2, y + 10, f'{len(names)} found', 13, 600)
    if live.browser == 'Sounds':
        c.text(X + W, y + 10, 'in 3 folders', 13, fill='muted', align='right')
    y += 22
    foot = 132 if live.browser == 'Sounds' else 112
    end = top + H - foot
    seen = int((end - y - 30) // 27)
    for i, (n, f) in enumerate(list(zip(names, facts))[:seen]):
        on = i == chosen
        c.box(X, y, W, 25, 'ink' if on else 'panel', r=2, name=n)
        fg = 'ink on light' if on else 'ink'
        if not on:
            star(c, X + 7, y + 12.5, i in (0, 4), n)
        else:
            if live.browser == 'Sounds':
                c.path(X + 9, y + 7, 'M0 0V11L9 5.5Z', 'ink on light', name='Plays')
                c.target(X, y, 24, 25, 'Stop the preview')
            else:  # in the chain now, being tried
                c.path(X + 8, y + 9, 'M0 3.5L4 8L11 0', stroke='ink on light', sw=2, name='Is tried')
        t = c.text(X + W - 7, y + 12.5, f, 13, 400, 'ink on light' if on else 'muted', 'right')
        c.text(X + 28, y + 12.5, n, 13, 600 if on else 400, fg, width=W - 42 - t)
        c.target(X + 26, y, W - 26, 25, n)
        y += 27
    if live.browser == 'Sounds':
        button(c, X, y + 3, W, 24, '+ Folder')
    else:
        button(c, X, y + 3, W, 24, 'Swap with the arrows', name='Swap')
    y = end
    c.box(0, y, w, foot, 'bar', name='What is chosen')
    for i, (s, wt) in enumerate(about):
        c.text(X + 2, y + 14 + i * 18, s, 14 if i == 0 else 13, wt, 'ink' if i == 0 else 'muted', width=W - 4)
    y += 64
    if live.browser == 'Sounds':
        c.text(X + 2, y + 12, 'Preview', 13, fill='muted')
        switch(c, X + 52, y + 12, live.preview, 'Preview')
        c.target(X, y, 82, 24, 'Preview')
        slider(c, X + 90, y + 12, W - 92, .6, handle=(7, 13))
        c.target(X + 88, y, W - 88, 24, 'Preview volume')
        c.text(X + 2, y + 38, 'In time', 13, fill='muted')
        switch(c, X + 52, y + 38, True, 'In time')
        c.target(X, y + 26, 82, 24, 'In time')
        c.text(X + W, y + 38, 'to Cue' if live.cue else 'to Main', 13, fill='muted', align='right')
    else:
        button(c, X, y, half, 24, 'Load')
        button(c, X + half + 4, y, half, 24, 'Tags...')
    # its edge can be dragged
    c.box(w - 3, top + H / 2 - 14, 2, 28, 'edge', name='Grip')


# ---------------------------------------------------------------- Cue and the crossfader
def cue_row(c, x, y, w, t, big):
    """Cue, and the side of the crossfader: A stands at the left, B at the right."""
    on, side = t.cue
    h = 28 if big else 24
    a = (w - 4) * .45
    button(c, x, y, a, h, 'Cue', on, 15 if big else 13, name=t.name + ' Cue', weight=600 if on else 400)
    bx, b = x + a + 4, w - a - 4
    c.box(bx, y, b, h, 'well', r=3, stroke='edge', name=t.name + ' side', edge=True)
    for k, s in enumerate('AB'):
        if side == s:
            c.box(bx + k * b / 2, y, b / 2, h, 'ink', r=3, name='Side ' + s, edge=True)
        c.text(bx + b * (.25 + .5 * k), y + h / 2, s, 15 if big else 13, 700 if side == s else 400, 'ink on light' if side == s else 'muted', 'centre')
    c.target(bx, y, b, h, t.name + ' side of the crossfader')


def cue_and_crossfader(c, x0, bottom, w, live, big):
    """Over the strips of the Returns and Main. Returns where what is above has to end."""
    h = 88 if big else 62
    y = bottom - h
    x, W = x0 + 10, w - 20
    c.box(x0, y, w, h, 'bar', r=4, name='Cue and crossfader')
    c.box(x0, y, w, 1, 'line', name='Line')
    cy = y + (19 if big else 17)
    s = 15 if big else 13
    lw = c.text(x, cy, 'Cue', s, fill='muted') + 8
    half = (W - 14) / 2
    slider(c, x + lw, cy, half - lw, .7, handle=(8, 14))
    c.target(x, cy - 12, half, 24, 'Cue volume')
    x2 = x + half + 14
    lw = c.text(x2, cy, 'Mix', s, fill='muted') + 8
    slider(c, x2 + lw, cy, half - lw, .15, handle=(8, 14))
    c.target(x2, cy - 12, half, 24, 'Cue Mix: only Cue to only Main')
    cy = y + (60 if big else 44)
    g = 24 if big else 18
    c.text(x + 2, cy, 'A', 22 if big else 16, 700)
    c.text(x + W - 2, cy, 'B', 22 if big else 16, 700, align='right')
    gx, gw = x + g, W - 2 * g
    gh = 10 if big else 6
    c.box(gx, cy - gh / 2, gw, gh, 'well', r=3, stroke='edge', name='Groove', edge=True)
    c.box(gx + gw / 2 - .5, cy - (16 if big else 10), 1, 32 if big else 20, 'muted', name='Middle')
    kw, kh = (30, 40) if big else (18, 24)
    kx = gx + (gw - kw) * live.fade
    c.box(kx, cy - kh / 2, kw, kh, 'ink', r=3, name='Crossfader', edge=True)
    c.box(kx + kw / 2 - 1, cy - kh / 2 + 4, 2, kh - 8, 'ink on light', name='Line')
    if live.controls is not None:
        c.box(gx - 4, cy - kh / 2 - 3, gw + 8, kh + 6, None, r=3, stroke='source Note', sw=2.5, name='Map crossfader')
    c.target(gx, cy - kh / 2, gw, kh, 'Crossfader')
    return y - 4


# ---------------------------------------------------------------- the list of mappings
MAPPED = [('Knob 1', 'Desk, ch 1, CC 21', 'Pad: Filter: Frequency', '200 Hz', '6.0 kHz', 'Wait', 'Project', ''),
          ('Fader 1', 'Desk, ch 1, CC 77', 'Pad: volume', '-inf', '0.0 dB', 'Wait', 'Project', 'waits, turn it down'),
          ('Fader 9', 'Desk, ch 1, CC 85', 'Crossfader', 'A', 'B', 'Jump', 'Project', ''),
          ('Turn 3', 'Desk, ch 1, CC 13', 'Pad: Delay: Feedback', '0 %', '80 %', 'Steps', 'Project', ''),
          ('Pads 1 to 32', 'Pads, ch 10, C1 to G3', 'Slots: Pad to Field, 8 Scenes', '', '', 'Press', 'Project', 'follow the selected Scene'),
          ('Pedal', 'Pedals, ch 1, CC 64', 'Keep what was played', '', '', 'Press', 'Computer', ''),
          ('Button 5', 'Old desk, ch 1, C2', 'Stop all sound', '', '', 'Press', 'Computer', 'its port is missing')]


def mappings(c, x, y, W, H, pr, t, room):
    """The tab that is there while controllers are mapped."""
    lw = 236
    with c.area('What now', x, y, lw, H, 'panel', r=4):
        c.text(x + 14, y + 20, 'Click what is to move,', 15, 600)
        c.text(x + 14, y + 40, 'then move the control.', 15, 600)
        c.text(x + 14, y + 68, 'Last moved', 13, fill='muted')
        c.text(x + 84, y + 68, 'Desk, CC 21: 94', 13, 600)
        c.text(x + 14, y + 90, 'It already moves Frequency.', 13)
        c.text(x + 14, y + 107, 'Another click adds to it.', 13)
        button(c, x + 14, y + H - 66, lw - 28, 24, 'Map a block of pads...')
        button(c, x + 14, y + H - 36, lw - 28, 24, 'Done', on=True)
    X, w = x + lw + 6, W - lw - 6
    with c.area('Mappings', X, y, w, H, 'panel', r=4, clip=True):
        cols = [(12, 'Control'), (104, 'Message'), (270, 'Moves'), (478, 'From'), (546, 'to'), (614, 'Pick-up'), (702, 'Kept in'), (800, 'Now')]
        for dx, s in cols:
            c.text(X + dx, y + 15, s, 13, fill='muted')
        c.box(X, y + 29, w, 1, 'line', name='Line')
        rh = 29
        for i, (n, m, what, a, b, mode, kept, now) in enumerate(MAPPED[:int((H - 32) // rh)]):
            yy = y + 32 + i * rh
            cy = yy + 14
            missing = 'missing' in now
            if i == 0:
                c.box(X + 4, yy + 1, w - 8, rh - 2, 'ground', r=3, name='Chosen')
                c.box(X + 4, yy + 1, 3, rh - 2, 'ink', name='Chosen')
            c.text(X + 12, cy, n, 13, 600, 'muted' if missing else 'ink')
            c.text(X + 104, cy, m, 13, fill='muted' if not i == 0 else 'ink', width=160)
            c.text(X + 270, cy, what, 13, width=200)
            if a:
                field(c, X + 478, yy + 2, 62, 24, a, name=f'{n} from')
                field(c, X + 546, yy + 2, 62, 24, b, name=f'{n} to')
            field(c, X + 614, yy + 2, 80, 24, mode, menu=True, name=f'{n} pick-up')
            field(c, X + 702, yy + 2, 90, 24, kept, menu=True, name=f'{n} kept in')
            if missing:
                warn_sign(c, X + 800, cy, 10)
            c.text(X + (816 if missing else 800), cy, now, 13, fill='warning' if missing else 'ink', width=w - 850)
            c.path(X + w - 25, cy - 4, 'M0 0L8 8M8 0L0 8', stroke='ink', sw=1.6, name='Remove')
            c.target(X + w - 34, yy + 2, 26, 24, 'Remove ' + n)


def frames(names):
    """In the transport and the Scenes there is only a frame: thick where something is mapped."""
    def after(c, p, pr):
        for x0, y0, x1, y1, n in list(c.targets):
            if n in names:
                c.box(x0 + 2, y0 + 2, x1 - x0 - 4, y1 - y0 - 4, None, r=3, stroke='ground' if n == 'Play' else 'source Note', sw=2.5 if names[n] else 1.2, name='Map ' + n)
    return after


# ---------------------------------------------------------------- the notes of a clip
SHAPES = {7: [(0, 0), (.2, 0), (.45, -1.6), (.6, -.2), (1, 0)], 8: [(0, 0), (.3, -.2), (.7, -1.2), (1, -2)], 13: [(0, 0), (.5, 1), (1, .3)]}
OFF, CHANCE, REPEATS = {4}, {6: '60'}, {12: '3'}


def rounded(P):
    """A line through the points without corners."""
    d = f'M{P[0][0]:.1f} {P[0][1]:.1f}'
    for (a, b), (e, f) in zip(P, P[1:]):
        m = (a + e) / 2
        d += f'C{m:.1f} {b:.1f} {m:.1f} {f:.1f} {e:.1f} {f:.1f}'
    return d


def note_tools(c, x, y, W, H, what='Tools', lane='Velocity', groove=True, expression=False):
    """The settings at the left change with what is worked on."""
    w = 356
    with c.area('Note settings', x, y, w, H, 'panel', r=4):
        tabs(c, x + 8, y + 6, ['Clip', 'Scale', 'Groove', 'Tools', 'Make'], what, 26)
        c.box(x, y + 32, w, 1, 'line', name='Line')
        X, Y, cw = x + 14, y + 38, (w - 40) / 2
        X2 = X + cw + 12
        if what == 'Tools':
            c.text(X, Y + 12, 'Quantize', 14, 600)
            for i, q in enumerate([('To', '1/16', 'menu'), ('Moves', 'Starts', 'menu'), ('Strength', '80 %', .8), ('Swing', '56 %', .24), ('Leave near ones', '', 'off')]):
                param(c, X, Y + 24 + i * 34, cw, q)
            button(c, X, Y + 200, cw, 26, 'Quantize', on=True, name='Quantize now')
            c.text(X2, Y + 12, 'Humanize', 14, 600)
            param(c, X2, Y + 24, cw, ('Starts', '8 ms', .27))
            param(c, X2, Y + 58, cw, ('Velocities', '12', .4))
            button(c, X2, Y + 98, cw, 26, 'Humanize now')
            c.text(X2, Y + 146, 'Change', 14, 600)
            for i, s in enumerate(('Split', 'Join', 'Legato', 'Reverse', 'Turn over', 'Lengths...')):
                button(c, X2 + (i % 2) * (cw / 2 + 2), Y + 160 + i // 2 * 28, cw / 2 - 2, 24, s)
        elif what == 'Groove':
            c.text(X, Y + 12, 'Groove', 14, 600)
            field(c, X, Y + 28, cw, 24, 'Swing 1/16', menu=True, name='Groove')
            for i, q in enumerate([('Timing', '100 %', .67), ('Velocity', '40 %', .47), ('Quantize first', '50 %', .5), ('Random', '5 %', .05)]):
                param(c, X, Y + 58 + i * 34, cw, q)
            button(c, X, Y + 204, cw, 26, 'Write groove')
            c.text(X2, Y + 12, 'The whole Project', 14, 600)
            param(c, X2, Y + 24, cw, ('Groove amount', '100 %', .77))
            c.text(X2, Y + 90, 'Take one', 14, 600)
            button(c, X2, Y + 104, cw, 26, 'From this clip...')
            c.text(X2, Y + 146, 'Outlines show where', 13, fill='muted')
            c.text(X2, Y + 163, 'the notes are heard.', 13, fill='muted')
    X = x + w + 6
    W -= w + 6
    with c.area('Notes', X, y, W, H, 'panel', r=4, clip=True):
        cx = X + 12
        c.text(cx, y + 16, 'Step', 13, fill='muted')
        field(c, cx + 32, y + 4, 98, 24, 'Follows zoom', menu=True, name='Grid step')
        c.text(cx + 140, y + 16, 'Scale', 13, fill='muted')
        field(c, cx + 174, y + 4, 108, 24, 'C# minor', menu=True, name='Scale')
        c.text(cx + 292, y + 16, 'Fold', 13, fill='muted')
        segments(c, cx + 322, y + 4, ['Off', 'Used', 'Scale'], 'Off', 24, 13, [34, 42, 46], 'Fold')
        c.text(cx + 458, y + 16, '2 notes chosen: A#4 and C#5', 13, width=W - 480)
        kx, kw = X + 8, 44
        ox, ow = kx + kw, W - 16 - kw
        clips.ruler(c, ox, y + 30, ow, 2, (0, 1))
        gy, vh = y + 74, 62
        gh = H - 74 - vh - 40
        lo, hi = 58, 75
        rh = gh / (hi - lo)
        top = lambda n: gy + (hi - 1 - n) * rh
        scale = {1, 3, 4, 6, 8, 9, 11}
        for n in range(lo, hi):
            black = n % 12 in clips.BLACK
            c.box(ox, top(n), ow, rh - .8, 'bar' if n % 12 in scale else 'well', name='Row, in the scale' if n % 12 in scale else 'Row')
            c.box(kx, top(n), kw - 2, rh - .8, 'well' if black else 'ink', name='Key')
            if n % 12 in scale:
                c.box(ox, top(n), 3, rh - .8, 'edge', name='In the scale')
        for n in (60, 72):
            c.text(kx + kw - 6, top(n) + rh / 2 - .4, f'C{n // 12 - 1}', 12, 600, 'ink on light', 'right')
        for i in range(1, 8):
            c.box(ox + ow * i / 8, gy, 1, gh, 'edge' if i == 4 else 'line', name='Beat line')
        vy = gy + gh + 34
        names = ['Velocity', 'Chance', 'Bend', 'Pressure', 'Slide']
        c.text(kx, vy - 16, 'Lane', 12, fill='muted')
        segments(c, ox, vy - 28, names, lane, 24, 13, [62, 58, 48, 66, 46], 'Lane under the notes')
        c.box(ox, vy, ow, vh, 'well', name=lane + ' lane')
        c.target(ox, vy, ow, vh, lane + ' lane')
        for i, (a, l, n, v) in enumerate(clips.NOTES):
            if n < lo:
                continue
            nx, nw, ny = ox + ow * a / 32, ow * l / 32 - 2, top(n)
            on, off = i in clips.CHOSEN, i in OFF
            if groove and not off:
                late = 10 if a % 4 else 0
                if not late:
                    late = 3 * (i % 2)
                c.box(nx + late, ny - 1.5, nw, rh + 2, None, r=2, stroke='ink', sw=1, name='Heard here')
            c.box(nx, ny, nw, rh - .8, 'ground' if off else 'track Blue', r=2, stroke='edge' if off else None, dash=[3, 2] if off else None, name='Note')
            if on:
                c.box(nx - 1, ny - 1.5, nw + 2, rh + 2, None, r=3, stroke='white', sw=2, name='Chosen')
            if off:
                c.path(nx + 5, ny + 2, f'M0 {rh - 5:.1f}L{rh - 5:.1f} 0', stroke='muted', sw=1.6, name='Switched off')
            if i in CHANCE:  # a die
                c.box(nx + 4, ny + 1.5, rh - 4, rh - 4, 'ink on light', r=1, name='Has a chance')
                c.dot(nx + 4 + (rh - 4) / 2 - 1.5, ny + rh / 2 - 2, 3, 'track Blue', name='Die')
            if i in REPEATS:
                for k in (1, 2):
                    c.box(nx + nw * k / 3, ny, 2, rh - .8, 'ink on light', name='Repeats')
            if expression and i in SHAPES:
                P = SHAPES[i]
                d = rounded([(nw * p, rh / 2 - s * rh) for p, s in P])
                c.path(nx, ny, d, stroke='live', sw=2, name='Bend')
            stack = sum(1 for q in clips.NOTES[:i] if q[0] == a)
            if lane == 'Velocity':
                c.box(nx + stack * 5, vy + vh * (1 - v / 127), 3, vh * v / 127, 'ink' if on else 'edge' if off else 'track Blue', name='Velocity')
            elif lane == 'Pressure' and stack == 0:
                pts = [(0, .1), (.25, .3 + v / 300), (.6, .25 + v / 200), (1, .15)]
                d = rounded([(nw * p, vh * (1 - q)) for p, q in pts])
                c.path(nx, vy, d, stroke='ink' if i in (6, 7, 8) else 'track Blue', sw=2.5 if on else 1.6, name='Pressure')
        c.box(ox + ow * .3, gy, 2, gh, 'live', name='Playhead')


def notes(**k):
    return lambda c, x, y, W, H, pr, t, room: note_tools(c, x, y, W, H, **k)


# ---------------------------------------------------------------- MIDI effects
def keys(c, x, y, w, h, comes, leaves):
    """Two octaves: a ring is what comes in, a disc what goes out."""
    white = [0, 2, 4, 5, 7, 9, 11]
    n = 14
    kw = w / n
    c.box(x, y, w, h, 'ink', r=2, name='White keys')
    c.path(x, y, ''.join(f'M{i * kw:.2f} 0V{h}' for i in range(1, n)), stroke='line', sw=.8, name='Between the keys')
    place = {}
    for o in range(2):
        for i, s in enumerate(white):
            place[o * 12 + s] = (x + (o * 7 + i + .5) * kw, y + h - 9, 'ink on light')
        for s, i in ((1, 1), (3, 2), (6, 4), (8, 5), (10, 6)):
            bx = x + (o * 7 + i) * kw
            c.box(bx - kw * .32, y, kw * .64, h * .6, 'ink on light', name='Black key')
            place[o * 12 + s] = (bx, y + h * .6 - 8, 'ink')
    for k in leaves:
        px, py, fg = place[k]
        c.dot(px - 5, py - 5, 10, fg, name='Goes out')
    for k in comes:
        px, py, fg = place[k]
        c.dot(px - 6, py - 6 - (13 if k in leaves else 0), 12, None, fg, 2, 'Comes in')


STEPS = [(1, .8, 0, 0), (1, .5, 0, 0), (0, 0, 0, 0), (1, 1, 1, 0), (1, .6, 0, 1), (1, .6, 0, 0), (0, 0, 0, 0), (1, .9, -1, 0)] * 2


def pattern(c, x, y, w, h, now=3):
    """The arpeggiator's steps: on, how loud, the octave, and a tie."""
    c.box(x, y, w, h, 'well', r=2, name='Pattern')
    sw = w / len(STEPS)
    for i, (on, v, octave, tie) in enumerate(STEPS):
        xx = x + i * sw
        if i % 4 == 0 and i:
            c.box(xx, y, 1, h, 'line', name='Beat')
        if on:
            bh = (h - 26) * v
            c.box(xx + 3, y + h - 16 - bh, sw - (0 if tie else 6), bh, 'live' if i == now else 'ink', name='Step')
            if octave:
                c.text(xx + sw / 2, y + h - 7, '+1' if octave > 0 else '−1', 12, 600, align='centre')
        else:
            c.box(xx + 3, y + h - 18, sw - 6, 2, 'muted', name='Step off')
    c.target(x, y, w, h, 'Pattern')


ARP = [('Order', 'Up, down', 'menu'), ('Octaves', '2', 'menu'), ('Rate', '1/16', 'menu'), ('Gate', '80 %', .4), ('Swing', '54 %', .16), ('Repeats', '1', 'menu'), ('Pattern', '', 'on'), ('Hold', '', 'on'), ('Restart', 'Each bar', 'menu')]
CHORD = [('In scale', '', 'on'), ('Note 1', '+2 steps', .56), ('Note 2', '+4 steps', .62), ('Note 3', '+9 steps', .7), ('Strum', '18 ms', .05), ('Velocity', '80 %', .4)]
SCALE = [('Scale', 'C# minor', 'menu'), ('Beside it', 'Nearest', 'menu'), ('Transpose', '0 st', .5), ('It comes', 'After', 'menu')]
RANDOM = [('Pitch', '3 steps', .13), ('Chance', '25 %', .25), ('Goes', 'Both ways', 'menu'), ('Velocity', '12', .1), ('Drops', '5 %', .05)]
LENGTH = [('Length', '1/8', 'menu'), ('Sets', 'A length', 'menu'), ('At the release', '', 'off')]
VELOCITY = [('Lowest', '40', .31), ('Highest', '120', .94), ('Curve', '0 %', .5)]


def midi_effects(c, x, y, W, H, pr, t, room):
    devices.chain_strip(c, room, ['Chord', 'Scale', 'Arp', 'Random', 'Length', 'Velocity', 'Synth', 'Reverb'], (0, 6))
    x0 = x
    x = devices.notes_card(c, x, y, H)

    def card(name, w, ps, pic=None, ph=0, on=True):
        nonlocal x
        with c.area(name, x, y, w, H, 'panel', r=4):
            devices.head(c, x, y, w, name, on=on, states=w > 300, presets=w > 300)
            top = 40
            if pic:
                pic(x + 12, y + 40, w - 24, ph)
                top = 46 + ph
            devices.grid_of(c, x, y + top, w, max(1, int((H - top - 2) // 34)), ps)
        x += w + 6
    card('Chord', 300, CHORD, lambda a, b, w, h: keys(c, a, b, w, h, (1, 8), (1, 4, 8, 11, 15, 16, 23)), 64)
    card('Scale', 170, SCALE, lambda a, b, w, h: keys(c, a, b, w, h, (6, 14), (6, 13)), 64)
    card('Arpeggiator', 420, ARP, lambda a, b, w, h: pattern(c, a, b, w, h), 92)
    card('Random', 168, RANDOM, lambda a, b, w, h: keys(c, a, b, w, h, (9,), (4, 6, 9, 13)), 64)
    for n, on in (('Note length', True), ('Velocity', False)):
        x = folded(c, x, y, H, n, on)
    rest = x0 + W - x
    if rest > 60:
        x = devices.folded(c, x, y, H, 'Synth', level=.6)
    if x0 + W - x > 38:
        devices.folded(c, x, y, H, 'Reverb')


def folded(c, x, y, H, name, on):
    """A folded MIDI effect has no level: a light says that a note goes through."""
    w = 40
    from parts import fold_button
    with c.area(name + ', folded', x, y, w, H, 'panel', r=4):
        fold_button(c, x + 6, y + 3, False)
        devices.power(c, x + 7, y + 32, on, name)
        c.text(x + 14, y + H - 10, name, 14, 600, 'ink' if on else 'muted', up=True)
        if on:
            c.dot(x + 15, y + 64, 10, 'meter', name='A note')
        else:
            c.text(x + w / 2, y + 69, 'Off', 13, 600, 'muted', 'centre')
    return x + w + 6


# ---------------------------------------------------------------- the seven effects
def p_limiter(c, x, y, w, h):
    devices.well(c, x, y, w, h)
    c.box(x, y + h * .22, w, 2, 'live', name='Ceiling')
    level = lambda t: .3 + .65 * abs(math.sin(t * 17)) * math.exp(-((t * 5) % 1))
    devices.curve(c, x, y, w, h, lambda t: min(.78, level(t) + .1), name='Level')
    n = 26
    for i in range(n):
        over = max(0, level((i + .5) / n) - .52)
        if over > .02:
            c.box(x + w * i / n, y, w / n - 1, h * over * .5, 'live', name='Taken off')


def p_gate(c, x, y, w, h):
    devices.well(c, x, y, w, h)
    f = lambda t: .08 + .8 * max(math.exp(-((t * 3) % 1) * 5), .1)
    devices.curve(c, x, y, w, h, f, name='Level')
    c.box(x, y + h * .55, w, 1.5, 'live', name='Opens')
    c.box(x, y + h * .65, w, 1.5, 'muted', name='Closes')
    for k in range(3):
        c.box(x + w * k / 3, y + h - 6, w * .13, 6, 'live', name='Open')


def shape(f):
    def pic(c, x, y, w, h):
        a = min(h, w * .5)
        devices.well(c, x, y, a, h)
        c.path(x, y, f'M0 {h}L{a} 0', stroke='edge', sw=1, name='Unchanged')
        devices.curve(c, x, y, a, h, lambda t: .5 + .46 * f(t * 2 - 1), name='Curve')
        c.dot(x + a * .72 - 4, y + h * (1 - .5 - .46 * f(.44)) - 4, 8, 'live', name='Level now')
        bx = x + a + 8
        devices.well(c, bx, y, w - a - 8, h)
        devices.curve(c, bx, y, w - a - 8, h, lambda t: .5 + .42 * f(math.sin(t * 12.6)), 'live', name='A sine through it')
    return pic


def p_voices(c, x, y, w, h):
    devices.well(c, x, y, w, h)
    for k in range(3):
        devices.curve(c, x, y, w, h, lambda t, k=k: .3 + .2 * k + .1 * math.sin(t * 6.3 + k * 2.1), 'ink' if k == 1 else 'muted', 1.8, f'Voice {k + 1}')
    c.box(x + w * .4, y, 1.5, h, 'live', name='Now')


def p_notches(n, spread):
    def pic(c, x, y, w, h):
        devices.well(c, x, y, w, h)
        at = [.18 + spread(k) for k in range(n)]
        devices.curve(c, x, y, w, h, lambda t: .86 - .78 * max(math.exp(-((t - a) / .018) ** 2) for a in at), name='Notches')
    return pic


SOFT = lambda t: math.tanh(t * 2.4) / math.tanh(2.4)
HARD = lambda t: max(-.8, min(.8, t * 3.2)) / .8 * (1 - .06 * abs(t))
devices.PICTURES.update({'Limiter': p_limiter, 'Gate': p_gate, 'Saturator': shape(SOFT), 'Distortion': shape(HARD), 'Chorus': p_voices,
                         'Phaser': p_notches(4, lambda k: .19 * k), 'Flanger': p_notches(9, lambda k: .27 * math.log2(1 + k) * .95)})
LIMITER = [('Gain', '+4.0 dB', .17), ('Ceiling', '-0.3 dB', .98), ('Auto Release', '', 'on'), ('Release', '80 ms', .5), ('Look ahead', '3 ms', 'menu'), ('Between samples', '', 'on'), ('Link', '100 %', 1)]
GATE = [('Threshold', '-40 dB', .5), ('Hysteresis', '4.0 dB', .17), ('Range', '-inf dB', 0.), ('Attack', '0.2 ms', .2), ('Hold', '20 ms', .3), ('Release', '120 ms', .5), ('Look ahead', 'Off', 'menu'), ('Turn over', '', 'off')]
SATURATOR = [('Drive', '9.0 dB', .44, devices.L1), ('Curve', 'Soft', 'menu'), ('Bias', '0 %', .5), ('Colour', '+15 %', .57), ('Same loudness', '', 'on'), ('Output', '0.0 dB', .7), ('Quality', '4 times', 'menu'), ('Mix', '100 %', 1)]
DISTORTION = [('Drive', '32 dB', .53), ('Stage 1', 'Tube', 'menu'), ('Gain 1', '0.0 dB', .5), ('Stage 2', 'Hard', 'menu'), ('Gain 2', '+3.0 dB', .6), ('Tightness', '40 %', .4), ('Low Cut', '80 Hz', .2), ('Low', '0.0 dB', .5), ('Mid', '-3.0 dB', .4),
              ('High', '+2.0 dB', .58), ('Crush', '', 'off'), ('Bits', '16', 1), ('Rate', '48 kHz', 1), ('Speaker', 'Large', 'menu'), ('Quality', '4 times', 'menu'), ('Mix', '100 %', 1)]
LFO = [('Wave', 'Sine', 'menu'), ('Sync', '', 'on'), ('Cycle', '1 bar', 'menu'), ('Stereo phase', '90°', .5)]
CHORUS = [('Voices', '3', 'menu'), ('Delay', '14 ms', .26), ('Depth', '3.0 ms', .3), ('Feedback', '0 %', .5), ('Width', '100 %', .5), ('Low dry', '150 Hz', .3)] + LFO + [('Mix', '50 %', .5)]
PHASER = [('Stages', '8', 'menu'), ('Frequency', '640 Hz', .48), ('Depth', '2.0 oct', .5), ('Feedback', '+40 %', .71), ('Follows input', '0 %', .5)] + LFO + [('Mix', '50 %', .5)]
FLANGER = [('Delay', '1.2 ms', .3), ('Depth', '0.8 ms', .3), ('Feedback', '+60 %', .81), ('Through zero', '', 'off')] + LFO + [('Mix', '50 %', .5)]


def seven(c, x, y, W, H, pr, t, room):
    devices.chain_strip(c, room, ['Gate', 'Saturator', 'Distortion', 'Chorus', 'Phaser', 'Flanger', 'Limiter'], (0, 6))
    h = (H - 6) / 2
    rows = [[('Gate', GATE, 178), ('Saturator', SATURATOR, 0), ('Distortion', DISTORTION, 0), ('Limiter', LIMITER, 0)], [('Chorus', CHORUS, 0), ('Phaser', PHASER, 0), ('Flanger', FLANGER, 0)]]
    for r, row in enumerate(rows):
        yy = y + r * (h + 6)
        ws = [devices.card_width(ps, h, n, 280) + tail for n, ps, tail in row]
        extra = (W - sum(ws) - 6 * (len(ws) - 1)) / len(ws)
        X = x
        for (n, ps, tail), w in zip(row, ws):
            w += extra
            if tail:
                with c.area(n + ' and sidechain', X, yy, w, h, 'panel', r=4):
                    devices.card(c, X, yy, w, h, n, [], None)
                    devices.PICTURES[n](c, X + 12, yy + 40, w - tail - 24, 128)
                    devices.grid_of(c, X, yy + 174, w - tail, int((h - 176) // 34), ps)
                    devices.section(c, X + w - tail, yy + 34, tail - 4, h - 38, 'Sidechain', devices.SIDECHAIN + devices.SIDE_CUTS[1:], n)
            else:
                devices.card(c, X, yy, w, h, n, ps, n)
            X += w + 6


# ---------------------------------------------------------------- frozen tracks, and places
def frozen_chain(c, x, y, W, H, pr, t, room):
    """The Devices rest: they are shown, dimmed, and cannot be changed."""
    devices.chain_strip(c, room, ['Synth', 'Filter', 'Delay', 'Reverb'], (0, 3), ('Synth', 'Filter', 'Delay', 'Reverb'))
    w = 300
    with c.area('Frozen', x, y, w, H, 'ink', r=4):
        c.path(x + 16, y + 16, 'M10 0V20M1.4 5L18.6 15M18.6 5L1.4 15', stroke='ink on light', sw=2.4, name='Frozen')
        c.text(x + 46, y + 26, 'Frozen', 20, 700, 'ink on light')
        for i, s in enumerate(('Its sound plays in place of its Devices.', 'Clips can still be launched and moved.', 'Volume, pan and Sends work as before.')):
            c.text(x + 16, y + 58 + i * 19, s, 13, fill='ink on light')
        c.box(x + 12, y + 118, w - 24, 44, 'ground', r=3, name='What differs')
        warn_sign(c, x + 20, y + 132, 12)
        c.text(x + 38, y + 131, 'Made at 124 BPM, now 126:', 13, 600, 'warning')
        c.text(x + 38, y + 149, 'stretched until it is frozen again', 13)
        button(c, x + 12, y + H - 40, 132, 28, 'Unfreeze', size=14)
        button(c, x + 152, y + H - 40, w - 164, 28, 'Freeze again', size=14)
    X = x + w + 6
    for name, ps in (('Synth', devices.PLUGIN), ('Filter', devices.FILTER[:10]), ('Delay', devices.DELAY[:10])):
        cw = devices.width_for(ps, int((H - 40) // 34))
        with c.area(name + ', rests', X, y, cw, H, 'bar', r=4):
            c.box(X, y, cw, H, None, r=4, stroke='line', name='Rests')
            c.path(X + 12, y + 10, FLAKE, stroke='muted', sw=1.6, name='Frozen')
            c.text(X + 32, y + 16, name, 15, 600, 'muted')
            c.box(X, y + 31, cw, 1, 'line', name='Line')
            per = int((H - 40) // 34)
            cols = math.ceil(len(ps) / per)
            col = (cw - 12 * (cols + 1)) / cols
            for i, q in enumerate(ps):
                xx, yy = X + 12 + (i // per) * (col + 12), y + 38 + (i % per) * 34
                c.text(xx, yy + 10, q[0], 13, fill='muted', width=col - 58)
                c.text(xx + col, yy + 10, q[1] or {'on': 'On', 'off': 'Off'}.get(q[2], ''), 13, fill='muted', align='right')
                if type(q[2]) is float:
                    c.box(xx, yy + 23, col, 4, 'line', name='Rests')
        X += cw + 6
    if x + W - X > 38:
        devices.folded(c, X, y, H, 'Reverb', state='Frozen')


def places_list(c, x, y, w, end, places):
    """In the Grid, beside the next change: a click goes there."""
    if end - y < 24:
        return
    lw = c.text(x, y + 11, 'Go to', 13, fill='muted') + 8
    xx, yy, left = x + lw, y, x + lw
    for k, (_, name, state) in enumerate(places):
        need = text_width(name, 13, 600) + (40 if state == 'waits' else 36 if state else 23)
        if xx + need > x + w:
            xx, yy = left, yy + 27
            if yy + 24 > end:
                return
        flag(c, xx, yy, name, state, here=name == 'Verse')
        xx += need + 6


PLACES = [(21, 'Intro', ''), (29, 'Verse', ''), (37, 'Drop', 'waits'), (45, 'Break', ''), (49, 'End', 'stop')]


def flag(c, x, y, name, state='', here=False, w=None):
    """A place on the ruler: a flag with its name."""
    tw = text_width(name, 13, 600) + (40 if state == 'waits' else 36 if state else 23)
    w = w or tw
    waits = state == 'waits'
    c.box(x, y, w, 21, 'ink' if here else 'ground' if waits else 'field', r=[0, 3, 3, 0], stroke='ink' if waits else None if here else 'edge', sw=1.5 if waits else 1, dash=[4, 3] if waits else None, name=name + ' place', edge=True)
    fg = 'ink on light' if here else 'ink'
    c.path(x + 5, y + 5, FLAG, stroke=fg, sw=1.7, name='Flag')
    c.text(x + 18, y + 10.5, name, 13, 600, fg)
    if state == 'stop':
        c.box(x + w - 15, y + 6, 9, 9, fg, name='Stop here')
    if waits:
        c.path(x + w - 16, y + 7, 'M0 0H9L4.5 4L9 8H0L4.5 4Z', stroke='ink', sw=1.3, name='Waits')
    c.target(x, y, w, 24, name)
    return w


def places_row(song):
    """On the Timeline: a row for the places above the loop range, and frozen heads."""
    def after(c, p, pr):
        import timeline
        S = timeline.Sizes(p, song)
        y = S.y0 + S.loop_h
        for at, name, state in PLACES:
            X = S.X(at)
            if S.tx - 1 <= X < S.x1 - 60:
                flag(c, X, y, name, state, here=name == 'Verse')
    return after


# ---------------------------------------------------------------- settings
def settings():
    from recording import window
    c = Canvas('playing-12-settings', 1560, 860, 'well')
    c.text(24, 28, 'Settings and windows, what is new', 22, 700)
    # MIDI ports
    x, y, w = 24, 56, 860
    a = window(c, x, y, w, 330, 'Settings: MIDI')
    c.text(x + 18, y + 58, 'Inputs', 17, 600)
    cols = [(18, 'Port'), (210, 'Track'), (270, 'Sync'), (330, 'Remote'), (400, 'MPE'), (460, 'Zone'), (590, 'Bend of a note'), (700, 'of the zone')]
    for dx, s in cols:
        c.text(x + dx, y + 84, s, 13, fill='muted')
    rows = [('Desk', 0, 0, 1, 0), ('Pads', 0, 0, 1, 0), ('Keys with expression', 1, 0, 0, 1), ('Old desk', 0, 0, 1, 0)]
    for i, (n, *on, mpe) in enumerate(rows):
        yy = y + 98 + i * 32
        c.box(x + 12, yy, w - 24, 29, 'panel', r=3, name=n)
        missing = n == 'Old desk'
        if missing:
            warn_sign(c, x + 18, yy + 14, 11)
        c.text(x + (35 if missing else 18), yy + 14.5, n + (', not there' if missing else ''), 13, 600, 'warning' if missing else 'ink')
        for (dx, s), v in zip(cols[1:5], on + [mpe]):
            switch(c, x + dx, yy + 14.5, bool(v), f'{n} {s}')
            c.target(x + dx - 3, yy + 2, 34, 25, f'{n} {s}')
        if mpe:
            field(c, x + 460, yy + 2.5, 122, 24, 'Lower, 15 notes', menu=True, name=n + ' zone')
            field(c, x + 590, yy + 2.5, 80, 24, '±48 st', name=n + ' bend of a note')
            field(c, x + 700, yy + 2.5, 80, 24, '±2 st', name=n + ' bend of the zone')
    c.text(x + 18, y + 250, 'Answers to a controller', 17, 600)
    c.text(x + 206, y + 251, 'what a pad gets for each state of its Slot', 13, fill='muted')
    X = x + 18
    field(c, X, y + 268, 90, 24, 'Pads', menu=True, name='Answers of')
    X += 104
    for s, v in (('Empty', '0'), ('Filled', '5'), ('Waiting', '14'), ('Playing', '21'), ('Recording', '72')):
        tw = c.text(X, y + 280, s, 13, fill='muted')
        field(c, X + tw + 6, y + 268, 42, 24, v, name=s + ' answer')
        X += tw + 64
    a.__exit__()
    # the cue output
    y2 = 402
    a = window(c, x, y2, w, 150, 'Settings: Audio')
    c.text(x + 18, y2 + 58, 'Cue output', 17, 600)
    field(c, x + 120, y2 + 46, 150, 24, 'Out 7 and 8', menu=True, name='Cue output')
    c.text(x + 284, y2 + 58, 'Two outputs that nothing else uses. They are then not free for CV.', 13, fill='muted')
    c.text(x + 18, y2 + 92, 'Metronome', 13)
    segments(c, x + 120, y2 + 80, ['Main', 'Cue', 'Both'], 'Cue', 24, 13, [46, 46, 46], 'Metronome goes to')
    c.text(x + 18, y2 + 124, 'Crossfader', 13)
    field(c, x + 120, y2 + 112, 150, 24, 'Even power', menu=True, name='Curve of the crossfader')
    a.__exit__()
    # the tuning
    y3 = 568
    a = window(c, x, y3, w, 260, 'Tuning')
    for k, (head, name, info) in enumerate((('The Project', 'Equal, A = 440 Hz', '12 notes to the octave'), ('Pad', 'slendro.scl', '5 notes, C is 261.626 Hz'), ('Keys', "The Project's", ''))):
        yy = y3 + 50 + k * 38
        c.text(x + 18, yy + 12, head, 14, 600)
        field(c, x + 120, yy, 190, 24, name, menu=True, name=head + ' tuning')
        button(c, x + 318, yy, 78, 24, 'Load...', name=head + ' load a tuning')
        c.text(x + 412, yy + 12, info, 13, fill='muted')
    c.text(x + 570, y3 + 62, 'Reference', 13, fill='muted')
    field(c, x + 632, y3 + 50, 80, 24, '440.0 Hz', name='Reference')
    warn_sign(c, x + 18, y3 + 178, 13)
    c.text(x + 38, y3 + 178, 'The Instrument on Keys takes no tunings.', 13, 600, 'warning')
    c.text(x + 38, y3 + 200, 'It can be tuned by pitch bend, for up to 15 notes at once:', 13)
    switch(c, x + 372, y3 + 200, False, 'By pitch bend')
    c.target(x + 368, y3 + 188, 34, 24, 'By pitch bend')
    c.text(x + 408, y3 + 200, 'By pitch bend', 13)
    field(c, x + 500, y3 + 188, 80, 24, '±2 st', name='Bend range')
    c.text(x + 18, y3 + 234, 'wrong.scl was not loaded: line 7 is no number.', 13, fill='muted')
    a.__exit__()
    # tempo sync
    x, w = 904, 632
    a = window(c, x, 56, w, 238, 'Tempo sync')
    param_rows = [('On', 'with 2 others: tablet, Rack laptop'), ('Start and stop together', 'Play and Stop work for all'), ]
    for i, (s, note) in enumerate(param_rows):
        cy = 114 + i * 34
        switch(c, x + 18, cy, i == 0, s)
        c.target(x + 14, cy - 12, 200, 24, s)
        c.text(x + 54, cy, s, 14, 600)
        c.text(x + 220, cy, note, 13, fill='muted')
    c.text(x + 18, 184, 'Starts on every', 13)
    field(c, x + 120, 172, 110, 24, 'Bar, 4 beats', menu=True, name='Quantum')
    c.text(x + 244, 184, 'that all of them share', 13, fill='muted')
    c.box(x + 12, 210, w - 24, 66, 'panel', r=3, name='Who has the tempo')
    c.text(x + 24, 228, 'tablet changed the tempo to 126.00', 14, 600)
    c.text(x + 24, 254, "The Timeline's tempo changes rest until", 13)
    button(c, x + 262, 242, 70, 24, 'Release', on=True, name='Release the tempo')
    a.__exit__()
    # freezing and bouncing
    a = window(c, x, 310, w, 242, 'Bounce')
    for i, (l, v) in enumerate((('What', '3 clips, each by itself'), ('Taken', 'After effects'), ('Goes', 'To a new track'))):
        c.text(x + 18, 372 + i * 32, l, 13, fill='muted')
        field(c, x + 76, 360 + i * 32, 190, 24, v, menu=True, name=l)
    c.text(x + 18, 468, 'Tail', 13, fill='muted')
    switch(c, x + 76, 468, True, 'Tail')
    c.target(x + 72, 456, 34, 24, 'Tail')
    c.text(x + 112, 468, 'let it ring out', 13)
    button(c, x + 18, 508, 78, 30, 'Cancel', size=14)
    button(c, x + 172, 508, 94, 30, 'Bounce', on=True, size=14, name='Bounce now')
    X = x + 292
    c.text(X, 372, 'Freezing', 14, 600)
    c.text(X + 64, 372, 'the tracks play on meanwhile', 13, fill='muted')
    for i, (n, v, s) in enumerate((('Pad', 1, 'Frozen'), ('Keys', .4, '40 %'), ('Synth outside', 0., 'in real time, 3:20'), ('Vox', 0., 'waits'))):
        cy = 402 + i * 26
        c.text(X, cy, n, 13, 600 if v else 400)
        c.box(X + 92, cy - 4, 110, 8, 'well', stroke='edge', name='Progress', edge=True)
        if v:
            c.box(X + 92, cy - 4, 110 * v, 8, 'ink', name='Done')
        c.text(X + 212, cy, s, 13, fill='muted')
    button(c, X, 508, 78, 30, 'Cancel', size=14, name='Cancel freezing')
    a.__exit__()
    # a lane for a recorded voltage, and a module for each voice
    a = window(c, x, 568, w, 260, 'Recording a voltage')
    c.text(x + 18, 630, 'R1 Random: Out', 15, 600)
    c.text(x + 18, 656, 'Record it as', 13, fill='muted')
    segments(c, x + 96, 644, ['Lane', 'Clip Modulation', 'Audio'], 'Lane', 24, 13, [54, 116, 58], 'Record it as')
    c.text(x + 18, 690, 'into', 13, fill='muted')
    field(c, x + 96, 678, 228, 24, 'Pad: Filter: Frequency', menu=True, name='Into')
    c.text(x + 18, 724, 'Faster than the points of CV: choose Audio, and it is recorded in volts.', 13, fill='muted')
    c.text(x + 18, 764, 'Copies', 13, fill='muted')
    segments(c, x + 96, 752, ['One', 'Per voice'], 'Per voice', 24, 13, [54, 80], 'Copies of the module')
    c.text(x + 244, 764, 'a copy of the module for each note that sounds', 13, fill='muted')
    c.text(x + 18, 796, 'Its cable to the Rack filter is mono: it carries the most recent note.', 13, fill='muted')
    a.__exit__()
    return c


# ---------------------------------------------------------------- menus, Find, and CV of each note
def menu(c, x, y, w, title, items):
    """Items: words, or (words, what stands at the right); None is a line; a star before what is new."""
    from recording import over
    h = 38 + sum(9 if q is None else 26 for q in items) + 6
    a = over(c, x, y, w, h, title)
    c.text(x + 12, y + 18, title, 13, fill='muted')
    yy = y + 34
    for q in items:
        if q is None:
            c.box(x, yy + 4, w, 1, 'line', name='Line')
            yy += 9
            continue
        s, right = q if isinstance(q, tuple) else (q, '')
        new = s.startswith('*')
        s = s.lstrip('*')
        c.text(x + 12, yy + 13, s, 14, 600 if new else 400)
        if right == '>':
            c.path(x + w - 18, yy + 8, 'M0 0L5 5L0 10', stroke='ink', sw=1.6, name='More')
        elif right:
            c.text(x + w - 12, yy + 13, right, 13, fill='muted', align='right')
        c.target(x + 2, yy, w - 4, 26, s)
        yy += 26
    a.__exit__()
    return y + h


def menus():
    c = Canvas('playing-13-menus-and-find', 1500, 760, 'well')
    c.text(24, 28, 'Menus, Find and the voltages of a note', 22, 700)
    c.text(24, 54, 'What is new stands in bold in the menus.', 14, fill='muted')
    y = 78
    menu(c, 24, y, 250, 'Pad, a track', ['Rename', ('Color', '>'), 'Duplicate', None, '*Freeze', '*Bounce...', ('*Tuning', '>'), ('*Crossfader', '>'), None, 'Delete'])
    menu(c, 24, y + 300, 250, 'Keys, a frozen track', ['Rename', ('Color', '>'), 'Duplicate', None, '*Unfreeze', '*Freeze again', '*Bounce...', None, 'Delete'])
    menu(c, 296, y, 250, 'Wide, a clip', ['Rename', ('Color', '>'), 'Duplicate', None, '*Bounce...', ('*Groove', '>'), '*Take its groove', '*Add to the browser', None, 'Delete'])
    menu(c, 296, y + 300, 250, '2 notes', ['*Switch off', ('*Chance', '60 %'), ('*Repeats', '3'), None, ('*Quantize', '>'), '*Humanize', '*Legato', '*Split', '*Join', None, 'Delete'])
    menu(c, 568, y, 250, 'Drop, a place', ['*Go there', 'Rename', None, ('*Stop here', 'Off'), '*Loop to the next place', ('*Color', '>'), None, 'Delete'])
    menu(c, 568, y + 300, 250, 'Frequency, a setting', [('Modulate', '>'), 'Show its lane', None, ('*Map a controller', 'Knob 1'), ('*Pick-up', '>'), '*Remove its mapping', None, 'Back to its default'])
    # Find
    from recording import window
    x, w = 840, 636
    a = window(c, x, y, w, 300, 'Find')
    c.box(x + 14, y + 48, w - 28, 28, 'well', r=3, stroke='edge', name='Find field', edge=True)
    c.text(x + 24, y + 62, 'dro', 14)
    c.target(x + 14, y + 48, w - 28, 28, 'Find field')
    found = [('Drop', 'Scene 4', ''), ('Drop wide', 'Scene 5', ''), ('Drop', 'Place, bar 37', 'new'), ('Drops', 'Setting of Random, a MIDI effect on Pad', 'new'), ('Raindrops', 'Sound, in Field recordings', 'new'), ('Raindrop pluck', 'Preset of Arpeggiator', 'new')]
    for i, (n, what, new) in enumerate(found):
        yy = y + 88 + i * 32
        on = i == 2
        c.box(x + 14, yy, w - 28, 29, 'ink' if on else 'panel', r=3, name=n + ' found')
        fg = 'ink on light' if on else 'ink'
        if what.startswith('Place'):
            c.path(x + 24, yy + 9, FLAG, stroke=fg, sw=1.7, name='Flag')
        c.text(x + 44, yy + 14.5, n, 14, 600, fg)
        c.text(x + 200, yy + 14.5, what, 13, fill='ink on light' if on else 'muted')
        if on:
            c.text(x + w - 24, yy + 14.5, 'Return goes there', 13, fill=fg, align='right')
        c.target(x + 14, yy, w - 28, 29, n)
    a.__exit__()
    # the CV of each note
    y2 = y + 320
    a = window(c, x, y2, w, 316, 'Pitch and gate, with the voltages of each note')
    heads = [(14, 'Voice'), (76, 'Pitch, with Bend'), (212, 'Gate'), (328, 'Pressure'), (464, 'Slide')]
    for dx, s in heads:
        c.text(x + dx, y2 + 54, s, 13, fill='muted')
    volts = [('1.25 V', '5.0 V', '3.1 V', '0.8 V'), ('0.58 V', '0.0 V', '0.0 V', '2.4 V')]
    outs = [('CV 1', 'CV 2', 'CV 5', 'No output'), ('CV 3', 'CV 4', 'CV 6', 'No output')]
    for r in range(2):
        yy = y2 + 72 + r * 58
        c.text(x + 14, yy + 12, str(r + 1), 15, 600)
        for (dx, s), v, o in zip(heads[1:], volts[r], outs[r]):
            field(c, x + dx, yy, 104, 24, o, menu=True, name=f'Voice {r + 1} {s}')
            c.dot(x + dx + 2, yy + 31, 12, None, 'ink', 2.5, 'Jack')
            c.target(x + dx - 4, yy + 25, 24, 24, f'Voice {r + 1} {s} jack')
            c.text(x + dx + 22, yy + 38, v, 13, 600)
    c.box(x, y2 + 196, w, 1, 'line', name='Line')
    c.text(x + 14, y2 + 216, 'In Patch view the track has these jacks too, for each note:', 13)
    X = x + 14
    for s in ('Note', 'Gate', 'Velocity', 'Bend', 'Pressure', 'Slide', 'Release velocity'):
        c.dot(X, y2 + 238, 12, None, 'ink', 2.5, 'Jack')
        c.target(X - 6, y2 + 232, 24, 24, s + ' jack')
        X += 20 + c.text(X + 18, y2 + 244, s, 13, 600) + 20
    c.text(x + 14, y2 + 276, 'Every setting of the seven effects and of the MIDI effects has a jack beside it,', 13, fill='muted')
    c.text(x + 14, y2 + 294, 'as the settings of the other Devices have.', 13, fill='muted')
    a.__exit__()
    return c


# ---------------------------------------------------------------- every state
def every_state():
    from parts import slot, strip
    from perform import focus
    from projects import Track
    from states import rows
    c = Canvas('playing-14-every-state', 1500, 1200)
    c.grey = 'playing-15-every-state-in-grey.png'
    c.text(24, 28, 'Every state of what milestone 5 adds', 22, 700)
    c.text(24, 54, 'Filled is on. Dashed waits. A thin second mark is where the hardware stands. A snowflake is frozen.', 14, fill='muted')
    y = [84]
    row = rows(c, y)

    class Up:
        """Draws what belongs to the top of the window here."""
        def __init__(self, dy):
            self.dy = dy

        def __getattr__(self, name):
            f = getattr(c, name)
            return (lambda x, yy, *a, **k: f(x, yy + self.dy, *a, **k)) if name in ('box', 'dot', 'path', 'text', 'target') else f

    def bt(label, on=False, w=62, foc=False):
        def f(x, top):
            button(c, x, top, w, 24, label, on)
            if foc:
                focus(c, x, top, w, 24)
        return f
    e = row('Tempo sync', 62, 24, [('Off', bt('Off')), ('On, nobody else is there', bt('Alone', True)), ('With others', bt('2 others', True)), ('Focus', bt('Off', foc=True))], 40, down=False)

    def mp(on, foc=False):
        def f(x, top):
            map_button(Up(top - 10), x, Live(controls={} if on else None))
            if foc:
                focus(c, x, top, 34, 32)
        return f
    e = row('Map controllers', 34, 32, [('Off', mp(False)), ('On', mp(True)), ('Focus', mp(False, True))], 46, x=e + 20, down=False)

    def fl(state, here=False, foc=False):
        def f(x, top):
            w = flag(c, x, top, 'Drop', state, here)
            if foc:
                focus(c, x, top, w, 21)
        return f
    row('Place', 70, 24, [('A place', fl('')), ('The one it is in', fl('', True)), ('Waits for the bar', fl('waits')), ('Stop here', fl('stop')), ('Focus', fl('', foc=True))], 28, x=e + 20)

    def cu(on, side, big=False, foc=False):
        def f(x, top):
            t = Track('Pad', 'Blue')
            t.cue = (on, side)
            cue_row(c, x, top, 100 if big else 84, t, big)
            if foc:
                focus(c, x, top, (100 if big else 84) * .43, 28 if big else 24)
        return f
    q = [('Neither side', cu(False, None)), ('Side A', cu(False, 'A')), ('Side B', cu(False, 'B')), ('In the cue', cu(True, None)), ('In the cue, side A', cu(True, 'A')), ('Focus', cu(False, None, foc=True))]
    row('Cue and the side of the crossfader', 84, 28, q, 30)

    def pk(kind):
        """What a control says of the hardware that moves it."""
        def f(x, top):
            w, v = 150, .62
            c.text(x, top + 10, 'Frequency', 13, fill='muted')
            c.text(x + w, top + 10, '1.84 kHz', 13, 600, align='right')
            slider(c, x, top + 25, w, v)
            at = {'below': .25, 'above': .9, 'there': None, 'missing': None, 'none': None}[kind]
            if at is not None:  # a thin mark with an arrow to where it has to go
                hx = x + w * at
                c.box(hx - 1, top + 18, 2, 14, 'live', name='The knob stands here')
                d = 1 if kind == 'below' else -1
                c.path(hx + 4 * d, top + 32, f'M0 0L{6 * d} 4L0 8Z', 'live', name='Turn it this way', box=(.1, 8) if d > 0 else None)
            if kind == 'there':
                c.dot(x + w + 8, top + 20, 10, None, 'ink', 2, 'Moved by a knob')
                c.path(x + w + 13, top + 21, 'M0 0V4', stroke='ink', sw=2, name='Pointer')
            if kind == 'missing':
                warn_sign(c, x + w + 8, top + 25, 11)
        return f
    row('A control and the knob that moves it', 170, 40, [('No knob moves it', pk('none')), ('The knob has it', pk('there')), ('The knob stands below it, turn it up', pk('below')), ('The knob stands above it, turn it down', pk('above')), ('Its controller is not there', pk('missing'))], 40)

    def mk(tag, small_=False):
        def f(x, top):
            keep = c.map, c.controls
            c.map, c.controls = ('', 'Note'), {'Cutoff': tag} if tag else {}
            param(c, x + 4, top, 150, ('Cutoff', '1.84 kHz', .58))
            c.map, c.controls = keep
        return f
    e = row('While controllers are mapped', 158, 34, [('Can be mapped', mk('')), ('Knob 1 moves it', mk('K1'))], 24, down=False)

    def sl(pad):
        def f(x, top):
            t = Track('Pad', 'Blue', clips=['Wide'])
            t.pads = {0: pad} if pad else {}
            slot(c, x, top, 100, 24, t, 0)
        return f
    row('A Slot, meanwhile', 100, 34, [('No pad', sl('')), ('Pad 12 launches it', sl('12'))], 30, x=e + 20)

    def nt(kind):
        def f(x, top):
            w, h = 110, 13
            yy = top + 6
            if kind == 'groove':
                c.box(x + 6, yy - 1.5, w, h + 3, None, r=2, stroke='ink', name='Heard here')
            c.box(x, yy, w, h, 'ground' if kind == 'off' else 'track Blue', r=2, stroke='edge' if kind == 'off' else None, dash=[3, 2] if kind == 'off' else None, name='Note')
            if kind == 'off':
                c.path(x + 5, yy + 2, 'M0 9L9 0', stroke='muted', sw=1.8, name='Switched off')
            if kind == 'chance':
                c.box(x + 4, yy + 2, 9, 9, 'ink on light', r=1, name='Has a chance')
                c.dot(x + 7, yy + 5, 3, 'track Blue', name='Die')
            if kind == 'repeats':
                for k in (1, 2, 3):
                    c.box(x + w * k / 4, yy, 2, h, 'ink on light', name='Repeats')
            if kind == 'bend':
                c.path(x, yy, f'M0 {h / 2}H40C60 {h / 2} 60 -5 {w} -5', stroke='live', sw=2, name='Bend')
                c.box(x, yy + h - 2, w, 2, 'ink on light', name='Has expression')
        return f
    row('Note', 116, 24, [('Plays', nt('')), ('Switched off', nt('off')), ('Plays by chance', nt('chance')), ('Repeats', nt('repeats')), ('Its groove is heard here', nt('groove')), ('Has a bend of its own', nt('bend'))], 30)

    def fz(kind):
        def f(x, top):
            t = Track('Pad', 'Blue', kind='MIDI')
            w, h = 220, 48
            c.box(x, top, w, h, 'panel', name='Head')
            c.box(x, top, 4, h, 'track Blue', name='Colour')
            c.text(x + 12, top + 12, 'Pad', 14, 600)
            frozen_words(c, x + 8, top + 26, kind)
        return f
    row('A track that is frozen', 220, 48, [('It is not', fz('')), ('It is being frozen', fz('Freezing 40 %')), ('Frozen', fz('Frozen')), ('Frozen at another tempo', fz('Frozen, stretched')), ('Its files are missing', fz('Made again'))], 24)

    def br(kind):
        def f(x, top):
            on = kind in ('chosen', 'plays')
            w = 220
            c.box(x, top, w, 25, 'ink' if on else 'panel', r=2, stroke='edge' if kind == 'dragged' else None, dash=[4, 3] if kind == 'dragged' else None, name='Rain')
            if kind == 'plays':
                c.path(x + 9, top + 7, 'M0 0V11L9 5.5Z', 'ink on light', name='Plays')
            elif kind == 'missing':
                warn_sign(c, x + 7, top + 12, 11)
            else:
                star(c, x + 7, top + 12.5, kind == 'star', 'Rain') if not on else None
            c.text(x + 28, top + 12.5, 'Rain on tin', 13, 600 if on else 400, 'ink on light' if on else 'muted' if kind == 'missing' else 'ink')
            c.text(x + w - 7, top + 12.5, 'not there' if kind == 'missing' else '0:18', 13, fill='ink on light' if on else 'muted', align='right')
        return f
    row('What the browser found', 220, 26, [('A sound', br('')), ('A favourite', br('star')), ('Chosen', br('chosen')), ('Chosen, and it plays', br('plays')), ('Its drive is missing', br('missing'))], 24)
    c.root['height'] = c.h = y[0]
    return c


def frozen_words(c, x, y, kind):
    """In the head of a row, where the number of lanes stands."""
    if not kind:
        return
    solid = kind == 'Frozen'
    warn = kind == 'Made again'
    dash = kind.startswith('Freezing')
    w = text_width(kind, 12, 600) + 24
    c.box(x, y, w, 18, 'ink' if solid else 'ground', r=3, stroke=None if solid else 'warning' if warn else 'ink', dash=[4, 3] if dash else None, name=kind, edge=True)
    fg = 'ink on light' if solid else 'warning' if warn else 'ink'
    if warn:
        warn_sign(c, x + 5, y + 9, 10)
    else:
        c.path(x + 5, y + 4, 'M5 0V10M.7 2.5L9.3 7.5M9.3 2.5L.7 7.5', stroke=fg, sw=1.6, name='Frozen')
    c.text(x + 19, y + 9, kind, 12, 600, fg)


# ---------------------------------------------------------------- the pictures
SIDES = {'Drums': 'A', 'Pad': 'B', 'Keys': 'B', 'Vox': None}


def with_live(pr, **k):
    """The Project with what this milestone adds."""
    pr = copy.copy(pr)
    pr.live = Live(**k)
    new = {}
    for t in pr.tracks:
        t = new[t.name] = copy.copy(t)
        t.members = []
        if pr.live.cue:
            t.cue = (t.name == 'Vox', SIDES.get(t.name))
        if t.group:
            new[t.group].members.append(t)
    pr.tracks = list(new.values())
    pr.returns = [copy.copy(t) for t in pr.returns]
    if pr.live.cue:
        for t in pr.returns:
            t.cue = (False, None)
    return pr


def pictures(add, small):
    from timeline import song
    small = cv.project(small)
    k = dict(tab_names=cv.TABS)
    add('playing-1-browser-1440x800', 1440, 800, with_live(small, browser='Sounds', sync='2 others'), left=262, **k)
    add('playing-2-smallest-1280x720', 1280, 720, with_live(small, browser='Presets', sync='2 others'), left=236, **k)
    controls = {'Frequency': 'K1', 'Feedback': 'T3', 'Pad volume': 'F1', 'Keys volume': 'F2', 'Vox volume': 'F3'}
    m = with_live(small, controls=controls, cue=True)
    n = 1
    for t in m.tracks:
        if t.name in ('Pad', 'Keys', 'Vox', 'Field'):
            t.pads = {i: str(n + 4 * i + ('Pad', 'Keys', 'Vox', 'Field').index(t.name)) for i in range(8)}
    add('playing-3-map-controllers-1440x800', 1440, 800, m, mapping=('', 'Note'), tab='Mappings', tab_names=cv.TABS + ['Mappings'], add=None, content=mappings,
        after=frames({'Play': 0, 'Stop': 0, 'Stop all sound': 1, 'Metronome': 0, 'Next Actions': 0}))
    add('playing-4-while-mapping-1440x800', 1440, 800, m, mapping=('', 'Note'), tab='Chain', tab_names=cv.TABS + ['Mappings'], content=devices.eight,
        after=frames({'Play': 0, 'Stop': 0, 'Stop all sound': 1, 'Metronome': 0, 'Next Actions': 0}))
    mix = with_live(small, cue=True, fade=.3, sync='2 others', places=PLACES)
    for t in mix.tracks:
        if t.name == 'Breaks':
            t.frozen = 'Frozen'
    add('playing-5-cue-and-crossfader-1920x1080', 1920, 1080, mix, left=False, **k)
    add('playing-6-perform-1440x800', 1440, 800, mix, perform=True, **k)
    one = dict(select='Keys', title=('Stabs', 'MIDI clip', 'Blue'), add=None, tab='Clip', lower_h=398, **k)
    plain = with_live(small)
    add('playing-7-note-tools-1440x800', 1440, 800, plain, content=notes(what='Tools', groove=False), **one)
    add('playing-8-groove-and-expression-1440x800', 1440, 800, plain, content=notes(what='Groove', lane='Pressure', expression=True), **one)
    add('playing-9-midi-effects-1440x800', 1440, 800, plain, lower_h=344, content=midi_effects, **k)
    add('playing-10-seven-effects-1920x1080', 1920, 1080, plain, lower_h='all', left=False, content=seven, **k)
    cold = with_live(small, sync='2 others')
    for t in cold.tracks:
        t.frozen = {'Pad': 'Frozen, stretched', 'Keys': 'Freezing 40 %', 'Breaks': 'Frozen'}.get(t.name)
    cold.tempo = '126.00'
    s = song(now=33.42, top=2)
    s.places = PLACES
    add('playing-11-frozen-and-places-1440x800', 1440, 800, cold, song=s, content=frozen_chain, after=places_row(s), **k)
