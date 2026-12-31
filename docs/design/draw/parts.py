# SPDX-License-Identifier: AGPL-3.0-or-later
"""The controls that the windows are made of. Each draws itself and notes its target."""
import math

from kit import text_width

TRI = lambda s: f'M0 0L{s * .87:.1f} {s / 2}L0 {s}Z'
num = lambda v: f'{v:.1f}'.replace('-', '−')


def play_sign(c, x, cy, s, colour, hollow=False, name='Launch'):
    if hollow:
        c.path(x, cy - s / 2, TRI(s), stroke=colour, sw=1.3, name=name, box=(.1, s))
    else:
        c.path(x, cy - s / 2, TRI(s), colour, name=name, box=(s * .5, s))


def arrow_down(c, x, cy, colour='muted', name='Menu'):
    c.path(x, cy - 2, 'M0 0L4 4L8 0', stroke=colour, sw=1.6, name=name)


def button(c, x, y, w, h, label, on=False, size=13, name=None, weight=None, r=3):
    c.box(x, y, w, h, 'ink' if on else 'field', r=r, stroke=None if on else 'edge', name=(name or label) + ' button', edge=True)
    if label:
        c.text(x + w / 2, y + h / 2, label, size, weight or (600 if on else 400), 'ink on light' if on else 'ink', 'centre', width=w - 6)
    c.target(x, y, w, h, name or label)


def field(c, x, y, w, h, value, menu=False, size=13, name=None):
    c.box(x, y, w, h, 'well', r=3, stroke='edge', name=(name or value) + ' field', edge=True)
    c.text(x + 7, y + h / 2, value, size, width=w - 12 - (12 if menu else 0))
    if menu:
        arrow_down(c, x + w - 15, y + h / 2)
    c.target(x, y, w, h, name or value)


def segments(c, x, y, labels, chosen, h=28, size=13, widths=None, name=''):
    """One of several: the chosen one is filled and bold."""
    widths = widths or [math.ceil(text_width(s, size, 600)) + 20 for s in labels]
    W = sum(widths)
    c.box(x, y, W, h, 'field', r=3, stroke='edge', name=name or ' or '.join(labels), edge=True)
    for s, w in zip(labels, widths):
        on = s == chosen
        if on:
            c.box(x, y, w, h, 'ink', r=3, name=s + ' chosen')
        c.text(x + w / 2, y + h / 2, s, size, 600 if on else 400, 'ink on light' if on else 'ink', 'centre')
        c.target(x, y, w, h, s)
        x += w
    return W


def tabs(c, x, y, labels, chosen, h=28, size=13, w=None):
    for s in labels:
        ww = w or math.ceil(text_width(s, size, 600)) + 26
        on = s == chosen
        c.box(x, y, ww, h, 'ink' if on else 'field', r=[4, 4, 0, 0], stroke=None if on else 'edge', name=s + ' tab', edge=True)
        c.text(x + ww / 2, y + h / 2, s, size, 600 if on else 400, 'ink on light' if on else 'ink', 'centre')
        c.target(x, y, ww, h, s + ' tab')
        x += ww + 3
    return x


def chip(c, x, y, w, h, tag, kind, size=13):
    c.box(x, y, w, h, 'source ' + kind, r=3, name=tag + ' tag', edge=True)
    c.text(x + w / 2, y + h / 2, tag, size, 700, 'ink on light', 'centre')


def hatch(c, x, y, w, h, colour, name='Offset'):
    """An Offset, and nothing else, is hatched."""
    with c.area(name, x, y, w, h, clip=True):
        d = ''.join(f'M{i} {h + 2}L{i + (h + 4) * .45:.1f} -2' for i in range(-int(h / 2) - 4, int(w) + 4, 5))
        c.path(x, y, d, stroke=colour, sw=2, name='Lines')


def slider(c, x, cy, w, v, mark=None, groove=4, handle=(8, 14), bipolar=False, hollow=False, held=False):
    """mark: (kind of Source, 'Offset' or 'Range', from, to)."""
    c.box(x, cy - groove / 2, w, groove, 'well', name='Groove')
    c.box(x, cy - groove / 2, w, groove, None, stroke='edge', name='Groove line', edge=True)
    hx = x + (w - handle[0]) * v
    if bipolar and abs(hx + handle[0] / 2 - x - w / 2) > handle[0] / 2 + 3:
        c.box(x + w / 2 - .5, cy - 6, 1, 12, 'muted', name='Centre')
    if mark:
        k, m, a, b = mark
        if held:
            c.box(x + w * a, cy - 6, w * (b - a), 12, None, stroke='source ' + k, sw=1.5, dash=[3, 3], name='Range, paused')
        elif m == 'Offset':
            hatch(c, x + w * a, cy - 6, w * (b - a), 12, 'source ' + k)
        else:
            c.box(x + w * a, cy - 2, w * (b - a), 4, 'source ' + k, name='Range')
            for e in (a, b):
                c.box(x + w * e - 1.5, cy - 7, 3, 14, 'source ' + k, name='End of the Range')
    if hollow or mark and mark[1] == 'Range' and not held:
        c.box(hx, cy - handle[1] / 2, *handle, 'ground', r=2, stroke='ink', sw=2, name='Handle', edge=True)
    else:
        c.box(hx, cy - handle[1] / 2, *handle, 'ink', r=2, name='Handle', edge=True)


def switch(c, x, cy, on, name='Switch'):
    """Its knob is at the right, and it is filled, when it is on."""
    c.box(x, cy - 7, 26, 14, 'live' if on else 'well', r=7, stroke=None if on else 'edge', name=name, edge=True)
    c.dot(x + (14 if on else 2), cy - 5, 10, 'ink on light' if on else 'muted', name='Knob')


def param(c, x, y, w, p):
    """A setting in a cell 34 px high. p: (label, value, position or 'on', 'off' or 'menu', mark, more mappings)."""
    label, value, v, mark = (list(p) + [None])[:4]
    lw = 0
    if v == 'button':
        button(c, x, y + 5, w, 24, label, name=label)
        return
    if v == 'pressed':
        button(c, x, y + 5, w, 24, label, on=True, name=label)
        return
    if v == 'field':
        lw = text_width(label, 13) + 8
        c.text(x, y + 17, label, 13, fill='muted')
        field(c, x + lw, y + 5, w - lw, 24, value, name=label)
        return
    if v == 'note':
        c.text(x, y + 17, label, 13, fill='muted', width=w)
        return
    if v in ('on', 'off'):
        m = 38 if c.map else 24 if c.patch else 0
        if c.patch:
            c.patch.jack(x + w - 10, y + 17, label)
        c.text(x, y + 17, label, 13, fill='muted', width=w - 34 - m)
        switch(c, x + w - 28 - m, y + 17, v == 'on', label)
    elif v == 'menu':
        lw = text_width(label, 13) + 8
        c.text(x, y + 17, label, 13, fill='muted')
        field(c, x + lw, y + 5, w - lw - (20 if c.map else 24 if c.patch else 0), 24, value, menu=True, name=label)
        if c.map:
            map_mark(c, x, y, w, 34, label, small=True)
        if c.patch:
            c.patch.jack(x + w - 10, y + 17, label)
        return
    else:
        held = label in c.held
        if held:  # taken over: its Range waits, and Release gives it back
            button(c, x + w - 54, y + 5, 54, 24, 'Release', on=True, name=label + ' Release')
            w -= 60
        if c.patch:
            c.patch.jack(x + w - 10, y + 10, label)
        vw = 34 if c.map else (27 if c.patch else 0) + c.text(x + w - (27 if c.patch else 0), y + 10, value, 13, 600, align='right')
        room = w - vw - 6
        if mark and not c.patch and not held:  # there the plug has the tag
            tw = text_width(mark[0], 12, 700)
            t = c.text(x, y + 10, label, 13, fill='muted', width=room - tw - 5)
            c.text(x + t + 5, y + 10, mark[0], 12, 700, 'source ' + mark[1])
        else:
            c.text(x, y + 10, label, 13, fill='muted', width=room)
        slider(c, x, y + 25, w, v, mark and mark[1:], held=held)
        if held:
            w += 60
    if c.map and v != 'note':
        map_mark(c, x, y, w, 34, label)
    c.target(x, y, w - (24 if c.patch else 0), 34, label)


def map_mark(c, x, y, w, h, name, small=False):
    """While a Source waits for a Destination: a frame and a plus on what it can move."""
    tag, kind = c.map
    if c.controls is not None:
        tag = c.controls.get(name)
        c.box(x - 4, y, w + 8, h - 1, None, r=3, stroke='source ' + kind, sw=2.5 if tag else 1.2, name='Map ' + name)
        if tag and not small:
            c.box(x + w - 34, y + 2, 34, 17, 'source ' + kind, r=2, name='Moved by')
            c.text(x + w - 17, y + 10.5, tag, 12, 700, 'ink on light', 'centre')
        return
    c.box(x - 4, y, w + 8, h - 1, None, r=3, stroke='source ' + kind, sw=1.5, name='Map ' + name)
    if small:
        c.path(x + w - 12, y + 12, 'M4.5 0V9M0 4.5H9', stroke='source ' + kind, sw=2, name='Map here')
        return
    c.box(x + w - 34, y + 2, 34, 17, 'source ' + kind, r=2, name='Map here')
    c.text(x + w - 17, y + 10.5, '+ ' + tag, 12, 700, 'ink on light', 'centre')


def warn_sign(c, x, cy, s, colour='warning', name='Warning'):
    c.path(x, cy - s / 2, f'M{s / 2} 0L{s} {s}L0 {s}Z', colour, name=name, box=(s, s * 1.4))


def fold_button(c, x, y, opened, w=28):
    c.box(x, y, w, 26, 'field', r=3, stroke='edge', name='Fold', edge=True)
    c.path(x + w / 2 - 6, y + 8, 'M5 0L0 5L5 10M11 0L6 5L11 10' if opened else 'M0 0L5 5L0 10M6 0L11 5L6 10', stroke='ink', sw=1.8, name='Fold sign')
    c.target(x, y, w, 26, 'Fold')


def record_sign(c, cx, cy, d, colour, solid=False, name='Record sign'):
    """A ring with a dot: Record. A disc: it records now."""
    if solid:
        c.dot(cx - d / 2, cy - d / 2, d, colour, name=name)
        return
    c.dot(cx - d / 2, cy - d / 2, d, None, colour, 2 if d > 11 else 1.6, name)
    c.dot(cx - d / 5, cy - d / 5, d * .4, colour, name='Dot')


def arm(c, x, y, w, h, state, name):
    """Round, unlike Mute and Solo. state: off, armed, records, none (no input) or missing."""
    look = {'off': ('field', 'edge'), 'armed': ('ink', None), 'records': ('stop all', 'white'), 'none': ('panel', 'edge'), 'missing': ('panel', 'warning')}[state]
    c.box(x, y, w, h, look[0], r=h / 2, stroke=look[1], sw=1.5 if state == 'records' else 1, dash=[3, 3] if state == 'none' else None, name=name + ' arm', edge=True)
    cx, cy, d = x + w / 2, y + h / 2, h * .5
    if state == 'missing':
        warn_sign(c, cx - d / 2, cy - .5, d)
    elif state == 'none':
        c.box(cx - d / 2, cy - 1, d, 2, 'muted', name='No input')
    elif state == 'off':
        c.dot(cx - d / 2, cy - d / 2, d, None, 'ink', 1.6, 'Not armed')
    else:
        record_sign(c, cx, cy, d, 'white' if state == 'records' else 'ink on light', state == 'records')
    c.target(x, y, w, h, name + ' arm')


def input_level(c, x, y, h, t):
    """What comes in, beside the arm button: two bars for sound, one for notes."""
    level = getattr(t, 'coming', 0)
    over = level > 1
    for k in ((0,) if t.kind != 'Audio' else (0, 1)):
        w = 9 if t.kind != 'Audio' else 4
        c.box(x + k * 5, y, w, h, 'well', name='Input level')
        lv = min(1, level * (1 - .12 * k)) * h
        if lv > 1:
            c.box(x + k * 5, y + h - lv, w, lv, 'ink' if t.kind != 'Audio' else 'meter', name='Level')
    if over:
        c.box(x - 1, y, 11, 6, 'warning', name='The input clipped', edge='t')


# ---------------------------------------------------------------- the Grid
def stop_mark(c, x, y, w, h, name, colour='ink', s=9):
    c.box(x + (w - s) / 2, y + (h - s) / 2, s, s, colour, name='Stop', edge=True)
    c.target(x, y, w, h, name)


def track_head(c, x, y, w, h, t, selected, big=False, stop=True, bars=()):
    """bars: the colours of the Groups it is in, outermost first."""
    c.box(x, y, w, h, 'ink' if selected else 'panel', name=t.name + ' head')
    n = len(bars) + 1
    bh = 3 if n == 1 else 2.5
    for i, b in enumerate(list(bars) + [t.colour]):
        inner = i == len(bars)
        c.box(x if inner else x - 1, y + i * (bh + 1), w if inner else w + 2, bh, 'track ' + b, name='Colour' if inner else 'Group colour')
    cy = y + h / 2 + 3
    fg = 'ink on light' if selected else 'ink'
    size, left = (18 if big else 14), x + 7
    if t.kind == 'Group':
        c.path(x + 7, cy - 3.5, 'M0 0H12L6 7.5Z', fg, name='Fold', box=(12, 3))
        c.target(x, y, 24, h, 'Fold ' + t.name)
        left = x + 24
    right = x + w - (26 if stop else 4)
    c.text(left, cy, t.name, size, 600, fg, width=right - left)
    c.target(left if t.kind == 'Group' else x, y, right - (left if t.kind == 'Group' else x), h, t.name)
    if stop:
        s = 11 if big else 9
        c.box(x + w - 13 - s / 2, cy - s / 2, s, s, fg, name='Stop', edge=True)
        c.target(x + w - 26, y, 26, h, 'Stop ' + t.name)


def flake(c, x, y, fg):
    """What is frozen."""
    c.path(x, y, 'M5 0V11M.3 2.8L9.7 8.2M9.7 2.8L.3 8.2', stroke=fg, sw=1.6, name='Frozen')


def slot(c, x, y, w, h, t, i, selected=False, big=False):
    """Solid only while it plays. Dashed: waiting. Struck play sign: switched off."""
    size = 22 if big else 13
    name = t.clips[i] if t.kind != 'Group' and i < len(t.clips) else ''
    rec = getattr(t, 'rec', {}).get(i)  # what an armed track's Slot does: (kind, words, part done)
    if rec and not name:
        return recording_slot(c, x, y, w, h, *rec, selected, big)
    adds = rec and (30 if big else 24)
    pad = getattr(t, 'pads', {}).get(i)  # while controllers are mapped: the pad that launches it
    state = 'Empty'
    if t.kind == 'Group':
        k = [m for m in _tracks(t) if i < len(m.clips) and m.clips[i]]
        state = 'Group' if k else 'None'
    elif name:
        state = 'Playing' if t.playing and t.playing[0] == i else 'Waiting' if t.waiting and t.waiting[0] == i else 'Missing' if i in t.missing else 'Off' if i in t.inactive else 'Stopped'
    cy = y + h / 2
    if state in ('Empty', 'None'):
        c.box(x, y, w, h, None, stroke='edge' if state == 'Empty' else 'line', name='Empty Slot', edge=state == 'Empty')
        if state == 'Empty':
            s = 8 if big else 6
            c.box(x + 9, cy - s / 2, s, s, None, stroke='edge', name='Stop mark')
            if getattr(t, 'pads', {}).get(i):
                pw = text_width(t.pads[i], 12, 700) + 8
                c.box(x + w - pw - 3, cy - 9, pw, 18, 'ground', r=3, stroke='source Note', sw=1.5, name='Pad ' + t.pads[i])
                c.text(x + w - pw / 2 - 3, cy, t.pads[i], 12, 700, align='centre')
            c.target(x, y, 24, h, 'Stop mark')
            c.target(x + 24, y, w - 24, h, 'Slot')
    elif state == 'Group':
        c.box(x, y, w, h, None, stroke='edge', name='Group Slot', edge=True)
        playing = sum(1 for m in k if m.playing and m.playing[0] == i)
        play_sign(c, x + 8, cy, 12 if big else 9, 'ink' if playing else 'muted', hollow=not playing)
        s = f'{playing} of {len(k)} on' if playing else f'{len(k)} clip' + 's' * (len(k) > 1)
        c.text(x + (28 if big else 22), cy, s, 18 if big else 13, 600 if playing else 400, 'ink' if playing else 'muted', width=w - 30)
        c.target(x, y, 24, h, 'Launch the Group')
        c.target(x + 24, y, w - 24, h, 'Group Slot')
    else:
        fg = 'ink on light' if state == 'Playing' else 'muted' if state in ('Off', 'Missing') else 'ink'
        if state == 'Playing':
            c.box(x, y, w, h, 'track ' + t.colour, name='Playing clip', edge=True)
        elif state == 'Waiting':
            c.box(x, y, w, h, 'ground', stroke='track ' + t.colour, sw=2, dash=[5, 4], name='Waiting clip', edge=True)
        elif state in ('Off', 'Missing'):
            c.box(x, y, w, h, 'ground', stroke='edge' if state == 'Off' else 'warning', name='Clip switched off' if state == 'Off' else 'Clip without its file', edge=True)
            c.box(x, y, 4, h, 'track ' + t.colour, name='Colour')
        else:
            c.box(x, y, w, h, 'tint ' + t.colour, name='Clip')
            c.box(x, y, 4, h, 'track ' + t.colour, name='Colour', edge=False)
        if big:
            c.text(x + 9, y + 15, name, size, 600 if state in ('Playing', 'Waiting') else 400, fg, width=w - 13 - (adds or 0))
            by = y + h - 9
            if getattr(t, 'frozen', None):
                flake(c, x + w - 15, y + 9, fg)
            if state == 'Waiting':
                c.text(x + 9, y + 32, t.waiting[1], 15, 700, fg)
            elif t.stops:
                c.box(x + 10, by - 5, 10, 10, fg, name='Will stop')
                c.text(x + 25, by - .5, t.stops, 15, 700, fg)
            elif state == 'Missing':
                warn_sign(c, x + 10, by, 11)
            elif state != 'Off':
                play_sign(c, x + 10, by, 9, fg, hollow=state != 'Playing')
        else:
            if state == 'Missing':
                warn_sign(c, x + 8, cy, 10)
            elif t.stops:
                c.box(x + 8, cy - 5, 9, 9, fg, name='Will stop')
                tw = text_width(t.stops, 12, 700)
                c.text(x + w - 5, cy - 1, t.stops, 12, 700, fg, 'right')
            elif state != 'Off':
                play_sign(c, x + 9, cy - (1 if state == 'Playing' else 0), 9, fg, hollow=state != 'Playing')
            left = x + (23 if state == 'Off' else 21)
            if pad:
                pw = text_width(pad, 12, 700) + 8
                c.box(x + w - pw - 3, cy - 9, pw, 18, 'ground', r=3, stroke='source Note', sw=1.5, name='Pad ' + pad)
                c.text(x + w - pw / 2 - 3, cy, pad, 12, 700, align='centre')
            room = w - 24 - (pw + 4 if pad else 0) - (2 if state == 'Off' else 0) - (text_width(t.stops, 12, 700) + 5 if t.stops else 0) - (adds or 0)
            if state == 'Waiting' and not pad:
                tw = text_width(t.waiting[1], 12, 700)
                c.text(x + w - 5, cy, t.waiting[1], 12, 700, fg, 'right')
                room -= tw + 5
            mx = x + w - 5
            if getattr(t, 'frozen', None) and not pad:
                flake(c, mx - 10, cy - 6, fg)
                room -= 14
                mx -= 14
            if i in t.nexts and not pad and text_width(name, size, 600) + 13 <= room:  # the name goes before the mark
                c.path(mx - 9, cy - 5, 'M0 1L4 4.5L0 8M5 1L9 4.5L5 8', stroke=fg, sw=1.5, name='Has a Next Action')
                room -= 13
                mx -= 13
            if t.modes and i in t.modes:
                c.path(mx - 9, cy - 5, {'Gate': 'M0 8H2.5V1H6.5V8H9', 'Toggle': 'M3 1H6A3.5 3.5 0 0 1 6 8H3A3.5 3.5 0 0 1 3 1M6 3V6', 'Repeat': 'M1 0V9M4.5 0V9M8 0V9'}[t.modes[i]], stroke=fg, sw=1.5, name=t.modes[i])
                room -= 13
            c.text(left, cy - (1 if state == 'Playing' else 0), name, size, 600 if state in ('Playing', 'Waiting') else 400, fg, width=room)
        if state == 'Off':
            ox, oy = (x + 9, y + h - 15) if big else (x + 7, cy - 6)
            c.dot(ox, oy, 12, None, 'muted', 2, 'Switched off')
            c.path(ox + 2.5, oy + 2.5, 'M0 7L7 0', stroke='muted', sw=2, name='Struck out')
        if state == 'Playing':
            px = x + 23 if big else x
            pw = (w - 29) if big else w
            if big and not t.stops:
                c.box(px, y + h - 11, pw, 4, None, stroke='ink on light', name='Length')
            if not (big and t.stops):
                c.box(px, y + h - (11 if big else 3), pw * t.playing[1], 4 if big else 3, 'ink on light', name='Progress')
        c.target(x, y, 24, h, 'Launch ' + name)
        c.target(x + 24, y, w - 24 - (adds or 0), h, name)
        if adds:  # Add notes
            on = rec[0] == 'adds'
            c.box(x + w - adds, y, adds, h, 'stop all' if on else 'field', stroke='white' if on else 'edge', sw=1.5 if on else 1, name='Add notes', edge='tb')
            s = 12 if big else 9
            c.path(x + w - adds / 2 - s / 2, cy - s / 2, f'M{s / 2} 0V{s}M0 {s / 2}H{s}', stroke='white' if on else 'ink', sw=2, name='Add')
            c.target(x + w - adds, y, adds, h, 'Add notes to ' + name)
    if selected:
        c.box(x, y, w, h, None, stroke='ink' if state != 'Playing' else 'ink on light', sw=2, name='Selected, inside')
        c.box(x - 2, y - 2, w + 4, h + 4, None, stroke='ink', sw=2, name='Selected')


def recording_slot(c, x, y, w, h, kind, words, done, selected, big):
    """An empty Slot of an armed track: ready, waits, records or ends."""
    fg = 'white' if kind in ('records', 'ends') else 'ink'
    if kind == 'ready':
        c.box(x, y, w, h, None, stroke='edge', name='Slot that can record', edge=True)
    elif kind == 'waits':
        c.box(x, y, w, h, 'ground', stroke='ink', sw=2, dash=[5, 4], name='Waits to record', edge=True)
    else:
        c.box(x, y, w, h, 'stop all', stroke='white', sw=1.5, dash=[5, 4] if kind == 'ends' else None, name='Records', edge=True)
    d = 16 if big else 11
    cy = y + (15 if big and words else h / 2)
    record_sign(c, x + 7 + d / 2, cy, d, fg, kind in ('records', 'ends'))
    if words:
        size = 18 if big else 13
        c.text(x + 13 + d, cy, words[0], size, 600, fg, width=w - 17 - d)
        if big and len(words) > 1:
            c.text(x + 9, y + 30, words[1], 13, 600, fg, width=w - 12)
    if done:
        c.box(x + 2, y + h - 4, (w - 4) * done, 3, 'white', name='Progress')
    c.target(x, y, 24, h, 'Record here')
    c.target(x + 24, y, w - 24, h, 'Slot')
    if selected:
        c.box(x, y, w, h, None, stroke='ink', sw=2, name='Selected, inside')
        c.box(x - 2, y - 2, w + 4, h + 4, None, stroke='ink', sw=2, name='Selected')


def _tracks(g):
    for m in g.members:
        if m.kind == 'Group':
            yield from _tracks(m)
        else:
            yield m


def scene(c, x, y, w, h, i, name, playing, big=False, waiting=None):
    c.box(x, y, w, h, 'panel', name=f'Scene {i + 1}')
    if waiting:
        c.box(x, y, w, h, None, stroke='live', sw=2, dash=[5, 4], name='Waiting')
        c.text(x + w - 7, y + h / 2, waiting, 15 if big else 12, 700, align='right')
    if playing:
        c.box(x, y, 5, h, 'live', name='Playing')
    cy = y + h / 2
    play_sign(c, x + 11, cy, 14 if big else 10, 'live' if playing else 'ink')
    size = 20 if big else 13
    c.target(x, y, 26, h, f'Launch Scene {i + 1}')
    c.target(x + 26, y, w - 26, h, f'Scene {i + 1}')
    nx = x + (30 if big else 27)
    nw = text_width('0' if i < 9 else '00', size, 600 if playing else 400)
    c.text(nx, cy, str(i + 1), size, 600 if playing else 400, 'ink' if playing else 'muted')
    if name:
        left = nx + max(nw, text_width('0', size)) + (8 if big else 7)
        c.text(left, cy, name, size, 600 if playing else 400, width=x + w - 4 - left)


def overview(c, x, y, w, h, tracks, seen):
    """Every track as a block. seen: the first and last one in sight."""
    c.box(x, y, w, h, 'well', name='Overview')
    bw = min(64, w / len(tracks))
    for i, t in enumerate(tracks):
        bx = x + i * bw
        live = any(m.playing for m in _tracks(t)) if t.kind == 'Group' else t.playing
        wait = t.kind != 'Group' and t.waiting
        X, Y, W, H = bx + 1.5, y + 5, bw - 3, h - 10
        if t.kind == 'Group':
            c.box(X, Y, W, H, None, stroke='track ' + t.colour, sw=1.5, name=t.name + ' (Group)', edge=True)
            c.box(X, Y, W, 4, 'track ' + t.colour, name='Group')
        elif live:
            c.box(X, Y, W, H, 'track ' + t.colour, name=t.name + ' plays', edge=True)
        else:
            c.box(X, Y, W, H, 'ground', stroke='track ' + t.colour, sw=1, name=t.name, edge=True)
        fg = 'ink on light' if live and not wait and t.kind != 'Group' else 'ink'
        if t.mute:
            c.text(bx + (bw - 11 if bw >= 60 else bw / 2), y + h / 2, 'M', 12, 700, fg, 'centre')
        elif t.clips_over:
            c.box(bx + bw / 2 - 8, Y + 1, 16, H - 2, 'ground', name='Clipping ground')
            warn_sign(c, bx + bw / 2 - 5, y + h / 2, 10, name='Clipping')
        elif wait:
            c.box(X, Y, W, H, 'ground', stroke='track ' + t.colour, sw=2, dash=[3, 3], name=t.name + ' waits')
        if bw >= 60 and not t.clips_over:
            c.text(bx + 7, y + h / 2 + (1.5 if t.kind == 'Group' else 0), t.name, 12, 600, fg, width=bw - (28 if t.mute else 12))
        c.target(bx, y, bw, h, 'Go to ' + t.name)
    a, b = seen
    if b - a + 1 < len(tracks):
        c.box(x + a * bw, y, (b - a + 1) * bw, h, None, stroke='ink', sw=2, r=3, name='In sight', edge='tb')
    return len(tracks) * bw


# ---------------------------------------------------------------- the mixer
def meter_pair(c, x, y, h, level, w=7, over=False):
    for i in (0, 1):
        X = x + i * (w + 2)
        c.box(X, y, w, h, 'well', name='Meter')
        lv = max(.03, min(1, level - .05 * i)) * (h - 6)
        c.box(X, y + h - lv, w, lv, 'meter', name='Level')
    if over:
        c.box(x - 1, y, 2 * w + 4, 6, 'warning', name='Clip light', edge=True)
        c.path(x + w - 2, y + .5, 'M3 0L6 5H0Z', 'ink on light', name='Clip mark')
    else:
        c.box(x, y, 2 * w + 2, 5, 'well', stroke='line', name='Clip light')


def volts_row(c, x, y, w, name, v, over, big=False):
    s = 15 if big else 13
    c.text(x, y + 9, name, s - 1, fill='muted')
    tx = f'{v:.2f}'.rstrip('0') + ('0 V' if f'{v:.2f}'.endswith('00') else ' V')
    tw = text_width(tx, s, 700)
    if over:
        c.box(x + w - tw - 17, y, tw + 19, 18, 'warning', r=2, name='Clipping', edge=True)
        warn_sign(c, x + w - tw - 14, y + 9, 9, 'ink on light', 'Clipping')
    c.text(x + w, y + 9, tx, s, 700, 'ink on light' if over else 'ink', 'right')
    c.box(x, y + 21, w, 6, 'well', name='Range')
    c.box(x + w / 2, y + 21, max(1, w / 2 * v / 5), 6, 'warning' if over else 'meter', name='Voltage')
    c.box(x + w / 2 - .5, y + 19, 1, 10, 'muted', name='0 V')


def strip(c, x, y, w, h, t, rows, big=False, returns=('A', 'B')):
    """rows: the names of the rows below level, Mute and Solo; none in a small window."""
    c.box(x, y, w, h, 'panel', name=t.name + ' strip')
    X, W = x + 6, w - 12
    ms = 28 if big else 24
    main = t.kind == 'Main'
    ry = y + h - 4 - len(rows) * 26
    cue = getattr(t, 'cue', None)  # with a cue output: (on, side of the crossfader)
    if cue is not None:
        ry -= 34 if big else 26
    my = ry - ms - (2 if rows or cue is not None else 0)
    if cue is not None and not main and t.kind != 'CV':
        import playing
        playing.cue_row(c, X, ry + (4 if big else 1), W, t, big)
        ry += 34 if big else 26
    elif cue is not None:
        ry += 34 if big else 26
    if t.kind == 'CV':
        volts_row(c, X, y + 8, W, 'pitch', t.volts[0], False, big)
        volts_row(c, X, y + 44, W, 'gate', t.volts[1], t.clips_over, big)
    else:
        c.text(X, y + 14, num(t.gain), 19 if big else 15, 700, 'muted' if t.hushed else 'ink')
        c.target(x, y, w, 24, t.name + ' volume, typed')
        by = (c.controls or {}).get(t.name + ' volume')
        if by:
            chip(c, x + w - 34, y + 5, 30, 18, by, 'Note', 12)
        elif t.mark:
            c.text(x + w - 7, y + 14, t.mark[0], 14 if big else 13, 700, 'source ' + t.mark[1], 'right')
        top, H = y + 27, my - 5 - (y + 27)
        fr = max(.05, min(1, (t.gain + 40) / 46))
        gx = X + (18 if big else 14)
        c.box(gx - 2, top, 4, H, 'well', stroke='edge', name='Groove', edge=True)
        if t.mark:
            hatch(c, gx - 8, top + H * (1 - t.mark[3]), 16, H * (t.mark[3] - t.mark[2]), 'source ' + t.mark[1])
        cap = 11 if big else 9
        c.box(gx - 12, top + (H - cap) * (1 - fr), 24, cap, 'ink', r=2, name='Fader', edge=True)
        c.box(gx - 12, top + (H - cap) * (1 - fr) + cap / 2 - .5, 24, 1, 'ink on light', name='Fader line')
        if c.map:
            c.box(gx - 14, top - 2, 28, H + 4, None, r=3, stroke='source ' + c.map[1], sw=1.5, name='Map ' + t.name + ' volume')
        c.target(gx - 14, top, 28, H, t.name + ' volume')
        if c.patch:
            c.patch.jack(gx + (30 if big else 27), top + H - 10, t.name + ' volume')
        mw = 9 if big else 7
        mx = x + w - 6 - 2 * mw - 2
        live = 0 if t.mute or t.hushed else fr * .9
        if t.kind != 'Main' and t.kind != 'Return' and t.kind != 'Group' and not t.playing:
            live = 0
        meter_pair(c, mx, top, H, live, mw, t.clips_over)
        if getattr(t, 'arm', None) in ('armed', 'records') or getattr(t, 'coming', 0):
            c.text(mx - 13, top + 4, 'In', 12, fill='muted', align='centre')
            input_level(c, mx - 18, top + 13, H - 13, t)
        c.target(mx - 4, top, 2 * mw + 8, 24, t.name + ' clip light')
        if getattr(t, 'frozen', None) and H > 40:
            c.text((gx + 14 + mx) / 2, top + H, t.frozen.split(',')[0].split(' ')[0], 12, 600, up=True)
    armed = getattr(t, 'arm', None)
    if not main:
        bw = (W - 8) / 3 if armed else (W - 4) / 2
        if armed:
            arm(c, X + 2 * (bw + 4), my, bw, ms, armed, t.name)
        if c.patch:
            bw = (W - 26) / 2
            c.patch.jack(X + bw + 13, my + ms / 2, t.name + ' mute')
        for k, (n, on) in enumerate((('M', t.mute), ('S', t.solo))):
            button(c, X + k * (bw + (26 if c.patch else 4)), my, bw, ms, n, on, 16 if big else 13, name=f'{t.name} {"Mute" if n == "M" else "Solo"}', weight=600)
            if n == 'M' and t.hushed:
                c.box(X, my, bw, ms, None, r=3, stroke='ink', sw=2, dash=[4, 3], name='Silent: another is soloed')
            if n == 'S' and t.safe:
                c.box(X + bw + 4 + bw / 2 - 7, my + ms - 5, 14, 2, 'ink', name='Solo safe')
            if c.map and (n == 'M' or c.controls is not None):
                c.box(X + k * (bw + 4) - 2, my - 2, bw + 4, ms + 4, None, r=4, stroke='source ' + c.map[1], sw=1.2, name='Map ' + n) if c.controls is not None else None
            if c.map and n == 'M' and c.controls is None:
                c.box(X - 3, my - 3, bw + 6, ms + 6, None, r=4, stroke='source ' + c.map[1], sw=1.5, name='Map mute')
    for k, r in enumerate(rows):
        cy = ry + k * 26 + 13
        if r == 'Pan' and t.kind != 'CV' and not main:
            jw = 24 if c.patch else 0
            if jw:
                c.patch.jack(X + W - 10, cy, t.name + ' pan')
            slider(c, X, cy, W - jw, t.pan, handle=(7, 13), bipolar=True)
            mapped(c, X, cy, W, t.name + ' pan')
            c.target(X, cy - 12, W, 24, t.name + ' pan')
        elif r.startswith('Send') and t.kind != 'CV' and not main:
            i = 'ABCDEF'.index(r[-1])
            if t.kind == 'Return' and t.name[0] == r[-1]:
                continue
            slider(c, X, cy, W - 36, t.sends[i] if i < len(t.sends) else 0, handle=(7, 13), hollow=i in t.pre)
            mapped(c, X, cy, W - 36, f'{t.name} {r}')
            c.target(X, cy - 12, W - 36, 24, f'{t.name} {r}')
            button(c, X + W - 32, cy - 12, 32, 24, 'Pre' if i in t.pre else 'Post', i in t.pre, 12, name=f'{t.name} {r} Pre or Post')
        elif r == 'Input' and t.kind == 'Audio':
            field(c, X, cy - 12, W, 24, t.inp or 'No input', menu=True, name=t.name + ' input')
        elif r == 'Taken at' and t.kind == 'Audio' and t.inp:
            if not t.inp.startswith('In '):  # only what comes from a track has a tap point
                field(c, X, cy - 12, W - 38, 24, t.tap, menu=True, size=12, name=t.name + ' tap point')
            button(c, X + W - 34, cy - 12, 34, 24, 'Mon', bool(t.inp), 12, name=t.name + ' Mon')
        elif r == 'Delay' and not main:
            field(c, X, cy - 12, W - 38, 24, t.delay, name=t.name + ' delay')
            button(c, X + W - 34, cy - 12, 34, 24, 'ms', size=12, name=t.name + ' delay unit')
        elif r.startswith('Macro') and t.macros:
            k = int(r[-1]) - 1
            if k < len(t.macros):
                tag, v, m = t.macros[k]
                c.text(X, cy, tag, 12, 700, 'source Macro')
                slider(c, X + 22, cy, W - 22, v, handle=(7, 13), mark=m)
                mapped(c, X + 22, cy, W - 22, f'{t.name} {r}')
                c.target(X, cy - 12, W, 24, f'{t.name} {r}')
        elif r == 'Output' and not main:
            field(c, X, cy - 12, W, 24, t.out or 'Main', menu=True, name=t.name + ' output')


def mapped(c, x, cy, w, name):
    if c.map:
        c.box(x - 3, cy - 11, w + 6, 22, None, r=3, stroke='source ' + c.map[1], sw=1.5, name='Map ' + name)
        c.path(x + w - 9, cy - 9, 'M3 0V6M0 3H6', stroke='source ' + c.map[1], sw=2, name='Plus')


def cv_row(c, x, y, w, i, item, clipping):
    n, v, src = item
    c.box(x, y, w, 24, 'panel', name=f'CV {i + 1}')
    c.box(x, y, 22, 24, 'field', name='Number box')
    c.text(x + 11, y + 12, str(i + 1), 13, 600, align='centre')
    t = c.text(x + 29, y + 12, n, 13)
    if src:
        c.text(x + 29 + t + 7, y + 12, src[0], 12, 700, 'source ' + src[1])
    s = num(v) + ' V' if abs(v * 10 - round(v * 10)) < .01 else f'{v:.2f} V'
    if clipping:
        c.box(x + w - 66, y + 2, 64, 20, 'warning', r=2, name='Clipping', edge=True)
        warn_sign(c, x + w - 61, y + 12, 10, 'ink on light', 'Clipping')
    c.text(x + w - 7, y + 12, s, 13, 700, 'ink on light' if clipping else 'ink', 'right')


def cv_large(c, x, y, w, h, i, item, clipping):
    n, v, src = item
    c.box(x, y, w, h, 'panel', name=f'CV {i + 1}')
    c.box(x, y, 26, h, 'field', name='Number box')
    c.text(x + 13, y + h / 2, str(i + 1), 17, 700, align='centre')
    c.text(x + 34, y + 16, n, 15, width=80)
    if src:
        c.text(x + 118, y + 16, src[0], 14, 700, 'source ' + src[1])
    if clipping:
        c.box(x + w - 86, y + 3, 82, 26, 'warning', r=2, name='Clipping', edge=True)
        warn_sign(c, x + w - 81, y + 16, 12, 'ink on light', 'Clipping')
    c.text(x + w - 8, y + 16, (num(v) if abs(v * 10 - round(v * 10)) < .01 else f'{v:.2f}') + ' V', 21, 700, 'ink on light' if clipping else 'ink', 'right')
    volt_bar(c, x + 34, y + h - 14, w - 44, 8, v, clipping)


def volt_bar(c, x, y, w, h, v, clipping):
    c.box(x, y, w, h, 'well', name='Range')
    a = w / 2 * min(1, abs(v) / 5)
    c.box(x + w / 2 - (a if v < 0 else 0), y, max(a, .1), h, 'warning' if clipping else 'meter', name='Voltage')
    c.box(x + w / 2 - 1, y - 2, 2, h + 4, 'ink', name='0 V')


def wave(kind, w, h):
    p, N, last = [], 60, None
    for i in range(N + 1):
        t = i / N * 2
        q = t % 1
        y = {'LFO': math.sin(2 * math.pi * t), 'Follower': math.exp(-((t * 3) % 1) * 3.2) * 1.7 - .9, 'Sequencer': [.2, .8, -.4, .5, -.8, .1, .9, -.2][int(t * 4) % 8],
             'Random': [.1, .5, -.6, .9, -.2, -.9, .3, .6][int(t * 4) % 8], 'Envelope': (q / .12 if q < .12 else .25 + .75 * math.exp(-(q - .12) * 9) if q < .7 else .25 * math.exp(-(q - .7) * 12)) * 1.8 - .9}.get(kind, 0)
        if kind in ('Sequencer', 'Random') and last is not None and y != last:
            p.append((i / N * w, last))
        p.append((i / N * w, y))
        last = y
    return 'M' + 'L'.join(f'{a:.1f} {h / 2 - b * h / 2:.1f}' for a, b in p)


def source_row(c, x, y, w, s, selected):
    tag, kind, name, n = s
    c.box(x, y, w, 28, 'panel', name=name)
    chip(c, x + 2, y + 2, 30, 24, tag, kind)
    c.text(x + 40, y + 14, name, 13, 600 if selected else 400, width=w - 40 - 84)
    if c.patch:
        c.patch.source(x + w - 14, y + 14, tag, kind, bool(n))
        w -= 28
        n = ''
    if kind in ('LFO', 'Envelope', 'Sequencer', 'Follower', 'Random'):
        c.path(x + w - 80, y + 6, wave(kind, 46, 16), stroke='source ' + kind, sw=1.5, name='Output')
    elif kind == 'Macro':
        slider(c, x + w - 80, y + 14, 46, .62, handle=(6, 12))
    if n:
        c.text(x + w - 8, y + 14, n, 13, 600, 'muted', 'right')
    c.target(x, y, w, 28, name)
    if selected:
        c.box(x, y, w, 28, None, stroke='ink', sw=2, name='Selected')
