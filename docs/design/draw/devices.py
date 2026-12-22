# SPDX-License-Identifier: AGPL-3.0-or-later
"""The Chain tab: a card for every kind of Device, open or folded."""
import math

from parts import arrow_down, button, chip, field, fold_button, hatch, map_mark, meter_pair, param, segments, slider, volt_bar, warn_sign
from kit import text_width

L1 = ('L1', 'LFO', 'Offset', .34, .82)
F1 = ('F1', 'Follower', 'Range', .2, .7)
E1 = ('E1', 'Envelope', 'Offset', .64, .9)

UTILITY = [('Sides', 'As they are', 'menu'), ('Phase Left', '', 'off'), ('Phase Right', '', 'off'), ('Width', '100 %', .5), ('Gain', '0.0 dB', .7)]
EQ3 = [('Low', '0.0 dB', .7), ('Mid', '-2.0 dB', .6), ('High', '+1.5 dB', .75), ('Kill Low', '', 'off'), ('Kill Mid', '', 'off'), ('Kill High', '', 'off'), ('Low Split', '250 Hz', .35), ('High Split', '2.5 kHz', .65), ('Slope', '24 dB', 'menu')]
FILTER = [('Type', 'Low pass', 'menu'), ('Slope', '24 dB', 'menu'), ('Frequency', '1.84 kHz', .58, L1), ('Resonance', '31 %', .31), ('Drive', '4.0 dB', .3),
          ('Envelope', '0 %', .5), ('Attack', '10 ms', .2), ('Release', '200 ms', .4), ('LFO', '0 %', .5), ('LFO Wave', 'Sine', 'menu'),
          ('LFO Sync', '', 'on'), ('LFO Cycle', '1/4', 'menu'), ('LFO Rate', '1.0 Hz', .4), ('Stereo Phase', '0°', .02), ('Mix', '100 %', 1)]
DELAY = [('Sync', '', 'on'), ('Link', '', 'on'), ('Left Note', '3/16', 'menu'), ('Right Note', '3/16', 'menu'), ('Offset', '0 %', .5),
         ('Feedback', '42 %', .42, F1), ('Ping-pong', '', 'off'), ('Change', 'Fade', 'menu'), ('Freeze', '', 'off'), ('Mix', '25 %', .25),
         ('Low Cut', '', 'on'), ('Low Cut Freq', '180 Hz', .3), ('High Cut', '', 'on'), ('High Cut Freq', '7.2 kHz', .8)]
REVERB = [('Pre-delay', '12 ms', .15), ('Size', '62 %', .62), ('Decay', '2.4 s', .5), ('Early', '-6.0 dB', .6), ('Density', '80 %', .8), ('Damping Low', '0 %', 0.), ('Damping Low Freq', '200 Hz', .3),
          ('Damping High', '50 %', .5), ('Damping High Freq', '5.0 kHz', .7), ('Low Cut', '80 Hz', .2), ('High Cut', '12 kHz', .9), ('Width', '100 %', .5), ('Freeze', '', 'off'), ('Mix', '30 %', .3)]
COMPRESSOR = [('Threshold', '-18.0 dB', .5), ('Ratio', '4.0:1', .4), ('Ratio inf:1', '', 'off'), ('Knee', '6.0 dB', .3), ('Attack', '8 ms', .3), ('Release', '120 ms', .45), ('Auto Release', '', 'off'),
              ('Detect', 'Peak', 'menu'), ('Make-up', '4.0 dB', .3), ('Auto Make-up', '', 'off'), ('Look Ahead', '0 ms', 'menu'), ('Mix', '100 %', 1)]
SIDECHAIN = [('Source', 'Kick', 'menu'), ('Tap point', 'Before effects', 'menu'), ('Gain', '0.0 dB', .7), ('Listen', '', 'button')]
SIDE_CUTS = [('Sidechain Mix', '100 %', 1), ('Low Cut', '', 'on'), ('Low Cut Freq', '60 Hz', .15), ('High Cut', '', 'on'), ('High Cut Freq', '200 Hz', .35)]
PLUGIN = [('Detune', '12 ct', .4), ('Attack', '480 ms', .55), ('Release', '2.1 s', .7), ('Spread', '64 %', .64, E1), ('Level', '-3.0 dB', .8)]
BAND = [('4 On', '', 'on'), ('4 Type', 'Bell', 'menu'), ('4 Freq', '1.2 kHz', .55), ('4 Gain', '+3.2 dB', .65), ('4 Q', '1.1', .4), ('4 Sides', 'Both', 'menu')]


def grid_of(c, x, y, w, per, ps, gap=12):
    """Settings in columns of so many rows."""
    cols = max(1, math.ceil(len(ps) / per))
    cw = (w - gap * (cols + 1)) / cols
    for i, q in enumerate(ps):
        param(c, x + gap + (i // per) * (cw + gap), y + (i % per) * 34, cw, q)


def width_for(ps, per, least=0, col=142):
    cols = math.ceil(len(ps) / per)
    return max(least, cols * col + (cols + 1) * 12)


# ---------------------------------------------------------------- cards
def power(c, x, y, on, name):
    c.dot(x + 6, y + 6, 14, 'live' if on else None, None if on else 'edge', 2, name + ' on', edge=True)
    if on:
        c.box(x + 12, y + 9, 2, 5, 'ink on light', name='On')
    c.target(x, y, 26, 26, name + ' On')


def more(c, x, y, name):
    for k in range(3):
        c.dot(x + 5 + k * 6, y + 11, 4, 'ink', name='More')
    c.target(x, y, 26, 26, name + ' menu')


def head(c, x, y, w, name, on=True, states=True, presets=True, state='A', buttons=()):
    c.box(x, y + 31, w, 1, 'line', name='Line')
    power(c, x + 4, y + 3, on, name)
    r = x + w - 30
    fold_button(c, r, y + 3, True, 26)
    r -= 28
    more(c, r, y + 3, name)
    if presets and w > 260:
        r -= 78
        c.box(r, y + 4, 74, 24, 'field', r=3, stroke='edge', name='Presets', edge=True)
        c.text(r + 8, y + 16, 'Presets', 13)
        arrow_down(c, r + 58, y + 16)
        c.target(r, y + 4, 74, 24, name + ' Presets')
    if states and w > 260:
        r -= 56
        segments(c, r, y + 4, ['A', 'B'], state, 24, 13, [26, 26], 'State A or B')
    for b in buttons:
        bw = text_width(b, 13) + 16
        r -= bw + 4
        button(c, r, y + 4, bw, 24, b)
    c.text(x + 32, y + 16, name, 15, 600, 'ink' if on else 'muted', width=r - x - 36)


def card(c, x, y, w, H, name, ps, picture=None, selected=False, **k):
    """An open card: its settings in columns, under a picture where there is height."""
    with c.area(name, x, y, w, H, 'panel', r=4):
        head(c, x, y, w, name, **k)
        top = 33
        if picture and H > 300:
            ph = 96 if H < 420 else 128
            PICTURES[picture](c, x + 12, y + 40, w - 24, ph)
            top = 46 + ph
        grid_of(c, x, y + top, w, max(1, int((H - top - 1) // 34)), ps)
        if selected:
            c.box(x, y, w, H, None, r=4, stroke='ink', sw=2, name='Selected')
    return x + w + 6


def card_width(ps, H, picture=None, least=0):
    top = 33 if not (picture and H > 300) else 46 + (96 if H < 420 else 128)
    return width_for(ps, max(1, int((H - top - 1) // 34)), least)


def folded(c, x, y, H, name, on=True, selected=False, w=40, level=.6, state=None):
    with c.area(name + ', folded', x, y, w, H, 'panel', r=4):
        fold_button(c, x + 6, y + 3, False)
        power(c, x + 7, y + 32, on, name)
        c.text(x + 11, y + H - 10, name, 14, 600, 'ink' if on else 'muted', up=True)
        if state:  # in place of the level: Frozen, Loading, Crashed or Missing
            bad = state in ('Crashed', 'Missing')
            c.box(x + 21, y + 62, 16, H - 72, 'ink' if state == 'Frozen' else 'warning' if bad else None, r=2, stroke=None if state == 'Frozen' or bad else 'edge', dash=None if state == 'Frozen' or bad else [3, 3], name=state, edge=True)
            c.text(x + 27, y + H - 16 + (0 if bad else 2), state, 12, 600, 'ink' if state == 'Loading' else 'ink on light', up=True)
            if bad:
                warn_sign(c, x + 25, y + 70, 8, 'ink on light')
        elif not on:
            c.text(x + w / 2, y + 66, 'Off', 13, 600, 'muted', 'centre')
        else:
            meter_pair(c, x + 23, y + 64, H - 74, level, 5)
        if selected:
            c.box(x, y, w, H, None, r=4, stroke='ink', sw=2, name='Selected')
    return x + w + 6


def notes_card(c, x, y, H, ports='All ports', ch='All ch', out='No port', outch='Ch 1'):
    w = 116
    with c.area('Notes', x, y, w, H, 'panel', r=4):
        c.text(x + 10, y + 14, 'Notes in', 14, 600)
        field(c, x + 8, y + 27, w - 16, 24, ports, menu=True)
        field(c, x + 8, y + 54, 56, 24, ch, menu=True)
        field(c, x + 67, y + 54, 41, 24, 'Auto', name='Monitor Auto')
        c.text(x + 10, y + 96, 'Notes out', 14, 600)
        field(c, x + 8, y + 109, w - 16, 24, out, menu=True)
        field(c, x + 8, y + 136, w - 16, 24, outch, menu=True)
        c.text(x + 10, y + 176, 'The Instrument' if out == 'No port' else 'To the port', 13, fill='muted')
        c.text(x + 10, y + 192, 'plays' if out == 'No port' else 'and channel', 13, fill='muted')
    return x + w + 6


def section(c, x, y, w, H, title, ps, name, note=None):
    """A part that folds out at a card's right: a sidechain, or a plugin's outputs."""
    with c.area(name + ' ' + title, x, y, w, H, 'bar', r=4):
        c.text(x + 12, y + 16, title, 14, 600)
        fold_button(c, x + w - 30, y + 3, True, 26)
        c.box(x, y + 31, w, 1, 'line', name='Line')
        per = max(1, int((H - 34) // 34))
        grid_of(c, x, y + 33, w, per, ps)
        if note:
            c.text(x + 90, y + 17, note, 13, fill='muted')


# ---------------------------------------------------------------- pictures
def well(c, x, y, w, h):
    c.box(x, y, w, h, 'well', r=2, name='Picture')
    for k in (.25, .5, .75):
        c.box(x, y + h * k, w, 1, 'panel', name='Line')


def curve(c, x, y, w, h, f, colour='ink', sw=2, name='Curve'):
    d = 'M' + 'L'.join(f'{w * i / 90:.1f} {h * (1 - max(.02, min(.98, f(i / 90)))):.1f}' for i in range(91))
    c.path(x, y + h * (1 - max(f(i / 90) for i in range(91))) * 0, d, stroke=colour, sw=sw, name=name)


def pic_eq(c, x, y, w, h):
    well(c, x, y, w, h)
    curve(c, x, y, w, h, lambda t: .5 + .0 * t - .08 * math.exp(-((t - .5) / .2) ** 2) + .1 / (1 + math.exp(-(t - .7) * 30)))
    for t in (.35, .65):
        c.box(x + w * t, y, 1, h, 'edge', name='Split')


def pic_filter(c, x, y, w, h):
    well(c, x, y, w, h)
    curve(c, x, y, w, h, lambda t: .6 + .22 * math.exp(-((t - .55) / .06) ** 2) - max(0, t - .56) * 2.4)


def pic_delay(c, x, y, w, h):
    well(c, x, y, w, h)
    v, t = .9, .06
    while t < .97 and v > .04:
        c.box(x + w * t, y + h * (1 - v), 5, h * v, 'ink' if t < .1 else 'muted', name='Echo')
        t += .115
        v *= .66


def pic_reverb(c, x, y, w, h):
    well(c, x, y, w, h)
    for i in range(6):
        c.box(x + 8 + i * 7, y + h * (.2 + i * .06), 2, h * (.8 - i * .06), 'muted', name='Early')
    curve(c, x, y, w, h, lambda t: .02 if t < .12 else .82 * math.exp(-(t - .12) * 3.2))


def pic_compressor(c, x, y, w, h):
    a = min(h * 1.3, w * .42)
    well(c, x, y, a, h)
    curve(c, x, y, a, h, lambda t: t * .95 if t < .55 else .5225 + (t - .55) * .25)
    c.box(x + a * .55, y, 1, h, 'edge', name='Threshold')
    c.dot(x + a * .74 - 4, y + h * (1 - .57) - 4, 8, 'live', name='Level now')
    c.box(x + a + 8, y, 12, h, 'well', name='Turned down now')
    c.box(x + a + 8, y, 12, h * .3, 'live', name='Turned down')
    bx = x + a + 28
    well(c, bx, y, w - a - 28, h)
    curve(c, bx, y, w - a - 28, h, lambda t: .95 - .35 * abs(math.sin(t * 13)) * math.exp(-((t * 4) % 1) * 1.5), 'live', name='Turned down over time')


PICTURES = {'EQ': pic_eq, 'Filter': pic_filter, 'Delay': pic_delay, 'Reverb': pic_reverb, 'Compressor': pic_compressor}
PEQ_BANDS = [(.08, .3, 1), (.2, .5, 0), (.31, .5, 0), (.5, .72, 1), (.62, .5, 0), (.73, .5, 0), (.84, .36, 1), (.95, .5, 0)]


def peq(c, x, y, w, H, selected=False):
    """The parametric EQ: the picture has the handles, and beside it is the chosen band."""
    with c.area('Parametric EQ', x, y, w, H, 'panel', r=4):
        head(c, x, y, w, 'Parametric EQ')
        rw = 286
        pw, ph = w - rw - 20, H - 40 - 36
        px, py = x + 12, y + 40
        well(c, px, py, pw, ph)
        curve(c, px, py, pw, ph, lambda t: .5 - .5 * math.exp(-t * 26) + .22 * math.exp(-((t - .5) / .09) ** 2) - .15 / (1 + math.exp(-(t - .84) * 26)), sw=2.5)
        c.text(px + 5, py + ph - 9, '20 Hz', 12, fill='muted')
        c.text(px + pw - 5, py + ph - 9, '20 kHz', 12, fill='muted', align='right')
        for i, (a, b, on) in enumerate(PEQ_BANDS):
            hx, hy = px + pw * a, py + ph * (1 - b)
            sel = i == 3
            c.dot(hx - 10, hy - 10, 20, 'ink' if sel else 'panel', None if sel else 'ink' if on else 'edge', 2, f'Band {i + 1}', edge=True)
            c.text(hx, hy, str(i + 1), 12, 700 if on else 400, 'ink on light' if sel else 'ink' if on else 'muted', 'centre')
            c.target(hx - 12, hy - 12, 24, 24, f'Band {i + 1} handle')
        by = y + H - 31
        button(c, px, by, 60, 24, 'Listen')
        c.text(px + 74, by + 12, 'Spectrum', 13, fill='muted')
        segments(c, px + 74 + 58, by, ['Off', 'Before', 'After'], 'After', 24, 13, [34, 50, 42], 'Spectrum')
        bx = x + w - rw
        for i in range(8):
            on = PEQ_BANDS[i][2]
            button(c, bx + i * 34, y + 38, 31, 24, str(i + 1), i == 3, name=f'Band {i + 1}', weight=600 if on else 400)
            if on:
                c.box(bx + i * 34 + 6, y + 58, 19, 2, 'ink on light' if i == 3 else 'live', name='Band is on')
        per = max(3, int((H - 66) // 34))
        grid_of(c, bx - 12, y + 66, rw + 12, per if per < 7 else 7, BAND + [('Output', '0.0 dB', .6)])
        if selected:
            c.box(x, y, w, H, None, r=4, stroke='ink', sw=2, name='Selected')
    return x + w + 6


def plugin(c, x, y, w, H, name, ps, buttons=('Editor', 'Parameters...', 'Outputs...'), sections=(), instrument=False, **k):
    """A plugin: the settings that the user chose, and its own windows."""
    tail = sum(q[1] + 4 for q in sections)
    full = w + tail
    with c.area(name, x, y, full, H, 'panel', r=4):
        head(c, x, y, full, name, buttons=('Replace...',) if instrument and full > 420 else (), **k)
        bw = 104
        for i, b in enumerate(buttons):
            button(c, x + 12, y + 38 + i * 28, bw, 24, b)
        c.text(x + 12, y + 38 + len(buttons) * 28 + 12, 'Plugin', 13, fill='muted')
        grid_of(c, x + bw + 6, y + 33, w - bw - 6, max(1, int((H - 34) // 34)), ps)
        sx = x + w
        for title, sw, body in sections:
            body(c, sx, y + 34, sw, H - 38, title)
            sx += sw + 4
    return x + full + 6


def sketch(c, x, y, W, H, t):
    """A short chain, for the pictures of the frame."""
    audio = t.kind == 'Audio'
    if not audio:
        x = notes_card(c, x, y, H)
        w = card_width(PLUGIN, H, least=190)
        x = card(c, x, y, w, H, 'Instrument', PLUGIN)
    rest = [('Filter', FILTER), ('Delay', DELAY)]
    end = x + (W - (0 if audio else 116 + 12 + 190))
    for i, (n, ps) in enumerate(rest):
        w = card_width(ps, H, n)
        if x + w > end - 46 * (3 - i):
            x = folded(c, x, y, H, n)
        else:
            x = card(c, x, y, w, H, n, ps, n)
    x = folded(c, x, y, H, 'Reverb')
    folded(c, x, y, H, 'Utility', False)


def chain_strip(c, room, names, seen, off=()):
    """The whole chain in small, beside the tabs: a click goes to a Device."""
    x0, y, x1 = room
    x0 += 10
    n = len(names)
    w = min(84, (x1 - x0) / n)
    c.box(x0, y, w * n, 26, 'well', r=3, name='The whole chain')
    for i, s in enumerate(names):
        c.box(x0 + i * w + 2, y + 4, w - 4, 18, None if s in off else 'panel', r=2, stroke='edge', dash=[3, 3] if s in off else None, name=s, edge=True)
        c.text(x0 + i * w + w / 2, y + 13, s, 12, fill='muted' if s in off else 'ink', align='centre', width=w - 10)
        c.target(x0 + i * w, y, w, 26, 'Go to ' + s)
    a, b = seen
    c.box(x0 + a * w, y, (b - a + 1) * w, 26, None, r=3, stroke='ink', sw=2, name='In sight')


NAMES = ['Synth', 'Utility', 'EQ', 'Parametric EQ', 'Compressor', 'Filter', 'Delay', 'Reverb']


def eight(c, x, y, W, H, pr, t, room):
    """Eight Devices on a laptop: two open, the others folded, two of them selected."""
    chain_strip(c, room, NAMES, (0, 7), ('Utility',))
    x = notes_card(c, x, y, H)
    x = folded(c, x, y, H, 'Synth', level=.7)
    x = folded(c, x, y, H, 'Utility', False)
    x = folded(c, x, y, H, 'EQ', selected=True)
    x = folded(c, x, y, H, 'Parametric EQ', selected=True)
    x = folded(c, x, y, H, 'Compressor')
    x = card(c, x, y, card_width(FILTER, H), H, 'Filter', FILTER, 'Filter')
    x = card(c, x, y, card_width(DELAY, H), H, 'Delay', DELAY, 'Delay')
    folded(c, x, y, H, 'Reverb')


def all_open(c, x, y, W, H, pr, t, room):
    """The lower area fills the window: every effect with its picture and all its settings, in two rows."""
    chain_strip(c, room, NAMES, (0, 7), ('Utility',))
    h = (H - 6) / 2
    X = notes_card(c, x, y, h)
    X = plugin(c, X, y, 300, h, 'Synth', PLUGIN, instrument=True)
    X = card(c, X, y, 214, h, 'Utility', UTILITY, on=False)
    X = card(c, X, y, card_width(EQ3, h, 'EQ', 330), h, 'EQ', EQ3, 'EQ')
    peq(c, X, y, x + W - X, h)
    y2 = y + h + 6
    cw = card_width(COMPRESSOR, h, 'Compressor', 330)
    X = x
    with c.area('Compressor and sidechain', X, y2, cw + 178, h, 'panel', r=4):
        card(c, X, y2, cw + 178, h, 'Compressor', [], None)
        PICTURES['Compressor'](c, X + 12, y2 + 40, cw - 24, 128)
        grid_of(c, X, y2 + 174, cw, int((h - 176) // 34), COMPRESSOR)
        section(c, X + cw, y2 + 34, 174, h - 38, 'Sidechain', SIDECHAIN + SIDE_CUTS, 'Compressor')
    X += cw + 184
    fw = card_width(FILTER, h, 'Filter')
    X = card(c, X, y2, fw, h, 'Filter', FILTER, 'Filter')
    X = card(c, X, y2, card_width(DELAY, h, 'Delay'), h, 'Delay', DELAY, 'Delay')
    X = card(c, X, y2, card_width(REVERB, h, 'Reverb'), h, 'Reverb', REVERB, 'Reverb')


# ---------------------------------------------------------------- a plugin with a sidechain and outputs
def side(c, x, y, w, H, title):
    section(c, x, y, w, H, title, SIDECHAIN, 'Plugin', '1 block late')


def outputs(c, x, y, w, H, title):
    with c.area('Outputs', x, y, w, H, 'bar', r=4):
        c.text(x + 12, y + 16, 'Outputs', 14, 600)
        c.text(x + 70, y + 17, '2 of 6 not heard', 13, fill='muted')
        fold_button(c, x + w - 30, y + 3, True, 26)
        c.box(x, y + 31, w, 1, 'line', name='Line')
        rows = [('Main', 'this track'), ('Kick', 'Kick out'), ('Snare', 'Snare out'), ('Hats', 'Hats out'), ('Toms', 'not heard'), ('Room', 'not heard')]
        per = 3
        cw = (w - 24) / 2
        for i, (a, b) in enumerate(rows):
            xx, yy = x + 12 + (i // per) * cw, y + 46 + (i % per) * 24
            c.text(xx, yy, a, 13)
            c.text(xx + 44, yy, b, 13, fill='muted' if b != 'not heard' else 'ink', width=cw - 62)
            if b == 'not heard':
                warn_sign(c, xx + 98, yy, 9, name='Not heard')
        button(c, x + 12, y + H - 32, w - 24, 24, 'Add tracks for outputs')


def with_plugins(c, x, y, W, H, pr, t, room):
    chain_strip(c, room, ['Drum machine', 'Bus glue', 'Tape echo', 'Reverb'], (0, 3))
    x = notes_card(c, x, y, H)
    x = plugin(c, x, y, 268, H, 'Drum machine', [('Tune', '0 st', .5), ('Decay', '340 ms', .4), ('Drive', '12 %', .12), ('Kit', 'Room', 'menu'), ('Level', '-3.0 dB', .8)],
               sections=[('Outputs', 274, outputs)], instrument=True)
    x = plugin(c, x, y, 250, H, 'Bus glue', [('Amount', '35 %', .35), ('Speed', '20 ms', .3), ('Tone', '0.50', .5), ('Mix', '100 %', 1)], buttons=('Editor', 'Parameters...'), sections=[('Sidechain', 184, side)])
    w = 214
    with c.area('Tape echo', x, y, w, H, 'panel', r=4):
        head(c, x, y, w, 'Tape echo', states=False, presets=False)
        warn_sign(c, x + 14, y + 54, 16)
        c.text(x + 38, y + 54, 'It crashed', 15, 600, 'warning')
        c.text(x + 14, y + 80, 'The track plays on without it.', 13)
        c.text(x + 14, y + 98, 'Its settings are kept.', 13)
        button(c, x + 14, y + 118, 90, 28, 'Reload', size=14)
    x += w + 6
    folded(c, x, y, H, 'Reverb')


# ---------------------------------------------------------------- the CV Devices
def cv_devices(c, x, y, W, H, pr, t, room):
    chain_strip(c, room, ['Pitch and gate', 'CV level', 'Clock'], (0, 2))
    x = notes_card(c, x, y, H)
    set_ = [('Voices', '2 voices', 'menu'), ('Next voice', 'Rotate', 'menu'), ('Ref note', 'C4', 'field'), ('Transpose', '0 st', .5), ('Fine tune', '0.0 ct', .5), ('Bend range', '2 st', .2), ('Gate level', '5.0 V', .5),
            ('Vel max', '5.0 V', .5), ('Retrigger', '1.0 ms', .1)]
    ws = width_for(set_, max(1, int((H - 34) // 34)), col=136)
    w = ws + 470
    with c.area('Pitch and gate', x, y, w, H, 'panel', r=4):
        head(c, x, y, w, 'Pitch and gate', buttons=('Replace...',))
        grid_of(c, x, y + 33, ws, max(1, int((H - 34) // 34)), set_)
        vx = x + ws
        c.box(vx - 2, y + 40, 1, H - 48, 'line', name='Line')
        cols = [(8, 'Voice'), (52, 'Pitch'), (136, 'Gate'), (220, 'Velocity'), (308, 'Added to the pitch')]
        for dx, s in cols:
            c.text(vx + dx, y + 45, s, 13, fill='muted')
        for i in range(2):
            cy = y + 72 + i * 32
            chip(c, vx + 6, cy - 12, 32, 24, f'V{i + 1}', 'Note')
            c.target(vx + 6, cy - 12, 32, 24, f'Voice {i + 1}')
            for dx, s in ((52, ('CV 1', 'CV 7')[i]), (136, ('CV 2', 'CV 8')[i]), (220, 'None')):
                field(c, vx + dx, cy - 12, 78, 24, s, menu=True, name=f'Voice {i + 1} output')
            m = ('LFO', 'Offset', .4, .6) if i < 1 else None
            slider(c, vx + 308, cy, 96, .5, m, bipolar=True)
            if m:
                c.text(vx + 412, cy, 'L1', 12, 700, 'source LFO')
            c.text(vx + 460, cy, '+0.1' if m else '0.0', 13, 600, align='right')
            c.target(vx + 306, cy - 12, 152, 24, f'Voice {i + 1} added to the pitch')
            if c.map:
                map_mark(c, vx + 306, cy - 13, 150, 27, f'pitch of voice {i + 1}')
        c.box(vx + 6, y + 130, 454, 1, 'line', name='Line')
        c.text(vx + 8, y + 146, 'Level now', 13, fill='muted')
        for i, (p, g, tag) in enumerate(((1.25, 5.0, 'V1'), (0.42, 0.0, 'V2'))):
            cy = y + 164 + i * 22
            c.text(vx + 14, cy, tag, 13, 600)
            for dx, v in ((52, p), (220, g)):
                volt_bar(c, vx + dx, cy - 3, 100, 6, v, False)
                c.text(vx + dx + 148, cy, f'{v:.2f} V', 13, 600, align='right')
    x += w + 6
    lv = 190
    with c.area('CV level', x, y, lv, H, 'panel', r=4):
        head(c, x, y, lv, 'CV level')
        grid_of(c, x, y + 33, lv, 2, [('Output', 'CV 5', 'menu'), ('Level', '-1.50 V', .35, ('L1', 'LFO', 'Offset', .2, .5))])
        c.text(x + 12, y + 116, 'Level now', 13, fill='muted')
        c.text(x + lv - 12, y + 116, '-1.90 V', 15, 700, align='right')
        volt_bar(c, x + 12, y + 132, lv - 24, 8, -1.9, False)
    x += lv + 6
    clk = [('Output', 'CV 6', 'menu'), ('Rate', '4 PPQ', 'menu'), ('Pulse width', '50 %', .5), ('Width in', '%', 'menu'), ('Reset', 'None', 'menu'), ('Reset width', '10.0 ms', .3), ('Run', 'None', 'menu')]
    card(c, x, y, width_for(clk, max(1, int((H - 34) // 34)), col=122), H, 'Clock', clk, states=False, presets=False)


# ---------------------------------------------------------------- an Instrument Stack
LAYERS = [('Strings', 'Blue', -3.0, .5, 60, 127), ('Bass', 'Clay', -4.5, .5, 24, 59), ('Bells', 'Violet', -12.0, .62, 72, 120)]
MACROS = [('M1', 'Tone', '62 %', .62, None), ('M2', 'Space', '35 %', .35, None), ('M3', 'Motion', '48 %', .48, ('LFO', 'Offset', .35, .6)), ('M4', 'Dirt', '12 %', .12, None), ('M5', 'Attack', '70 %', .7, None), ('M6', 'Body', '55 %', .55, None),
          ('M7', 'Macro 7', '0 %', 0., None), ('M8', 'Macro 8', '0 %', 0., None)]


def keyboard(c, x, y, w, h):
    n = 75  # white keys of the 128 notes
    kw = w / n
    c.box(x, y, w, h, 'ink', name='White keys')
    d = ''.join(f'M{i * kw:.2f} 0V{h}' for i in range(1, n))
    c.path(x, y, d, stroke='line', sw=.8, name='Between the keys')
    b = ''
    for i in range(n):
        if i % 7 in (0, 1, 3, 4, 5) and i < n - 1:
            b += f'M{(i + .68) * kw:.2f} 0h{kw * .64:.2f}v{h * .6:.1f}h-{kw * .64:.2f}Z'
    c.path(x, y, b, 'ink on light', name='Black keys')
    for o in range(0, 11):
        if o % 2 == 0:
            c.text(x + o * 7 * kw + 1, y + h + 9, f'C{o - 1}', 12, fill='muted')
    return lambda note: x + w * note / 128


def stack(c, x, y, W, H, pr, t, room):
    # where we are, and the way out
    X = x
    c.box(X, y, W, 30, 'panel', r=4, name='Path')
    button(c, X + 4, y + 3, 44, 24, 'Out')
    X += 58
    for i, s in enumerate(('Pad', 'Split keys', 'Strings')):
        if i:
            c.path(X, y + 10, 'M0 0L5 5L0 10', stroke='muted', sw=1.6, name='In')
            X += 12
        tw = c.text(X + 6, y + 15, s, 14, 600 if i == 2 else 400)
        c.target(X, y + 3, tw + 12, 24, s)
        X += tw + 16
    c.text(X + 24, y + 15, 'Layer Selector', 13, fill='muted')
    slider(c, X + 112, y + 15, 180, .3, ('Sequencer', 'Offset', .2, .5))
    c.target(X + 110, y + 3, 184, 24, 'Layer Selector')
    if c.map:
        map_mark(c, X + 110, y + 3, 184, 24, 'Layer Selector')
    c.text(X + 302, y + 15, '38', 13, 700)
    c.text(X + 322, y + 15, 'Q1', 12, 700, 'source Sequencer')
    r = x + W - 4
    for s in ('+ Macro', '+ Layer', 'Spread zones', 'Presets'):
        bw = text_width(s, 13) + 20
        r -= bw
        button(c, r, y + 3, bw, 24, s)
        r -= 6
    top = y + 36
    h = H - 36
    lw = 650
    # the Layers
    with c.area('Layers', x, top, lw, h, 'panel', r=4):
        for dx, s in ((14, 'Layers'), (170, 'Volume'), (330, 'Pan')):
            c.text(x + dx, top + 13, s, 14 if dx < 20 else 13, 600 if dx < 20 else 400, 'ink' if dx < 20 else 'muted')
        for i, (n, col, g, pan, lo, hi) in enumerate(LAYERS):
            yy = top + 26 + i * 32
            sel = i == 0
            c.box(x + 6, yy, lw - 12, 29, 'ground', name=n + ' row')
            c.box(x + 6, yy, 5, 29, 'track ' + col, name='Colour')
            c.text(x + 18, yy + 14.5, n, 14, 600 if sel else 400, width=80)
            c.target(x + 6, yy, 96, 29, 'Show ' + n)
            slider(c, x + 170, yy + 14.5, 92, (g + 40) / 46)
            c.target(x + 166, yy + 2, 100, 25, 'Layer volume')
            c.text(x + 314, yy + 14.5, f'{g:.1f}'.replace('-', '-'), 13, 600, align='right')
            slider(c, x + 330, yy + 14.5, 60, pan, handle=(7, 13), bipolar=True)
            c.target(x + 328, yy + 2, 64, 25, 'Layer pan')
            button(c, x + 402, yy + 2.5, 26, 24, 'M', weight=600, name='Layer mute')
            button(c, x + 431, yy + 2.5, 26, 24, 'S', weight=600, name='Layer solo')
            if c.map:
                for a, b, q in ((166, 100, 'Layer volume'), (328, 64, 'Layer pan'), (400, 30, 'Layer mute')):
                    c.box(x + a, yy + 1, b, 27, None, r=3, stroke='source ' + c.map[1], sw=1.5, name='Map ' + q)
            for k in (0, 1):
                c.box(x + 468, yy + 8 + k * 7, 106, 5, 'well', name='Meter')
                c.box(x + 468, yy + 8 + k * 7, (.7 - .2 * i) * 100 - 4 * k, 5, 'meter', name='Layer level')
            more(c, x + lw - 38, yy + 2, n)
            if sel:
                c.box(x + 6, yy, lw - 12, 29, None, stroke='ink', sw=2, name='Shown')
        # the zones
        zy = top + 26 + 3 * 32 + 6
        c.box(x, zy, lw, 1, 'line', name='Line')
        c.text(x + 14, zy + 19, 'Zones', 14, 600)
        segments(c, x + 66, zy + 7, ['Keys', 'Velocity', 'Selector'], 'Keys', 24, 13, name='Zone')
        fx = x + 258
        for s, v, wd in (('Lowest', 'C3', 34), ('Highest', 'G9', 34), ('Fade in', '5', 28), ('Fade out', '0', 28)):
            tw = c.text(fx, zy + 19, s, 13, fill='muted')
            field(c, fx + tw + 5, zy + 7, wd, 24, v, name=s)
            fx += tw + wd + 12
        kx, kw = x + 14, lw - 28
        ky = min(top + h - 46, zy + 40 + 3 * 22 + 6)
        at = keyboard(c, kx, ky, kw, 28)
        for i, (n, col, g, pan, lo, hi) in enumerate(LAYERS):
            zz = zy + 38 + i * 22
            a, b = at(lo), at(hi + 1)
            if i == 0:
                c.path(a, zz, f'M0 18L{at(lo + 5) - a:.1f} 0H{b - a:.1f}V18Z', 'track ' + col, name='Zone of ' + n)
                c.flat.append(dict(kind='box', box=(at(lo + 5), zz, b, zz + 18), fill='track ' + col, clip=c.stack[-1][3], name='Zone'))
                for e, nm in ((a, 'Lowest'), (b, 'Highest')):
                    c.box(e - 3, zz - 2, 6, 22, 'ink', r=2, name=nm + ' handle', edge='tb')
                    c.target(e - 12, zz - 3, 24, 24, nm + ' handle')
                c.text(at(lo + 5) + 8, zz + 9, n, 12, 600, 'ink on light')
            else:
                c.box(a, zz + 2, b - a, 15, 'tint ' + col, stroke='track ' + col, name='Zone of ' + n, edge=True)
                c.text(a + 8, zz + 9.5, n, 12)
    X = x + lw + 6
    # the Macros
    mw = 226
    with c.area('Macros', X, top, mw, h, 'panel', r=4):
        c.text(X + 12, top + 13, 'Macros', 14, 600)
        c.text(X + 64, top + 14, 'Split keys', 13, fill='muted')
        rh = min(32, (h - 28) / 8)
        for i, (tag, n, v, q, m) in enumerate(MACROS):
            cy = top + 28 + rh * i + rh / 2
            chip(c, X + 8, cy - 12, 30, 24, tag, 'Macro')
            c.text(X + 46, cy, n, 13, width=56)
            slider(c, X + 106, cy, 78, q, m)
            c.text(X + mw - 8, cy, v, 13, 600, align='right')
            c.target(X + 8, cy - 12, mw - 16, 24, 'Macro ' + n)
            if c.map:
                c.box(X + 102, cy - 12, 86, 24, None, r=3, stroke='source ' + c.map[1], sw=1.5, name='Map Macro')
    X += mw + 6
    # the chain of the Layer
    c.text(X + 4, top + 11, 'Chain of the Layer Strings', 13, fill='muted')
    cy, ch = top + 24, h - 24
    rest = x + W - X
    pw = rest - 2 * 46
    X = plugin(c, X, cy, pw, ch, 'Synth', PLUGIN, buttons=('Editor', 'Parameters...'))
    X = folded(c, X, cy, ch, 'Filter')
    folded(c, X, cy, ch, 'Inner Stack')
