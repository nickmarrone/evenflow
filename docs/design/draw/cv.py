# SPDX-License-Identifier: AGPL-3.0-or-later
"""The CV tab: modules as strips with cables between them, the Scope (TOOL-32 to TOOL-65)."""
import copy
import math
import random

from devices import more, power
from kit import Canvas, text_width
from parts import button, chip, field, fold_button, hatch, param, segments, slider, warn_sign

TABS = ['Chain', 'CV', 'Clip', 'Scene']
KIND = {'L': 'LFO', 'E': 'Envelope', 'Q': 'Sequencer', 'F': 'Follower', 'R': 'Random', 'M': 'Macro', 'N': 'Note',
        'A': 'Shape', 'V': 'Shape', 'X': 'Shape', 'W': 'Shape', 'S': 'Shape', 'U': 'Shape', 'G': 'Sequencer', 'P': 'Sequencer', 'D': 'Sequencer', 'B': 'Sequencer', 'T': 'Sequencer',
        'Z': 'Random', 'H': 'Random', 'Y': 'Envelope', 'I': 'Envelope', 'K': 'Note', 'J': 'Note'}
ROW, FOLDED = 34, 70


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


def cable(c, a, b, kind, what='cv', n=0, opacity=.75, strong=False, floor=None):
    """Hangs as in Patch view. Notes: thicker, with a light line in it. floor: it does not hang below that."""
    dx, dy = b[0] - a[0], b[1] - a[1]
    sag = (12 + .14 * math.hypot(dx, dy)) * (1 + .08 * (n % 4))
    if floor:
        sag = max(4, min(sag, floor - 3 * (n % 4) - max(a[1], b[1])))
    x, y = dx / 2, dy / 2 + 2 * sag
    d = f'M0 0C{x * 2 / 3:.1f} {y * 2 / 3:.1f} {dx + (x - dx) * 2 / 3:.1f} {dy + (y - dy) * 2 / 3:.1f} {dx:.1f} {dy:.1f}'
    o = 1 if strong else opacity
    for col, sw in (('well', 12), ('source ' + kind, 9), ('white', 2)) if what == 'notes' else (('well', 7), ('source ' + kind, 4)):
        c.path(a[0], a[1], d, stroke=col, sw=sw, name='Cable', opacity=o)


# ---------------------------------------------------------------- the pictures in the strips
def line_of(c, x, y, w, h, f, kind, sw=2, n=90, name='Now'):
    d = 'M' + 'L'.join(f'{w * i / n:.1f} {h * (.5 - .46 * max(-1, min(1, f(i / n)))):.1f}' for i in range(n + 1))
    c.path(x, y, d, stroke=kind if ' ' in kind or kind in ('ink', 'edge', 'live', 'white', 'muted') else 'source ' + kind, sw=sw, name=name)


def steps_of(vs):
    return lambda t: vs[min(len(vs) - 1, int(t * len(vs)))]


NOISE = [((i * 7919 + 13) % 101) / 50 - 1 for i in range(64)]
HELD = [.1, .6, .6, -.3, -.3, .45, -.7, .2, .2, .8]


def p_noise(c, x, y, w, h, tilt=.5):
    """How strong each frequency is: level with white noise, falling with pink and brown, rising with blue."""
    rough = random.Random(5)
    vs = [.5 - 2 * tilt * (i / 90 - .1) + rough.uniform(-.16, .16) for i in range(91)]
    line_of(c, x, y, w, h - 14, lambda t: vs[round(t * 90)], 'Random', 1.6)
    for t, s, how in ((0, '0.1 Hz', 'left'), (.5, '10 Hz', 'centre'), (1, '1.5 kHz', 'right')):
        c.text(x + t * w, y + h - 6, s, 12, fill='muted', align=how)


def p_quantizer(c, x, y, w, h):
    """An octave of keys: the scale's notes are lit, those that sound are yellow. A click chooses."""
    kw = w / 12
    for i in range(12):
        black = i in (1, 3, 6, 8, 10)
        on = i in (0, 3, 5, 7, 10)
        fill = 'live' if i == 7 else 'source Shape' if on else 'field'
        c.box(x + i * kw + 1, y, kw - 2, h * (.6 if black else 1), fill, r=1, stroke=None if on else 'edge', name=f'Semitone {i + 1}')
        if not black:
            c.text(x + (i + .5) * kw, y + h - 9, 'C D EF G A B'[i], 12, 700 if on else 400, 'ink on light' if on else 'ink', 'centre')
        elif on:
            c.text(x + (i + .5) * kw, y + h * .6 - 9, '#', 12, 700, 'ink on light', 'centre')
    c.target(x, y, w, h, 'Scale')


def p_hold(c, x, y, w, h):
    line_of(c, x, y, w, h, steps_of(NOISE), 'edge', 1, 63)
    line_of(c, x, y, w, h, steps_of(HELD), 'Random', 2, 200)


def p_lfo(c, x, y, w, h):
    line_of(c, x, y, w, h, lambda t: math.sin(4 * math.pi * t), 'LFO')
    c.box(x + w * .62, y, 2, h, 'ink', name='Now')


def p_slew(c, x, y, w, h):
    line_of(c, x, y, w, h, lambda t: .8 if .1 < t < .55 else -.7, 'edge', 1.3, 200)
    line_of(c, x, y, w, h, lambda t: -.7 if t < .1 else -.7 + 1.5 * (1 - math.exp(-(t - .1) * 9)) if t < .55 else -.7 + 1.47 * math.exp(-(t - .55) * 7), 'Shape')


def p_compare(c, x, y, w, h):
    line_of(c, x, y, w, h, lambda t: math.sin(4 * math.pi * t), 'edge', 1.3)
    c.box(x, y + h * .32, w, 1, 'ink', name='Second')
    line_of(c, x, y, w, h, lambda t: .95 if math.sin(4 * math.pi * t) > .39 else -.95, 'Sequencer', 2, 240)


# mode: its stages as (name, where it ends, the level there), how long the gate is on, and where it is now
MODES = {
    'AD': ([('Attack', .12, 1), ('Decay', .75, 0)], .06, .3),
    'AR': ([('Attack', .3, 1), ('Release', .85, 0)], .62, .2),
    'ASR': ([('Attack', .15, 1), ('Sustain', .6, 1), ('Release', .95, 0)], .6, .4),
    'ADSR': ([('Attack', .08, 1), ('Decay', .3, .55), ('Sustain', .62, .55), ('Release', .95, 0)], .62, .45),
    'DAHDSR': ([('Delay', .1, 0), ('Attack', .18, 1), ('Hold', .3, 1), ('Decay', .45, .55), ('Sustain', .66, .55), ('Release', .95, 0)], .66, .52),
}


def p_envelope(mode):
    """The curve, and under it how long the gate is on, which is what tells the modes apart."""
    def f(c, x, y, w, h):
        stages, gate, now = MODES[mode]

        def level(t):
            at, v = 0, 0
            for name, end, to in stages:
                if t <= end:
                    k = (t - at) / (end - at)
                    return v + (to - v) * (k if to > v else (1 - math.exp(-4 * k)) / (1 - math.exp(-4)))
                at, v = end, to
            return 0
        line_of(c, x, y, w, h - 10, lambda t: 2 * level(t) - 1, 'Envelope', 2, 200)
        c.box(x, y + h - 4, w * gate, 4, 'source Sequencer', name='Gate')
        c.box(x + w * now, y, 2, h - 8, 'live', name='Now')
    return f


def p_vca(c, x, y, w, h):
    line_of(c, x, y, w, h, lambda t: 2 * t ** 3 - 1, 'Shape')
    c.dot(x + w * .7 - 4, y + h * (.5 - .46 * (2 * .7 ** 3 - 1)) - 4, 8, 'ink', name='Now')


def p_steps(c, x, y, w, h):
    vs = [.2, .8, -.4, .5, -.8, .1, .9, -.2]
    sw = w / 8
    for i, v in enumerate(vs):
        c.box(x + i * sw + 1, y + h / 2 - max(v, 0) * h / 2, sw - 2, abs(v) * h / 2, 'live' if i == 3 else 'source Sequencer', name=f'Step {i + 1}')
    c.box(x, y + h / 2, w, 1, 'edge', name='Zero')
    c.target(x, y, w, h, 'Steps')


def p_random(how):
    """How each algorithm of Random moves."""
    dice = random.Random(11)
    n = 12
    even = [dice.uniform(-.9, .9) for _ in range(n + 1)]
    walk = [0.]
    for _ in range(n):
        walk.append(max(-.9, min(.9, walk[-1] + dice.uniform(-.4, .4))))
    bell = [sum(dice.uniform(-.9, .9) for _ in range(4)) / 4 for _ in range(n + 1)]
    order = [k / 5.5 * .9 - .9 for k in dice.sample(range(12), 12)]
    fine = [dice.uniform(-.3, .3) for _ in range(61)]
    quiet = [0, 0, 0, .8, -.6, 0, 0, 0, 0, -.8, .5, .9, 0]
    chaos, q = [], [.1, 0., 20.]
    for _ in range(3000):
        q = [q[0] + .008 * 10 * (q[1] - q[0]), q[1] + .008 * (q[0] * (28 - q[2]) - q[1]), q[2] + .008 * (q[0] * q[1] - 8 / 3 * q[2])]
        chaos.append(q[0] / 21)

    def smooth(vs, t):
        t *= len(vs) - 1
        i = min(int(t), len(vs) - 2)
        k = t - i
        return vs[i] + (vs[i + 1] - vs[i]) * k * k * (3 - 2 * k)
    at = lambda vs, t: vs[min(n - 1, int(t * n))]
    moves = {
        'Drift': lambda t: smooth(even, t), 'Wander': lambda t: smooth(walk, t), 'Turbulence': lambda t: .7 * smooth(even, t) + smooth(fine, t), 'Hold': lambda t: at(even, t),
        'Bell': lambda t: at(bell, t), 'Shuffle': lambda t: at(order, t), 'Loop': lambda t: even[int(t * n) % 4] if int(t * n) != 9 else -.7,
        'Bursts': lambda t: at(quiet, t), 'Chaos': lambda t: chaos[900 + int(t * 2090)],
    }
    return lambda c, x, y, w, h: line_of(c, x, y, w, h, moves[how], 'Random', 2, 400)


ALGORITHMS = [('Drift', 'from one value to the next'), ('Wander', 'never far from the last one'), ('Turbulence', 'drift with ripples on it'), ('Hold', 'a new value at each step'), ('Bell', 'most are near the middle'),
              ('Shuffle', 'each value once, then anew'), ('Loop', 'a pattern that slowly changes'), ('Bursts', 'still, then sudden jumps'), ('Chaos', 'swings between two sides')]


ROWS = ['x..x..x.x..x.xx.', 'x...x...x...x...']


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


CHANNELS = [[.1, .9, .4, .7], [.8, .3, .3, 0], [.2, .2, .95, .5], [.6, .5, .1, .9]]
PLACES = [0, .3, .62, 1]


def level_at(ch, t):
    for i in range(3):
        if t <= PLACES[i + 1]:
            k = (t - PLACES[i]) / (PLACES[i + 1] - PLACES[i])
            return CHANNELS[ch][i] + (CHANNELS[ch][i + 1] - CHANNELS[ch][i]) * (k if ch == 1 else 0 if ch == 2 else k * k * (3 - 2 * k))
    return CHANNELS[ch][-1]


# ---------------------------------------------------------------- the strips
# A setting: what param() takes, or ('channel', name, level, '+' or '±' or a response),
# ('mix', its volts, what stands beside it).
# A channel is in the mix, which an arrow says, while its own output is free.
# Each has a jack at its left, except a choice that CV cannot make.
MIXES = [(f'Out of {k}', '', 'cv') for k in (1, 2, 3, 4)] + [('Mix', '', 'cv')]
STRIPS = {
    'Z1': dict(name='Noise', outs=[('Out', '±5 V', 'cv')], sets=[('Color', 'Pink', 'colors')], pic=p_noise, sw=176),
    'H1': dict(name='Hold', ins=[('In', 'cv'), ('Gate', 'gate')], outs=[('Out', '1.62 V', 'cv')], sets=[('Sample | Track', 'Sample', 'either'), ('Glide', '0 ms', .02)], pic=p_hold, sw=132),
    'U1': dict(name='Quantizer', ins=[('In', 'cv'), ('Gate', 'gate')], outs=[('Out', 'G4', 'notes'), ('Gate', 'on', 'gate')], sets=[('Scale', 'Minor pentatonic', 'menu'), ('Root', 'C', 'menu')], pic=p_quantizer, sw=180),
    'A1': dict(name='Attenuverter', sets=[('channel', '1', -.55, '±'), ('channel', '2', .7, '+'), ('channel', '3', .4, '+'), ('channel', '4', 0., '±'), ('mix', '-1.9 V', ('Offset', '0.0 V', .5))], sw=318, free=MIXES),
    'V1': dict(name='VCA', sets=[('channel', '1', .1, 'Exp'), ('channel', '2', .8, 'Linear'), ('channel', '3', 1., 'Linear'), ('channel', '4', 0., 'Log'), ('mix', '2.4 V', None)], sw=342, free=MIXES),
    'W1': dict(name='Rectifier', ins=[('In', 'cv')], outs=[('Positive', '0–10 V', 'cv'), ('Negative', '0–10 V', 'cv'), ('Full', '0–10 V', 'cv')], sets=[('Zero', '0.0 V', .5)], sw=130),
    'S1': dict(name='Slew', ins=[('In', 'cv')], outs=[('Out', '±10 V', 'cv')], sets=[('Rise', '40 ms', .3), ('Rise bend', '50 %', .75), ('Fall', '1.2 s', .6), ('Fall bend', '50 %', .75)], pic=p_slew, sw=276, cols=2),
    'G1': dict(name='Logic', ins=[('A', 'cv'), ('B', 'cv')], outs=[('And', '', 'gate'), ('Or', 'on', 'gate'), ('Xor', 'on', 'gate'), ('Not and', 'on', 'gate'), ('Not or', '', 'gate'), ('Not xor', '', 'gate')], sets=[('Gates | CV', 'Gates', 'either')], sw=110),
    'G2': dict(name='Logic', ins=[('A', 'cv'), ('B', 'cv')], outs=[('And', '1.2 V', 'cv'), ('Or', '4.0 V', 'cv'), ('Xor', '2.8 V', 'cv'), ('Not and', '-1.2 V', 'cv'), ('Not or', '-4.0 V', 'cv'), ('Not xor', '-2.8 V', 'cv')], sets=[('Gates | CV', 'CV', 'either')], sw=110),
    'P1': dict(name='Compare', ins=[('A', 'cv'), ('B', 'cv')], outs=[('A above B', 'on', 'gate'), ('Not above', '', 'gate')], sets=[('B', '2.0 V', .6), ('Margin', '0.1 V', .05)], pic=p_compare, sw=150),
    'D1': dict(name='Div / Mult', ins=[('In', 'gate'), ('Reset', 'gate')], outs=[('Out', 'on', 'gate')], sets=[('÷ Div | × Mult', '÷ Div', 'either'), ('By', '3', .1), ('Shift', '0', .02)], sw=150),
    'D2': dict(name='Div / Mult', ins=[('In', 'gate'), ('Reset', 'gate')], outs=[('Out', '', 'gate')], sets=[('÷ Div | × Mult', '× Mult', 'either'), ('By', '4', .15), ('Length', '50 %', .5)], sw=150),
    'B1': dict(name='Bernoulli Gate', ins=[('In', 'gate')], outs=[('Heads', '', 'gate'), ('Tails', 'on', 'gate')], sets=[('Balance', '70 %', .7), ('Change sides', '', 'off'), ('Stay on', '', 'on')], sw=140),
    'K1': dict(name='Notes to CV', ins=[('In', 'notes')], outs=[('Pitch', 'D#4', 'cv'), ('Gate', 'on', 'gate'), ('Velocity', '7.9 V', 'cv'), ('Random', '-2.1 V', 'cv')], sets=[('Puts out', 'Most recent', 'menu')], sw=176),
    'L1': dict(name='LFO 1', ins=[('Reset', 'gate')], outs=[('Out', '4.92 V', 'cv'), ('Rise', 'on', 'gate'), ('Fall', '', 'gate'), ('EOC', '', 'gate')], sets=[('Rate', '1/2', 'menu'), ('Shape', '0 %', .5), ('Phase', '90°', .25), ('Smooth', '12 %', .12)], pic=p_lfo, sw=276, cols=2),
    'E1': None,  # by its mode, below
    'Q1': dict(name='Steps 1', ins=[('Clock', 'gate'), ('Reset', 'gate')], outs=[('Out', '2.50 V', 'cv'), ('Gate', 'on', 'gate')], sets=[('Steps', '8', 'field'), ('Each step', '1/16', 'menu'), ('Direction', 'Forwards', 'menu'), ('Randomness', '0 %', .02), ('Length', '50 %', .5), ('Glide', '0 %', .02)], pic=p_steps, sw=510, cols=3),
    'F1': dict(name='Follower', outs=[('Out', '6.2 V', 'cv')], sets=[('Follows', 'Kick', 'menu'), ('Gain', '0.0 dB', .6), ('Rise', '5 ms', .2), ('Fall', '150 ms', .4)], sw=150),
    'R1': dict(name='Random', ins=[('Gate', 'gate')], outs=[('Out', '-0.8 V', 'cv')], sets=[('Algorithm', 'Wander', 'menu'), ('Rate', '1/2', 'menu'), ('Step size', '25 %', .25)], pic=p_random('Wander'), sw=176),
    'J1': dict(name='Rack LFO', outs=[('Out', '3.41 V', 'cv'), ('Gate', 'on', 'gate')], sets=[('Input', 'In 5', 'menu'), ('Passes', 'Changes', 'menu'), ('Smooth', '0 ms', .02)], sw=160),
}
STAGES = {'Delay': ('0 ms', .02), 'Attack': ('5 ms', .15), 'Hold': ('20 ms', .1), 'Decay': ('300 ms', .4), 'Sustain': ('70 %', .7), 'Release': ('200 ms', .35)}


def envelope(mode, now, *on):
    """Only the stages of its mode."""
    sets = [(n, *STAGES[n]) for n, _, _ in MODES[mode][0] if (mode, n) != ('ASR', 'Sustain')]
    cols = 3 if len(sets) > 4 else 2
    return dict(name='Envelope 1', ins=[('Gate', 'gate'), ('Velocity', 'cv')], outs=[('Out', now, 'cv')] + [(n, 'on' if n in on else '', 'gate') for n in ('Rise', 'Fall', 'EOC')],
                sets=sets, modes=(list(MODES), mode), pic=p_envelope(mode), sw=276 if cols == 2 else 390, cols=cols, buttons=(('Loop', False),))


STRIPS['E1'] = envelope('ADSR', '5.50 V')
FIXED = ('B', 'Color', 'Follows', 'Input', 'Passes', 'Puts out', 'Sample | Track', 'Gates | CV', '÷ Div | × Mult', 'Algorithm')  # no jack beside it: CV does not choose these, and B has one among the inputs


def side_width(rows, k):
    return max([text_width(r[0], 13, 600 if k else 400) for r in rows] + [text_width(r[1], 12) for r in rows if k]) + 34 if rows else 6


def per_column(H):
    return int((H - 34) // ROW)


def out_columns(s, H):
    return 1 if len(s.get('outs', ())) <= per_column(H) else 2


def width_of(tag, H, s=None):
    s = s or STRIPS[tag]
    n = out_columns(s, H)
    return max(side_width(s.get('ins', ()), 0) + s.get('sw', 0) + n * side_width(s.get('outs', ()), 1) + 12, 168 + text_width(s['name'], 15, 600) - 24)


def strip_head(c, x, y, w, tag, name, on=True, buttons=()):
    """As that of an effect, with the tag."""
    c.box(x, y + 31, w, 1, 'line', name='Line')
    power(c, x + 4, y + 3, on, name)
    if on:
        chip(c, x + 32, y + 4, 30, 23, tag, KIND[tag[0]])
    else:
        c.box(x + 32, y + 4, 30, 23, None, r=3, stroke='source ' + KIND[tag[0]], sw=1.5, name=tag + ' tag', edge=True)
        c.text(x + 47, y + 15.5, tag, 13, 700, 'source ' + KIND[tag[0]], 'centre')
    r = x + w - 30
    fold_button(c, r, y + 3, True, 26)
    r -= 28
    more(c, r, y + 3, name)
    for b, pressed in reversed(buttons):
        bw = text_width(b, 13, 600) + 16
        r -= bw + 4
        button(c, r, y + 4, bw, 24, b, pressed)
    c.text(x + 68, y + 16, name, 15, 600, 'ink' if on else 'muted', width=r - x - 70)


def socket(c, J, x, cy, tag, way, n, what, wanted):
    """A jack that cables can find. wanted: (family, the kinds of jack that take the cable, where it comes from)."""
    J[tag, way, n] = (x, cy, what)
    takes = way == 'in' and wanted and what in wanted[1]
    jack(c, x, cy, what, f'{tag} {n}', wanted[0] if takes else None, bool(wanted) and not takes and (tag, n) != wanted[2])


def ins_of(c, J, x, y, tag, rows, wanted=None):
    for i, (n, what) in enumerate(rows):
        cy = y + 34 + i * ROW + 17
        socket(c, J, x + 16, cy, tag, 'in', n, what, wanted)
        c.text(x + 31, cy, n, 13, fill='muted')


def outs_of(c, J, right, y, tag, rows, wanted=None, off=False):
    for i, (n, v, what) in enumerate(rows):
        cy = y + 34 + i * ROW + 17
        socket(c, J, right - 16, cy, tag, 'out', n, what, wanted)
        v = v and ('0 V' if off else v)
        c.text(right - 31, cy - (8 if v else 0), n, 13, 600, align='right')
        if v:
            c.text(right - 31, cy + 8, v, 12, 700 if v == 'on' else 400, 'live' if v == 'on' else 'muted', 'right')


def setting(c, J, x, y, w, tag, p, wanted=None):
    label, value, v = p[:3]
    if v == 'colors':
        segments(c, x, y + 5, ['White', 'Pink', 'Brown', 'Blue'], value, 24, 13, [(w - 2) / 4] * 4, 'Color')
        return
    if v == 'either':
        a, b = label.split(' | ')
        segments(c, x, y + 5, [a, b], value, 24, 13, [w / 2] * 2, 'What it does')
        return
    if label == 'channel':
        _, n, level, how = p
        both, menu = how == '±', how not in '+±'
        socket(c, J, x + 10, y + 17, tag, 'in', n, 'cv', wanted)
        c.text(x + 26, y + 17, n, 13, 700)
        socket(c, J, x + 50, y + 17, tag, 'in', 'Level of ' + n, 'cv', wanted)
        end = x + w - (152 if menu else 128)
        slider(c, x + 68, y + 17, end - 48 - x - 68, .5 + level / 2 if both else level, bipolar=both)
        c.target(x + 66, y + 5, end - 48 - x - 64, 24, 'Level of ' + n)
        c.text(end - 4, y + 17, f'{level * 100:.0f} %', 13, 600, align='right')
        if menu:
            field(c, end + 4, y + 5, 74, 24, how, menu=True, name='Response of ' + n)
        else:
            segments(c, end + 4, y + 5, ['+', '±'], how, 24, 13, [26, 26], 'Only adds, or turns over, ' + n)
        jx = x + w - 10
        socket(c, J, jx, y + 17, tag, 'out', 'Out of ' + n, 'cv', wanted)
        if (tag, 'Out of ' + n) not in getattr(c, 'patched', ()):
            c.path(jx - 26, y + 11, 'M4 0V11M0 7L4 11L8 7', stroke='muted', sw=1.6, name='Is in the mix')
        return
    if label == 'mix':
        jx = x + w - 10
        socket(c, J, jx, y + 17, tag, 'out', 'Mix', 'cv', wanted)
        c.text(jx - 15, y + 9, 'Mix', 13, 600, align='right')
        c.text(jx - 15, y + 25, value, 12, fill='muted', align='right')
        if v:
            setting(c, J, x, y, w - 90, tag, v, wanted)
        return
    if label not in FIXED:
        socket(c, J, x + 10, y + 17, tag, 'in', label, 'gate' if v in ('on', 'off') else 'cv', wanted)
        x, w = x + 26, w - 26
    param(c, x, y, w, (label, value, v))


def opened(c, x, y, H, tag, J=None, selected=False, on=True, wanted=None, w=None, s=None):
    """An open strip: inputs at the left, all settings, outputs at the right."""
    s, J = s or STRIPS[tag], {} if J is None else J
    w = w or width_of(tag, H, s)
    with c.area(s['name'], x, y, w, H, 'panel', r=4):
        strip_head(c, x, y, w, tag, s['name'], on, s.get('buttons', ()))
        ins, outs, sets = s.get('ins', ()), s.get('outs', ()), s['sets']
        ins_of(c, J, x, y, tag, ins, wanted)
        n, per, ow = out_columns(s, H), per_column(H), side_width(outs, 1)
        for k in range(n):
            m = math.ceil(len(outs) / n)
            outs_of(c, J, x + w - (n - 1 - k) * ow, y, tag, outs[k * m:(k + 1) * m], wanted, not on)
        sx, sw, cols = x + side_width(ins, 0) + 6, s.get('sw', 0), s.get('cols', 1)
        rows = math.ceil(len(sets) / cols)
        top = y + 34
        if 'modes' in s:
            segments(c, sx, top + 5, *s['modes'], 24, 13, [sw / 5] * 5, 'Mode')
            top += ROW - 2
        if 'pic' in s:
            ph = min(y + H - top - rows * ROW - 14, 150)
            c.box(sx, top + 5, sw, ph, 'well', r=2, name='Picture')
            s['pic'](c, sx + 4, top + 9, sw - 8, ph - 8)
            top += ph + 8
        cw = (sw - (cols - 1) * 12) / cols
        for i, p in enumerate(sets):
            setting(c, J, sx + (i // rows) * (cw + 12), top + (i % rows) * ROW, cw, tag, p, wanted)
        if selected:
            c.box(x, y, w, H, None, r=4, stroke='ink', sw=2, name='Selected')
    return x + w + 6


def folded(c, x, y, H, tag, J=None, selected=False, on=True, wanted=None, used=()):
    """Folded: the tag, all inputs, the name, all outputs, and those settings that have a cable. used: ('in' or 'out', name)."""
    s, J, w = STRIPS[tag], {} if J is None else J, FOLDED
    ins = list(s.get('ins', ())) + [(q[1], 'cv') for q in s['sets'] if q[0] == 'channel']
    outs = list(s.get('outs') or s['free'])
    for way, n in used:
        if way == 'in' and n not in [q[0] for q in ins]:
            ins.append((n, 'cv'))
        elif way == 'out' and n not in [q[0] for q in outs]:
            outs.append((n, '', 'cv'))
    with c.area(s['name'] + ', folded', x, y, w, H, 'panel', r=4):
        fold_button(c, x + 6, y + 3, False, w - 12)
        if on:
            chip(c, x + w / 2 - 16, y + 34, 32, 23, tag, KIND[tag[0]])
        else:
            c.box(x + w / 2 - 16, y + 34, 32, 23, None, r=3, stroke='source ' + KIND[tag[0]], sw=1.5, name=tag + ' tag', edge=True)
            c.text(x + w / 2, y + 45.5, tag, 13, 700, 'source ' + KIND[tag[0]], 'centre')
        for i, (n, what) in enumerate(ins):
            socket(c, J, x + 14, y + 75 + i * 25, tag, 'in', n, what, wanted)
        for i, (n, _, what) in enumerate(outs):
            socket(c, J, x + w - 14, y + 75 + i * 25, tag, 'out', n, what, wanted)
        c.text(x + w / 2, y + H - 10, s['name'], 14, 600, 'ink' if on else 'muted', up=True, width=H - 76)
        if selected:
            c.box(x, y, w, H, None, r=4, stroke='ink', sw=2, name='Selected')
    return x + w + 6


# ---------------------------------------------------------------- the wide ones
def goes_to(c, x, y, w, H, rows):
    """Folds out at the right of a strip, as a sidechain does: where its outputs go, and how strongly."""
    with c.area('Goes to', x, y + 32, w, H - 32, 'bar'):
        c.text(x + 12, y + 48, 'Goes to', 14, 600)
        button(c, x + w - 56, y + 36, 48, 24, 'Map')
        cy = y + 78
        for out, name, v in rows:
            if cy + 26 > y + H:
                break
            c.text(x + 12, cy, name, 13, 600, width=w - 24 - text_width(out, 12) - 8)
            c.text(x + w - 10, cy, out, 12, fill='muted', align='right')
            slider(c, x + 12, cy + 20, w - 100, .5 + v / 2, bipolar=True)
            c.target(x + 10, cy + 8, w - 96, 24, name + ' strength')
            c.text(x + w - 40, cy + 20, f'{v * 100:+.0f}%', 13, 600, align='right')
            button(c, x + w - 34, cy + 8, 26, 24, '±', v < 0, name='Invert ' + name)
            cy += 46


def segments_open(c, x, y, w, H, J, wanted=None, to=()):
    whole_w, gw = w, 220 if to else 0
    with c.area('Segments', x, y, w, H, 'panel', r=4):
        strip_head(c, x, y, w, 'I1', 'Segments 1', buttons=(('+ Segment', False), ('Steps', False), ('Loop', True), ('For ever', False), ('From zero', False), (f'Goes to {len(to) or 3}', bool(to))))
        if to:
            goes_to(c, x + w - gw - 78, y, gw, H, to)
        ins_of(c, J, x, y, 'I1', [('Gate', 'gate')], wanted)
        w -= gw
        outs_of(c, J, x + whole_w, y, 'I1', [('Curve', '3.62 V', 'cv'), ('Rise', 'on', 'gate'), ('Fall', '', 'gate'), ('EOC', '', 'gate')], wanted)
        px, py, pw, ph = x + 92, y + 40, w - 92 - 92, H - 40 - 74
        c.box(px, py, pw, ph, 'well', name='Curve')
        for k, v in enumerate(('10', '5', '0 V')):
            c.box(px, py + 8 + k * (ph - 16) / 2, pw, 1, 'edge' if k == 2 else 'panel', name='Volts')
            c.text(px - 5, py + 8 + k * (ph - 16) / 2, v, 12, fill='muted', align='right')
        whole = sum(s[2] for s in SHAPE)
        at, X = 0, [px]
        for s in SHAPE:
            at += s[2]
            X.append(px + pw * at / whole)
        c.box(X[3] + 1, py, X[4] - X[3] - 1, ph, 'field', name='Chosen segment')
        for k in range(1, 6):
            c.box(X[k], py, 1, ph, 'line', name='Border')
        d = 'M' + 'L'.join(f'{pw * i / 300:.1f} {8 + (ph - 16) * (1 - shape_at(i / 300)):.1f}' for i in range(301))
        c.path(px, py, d, stroke='source Envelope', sw=2.5, name='Curve now')
        for k, s in enumerate(SHAPE):
            hx, hy = X[k + 1], py + 8 + (ph - 16) * (1 - s[1])
            c.dot(hx - 5, hy - 5, 10, 'ink', name=f'End of segment {k + 1}')
            c.target(hx - 12, hy - 12, 24, 24, f'End of segment {k + 1}')
        c.box(px + pw * .52, py, 2, ph, 'live', name='Now')
        for k in range(6):  # under it a head for each segment; those of the loop have a bar
            on, wd = k == 3, X[k + 1] - X[k] - 2
            c.box(X[k] + 1, py + ph + 3, wd, 24, 'ink' if on else 'field', r=2, stroke=None if on else 'edge', name=f'Segment {k + 1}', edge=True)
            fg = 'ink on light' if on else 'ink'
            c.text(X[k] + 7, py + ph + 15, f'{k + 1}', 13, 700, fg)
            c.text(X[k] + 19, py + ph + 15, 'Hold' if k == 2 else 'Ramp', 13, 400, fg, width=wd - 20)
            c.target(X[k] + 1, py + ph + 3, wd, 24, f'Segment {k + 1}')
        c.box(X[2] + 1, py + ph - 1, X[5] - X[2] - 2, 3, 'live', name='Loop')
        yy = y + H - 38
        segments(c, x + 12, yy + 5, ['Ramp', 'Hold', 'Wait'], 'Ramp', 24, 13, [44, 44, 44], 'Kind of segment 4')
        n, X0 = 4, x + 152
        cw = (w - 152 - 76) / n
        for q in (('Level', '7.5 V', .87), ('Time', '180 ms', .4), ('Bend', '+40 %', .7), ('Glide', '0 ms', .02)):
            setting(c, J, X0, yy, cw - 12, 'I1', q, wanted)
            X0 += cw
        c.text(x + whole_w - 31, yy + 17, 'Gate 4', 13, 600, align='right')
        socket(c, J, x + whole_w - 16, yy + 17, 'I1', 'out', 'Gate of 4', 'gate', wanted)
    return x + whole_w + 6


def keyframes_open(c, x, y, w, H, J, wanted=None):
    with c.area('Keyframes', x, y, w, H, 'panel', r=4):
        strip_head(c, x, y, w, 'Y1', 'Keyframes 1', buttons=(('Add keyframe', False), ('+ Channel', False), ('Goes to 4', False)))
        lw, rw = 372, 74
        px, pw, top = x + lw, w - lw - rw, y + 36
        rh = min(50, (H - 36 - 38) / 4)
        for k, n in enumerate(('Drums', 'Pad', 'Reverb', 'Rack')):
            cy = top + k * rh + rh / 2
            socket(c, J, x + 16, cy, 'Y1', 'in', n, 'cv', wanted)
            c.text(x + 32, cy, n, 13, 600, width=54)
            slider(c, x + 126, cy, 100, level_at(k, .45))
            socket(c, J, x + 104, cy, 'Y1', 'in', 'Level of ' + n, 'cv', wanted)
            c.target(x + 122, cy - 12, 108, 24, 'Level of ' + n)
            c.text(x + 266, cy, f'{level_at(k, .45) * 100:.0f} %', 13, 600, align='right')
            field(c, x + 276, cy - 12, 84, 24, ('Smooth', 'Straight', 'Step', 'Bend')[k], menu=True, name='Way of ' + n)
            c.box(px, top + k * rh + 1, pw, rh - 2, 'well', name='Way')
            d = 'M' + 'L'.join(f'{pw * i / 500:.1f} {4 + (rh - 8) * (1 - level_at(k, i / 500)):.1f}' for i in range(500))
            c.path(px, top + k * rh, d, stroke='source Envelope', sw=2, name='Levels')
            socket(c, J, x + w - 16, cy, 'Y1', 'out', n, 'cv', wanted)
            c.text(x + w - 31, cy, f'{level_at(k, .45) * 10:.1f} V', 12, fill='muted', align='right')
        ly = top + 4 * rh + 7
        c.box(px, ly, pw, 24, 'bar', r=2, stroke='edge', name='Keyframes line', edge=True)
        for k, p in enumerate(PLACES):
            X = px + 9 + (pw - 18) * p
            c.box(px + pw * p - (1 if p == 1 else 0), top, 1, 4 * rh, 'edge', name='Keyframe')
            c.path(X, ly + 4, 'M0 0L8 8L0 16L-8 8Z', 'ink' if k == 1 else 'source Envelope', name=f'Keyframe {k + 1}', box=(.1, 16))
            c.target(X - 12, ly, 24, 24, f'Keyframe {k + 1}')
        c.box(px + pw * .45, top, 2, 4 * rh + 31, 'live', name='Position')
        cy = ly + 12
        socket(c, J, x + 16, cy, 'Y1', 'in', 'Position', 'cv', wanted)
        c.text(x + 32, cy, 'Position', 13, 600)
        slider(c, x + 126, cy, 100, .45)
        c.target(x + 122, cy - 12, 108, 24, 'Position')
        c.text(x + 266, cy, '45 %', 13, 600, align='right')
        c.text(x + lw - 22, cy, 'Passes', 13, 600, align='right')
        socket(c, J, x + lw - 10, cy, 'Y1', 'out', 'Passes', 'gate', wanted)
        c.text(x + w - 31, cy, 'Mix', 13, 600, align='right')
        socket(c, J, x + w - 16, cy, 'Y1', 'out', 'Mix', 'cv', wanted)
    return x + w + 6


def gates_open(c, x, y, w, H, J, wanted=None):
    with c.area('Gate sequencer', x, y, w, H, 'panel', r=4):
        strip_head(c, x, y, w, 'T1', 'Gates 1', buttons=(('+ Row', False), ('Length', True), ('Velocity', False), ('Chance', False), ('Repeats', False), ('Goes to 3', False)))
        ins_of(c, J, x, y, 'T1', [('Clock', 'gate'), ('Reset', 'gate')], wanted)
        top, lw, rw = y + 37, 142, 116
        px, pw = x + lw, w - lw - rw
        rows = [('Kick', ROWS[0], 16), ('Three', 'x..x..x..x..', 12), ('Hats', 'xx.xxx.xxx.xxx.x', 16)]
        rh = min(62, (H - 37 - 40) / 3)
        c.text(x + w - 65, y + 41, 'Gate', 12, fill='muted', align='right') if rh > 60 else None
        for r, (n, s, count) in enumerate(rows):
            Y = top + r * rh
            cy = Y + rh / 2
            if rh > 50:
                c.text(px - 8, cy - 13, n, 13, 600, align='right')
                field(c, px - 42, cy, 34, 24, f'{count}', name=f'Steps of {n}')
            else:
                c.text(px - 8, cy, n, 13, 600, align='right')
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
            socket(c, J, x + w - 98, cy, 'T1', 'out', n, 'gate', wanted)
            c.text(x + w - 30, cy, 'Velocity', 12, fill='muted', align='right')
            socket(c, J, x + w - 16, cy, 'T1', 'out', 'Velocity of ' + n, 'cv', wanted)
        X0, yy = x + 12, y + H - 37
        for q, wd in ((('Each step', '1/16', 'menu'), 170), (('Direction', 'Forwards', 'menu'), 186), (('Length', '100 %', .5), 150), (('Trigger', '5 ms', .04), 140)):
            setting(c, J, X0, yy, wd, 'T1', q, wanted)
            X0 += wd + 16
    return x + w + 6


WIDE = {'I1': segments_open, 'Y1': keyframes_open, 'T1': gates_open}
STRIPS['L2'], STRIPS['A2'] = dict(STRIPS['L1'], name='Slow LFO'), STRIPS['A1']
STRIPS['T1'] = dict(name='Gates 1', ins=[('Clock', 'gate'), ('Reset', 'gate')], outs=[(n, '', 'gate') for n in ('Kick', 'Three', 'Hats')] + [('Velocity of ' + n, '', 'cv') for n in ('Kick', 'Three', 'Hats')], sets=[])
STRIPS['I1'] = dict(name='Segments 1', ins=[('Gate', 'gate')], outs=[('Curve', '', 'cv')] + [(n, '', 'gate') for n in ('Rise', 'Fall', 'EOC')], sets=[])
STRIPS['Y1'] = dict(name='Keyframes 1', ins=[(n, 'cv') for n in ('Drums', 'Pad', 'Reverb', 'Rack', 'Position')], outs=[(n, '', 'cv') for n in ('Drums', 'Pad', 'Reverb', 'Rack', 'Mix')] + [('Passes', '', 'gate')], sets=[])


# ---------------------------------------------------------------- what stands beside them
def comes_in(c, x, y, w, H, J, groups, wanted=None):
    """What the track, the Project and the modular give, at the left."""
    with c.area('Comes in', x, y, w, H, 'panel', r=4):
        cy = y + 13
        for title, rows in groups:
            if cy + 34 > y + H:
                break
            c.text(x + 8, cy, title, 13, 600)
            cy += 22
            for n, what in rows:
                if cy + 12 > y + H:
                    break
                c.text(x + w - 30, cy, n, 13, fill='muted', align='right')
                socket(c, J, x + w - 14, cy, 'in', 'out', n, what, wanted)
                cy += 25
            cy += 6


def drives(c, x, y, w, H, J, rows, wanted=None):
    """What the CV moves: controls of the track, its notes, and the Hardware CV outs."""
    with c.area('Drives', x, y, w, H, 'panel', r=4):
        cy = y + 13
        for title, items in rows:
            if cy + 34 > y + H:
                break
            c.text(x + 10, cy, title, 13, 600)
            cy += 22
            for n, v, what in items:
                if cy + 12 > y + H:
                    break
                socket(c, J, x + 14, cy, 'drives', 'in', n, what, wanted)
                vw = c.text(x + w - 8, cy, v, 13, 600, align='right') if v else 0
                c.text(x + 30, cy, n, 13, width=w - 44 - vw)
                c.target(x + 28, cy - 12, w - 32, 24, 'Go to ' + n)
                cy += 25
            cy += 6


TO_PAD = [('Pad', [('Notes in', '', 'notes'), ('Volume', '-6.5 dB', 'cv'), ('Filter: Freq', '1.84 kHz', 'cv'), ('+ a control...', '', 'cv')]),
          ('Hardware CV out', [('Acid pitch', '0.58 V', 'cv'), ('Rack filter', '-1.90 V', 'cv'), ('Clock', '5.0 V', 'gate'), ('Bass pitch', '1.25 V', 'cv')])]
INTO_PAD = [('Pad', [('Notes', 'notes'), ('Launches', 'gate')]), ('Project', [('Transport', 'gate'), ('R1 Random', 'cv')]), ('Hardware CV in', [('Rack LFO', 'cv'), ('Rack gate', 'gate')])]
INTO_PROJECT = [('Project', [('Transport', 'gate'), ('Launches', 'gate')]), ('Hardware CV in', [('Rack LFO', 'cv'), ('Rack gate', 'gate'), ('Rack clock', 'gate')])]
TO_PROJECT = [('Tracks', [('Bass: Notes in', '', 'notes'), ('Keys: Volume', '-10.0 dB', 'cv'), ('Pad: Filter: Freq', '1.84 kHz', 'cv'), ('A Hall: Size', '62 %', 'cv'), ('Main: Volume', '-1.0 dB', 'cv'), ('+ a control...', '', 'cv')]),
              TO_PAD[1]]
CABLES = [(('in', 'Transport'), ('T1', 'Reset')), (('Z1', 'Out'), ('H1', 'In')), (('T1', 'Kick'), ('H1', 'Gate')), (('H1', 'Out'), ('U1', 'In')), (('T1', 'Kick'), ('U1', 'Gate')),
          (('U1', 'Out'), ('drives', 'Notes in')), (('U1', 'Out'), ('drives', 'Acid pitch')), (('L1', 'Out'), ('A1', '1')), (('A1', 'Mix'), ('drives', 'Filter: Freq')),
          (('A1', 'Mix'), ('drives', 'Rack filter')), (('H1', 'Out'), ('drives', 'Filter: Freq'))]
ORDER = ['T1', 'Z1', 'H1', 'U1', 'L1', 'A1']


def join(c, J, cables, selected=None, opacity=.8, without=None, floor=None):
    """The cables of the selected module are clear, the rest are faint: their plugs still say where they go."""
    ends, starts = {}, {}
    for n, ((a, o), (b, i)) in enumerate(cables):
        if (b, 'in', i) not in J or (a, 'out', o) not in J:  # the other end is out of sight: only the plug is seen
            if (b, 'in', i) in J:
                ends.setdefault((b, i), []).append(a if a != 'in' else 'N')
            elif (a, 'out', o) in J and a != 'in':
                starts[a, o] = J[a, 'out', o]
            continue
        p, q = J[a, 'out', o], J[b, 'in', i]
        a = o[:2] if a == 'in' and o[1].isdigit() else a  # a module of the Project
        kind = KIND[a[0]] if a != 'in' else 'Note'
        cable(c, p, q, kind, 'notes' if q[2] == p[2] == 'notes' else 'cv', n, opacity if selected in (None, a, b) else .3, floor=floor)
        ends.setdefault((b, i), []).append(a if a != 'in' else 'N')
        starts[a, o] = p
    for (a, o), p in starts.items():
        plug(c, p[0], p[1], p[2], a if a != 'in' else 'N')
    for (b, i), of in ends.items():
        if (b, i) == without:  # the pointer is on it
            continue
        q = J[b, 'in', i]
        plug(c, q[0], q[1], q[2], of[0], len(of))


def scope_button(c, x1, y, on):
    c.box(x1 - 66, y, 66, 26, 'ink' if on else 'field', r=3, stroke=None if on else 'edge', name='Scope', edge=True)
    c.path(x1 - 59, y + 13, 'M0 0C2 -7 4 -7 6 0S10 7 12 0', stroke='ink on light' if on else 'ink', sw=1.8, name='Trace')
    c.text(x1 - 41, y + 13, 'Scope', 13, 600 if on else 400, 'ink on light' if on else 'ink')
    c.target(x1 - 66, y, 66, 26, 'Scope')


def bar(c, room, rows, scope=False, whose='Pad', seen=None):
    """Beside the tabs: whose CV it is, every module in small, row by row, and the switch of the Scope."""
    x0, y, x1 = room
    y -= 1
    segments(c, x0 + 14, y, ['Pad', 'Project'], whose, 26, 13, [58, 66], 'Whose CV')
    scope_button(c, x1, y, scope)
    x, w = x0 + 150, 32
    for i, tags in enumerate(rows):
        c.box(x, y, w * len(tags) + 4, 26, 'well', r=3, stroke='ink' if seen is not None and i in seen else None, sw=1.5, name=f'Row {i + 1}')
        for k, tag in enumerate(tags):
            chip(c, x + 3 + k * w, y + 3, 30, 20, tag, KIND[tag[0]], 12)
            c.target(x + 2 + k * w, y, w, 26, 'Go to ' + tag)
        x += w * len(tags) + 10


def patch(open_ones=('Z1', 'H1', 'U1'), rows=(ORDER,), cables=CABLES, selected='U1', drag=None, scope=False, small=False, to=(), whose='Pad', seen=None):
    """rows: of modules, as in a rack; seen: which of them are in sight, where not all are.
    drag: (module, output), the kinds that take it, where the pointer is, what letting go does."""
    def f(c, x, y, W, H, pr, t, room):
        J, c.patched = {}, {a for a, b in cables}
        lw, rw = 112, 170 if small else 184
        wanted = drag and (KIND[drag[0][0][0]], drag[1], drag[0])
        bar(c, room, rows, scope, whose, seen)
        comes_in(c, x, y, lw, H, J, INTO_PAD if whose == 'Pad' else INTO_PROJECT, wanted)
        drives(c, x + W - rw, y, rw, H, J, TO_PAD if whose == 'Pad' else TO_PROJECT, wanted)
        shown = [q for i, q in enumerate(rows) if seen is None or i in seen]
        sb = 12 if len(shown) < len(rows) else 0
        rh = (H - 6 * (len(shown) - 1)) / len(shown)
        for i, order in enumerate(shown):
            Y = y + i * (rh + 6)
            c.box(x + lw + 4, Y, W - lw - rw - 8 - sb, rh, 'well', r=3, name=f'Row {i + 1}')
            X, end = x + lw + 6, x + W - rw - 6 - sb
            for tag in order:
                used = [('in', b[1]) for a, b in cables if b[0] == tag] + [('out', a[1]) for a, b in cables if a[0] == tag]
                if tag in WIDE and tag in open_ones:
                    rest = sum(FOLDED + 6 for q in order[order.index(tag) + 1:])
                    X = WIDE[tag](c, X, Y, end - X - rest, rh, J, wanted, **({'to': to} if to else {}))
                elif tag in open_ones:
                    X = opened(c, X, Y, rh, tag, J, tag == selected, wanted=wanted)
                else:
                    X = folded(c, X, Y, rh, tag, J, tag == selected, wanted=wanted, used=used)
            if X - 6 > end + 1:
                print(f'   {c.name}: the strips are {X - 6 - end:.0f} px too wide')
        if sb:  # the other rows
            bx = x + W - rw - 14
            c.box(bx, y, 8, H, 'well', r=4, name='Scroll bar')
            c.box(bx, y + H * min(seen) / len(rows), 8, H * len(seen) / len(rows), 'edge', r=4, name='Rows in sight', edge=True)
            c.target(bx - 8, y, 24, H, 'Rows')
        floor = y + H - 8
        if not drag:
            join(c, J, cables, selected, floor=floor)
            return
        join(c, J, cables, drag[0][0], without=('U1', 'In'), floor=floor)
        p, q = J[drag[0][0], 'out', drag[0][1]], drag[2](J)
        cable(c, p, q, wanted[0], strong=True)
        plug(c, q[0], q[1], p[2], drag[0][0])
        pointer(c, q[0] + 6, q[1] + 6)
        says(c, x + lw + 14, y + H - 60, drag[3], 'Let go to add it to that one. Esc cancels.')
    return f


def pointer(c, x, y):
    c.path(x, y, 'M0 0V15L4 11.5L6.5 17L9 16L6.5 10.5H11.5Z', 'white', stroke='ink on light', sw=1, name='Pointer')


def says(c, x, y, a, b):
    w = max(text_width(a, 13, 600), text_width(b, 13)) + 20
    c.flat = [e for e in c.flat if e['kind'] == 'box' and not e.get('edge') or e['box'][2] < x or e['box'][0] > x + w or e['box'][3] < y or e['box'][1] > y + 46]
    c.box(x, y, w, 46, 'ink', r=3, name='What letting go does')
    c.text(x + 10, y + 14, a, 13, 600, 'ink on light')
    c.text(x + 10, y + 33, b, 13, fill='ink on light')


# ---------------------------------------------------------------- the Scope
TRACES = [('H1', 'Hold', '1.62 V', 'Random', steps_of(HELD)), ('T1', 'Kick', 'on', 'Sequencer', None), ('U1', 'Quantizer', 'G4', 'Shape', steps_of([.1, .5, .5, -.25, -.25, .5, -.75, .25, .25, .75])),
          ('L1', 'LFO 1', '-1.90 V', 'LFO', lambda t: -.95 * math.sin(5 * math.pi * t))]
DASH = [None, [2, 3], [7, 4], [10, 3, 2, 3]]


def scope_window(c, x, y, w, H, shown=3, over=False):
    """A window over the app, moved by its head. A point is dropped on it, and no cable stays."""
    c.flat = [e for e in c.flat if e['kind'] == 'box' and not e.get('edge') or e['box'][2] < x - 6 or e['box'][0] > x + w + 6 or e['box'][3] < y - 6 or e['box'][1] > y + H + 8]
    c.targets = [t for t in c.targets if t[2] < x or t[0] > x + w or t[3] < y or t[1] > y + H]
    c.box(x - 5, y - 4, w + 10, H + 10, 'well', r=7, name='Shadow')
    with c.area('Scope', x, y, w, H, 'panel', r=5):
        c.box(x, y, w, H, None, r=5, stroke='ink', sw=1.5, name='Outline', edge=True)
        c.text(x + 14, y + 19, 'Scope', 15, 600)
        c.target(x, y, 70, 34, 'Move the Scope')
        X = x + 74
        for label, wd in (('2 beats', 78), ('±10 V', 72), ('Starts: T1', 94)):
            field(c, X, y + 7, wd, 24, label, menu=True)
            X += wd + 6
        button(c, x + w - 96, y + 7, 54, 24, 'Hold')
        c.path(x + w - 24, y + 15, 'M0 0L8 8M8 0L0 8', stroke='ink', sw=1.8, name='Close')
        c.target(x + w - 32, y + 7, 24, 24, 'Close the Scope')
        rw = 142
        px, py, pw, ph = x + 40, y + 42, w - 40 - rw - 20, H - 42 - 26
        c.box(px, py, pw, ph, 'well', name='Screen')
        for k in range(9):
            c.box(px + k * pw / 8, py, 1, ph, 'line' if k % 4 == 0 else 'panel', name='Time')
        for k, v in enumerate(('+10', '+5', '0', '-5', '-10')):
            c.box(px, py + k * ph / 4, pw, 1, 'edge' if k == 2 else 'panel', name='Volts')
            c.text(px - 5, min(max(py + k * ph / 4, py + 5), py + ph - 5), v, 12, fill='muted', align='right')
        for k, v, how in ((0, '0', 'left'), (.5, '1 beat', 'centre'), (1, '2 beats', 'right')):
            c.text(px + k * pw, py + ph + 11, v, 12, fill='muted', align=how)
        for i, (tag, name, now, kind, f) in enumerate(TRACES[:shown]):
            f = f or (lambda t: .98 if ROWS[0][min(15, int(t * 16))] == 'x' and (t * 16) % 1 < .5 else 0)
            d = 'M' + 'L'.join(f'{pw * k / 320:.1f} {ph * (.5 - .5 * f(k / 320) * (.5 if tag != "T1" else 1)):.1f}' for k in range(321))
            c.path(px, py, d, stroke='source ' + kind, sw=2, name='Trace ' + tag, dash=DASH[i])
        c.path(px - 1, py + ph * .4, 'M0 -5L7 0L0 5Z', 'ink', name='It starts here')
        bx, rh = x + w - rw - 10, ph / 4
        for i, (tag, name, now, kind, f) in enumerate(TRACES):
            Y = py + i * rh
            if i < shown:
                c.box(bx, Y, rw, rh - 5, 'ground', r=3, name='Point ' + tag)
                chip(c, bx + 6, Y + 6, 28, 20, tag, kind, 12)
                c.text(bx + 40, Y + 16, name, 13, 600, width=rw - 68)
                c.path(bx + rw - 18, Y + 12, 'M0 0L8 8M8 0L0 8', stroke='ink', sw=1.6, name='Remove')
                c.target(bx + rw - 26, Y + 4, 24, 24, 'Remove ' + tag)
                c.path(bx + 8, Y + 38, 'M0 0H24', stroke='source ' + kind, sw=2.5, name='Its line', dash=DASH[i])
                c.text(bx + 40, Y + 38, now, 13)
            elif i == shown:
                c.box(bx, Y, rw, rh - 5, 'field' if over else None, r=3, stroke='source LFO' if over else 'edge', sw=2 if over else 1, dash=None if over else [4, 3], name='Free place', edge=True)
                if not over:
                    c.text(bx + rw / 2, Y + rh / 2 - 11, 'Drag a jack', 13, fill='muted', align='centre')
                    c.text(bx + rw / 2, Y + rh / 2 + 5, 'or a plug here', 13, fill='muted', align='centre')


def with_scope(x, y, dropping=False):
    def after(c, p, pr):
        w, H = 640, 292
        scope_window(c, x, y, w, H, 3, dropping)
        if dropping:
            X, Y = x + w - 81, y + 42 + (H - 68) * .875 - 4
            plug(c, X, Y, 'cv', 'L1')
            pointer(c, X + 6, Y + 6)
            says(c, x + w - 270, y + H + 12, 'L1 LFO 1 shows in the Scope.', 'Let go to add it. Esc cancels.')
    return after


def beside_the_button(content):
    """Another tab while the Scope is open."""
    def f(c, x, y, W, H, pr, t, room):
        content(c, x, y, W, H, pr, t, (room[0], room[1], room[2] - 74))
        scope_button(c, room[2], room[1] - 1, True)
    return f


# ---------------------------------------------------------------- the sheets
def every_strip():
    c = Canvas('cv-10-every-module', 2530, 2420)
    H, y = 214, 84
    c.text(24, 28, 'Every CV module as a strip', 22, 700)
    c.text(24, 54, 'Open, with all its settings, and folded. What goes in is at the left, what comes out at the right. A picture only where it says what the module does.', 14, fill='muted')
    for title, tags in (('Level and shape', ['A1', 'V1', 'W1', 'S1']), ('Notes and voltages', ['U1', 'K1', 'J1', 'P1', 'G1', 'G2']), ('Gates and chance', ['D1', 'D2', 'B1', 'Z1', 'H1']), ('Movement', ['L1', 'E1', 'Q1', 'F1', 'R1'])):
        c.text(24, y + 8, title, 15, 600)
        x = 24
        for tag in tags:
            x = opened(c, x, y + 24, H, tag) + 8
        for tag in (q for q in tags if q not in ('G2', 'D2')):  # the same modules in their other mode
            x = folded(c, x, y + 24, H, tag)
        if x > c.w:
            print('   too wide:', title, x)
        y += H + 44
    c.text(24, y + 8, 'The Envelope in its other modes: it shows only the stages it has, and under the curve how long the gate is on', 15, 600)
    x = 24
    for mode, now, on in (('AD', '3.10 V', 'Fall'), ('AR', '6.67 V', 'Rise'), ('ASR', '10.0 V', ''), ('DAHDSR', '5.50 V', '')):
        x = opened(c, x, y + 24, H, 'E1', s=envelope(mode, now, on)) + 4
    y += H + 44
    c.text(24, y + 8, 'The wide ones: Segments, Keyframes and the Gate sequencer', 15, 600)
    x = segments_open(c, 24, y + 24, 1160, 292, {}) + 8
    keyframes_open(c, x, y + 24, 1160, 292, {})
    x = gates_open(c, 24, y + 330, 1160, 292, {}) + 8
    for tag in ('I1', 'Y1', 'T1'):
        x = folded(c, x, y + 330, 292, tag)
    y += 330 + 292 + 20
    c.text(24, y + 8, 'The algorithms of Random', 15, 600)
    for i, (n, what) in enumerate(ALGORITHMS):
        X = 24 + i * 254
        c.box(X, y + 24, 242, 100, 'well', r=2, name=n)
        p_random(n)(c, X + 6, y + 30, 230, 88)
        t = c.text(X, y + 138, n, 13, 600)
        c.text(X + t + 8, y + 138, what, 13, fill='muted')
    y += 172
    c.text(24, y + 8, 'The card of a CV level, in the Chain', 15, 600)
    level_card(c, 24, y + 24, 420)
    c.text(480, y + 8, 'What is patched straight to a Hardware CV out has its voltage exactly', 15, 600)
    for i, (n, v, tag, what, note) in enumerate((('Acid pitch', '0.58 V', 'U1', 'cv', 'Exactly U1 Out'), ('Clock', '5.0 V', 'T1', 'gate', 'Exactly T1 Kick'), ('Rack filter', '5.0 V', 'A1', 'cv', 'Asks for 7.2 V: cut off'))):
        cy = y + 40 + i * 34
        c.box(480, cy - 15, 420, 30, 'panel', r=3, name=n)
        plug(c, 496, cy, what, tag)
        c.text(516, cy, n, 13, 600)
        c.text(670, cy, v, 13, 600, align='right')
        if i == 2:
            warn_sign(c, 686, cy, 11)
        c.text(704, cy, note, 13, fill='warning' if i == 2 else 'muted')
    c.root['height'] = c.h = y + 24 + 168 + 24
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
    c = Canvas('cv-11-every-state', 1180, 1500)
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

    def m(fold=False, foc=False, **k):
        def f(x, top):
            (folded if fold else opened)(c, x, top, 172, 'W1', **k)
            if foc:
                focus(c, x, top, FOLDED if fold else width_of('W1', 172), 172)
        return f
    wide = round(width_of('W1', 172))
    row('Module, open', wide, 172, [('As it is', m()), ('Selected', m(selected=True)), ('Switched off', m(on=False)), ('Keyboard focus', m(foc=True))], 14)
    row('Module, folded', FOLDED, 172, [('As it is', m(True)), ('Selected', m(True, selected=True)), ('Switched off', m(True, on=False)), ('Keyboard focus', m(True, True))], 40)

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
                  ('Notes and voices', 'Pad', [('N1', 'Note', 'Velocity', '1'), ('N2', 'Note', 'Pitch', ''), ('N3', 'Note', 'Random', '')]), (*pr.sources[2][:2], list(pr.sources[2][2]) + [('L2', 'LFO', 'Slow LFO', '2'), ('A2', 'Shape', 'Attenuverter 2', '2')])]
    return pr


def pictures(add, small):
    import devices
    pr = project(small)
    k = dict(tab='CV', tab_names=TABS, add='+ Module')
    size = (1440, 800, pr)
    add('cv-1-patch-1440x800', *size, content=patch(), **k)
    add('cv-2-all-folded-1440x800', *size, content=patch((), rows=[ORDER + ['E1', 'V1', 'G1', 'B1', 'D1']]), **k)
    add('cv-3-smallest-1280x720', 1280, 720, pr, content=patch(('H1', 'U1'), small=True), **k)
    drag = (('L1', 'Out'), ('cv', 'gate'), lambda J: J['U1', 'in', 'In'], 'L1 LFO 1 and H1 Hold, added up, go into U1 Quantizer.')
    add('cv-4-dragging-a-cable-1440x800', *size, content=patch(drag=drag, selected='L1'), **k)
    wide = lambda tag, cables, **q: patch((tag,), [[tag, 'V1', 'A1']], [(('in', 'Notes' if tag != 'T1' else 'Transport'), (tag, 'Gate' if tag == 'I1' else 'Reset' if tag == 'T1' else 'Position'))] * (tag != 'Y1') + cables, tag, **q)
    add('cv-5-segments-1440x800', *size, lower_h=344, content=wide('I1', [(('I1', 'Curve'), ('V1', '1')), (('I1', 'Curve'), ('drives', 'Volume')), (('V1', 'Mix'), ('drives', 'Rack filter')), (('I1', 'EOC'), ('drives', 'Clock'))],
        to=[('Curve', 'V1 VCA: 1', 1.), ('Curve', 'Pad: Volume', .6), ('EOC', 'Clock', 1.)]), **k)
    add('cv-6-keyframes-1440x800', *size, lower_h=344, content=wide('Y1', [(('in', 'Rack LFO'), ('Y1', 'Position')), (('Y1', 'Pad'), ('drives', 'Volume')), (('Y1', 'Rack'), ('drives', 'Rack filter')), (('Y1', 'Reverb'), ('A1', '1')), (('A1', 'Mix'), ('drives', 'Filter: Freq'))]), **k)
    add('cv-7-gate-sequencer-1440x800', *size, lower_h=344, content=wide('T1', [(('T1', 'Kick'), ('drives', 'Clock')), (('T1', 'Velocity of Kick'), ('V1', '1')), (('V1', 'Mix'), ('drives', 'Volume'))]), **k)
    add('cv-8-scope-1440x800', *size, content=patch(selected='L1', scope=True), after=with_scope(400, 98, True), **k)
    add('cv-9-scope-over-the-chain-1440x800', *size, content=beside_the_button(lambda c, x, y, W, H, pr, t, room: devices.sketch(c, x, y, W, H, t)), tab_names=TABS, after=with_scope(400, 98))
    rack = [ORDER[:4], ['L1', 'A1', 'V1'], ['D1', 'E1', 'G1', 'B1']]
    more = CABLES + [(('in', 'R1 Random'), ('A1', '2')), (('T1', 'Kick'), ('D1', 'In')), (('D1', 'Out'), ('E1', 'Gate')), (('E1', 'Out'), ('V1', '1')), (('L1', 'Out'), ('V1', '1')), (('A1', 'Out of 3'), ('V1', '2')), (('V1', 'Mix'), ('drives', 'Volume')), (('D1', 'Out'), ('drives', 'Clock'))]
    add('cv-13-expanded-1440x800', *size, lower_h='all', content=patch(('Z1', 'H1', 'U1', 'L1', 'A1', 'D1', 'E1'), rack, more, 'A1'), **k)
    add('cv-14-one-row-of-three-1440x800', *size, content=patch(('L1', 'A1'), rack, more, 'A1', seen=[1]), **k)
    whole = [(('in', 'Transport'), ('Q1', 'Reset')), (('Q1', 'Out'), ('drives', 'Bass: Notes in')), (('F1', 'Out'), ('drives', 'Keys: Volume')), (('R1', 'Out'), ('A2', '1')), (('L2', 'Out'), ('A2', '2')),
             (('A2', 'Mix'), ('drives', 'Pad: Filter: Freq')), (('A2', 'Mix'), ('drives', 'Rack filter')), (('in', 'Rack gate'), ('R1', 'Gate'))]
    add('cv-15-project-1440x900', 1440, 900, pr, lower_h=470, content=patch(('Q1', 'R1', 'L2', 'A2'), [['Q1', 'F1', 'R1'], ['L2', 'A2']], whole, 'A2', whose='Project'), title=('Project', 'CV for all tracks', 'Neutral'), **k)
