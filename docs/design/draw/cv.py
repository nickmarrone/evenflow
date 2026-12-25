# SPDX-License-Identifier: AGPL-3.0-or-later
"""The CV tab: modules as cards with cables between them, a module opened, the Scope (TOOL-32 to TOOL-65)."""
import copy
import math

from devices import curve, more
from kit import Canvas, text_width
from parts import button, chip, field, hatch, segments, slider, switch, tabs, warn_sign, wave

TABS = ['Chain', 'CV', 'Clip', 'Scene']
KIND = {'L': 'LFO', 'E': 'Envelope', 'Q': 'Sequencer', 'F': 'Follower', 'R': 'Random', 'M': 'Macro', 'N': 'Note',
        'A': 'Shape', 'V': 'Shape', 'X': 'Shape', 'W': 'Shape', 'S': 'Shape', 'U': 'Shape', 'G': 'Sequencer', 'P': 'Sequencer', 'D': 'Sequencer', 'B': 'Sequencer', 'T': 'Sequencer',
        'Z': 'Random', 'H': 'Random', 'Y': 'Envelope', 'I': 'Envelope', 'K': 'Note', 'J': 'Note'}
HEAD, PIC, ROW = 28, 44, 24


# ---------------------------------------------------------------- jacks, plugs and cables
def jack(c, x, cy, what, name, wanted=None, barred=False):
    """what: 'cv' is round, 'gate' square, 'notes' has five dots."""
    metal = 'nickel dark' if barred else 'nickel'
    if what == 'gate':
        c.box(x - 8, cy - 8, 16, 16, metal, r=2, name=name + ' jack', edge=not barred)
        c.box(x - 4, cy - 4, 8, 8, 'well', name='Hole')
    elif what == 'notes':
        c.dot(x - 10, cy - 10, 20, 'well', metal, 2, name + ' jack', edge=not barred)
        for k in range(5):
            a = math.pi * k / 4
            c.dot(x - 5.5 * math.cos(a) - 1.5, cy + 5.5 * math.sin(a) - 3.2, 3, metal, name='Dot')
    else:
        c.dot(x - 9, cy - 9, 18, metal, name=name + ' jack', edge=not barred)
        c.dot(x - 5, cy - 5, 10, 'well', name='Hole')
    if wanted:
        if what == 'gate':
            c.box(x - 12, cy - 12, 24, 24, None, r=4, stroke='source ' + wanted, sw=2, name='Takes it')
        else:
            c.dot(x - 12, cy - 12, 24, None, 'source ' + wanted, 2, 'Takes it')
    c.target(x - 12, cy - 12, 24, 24, name + ' jack')


def plug(c, x, cy, what, tag, count=1):
    col = 'source ' + KIND[tag[0]]
    if what == 'gate':
        c.box(x - 11, cy - 11, 22, 22, 'well', r=3, name='Plug edge')
        c.box(x - 9.5, cy - 9.5, 19, 19, col, r=2, name=tag + ' plug', edge=True)
    else:
        c.dot(x - 11.5, cy - 11.5, 23, 'well', name='Plug edge')
        c.dot(x - 10, cy - 10, 20, col, name=tag + ' plug', edge=True)
        if what == 'notes':
            c.dot(x - 11.5, cy - 11.5, 23, None, 'white', 2, 'Notes')
    if tag == 'N':  # the notes, launches or transport: these have no tag
        c.path(x - 3.5, cy - 5, 'M0 0L8 5L0 10Z', 'ink on light', name='Transport')
    else:
        c.text(x, cy, tag if count == 1 else f'{count}', 12, 700, 'ink on light', 'centre')


def cable(c, a, b, kind, what='cv', n=0, opacity=.75, strong=False):
    """Hangs as in Patch view. Notes: thicker, with a light line in it."""
    dx, dy = b[0] - a[0], b[1] - a[1]
    sag = (12 + .14 * math.hypot(dx, dy)) * (1 + .08 * (n % 4))
    x, y = dx / 2, dy / 2 + 2 * sag
    d = f'M0 0C{x * 2 / 3:.1f} {y * 2 / 3:.1f} {dx + (x - dx) * 2 / 3:.1f} {dy + (y - dy) * 2 / 3:.1f} {dx:.1f} {dy:.1f}'
    o = 1 if strong else opacity
    for col, sw in (('well', 12), ('source ' + kind, 9), ('white', 2)) if what == 'notes' else (('well', 7), ('source ' + kind, 4)):
        c.path(a[0], a[1], d, stroke=col, sw=sw, name='Cable', opacity=o)


# ---------------------------------------------------------------- the pictures on the cards
def line_of(c, x, y, w, h, f, kind, sw=2, n=90, name='Now'):
    d = 'M' + 'L'.join(f'{w * i / n:.1f} {h * (.5 - .46 * max(-1, min(1, f(i / n)))):.1f}' for i in range(n + 1))
    c.path(x, y, d, stroke=kind if ' ' in kind or kind in ('ink', 'edge', 'live', 'white', 'muted') else 'source ' + kind, sw=sw, name=name)


def steps_of(vs):
    return lambda t: vs[min(len(vs) - 1, int(t * len(vs)))]


NOISE = [((i * 7919 + 13) % 101) / 50 - 1 for i in range(64)]
HELD = [.1, .6, .6, -.3, -.3, .45, -.7, .2, .2, .8]


def p_noise(c, x, y, w, h):
    line_of(c, x, y, w, h, steps_of(NOISE), 'Random', 1.3, 63)


def p_hold(c, x, y, w, h):
    line_of(c, x, y, w, h, steps_of(NOISE), 'edge', 1, 63)
    line_of(c, x, y, w, h, steps_of(HELD), 'Random', 2, 200)


def p_quantizer(c, x, y, w, h):
    """An octave of keys: the scale's are lit, the one that sounds is yellow."""
    kw = w / 12
    for i in range(12):
        black = i in (1, 3, 6, 8, 10)
        on = i in (0, 3, 5, 7, 10)
        c.box(x + i * kw + 1, y, kw - 2, h * (.62 if black else 1), 'live' if i == 7 else 'source Shape' if on else 'field', r=1, stroke=None if on else 'edge', name=f'Semitone {i + 1}')
    c.target(x, y, w, h, 'Scale')


def p_lfo(c, x, y, w, h):
    line_of(c, x, y, w, h, lambda t: math.sin(4 * math.pi * t), 'LFO')
    c.box(x + w * .62, y, 2, h, 'ink', name='Now')


def p_level(c, x, y, w, h):
    line_of(c, x, y, w, h, lambda t: math.sin(4 * math.pi * t), 'edge', 1.3)
    line_of(c, x, y, w, h, lambda t: -.55 * math.sin(4 * math.pi * t), 'Shape')


def p_rectifier(c, x, y, w, h):
    line_of(c, x, y, w, h, lambda t: math.sin(4 * math.pi * t), 'edge', 1.3)
    line_of(c, x, y, w, h, lambda t: abs(math.sin(4 * math.pi * t)), 'Shape')


def p_slew(c, x, y, w, h):
    line_of(c, x, y, w, h, lambda t: .8 if .1 < t < .55 else -.7, 'edge', 1.3, 200)
    line_of(c, x, y, w, h, lambda t: -.7 if t < .1 else -.7 + 1.5 * (1 - math.exp(-(t - .1) * 9)) if t < .55 else -.7 + 1.47 * math.exp(-(t - .55) * 7), 'Shape')


def p_compare(c, x, y, w, h):
    line_of(c, x, y, w, h, lambda t: math.sin(4 * math.pi * t), 'edge', 1.3)
    c.box(x, y + h * .32, w, 1, 'ink', name='Second')
    line_of(c, x, y, w, h, lambda t: .95 if math.sin(4 * math.pi * t) > .39 else -.95, 'Sequencer', 2, 240)


def p_envelope(c, x, y, w, h):
    line_of(c, x, y, w, h, lambda t: 2 * (t / .08 if t < .08 else .55 + .45 * math.exp(-(t - .08) * 14) if t < .6 else .55 * math.exp(-(t - .6) * 9)) - 1, 'Envelope')
    c.box(x + w * .4, y, 2, h, 'live', name='Now')


def p_vca(c, x, y, w, h):
    line_of(c, x, y, w, h, lambda t: 2 * t ** 3 - 1, 'Shape')
    c.dot(x + w * .7 - 4, y + h * (.5 - .46 * (2 * .7 ** 3 - 1)) - 4, 8, 'ink', name='Now')


def bars_of_levels(vs, now=None, kind='Shape'):
    def f(c, x, y, w, h):
        n = len(vs)
        bw = min(18, w / n - 3)
        for i, v in enumerate(vs):
            X = x + (i + .5) * w / n - bw / 2
            c.box(X, y, bw, h, 'panel', name=f'Level {i + 1}')
            c.box(X, y + h * (1 - v), bw, h * v, 'live' if i == now else 'source ' + kind, name='Value')
    return f


def lamps(names, on, kind='Sequencer'):
    """The gates that are on: filled squares with their names."""
    def f(c, x, y, w, h):
        n = len(names)
        for i, s in enumerate(names):
            X, lit = x + i * w / n + 1, i in on
            c.box(X, y + 4, w / n - 3, h - 8, 'live' if lit else 'panel', r=2, stroke=None if lit else 'edge', name=s)
            c.text(X + (w / n - 3) / 2, y + h / 2, s, 12, 700 if lit else 400, 'ink on light' if lit else 'ink', 'centre')
    return f


ROWS = ['x..x..x.x..x.xx.', 'x...x...x...x...']


def p_gates(c, x, y, w, h, rows=ROWS, now=9, kind='Sequencer'):
    rh = h / len(rows)
    for r, s in enumerate(rows):
        sw = w / len(s)
        for i, q in enumerate(s):
            on = q != '.'
            c.box(x + i * sw + 1, y + r * rh + 2, sw - 2, rh - 4, ('live' if i == now else 'source ' + kind) if on else 'panel', stroke=None if on else 'edge' if i == now else 'line', name=f'Step {i + 1}')


SHAPE = [(0, .9, .9), (.9, .35, 1.4), (.35, .35, .8), (.35, .75, .7), (.75, .35, .7), (.35, 0, 1.5)]  # from, to, how long


def shape_at(t, segs=SHAPE):
    whole = sum(s[2] for s in segs)
    t *= whole
    for a, b, d in segs:
        if t <= d:
            k = t / d
            return a + (b - a) * (1 - (1 - k) ** 2 if a != b else 0)
        t -= d
    return segs[-1][1]


def p_segments(c, x, y, w, h):
    line_of(c, x, y, w, h, lambda t: 2 * shape_at(t) - 1, 'Envelope')
    whole, at = sum(s[2] for s in SHAPE), 0
    for s in SHAPE[:-1]:
        at += s[2]
        c.box(x + w * at / whole, y, 1, h, 'line', name='Border')
    c.box(x + w * .52, y, 2, h, 'live', name='Now')


CHANNELS = [[.1, .9, .4, .7], [.8, .3, .3, 0], [.2, .2, .95, .5], [.6, .5, .1, .9]]
PLACES = [0, .3, .62, 1]


def level_at(ch, t):
    for i in range(3):
        if t <= PLACES[i + 1]:
            k = (t - PLACES[i]) / (PLACES[i + 1] - PLACES[i])
            return CHANNELS[ch][i] + (CHANNELS[ch][i + 1] - CHANNELS[ch][i]) * (k if ch == 1 else 0 if ch == 2 else k * k * (3 - 2 * k))
    return CHANNELS[ch][-1]


def p_keyframes(c, x, y, w, h):
    for k in range(4):
        line_of(c, x, y, w, h, lambda t, k=k: 2 * level_at(k, t) - 1, 'Envelope' if k == 0 else 'edge', 2 if k == 0 else 1.2)
    c.box(x + w * .45, y, 2, h, 'live', name='Position')


def p_scope(f, kind):
    return lambda c, x, y, w, h: line_of(c, x, y, w, h, f, kind)


# ---------------------------------------------------------------- the cards
# tag, name, width, picture, inputs (name, value, kind), outputs (name, range, kind), what is set besides
CARDS = {
    'Z1': ('Noise', 134, p_noise, [], [('Noise', '±5 V', 'cv')], []),
    'H1': ('Hold', 166, p_hold, [('Input', '', 'cv'), ('Gate', '', 'gate')], [('Out', '±5 V', 'cv')], [('Sample | Track', 'Sample')]),
    'U1': ('Quantizer', 206, p_quantizer, [('Input', '', 'cv'), ('Gate', '', 'gate'), ('Notes', '', 'notes')], [('Notes', '', 'notes'), ('Pitch', '1 V/oct', 'cv'), ('Gate', '', 'gate')], []),
    'T1': ('Gate sequencer', 214, p_gates, [('Clock', 'Sync', 'gate'), ('Reset', '', 'gate'), ('Length', '50%', 'cv')], [('Gate 1', '', 'gate'), ('Gate 2', '', 'gate'), ('Velocity 1', '', 'cv')], []),
    'L1': ('LFO 1', 166, p_lfo, [('Rate', '1/2', 'cv'), ('Reset', '', 'gate')], [('Out', '±5 V', 'cv')], []),
    'A1': ('Attenuverter', 196, p_level, [('In 1', '-55%', 'cv'), ('In 2', '100%', 'cv')], [('Mix', '±10 V', 'cv'), ('Out 1', '±10 V', 'cv'), ('Out 2', '±10 V', 'cv')], []),
    'V1': ('VCA', 186, p_vca, [('Input', '', 'cv'), ('Level', '0%', 'cv')], [('Out', '±10 V', 'cv')], [('Response', 'Exponential')]),
    'X1': ('Mixer', 206, bars_of_levels([1, .7, .4, .85]), [('In 1', '100%', 'cv'), ('In 2', '70%', 'cv'), ('In 3', '40%', 'cv'), ('In 4', '85%', 'cv')], [('Out 1', 'to 2', 'cv'), ('Out 2', 'to 3', 'cv'), ('Out 3', 'to 4', 'cv'), ('Out 4', '±10 V', 'cv')], []),
    'W1': ('Rectifier', 186, p_rectifier, [('Input', '', 'cv'), ('Zero', '0 V', 'cv')], [('Positive', '', 'cv'), ('Negative', '', 'cv'), ('Full', '', 'cv')], []),
    'S1': ('Slew', 186, p_slew, [('Input', '', 'cv'), ('Rise', '40 ms', 'cv'), ('Fall', '1.2 s', 'cv')], [('Out', '±10 V', 'cv')], []),
    'K1': ('Notes to CV', 186, lamps(['C3', 'G3', 'D#4'], (2,), 'Note'), [('Notes', '', 'notes')], [('Pitch', '1 V/oct', 'cv'), ('Gate', '', 'gate'), ('Velocity', '0–10 V', 'cv'), ('Random', '±5 V', 'cv')], [('Puts out', 'Most recent')]),
    'G1': ('Logic', 196, lamps(['And', 'Or', 'Xor'], (1, 2)), [('In 1', '', 'gate'), ('In 2', '', 'gate')], [('And', '', 'gate'), ('Or', '', 'gate'), ('Xor', '', 'gate'), ('Not And', '', 'gate'), ('Higher', '', 'cv')], []),
    'P1': ('Compare', 186, p_compare, [('First', '', 'cv'), ('Second', '2 V', 'cv')], [('Above', '', 'gate'), ('Not above', '', 'gate')], [('Margin', '0.1 V')]),
    'D1': ('Divider', 186, lamps(['3 of 4', '1 of 3'], (1,)), [('Gate', '', 'gate'), ('Reset', '', 'gate')], [('Out 1', '1 in 4', 'gate'), ('Out 2', '1 in 3', 'gate')], []),
    'B1': ('Chance', 196, lamps(['30%', '70%'], (1,)), [('Gate', '', 'gate'), ('Balance', '70%', 'cv')], [('Out 1', '', 'gate'), ('Out 2', '', 'gate')], [('Change sides', 'off'), ('Stay on', 'on')]),
    'Y1': ('Keyframes', 206, p_keyframes, [('Position', '45%', 'cv'), ('In 1', '10 V', 'cv'), ('In 2', '10 V', 'cv')], [('Out 1', '0–10 V', 'cv'), ('Out 2', '0–10 V', 'cv'), ('Out 3', '0–10 V', 'cv'), ('Mix', '', 'cv'), ('Passes', '', 'gate')], []),
    'I1': ('Segments', 196, p_segments, [('Gate', '', 'gate'), ('Level 1', '9 V', 'cv')], [('Curve', '±10 V', 'cv'), ('End', '', 'gate'), ('Gate 1', '', 'gate')], []),
    'Q1': ('Steps 1', 196, lambda c, x, y, w, h: line_of(c, x, y, w, h, steps_of([.2, .8, -.4, .5, -.8, .1, .9, -.2]), 'Sequencer', 2, 200), [('Clock', 'Sync', 'gate'), ('Reset', '', 'gate')], [('Out', '±5 V', 'cv'), ('Gate', '', 'gate')], []),
    'E1': ('Envelope 1', 196, p_envelope, [('Gate', '', 'gate'), ('Velocity', '', 'cv')], [('Out', '0–10 V', 'cv')], []),
    'J1': ('Rack LFO', 176, p_scope(lambda t: .7 * math.sin(5 * math.pi * t), 'Note'), [], [('Volts', '±5 V', 'cv'), ('Gate', '', 'gate')], [('Input', 'In 5')]),
}


def height(card, pic=PIC):
    _, _, _, ins, outs, extra = card
    return HEAD + pic + 10 + max(len(ins), len(outs)) * ROW + len(extra) * 28 + 6


def module(c, x, y, tag, selected=False, card=None, J=None, off=False, pic=PIC, wanted=None, barred=()):
    """A card. J: gathers where its jacks are. wanted: (kind, the kinds of jack that take the cable)."""
    name, w, picture, ins, outs, extra = card or CARDS[tag]
    H, kind = height((name, w, picture, ins, outs, extra), pic), KIND[tag[0]]
    J = {} if J is None else J
    with c.area(name, x, y, w, H, 'panel', r=4):
        c.box(x, y, w, H, None, r=4, stroke='ink' if selected else 'edge', sw=2 if selected else 1, dash=[4, 3] if off else None, name='Card')
        if off:
            c.box(x + 4, y + 3, 30, 22, None, r=3, stroke='source ' + kind, sw=1.5, name=tag + ' tag', edge=True)
            c.text(x + 19, y + 14, tag, 13, 700, 'source ' + kind, 'centre')
        else:
            chip(c, x + 4, y + 3, 30, 22, tag, kind)
        c.text(x + 40, y + 14, name, 13, 600, 'muted' if off else 'ink', width=w - 40 - 54)
        c.path(x + w - 48, y + 9, 'M0 4V0H4M6 10H10V6', stroke='ink', sw=1.6, name='Open')
        c.target(x + w - 54, y + 2, 24, 24, 'Open ' + name)
        more(c, x + w - 28, y + 1, name)
        if pic:
            c.box(x + 5, y + HEAD, w - 10, pic, 'well', r=2, name='Picture')
            if off:
                c.text(x + w / 2, y + HEAD + pic / 2, 'Switched off: puts out 0 V', 12, fill='muted', align='centre', width=w - 14)
            else:
                picture(c, x + 9, y + HEAD + 4, w - 18, pic - 8)
        top = y + HEAD + pic + 8
        for i, (n, v, what) in enumerate(ins):
            cy = top + i * ROW + 12
            J[tag, 'in', n] = (x + 14, cy, what)
            jack(c, x + 14, cy, what, f'{tag} {n}', wanted and what in wanted[1] and wanted[0], bool(wanted) and what not in wanted[1])
            t = c.text(x + 30, cy, n, 13, fill='muted')
            if v:
                c.text(x + 30 + t + 5, cy, v, 13, 600)
        for i, (n, v, what) in enumerate(outs):
            cy = top + i * ROW + 12
            J[tag, 'out', n] = (x + w - 14, cy, what)
            jack(c, x + w - 14, cy, what, f'{tag} {n} out', None, bool(wanted) and (tag, n) != wanted[2])
            t = c.text(x + w - 30, cy, n, 13, 600, align='right')
            if v and not (i < len(ins) and w < 190 and len(ins[i][0] + ins[i][1]) + len(n + v) > 17):
                c.text(x + w - 30 - t - 5, cy, v, 12, fill='muted', align='right')
        ey = top + max(len(ins), len(outs)) * ROW + 3
        for i, (n, v) in enumerate(extra):
            cy = ey + i * 28 + 12
            if '|' in n:
                a, b = n.split(' | ')
                segments(c, x + 8, cy - 12, [a, b], v, 24, 13, [(w - 16) / 2] * 2, name)
            elif v in ('on', 'off'):
                c.text(x + 10, cy, n, 13, fill='muted')
                switch(c, x + w - 36, cy, v == 'on', n)
            else:
                t = c.text(x + 10, cy, n, 13, fill='muted')
                field(c, x + 10 + t + 6, cy - 12, w - 24 - t, 24, v, menu=True, name=n)
    return x + w, y + H


def ground(c, x, y, w, h):
    c.box(x, y, w, h, 'well', r=3, name='Patch')
    for i in range(1, int(w // 32)):
        for j in range(1, int(h // 32) + 1):
            if y + j * 32 < y + h - 4:
                c.box(x + i * 32, y + j * 32, 1.5, 1.5, 'line', name='Grid dot')


def comes_in(c, x, y, w, H, J, track, hardware, wanted=None):
    """What the track and the Project give, at the left."""
    with c.area('Comes in', x, y, w, H, 'panel', r=4):
        cy = y + 13
        for title, rows in ((track, [('Notes', 'notes'), ('Pitch', 'cv'), ('Gate', 'gate'), ('Velocity', 'cv'), ('Launches', 'gate')]), ('Project', [('Transport', 'gate')]), ('Hardware CV in', hardware)):
            if not rows or cy + 20 > y + H:
                continue
            c.text(x + 8, cy, title, 13, 600)
            cy += 22
            for n, what in rows:
                if cy + 12 > y + H:
                    break
                c.text(x + w - 30, cy, n, 13, fill='muted', align='right')
                J['in', 'out', n] = (x + w - 14, cy, what)
                jack(c, x + w - 14, cy, what, n, None, bool(wanted))
                cy += ROW
            cy += 6


def drives(c, x, y, w, H, J, rows, wanted=None):
    """What the CV moves: controls of the track, its notes, and the Hardware CV outs."""
    with c.area('Drives', x, y, w, H, 'panel', r=4):
        cy = y + 13
        for title, items in rows:
            if cy + 20 > y + H:
                break
            c.text(x + 10, cy, title, 13, 600)
            cy += 22
            for n, v, what in items:
                if cy + 12 > y + H:
                    break
                J['drives', 'in', n] = (x + 14, cy, what)
                if what:
                    jack(c, x + 14, cy, what, n, wanted and what in wanted[1] and wanted[0], bool(wanted) and what not in wanted[1])
                vw = c.text(x + w - 8, cy, v, 13, 600, align='right') if v else 0
                c.text(x + 30, cy, n, 13, fill='ink', width=w - 44 - vw)
                c.target(x + 28, cy - 12, w - 32, 24, 'Go to ' + n)
                cy += ROW
            cy += 6


TO_PAD = [('Pad', [('Notes in', '', 'notes'), ('Volume', '-6.5 dB', 'cv'), ('Filter: Frequency', '1 V/oct', 'cv'), ('+ a control...', '', 'cv')]),
          ('Hardware CV out', [('Acid pitch', '0.58 V', 'cv'), ('Rack filter', '-1.90 V', 'cv'), ('Clock', '5.0 V', 'gate'), ('Bass pitch', '1.25 V', 'cv')])]
HARDWARE = [('Rack LFO', 'cv'), ('Rack gate', 'gate')]
CABLES = [(('Z1', 'Noise'), ('H1', 'Input')), (('T1', 'Gate 1'), ('H1', 'Gate')), (('H1', 'Out'), ('U1', 'Input')), (('T1', 'Gate 1'), ('U1', 'Gate')),
          (('U1', 'Notes'), ('drives', 'Notes in')), (('U1', 'Pitch'), ('drives', 'Acid pitch')), (('L1', 'Out'), ('A1', 'In 1')), (('A1', 'Out 1'), ('drives', 'Filter: Frequency')),
          (('A1', 'Mix'), ('drives', 'Rack filter')), (('in', 'Transport'), ('T1', 'Reset'))]


def join(c, J, cables, opacity=.75, only=None):
    ends, starts = {}, {}
    for n, ((a, o), (b, i)) in enumerate(cables):
        if (b, 'in', i) not in J:
            continue
        if (a, 'out', o) not in J:  # it comes from out of sight
            q = J[b, 'in', i]
            cable(c, (q[0] - 46, q[1] + 16), q, KIND[a[0]], n=n, opacity=opacity)
            ends.setdefault((b, i), []).append(a)
            continue
        p, q = J[a, 'out', o], J[b, 'in', i]
        kind = KIND[a[0]] if a != 'in' else 'Note'
        cable(c, p, q, kind, 'notes' if q[2] == p[2] == 'notes' else 'cv', n, opacity if only is None or a == only else .25)
        ends.setdefault((b, i), []).append(a if a != 'in' else 'N')
        starts[a, o] = p
    for (a, o), p in starts.items():
        plug(c, p[0], p[1], p[2], a if a != 'in' else 'N')
    for (b, i), of in ends.items():
        q = J[b, 'in', i]
        plug(c, q[0], q[1], q[2], of[0], len(of))


def bar(c, room, scope=False, whose='Pad', seen=None):
    """Beside the tabs: whose CV it is, all of the patch in small, and the switch of the Scope."""
    x0, y, x1 = room
    y -= 1
    segments(c, x0 + 14, y, ['Pad', 'Project'], whose, 26, 13, [58, 66], 'Whose CV')
    x = x0 + 14 + 124 + 12
    bw = 66
    c.box(x1 - bw, y, bw, 26, 'ink' if scope else 'field', r=3, stroke=None if scope else 'edge', name='Scope', edge=True)
    c.path(x1 - bw + 7, y + 13, 'M0 0C2 -7 4 -7 6 0S10 7 12 0', stroke='ink on light' if scope else 'ink', sw=1.8, name='Trace')
    c.text(x1 - bw + 25, y + 13, 'Scope', 13, 600 if scope else 400, 'ink on light' if scope else 'ink')
    c.target(x1 - bw, y, bw, 26, 'Scope')
    if seen and x1 - bw - 12 - x > 120:
        w = min(200, x1 - bw - 12 - x)
        c.box(x, y, w, 26, 'well', r=2, name='The whole patch')
        for a, b, d, tag in seen[1]:
            c.box(x + a * w, y + 3 + b * 20, d * w, 7, 'source ' + KIND[tag[0]], name=tag)
        a, b = seen[0]
        c.box(x + a * w, y, (b - a) * w, 26, None, stroke='ink', sw=1.5, name='In sight')
        c.target(x, y, w, 26, 'The whole patch')


SEEN = ((0, .93), [(.04, .05, .1, 'Z1'), (.19, .05, .15, 'H1'), (.4, .05, .17, 'U1'), (.04, .6, .18, 'T1'), (.3, .6, .14, 'L1'), (.52, .6, .16, 'A1'), (.84, .1, .13, 'E1')])


def patch(c, x, y, W, H, pr, t, room, drag=None, scope=None, places=None, cables=CABLES, selected='U1', small=False):
    sw = 0
    if scope:
        sw = 396
        scope_panel(c, x + W - sw, y, sw, H)
        W -= sw + 6
    bar(c, room, bool(scope), seen=SEEN)
    J = {}
    lw, rw = 124, 190 if not small else 172
    ground(c, x + lw + 4, y, W - lw - rw - 8, H)
    wanted = drag and (KIND[drag[0][0]], drag[2], drag[:2])
    comes_in(c, x, y, lw, H, J, 'Pad', HARDWARE, wanted)
    drives(c, x + W - rw, y, rw, H, J, TO_PAD, wanted)
    gx, gy = x + lw + 4, y
    with c.area('Modules', gx, y, W - lw - rw - 8, H, clip=True):
        for tag, a, b in places or [('Z1', 22, 8), ('H1', 186, 8), ('U1', 404, 8), ('T1', 30, 182), ('L1', 330, 206), ('A1', 580, 190)]:
            module(c, gx + a, gy + b, tag, tag == selected, J=J, wanted=wanted)
    if drag:
        join(c, J, [q for q in cables if q[0] != drag[:2]], .3)
        p = J[drag[0], 'out', drag[1]]
        q = drag[3](J)
        cable(c, p, q, wanted[0], strong=True)
        plug(c, p[0], p[1], p[2], drag[0])
        plug(c, q[0], q[1], p[2], drag[0])
        X, Y = q[0] + 6, q[1] + 6
        c.path(X, Y, 'M0 0V15L4 11.5L6.5 17L9 16L6.5 10.5H11.5Z', 'white', stroke='ink on light', sw=1, name='Pointer')
        note = drag[4]
        X = x + W - rw - 62 - text_width(note, 13, 600)  # in a corner that is free
        c.box(X, y + 8, text_width(note, 13, 600) + 20, 46, 'ink', r=3, name='What letting go does')
        c.text(X + 10, y + 22, note, 13, 600, 'ink on light')
        c.text(X + 10, y + 41, 'Let go to connect. Esc cancels.', 13, fill='ink on light')
    else:
        join(c, J, cables)


# ---------------------------------------------------------------- the Scope
TRACES = [('H1', 'Hold', '1.62 V', 'Random', steps_of(HELD)), ('T1', 'Gate 1', 'on', 'Sequencer', None), ('U1', 'Pitch', 'G4', 'Shape', steps_of([.1, .5, .5, -.25, -.25, .5, -.75, .25, .25, .75])),
          ('A1', 'Mix', '-1.90 V', 'LFO', lambda t: -.55 * math.sin(5 * math.pi * t))]


def scope_panel(c, x, y, w, H, hold=False):
    with c.area('Scope', x, y, w, H, 'panel', r=4):
        c.text(x + 10, y + 15, 'Scope', 14, 600)
        X = x + 58
        for label, wd in (('2 beats', 74), ('±10 V', 70), ('Starts: T1', 88)):
            field(c, X, y + 3, wd, 24, label, menu=True)
            X += wd + 4
        button(c, x + w - 82, y + 3, 48, 24, 'Hold', hold)
        c.path(x + w - 20, y + 11, 'M0 0L8 8M8 0L0 8', stroke='ink', sw=1.8, name='Close')
        c.target(x + w - 28, y + 3, 24, 24, 'Close the Scope')
        rows = 2
        ly = y + H - rows * 24 - 4
        for i, (tag, name, now, kind, f) in enumerate(TRACES):
            cx, cy = x + 8 + (i % 2) * (w - 16) / 2, ly + (i // 2) * 24 + 12
            chip(c, cx, cy - 10, 28, 20, tag, kind if tag != 'A1' else 'Shape', 12)
            c.path(cx + 33, cy, 'M0 0H14', stroke=('source ' + kind), sw=2.5, name='Its line', dash=[None, [2, 3], [7, 4], [10, 3, 2, 3]][i])
            t = c.text(cx + 52, cy, name, 13, fill='muted')
            c.text(cx + 52 + t + 6, cy, now, 13, 600)
            c.target(cx, cy - 12, (w - 16) / 2 - 4, 24, 'Trace ' + tag)
        px, py, pw, ph = x + 40, y + 32, w - 48, ly - y - 50
        c.box(px, py, pw, ph, 'well', name='Screen')
        for k in range(9):
            c.box(px + k * pw / 8, py, 1, ph, 'line' if k % 4 == 0 else 'panel', name='Time')
        for k, v in enumerate(('+10', '+5', '0', '-5', '-10')):
            c.box(px, py + k * ph / 4, pw, 1, 'edge' if k == 2 else 'panel', name='Volts')
            c.text(px - 5, min(max(py + k * ph / 4, py + 5), py + ph - 5), v, 12, fill='muted', align='right')
        for k, v in enumerate(('0', '0.0.2', '0.1.0', '0.1.2', '0.2.0')):
            if k in (0, 2, 4):
                c.text(px + k * pw / 4, py + ph + 9, v, 12, fill='muted', align=('left', 0, 'centre', 0, 'right')[k])
        for i, (tag, name, now, kind, f) in enumerate(TRACES):
            dash = [None, [2, 3], [7, 4], [10, 3, 2, 3]][i]
            f = f or (lambda t: .98 if ROWS[0][min(15, int(t * 16))] == 'x' and (t * 16) % 1 < .5 else 0)
            d = 'M' + 'L'.join(f'{pw * i / 320:.1f} {ph * (.5 - .5 * f(i / 320) * (.5 if tag != "T1" else 1)):.1f}' for i in range(321))
            c.path(px, py, d, stroke='source ' + kind, sw=2, name='Trace ' + tag, dash=dash)
        c.path(px - 1, py + ph * .4, 'M0 -5L7 0L0 5Z', 'ink', name='It starts here')


def scope_beside(content):
    """Any tab with the Scope at its right."""
    def f(c, x, y, W, H, pr, t, room):
        scope_panel(c, x + W - 396, y, 396, H)
        content(c, x, y, W - 402, H, pr, t, (room[0], room[1], room[2] - 74))
        x1, yy = room[2], room[1] - 1
        c.box(x1 - 66, yy, 66, 26, 'ink', r=3, name='Scope', edge=True)
        c.path(x1 - 59, yy + 13, 'M0 0C2 -7 4 -7 6 0S10 7 12 0', stroke='ink on light', sw=1.8, name='Trace')
        c.text(x1 - 41, yy + 13, 'Scope', 13, 600, 'ink on light')
        c.target(x1 - 66, yy, 66, 26, 'Scope')
    return f


# ---------------------------------------------------------------- a module that is opened
def opened_head(c, x, y, w, tag, name, buttons=()):
    button(c, x + 6, y + 4, 66, 24, '', name='Back to the patch')
    c.path(x + 14, y + 11, 'M5 0L0 5L5 10', stroke='ink', sw=1.8, name='Back')
    c.text(x + 26, y + 16, 'Patch', 13)
    chip(c, x + 80, y + 4, 32, 24, tag, KIND[tag[0]], 14)
    field(c, x + 118, y + 4, 110, 24, name, name='Name')
    X = x + 234
    for s in ('Colour', 'Presets'):
        bw = text_width(s, 13) + 26
        field(c, X, y + 4, bw, 24, s, menu=True)
        X += bw + 5
    r = x + w - 6
    for s, on in reversed(buttons):
        bw = text_width(s, 13, 600) + 18
        r -= bw
        button(c, r, y + 4, bw, 24, s, on)
        r -= 5
    c.box(x, y + 32, w, 1, 'line', name='Line')


def goes_to(c, x, y, w, H, rows):
    """The outputs of an opened module, and where they go: what the Source tab has at its right today."""
    with c.area('Goes to', x, y, w, H, 'panel', r=4):
        c.text(x + 10, y + 16, 'Outputs', 14, 600)
        button(c, x + w - 54, y + 4, 48, 24, 'Map')
        c.box(x, y + 32, w, 1, 'line', name='Line')
        cy = y + 48
        for out, rng, what, to in rows:
            if cy + 12 > y + H:
                break
            jack(c, x + 18, cy, what, out + ' out')
            t = c.text(x + 34, cy, out, 13, 600)
            c.text(x + 34 + t + 6, cy, rng, 12, fill='muted')
            cy += 26
            for name, v in to:
                if cy + 12 > y + H:
                    break
                c.text(x + 34, cy, name, 13, fill='muted', width=w - 190)
                slider(c, x + w - 146, cy, 60, .5 + v / 2, bipolar=True)
                c.target(x + w - 148, cy - 12, 64, 24, name + ' strength')
                c.text(x + w - 38, cy, f'{v * 100:+.0f}%', 13, 600, align='right')
                button(c, x + w - 32, cy - 12, 26, 24, '±', v < 0, name='Invert ' + name)
                cy += 26


def segments_open(c, x, y, W, H, pr, t, room):
    bar(c, room, whose='Pad')
    rw = 300
    w = W - rw - 6
    goes_to(c, x + w + 6, y, rw, H, [('Curve', '±10 V', 'cv', [('Volume', .6), ('Rack filter', -.35)]), ('End', '', 'gate', [('B1 Chance: Gate', 1.)]), ('Gate 3', '', 'gate', [])])
    with c.area('Segments', x, y, w, H, 'panel', r=4):
        opened_head(c, x, y, w, 'I1', 'Segments 1', (('Steps', False), ('Loop', True), ('For ever', False), ('From zero', False), ('+ Segment', False)))
        px, py, pw, ph = x + 34, y + 58, w - 44, H - 58 - 92
        c.box(px, py, pw, ph, 'well', name='Curve')
        for k, v in enumerate(('10 V', '5 V', '0 V')):
            c.box(px, py + 8 + k * (ph - 16) / 2, pw, 1, 'edge' if k == 2 else 'panel', name='Volts')
            c.text(px - 4, py + 8 + k * (ph - 16) / 2, v[:-2], 12, fill='muted', align='right')
        whole = sum(s[2] for s in SHAPE)
        at, X = 0, [px]
        for s in SHAPE:
            at += s[2]
            X.append(px + pw * at / whole)
        # the loop goes round segments 3 to 5
        c.box(X[2], y + 38, X[5] - X[2], 14, 'live', r=3, name='Loop', edge=True)
        c.text((X[2] + X[5]) / 2, y + 45, 'Loop while the gate is on', 12, 700, 'ink on light', 'centre')
        for k, n in ((2, 'Loop start'), (5, 'Loop end')):
            c.target(X[k] - 12, y + 34, 24, 24, n)
        c.box(X[3] + 1, py, X[4] - X[3] - 1, ph, 'field', name='Chosen segment')
        for k in range(1, 6):
            c.box(X[k], py, 1, ph, 'line', name='Border')
        d = 'M' + 'L'.join(f'{pw * i / 300:.1f} {8 + (ph - 16) * (1 - shape_at(i / 300)):.1f}' for i in range(301))
        c.path(px, py, d, stroke='source Envelope', sw=2.5, name='Curve now')
        for k, s in enumerate(SHAPE):
            hx, hy = X[k + 1], py + 8 + (ph - 16) * (1 - s[1])
            c.dot(hx - 5, hy - 5, 10, 'ink', name=f'End of segment {k + 1}')
            c.target(hx - 12, hy - 12, 24, 24, f'End of segment {k + 1}')
        now = px + pw * .52
        c.box(now, py, 2, ph, 'live', name='Now')
        # under it a head for each segment
        kinds = ['Ramp', 'Ramp', 'Hold', 'Ramp', 'Ramp', 'Ramp']
        for k in range(6):
            on = k == 3
            c.box(X[k] + 1, py + ph + 3, X[k + 1] - X[k] - 2, 24, 'ink' if on else 'field', r=2, stroke=None if on else 'edge', name=f'Segment {k + 1}', edge=True)
            fg = 'ink on light' if on else 'ink'
            c.text(X[k] + 8, py + ph + 15, f'{k + 1}', 13, 700, fg)
            c.text(X[k] + 22, py + ph + 15, kinds[k], 13, 400, fg, width=X[k + 1] - X[k] - 26)
            c.target(X[k] + 1, py + ph + 3, X[k + 1] - X[k] - 2, 24, f'Segment {k + 1}')
        # what the chosen one is set to, each with a jack
        yy = y + H - 58
        c.text(x + 12, yy + 14, 'Segment 4', 14, 600)
        segments(c, x + 84, yy + 2, ['Ramp', 'Hold', 'Wait'], 'Ramp', 24, 13, [48, 48, 48], 'Kind')
        X0 = x + 246
        for n, v, q in (('Level', '7.5 V', .87), ('Time', '180 ms', .4), ('Bend', '+40%', .7), ('Glide', '0 ms', .02)):
            jack(c, X0 + 10, yy + 14, 'cv', n)
            c.text(X0 + 26, yy + 8, n, 13, fill='muted')
            c.text(X0 + 140, yy + 8, v, 13, 600, align='right')
            slider(c, X0 + 26, yy + 22, 114, q, bipolar=n == 'Bend')
            c.target(X0 + 24, yy, 118, 32, n)
            X0 += 158
        c.text(x + 12, yy + 44, 'Drag a point: level and time. Drag the line: its bend. Double-click: one more segment.', 13, fill='muted', width=w - 24)


def keyframes_open(c, x, y, W, H, pr, t, room):
    bar(c, room, whose='Pad')
    rw = 270
    w = W - rw - 6
    goes_to(c, x + w + 6, y, rw, H, [(f'Out {k + 1}', '0–10 V', 'cv', [(n, v)]) for k, (n, v) in enumerate((('Drums: volume', .5), ('Pad: volume', .5), ('Reverb: Mix', .8), ('Rack filter', 1.)))] + [('Mix', '', 'cv', []), ('Passes', '', 'gate', [])])
    with c.area('Keyframes', x, y, w, H, 'panel', r=4):
        opened_head(c, x, y, w, 'Y1', 'Keyframes 1', (('Add keyframe', False), ('+ Channel', False)))
        lw = 330
        px, pw = x + lw, w - lw - 16
        top = y + 38
        rh = min(48, (H - 38 - 62) / 4)
        for k in range(4):
            cy = top + k * rh + rh / 2
            on = k == 0
            c.box(x + 4, top + k * rh + 1, lw - 12, rh - 2, 'ground', stroke='ink' if on else None, sw=2, name=f'Channel {k + 1}')
            jack(c, x + 20, cy, 'cv', f'In {k + 1}')
            c.text(x + 36, cy, str(k + 1), 14, 700)
            slider(c, x + 54, cy, 120, level_at(k, .45))
            c.target(x + 50, cy - 12, 128, 24, f'Level {k + 1}')
            c.text(x + 222, cy, f'{level_at(k, .45) * 100:.0f}%', 13, 600, align='right')
            field(c, x + 230, cy - 12, 84, 24, ('Smooth', 'Straight', 'Step', 'Bend')[k], menu=True, name=f'Way {k + 1}')
            c.box(px, top + k * rh + 1, pw, rh - 2, 'well', name='Way')
            hh = rh - 8
            d = 'M' + 'L'.join(f'{pw * i / 1000:.1f} {4 + hh * (1 - level_at(k, i / 1000)):.1f}' for i in range(1000))
            c.path(px, top + k * rh, d, stroke='source Envelope', sw=2.5 if on else 1.6, name='Levels')
        ly = top + 4 * rh + 4
        c.box(px, ly, pw, 24, 'bar', r=2, stroke='edge', name='Keyframes line', edge=True)
        for k, p in enumerate(PLACES):
            X = px + 9 + (pw - 18) * p
            c.box(px + pw * p - (1 if p == 1 else 0), top, 1, 4 * rh, 'edge', name='Keyframe')
            sel = k == 1
            c.path(X, ly + 4, 'M0 0L8 8L0 16L-8 8Z', 'ink' if sel else 'source Envelope', name=f'Keyframe {k + 1}', box=(.1, 16))
            c.target(X - 12, ly, 24, 24, f'Keyframe {k + 1}')
        P = px + pw * .45
        c.box(P, top, 2, 4 * rh + 28, 'live', name='Position')
        cy = ly + 12
        jack(c, x + 20, cy, 'cv', 'Position')
        c.text(x + 36, cy, 'Position', 13, 600)
        slider(c, x + 92, cy, 130, .45, hollow=False)
        c.target(x + 88, cy - 12, 138, 24, 'Position')
        c.text(x + 270, cy, '45%', 13, 600, align='right')
        c.text(x + 12, y + H - 15, 'Between two keyframes a level that is turned is a try: Add keyframe keeps it. On one, it changes that.', 13, fill='muted', width=w - 24)


def gates_open(c, x, y, W, H, pr, t, room):
    bar(c, room, whose='Pad')
    rw = 300
    w = W - rw - 6
    goes_to(c, x + w + 6, y, rw, H, [('Gate 1', '', 'gate', [('H1: Gate', 1.), ('U1: Gate', 1.)]), ('Velocity 1', '0–10 V', 'cv', []), ('Notes 1', 'C1', 'notes', []), ('Gate 2', '', 'gate', [('Clock out', 1.)])])
    with c.area('Gate sequencer', x, y, w, H, 'panel', r=4):
        opened_head(c, x, y, w, 'T1', 'Gates 1', (('Velocity', False), ('Chance', False), ('Length', True), ('Repeats', False), ('+ Row', False)))
        top, lw = y + 38, 116
        px, pw = x + lw, w - lw - 8
        rows = [('Kick', ROWS[0], 16), ('Three', 'x..x..x..x..', 12), ('Hats', 'xx.xxx.xxx.xxx.x', 16)]
        rh = min(56, (H - 38 - 44) / 3)
        for r, (n, s, count) in enumerate(rows):
            Y = top + r * rh
            c.text(x + 12, Y + rh / 2 - (8 if rh > 40 else 0), n, 14, 600)
            if rh > 40:
                c.text(x + 12, Y + rh / 2 + 9, f'{count} steps', 13, fill='muted')
            jack(c, x + lw - 18, Y + rh / 2, 'gate', n + ' out')
            sw = pw / 16
            for i, q in enumerate(s):
                X = px + i * sw
                on, now = q == 'x', i == (9 if count == 16 else 5)
                c.box(X + 1, Y + 2, sw - 3, rh - 5, 'field' if i % 4 == 0 else 'ground', r=2, stroke='ink' if now else 'edge', sw=2 if now else 1, name=f'{n} step {i + 1}', edge=True)
                if on:
                    ln = [.5, .5, .9, .25][(i * 3 + r) % 4]
                    tied = r == 0 and i == 13
                    c.box(X + 4, Y + rh - 5 - (rh - 11) * .75, (sw - 9) * ln if not tied else sw + 1, (rh - 11) * .75, 'live' if now else 'source Sequencer', r=1, name='Gate')
                c.target(X + 1, Y + 2, sw - 3, rh - 5, f'{n} step {i + 1}')
        yy = y + H - 36
        X0 = x + 12
        for n, v, what, wd in (('Each step', '1/16', 'field', 134), ('Direction', 'Forwards', 'field', 160)):
            t = c.text(X0, yy + 14, n, 13, fill='muted')
            field(c, X0 + t + 6, yy + 2, wd - t - 12, 24, v, menu=True, name=n)
            X0 += wd + 8
        for n, v, what in (('Clock', 'Sync', 'gate'), ('Reset', '', 'gate'), ('Length', '100%', 'cv')):
            jack(c, X0 + 12, yy + 14, what, n)
            t = c.text(X0 + 28, yy + 14, n, 13, fill='muted')
            if v:
                t += 6 + c.text(X0 + 34 + t, yy + 14, v, 13, 600)
            X0 += t + 44
        slider(c, X0, yy + 14, 90, .5)
        c.target(X0 - 2, yy + 2, 94, 24, 'Length')
        c.text(X0 + 104, yy + 14, 'Drag in a step for its length. Shift-drag ties it on.', 13, fill='muted', width=x + w - X0 - 112)


# ---------------------------------------------------------------- the sheets
def every_card():
    c = Canvas('cv-10-every-module', 1560, 1130)
    c.text(24, 28, 'Every CV module as a card', 22, 700)
    c.text(24, 54, 'Inputs at the left, outputs at the right, a moving picture of what it does, and only what is set most. The corner opens it with all its settings.', 14, fill='muted')
    groups = [('Level and shape', ['A1', 'V1', 'X1', 'W1', 'S1', 'U1']), ('Gates', ['G1', 'P1', 'D1', 'B1', 'T1', 'K1']), ('Movement and chance', ['L1', 'E1', 'Q1', 'Y1', 'I1', 'H1', 'Z1']), ]
    y = 84
    for title, tags in groups:
        c.text(24, y + 8, title, 15, 600)
        x, low = 24, 0
        for tag in tags:
            r, b = module(c, x, y + 24, tag)
            x, low = r + 22, max(low, b)
        y = low + 22
    c.text(24, y + 8, 'From the modular', 15, 600)
    r, b = module(c, 24, y + 24, 'J1')
    X = r + 30
    c.text(X, y + 36, 'The card of a CV level, in the Chain', 15, 600)
    level_card(c, X, y + 52, 420)
    X += 450
    c.text(X, y + 36, 'What is patched straight to a Hardware CV out has its voltage exactly', 15, 600)
    for i, (n, v, tag, what, note) in enumerate((('Acid pitch', '0.58 V', 'U1', 'cv', 'Exactly U1 Pitch'), ('Clock', '5.0 V', 'T1', 'gate', 'Exactly T1 Gate 2'), ('Rack filter', '5.0 V', 'A1', 'cv', 'Asks for 7.2 V: cut off'))):
        cy = y + 68 + i * 34
        c.box(X, cy - 15, 420, 30, 'panel', r=3, name=n)
        plug(c, X + 16, cy, what, tag)
        c.text(X + 36, cy, n, 13, 600)
        c.text(X + 190, cy, v, 13, 600, align='right')
        if i == 2:
            warn_sign(c, X + 206, cy, 11)
        c.text(X + 224, cy, note, 13, fill='warning' if i == 2 else 'muted')
    c.root['height'] = c.h = max(b, y + 52 + 172) + 20
    c.root['height'] = c.h
    return c


def level_card(c, x, y, w):
    """TOOL-34: every mapping with where it comes from, its strength and Invert."""
    with c.area('CV level', x, y, w, 168, 'panel', r=4):
        c.text(x + 12, y + 16, 'CV level', 14, 600)
        field(c, x + 84, y + 4, 190, 24, 'Hardware CV out: Rack filter', menu=True, name='Hardware CV out')
        c.box(x, y + 32, w, 1, 'line', name='Line')
        c.text(x + 12, y + 50, 'Level', 13, fill='muted')
        slider(c, x + 60, y + 50, 160, .56, ('LFO', 'Offset', .3, .78), bipolar=True)
        c.target(x + 56, y + 38, 168, 24, 'Level')
        c.text(x + 290, y + 50, '0.60 V', 13, 600, align='right')
        for i, (tag, n, v) in enumerate((('L1', 'LFO 1', .24), ('A1', 'Attenuverter: Mix', -.5), ('J1', 'Rack LFO', 1.))):
            cy = y + 80 + i * 29
            c.box(x + 6, cy - 13, w - 12, 27, 'ground', name=n)
            chip(c, x + 10, cy - 10, 28, 20, tag, KIND[tag[0]], 12)
            c.text(x + 46, cy, n, 13, 600, width=120)
            slider(c, x + 176, cy, 90, .5 + v / 2, bipolar=True)
            c.target(x + 172, cy - 12, 98, 24, n + ' strength')
            c.text(x + 316, cy, f'{v * 100:+.0f}%', 13, 600, align='right')
            button(c, x + 324, cy - 12, 58, 24, 'Invert', v < 0, name='Invert ' + n)
            c.path(x + 394, cy - 4, 'M0 0L8 8M8 0L0 8', stroke='ink', sw=1.8, name='Remove')
            c.target(x + 386, cy - 12, 24, 24, 'Remove ' + n)


def every_state():
    from perform import focus
    from states import rows
    c = Canvas('cv-11-every-state', 1080, 1200)
    c.grey = 'cv-12-every-state-in-grey.png'
    c.text(24, 28, 'Every state of jacks, cables and modules', 22, 700)
    c.text(24, 54, 'Round: CV. Square: a gate. Five dots: notes. They fit each other as the spec says; a notes cable is thicker, with a light line in it.', 14, fill='muted')
    y = [84]
    row = rows(c, y)

    def j(what, **k):
        def f(x, top):
            jack(c, x + 14, top + 14, what, what, **k)
        return f

    def pl(what, count=1, foc=False):
        def f(x, top):
            plug(c, x + 14, top + 14, what, 'L1' if what == 'cv' else 'T1' if what == 'gate' else 'U1', count)
            if foc:
                focus(c, x + 3, top + 3, 22, 22)
        return f
    for n, what in (('CV jack', 'cv'), ('Gate jack', 'gate'), ('Notes jack', 'notes')):
        row(n, 28, 28, [('Free', j(what)), ('Takes this cable', j(what, wanted='LFO')), ('Does not fit it', j(what, barred=True)), ('One cable', pl(what)), ('Three, added up', pl(what, 3)), ('Keyboard focus', pl(what, foc=True))], 104)

    def ca(what, kind, word=None, opacity=.75, broken=False):
        def f(x, top):
            if broken:
                c.path(x + 8, top + 8, 'M0 0C40 40 110 40 150 0', stroke='edge', sw=4, name='Cable', dash=[6, 6])
                warn_sign(c, x + 76, top + 37, 14)
            else:
                cable(c, (x + 8, top + 8), (x + 158, top + 8), kind, what, opacity=opacity)
        return f
    row('Cable', 170, 56, [('CV or a gate', ca('cv', 'LFO')), ('Notes', ca('notes', 'Shape')), ('No longer fits: carries nothing', ca('cv', 'LFO', broken=True))], 50)

    tiny = ('LFO 1', 166, p_lfo, [('Rate', '1/2', 'cv')], [('Out', '±5 V', 'cv')], [])

    def m(**k):
        def f(x, top):
            foc = k.get('foc')
            module(c, x, top, 'L1', card=tiny, **{a: b for a, b in k.items() if a != 'foc'})
            if foc:
                focus(c, x, top, 166, height(tiny))
        return f
    row('Module', 166, height(tiny), [('As it is', m()), ('Selected', m(selected=True)), ('Switched off', m(off=True)), ('Keyboard focus', m(foc=True))], 40)

    def menu(x, top):
        w = 250
        items = ['CV | Notes', 'Strength  100%', 'Invert', 'Show in Scope', 'Go to U1 Quantizer', 'Remove cable']
        c.box(x, top, w, 34 + 26 * 5, 'bar', r=4, stroke='edge', name='Menu', edge=True)
        c.text(x + 12, top + 17, 'Carries', 13, fill='muted')
        segments(c, x + 66, top + 5, ['Notes', 'CV'], 'Notes', 24, 13, [60, 60], 'What it carries')
        for i, s in enumerate(items[1:]):
            c.text(x + 12, top + 34 + i * 26 + 12, s, 13)
            c.target(x + 2, top + 34 + i * 26, w - 4, 26, s)

    def octave(on):
        def f(x, top):
            c.text(x, top + 13, 'Filter: Frequency', 13, 600)
            segments(c, x + 110, top + 1, ['Strength', '1 V/oct'], '1 V/oct' if on else 'Strength', 24, 13, [64, 62], 'How CV moves it')
            if on:
                c.text(x + 246, top + 13, 'an octave for each volt', 13, fill='muted')
            else:
                hatch(c, x + 246, top + 9, 70, 8, 'source LFO')
                c.text(x + 326, top + 13, '+24%', 13, 600)
        return f

    def limit(x, top):
        c.text(x, top + 13, 'CV stops at', 13, fill='muted')
        field(c, x + 74, top + 1, 86, 24, '±10 V', menu=True, name='CV stops at')
    row('The menu of a cable', 250, 164, [('Where both ends can do both, it says which', menu)], 40)
    e = row('A pitch or a frequency', 390, 26, [('By strength', octave(False)), ('An octave is 1 V', octave(True))], 20, down=False)
    row('Settings of the Project', 170, 26, [('From ±5 to ±100 V', limit)], 20, x=e + 10)
    c.root['height'] = c.h = y[0]
    return c


def project(pr):
    pr = copy.copy(pr)
    pr.sources = [('This track', 'Pad', [('L1', 'LFO', 'LFO 1', '1'), ('E1', 'Envelope', 'Envelope 1', '1'), ('A1', 'Shape', 'Attenuverter 1', '2'), ('U1', 'Shape', 'Quantizer 1', '2'), ('H1', 'Random', 'Hold 1', '1'), ('Z1', 'Random', 'Noise 1', '1'), ('T1', 'Sequencer', 'Gates 1', '2')]),
                  ('Notes and voices', 'Pad', [('N1', 'Note', 'Velocity', '1'), ('N2', 'Note', 'Pitch', ''), ('N3', 'Note', 'Random', '')]), pr.sources[2]]
    return pr


def pictures(add, small):
    pr = project(small)
    k = dict(tab='CV', tab_names=TABS, add='+ Module')
    add('cv-1-patch-1440x800', 1440, 800, pr, lower_h=398, content=patch, **k)
    low = [('T1', 14, 6), ('Z1', 262, 6), ('H1', 420, 6), ('U1', 612, 6), ('A1', 846, 6)]
    add('cv-2-usual-height-1440x800', 1440, 800, pr, content=lambda *a: patch(*a, places=low), **k)
    add('cv-3-smallest-1280x720', 1280, 720, pr, content=lambda *a: patch(*a, places=low[:4], small=True), **k)
    drag = ('L1', 'Out', ('cv', 'gate'), lambda J: (J['T1', 'in', 'Clock'][0] + 5, J['T1', 'in', 'Clock'][1] + 6), 'L1 LFO 1 moves T1 on by a step each time it rises above 2 V.')
    add('cv-4-dragging-a-cable-1440x800', 1440, 800, pr, lower_h=398, content=lambda *a: patch(*a, drag=drag, selected='L1'), **k)
    add('cv-5-segments-1440x800', 1440, 800, pr, lower_h=344, content=segments_open, **k)
    add('cv-6-keyframes-1440x800', 1440, 800, pr, lower_h=344, content=keyframes_open, **k)
    add('cv-7-gate-sequencer-1440x800', 1440, 800, pr, lower_h=344, content=gates_open, **k)
    three = [('Z1', 14, 8), ('H1', 156, 8), ('U1', 346, 8), ('T1', 20, 186), ('L1', 262, 200), ('A1', 440, 186)]
    add('cv-8-scope-1440x800', 1440, 800, pr, lower_h=398, content=lambda *a: patch(*a, places=three, scope=True, small=True), **k)
    import devices
    add('cv-9-scope-beside-the-chain-1440x800', 1440, 800, pr, content=scope_beside(lambda c, x, y, W, H, pr, t, room: devices.sketch(c, x, y, W, H, t)), tab_names=TABS)
