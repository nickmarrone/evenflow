# SPDX-License-Identifier: AGPL-3.0-or-later
"""What only Perform has: the Devices tab and Still sounding. And the list of problems."""
from kit import text_width
from parts import button, field, warn_sign

DEVICES = [('Synth', True, None), ('Utility', False, None), ('EQ', True, None), ('Parametric EQ', True, None), ('Compressor', True, None), ('Filter', True, None), ('Delay', True, False), ('Reverb', True, True)]


def device_tiles(c, x, y, W, H, pr, t, room):
    """On, Freeze and Clear sound for every Device of the track."""
    from devices import power
    n = len(DEVICES)
    w = (W - 6 * (n - 1)) / n
    for i, (name, on, freeze) in enumerate(DEVICES):
        xx = x + i * (w + 6)
        c.box(xx, y, w, H, 'panel', r=2, stroke='edge', name=name, edge=True)
        c.box(xx + 6, y + 6, 32, 32, 'live' if on else 'field', r=3, stroke=None if on else 'edge', name=name + ' On', edge=True)
        c.box(xx + 21, y + 13, 2, 9, 'ink on light' if on else 'muted', name='On sign')
        c.path(xx + 15, y + 16, 'M3 1A7 7 0 1 0 11 1', stroke='ink on light' if on else 'muted', sw=2, name='On sign')
        c.target(xx + 6, y + 6, 32, 32, name + ' On')
        c.text(xx + 46, y + 22 - (0 if on else 7), name, 17, 600, 'ink' if on else 'muted', width=w - 52)
        if not on:
            c.text(xx + 46, y + 33, 'Off', 14, fill='muted')
        by = y + H - 36
        if freeze is not None:
            fw = (w - 18) / 2
            button(c, xx + 6, by, fw, 30, 'Freeze', freeze, 15, name=name + ' Freeze')
            button(c, xx + 12 + fw, by, fw, 30, 'Clear', size=15, name=name + ' Clear sound')
        else:
            button(c, xx + 6, by, w - 12, 30, 'Clear sound', size=15, name=name + ' Clear sound')


STILL = [('Vox', 'Delay, 104 % feedback', True), ('Field', 'Reverb, frozen', False), ('B Echo', 'rings out', False)]


def still_sounding(c, x0, top, W, H, pr, rows):
    """The countdown gets smaller, and what sounds with no clip playing is listed under it."""
    x = x0 + 12
    left, tr, now, then, bar = pr.next
    c.text(x, top + 46, left, 44, 700, name='Countdown')
    c.text(x + 122, top + 36, tr, 18, 600)
    c.text(x + 122, top + 57, 'then ' + then, 16, width=W - 140)
    c.box(x0, top + 76, W, 1, 'line', name='Line')
    c.text(x, top + 93, 'Still sounding', 16, 600)
    for i, (t, what, loud) in enumerate(rows):
        y = top + 108 + i * 38
        c.box(x0 + 6, y, W - 12, 35, 'panel', r=2, name=t + ' still sounds')
        c.text(x0 + 13, y + 11, t, 15, 600)
        if loud:
            warn_sign(c, x0 + 13, y + 26, 10)
        c.text(x0 + (28 if loud else 13), y + 26, what, 13, fill='warning' if loud else 'ink', width=W - 100)
        button(c, x0 + W - 70, y + 4, 58, 27, 'Clear', size=15, name='Clear sound of ' + t)


PROBLEMS = [('Tape echo crashed', 'Track Pad plays on without it', ('Reload',)), ('CV 4 is clipping', 'Acid asks for 5.4 V, the output reaches 5.0 V', ('Go to Acid',)),
            ('MIDI clock lost', 'The tempo stays at 124.00 until it comes back', ('Settings...',)), ('Rain 02.wav is missing', '2 clips on Field are silent', ('Search a folder...', 'Link file...')),
            ('3 dropouts', 'The last one at bar 21', ('Reset',))]


def problem_list(c, p, pr):
    """Opened by a click on the status bar's button, and standing on it."""
    w, rh = 660, 40
    n = len(PROBLEMS)
    h = 36 + n * rh + 6
    x, y = 10, p.y_status - h - 2
    c.flat = [e for e in c.flat if e['kind'] == 'box' and not e.get('edge') or e['box'][2] < x or e['box'][0] > x + w or e['box'][3] < y or e['box'][1] > y + h]
    c.targets = [t for t in c.targets if t[2] < x or t[0] > x + w or t[3] < y or t[1] > y + h]
    c.box(x - 4, y - 4, w + 8, h + 5, 'well', r=6, name='Shadow')
    with c.area('Problems', x, y, w, h, 'panel', r=4):
        c.box(x, y, w, h, None, r=4, stroke='ink', sw=1.5, name='Outline', edge=True)
        c.text(x + 14, y + 19, f'{n} problems, the worst first', 14, 600)
        button(c, x + w - 80, y + 6, 72, 24, 'Close')
        for i, (a, b, acts) in enumerate(PROBLEMS):
            yy = y + 36 + i * rh
            c.box(x + 6, yy, w - 12, rh - 4, 'ground', name=a)
            warn_sign(c, x + 14, yy + 18, 13)
            t = c.text(x + 36, yy + 18, a, 14, 600)
            r = x + w - 38
            c.path(r + 9, yy + 14, 'M0 0L8 8M8 0L0 8', stroke='ink', sw=1.8, name='Dismiss')
            c.target(r + 1, yy + 6, 24, 24, 'Dismiss ' + a)
            for s in reversed(acts):
                bw = text_width(s, 13) + 20
                r -= bw + 4
                button(c, r, yy + 6, bw, 24, s)
            c.text(x + 36 + t + 10, yy + 18, b, 13, fill='muted', width=r - x - 36 - t - 18)


def focus(c, x, y, w, h, name='Focus'):
    """Where the keys go: a yellow line outside the control, with a dark gap. Selection is a white line on it."""
    c.box(x - 2, y - 2, w + 4, h + 4, None, r=4, stroke='well', sw=2, name='Gap')
    c.box(x - 4, y - 4, w + 8, h + 8, None, r=6, stroke='live', sw=2, name=name, edge=True)


def focus_on(name):
    def after(c, p, pr):
        t = next(t for t in c.targets if t[4] == name)
        focus(c, t[0], t[1], t[2] - t[0], t[3] - t[1] - 3)
    return after
