# SPDX-License-Identifier: AGPL-3.0-or-later
"""Recording: arming, Record and its menu, what grows, takes, transients and Slices,
Hardware Devices, the tuner, and the settings they need."""
import copy
import math

from kit import Canvas, text_width
from parts import arm, button, field, input_level, param, play_sign, record_sign, segments, slider, switch, tabs, warn_sign

TAKE_H = 34


# ---------------------------------------------------------------- the Projects
def armed(pr, **what):
    """The Project with inputs. what: a track -> dict(arm, coming, rec, takes)."""
    pr = copy.copy(pr)
    new = {}
    for t in pr.tracks:
        t = new[t.name] = copy.copy(t)
        t.members = []
        if t.kind != 'Group':
            t.arm = 'off' if t.kind != 'Audio' or t.inp else 'none'
        for k, v in what.get(t.name, {}).items():
            setattr(t, k, v)
        if t.group:
            new[t.group].members.append(t)
    pr.tracks = list(new.values())
    return pr


# ---------------------------------------------------------------- the transport
def buttons(c, x, rec, p):
    """Record with its words, its menu, and Keep what was played. Returns where Play goes."""
    kind, words = rec.get('kind', 'off'), rec.get('words')
    on, waits = kind == 'on', kind in ('waits', 'counts')
    w = 40 if not words else 44 + math.ceil(max(text_width(s, 13, 600) for s in words))
    c.box(x, 8, w, 36, 'stop all' if on else 'ground' if waits else 'field', r=[3, 0, 0, 3], stroke='white' if on or waits else 'edge', sw=1.5 if on or waits else 1, dash=[5, 4] if waits else None, name='Record', edge=True)
    fg = 'white' if on or waits else 'ink'
    if on:
        record_sign(c, x + 20, 26, 16, fg, True)
    else:
        record_sign(c, x + 20, 26, 18, fg)
    if words:
        for i, s in enumerate(words):
            c.text(x + 36, 26 if len(words) == 1 else 19 + i * 14, s, 13, 600, 'white')
    c.target(x, 8, w, 36, 'Record')
    x += w - 1
    c.box(x, 8, 24, 36, 'ink' if rec.get('menu') else 'field', r=[0, 3, 3, 0], stroke='edge', name='How Record works', edge='rtb')
    c.path(x + 8, 24, 'M0 0L4 4L8 0', stroke='ink on light' if rec.get('menu') else 'ink', sw=1.6, name='Menu')
    c.target(x, 8, 24, 36, 'How Record works')
    x += 28
    if rec.get('keep'):
        w = math.ceil(max(text_width('Keep', 13, 600), text_width(rec['keep'], 13))) + 14
        c.box(x, 8, w, 36, 'field', r=3, stroke='edge', name='Keep what was played', edge=True)
        c.text(x + w / 2, 19, 'Keep', 13, 600, align='centre')
        c.text(x + w / 2, 33, rec['keep'], 13, align='centre')
        c.target(x, 8, w, 36, 'Keep what was played')
        x += w + 4
    return x


def over(c, x, y, w, h, name, r=4):
    """A window or menu over what is drawn: what is below it is not measured any more."""
    c.flat = [e for e in c.flat if e['kind'] == 'box' and not e.get('edge') or e['box'][2] < x or e['box'][0] > x + w or e['box'][3] < y or e['box'][1] > y + h]
    c.targets = [t for t in c.targets if t[2] < x or t[0] > x + w or t[3] < y or t[1] > y + h]
    c.box(x - 4, y - 4, w + 8, h + 8, 'well', r=6, name='Shadow')
    a = c.area(name, x, y, w, h, 'panel', r=r)
    a.__enter__()
    c.box(x, y, w, h, None, r=r, stroke='ink', sw=1.5, name='Outline', edge=True)
    return a


def menu(c, p, pr):
    """What the arrow beside Record opens."""
    x, y, w, h = 172, 48, 288, 216
    a = over(c, x, y, w, h, 'How Record works')
    c.text(x + 14, y + 20, 'Record', 14, 600)
    c.text(x + w - 14, y + 20, '3 tracks are armed', 13, fill='muted', align='right')

    def line(yy, label, note):
        c.text(x + 14, yy + 12, label, 13, 600)
        if note:
            c.text(x + 14, yy + 31, note, 13, fill='muted')
    line(y + 40, 'Count-in', 'Bars, before it starts from standing')
    segments(c, x + w - 144, y + 38, ['Off', '1', '2', '4'], '2', 24, 13, [40, 30, 30, 30], 'Count-in')
    line(y + 84, 'Punch', 'Only inside the loop range')
    switch(c, x + w - 40, y + 96, True, 'Punch')
    c.target(x + 10, y + 84, w - 20, 34, 'Punch')
    line(y + 128, 'Add notes', 'To the clips there, on MIDI Tracks')
    switch(c, x + w - 40, y + 140, False, 'Add notes')
    c.target(x + 10, y + 128, w - 20, 34, 'Add notes')
    c.box(x, y + 174, w, 1, 'line', name='Line')
    button(c, x + 12, y + 182, 92, 26, 'Disarm all')
    a.__exit__()


# ---------------------------------------------------------------- the Timeline
def growing(c, x, y, w, h, q, colour, px, big):
    """A clip while it is recorded: a red head with a disc, open at the right."""
    from timeline import picture
    band = 28 if big else 17
    c.box(x, y, w, h, 'well', stroke='white', sw=1.5, name=q.name + ', recording', edge='tb')
    c.box(x + 1, y + 1, w - 2, band - 1, 'stop all', name='Records')
    c.target(x, y, w, h, q.name)
    with c.area(q.name + ' inside', x + 1, y + 1, w - 2, h - 2, clip=True):
        picture(c, x + 2, y + band + 2, w - 4, h - band - 5, q, px, 'track ' + colour)
        d = 12 if big else 9
        record_sign(c, x + 7 + d / 2, y + band / 2 + .5, d, 'white', True)
        room = w - 16 - d
        words = f'{q.bars:.0f} bars'
        size = 18 if big else 13
        if room > text_width(words, size, 600):
            c.text(x + 12 + d, y + band / 2 + .5, words, size, 600, 'white')
    for at in getattr(q, 'marks', ()):
        warn_sign(c, x + at * px - 5, y + h - 8, 11, name='A dropout')
        c.target(x + at * px - 12, y + h - 24, 24, 24, 'A dropout')


class Take:
    """used: parts of it that the track uses, in bars from its start."""

    def __init__(self, name, at, bars, used=(), notes=False, listen=False, broken=False):
        self.__dict__.update(locals())
        del self.__dict__['self']


def take_row(c, S, y, q, t, song):
    """One take row: its head at the left; the parts that the track uses are tinted."""
    from timeline import Clip, picture
    h = TAKE_H
    with c.area(q.name + ' head', S.x0, y, S.hw, h, 'bar'):
        c.box(S.x0, y, 4, h, 'track ' + t.colour, name='Colour')
        c.path(S.x0 + 12, y + 9, 'M0 0V8H6', stroke='muted', sw=1.4, name='Belongs to the row')
        r = S.x0 + S.hw - 8
        r -= 46
        button(c, r, y + 5, 46, 24, 'Use', name='Use ' + q.name)
        r -= 60
        button(c, r, y + 5, 56, 24, 'Listen', q.listen, name='Listen to ' + q.name)
        c.text(S.x0 + 26, y + h / 2, q.name, 13, 600, width=r - S.x0 - 34)
        c.target(S.x0 + 4, y, r - S.x0 - 8, h, q.name)
    with c.area(q.name, S.tx, y, S.x1 - S.tx, h, 'ground', clip=True):
        S.lines(c, y, h)
        x, w = S.X(q.at) + .5, q.bars * S.px - 1.5
        clip = Clip(q.name, q.at, q.bars, notes=q.notes)
        solid = q.listen
        c.box(x, y + 2, w, h - 4, 'track ' + t.colour if solid else 'ground', stroke='track ' + t.colour, dash=[4, 3] if q.broken else None, name=q.name, edge='tb')
        c.target(x, y + 2, w, h - 4, q.name)
        picture(c, x + 2, y + 6, w - 4, h - 12, clip, S.px, 'ink on light' if solid else 'edge')
        for a, b in q.used:
            ux, uw = x + a * S.px, min(w, (b - a) * S.px)
            c.box(ux, y + 2, uw, h - 4, 'track ' + t.colour if solid else 'tint ' + t.colour, stroke='track ' + t.colour, sw=1.5, name='In use')
            c.box(ux, y + 2, uw, 4, 'ink on light' if solid else 'track ' + t.colour, name='In use')
            with c.area('Part', ux, y + 2, uw, h - 4, clip=True):
                picture(c, x + 2, y + 6, w - 4, h - 12, clip, S.px, 'ink on light' if solid else 'track ' + t.colour)
        if song.selection and song.selection[0] == q.name:
            a, b = song.selection[1:]
            c.box(S.X(a), y, (b - a) * S.px, h, None, stroke='ink', sw=2, name='Time selection')


# ---------------------------------------------------------------- the Clip tab
MODES = ('Tape', 'Smooth', 'Slices')
HITS_AT = (0, .063, .125, .188, .22, .25, .313, .375, .44, .5, .563, .625, .69, .72, .75, .81, .875, .94)


def audio(mode, on_timeline=False, taken=False):
    """The Clip tab for sound, with its transients. taken: the clip is a recording."""
    from clips import panel, ruler, sound

    def f(c, x, y, W, H, pr, t, room):
        name, colour = ('Vox 4', 'Violet') if taken else ('Amen cut', 'Amber')
        X = panel(c, x, y, H, True, name, colour, on_timeline, mode)
        w = x + W - X
        with c.area('Waveform', X, y, w, H, 'panel', r=4, clip=True):
            bx = X + 12
            c.text(bx, y + 16, 'Anchor', 13, fill='muted')
            c.text(bx + 42, y + 16, '3 of 5, at 2.1.1', 13, 600)
            bx += 146
            for s in ('Add Anchor here', 'Set downbeat here', 'Delete Anchor'):
                bw = text_width(s, 13) + 14
                button(c, bx, y + 4, bw, 24, s)
                bx += bw + 5
            # the second line: what the transients are for
            yy, bx = y + 34, X + 12
            c.text(bx, yy + 12, 'Transients', 13, 600)
            c.text(bx + 64, yy + 12, 'Sensitivity', 13, fill='muted')
            slider(c, bx + 124, yy + 12, 60, .5)
            c.target(bx + 120, yy, 68, 24, 'Sensitivity')
            c.text(bx + 192, yy + 12, '50 %', 13, 600)
            bx += 232
            bw = text_width('Anchors on all', 13) + 14
            button(c, bx, yy, bw, 24, 'Anchors on all', name='Anchors at transients')
            bx += bw + 5
            button(c, bx, yy, 62, 24, 'Quantize')
            field(c, bx + 66, yy, 56, 24, '1/16', menu=True, name='Quantize to')
            field(c, bx + 126, yy, 48, 24, '100 %', name='Strength of Quantize')
            bx += 182
            words = 'Tempo: as recorded' if taken else 'Tempo from its transients'
            if X + w - 12 - bx > text_width(words, 13):
                c.text(X + w - 12, yy + 12, words, 13, fill='muted', align='right')
            ox, ow = X + 8, w - 16
            ruler(c, ox, y + 64, ow, 2, (0, 1))
            wy, wh = y + 110, H - 118
            c.box(ox, wy, ow, wh, 'well', name='Waveform')
            mid = wh / 2
            if mode == 'Slices':
                for k, q in enumerate(HITS_AT):
                    e = (HITS_AT + (1,))[k + 1]
                    chosen = k == 9
                    c.box(ox + ow * q + 1, wy + 14, ow * (e - q) - 2, wh - 14, 'field' if chosen else 'tint ' + colour, r=2, stroke='ink' if chosen else 'track ' + colour, sw=2 if chosen else 1, name=f'Slice {k + 1}')
                    if ow * (e - q) >= 24:  # narrower ones are reached with the keys, or larger zoom
                        c.target(ox + ow * q, wy + 14, ow * (e - q), wh - 14, f'Slice {k + 1}')
            d = ''
            n = int(ow / 3)
            for i in range(n):
                q = i / n
                a = max(.6, sound(q) * (wh / 2 - 18) * (.75 + .25 * math.sin(i * 2.3)))
                d += f'M{i * 3 + 1} {mid + 6 - a:.1f}V{mid + 6 + a:.1f}'
            c.path(ox, wy, d, stroke='track ' + colour, sw=2, name='Sound')
            for k, q in enumerate(HITS_AT):  # short marks along the top edge
                c.box(ox + ow * q, wy, 2, 9, 'ink', name=f'Transient {k + 1}')
            if mode != 'Slices':
                for i, q in enumerate((0, .25, .5, .755, .985)):
                    ax, on = ox + ow * q, i == 2
                    c.box(ax - .75, wy, 2.5 if on else 1.5, wh, 'ink' if on else 'muted', name='Anchor line')
                    c.path(ax - 7, wy, 'M0 0H14L7 11Z', 'ink' if on else 'panel', stroke='ink', sw=1.5, name='Anchor')
                    c.target(ax - 12, wy, 24, 24, f'Anchor {i + 1}')
            c.box(ox + ow * .27, wy, 2, wh, 'live', name='Playhead')
    return f


def controller(c, kx, y, w, ox, ow, vh):
    """Under the notes: velocities, a controller, or a curve of the clip."""
    c.text(kx, y + 13, 'Below', 13, fill='muted')
    segments(c, kx + 44, y + 1, ['Velocities', 'Controller', 'Curve'], 'Controller', 24, 13, name='What is below the notes')
    field(c, kx + 272, y + 1, 164, 24, 'Pitch bend', menu=True, name='Which controller')
    c.text(kx + 448, y + 13, '+2 semitones at 1.3.2', 13)
    y += 30
    c.box(ox, y, ow, vh, 'well', name='Controller ground')
    c.box(ox, y + vh / 2, ow, 1, 'line', name='Zero')
    P = [(0, .5), (.3, .5), (.36, .86), (.46, .9), (.5, .5), (.7, .5), (.74, .22), (.8, .5), (1, .5)]
    d = 'M' + 'L'.join(f'{ow * a:.1f} {4 + (vh - 8) * (1 - v):.1f}' for a, v in P)
    c.path(ox, y, d, stroke='track Blue', sw=2, name='Pitch bend')
    for a, v in P[1:-1]:
        X, Y = ox + ow * a, y + 4 + (vh - 8) * (1 - v)
        c.dot(X - 4, Y - 4, 8, 'track Blue', name='Point')
        c.target(X - 12, Y - 12, 24, 24, 'Point')
    c.text(ox - 6, y + 10, '+2', 12, fill='muted', align='right')
    c.text(ox - 6, y + vh - 10, '-2', 12, fill='muted', align='right')


# ---------------------------------------------------------------- Hardware Devices
def bar(c, x, cy, w, v, name):
    for k in (0, 1):
        c.box(x, cy - 5 + k * 6, w, 5, 'well', name=name)
        c.box(x, cy - 5 + k * 6, w * (v - .05 * k), 5, 'meter', name='Level')


def hardware(c, x, y, H, name, out, back, instrument=False, missing=False, outboard=None, mix=True):
    """Out at the left, back at the right, and how long it takes under them."""
    from devices import head
    w = 372
    with c.area(name, x, y, w, H, 'panel', r=4):
        head(c, x, y, w, name)
        cw = 166
        for k, (title, what) in enumerate((('Goes out', out), ('Comes back', back))):
            X = x + 12 + k * (cw + 16)
            c.text(X, y + 47, title, 14, 600)
            c.text(X + text_width(title, 14, 600) + 8, y + 47, 'notes' if instrument and not k else 'sound', 13, fill='muted')
            field(c, X, y + 58, cw, 24, what, menu=True, name=f'{name}: {title}')
            if instrument and not k:
                c.text(X, y + 101, 'Channel', 13, fill='muted')
                field(c, X + 54, y + 89, 60, 24, 'Ch 1', menu=True, name='Channel')
                c.box(X + cw - 14, y + 96, 11, 11, 'ink', r=2, name='Notes go out')
            else:
                if k and missing:
                    warn_sign(c, X, y + 100, 12)
                    c.text(X + 18, y + 100, 'Not there: passes through', 13, 600, 'warning')
                else:
                    bar(c, X, y + 100, cw, .66 if not k else .58, title + ' level')
        X, Y = x + 12, y + 116
        if instrument:
            c.text(X, Y + 13, 'Program', 13, fill='muted')
            field(c, X + 54, Y + 1, 60, 24, 'None', name='Program')
            param(c, X + cw + 16, Y, cw, ('Gain', '+3.0 dB', .66))
        else:
            param(c, X, Y, cw, ('Send', '0.0 dB', .6))
            param(c, X + cw + 16, Y, cw, ('Return', '+1.5 dB', .63))
        Y += 40
        c.box(x, Y - 2, w, 1, 'line', name='Line')
        if outboard:
            c.text(X, Y + 17, f'In time with the Outboard {outboard}.', 13)
            c.text(X, Y + 35, 'Its time counts, not this one.', 13, fill='muted')
        else:
            c.text(X, Y + 17, 'Time', 13, fill='muted')
            field(c, X + 34, Y + 5, 62, 24, '4.2 ms', name=name + ' Time')
            button(c, X + 102, Y + 5, 64, 24, 'Measure', name='Measure ' + name)
            c.text(X, Y + 43, 'Leaves 14.9 ms early, to be back in time', 13, fill='muted')
        if not instrument:
            param(c, X + cw + 16, Y, cw, ('Mix', '100 %', 1))
    return x + w + 6


def hardware_chain(c, x, y, W, H, pr, t, room):
    from devices import chain_strip, folded, notes_card
    chain_strip(c, room, ['Synth outside', 'Filter', 'Tape', 'Spring', 'Reverb'], (0, 4))
    x = notes_card(c, x, y, H, out='No port')
    x = hardware(c, x, y, H, 'Synth outside', 'USB MIDI 1', 'In 5 6', instrument=True)
    x = folded(c, x, y, H, 'Filter')
    x = hardware(c, x, y, H, 'Tape', 'Out 7 8', 'In 7 8')
    x = hardware(c, x, y, H, 'Spring', 'Out 9', 'In 8', missing=True, outboard='Rack')
    if x < room[2]:
        folded(c, x, y, H, 'Reverb')


# ---------------------------------------------------------------- windows of their own
def window(c, x, y, w, h, title):
    a = c.area(title, x, y, w, h, 'ground', r=4)
    a.__enter__()
    c.box(x, y, w, 36, 'bar', name='Title ground')
    c.text(x + 14, y + 18, title, 16, 600)
    return a


def needle(c, x, y, w, cents, span=50):
    """How far off: the middle is right; the ends say how far they are."""
    c.box(x, y, w, 26, 'well', stroke='edge', name='How far off', edge=True)
    c.box(x + w * (.5 - 20 / span / 2), y + 1, w * 20 / span, 24, 'field', name='Near enough')
    for k in range(1, 10):
        c.box(x + w * k / 10, y + (5 if k == 5 else 16), 1, 20 if k == 5 else 9, 'muted', name='Mark')
    X = x + w * (.5 + cents / span / 2)
    c.box(X - 3, y - 6, 6, 38, 'live', r=2, name='The oscillator', edge=True)
    c.text(x, y + 42, f'-{span}', 13, fill='muted')
    c.text(x + w / 2, y + 42, '0', 13, 600, align='centre')
    c.text(x + w, y + 42, f'+{span} cents', 13, fill='muted', align='right')


POINTS = [(0, -22, -.3), (1, -17, .2), (2, -11, .1), (3, -7, -.2), (4, -3, .3), (5, 0, 0), (6, 2, .1), (7, 6, -.4), (8, 11, .2), (9, 18, None), (10, None, None), (11, None, None), (12, None, None)]


def table_curve(c, x, y, w, h, upto):
    """The pitch table: the voltage that was added for each note."""
    c.box(x, y, w, h, 'well', name='Pitch table')
    c.box(x, y + h / 2, w, 1, 'line', name='Zero')
    X = lambda i: x + 14 + (w - 28) * i / 12
    Y = lambda v: y + h / 2 + v / 34 * (h / 2 - 6)
    full = [-22, -17, -11, -7, -3, 0, 2, 6, 11, 18, 21, 25, 28]
    d = 'M' + 'L'.join(f'{X(i) - x:.1f} {Y(full[i]) - y:.1f}' for i in range(upto))
    c.path(x, y, d, stroke='ink', sw=2, name='Correction')
    for i in range(13):
        if i < upto:
            c.dot(X(i) - 4, Y(full[i]) - 4, 8, 'ink', name='Measured')
        elif i == upto:
            c.dot(X(i) - 5, y + h / 2 - 5, 10, 'live', name='Now')
        else:
            c.dot(X(i) - 3, y + h / 2 - 3, 6, None, 'edge', 1.5, 'To come')
    for i, s in ((0, 'C1'), (4, 'C2'), (8, 'C3'), (12, 'C4')):
        c.text(X(i), y + h + 11, s, 13, fill='muted', align='centre')


def tuner():
    c = Canvas('recording-12-tuner', 1632, 612, 'well')
    c.text(24, 28, 'The tuner', 22, 700)
    c.text(124, 30, 'A window that stays above the main one. Space or Return always presses the bright button.', 14, fill='muted')
    W, H = 384, 510
    steps = ['By hand', 'Measures', 'Done']

    def top(x, title, step):
        c.text(x, 62, title, 14, 600)
        a = window(c, x, 78, W, H, 'Tune voices')
        xx = x + 14
        for i, s in enumerate(steps):
            on = i == step
            c.dot(xx, 126, 18, 'ink' if on else None, None if on else 'edge', 1.5, s)
            c.text(xx + 9, 135.5, str(i + 1), 12, 700, 'ink on light' if on else 'muted', 'centre')
            t = c.text(xx + 24, 135.5, s, 13, 600 if on else 400, 'ink' if on else 'muted')
            xx += t + 42
        return a

    def foot(x, bright, *others):
        r = x + W - 14
        w = max(96, text_width(bright, 15, 600) + 28)
        button(c, r - w, 78 + H - 48, w, 34, bright, on=True, size=15)
        X = x + 14
        for s in others:
            ow = text_width(s, 14) + 24
            button(c, X, 78 + H - 48, ow, 34, s, size=14)
            X += ow + 8
    # 1: by hand
    x = 24
    a = top(x, 'Turn the oscillator until it is right', 0)
    c.text(x + 14, 170, 'Voices', 13, fill='muted')
    for i in range(3):
        button(c, x + 60 + i * 40, 158, 34, 24, str(i + 1), on=i < 2, name=f'Voice {i + 1}')
    c.text(x + 200, 170, 'Heard on', 13, fill='muted')
    field(c, x + 256, 158, W - 270, 24, 'In 2', menu=True, name='Heard on')
    c.text(x + W / 2, 246, '+32', 96, 700, align='centre', name='Cents')
    c.text(x + W / 2, 312, 'cents too high', 20, 600, align='centre')
    needle(c, x + 24, 346, W - 48, 32)
    c.text(x + 24, 424, 'Voice 1 is at 0 V', 15, 600)
    c.text(x + W - 24, 424, 'C2, 66.6 Hz', 15, 600, align='right')
    c.text(x + 24, 448, 'It should be C2, 65.41 Hz. Within 20 cents will do.', 13, fill='muted')
    c.text(x + 24, 476, 'From', 13, fill='muted')
    field(c, x + 58, 464, 54, 24, 'C1', name='Lowest note')
    c.text(x + 122, 476, 'to', 13, fill='muted')
    field(c, x + 140, 464, 54, 24, 'C4', name='Highest note')
    field(c, x + 206, 464, W - 230, 24, 'Every 3 semitones', menu=True, name='How many notes')
    foot(x, 'Go on', 'Cancel')
    a.__exit__()
    # 2: it measures
    x += W + 16
    a = top(x, 'It measures by itself', 1)
    c.text(x + 14, 170, 'Voice 1 of 2', 15, 600)
    c.text(x + W - 14, 170, 'Note 10 of 13', 15, 600, align='right')
    c.box(x + 14, 186, W - 28, 10, 'well', stroke='edge', name='Progress ground', edge=True)
    c.box(x + 14, 186, (W - 28) * 9 / 26, 10, 'ink', name='Progress')
    c.text(x + W / 2, 256, 'D#3', 84, 700, align='centre', name='Note')
    c.text(x + W / 2, 314, '1.8 cents off, was 18', 20, 600, align='centre')
    c.text(x + 24, 350, 'What is put right, for each note', 13, fill='muted')
    table_curve(c, x + 24, 362, W - 48, 118, 9)
    foot(x, 'Stop', )
    a.__exit__()
    # 3: something is wrong
    x += W + 16
    a = top(x, 'It cannot go on', 1)
    c.text(x + 14, 170, 'Voice 1 of 2', 15, 600)
    c.text(x + W - 14, 170, 'Note 10 of 13', 15, 600, align='right')
    c.box(x + 14, 186, W - 28, 10, 'well', stroke='edge', name='Progress ground', edge=True)
    c.box(x + 14, 186, (W - 28) * 9 / 26, 10, 'warning', name='Progress')
    c.text(x + W / 2, 256, 'D#3', 84, 700, align='centre', name='Note')
    c.box(x + 24, 304, W - 48, 74, None, r=3, stroke='warning', name='What is wrong', edge=True)
    warn_sign(c, x + 36, 328, 16)
    c.text(x + 62, 328, 'The pitch is not steady', 18, 600)
    c.text(x + 36, 358, 'Is vibrato or a filter on? It moves by 14 cents.', 14)
    c.text(x + 24, 404, 'The nine notes before it are kept until you stop.', 13, fill='muted')
    foot(x, 'Try again', 'Stop', 'Skip this note')
    a.__exit__()
    # 4: done
    x += W + 16
    a = top(x, 'Done', 2)
    c.text(x + W / 2, 206, '0.8', 84, 700, align='centre', name='Largest error')
    c.text(x + W / 2, 264, 'cents is the largest error left', 20, 600, align='centre')
    table_curve(c, x + 24, 296, W - 48, 118, 13)
    c.text(x + 24, 458, 'Name', 13, fill='muted')
    field(c, x + 64, 446, W - 88, 26, 'Oscillator left', name='Name of the table')
    c.text(x + 24, 490, 'Voice 2 went from 41 cents to 1.1. Both tables are kept.', 13, fill='muted')
    foot(x, 'Keep', 'Cancel', 'Check')
    a.__exit__()
    return c


def settings():
    c = Canvas('recording-13-audio-settings', 1560, 760, 'well')
    c.text(24, 28, 'The audio settings, what is new', 22, 700)
    x, y, w = 24, 56, 820
    a = c.area('Settings', x, y, w, 680, 'ground', r=4)
    a.__enter__()
    c.box(x, y, w, 40, 'bar', name='Tabs ground')
    tabs(c, x + 8, y + 12, ['Audio', 'MIDI', 'Plugins', 'General'], 'Audio', 28, 14)
    X = x + 18

    def title(yy, s, note=None):
        t = c.text(X, yy, s, 17, 600)
        if note:
            c.text(X + t + 12, yy + 1, note, 13, fill='muted')
    title(y + 68, 'Inputs')
    field(c, X + 100, y + 56, 104, 24, '8 channels', menu=True, name='Input channels')
    c.text(X + 262, y + 68, 'Level', 13, fill='muted')
    c.text(X + 468, y + 68, 'Pair', 13, fill='muted')
    c.text(X + 574, y + 68, 'Outboard', 13, fill='muted')
    rows = [('Microphone', .55, False, 'None'), ('Oscillator', .3, False, 'None'), ('Field L', .72, True, 'None'), ('Field R', .68, None, 'None'), ('Rack L', .8, True, 'Rack'), ('Rack R', 1.1, None, 'Rack')]
    for i, (n, v, pair, ob) in enumerate(rows):
        yy = y + 90 + i * 30
        c.text(X + 2, yy + 12, str(i + 1), 13, 600, 'muted')
        field(c, X + 20, yy, 226, 24, n, name=f'Name of input {i + 1}')
        c.box(X + 262, yy + 7, 160, 10, 'well', name='Level ground')
        c.box(X + 262, yy + 7, 160 * min(1, v), 10, 'meter', name='Level')
        if v > 1:
            c.box(X + 428, yy, 30, 24, 'warning', r=3, name='It clipped', edge=True)
            warn_sign(c, X + 437, yy + 11.5, 12, 'ink on light')
            c.target(X + 428, yy, 30, 24, 'It clipped: click to clear')
        if pair is not None:
            switch(c, X + 468, yy + 12, pair, f'Pair {i + 1} and {i + 2}')
            c.target(X + 464, yy, 34, 24, f'Pair {i + 1} and {i + 2}')
            c.text(X + 502, yy + 12, f'{i + 1} + {i + 2}', 13)
        c.text(X + 574, yy + 12, ob, 13, 600 if ob != 'None' else 400, 'ink' if ob != 'None' else 'muted')
    yy = y + 292
    c.box(X, yy - 8, w - 36, 1, 'line', name='Line')
    title(yy + 14, 'Round trip', 'from an output, through a cable, to an input')
    c.text(X, yy + 46, '10.7 ms', 20, 700)
    c.text(X + 78, yy + 46, '513 samples. The device says 10.0 ms, and you measured 0.7 ms more.', 13)
    c.text(X, yy + 78, 'Correction', 13, fill='muted')
    field(c, X + 66, yy + 66, 74, 24, '+0.7 ms', name='Correction')
    button(c, X + 148, yy + 66, 142, 24, 'Measure round trip...')
    yy = y + 402
    c.box(X, yy - 8, w - 36, 1, 'line', name='Line')
    title(yy + 14, 'Outboards', 'gear that Evenflow plays and hears')
    button(c, X + w - 130, yy + 2, 94, 24, '+ Outboard')
    for i, (n, o, inp, tm, on, ms) in enumerate((('Rack', 'CV 1 to 6, Clock', 'Rack', '0.0 ms', True, 'leaves 10.7 ms early'), ('Synth outside', 'USB MIDI 1', 'Keys in', '4.2 ms', True, 'leaves 14.9 ms early'))):
        yb = yy + 38 + i * 36
        c.box(X, yb - 3, w - 36, 32, 'panel', r=3, name=n)
        field(c, X + 6, yb + 1, 120, 24, n, name='Name of the Outboard')
        field(c, X + 132, yb + 1, 138, 24, o, menu=True, name=n + ' outputs')
        field(c, X + 276, yb + 1, 92, 24, inp, menu=True, name=n + ' inputs')
        c.text(X + 380, yb + 13, 'In time', 13, fill='muted')
        switch(c, X + 424, yb + 13, on, n + ' in time')
        c.target(X + 376, yb + 1, 80, 24, n + ' in time')
        field(c, X + 466, yb + 1, 62, 24, tm, name=n + ' own time')
        button(c, X + 534, yb + 1, 64, 24, 'Measure', name='Measure ' + n)
        c.text(X + 608, yb + 13, ms, 13, fill='muted', width=138)
        c.path(X + w - 57, yb + 9, 'M0 0L8 8M8 0L0 8', stroke='ink', sw=1.6, name='Remove')
        c.target(X + w - 66, yb + 1, 26, 24, 'Remove ' + n)
    yy = y + 522
    c.box(X, yy - 8, w - 36, 1, 'line', name='Line')
    title(yy + 14, 'Memory and disk')
    c.text(X, yy + 48, 'Keep what was played', 13)
    field(c, X + 210, yy + 36, 110, 24, '5 minutes', menu=True, name='Keep what was played')
    c.text(X + 332, yy + 48, '23 MB a minute for each armed stereo input', 13, fill='muted')
    c.text(X, yy + 80, 'Play from the disk what is longer than', 13)
    field(c, X + 210, yy + 68, 110, 24, '60 s', menu=True, name='Play from the disk')
    c.text(X + 332, yy + 80, 'Shorter files are held in memory. It sounds the same.', 13, fill='muted')
    c.text(X, yy + 118, 'Input names, pairs, Outboards and corrections belong to this computer, not to the Project.', 13, fill='muted')
    a.__exit__()
    # measuring the round trip
    x, w = 868, 330
    for k, (t, rows, bright, other) in enumerate((
            ('Before', None, 'Send the sound', 'Cancel'),
            ('Found', [('The device says', '10.0 ms, 480 samples'), ('Measured, three times', '10.7 ms, 513 samples'), ('Difference', '+0.7 ms, 33 samples')], 'Use this', 'Cancel'),
            ('Nothing came back', None, 'Try again', 'Cancel'))):
        X, Y = x + (k % 2) * (w + 14), 78 + (k // 2) * 336
        c.text(X, Y - 14, t, 14, 600)
        a = window(c, X, Y, w, 296, 'Measure round trip')
        if k == 0:
            c.text(X + 14, Y + 60, 'Join the two with a cable.', 14, 600)
            c.text(X + 14, Y + 94, 'Out of', 13, fill='muted')
            field(c, X + 64, Y + 82, w - 78, 24, 'Out 8', menu=True, name='Out of')
            c.text(X + 14, Y + 126, 'into', 13, fill='muted')
            field(c, X + 64, Y + 114, w - 78, 24, 'In 8', menu=True, name='Into')
            for i, s in enumerate(('A short sound at -12 dBFS, three times.', 'It leaves only by this output, so take care', 'that no loudspeaker is on it.')):
                c.text(X + 14, Y + 166 + i * 20, s, 13)
        elif rows:
            for i, (n, v) in enumerate(rows):
                c.text(X + 14, Y + 64 + i * 32, n, 13, fill='muted')
                c.text(X + w - 14, Y + 64 + i * 32, v, 14, 600, align='right')
            for i, s in enumerate(('Use this adds 0.7 ms to what the device says,', 'at 48 kHz and 128 frames.')):
                c.text(X + 14, Y + 172 + i * 20, s, 13)
        else:
            warn_sign(c, X + 14, Y + 60, 16)
            c.text(X + 40, Y + 60, 'Nothing came back in 2 s', 16, 600)
            for i, s in enumerate(('Is the cable in Out 8 and In 8?', 'Is the input turned up?', 'Nothing was changed.')):
                c.text(X + 14, Y + 98 + i * 22, s, 13)
        bw = text_width(bright, 14, 600) + 26
        button(c, X + w - 14 - bw, Y + 248, bw, 32, bright, on=True, size=14)
        button(c, X + 14, Y + 248, 78, 32, other, size=14)
        a.__exit__()
    return c


def files():
    c = Canvas('recording-14-export-and-files', 1560, 480, 'well')
    c.text(24, 28, 'Export with hardware, and the files of recordings', 22, 700)
    x, w = 24, 488
    for k, t in enumerate(('Export, when something in it comes from hardware', 'Remove unused files', 'After a crash')):
        c.text(x + k * 512, 62, t, 14, 600)
    a = window(c, x, 78, w, 380, 'Export')
    c.text(x + 14, 138, 'Hardware', 13, fill='muted')
    c.text(x + 118, 138, 'In real time', 13, 600)
    switch(c, x + 196, 138, True, 'In real time')
    c.target(x + 114, 126, 112, 24, 'In real time')
    c.text(x + 118, 164, 'Plays the range once, 3:26. You can listen.', 13)
    c.text(x + 118, 184, 'Synth outside and Tape are recorded with it.', 13, fill='muted')
    c.text(x + 14, 218, 'Tail', 13, fill='muted')
    field(c, x + 118, 206, 92, 24, '5 s', name='Tail')
    c.box(x + 14, 246, w - 28, 74, None, r=3, stroke='edge', name='Switched off')
    c.text(x + 26, 266, 'With it off', 13, 600)
    c.text(x + 26, 286, '12 times faster, without Synth outside and Tape:', 13)
    c.text(x + 26, 305, 'Keys has no sound then, and Vox is without its tape.', 13)
    button(c, x + w - 206, 408, 92, 32, 'Cancel', size=14)
    button(c, x + w - 110, 408, 96, 32, 'Export', on=True, size=14)
    a.__exit__()
    x += 512
    a = window(c, x, 78, w, 380, 'Remove unused files')
    c.text(x + 14, 138, 'Nothing uses these: no clip, no take, and no undo step.', 13)
    c.box(x + 14, 154, w - 28, 160, 'well', r=3, name='Files')
    for i, (n, ln, s, on) in enumerate((('Vox 1.wav', '4:12', '97 MB', True), ('Vox 2.wav', '3:58', '92 MB', True), ('Field 1.wav', '31:07', '717 MB', False), ('Rain old.wav', '0:42', '12 MB', True), ('Keys in 4.wav', '1:20', '31 MB', True))):
        cy = 174 + i * 30
        switch(c, x + 24, cy, on, n)
        c.target(x + 20, cy - 12, 34, 24, n)
        c.text(x + 62, cy, n, 13, 600 if on else 400)
        c.text(x + 250, cy, ln, 13, fill='muted', align='right')
        c.text(x + 330, cy, s, 13, align='right')
        button(c, x + w - 92, cy - 12, 64, 24, 'Listen', name='Listen to ' + n)
    c.text(x + 14, 338, '4 files, 232 MB, go to the trash of the system.', 14, 600)
    button(c, x + w - 226, 408, 92, 32, 'Cancel', size=14)
    button(c, x + w - 130, 408, 116, 32, 'Remove 4', on=True, size=14)
    a.__exit__()
    x += 512
    a = window(c, x, 78, w, 380, 'Recordings found')
    c.text(x + 14, 138, 'Evenflow ended while it recorded. Nothing of this is lost:', 13)
    c.box(x + 14, 154, w - 28, 70, 'well', r=3, name='Files')
    for i, (n, ln, at) in enumerate((('Vox 4.wav', '12:31', 'at bar 33'), ('Keys in 5.wav', '12:31', 'at bar 33'))):
        cy = 174 + i * 30
        c.text(x + 24, cy, n, 13, 600)
        c.text(x + 210, cy, ln, 13, align='right')
        c.text(x + 226, cy, at, 13, fill='muted')
        button(c, x + w - 92, cy - 12, 64, 24, 'Listen', name='Listen to ' + n)
    c.text(x + 14, 250, 'They can go on tracks of their own, where they were played.', 13)
    c.text(x + 14, 270, 'Left where they are, they stay in the folder of the Project.', 13, fill='muted')
    button(c, x + 14, 408, 96, 32, 'Leave them', size=14)
    button(c, x + w - 170, 408, 156, 32, 'Put them on tracks', on=True, size=14)
    a.__exit__()
    return c


# ---------------------------------------------------------------- every state
def every_state():
    from parts import slot, strip
    from perform import focus
    from projects import Track
    from states import rows
    from timeline import Clip, Song, head
    c = Canvas('recording-15-every-state', 1500, 1500)
    c.grey = 'recording-16-every-state-in-grey.png'
    c.text(24, 28, 'Every state of recording', 22, 700)
    c.text(24, 54, 'Red with a white line and a disc: it records now. A ring with a dot: it can, or will. Dashed: it waits.', 14, fill='muted')
    y = [84]
    row = rows(c, y)

    def rec(**k):
        return lambda x, top: buttons(_At(c, top - 8), x, k, None)
    row('Record', 148, 36, [('Off', rec()), ('Something is armed', rec(keep='5 min')), ('Until the transport runs', rec(kind='waits', words=('Waiting',))), ('Counts in', rec(kind='counts', words=('Count-in', '2'))),
                            ('Records inputs', rec(kind='on', words=('Recording', '3 tracks'))), ('Nothing is armed', rec(kind='on', words=('Performance',))), ('Its menu is open', rec(menu=True))], 24)

    def ar(state, s=24, foc=False):
        def f(x, top):
            arm(c, x, top, s, s, state, 'Pad')
            if foc:
                focus(c, x, top, s, s)
        return f
    q = [('off', 'Not armed'), ('armed', 'Armed'), ('records', 'Records'), ('none', 'Has no input'), ('missing', 'Input is not there')]
    e = row('Arm', 24, 24, [(n, ar(s)) for s, n in q] + [('Focus', ar('off', foc=True))], 44, down=False)
    e = row('Arm in Perform', 32, 32, [(n, ar(s, 32)) for s, n in q], 40, x=e + 10, down=False)

    def lv(v, kind='Audio'):
        def f(x, top):
            t = Track('Pad', 'Blue', kind=kind)
            t.coming = v
            input_level(c, x, top, 32, t)
        return f
    row('What comes in', 12, 32, [('Silent', lv(0)), ('Sound', lv(.6)), ('Clipped', lv(1.2)), ('Notes', lv(.7, 'MIDI'))], 48, x=e + 10)

    def sl(w, h, big, sel=False, foc=False, clip='', **k):
        r = k.pop('rec', None)

        def f(x, top):
            t = Track('Pad', 'Blue', clips=[clip], **k)
            t.rec = {0: r} if r else {}
            slot(c, x, top, w, h, t, 0, sel, big)
            if foc:
                focus(c, x, top, w, h)
        return f

    def slots(w, h, big):
        two = lambda a, b: (a, b) if big else (a,)
        return [('Its track is not armed', sl(w, h, big)), ('Can record', sl(w, h, big, rec=('ready', None, 0))), ('Waits for the bar', sl(w, h, big, rec=('waits', ('0.2.2',), 0))),
                ('Records, open end', sl(w, h, big, rec=('records', two('3 bars', 'open end'), 0))), ('Records, 8 bars', sl(w, h, big, rec=('records', two('3 of 8', '5 left'), 3 / 8))),
                ('Ends at the bar', sl(w, h, big, rec=('ends', two('Ends 0.2.2', '7 bars'), 0))), ('A MIDI clip: can add notes', sl(w, h, big, clip='Wide', playing=(0, .4), rec=('add', None, 0))),
                ('Adds notes', sl(w, h, big, clip='Wide', playing=(0, .4), rec=('adds', None, 0))), ('Selected', sl(w, h, big, True, rec=('ready', None, 0))), ('Keyboard focus', sl(w, h, big, foc=True, rec=('ready', None, 0)))]
    row('Slot in Build', 100, 24, slots(100, 24, False), 40)
    row('Slot in Perform', 126, 42, slots(126, 42, True), 18)

    class S:
        x0, hw, tx, x1, px, first = 0, 362, 0, 0, 24, 1
        big, rh = False, 48

        @staticmethod
        def lines(c, y, h):
            pass

        @staticmethod
        def X(bar):
            return S.tx + (bar - 1) * S.px

    class P:
        selected = None

    def hd(state, coming=.6, grid=None, takes=0, open_=False):
        def f(x, top):
            S.x0 = x
            t = Track('Vox', 'Violet', -4)
            t.arm, t.coming, t.takes = state, coming, takes
            head(c, S, top, t, Song({}, with_grid={'Vox': grid} if grid else {}, takes={'Vox': []} if open_ else {}, record={}), P)
        return f
    row('Head of a row', 362, 48, [('Not armed', hd('off', 0)), ('Armed', hd('armed')), ('Records', hd('records')), ('Has no input', hd('none', 0))], 6)
    row('Head of a row, more', 362, 48, [('Armed, with the Grid', hd('armed', grid=('Hook', None))), ('Has takes', hd('off', 0, takes=5)), ('Its takes are open', hd('off', 0, takes=5, open_=True)), ('Input is not there', hd('missing', 0))], 6)

    def cl(big, marks=(), notes=False):
        def f(x, top):
            q = Clip('Vox 3', 1, 6, notes=notes, state='records')
            q.marks = marks
            growing(c, x, top, 200, 70 if big else 44, q, 'Violet', 33, big)
        return f
    e = row('Clip that is recorded', 200, 70, [('Sound', cl(False)), ('Notes', cl(False, notes=True)), ('With a dropout', cl(False, (3.4,))), ('In Perform', cl(True))], 24, down=False)

    def st(state, coming=.6):
        def f(x, top):
            t = Track('Vox', 'Violet', -6.5, playing=(0, .5))
            t.arm, t.coming = state, coming
            strip(c, x, top, 94, 112, t, [])
        return f
    row('Strip', 94, 112, [('Not armed', st('off', 0)), ('Armed', st('armed')), ('Records', st('records')), ('No input', st('none', 0))], 24, x=e + 20)

    def tk(sel=False, **k):
        def f(x, top):
            S.x0, S.tx, S.x1 = x, x + 366, x + 700
            take_row(c, S, top, Take('Take 4', 2, 11, **k), Track('Vox', 'Violet'), Song({}, first=1, selection=('Take 4', 5, 9) if sel else None))
        return f
    row('Take row', 700, TAKE_H, [('None of it is used', tk()), ('A part is used', tk(used=((3, 7),)))], 24)
    row('Take row, more', 700, TAKE_H, [('Listen is on', tk(used=((3, 7),), listen=True)), ('Broken off, and a part is selected', tk(sel=True, broken=True))], 24)
    c.root['height'] = c.h = y[0]
    return c


class _At:
    """A Canvas moved down: what is drawn at the top of the window goes to its place on the sheet."""

    def __init__(self, c, dy):
        self.c, self.dy = c, dy

    def __getattr__(self, name):
        f = getattr(self.c, name)

        def moved(x, y, *a, **k):
            return f(x, y + self.dy, *a, **k)
        return moved if name in ('box', 'dot', 'path', 'text', 'target') else f


# ---------------------------------------------------------------- the pictures
def pictures(add, small):
    import clips
    from timeline import Clip, song

    ON = dict(kind='on', words=('Recording', '3 tracks'), keep='5 min', disk='52 min left')
    three = armed(small, Keys=dict(arm='records', coming=.7), Vox=dict(arm='records', coming=.55, takes=4), Field=dict(arm='records', coming=1.1), Pad=dict(takes=2))

    def recorded(**k):
        s = song(record=k.pop('record', ON), **dict(dict(now=39.4, with_grid={'Breaks': ('Amen cut', None)}, top=4), **k))
        for name, notes in (('Keys', True), ('Vox', False), ('Field', False)):
            q = Clip(name + ' 3', 33, s.now - 33, notes=notes, state='records')
            q.marks = (3.2,) if name == 'Field' else ()
            s.clips[name] = [r for r in s.clips[name] if r.at + r.bars <= 33] + [q]
        return s
    late = copy.copy(three)
    late.problems = [('A dropout in Field', 'at bar 36.1, 3 ms. The recording lies right after it')] + small.problems
    late.position = '39.2.3'
    add('recording-1-timeline-1440x800', 1440, 800, late, song=recorded())

    ready = armed(small, Keys=dict(arm='armed', coming=.7), Vox=dict(arm='armed', coming=.55, takes=4), Field=dict(arm='armed', coming=.4), Pad=dict(takes=2))
    add('recording-2-record-menu-1440x800', 1440, 800, ready, after=menu, song=song(record=dict(menu=True, keep='5 min'), punch=True, loop=(37, 45), top=3))

    chosen = armed(small, Vox=dict(arm='armed', coming=.1, takes=5), Pad=dict(takes=2))
    chosen.position = '35.1.2'
    s = song(record=dict(keep='5 min'), top=7, now=35.1, loops=True, loop=(33, 41), with_grid={}, selection=('Take 3', 37, 39),
             takes={'Vox': [Take('Take 5', 33, 5, broken=True), Take('Take 4', 33, 8, used=((4, 8),)), Take('Take 3', 33, 8), Take('Take 2', 33, 8, used=((0, 2.5),)), Take('Take 1, the soft one', 33, 8, used=((2.5, 4),))]})
    s.clips['Vox'] = [Clip('Vox 2', 33, 2.5, fades=(0, .15)), Clip('Vox 1', 35.5, 1.5, fades=(.15, .15)), Clip('Vox 4', 37, 4, fades=(.15, 0)), Clip('Hook', 45, 6)]
    closed = copy.copy(s)
    closed.takes, closed.selection, closed.selected = {}, None, ('Vox', 2)
    add('recording-3-takes-1440x800', 1440, 800, chosen, lower_h=252, song=s)

    in_slots = armed(small, Keys=dict(arm='armed', coming=.7, playing=(4, .4), rec={4: ('adds', None, 0), 1: ('add', None, 0), 3: ('add', None, 0), 5: ('add', None, 0), 7: ('add', None, 0), **{i: ('ready', None, 0) for i in (0, 2, 6, 8, 9)}}),
                     Vox=dict(arm='records', coming=.55, waiting=None, playing=None, rec={4: ('records', ('3 of 8', '5 left'), 3 / 8), **{i: ('ready', None, 0) for i in (0, 2, 6, 8, 9)}}, clips=['', 'Verse 1', '', 'Hook', '', 'Verse 2', '', 'Hook'] + [''] * 22),
                     Field=dict(arm='armed', coming=.4, mute=False, rec={3: ('waits', ('0.2.2',), 0), **{i: ('ready', None, 0) for i in (2, 4, 7, 9)}}))
    in_slots.next = ('0.2.2', 'Field', '', 'records', '34')
    grid = song(show='Grid', record=dict(keep='5 min'), with_grid={n: ('', None) for n in ('Breaks', 'Pad', 'Keys', 'Vox', 'Field')})
    add('recording-4-grid-1440x800', 1440, 800, in_slots, song=grid)
    add('recording-5-perform-1440x800', 1440, 800, in_slots, perform=True, first=3, song=grid)
    add('recording-6-perform-timeline-1440x800', 1440, 800, late, perform=True, lower_h=92, song=recorded(top=5))
    add('recording-7-smallest-1280x720', 1280, 720, late, song=recorded(bars=24, first=21, top=5))
    add('recording-8-transients-1440x800', 1440, 800, chosen, lower_h=344, tab='Clip', select='Vox', content=audio('Smooth', True, True), title=('Vox 4', 'on the Timeline', 'Violet'), add=None, song=closed)
    add('recording-9-slices-1440x800', 1440, 800, chosen, lower_h=344, tab='Clip', select='Breaks', content=audio('Slices'), title=('Amen cut', 'Audio clip', 'Amber'), add=None, song=song(show='Grid', record=dict(keep='5 min'), with_grid={'Breaks': ('Amen cut', None)}))
    add('recording-10-controller-1440x800', 1440, 800, chosen, lower_h=398, tab='Clip', select='Keys', content=lambda *a: clips.notes(*a, under=controller), title=('Stabs', 'MIDI clip', 'Blue'), add=None, song=song(show='Grid', record=dict(keep='5 min')))
    add('recording-11-hardware-devices-1440x800', 1440, 800, chosen, select='Keys', content=hardware_chain, song=song(record=dict(keep='5 min'), top=2))
