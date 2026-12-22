# SPDX-License-Identifier: AGPL-3.0-or-later
"""Sheets beside the windows: the typefaces, and what gives way in a small window."""
import os

from frame import STATUS, TOP, Plan
from kit import FILES, FONTS, Canvas, text_width
from parts import slot, warn_sign
from projects import Track, forty

FACES = [
    ('IBM Plex Sans Condensed', 'A', 'Used in the drawings. The widest of the three; I, l and 1 differ clearly.'),
    ('Archivo Narrow', 'B', 'The narrowest: the most of a name fits in a Slot. I and l are alike.'),
    ('Roboto Condensed', 'C', 'Between the two, and the most even. I and l are alike.'),
]


def can_compare():
    """The comparison needs all three typefaces; only the chosen one is in the repository."""
    return all(os.path.exists(os.path.join(FONTS, f)) for fam, _, _ in FACES for f in FILES[fam].values())


def typefaces():
    c = Canvas('frame-9-typefaces', 1440, 1000)
    c.text(32, 34, 'Three typefaces', 26, 700)
    c.text(32, 64, 'The same words, sizes and Slots in each. All three have the SIL Open Font License 1.1, and figures of one width, so numbers do not jump as they count.', 15, fill='muted')
    W = 448
    for k, (fam, letter, note) in enumerate(FACES):
        x = 32 + k * (W + 16)
        F = dict(family=fam)
        c.box(x, 90, W, 880, 'bar', r=4, name=fam)
        X = x + 20
        c.text(X, 118, f'{letter}  {fam}', 24, 700, **F)
        c.text(X, 146, note, 14, fill='muted', width=W - 36, **F)
        c.text(X, 184, 'In the transport bar', 13, fill='muted', **F)
        c.text(X, 212, '33.2.3', 31, 700, **F)
        c.text(X + 110, 212, '124.00', 31, 700, **F)
        c.text(X + 210, 217, 'BPM', 13, fill='muted', **F)
        c.text(X + 250, 212, '118.71', 31, 700, **F)
        c.text(X, 256, 'In Build: Slots 86 × 24, 13 px', 13, fill='muted', **F)
        names = [('Kick hard', 1), ('Hats open', 0), ('Amen full', 0), ('Verse 1', 1), ('Chords', 0), ('Line C', 0), ('Drop wide', 1), ('Granular', 0)]
        for i, (n, on) in enumerate(names):
            sx, sy = X + (i % 4) * 90, 272 + (i // 4) * 28
            c.box(sx, sy, 86, 24, 'track Amber' if on else 'tint Amber', name='Slot')
            if not on:
                c.box(sx, sy, 4, 24, 'track Amber', name='Colour')
            c.text(sx + 21, sy + 12, n, 13, 600 if on else 400, 'ink on light' if on else 'ink', width=62, **F)
        c.text(X, 350, 'In Perform: Slots 116 × 42, 22 px', 13, fill='muted', **F)
        for i, (n, on) in enumerate([('Hats open', 1), ('Amen full', 0), ('Drop wide', 0)]):
            sx = X + i * 122
            c.box(sx, 366, 116, 42, 'track Blue' if on else 'tint Blue', name='Slot')
            if not on:
                c.box(sx, 366, 4, 42, 'track Blue', name='Colour')
            c.text(sx + 9, 381, n, 22, 600 if on else 400, 'ink on light' if on else 'ink', width=103, **F)
        c.text(X, 436, 'The countdown', 13, fill='muted', **F)
        c.text(X, 484, '0.2.2', 76, 700, **F)
        c.text(X + 190, 470, 'Vox', 22, 600, **F)
        c.text(X + 190, 498, 'then Hook, at bar 34', 18, **F)
        c.text(X, 548, 'Settings and values, 13 px', 13, fill='muted', **F)
        for i, (a, b) in enumerate([('Resonance', '31 %'), ('Low Cut Freq', '180 Hz'), ('Cutoff', '1.84 kHz'), ('Volume', '−6.5 dB'), ('Acid pitch', '0.58 V'), ('Detune', '+12 ct')]):
            xx, yy = X + (i % 2) * 208, 574 + (i // 2) * 24
            c.text(xx, yy, a, 13, fill='muted', **F)
            c.text(xx + 188, yy, b, 13, 600, align='right', **F)
        c.text(X, 654, 'Letters that are easily confused', 13, fill='muted', **F)
        c.text(X, 684, 'I l 1    O 0    S 5    B 8    rn m', 24, **F)
        c.text(X, 724, 'Sentences', 13, fill='muted', **F)
        for i, s in enumerate(['Acid asks for 5.4 V, the output reaches 5.0 V.', 'Let go to connect it at 25 %. Esc cancels.', 'Mapped to: Pad, Filter, Frequency.']):
            c.text(X, 750 + i * 22, s, 14, **F)
        c.text(X, 832, 'Weights: Regular, SemiBold, Bold', 13, fill='muted', **F)
        for i, w in enumerate((400, 600, 700)):
            c.text(X + i * 130, 860, 'Next Action', 18, w, **F)
        px = text_width('Hats open Amen full Chords Drop wide', 13, 400, fam)
        c.text(X, 908, f'Four clip names in a row at 13 px: {px:.0f} px wide', 13, fill='muted', **F)
        c.text(X, 936, 'Licence: SIL Open Font License 1.1', 13, fill='muted', **F)
    return c


def giving_way():
    c = Canvas('frame-10-what-gives-way', 1440, 700)
    c.text(32, 34, 'What gives way as the window gets smaller', 26, 700)
    c.text(32, 64, 'A Project of 40 tracks in Build, all to one scale. The transport and both stop buttons are never touched.', 15, fill='muted')
    pr = forty()
    import frame
    cols = [(2560, 1440, 'Large screen', 'Everything open'), (1920, 1080, 'Desk', 'The strips show fewer rows, and scroll'), (1440, 800, '13-inch laptop', '1, 2 and 3 have given way'), (1280, 720, 'Smallest size', '4  The Grid gives way last')]
    k = .165
    x = 32
    for w, h, title, note in cols:
        p = Plan(w, h, False, pr)
        y = 110
        c.text(x, y, f'{title}: {w} × {h}', 16, 600)
        y += 18
        S = lambda a, b, d, e, fill, name: c.box(x + a * k, y + b * k, d * k, e * k, fill, name=name)
        S(0, 0, w, h, 'well', 'Window')
        S(0, 0, w, TOP, 'line', 'Transport')
        S(80 + 60, 8, 90, 36, 'live', 'Play')
        S(250, 8, 100, 36, 'stop all', 'Stop all sound')
        S(0, TOP, p.left, h - TOP - STATUS, 'nickel dark', 'Left panel')
        S(p.gx, p.y_strip_top, w - p.gx - 6, 28, 'field', 'Overview')
        S(p.gx, p.y_head, p.rx - p.gx - 14, p.y_mix - p.y_head - 6, 'track Blue', 'Grid')
        S(p.rx, p.y_head, p.right, p.y_low - p.y_head - 6, 'track Amber', 'Returns and Main')
        S(p.gx, p.y_mix, p.rx - p.gx - 14, p.strip, 'track Green', 'Strips')
        S(p.left + 6, p.y_low, w - p.left - 12, p.lower, 'track Violet', 'Lower area')
        S(0, h - STATUS, w, STATUS, 'line', 'Status bar')
        if w > 1300:
            c.text(x + (p.gx + 20) * k, y + (p.y_head + 60) * k, 'Grid', 13, 600, 'ink on light')
            c.text(x + (p.left + 26) * k, y + (p.y_low + 70) * k, 'Lower area', 13, 600, 'ink on light')
        ty = 430
        n = frame.widths(p, pr.tracks)[1]
        for i, s in enumerate([note, f'{n} of 40 tracks, {p.scenes} Scenes', f'{p.returns_seen} of 6 Returns, and Main: {p.right / (w - p.gx):.0%}', f'Lower area {p.lower} px high', f'Left panel {"open" if p.left_open else "a strip of 40 px"}', 'Strips: ' + ('level, Mute, Solo' if p.compact else f'{p.rows_seen} of {len(p.all_rows)} rows')]):
            c.text(x, ty + i * 24, s, 14, 600 if i == 0 else 400, 'ink' if i < 1 else 'muted')
        x += max(w * k, 262) + 26
    c.text(32, 610, 'Order: 1 the left panel folds, 2 the strips keep level, Mute and Solo, 3 the lower area gets shorter, 4 the Grid shows fewer tracks and Scenes.', 15)
    c.text(32, 636, 'The panel folds when the window is less than 1600 px wide. The strips shrink when fewer than four of their rows find room. The user can open or fold the panel at any size.', 15, fill='muted')
    return c
