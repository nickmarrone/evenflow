# SPDX-License-Identifier: AGPL-3.0-or-later
"""The Source tab: what a Modulation Source is set to, and everything it moves."""
import math

from devices import curve, grid_of, power, width_for
from kit import Canvas, text_width
from parts import button, chip, field, param, segments, slider, switch, warn_sign, wave

SHAPES = [('Sine', 'M0 7C3 -2 6 -2 9 7S15 16 18 7'), ('Triangle', 'M0 7L4.5 0L13.5 14L18 7'), ('Ramp up', 'M0 14L16 0V14'), ('Ramp down', 'M2 14V0L18 14'), ('Square', 'M0 14V0H9V14H18V0'), ('Random', 'M0 9H4V2H8V12H12V5H18')]
LFO = [('Sync', '', 'on'), ('Rate', '1/2', 'menu'), ('Shape', '0 %', .5), ('Steps', 'Off', .02), ('Jitter', '0 %', .02), ('Smooth', '12 %', .12), ('Level', '100 %', 1),
       ('Bias', '0 %', .5), ('Phase', '90°', .25), ('Hold', '', 'off'), ('Retrigger', '', 'off'), ('x10', '', 'off')]
ENVELOPE = [('Mode', 'Held', 'menu'), ('Trigger', 'Notes', 'menu'), ('Retrigger', '', 'button'), ('From zero', '', 'off'), ('Legato', '', 'off'),
            ('Delay', '0 ms', .02), ('Attack', '5 ms', .15), ('Hold', '0 ms', .02), ('Decay', '300 ms', .4), ('Sustain', '70 %', .7), ('Release', '200 ms', .35),
            ('Attack curve', '0 %', .5), ('Decay curve', '50 %', .75), ('Release curve', '50 %', .75), ('Velocity', '0 %', .02), ('Level', '100 %', 1), ('Bias', '0 %', .5)]
SEQUENCER = [('Sync', '', 'on'), ('Length', '1/16', 'menu'), ('Direction', 'Forwards', 'menu'), ('Trigger', 'Transport', 'menu'),
             ('Glide', '0 %', .02), ('Randomness', '0 %', .02), ('Level', '100 %', 1), ('Bias', '0 %', .5)]
FOLLOWER = [('Follows', 'Kick', 'menu'), ('Tap point', 'After effects', 'menu'), ('Detect', 'Peak', 'menu'), ('Scale', 'Linear', 'menu'), ('Gain', '0.0 dB', .6), ('Rise', '5 ms', .2), ('Fall', '150 ms', .4), ('Floor', '-48.0 dB', .3),
            ('Ceiling', '0.0 dB', 1), ('Cut lows', '', 'on'), ('Low cut', '100 Hz', .25), ('Cut highs', '', 'off'), ('High cut', '10 kHz', .8), ('Sync', '', 'on'), ('Delay Note', '1/8', 'menu'), ('Level', '100 %', 1), ('Bias', '0 %', .5)]
RANDOM = [('Character', 'Wander', 'menu'), ('Sync', '', 'on'), ('Length', '1/2', 'menu'), ('Trigger', 'Transport', 'menu'), ('Retrigger', '', 'button'), ('Reseed', '', 'button'), ('Step Size', '25 %', .25), ('Glide', '0 %', .02), ('Level', '100 %', 1), ('Bias', '0 %', .5)]
MACRO = [('Value', '62 %', .62), ('Set default', '', 'button')]

# name, Offset or Range, strength or (least, most), curve, both ways, voices, note
OF_LFO = [('Pad: volume', 'Offset', .3, .5, True, 'Mono', ''), ('Pad, Filter: Frequency', 'Offset', .24, .8, True, 'Mono', ''), ('Bass: CV level', 'Offset', .15, .5, False, 'Mono', '')]
OF_ENVELOPE = [('Pad, Synth: Spread', 'Offset', .26, .5, False, 'Per voice', '')]
OF_FOLLOWER = [('Pad, Delay: Feedback', 'Range', ('20 %', '70 %'), .5, False, 'Mono', ''), ('Keys: volume', 'Range', ('-24 dB', '-6 dB'), .2, False, 'Mono', '5 ms late')]
OF_SEQUENCER = [('Pad: Layer Selector', 'Offset', .3, .5, False, 'Mono', ''), ('Acid: pitch of voice 1', 'Offset', .5, .5, True, 'Mono', '')]
OF_MACRO = [('Pad, Filter: Frequency', 'Range', ('200 Hz', '8 kHz'), .5, False, 'Mono', ''), ('Pad, Filter: Drive', 'Range', ('0 dB', '12 dB'), .8, False, 'Mono', '')]
OF_NOTE = [('Pad, Synth: Level', 'Offset', .4, .5, False, 'Per voice', '')]


def strength(c, x, cy, w, v, colour, name, both=True):
    slider(c, x, cy, w, .5 + v / 2, bipolar=True)
    c.target(x, cy - 12, w, 24, name + ' strength')


def mappings(c, x, y, w, H, rows, kind, waiting=False):
    with c.area('Mappings', x, y, w, H, 'panel', r=4):
        n = len(rows)
        c.text(x + 12, y + 15, f'Moves {n} setting' + ('' if n == 1 else 's') if n else 'Moves nothing yet', 14, 600)
        button(c, x + w - 78, y + 3, 70, 24, 'Cancel' if waiting else 'Map', waiting)
        button(c, x + w - 216, y + 3, 132, 24, 'Touched parameter')
        cols = dict(mode=x + 176, much=x + 282, curve=x + 420, both=x + 484, map=x + 558, voices=x + 594)
        if n:
            for k, s in (('much', 'Strength or range'), ('curve', 'Curve'), ('map', 'Map'), ('voices', 'Voices')):
                c.text(cols[k], y + 41, s, 13, fill='muted')
        for i, (name, mode, much, cv, both, voices, note) in enumerate(rows):
            cy = y + 68 + i * 36
            c.box(x + 6, cy - 16, w - 12, 32, 'ground', name=name)
            c.text(x + 14, cy, name, 13, 600, width=156)
            c.target(x + 8, cy - 14, 160, 28, 'Go to ' + name)
            segments(c, cols['mode'], cy - 12, ['Offset', 'Range'], mode, 24, 13, [48, 48], name)
            if mode == 'Offset':
                strength(c, cols['much'], cy, 82, much, kind, name)
                c.text(cols['much'] + 128, cy, f'{much * 100:+.0f} %', 13, 600, align='right')
            else:
                field(c, cols['much'], cy - 12, 60, 24, much[0], name=name + ' least')
                field(c, cols['much'] + 66, cy - 12, 60, 24, much[1], name=name + ' most')
            slider(c, cols['curve'], cy, 50, cv, handle=(6, 12), bipolar=True)
            c.target(cols['curve'] - 2, cy - 12, 54, 24, name + ' curve')
            if mode == 'Offset':
                button(c, cols['both'], cy - 12, 66, 24, 'Bipolar' if both else 'Unipolar', name=name + ' Bipolar or Unipolar')
            button(c, cols['map'], cy - 12, 26, 24, '', name=f'Map the strength of {name}')
            c.path(cols['map'] + 9, cy - 4, 'M4 0V8M0 4H8', stroke='ink', sw=1.8, name='Plus')
            c.text(cols['voices'], cy - (7 if note else 0), voices, 13)
            if note:
                c.text(cols['voices'], cy + 7, note, 12, fill='warning')
            c.path(x + w - 24, cy - 4, 'M0 0L8 8M8 0L0 8', stroke='ink', sw=1.8, name='Remove')
            c.target(x + w - 32, cy - 12, 24, 24, 'Remove ' + name)
        if not n:
            c.text(x + 12, y + 44, 'Click what it is to move. Esc cancels.' if waiting else 'Press Map, then click what it is to move.', 13)


def heading(c, x, y, w, tag, kind, name, per_voice=None, full=True):
    """Tag, name and what one does with the Source as a whole."""
    chip(c, x + 8, y + 3, 32, 25, tag, kind, 14)
    if not full:
        c.text(x + 50, y + 16, name, 15, 600)
        return
    if kind != 'Macro':  # it has no switch: it always gives its value
        power(c, x + 44, y + 3, True, name)
    field(c, x + 74, y + 4, 110, 24, name, name='Name')
    X = x + 190
    for s in ('Colour',) if kind == 'Macro' else ('Colour', 'Duplicate', 'Move to', 'Presets'):
        bw = text_width(s, 13) + 26
        field(c, X, y + 4, bw, 24, s, menu=True)
        X += bw + 5
    if per_voice is not None:
        button(c, X, y + 4, 66, 24, 'Per voice', per_voice)
        X += 71
    c.path(x + w - 24, y + 12, 'M0 0L8 8M8 0L0 8', stroke='ink', sw=1.8, name='Remove')
    c.target(x + w - 32, y + 4, 24, 24, 'Remove ' + name)
    c.box(x, y + 31, w, 1, 'line', name='Line')


def output(c, x, y, w, h, kind):
    c.box(x, y, w, h, 'well', r=2, name='Output')
    c.box(x, y + h / 2, w, 1, 'panel', name='Zero')
    c.path(x, y + 4, wave(kind, w - 6, h - 8), stroke='source ' + kind, sw=2, name='Output now')


def env_picture(c, x, y, w, h):
    c.box(x, y, w, h, 'well', r=2, name='Envelope')
    pts = [(.02, 1), (.12, .06), (.45, .32), (.7, .32), (.96, 1)]
    P = [(x + a * w, y + 6 + b * (h - 12)) for a, b in pts]
    X = lambda i: P[i][0] - x
    Y = lambda i: P[i][1] - y
    c.path(x, y, f'M{X(0):.1f} {Y(0):.1f}L{X(1):.1f} {Y(1):.1f}C{X(1) + 14:.1f} {Y(2) - 6:.1f} {X(1) + 30:.1f} {Y(2):.1f} {X(2):.1f} {Y(2):.1f}H{X(3):.1f}C{X(3) + 10:.1f} {Y(4) - 8:.1f} {X(3) + 30:.1f} {Y(4):.1f} {X(4):.1f} {Y(4):.1f}',
           stroke='source Envelope', sw=2, name='Envelope')
    for (a, b), n in zip(P[1:4], ('Attack', 'Decay and Sustain', 'Release')):
        c.dot(a - 5, b - 5, 10, 'ink', name=n + ' handle')
        c.target(a - 12, b - 12, 24, 24, n + ' handle')


STEPS = [.2, .8, -.4, .5, -.8, .1, .9, -.2, .3, .6, -.6, .4, 0, .7, -.3, .5]


def steps_picture(c, x, y, w, h):
    c.box(x, y, w, h, 'well', r=2, name='Steps')
    sw = w / 16
    for i, v in enumerate(STEPS):
        a = min(v, 0) * h / 2
        c.box(x + i * sw + 2, y + h / 2 - max(v, 0) * h / 2 + (0 if v else -1), sw - 4, max(2, abs(v) * h / 2), 'ink' if i == 6 else 'source Sequencer', name=f'Step {i + 1}')
    c.box(x, y + h / 2, w, 1, 'edge', name='Zero')
    c.box(x + 6 * sw, y, sw, h, None, stroke='ink', sw=2, name='Chosen step')
    c.box(x + 9 * sw, y + h - 3, sw, 3, 'live', name='Step now')
    c.target(x, y, w, h, 'Steps')


def settings(c, x, y, w, H, kind, tag, name):
    with c.area(name, x, y, w, H, 'panel', r=4):
        heading(c, x, y, w, tag, kind, name, {'Envelope': True, 'LFO': False, 'Random': False}.get(kind), kind != 'Note')
        top = y + 38
        if kind == 'LFO':
            bw = 40
            for i, (s, d) in enumerate(SHAPES):
                on = i == 0
                button(c, x + 12 + i * (bw + 4), top, bw, 26, '', on, name='Waveform ' + s)
                c.path(x + 12 + i * (bw + 4) + 11, top + 6, d, stroke='ink on light' if on else 'ink', sw=1.8, name=s)
            c.text(x + 12 + 6 * (bw + 4) + 6, top + 13, 'Sine', 13)
            output(c, x + 320, top, w - 332, 26, kind)
            grid_of(c, x, top + 32, w, 4 if H < 260 else 6, LFO)
        elif kind == 'Envelope':
            env_picture(c, x + 12, top, 150, H - 48)
            grid_of(c, x + 162, y + 33, w - 162, int((H - 34) // 34), ENVELOPE)
        elif kind == 'Sequencer':
            steps_picture(c, x + 12, top, w - 24, 62)
            cy = top + 78
            button(c, x + 12, cy - 12, 26, 24, '<', name='Shift steps left')
            button(c, x + 42, cy - 12, 26, 24, '>', name='Shift steps right')
            c.text(x + 80, cy, 'Step 7', 13, 600)
            field(c, x + 122, cy - 12, 56, 24, '+90 %', name='Step value')
            c.text(x + 196, cy, 'Count', 13, fill='muted')
            field(c, x + 234, cy - 12, 40, 24, '16', name='Step count')
            c.text(x + 290, cy, 'Draw over the steps, or click one to type it', 13, fill='muted')
            button(c, x + w - 92, cy - 12, 80, 24, 'Retrigger')
            grid_of(c, x, cy + 14, w, 2, SEQUENCER)
        elif kind == 'Follower':
            grid_of(c, x, y + 33, w, int((H - 34) // 34), FOLLOWER)
        elif kind == 'Random':
            output(c, x + 12, top, w - 24, 50, kind)
            grid_of(c, x, top + 56, w, 3, RANDOM)
        elif kind == 'Macro':
            grid_of(c, x, y + 38, 320, 2, MACRO)
            c.text(x + 12, y + 124, 'A Macro belongs to a Stack: here, to Split keys on Pad.', 13, fill='muted')
        else:
            for i, (t, n, d) in enumerate((('N1', 'Velocity', 'How hard the note was played'), ('N2', 'Pitch', 'Which note it is'), ('N3', 'Random', 'A new value for each note'))):
                cy = y + 54 + i * 32
                chip(c, x + 12, cy - 12, 32, 24, t, 'Note')
                c.text(x + 56, cy, n, 14, 600)
                c.text(x + 130, cy, d, 13, fill='muted')
                if i == 0:
                    c.box(x + 6, cy - 15, w - 12, 30, None, r=3, stroke='ink', sw=2, name='Shown')
                c.target(x + 6, cy - 15, w - 12, 30, n)


def lfo(c, x, y, W, H, pr, t, room):
    w = min(660, W - 700 - 6)
    settings(c, x, y, w, H, 'LFO', 'L1', 'LFO 1')
    mappings(c, x + w + 6, y, W - w - 6, H, OF_LFO, 'LFO')


def others():
    """The Source tab of every other kind, each at the width it has on a laptop."""
    rows = [('Envelope', 'E1', 'Envelope 1', OF_ENVELOPE, False), ('Sequencer', 'Q1', 'Steps 1', OF_SEQUENCER, False), ('Follower', 'F1', 'Follower 1', OF_FOLLOWER, False),
            ('Random', 'R1', 'Random 1', [], True), ('Macro', 'M1', 'Tone', OF_MACRO, False), ('Note', 'N1', 'Notes of Pad', OF_NOTE, False)]
    H = 216
    c = Canvas('lower-10-other-sources', 1432, 84 + 6 * (H + 34) + 4, 'bar')
    c.text(24, 28, 'The Source tab of the other Sources', 22, 700)
    c.text(24, 56, 'Each as on a 13-inch laptop. The settings are at the left, all that the Source moves at the right.', 14, fill='muted')
    y = 84
    for kind, tag, name, maps, waiting in rows:
        c.text(24, y + 10, {'Note': 'Notes: velocity, pitch and random', 'Sequencer': 'Step sequencer', 'Random': 'Random Modulator, while it waits for what it is to move'}.get(kind, kind), 14, 600)
        settings(c, 24, y + 24, 678, H, kind, tag, name)
        mappings(c, 708, y + 24, 700, H, maps, kind, waiting)
        y += H + 34
    return c
