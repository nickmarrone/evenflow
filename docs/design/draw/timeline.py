# SPDX-License-Identifier: AGPL-3.0-or-later
"""The Timeline: tracks as rows, their clips, lanes, the ruler and what stands above it."""
import copy
import math

from clips import sound
from kit import Canvas, text_width
from parts import arm, button, field, input_level, num, play_sign, record_sign, segments, slider, switch, warn_sign

BACK = 'M4 0L0 4L4 8M0 4H8A3 3 0 0 1 8 10H5'  # an arrow that turns back
BENT = 'M0 9C5 9 4 1 9 1H12'                   # automation: a bent line


class Clip:
    """state: '', 'off' or 'missing'. loop: bars of its loop, 0 for none. fades: in bars."""

    def __init__(self, name, at, bars, notes=False, state='', loop=0, fades=(0, 0), reversed=False):
        self.__dict__.update(locals())
        del self.__dict__['self']


class Lane:
    """points: (bar, value, curve). state: '', 'rests', 'held' or 'range'."""

    def __init__(self, name, of, value, points, state='', hand=None, by=None, colour=None):
        self.__dict__.update(locals())
        del self.__dict__['self']


class Song:
    """What a drawing shows of the Timeline."""

    def __init__(self, clips, **k):
        self.clips = clips
        self.first, self.bars = k.get('first', 21), k.get('bars', 32)
        self.now = k.get('now', 33.42)
        self.loop, self.loops = k.get('loop', (33, 41)), k.get('loops', False)
        self.with_grid = k.get('with_grid', {})  # track -> (the Grid clip it plays, time left until it goes back)
        self.lanes = k.get('lanes', {})
        self.below = k.get('below', [])          # lanes of Returns and Main: (whose, Lane)
        self.tempo, self.signature = k.get('tempo'), k.get('signature')  # rows, open
        self.selected = k.get('selected')        # (track, number of the clip)
        self.selection = k.get('selection')      # (track, from, to), in bars
        self.show = k.get('show', 'Timeline')
        self.top = k.get('top', 0)               # the first row in sight
        self.record = k.get('record')            # inputs: what Record shows (recording.py)
        self.takes = k.get('takes', {})          # track -> its take rows, open
        self.punch = k.get('punch', False)

    def playing(self, name):
        if name in self.with_grid:
            return None
        return next((q for q in self.clips.get(name, []) if q.at <= self.now < q.at + q.bars and not q.state), None)


def song(**k):
    N = lambda *a, **b: Clip(*a, notes=True, **b)
    c = {
        'Kick': [Clip('Kick 4', 25, 12, loop=2), Clip('Kick hard', 37, 16, loop=2)],
        'Hats': [Clip('Hats 16', 29, 8, loop=1), Clip('Hats open', 37, 12, loop=2)],
        'Breaks': [Clip('Amen cut', 31, 2), Clip('Amen cut', 33, 4, fades=(0, 1)), Clip('Amen full', 37, 8), Clip('Amen cut', 47, 2, reversed=True)],
        'Bass': [N('Root', 25, 24, loop=4)],
        'Acid': [N('Line A', 29, 8, loop=2), N('Line B', 41, 8, loop=4, state='off')],
        'Pad': [N('Wash', 21, 16, loop=8), N('Rise', 37, 16)],
        'Keys': [N('Stabs', 29, 4), N('Chords', 37, 10, loop=2)],
        'Vox': [Clip('Verse 1', 30, 6, fades=(.6, 1.2)), Clip('Hook', 39, 8)],
        'Field': [Clip('Rain', 21, 8, fades=(3, 3)), Clip('Street', 45, 8, state='missing')],
    }
    k.setdefault('with_grid', {'Vox': ('Hook', None)})
    return Song(c, **k)


# ---------------------------------------------------------------- clips
def picture(c, x, y, w, h, q, px, colour, first=0.):
    """The waveform or the notes, of which a bar is px wide."""
    if w < 8 or h < 6:
        return
    seed = sum(map(ord, q.name))
    if q.notes:
        d = ''
        every = q.loop or 2
        n = 0
        while True:
            at = (n * 3 % 8) / 8 + n // 4 * .5
            xx = at * px
            if xx > w - 3 or n > 260:
                break
            k = int(at / every * 1e6) % 10**9
            place = at % every
            row = (seed + int(place * 8) * 5) % 9
            d += f'M{xx:.1f} {2 + (h - 5) * row / 8:.1f}H{min(w - 1, xx + max(2, px * .11)):.1f}'
            n += 1
        c.path(x, y, d, stroke=colour, sw=2, name='Notes')
        return
    step = 3
    d = ''
    slow = seed % 3 == 0
    for i in range(int(w / step)):
        at = i * step / px
        a = (.35 + .3 * math.sin(at * 2.1 + seed) * math.sin(at * 5.3)) if slow else sound(at / 2 % 1)
        for f, e in ((q.fades[0], at), (q.fades[1], q.bars - at)):
            if f and e < f:
                a *= max(0, e / f)
        a = max(.5, a * (h / 2 - 1) * (.8 + .2 * math.sin(i * 2.3)))
        d += f'M{i * step + 1} {h / 2 - a:.1f}V{h / 2 + a:.1f}'
    c.path(x, y, d, stroke=colour, sw=1.6, name='Sound')


def clip(c, x, y, w, h, q, colour, px, big=False, plays=False, grid=False, selected=False):
    """Solid only while it plays, as in the Grid. An outline: its track is with the Grid."""
    size = 22 if big else 13
    band = 28 if big else 17
    w = max(3, w)
    if q.state == 'records':
        import recording
        return recording.growing(c, x, y, w, h, q, colour, px, big)
    off, missing = q.state == 'off', q.state == 'missing'
    fg = 'ink on light' if plays else 'muted' if off or missing or grid else 'ink'
    fill = 'track ' + colour if plays else 'ground' if off or missing or grid else 'tint ' + colour
    line = 'warning' if missing else 'edge' if off else 'track ' + colour
    c.box(x, y, w, h, fill, r=2 if w > 6 else 0, stroke=line, sw=1, name=q.name, edge='tb')
    c.target(x, y, w, h, q.name)
    if w < 12:
        return
    with c.area(q.name + ' inside', x + 1, y + 1, w - 2, h - 2, clip=True):
        if (off or missing) and not grid:
            c.box(x + 1, y + 1, 3, h - 2, 'track ' + colour, name='Colour')
        if h > band + 10 and not missing:
            picture(c, x + 2, y + band, w - 4, h - band - 3, q, px, fg if plays else 'field' if grid else 'edge' if off else 'track ' + colour)
        if q.loop:
            n = 1
            while n * q.loop < q.bars:
                lx = x + n * q.loop * px
                c.path(lx - 4, y + h - 7, 'M0 6H8L4 0Z', fg, name='The loop comes round')
                n += 1
        for at_end, f in enumerate(q.fades):
            if f:
                fw = f * px
                d = f'M0 {h - band - 2:.1f}L{fw:.1f} 0' if not at_end else f'M0 0L{fw:.1f} {h - band - 2:.1f}'
                c.path(x + w - fw if at_end else x, y + band, d, stroke=fg, sw=1.6, name='Fade')
        tx = x + 7
        cy = y + band / 2 + .5
        s = 11 if big else 9
        room = w - 12
        if plays:
            play_sign(c, tx, cy, s, fg, name='Plays')
            tx, room = tx + s + 4, room - s - 4
        elif missing:
            warn_sign(c, tx, cy, s + 1)
            tx, room = tx + s + 5, room - s - 5
        elif off:
            c.dot(tx, cy - 6, 12, None, 'muted', 2, 'Switched off')
            c.path(tx + 2.5, cy - 3.5, 'M0 7L7 0', stroke='muted', sw=2, name='Struck out')
            tx, room = tx + 16, room - 16
        if q.reversed and room > 14:
            c.path(tx, cy - 5, 'M5 0L0 5L5 10M11 0L6 5L11 10', stroke=fg, sw=1.8, name='Reversed')
            tx, room = tx + 15, room - 15
        if room > 14:
            c.text(tx, cy, q.name, size, 600 if plays else 400, fg, width=room)
    if selected:
        c.box(x, y, w, h, None, stroke='ink on light' if plays else 'ink', sw=2, name='Selected, inside')
        c.box(x - 2, y - 2, w + 4, h + 4, None, stroke='ink', sw=2, name='Selected')


# ---------------------------------------------------------------- lanes
def curve(points, x0, px, first, y, h, x1):
    """The line through points as a path, from x0 to x1."""
    X = lambda b: (b - first) * px
    Y = lambda v: 4 + (h - 8) * (1 - v)
    d = f'M0 {Y(points[0][1]):.1f}'
    for (b, v, bend), (b2, v2, _) in zip(points, points[1:]):
        d += f'L{X(b):.1f} {Y(v):.1f}'
        if bend == 'hold':
            d += f'H{X(b2):.1f}'
        elif bend:
            mx, my = (X(b) + X(b2)) / 2, (Y(v) + Y(v2)) / 2
            d += f'Q{mx + (X(b2) - X(b)) * bend * .45:.1f} {my + abs(Y(v2) - Y(v)) * abs(bend) * .45 * (1 if v2 > v else -1) * (1 if bend > 0 else -1):.1f} {X(b2):.1f} {Y(v2):.1f}'
    d += f'L{X(points[-1][0]):.1f} {Y(points[-1][1]):.1f}H{x1 - x0:.1f}'
    return d, [(x0 + X(b), y + Y(v)) for b, v, _ in points]


def lane_line(c, x0, y, x1, h, q, song, px):
    d, dots = curve(q.points, x0, px, song.first, y, h, x1)
    colour = q.colour or 'ink'
    if q.state in ('rests', 'range'):
        colour = 'muted'
    c.path(x0, y, d, stroke=colour, sw=1.4 if q.state else 2, dash=[6, 4] if q.state in ('held', 'range') else None, name='Line')
    for X, Y in dots:
        if x0 <= X <= x1:
            if q.state == 'range':
                continue
            c.dot(X - 4, Y - 4, 8, 'well' if q.state else colour, colour, 1.6, 'Point')
            c.target(X - 12, Y - 12, 24, 24, 'Point')
    if q.state == 'held':
        c.box(x0, y + 4 + (h - 8) * (1 - q.hand) - 1, x1 - x0, 2.5, 'live', name='The hand')


def lane(c, S, y, h, q, track, song, whose=None):
    """One lane: its head at the left, its line at the right."""
    with c.area(q.name + ' lane head', S.x0, y, S.hw, h, 'bar'):
        c.box(S.x0, y, 4, h, 'track ' + track.colour, name='Colour')
        x = S.x0 + 26
        c.path(x - 14, y + 8, 'M0 0V8H6', stroke='muted', sw=1.4, name='Belongs to the row')
        words = {'rests': 'Rests', 'held': 'Held', 'range': f'{q.by} drives it' if q.by else ''}.get(q.state, '')
        vw = c.text(S.x0 + S.hw - 62, y + 13, q.value, 13, 600, align='right')
        t = c.text(x, y + 13, q.name, 13, 600, width=S.hw - 96 - vw)
        room = S.hw - 100 - vw - t
        if room > 24:
            c.text(x + t + 6, y + 13, whose or q.of, 13, fill='muted', width=room)
        c.target(S.x0 + 4, y, S.hw - 64, 24, q.name + ' lane')
        if words:
            c.text(x, y + 34, words, 13, 600, 'live' if q.state == 'held' else 'muted')
        if q.state == 'held':
            button(c, S.x0 + S.hw - 124, y + 23, 62, 24, 'Release', on=True, name=q.name + ' Release')
        r = S.x0 + S.hw - 28
        c.path(r + 7, y + 7, 'M0 0L10 10M10 0L0 10', stroke='ink', sw=1.6, name='Close')
        c.target(r, y, 24, 24, 'Close the lane')
        c.box(S.x0, y + h - 1, S.hw, 1, 'line', name='Edge')
    with c.area(q.name + ' lane', S.tx, y, S.x1 - S.tx, h, 'well', clip=True):
        S.lines(c, y, h)
        lane_line(c, S.tx, y, S.x1, h, q, song, S.px)


# ---------------------------------------------------------------- the view
class Sizes:
    def __init__(self, p, song):
        self.big = big = p.perform
        self.x0, self.y0 = p.gx, p.y_head
        self.hw = (384 if big else 318) + (0 if not song.record else 52 if big else 44)
        self.tx = self.x0 + self.hw + 4
        self.x1 = p.rx - 30
        self.px = (self.x1 - self.tx) / song.bars
        self.first = song.first
        self.rh = 74 if big else 48
        self.loop_h, self.ruler_h, self.change_h = 24, 24, 26
        self.end = p.y_low - 6 - 24
        self.every = next(n for n in (1, 2, 4, 8, 16, 32, 64) if n * self.px >= 60)
        self.top = self.y0 + self.loop_h + self.ruler_h + (2 * self.change_h if song.tempo else 0)

    def X(self, bar):
        return self.tx + (bar - self.first) * self.px

    def lines(self, c, y, h):
        b = math.ceil((self.first - 1) / self.every) * self.every + 1
        while self.X(b) < self.x1:
            if self.X(b) >= self.tx:
                c.box(self.X(b), y, 1, h, 'line', name='Bar line')
            b += self.every


def back(c, x, cy, w, left, name, big=False, label='Back'):
    """Back to Timeline: a button, or dashed with the time that is left."""
    h = 32 if big else 24
    y = cy - h / 2
    if left:
        c.box(x, y, w, h, 'ground', r=3, stroke='ink', sw=2, dash=[5, 4], name=name + ' goes back', edge=True)
    else:
        c.box(x, y, w, h, 'field', r=3, stroke='edge', name=name + ' Back to Timeline', edge=True)
    c.path(x + 7, cy - 5, BACK, stroke='ink', sw=1.7, name='Back sign', box=(11, 10))
    c.text(x + 23, cy, left or label, 16 if big else 13, 700 if left else 400, width=w - 26)
    c.target(x, y, w, h, name + ' Back to Timeline')


def head(c, S, y, t, song, pr):
    """The head of a row: name, level, volume, Mute, Solo, and Back to Timeline."""
    big, h, x0 = S.big, S.rh, S.x0
    sel = t.name == pr.selected
    half = h / 2
    grid = song.with_grid.get(t.name)
    lanes = {'Pad': 3, 'Bass': 1, 'Vox': 1, 'Drums': 1}.get(t.name, 0)
    nw = 126 if big else 108
    with c.area(t.name + ' row', x0, y, S.hw, h, 'panel'):
        c.box(x0, y, 4, h, 'track ' + t.colour, name='Colour')
        left = x0 + 12 + (0 if big else 8) * t.depth
        if sel:
            c.box(x0 + 4, y, nw, half, 'ink', name='Selected')
        fg = 'ink on light' if sel else 'ink'
        if t.kind == 'Group':
            c.path(left, y + half / 2 - 2.5, 'M0 0H10L5 6Z', fg, name='Fold', box=(10, 3))
            c.target(x0, y, 26, half, 'Fold ' + t.name)
            left += 15
        c.text(left, y + half / 2 + .5, t.name, 18 if big else 14, 600, fg, width=x0 + nw - left)
        c.target(x0 + (26 if t.kind == 'Group' else 4), y, nw - (22 if t.kind == 'Group' else 0), half, t.name)
        cy = y + half * 1.5
        if grid:
            play_sign(c, x0 + 12, cy, 9, 'ink', name='Plays in the Grid')
            c.text(x0 + 26, cy, grid[0], 15 if big else 13, 400, width=nw - 28)
            c.target(x0 + 4, y + half, nw, half, 'Its clip in the Grid')
        elif getattr(t, 'frozen', None):
            import playing
            playing.frozen_words(c, x0 + 8, cy - 9, t.frozen)
            c.target(x0 + 4, y + half, nw, half, t.name + ' is frozen')
        elif not big:
            on = t.name in song.lanes
            if on:
                c.box(x0 + 8, cy - 9, 34 if lanes else 22, 18, 'ink', r=3, name='Lanes open')
            c.path(x0 + 13, cy - 5, BENT, stroke='ink on light' if on else 'ink' if lanes else 'muted', sw=1.7, name='Lanes', box=(12, 10))
            if lanes:
                c.text(x0 + 29, cy, str(lanes), 13, 600, 'ink on light' if on else 'ink')
            c.target(x0 + 4, y + half, 44, half, 'Lanes of ' + t.name)
            n = getattr(t, 'takes', 0)
            if n:
                on = t.name in song.takes
                if on:
                    c.box(x0 + 56, cy - 9, 36, 18, 'ink', r=3, name='Takes open')
                fg = 'ink on light' if on else 'ink'
                c.path(x0 + 61, cy - 5, 'M0 0H11M0 5H11M0 10H11', stroke=fg, sw=2, name='Takes', box=(11, 10))
                c.text(x0 + 77, cy, str(n), 13, 600, fg)
                c.target(x0 + 52, y + half, 44, half, 'Takes of ' + t.name)
        vx = x0 + nw + 10
        vw = 88 if big else 72
        if t.kind == 'CV':
            for k, (n, v) in enumerate((('pitch', t.volts[0]), ('gate', t.volts[1]))):
                c.text(vx, y + half * (k + .5), n, 13, fill='muted')
                c.text(vx + vw, y + half * (k + .5), f'{v:g} V' if k == 0 else f'{v:.1f} V', 16 if big else 13, 600, align='right')
        else:
            c.text(vx, y + half / 2 + 1, num(t.gain), 18 if big else 13, 700)
            c.target(vx - 4, y, 40, half, t.name + ' volume, typed')
            mx = vx + (44 if big else 34)
            for k in (0, 1):
                c.box(mx, y + half / 2 - 4 + k * 5, vx + vw - mx, 4, 'well', name='Meter')
                if not t.mute:
                    c.box(mx, y + half / 2 - 4 + k * 5, (vx + vw - mx) * (.7 - k * .07), 4, 'meter', name='Level')
            slider(c, vx, cy, vw, max(.05, (t.gain + 40) / 46))
            c.target(vx - 4, y + half, vw + 8, half, t.name + ' volume')
        bw = 34 if big else 26
        bx = vx + vw + 8
        for k, (n, on) in enumerate((('M', t.mute), ('S', t.solo))):
            button(c, bx + k * (bw + 4), y + half - (16 if big else 12), bw, 32 if big else 24, n, on, weight=600, size=16 if big else 13, name=f'{t.name} {n}')
        if getattr(t, 'arm', None):
            ax, s = bx + 2 * (bw + 4), 32 if big else 24
            arm(c, ax, y + half - s / 2, s, s, t.arm, t.name)
            if t.arm in ('armed', 'records') or getattr(t, 'coming', 0):
                input_level(c, ax + s + 4, y + half - s / 2, s, t)
        if grid:
            back(c, x0 + S.hw - (70 if big else 60), y + half, 66 if big else 56, grid[1], t.name, big)


def above(c, S, song):
    """Tempo, time signature, the loop range and the ruler, with their switches at the left."""
    x0, y, w = S.x0, S.y0, S.x1 - S.tx
    if song.tempo:
        for label, rows in (('Tempo', song.tempo), ('Time signature', song.signature)):
            c.box(x0, y, S.hw, S.change_h - 1, 'bar', name=label + ' head')
            c.text(x0 + 12, y + 12.5, label, 13, 600)
            c.text(x0 + S.hw - 40, y + 12.5, rows[0][2], 13, 600, align='right')
            button(c, x0 + S.hw - 30, y, 26, 24, '+', name='Add ' + label.lower())
            with c.area(label + ' row', S.tx, y, w, S.change_h - 1, 'well', clip=True):
                if label == 'Tempo':
                    pts = [(b, v, 0 if ramp else 'hold') for b, v, _, ramp in rows]
                    d, _ = curve(pts, S.tx, S.px, S.first, y, S.change_h - 1, S.x1)
                    c.path(S.tx, y, d, stroke='edge', sw=1.6, name='Tempo over time')
                for b, _, words, _ in rows:
                    X = max(S.X(b), S.tx)
                    tw = text_width(words, 13, 600) + 12
                    c.box(X, y + 2, tw, 20, 'field', r=2, stroke='edge', name=label + ' change', edge=True)
                    c.text(X + 6, y + 12, words, 13, 600)
                    c.target(X, y, tw, 25, label + ' change')
            y += S.change_h
    # the switches of the view
    c.box(x0, y, S.hw, S.loop_h + S.ruler_h - 2, 'panel', name='Switches of the Timeline')
    x = x0 + 6
    for label, on, wd in (('Tempo', bool(song.tempo), 52), ('Loop', song.loops, 44), ('Follow', True, 52), ('Show all', False, 62)):
        button(c, x, y + 11, wd, 24, label, on, name={'Tempo': 'Rows of tempo and time signature'}.get(label, label))
        x += wd + 5
    field(c, x, y + 11, x0 + S.hw - 6 - x, 24, 'Bars', menu=True, name='Bars or minutes')
    # the loop range
    c.box(S.tx, y, w, S.loop_h - 1, 'bar', name='Loop range ground')
    a, b = S.X(song.loop[0]), S.X(song.loop[1])
    if song.loops:
        c.box(a, y + 4, b - a, 16, 'ink', r=2, name='Loop range', edge=True)
    else:
        c.box(a, y + 4, b - a, 16, 'bar', r=2, stroke='edge', name='Loop range, off', edge=True)
    for e, X in (('start', a), ('end', b - 5)):
        c.box(X, y + 4, 5, 16, 'edge', name='Loop ' + e)
    if song.punch:  # Record takes only what lies inside
        fg = 'ink on light' if song.loops else 'ink'
        c.box(a, y + 4, b - a, 16, None, r=2, stroke='ink', sw=1.5, name='Punch', edge=True)
        words = 'Punch, and loop' if song.loops else 'Punch'
        tw = c.text((a + b) / 2 + 8, y + 12, words, 12, 600, fg, 'centre')
        record_sign(c, (a + b) / 2 - tw / 2 - 1, y + 12, 10, fg)
    elif b - a > 110:
        c.text((a + b) / 2, y + 12, 'Loop' if song.loops else 'Loop off', 12, 600, 'ink on light' if song.loops else 'muted', 'centre')
    c.target(a - 8, y, 24, 23, 'Start of the loop')
    c.target(a + 16, y, b - a - 32, 23, 'Loop range')
    c.target(b - 16, y, 24, 23, 'End of the loop')
    y += S.loop_h
    c.box(S.tx, y, w, S.ruler_h - 2, 'panel', name='Ruler')
    n = math.ceil((S.first - 1) / S.every) * S.every + 1
    while S.X(n) < S.x1 - 20:
        if any(abs(q[0] - n) < .1 for q in getattr(song, 'places', ())):  # its flag stands there
            n += S.every
            continue
        strong = (n - 1) % (S.every * 2) == 0
        c.box(S.X(n), y, 1, S.ruler_h - 2, 'edge', name='Bar line')
        c.text(S.X(n) + 5, y + 11, str(n), 15 if S.big else 13, 600 if strong else 400)
        n += S.every
    c.target(S.tx, y, w, 24, 'Ruler')


def bars(c, S, song, seen, total):
    """The scroll bars: rows at the right, time at the bottom."""
    x = S.x1 + 6
    h = S.end - S.top
    c.box(x, S.top, 8, h, 'well', r=4, name='Scroll groove')
    c.box(x, S.top + h * song.top / total, 8, h * min(1, seen / total), 'edge', r=4, name='Rows scroll bar', edge=True)
    c.target(x - 5, S.top, 24, h, 'Rows scroll bar')
    y = S.end + 8
    w = S.x1 - S.tx
    c.box(S.tx, y, w, 8, 'well', r=4, name='Scroll groove')
    c.box(S.tx + w * .2, y, w * .42, 8, 'edge', r=4, name='Time scroll bar', edge=True)
    c.target(S.tx, S.end, w, 24, 'Time scroll bar')
    c.target(S.x0, S.end, 132, 24, 'Row height')
    c.text(S.x0 + 10, S.end + 12, 'Row height', 12)
    slider(c, S.x0 + 72, S.end + 12, 50, .4, handle=(6, 12))


def view(c, p, pr, song):
    S = Sizes(p, song)
    above(c, S, song)
    pinned = len(song.below) * 50
    limit = S.end - pinned
    y, seen = S.top, 0
    lh = 50
    c.scroll_end = limit
    shown = c.area('Rows', S.x0, S.top, S.x1 - S.x0, limit - S.top, clip=True)
    shown.__enter__()
    for t in pr.tracks[song.top:]:
        if y > limit - 14:
            break
        head(c, S, y, t, song, pr)
        grid = t.name in song.with_grid
        with c.area(t.name + ' clips', S.tx, y, S.x1 - S.tx, S.rh, 'well', clip=True):
            S.lines(c, y, S.rh)
            if song.selection and song.selection[0] == t.name:
                a, b = song.selection[1:]
                c.box(S.X(a), y, (b - a) * S.px, S.rh, 'field', name='Time selection')
            for i, q in enumerate(song.clips.get(t.name, [])):
                X = S.X(q.at)
                clip(c, X + .5, y + 2, q.bars * S.px - 1.5, S.rh - 4, q, t.colour, S.px, S.big, plays=q is song.playing(t.name), grid=grid, selected=song.selected == (t.name, i))
                if (getattr(t, 'frozen', None) or '').startswith('Frozen') and q.bars * S.px > 60:
                    from parts import flake
                    flake(c, X + q.bars * S.px - 17, y + 6, 'ink on light' if q is song.playing(t.name) else 'ink')
            if song.selection and song.selection[0] == t.name:
                c.box(S.X(a), y, (b - a) * S.px, S.rh, None, stroke='ink', sw=1.5, name='Time selection line')
            if t.kind == 'Group':
                for m in t.members:  # what its tracks have, thin
                    for q in song.clips.get(m.name, []):
                        k = t.members.index(m)
                        c.box(S.X(q.at) + .5, y + 6 + k * (S.rh - 12) / len(t.members), q.bars * S.px - 1.5, (S.rh - 12) / len(t.members) - 3, 'track ' + m.colour if q is song.playing(m.name) else 'tint ' + m.colour, stroke='track ' + m.colour, name=q.name)
        y += S.rh + 2
        seen += 1
        for q in song.takes.get(t.name, []):
            if y > limit - 14:
                break
            import recording
            recording.take_row(c, S, y, q, t, song)
            y += recording.TAKE_H + 2
        for q in song.lanes.get(t.name, []):
            if y > limit - 14:
                break
            lane(c, S, y, lh, q, t, song)
            y += lh + 2
        if song.lanes.get(t.name) and y < limit - 14:
            c.box(S.x0, y, S.hw, 28, 'bar', name='Add a lane')
            c.box(S.x0, y, 4, 28, 'track ' + t.colour, name='Colour')
            field(c, S.x0 + 26, y + 2, 138, 24, '+ Lane', menu=True, name='Add a lane')
            button(c, S.x0 + 170, y + 2, 144, 24, 'Show all with automation')
            c.box(S.tx, y, S.x1 - S.tx, 28, 'ground', name='Nothing here')
            y += 30
    shown.__exit__()
    yy = S.end - pinned
    if song.below:
        c.box(S.x0, yy - 2, S.x1 - S.x0, 2, 'edge', name='These stay in sight')
    for whose, q in song.below:
        lane(c, S, yy, 48, q, next(r for r in pr.returns + [MAIN] if r.name == whose), song, whose)
        yy += 50
    if S.tx <= S.X(song.now) <= S.x1:
        c.path(S.X(song.now) - 5.5, S.top - 6, 'M0 0H11L5.5 6Z', 'live', name='Position')
        c.path(S.X(song.now), S.top, f'M0 0V{S.end - S.top - 2:.0f}', stroke='live', sw=2, name='Position')
    bars(c, S, song, seen, len(pr.tracks))


class MAIN:
    name, colour = 'Main', 'Neutral'


# ---------------------------------------------------------------- in the Grid
def row_in_grid(c, p, x, y, w, h, t, song):
    """The line under a track's name in the Grid: with the Timeline, or the way back to it."""
    big = p.perform
    c.box(x, y, w, h - 2, 'bar', name=t.name + ' and the Timeline')
    cy = y + (h - 2) / 2
    if t.kind == 'Group':
        return
    if t.name in song.with_grid:
        if song.clips.get(t.name):
            back(c, x + 1, cy, w - 2, song.with_grid[t.name][1], t.name, False)
        return
    q = song.playing(t.name)
    c.path(x + 6, cy - 5, SIGN, stroke='ink' if q else 'muted', sw=1.8, name='With the Timeline', box=(12, 10))
    c.text(x + 23, cy, q.name if q else '', 15 if big else 13, 600, width=w - 26) if q else c.box(x + 24, cy, 10, 2, 'muted', name='Nothing plays')
    c.target(x, y, w, h - 2, t.name + ' in the Timeline')


SIGN = 'M0 1H7M3 5H12M0 9H5'  # rows of clips


def project_for(pr, song):
    """The Project as it is with this song: a track with the Timeline plays nothing in the Grid."""
    pr = copy.copy(pr)
    new = {}
    for t in pr.tracks:
        t = new[t.name] = copy.copy(t)
        t.members = []
        if t.kind != 'Group' and t.name not in song.with_grid:
            t.playing = (99, .5) if song.playing(t.name) else None
            t.waiting = None
        if t.group:
            new[t.group].members.append(t)
    pr.tracks = list(new.values())
    return pr


def lanes():
    """Lanes in every state, on Pad and Vox."""
    return dict(top=6, now=33.42, with_grid={'Vox': ('Hook', None)}, lanes={
        'Pad': [Lane('Frequency', 'Filter', '1.84 kHz', [(23, .3, 0), (31, .62, .6), (37, .75, 'hold'), (41, .45, 0), (49, .7, 0)]),
                Lane('Level', 'Instrument', '-3.0 dB', [(25, .5, 0), (33, .85, 0), (45, .4, 0)], 'held', hand=.68),
                Lane('Feedback', 'Delay', '42 %', [(25, .2, 0), (37, .7, 0), (45, .3, 0)], 'range', by='F1')],
        'Vox': [Lane('Volume', 'Vox', '-4.0', [(29, .7, 0), (37, .75, 0), (39, .3, 0), (45, .7, 0)], 'rests')],
    })


TEMPO = [(21, .45, '124.00', False), (37, .45, '124.00', True), (45, .8, '132.00', False)]
SIGNATURE = [(21, 0, '4 / 4', False), (45, 0, '7 / 8', False)]


# ---------------------------------------------------------------- the Export window
def export():
    c = Canvas('timeline-9-export', 1560, 640, 'well')
    c.text(24, 28, 'The Export window', 22, 700)
    for k, (title, f) in enumerate((('Before it starts', choices), ('While it renders', renders), ('Done', done))):
        x = 24 + k * 512
        c.text(x, 62, title, 14, 600)
        with c.area('Export', x, 78, 488, 540, 'ground', r=4):
            c.box(x, 78, 488, 36, 'bar', name='Title ground')
            c.text(x + 14, 96, 'Export', 16, 600)
            f(c, x + 14, 78, 460)
    return c


def files(c, x, y, w, rows):
    c.box(x, y, w, len(rows) * 26 + 8, 'well', r=3, name='Files')
    for i, (name, size, words) in enumerate(rows):
        cy = y + 17 + i * 26
        c.text(x + 10, cy, name, 13, 600, width=w - 220)
        c.text(x + w - 130, cy, size, 13, align='right')
        c.text(x + w - 10, cy, words, 13, fill='muted', align='right')


def choices(c, x, y, w):
    def line(yy, label, f):
        c.text(x, yy + 13, label, 13, fill='muted')
        f(x + 104, yy)
    line(y + 48, 'What', lambda X, Y: segments(c, X, Y, ['Main', 'All tracks', 'Chosen tracks'], 'All tracks', 26, 13, name='What'))
    line(y + 82, 'Range', lambda X, Y: segments(c, X, Y, ['Whole Timeline', 'Loop range', 'Selection'], 'Whole Timeline', 26, 13, name='Range'))

    def form(X, Y):
        field(c, X, Y, 78, 26, 'WAV', menu=True, name='Format')
        field(c, X + 84, Y, 92, 26, '24 bits', menu=True, name='Bits')
        field(c, X + 182, Y, 112, 26, '48 kHz (device)', menu=True, name='Sample rate')
    line(y + 116, 'Files', form)

    def switches(X, Y):
        xx = X
        for s, on in (('Dither', False), ('Tail', True), ('As a loop', False)):
            tw = c.text(xx, Y + 13, s, 13)
            switch(c, xx + tw + 8, Y + 13, on, s)
            c.target(xx - 2, Y, tw + 38, 26, s)
            xx += tw + 54
    line(y + 150, 'Sound', switches)
    line(y + 184, 'Tail', lambda X, Y: (field(c, X, Y, 92, 26, '30 s at most', name='Longest tail'), c.text(X + 102, Y + 13, 'Until it is below -90 dBFS', 13, fill='muted')))
    line(y + 218, 'Groups', lambda X, Y: (c.text(X, Y + 13, 'Also the tracks inside them', 13), switch(c, X + 160, Y + 13, False, 'Inside Groups'), c.target(X - 2, Y, 192, 26, 'Inside Groups')))
    line(y + 252, 'Folder', lambda X, Y: (field(c, X, Y, 262, 26, '~/Music/Harbour/Export', name='Folder'), button(c, X + 270, Y, 86, 26, 'Choose...', name='Choose a folder')))
    c.text(x, y + 298, '9 files, 3:26 each, 512 MB', 14, 600)
    files(c, x, y + 312, w, [('Harbour Drums.wav', '56.9 MB', ''), ('Harbour Pad.wav', '56.9 MB', 'is replaced'), ('Harbour Keys.wav', '56.9 MB', '')])
    c.box(x, y + 408, w, 68, None, r=3, stroke='warning', name='What will be missing', edge=True)
    warn_sign(c, x + 10, y + 426, 12)
    c.text(x + 30, y + 426, 'Bass and Acid play only hardware: they have no file.', 13, 600)
    warn_sign(c, x + 10, y + 456, 12)
    c.text(x + 30, y + 456, 'Field: the file of Street is missing. It will be silent.', 13, 600)
    button(c, x + w - 196, y + 496, 92, 30, 'Cancel', size=14)
    button(c, x + w - 96, y + 496, 96, 30, 'Export', on=True, size=14)


def renders(c, x, y, w):
    c.text(x, y + 62, 'Keys, 4 of 9', 18, 600)
    c.text(x + w, y + 62, '41 %', 18, 700, align='right')
    c.box(x, y + 80, w, 14, 'well', stroke='edge', name='Progress ground', edge=True)
    c.box(x, y + 80, w * .41, 14, 'ink', name='Progress')
    c.text(x, y + 112, '12 times faster than it plays. About 20 s are left.', 13, fill='muted')
    files(c, x, y + 134, w, [('Harbour Drums.wav', '56.9 MB', 'done'), ('Harbour Pad.wav', '56.9 MB', 'done'), ('Harbour Vox.wav', '56.9 MB', 'done'), ('Harbour Keys.wav', '', 'renders'), ('Harbour Field.wav', '', 'waits')])
    c.text(x, y + 300, 'Nothing is heard, and the Project cannot be edited, until it ends.', 13, fill='muted')
    c.text(x, y + 320, 'Cancelling leaves no files behind.', 13, fill='muted')
    button(c, x + w - 96, y + 496, 96, 30, 'Cancel', size=14)


def done(c, x, y, w):
    c.text(x, y + 62, '9 files are written', 18, 600)
    files(c, x, y + 84, w, [('Harbour Drums.wav', '56.9 MB', ''), ('Harbour Pad.wav', '56.9 MB', ''), ('Harbour Vox.wav', '56.9 MB', '212 samples clipped')])
    c.box(x, y + 188, w, 58, None, r=3, stroke='warning', name='What went wrong', edge=True)
    warn_sign(c, x + 10, y + 206, 12)
    c.text(x + 30, y + 206, 'Harbour Vox.wav clips, by up to 1.3 dB.', 13, 600)
    c.text(x + 30, y + 228, '32-bit float keeps what is over 0 dBFS.', 13)
    button(c, x + w - 212, y + 496, 108, 30, 'Open folder', size=14)
    button(c, x + w - 96, y + 496, 96, 30, 'Close', on=True, size=14)


# ---------------------------------------------------------------- every state
def every_state():
    from perform import focus
    from projects import Track
    from states import rows
    c = Canvas('timeline-10-every-state', 1500, 1400)
    c.grey = 'timeline-11-every-state-in-grey.png'
    c.text(24, 28, 'Every state on the Timeline', 22, 700)
    c.text(24, 54, 'Solid while it plays, dashed while it waits, an outline while its track is with the Grid.', 14, fill='muted')
    y = [84]
    row = rows(c, y)

    def cl(big=False, foc=False, w=126, **k):
        look = {n: k.pop(n) for n in ('plays', 'grid', 'selected') if n in k}
        h = 70 if big else 44

        def f(x, top):
            clip(c, x, top, w, h, Clip('Wide', 1, 4, **k), 'Blue', w / 4, big, **look)
            if foc:
                focus(c, x, top, w, h)
        return f

    def all_clips(big):
        q = [('Stopped', cl(big)), ('Plays', cl(big, plays=True)), ('Its track is with the Grid', cl(big, grid=True)), ('Switched off', cl(big, state='off')), ('File missing', cl(big, state='missing')),
             ('Reversed', cl(big, reversed=True)), ('Selected', cl(big, selected=True)), ('Selected, plays', cl(big, selected=True, plays=True)), ('Keyboard focus', cl(big, True))]
        return q
    row('Clip in Build', 126, 44, all_clips(False), 34)
    row('Clip in Perform', 126, 70, all_clips(True), 34)
    row('What a clip shows', 126, 44, [('Audio', cl()), ('Notes', cl(notes=True)), ('Its loop comes round', cl(loop=1)), ('Fades', cl(fades=(1, 1.5)))], 34, down=False)

    def thin(w):
        return lambda x, top: clip(c, x, top, w, 44, Clip('Wide', 1, 4), 'Blue', w / 4)
    row('Narrow', 60, 44, [('60 points', thin(60)), ('24', thin(24)), ('3, the least', thin(3))], 24, x=700)

    class S:
        x0, hw, tx, x1, px, first = 0, 318, 0, 0, 24, 1
        big, rh = False, 48

        @staticmethod
        def lines(c, y, h):
            pass

    class P:
        selected = None

    def hd(foc=False, selected=False, grid=None, open_=False, **k):
        def f(x, top):
            S.x0 = x
            P.selected = 'Pad' if selected else None
            t = Track('Pad', 'Blue', -6.5, **dict(dict(kind='MIDI'), **k))
            head(c, S, top, t, Song({}, with_grid={'Pad': grid} if grid else {}, lanes={'Pad': []} if open_ else {}), P)
            if foc:
                focus(c, x + 4, top, 108, 24)
        return f
    row('Head of a row', 318, 48, [('With the Timeline', hd()), ('Selected', hd(selected=True)), ('With the Grid', hd(grid=('Stabs', None))), ('Waits to go back', hd(grid=('Stabs', '0.2.2')))], 34)
    row('Head of a row, more', 318, 48, [('With the Grid, nothing plays', hd(grid=('Nothing', None))), ('Lanes open', hd(open_=True)), ('Muted', hd(mute=True)), ('Keyboard focus', hd(True))], 34)

    def ln(state, **k):
        def f(x, top):
            S.x0, S.tx, S.x1 = x, x + 322, x + 700
            lane(c, S, top, 50, Lane('Cutoff', 'Filter', '1.84 kHz', [(3, .3, 0), (7, .8, 0), (12, .4, 0)], state, **k), Track('Pad', 'Blue'), Song({}, first=1))
        return f
    row('Lane', 700, 50, [('Counts', ln('')), ('Rests: its track is with the Grid', ln('rests'))], 34, down=True)
    row('Lane, more', 700, 50, [('Held by hand, until Release', ln('held', hand=.6)), ('A Range drives the control, the lane does nothing', ln('range', by='F1'))], 34)

    def rec(kind):
        def f(x, top):
            on = kind != 'off'
            c.box(x, top, 104 if on else 40, 36, 'stop all' if kind == 'on' else 'ground' if on else 'field', r=3, stroke='white' if on else 'edge', dash=[5, 4] if kind == 'waits' else None, sw=1.5, name='Record', edge=True)
            c.dot(x + 11, top + 9, 18, None, 'white' if on else 'ink', 2, 'Record ring')
            c.dot(x + 16, top + 14, 8, 'white' if on else 'ink', name='Record dot')
            if on:
                c.text(x + 37, top + 18, 'Records' if kind == 'on' else 'Waiting', 14, 600, 'white')
        return f

    def lp(on):
        def f(x, top):
            c.box(x, top + 4, 120, 16, 'ink' if on else 'bar', r=2, stroke=None if on else 'edge', name='Loop range', edge=True)
            c.box(x, top + 4, 5, 16, 'edge', name='Start')
            c.box(x + 115, top + 4, 5, 16, 'edge', name='End')
            c.text(x + 60, top + 12, 'Loop' if on else 'Loop off', 12, 600, 'ink on light' if on else 'muted', 'centre')
        return f

    def tmp(held):
        def f(x, top):
            c.text(x, top + 18, '132.00' if held else '124.00', 31, 700)
            if held:
                button(c, x + 100, top + 6, 62, 24, 'Release', on=True, name='Tempo Release')
            else:
                c.path(x + 100, top + 13, BENT, stroke='ink', sw=1.7, name='The Timeline drives it')
                c.text(x + 118, top + 24, 'BPM', 13, fill='muted')
        return f

    def ctl(kind):
        def f(x, top):
            c.text(x, top + 10, 'Cutoff', 13, fill='muted')
            c.path(x + 40, top + 5, BENT, stroke='ink', sw=1.7, name='Automated')
            if kind == 'held':
                button(c, x + 88, top + 5, 54, 24, 'Release', on=True, name='Cutoff Release')
            else:
                c.text(x + 142, top + 10, '1.84 kHz', 13, 600, align='right')
            w = 82 if kind == 'held' else 142
            slider(c, x, top + 25, w, .55)
            if kind == 'held':
                c.path(x + w * .3, top + 18, 'M0 0V14', stroke='ink', sw=2, dash=[3, 2], name='What the lane says')
        return f
    e = row('Record', 104, 36, [('Off', rec('off')), ('Until the transport runs', rec('waits')), ('Records', rec('on'))], 24, down=False)
    e = row('Loop range', 120, 36, [('Off', lp(False)), ('On', lp(True))], 24, x=e + 10, down=False)
    e = row('Tempo', 166, 36, [('The Timeline drives it', tmp(False)), ('Held', tmp(True))], 24, x=e + 10, down=False)
    row('Automated control', 142, 36, [('Its lane moves it', ctl('')), ('Held', ctl('held'))], 24, x=e + 10)
    c.root['height'] = c.h = y[0]
    c.root['width'] = c.w = 1500
    return c
