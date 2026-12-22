# SPDX-License-Identifier: AGPL-3.0-or-later
"""The main window at any size: what stands where, and what gives way."""
import math

from kit import Canvas, text_width
from parts import (arrow_down, button, chip, cv_large, cv_row, field, meter_pair, num, overview, param, play_sign, scene, segments, slider, slot, source_row, stop_mark, strip, tabs,
                   track_head, volt_bar, warn_sign)
from projects import Track

TOP, STATUS, GAP = 52, 30, 6


class Plan:
    """Sizes of the areas. In a smaller window the left panel folds first, then the
    strips keep only level, Mute and Solo, then the lower area gets shorter, and
    the Grid shrinks last."""

    def __init__(self, w, h, perform, project, left=None, timeline=False):
        self.w, self.h, self.perform = w, h, perform
        self.left_open = left if left is not None else w >= 1600
        self.left = 244 if self.left_open else 76 if perform else 40
        self.scene_w = 146 if perform else 124
        self.col = (116 if w < 2200 else 128) if perform else (86 if w < 2200 else 100)
        self.rcol = 94 if perform else self.col
        self.head = 38 if perform else 30
        self.wait = 44 if perform else 0
        self.slot_h, self.pitch = (42, 44) if perform else (24, 26)
        n = len(project.returns)
        self.rows = [] if perform else ['Pan'] + ['Send ' + r.name[0] for r in project.returns] + ['Input', 'Output']
        small = 130 if perform else 112
        pref, least = (134, 92) if perform else (344, 252)
        body = h - TOP - STATUS - 28 - self.head - self.wait - 4 * GAP
        want = (8 if perform else 10) * self.pitch
        if w >= 2200 and not perform:
            pref = 440
        # rows of the strips that find room; the strips scroll to the others
        fit = int((body - pref - want - 130) // 26)
        self.compact = perform or fit < min(4, len(self.rows))
        self.rows_seen = 0 if self.compact else min(fit, len(self.rows))
        self.strip = small if self.compact else 130 + 26 * self.rows_seen
        self.lower = max(least, min(pref, body - self.strip - want))
        # whole Scenes only; what is left over goes to the lower area
        self.scenes = max(1, int((body - self.strip - self.lower + 2) // self.pitch))
        self.grid = self.scenes * self.pitch
        self.lower = body - self.strip - self.grid
        self.all_rows, self.rows = self.rows, self.rows[:self.rows_seen]
        self.gx = self.left + GAP            # the Scenes column
        self.tx = self.gx + self.scene_w + 4  # the first track
        free = w - self.tx - GAP - 24        # 24 px for the Scenes' scroll bar
        third = int((w - self.gx) / 3)
        need = max((n + 1) * self.rcol + n * 2, 290 if perform else 262)
        self.right = min(third, need)
        self.returns_seen = min(n, int((self.right + 2) // (self.rcol + 2)) - 1)
        self.right = max(self.right if self.returns_seen == n else (self.returns_seen + 1) * (self.rcol + 2) - 2, 290 if perform else 262)
        self.rx = w - GAP - self.right
        self.tracks_w = free - self.right
        self.y_strip_top = TOP + GAP
        self.y_head = self.y_strip_top + 28 + GAP
        self.y_grid = self.y_head + self.head + self.wait + 2
        self.y_mix = self.y_grid + self.grid + GAP - 2
        self.y_low = self.y_mix + self.strip + GAP
        self.y_status = h - STATUS


def widths(p, tracks, first=0):
    """As many tracks as fit at the least width, widened a little to fill the room."""
    ws = [p.col + (18 if t.kind == 'Group' and not p.perform else 0) for t in tracks]
    n, a = 0, 0
    while first + n < len(ws) and a + ws[first + n] <= p.tracks_w:
        a += ws[first + n] + 2
        n += 1
    wider = min(22, (p.tracks_w - a + 2) / max(1, n))
    return [w + wider for w in ws], n


def draw(name, w, h, project, perform=False, left=None, first=0, later=False, tab=None):
    p = Plan(w, h, perform, project, left)
    c = Canvas(name, w, h)
    transport(c, p, project, later)
    left_panel(c, p, project, later)
    grid(c, p, project, first, later)
    lower(c, p, project, tab)
    status(c, p, project)
    return c, p


# ---------------------------------------------------------------- transport
def transport(c, p, pr, later):
    with c.area('Transport', 0, 0, p.w, TOP, 'bar'):
        x = 6
        for s in ('File', 'Edit', 'View'):
            tw = text_width(s, 14)
            c.text(x + 8, 26, s, 14)
            c.target(x, 10, tw + 16, 32, s)
            x += tw + 16
        x += 6
        if later:
            c.box(x, 8, 40, 36, 'field', r=3, stroke='edge', name='Record', edge=True)
            c.dot(x + 11, 17, 18, None, 'ink', 2, 'Record ring', edge=True)
            c.dot(x + 16, 22, 8, 'ink', name='Record dot')
            c.target(x, 8, 40, 36, 'Record')
            x += 44
        on = not pr.empty
        c.box(x, 8, 46, 36, 'live' if on else 'field', r=3, stroke=None if on else 'edge', name='Play', edge=True)
        play_sign(c, x + 16, 26, 17, 'ink on light' if on else 'ink', name='Play sign')
        c.target(x, 8, 46, 36, 'Play')
        x += 50
        c.box(x, 8, 46, 36, 'field', r=3, stroke='edge', name='Stop', edge=True)
        c.box(x + 16.5, 19.5, 13, 13, 'ink', name='Stop sign', edge=True)
        c.target(x, 8, 46, 36, 'Stop')
        x += 56
        c.box(x, 8, 92, 36, 'stop all', r=18, stroke='white', sw=1.5, name='Stop all sound', edge=True)
        c.path(x + 13, 19, 'M0 4H4L9 0V14L4 10H0Z', 'white', name='Loudspeaker', box=(8, 14))
        c.path(x + 25, 22.5, 'M0 0L7 7M7 0L0 7', stroke='white', sw=2, name='Crossed out')
        c.text(x + 38, 19, 'Stop all', 13, 700, 'white')
        c.text(x + 38, 33, 'sound', 13, 700, 'white')
        c.target(x, 8, 92, 36, 'Stop all sound')
        x += 104
        c.text(x, 26, pr.position, 31, 700, name='Position')
        c.target(x, 8, 104, 36, 'Position')
        x += 112
        t = c.text(x, 26, pr.tempo, 31, 700, name='Tempo')
        c.text(x + t + 6, 32, 'BPM', 13, fill='muted')
        c.target(x, 8, t + 6, 36, 'Tempo')
        x += t + 44
        # from the right: what says how the window is used
        r = p.w - 8
        r -= 62
        c.box(r, 10, 62, 32, 'field', r=3, stroke='edge', name='Lock', edge=True)
        c.path(r + 10, 18, 'M2 8V5A4 4 0 0 1 9.5 3.2', stroke='ink', sw=2, name='Shackle')
        c.box(r + 9, 25, 14, 10, 'ink', r=1, name='Lock body')
        c.text(r + 29, 26, 'Lock', 14)
        c.target(r, 10, 62, 32, 'Lock')
        r -= 6 + 96
        c.box(r, 10, 96, 32, 'field', r=3, stroke='edge', name='Patch view', edge=True)
        c.dot(r + 8, 18, 16, 'nickel', name='Jack')
        c.dot(r + 12, 22, 8, 'well', name='Hole')
        c.text(r + 30, 26, 'Patch view', 14)
        c.target(r, 10, 96, 32, 'Patch view')
        r -= 6 + 138
        segments(c, r, 10, ['Perform', 'Build'], 'Perform' if p.perform else 'Build', 32, 15, [74, 64])
        end = r
        # the settings in between
        gap = 8 if p.w < 1400 else 12
        for l, v, wd, menu in (('Signature', '4 / 4', 56, 0), ('Launch', '1 bar', 66, 1)):
            c.text(x, 12, l, 12, fill='muted')
            field(c, x, 21, wd, 24, v, menu=menu, name=l)
            x += wd + gap
        c.text(x, 12, 'Metronome', 12, fill='muted')
        button(c, x, 21, 34, 24, 'Off', name='Metronome')
        slider(c, x + 40, 33, 44, .5, handle=(6, 13))
        c.target(x + 38, 21, 48, 24, 'Metronome volume')
        x += 88 + gap
        c.text(x, 12, 'Next Actions', 12, fill='muted')
        button(c, x, 21, 58, 24, 'On', on=True, name='Next Actions')
        x += 62
        c.spare = end - x


# ---------------------------------------------------------------- the left panel
def left_panel(c, p, pr, later):
    top, H = TOP, p.h - TOP - STATUS
    with c.area('Left panel', 0, top, p.left, H, 'ground', clip=True):
        c.box(p.left - 1, top, 1, H, 'line', name='Line')
        if not p.left_open:
            return rail(c, p, pr, top, H)
        c.box(0, top, p.left - 1, 34, 'bar', name='Tabs ground')
        tabs(c, 8, top + 6, ['Sources'] + (['Browser'] if later else []), 'Browser' if later else 'Sources')
        fold_button(c, p.left - 34, top + 6, True)
        W = p.left - 17
        if later:
            return browser(c, top + 42, W)
        y = top + 42
        big = p.perform
        cvh = 30 + (len(pr.cv) * ((58 if H > 800 else 48) if big else 26) if pr.cv else 44)
        for title, of, rows in pr.sources:
            c.path(10, y + 10, 'M0 0H10L5 6Z', 'ink', name='Fold', box=(10, 3))
            t = c.text(26, y + 13, title, 14, 600)
            if of:
                c.text(26 + t + 7, y + 13, of, 13, fill='muted')
            c.target(4, y, 150, 26, title)
            if title != 'Notes and voices':
                button(c, 8 + W - 54, y + 1, 54, 24, '+ Add', name='Add to ' + title)
            y += 30
            if not rows:
                note = {'This track': 'No Modulators yet', 'Notes and voices': 'Here with a MIDI Track', 'Project': 'Reaches every track'}[title]
                c.text(26, y + 9, note, 13, fill='muted')
                y += 26
            for k, s in enumerate(rows):
                source_row(c, 8, y, W, s, title == 'This track' and k == 0)
                y += 30
            y += 8
        y = top + H - cvh
        c.box(0, y - 6, p.left - 1, cvh + 6, 'ground', name='CV ground')
        c.box(8, y - 6, W, 1, 'line', name='Line')
        c.text(10, y + 11, 'CV outputs', 14, 600)
        if not pr.cv:
            c.text(10, y + 34, 'None yet. Choose them in Settings', 13, fill='muted')
        for i, it in enumerate(pr.cv):
            if big:
                rh = 58 if H > 800 else 48
                cv_large(c, 8, y + 28 + i * rh, W, rh - 4, i, it, i == 3)
            else:
                cv_row(c, 8, y + 26 + i * 26, W, i, it, i == 3)


def fold_button(c, x, y, opened, w=28):
    c.box(x, y, w, 26, 'field', r=3, stroke='edge', name='Fold the panel', edge=True)
    c.path(x + w / 2 - 6, y + 8, 'M5 0L0 5L5 10M11 0L6 5L11 10' if opened else 'M0 0L5 5L0 10M6 0L11 5L6 10', stroke='ink', sw=1.8, name='Fold')
    c.target(x, y, w, 26, 'Fold the panel')


def rail(c, p, pr, top, H):
    """The panel folded: the Sources' tags, and the CV outputs with their voltage."""
    w = p.left - 1
    big = p.perform
    fold_button(c, 6, top + 6, False, w - 12)
    y = top + 42
    cvh = len(pr.cv) * (40 if big else 27)
    end = top + H - cvh - 30
    x = 6
    for title, _, rows in pr.sources:
        if title == 'Notes and voices':
            continue
        for s in rows:
            if y + 24 > end:
                break
            chip(c, x, y, 28, 24, s[0], s[1])
            c.target(x, y, 28, 24, s[2])
            if big and x == 6:
                x = 40
            else:
                x, y = 6, y + 28
        if x != 6:
            x, y = 6, y + 28
        c.box(6, y + 1, w - 12, 1, 'line', name='Line')
        y += 8
    if not pr.cv:
        return
    y = top + H - cvh - 24
    c.text(w / 2, y + 10, 'CV', 13, 600, 'muted', 'centre')
    y += 22
    for i, (n, v, src) in enumerate(pr.cv):
        cl = i == 3
        if big:
            c.box(4, y, w - 8, 38, 'panel', name=f'CV {i + 1}')
            c.text(9, y + 13, str(i + 1), 14, fill='muted')
            if cl:
                c.box(19, y + 2, w - 24, 21, 'warning', r=2, name='Clipping', edge=True)
                warn_sign(c, 21, y + 13, 9, 'ink on light', 'Clipping')
            c.text(w - 7, y + 13, num(v) if abs(v * 10 - round(v * 10)) < .01 else f'{v:.2f}', 17, 700, 'ink on light' if cl else 'ink', 'right')
            volt_bar(c, 9, y + 28, w - 18, 5, v, cl)
            c.target(4, y, w - 8, 38, 'CV ' + str(i + 1))
            y += 40
        else:
            c.box(4, y, w - 8, 25, 'panel', name=f'CV {i + 1}')
            c.text(w / 2 - (5 if cl else 0), y + 9, str(i + 1), 13, 600, align='centre')
            if cl:
                warn_sign(c, w / 2 + 3, y + 9, 9)
            volt_bar(c, 7, y + 18, w - 14, 4, v, cl)
            c.target(4, y, w - 8, 25, 'CV ' + str(i + 1))
            y += 27


def browser(c, y, W):
    field(c, 8, y, W, 28, 'Search', name='Search')
    y += 38
    for t, items in (('Places', ['This Project', 'Samples', 'Clips', 'Presets']), ('In Samples', ['Kicks', 'Hats', 'Rain 01', 'Rain 02', 'Street 1'])):
        c.text(10, y + 11, t, 14, 600)
        y += 28
        for k, s in enumerate(items):
            on = s == 'Samples'
            c.box(8, y, W, 26, 'ink' if on else 'panel', name=s)
            c.text(20, y + 13, s, 13, 600 if on else 400, 'ink on light' if on else 'ink')
            c.target(8, y, W, 26, s)
            y += 28
        y += 10


# ---------------------------------------------------------------- the Grid and the mixer
def grid(c, p, pr, first, later):
    big = p.perform
    T = pr.tracks
    ws, count = widths(p, T, first)
    timeline = later
    # the row above: what is shown, and every track
    y = p.y_strip_top
    # Grid | Timeline is shown once there is a Timeline; until then its place is free
    if timeline:
        segments(c, p.gx, y, ['Grid', 'Timeline'], 'Timeline', 28, 14 if big else 13, [p.scene_w * .42, p.scene_w * .58], 'Grid or Timeline')
    add = 78
    ox, ow = p.tx, p.w - GAP - p.tx - add - 6
    seen = list(range(first, first + count))
    if timeline:
        seen = [0, len(T) - 1]
    overview(c, ox, y, ow, 28, T, (seen[0], seen[-1]))
    button(c, p.w - GAP - add, y, add, 28, '+ Track')
    if timeline:
        timeline_view(c, p, pr)
    else:
        # Scenes
        c.box(p.gx, p.y_head, p.scene_w, p.head, 'panel', name='Scenes head')
        c.text(p.gx + 10, p.y_head + p.head / 2, 'Scenes', 16 if big else 13, fill='muted')
        button(c, p.gx + p.scene_w - 30, p.y_head + p.head / 2 - 12, 26, 24, '+', name='Add Scene')
        if big:
            c.text(p.gx + 10, p.y_head + p.head + p.wait / 2, 'Next Actions', 15, fill='muted')
        with c.area('Scenes', p.gx, p.y_grid, p.scene_w, p.grid, clip=True):
            for i in range(p.scenes):
                scene(c, p.gx, p.y_grid + i * p.pitch, p.scene_w, p.slot_h, i, pr.scenes[i], i == pr.playing_scene, big)
        if p.rows:
            names(c, p)
        x = p.tx
        cut = p.tx + p.tracks_w
        with c.area('Tracks', p.tx - 3, p.y_head, p.tracks_w + 6, p.y_low - p.y_head, clip=True):
            for i in range(first, len(T)):
                if i not in seen:
                    break
                column(c, p, pr, T[i], x, ws[i])
                x += ws[i] + 2
        if pr.empty:
            hint(c, p, x + 30)
        # the Scenes' scroll bar
        sx = cut + 8
        n = 30 if not pr.empty else 24
        hh = max(24, p.grid * p.scenes / n)
        c.box(sx, p.y_grid, 8, p.grid, 'well', r=4, name='Scroll groove')
        c.box(sx, p.y_grid, 8, hh, 'edge', r=4, name='Scroll bar', edge=True)
        c.target(sx - 8, p.y_grid, 24, p.grid, 'Scenes scroll bar')
        if p.rows_seen < len(p.all_rows):
            sy, sh = p.y_mix + 126, p.rows_seen * 26
            c.box(sx, sy, 8, sh, 'well', r=4, name='Scroll groove')
            c.box(sx, sy, 8, sh * p.rows_seen / len(p.all_rows), 'edge', r=4, name='Scroll bar', edge=True)
            c.target(sx - 8, sy, 24, sh, 'Strips scroll bar')
    right(c, p, pr, timeline)


def names(c, p):
    """What the strips' rows are, once at the left. Each can be hidden."""
    y = p.y_mix + p.strip - 4 - len(p.rows) * 26
    c.text(p.gx + 10, p.y_mix + 14, 'Volume', 13, fill='muted')
    done = False
    for k, r in enumerate(p.rows):
        cy = y + k * 26 + 13
        label = r
        c.text(p.gx + 10, cy, label, 13, fill='muted')
        if r.startswith('Send'):
            if done:
                continue
            done = True
            what = 'Sends'
        else:
            what = r + 's'
        if r == 'Pan':
            continue
        button(c, p.gx + p.scene_w - 44, cy - 12, 38, 24, 'Hide', name='Hide ' + what)


def bars_of(pr, t):
    by = {q.name: q for q in pr.tracks}
    out, g = [], t.group
    while g:
        out.insert(0, by[g].colour)
        g = by[g].group
    return out


def column(c, p, pr, t, x, w):
    sel = t.name == pr.selected
    with c.area(t.name + ' column', x, p.y_head, w, p.y_low - p.y_head):
        track_head(c, x, p.y_head, w, p.head, t, sel, p.perform, bars=bars_of(pr, t))
        if p.perform:
            y = p.y_head + p.head
            c.box(x, y, w, p.wait - 2, 'bar', name='Next Action')
            nx = {'Breaks': ('4.2.2', 'Amen full'), 'Pad': ('4.2.2', 'Wide'), 'Keys': ('8.2.2', 'Chords'), 'Vox': ('0.2.2', 'Hook')}.get(t.name)
            if nx:
                c.text(x + 7, y + 12, nx[0], 20, 700)
                c.text(x + 7, y + 32, nx[1], 15, width=w - 12)
            else:
                c.box(x + 7, y + 20, 10, 2, 'muted', name='Nothing waits')
        with c.area('Slots', x - 2, p.y_grid - 2, w + 4, p.grid + 2, clip=True):
            for i in range(p.scenes):
                slot(c, x, p.y_grid + i * p.pitch, w, p.slot_h, t, i, pr.selected_slot == (t.name, i), p.perform)
        strip(c, x, p.y_mix, w, p.strip, t, p.rows, p.perform)


def hint(c, p, x):
    y = p.y_grid + 20
    c.text(x, y, 'Start here', 18, 600)
    c.text(x, y + 28, 'Drop an audio or MIDI file on a Slot, or right-click a Slot for more.', 14, fill='muted')
    xx = x
    for s in ('+ Audio Track', '+ MIDI Track', '+ Group', '+ Return'):
        wd = text_width(s, 14) + 24
        button(c, xx, y + 48, wd, 30, s, size=14)
        xx += wd + 8


def right(c, p, pr, timeline=False):
    """Returns and Main: always in sight, in at most a third of the width."""
    big = p.perform
    x0, W = p.rx, p.right
    main = Track('Main', 'Neutral', -1 if not pr.empty else 0, kind='Main', mute=pr.empty)
    cols = pr.returns[:p.returns_seen] + [main]
    n = len(cols)
    cw = min((W - 2 * (n - 1)) / n, p.rcol + 40)
    X0 = x0 + W - n * cw - 2 * (n - 1)
    c.box(x0 - 7, p.y_head, 1, p.y_low - GAP - p.y_head, 'line', name='Line')
    for i, t in enumerate(cols):
        x = X0 + i * (cw + 2)
        track_head(c, x, p.y_head, cw, p.head, t, False, big, stop=False)
        strip(c, x, p.y_mix, cw, p.strip, t, p.rows, big)
    y = p.y_head + p.head
    top = y + 6
    if len(pr.returns) > p.returns_seen:
        ww = p.returns_seen * (cw + 2) - 2
        more = len(pr.returns) - p.returns_seen
        c.box(X0, y + 10, ww - 74, 8, 'well', r=4, name='Scroll groove')
        c.box(X0, y + 10, (ww - 74) * p.returns_seen / len(pr.returns), 8, 'edge', r=4, name='Returns scroll bar', edge=True)
        c.target(X0, y + 2, ww - 74, 24, 'Returns scroll bar')
        c.text(X0 + ww, y + 14, f'{more} more', 13, fill='muted', align='right')
        top += 26
    bottom = p.y_grid + p.grid - 2
    with c.area('Next', x0, top, W, bottom - top, 'bar', clip=True, r=4):
        H = bottom - top
        x = x0 + 12
        if big:
            c.text(x, top + 16, 'Next', 16, fill='muted')
            if pr.next:
                left, tr, now, then, bar = pr.next
                c.text(x, top + 60, left, 76, 700, name='Countdown')
                c.text(x, top + 116, tr, 22, 600)
                c.text(x, top + 142, now, 18, fill='muted')
                c.text(x, top + 166, f'then {then}, at bar {bar}', 18)
            by = bottom - 56
            button(c, x0 + 10, by, (W - 28) * .56, 46, '', name='Stop all clips')
            c.box(x0 + 22, by + 16, 14, 14, 'ink', name='Stop')
            c.text(x0 + 46, by + 23, 'Stop all clips', 17, 600)
            button(c, x0 + 18 + (W - 28) * .56, by, (W - 28) * .44, 46, 'Cancel waiting', size=16)
            return
        if pr.next:
            left, tr, now, then, bar = pr.next
            c.text(x, top + 18, 'Next', 13, fill='muted')
            t = c.text(x + 34, top + 18, left, 22, 700)
            c.text(x + 34 + t + 10, top + 18, f'{tr}: {then}', 14, 600, width=W - t - 68)
        else:
            c.text(x, top + 18, 'Nothing waits', 13, fill='muted')
        by = bottom - 34
        if pr.launch and not timeline and by - (top + 36) >= 28 + 5 * 27:
            nm, col, rows = pr.launch
            yy = top + 36
            c.box(x0, yy, W, 1, 'line', name='Line')
            c.box(x, yy + 9, 4, 16, 'track ' + col, name='Colour')
            t = c.text(x + 11, yy + 17, nm, 15, 600)
            c.text(x + 11 + t + 8, yy + 17, 'the selected clip', 13, fill='muted')
            fw = min(170, W - 114)
            for i, (a, b) in enumerate(rows):
                c.text(x + (12 if i > 2 else 0), yy + 42 + i * 27, a, 13, fill='muted')
                field(c, x + 92, yy + 30 + i * 27, fw, 24, b, menu=True, name=a)
        bw = min(170, (W - 28) / 2)
        button(c, x0 + 10, by, bw, 26, '', name='Stop all clips')
        c.box(x0 + 19, by + 8, 10, 10, 'ink', name='Stop')
        c.text(x0 + 35, by + 13, 'Stop all clips', 13)
        button(c, x0 + 18 + bw, by, bw, 26, 'Cancel waiting')


def timeline_view(c, p, pr):
    """Room for the Timeline: tracks as rows, their level, Mute, Solo and arm at the left."""
    hw = 330
    x0, y0 = p.gx, p.y_head
    x1 = p.rx - 14
    bottom = p.y_low - GAP
    tx = x0 + hw + 4
    c.box(x0, y0, hw, 30, 'panel', name='Tracks head')
    c.text(x0 + 10, y0 + 15, 'Tracks', 13, fill='muted')
    c.box(tx, y0, x1 - tx, 30, 'panel', name='Ruler')
    bars = 32
    bw = (x1 - tx) / bars
    rh = 52
    rows = int((bottom - y0 - 32) // (rh + 2))
    for i, t in enumerate(pr.tracks[:rows]):
        y = y0 + 32 + i * (rh + 2)
        sel = t.name == pr.selected
        with c.area(t.name + ' row', x0, y, hw, rh, 'panel'):
            c.box(x0, y, 4, rh, 'track ' + t.colour, name='Colour')
            ind = 14 * t.depth
            if sel:
                c.box(x0 + 4, y, 112, rh, 'ink', name='Selected')
            if t.kind == 'Group':
                c.path(x0 + 13, y + 23, 'M0 0H10L5 6Z', 'ink', name='Fold', box=(10, 3))
                c.target(x0, y, 28, rh, 'Fold ' + t.name)
            nl = x0 + 14 + ind + (16 if t.kind == 'Group' else 0)
            c.text(nl, y + 26, t.name, 14, 600, 'ink on light' if sel else 'ink', width=x0 + 114 - nl)
            if t.kind == 'CV':
                c.text(x0 + 124, y + 15, f'pitch {t.volts[0]:g} V', 13)
                c.text(x0 + 124, y + 37, f'gate {t.volts[1]:.1f} V', 13)
            else:
                c.text(x0 + 124, y + 16, num(t.gain), 14, 700)
                c.target(x0 + 118, y + 1, 40, 25, t.name + ' volume, typed')
                slider(c, x0 + 124, y + 38, 82, max(.05, (t.gain + 40) / 46))
                c.target(x0 + 120, y + 26, 90, 25, t.name + ' volume')
                for k in (0, 1):
                    c.box(x0 + 162, y + 11 + k * 6, 44, 4, 'well', name='Meter')
                    if not t.mute:
                        c.box(x0 + 162, y + 11 + k * 6, 30 - k * 3, 4, 'meter', name='Level')
            for k, (n, on) in enumerate((('M', t.mute), ('S', t.solo))):
                button(c, x0 + 218 + k * 32, y + 14, 28, 24, n, on, weight=600, name=f'{t.name} {n}')
            if t.kind != 'Group':
                c.box(x0 + 288, y + 14, 28, 24, 'field', r=3, stroke='edge', name='Arm', edge=True)
                c.dot(x0 + 296, y + 20, 12, None, 'ink', 2, 'Arm ring', edge=True)
                c.target(x0 + 288, y + 14, 28, 24, t.name + ' arm')
        c.box(tx, y, x1 - tx, rh, 'well', name=t.name + ' lane')
    for b in range(0, bars, 4):
        x = tx + b * bw
        c.text(x + 5, y0 + 15, str(b + 21), 13, 600 if b % 8 == 4 else 400)
        c.box(x, y0, 1, 32 + rows * (rh + 2) - 2, 'line', name='Bar line')
    plan = {'Kick': [(4, 12), (16, 16)], 'Hats': [(8, 8), (16, 12)], 'Breaks': [(16, 12)], 'Bass': [(4, 24)], 'Acid': [(8, 8), (20, 8)], 'Pad': [(0, 16), (16, 16)], 'Keys': [(8, 4), (16, 10)], 'Vox': [(9, 6), (18, 8)], 'Field': [(0, 8), (28, 4)]}
    for i, t in enumerate(pr.tracks[:rows]):
        y = y0 + 32 + i * (rh + 2)
        nm = [q for q in t.clips if q] or ['']
        for k, (a, n) in enumerate(plan.get(t.name, [])):
            x, w = tx + a * bw + 3, n * bw - 5
            c.box(x, y + 2, w, rh - 4, 'tint ' + t.colour, r=2, stroke='track ' + t.colour, name='Clip', edge='tb')
            c.box(x, y + 2, w, 18, 'track ' + t.colour, r=2, name='Clip name')
            c.text(x + 6, y + 11, nm[min(k * 2, len(nm) - 1)], 13, 600, 'ink on light', width=w - 10)
            c.target(x, y + 2, w, rh - 4, 'Clip')
    ph = tx + 12.4 * bw
    c.box(ph, y0 + 30, 2, rows * (rh + 2), 'live', name='Playing here')


# ---------------------------------------------------------------- the lower area
def lower(c, p, pr, tab):
    x0, y, H = p.left, p.y_low, p.lower + GAP
    H = p.y_status - y
    W = p.w - x0
    with c.area('Lower area', x0, y, W, H, 'bar', clip=True):
        c.box(x0, y, W, 1, 'line', name='Line')
        t = next(q for q in pr.tracks if q.name == pr.selected)
        kind = {'Audio': 'Audio Track', 'MIDI': 'MIDI Track', 'CV': 'MIDI Track'}[t.kind]
        cy = y + 20
        c.box(x0 + 10, cy - 9, 5, 18, 'track ' + t.colour, name='Colour')
        tw = c.text(x0 + 22, cy, t.name, 18, 600)
        c.text(x0 + 22 + tw + 8, cy + 1, kind, 13, fill='muted')
        names_ = ['Controls', 'Devices'] if p.perform else ['Chain', 'Clip', 'Scene', 'Source']
        end = tabs(c, x0 + 210, y + 6, names_, tab or names_[0], 28, 15 if p.perform else 14)
        r = p.w - GAP - 28
        c.box(r, y + 7, 28, 26, 'field', r=3, stroke='edge', name='Fill the window', edge=True)
        c.path(r + 8, y + 14, 'M0 4V0H4M8 0H12V4M12 8V12H8M4 12H0V8', stroke='ink', sw=1.8, name='Fill sign')
        c.target(r, y + 7, 28, 26, 'Fill the window')
        r -= 34
        for k in range(3):
            c.box(r + 4, y + 15 + k * 4, 20, 2, 'edge', name='Grip', edge=k == 1)
        c.target(r, y + 7, 28, 26, 'Drag taller')
        if not p.perform:
            r -= 90
            button(c, r, y + 7, 82, 26, '+ Device')
        c.box(x0, y + 34, W, 1, 'line', name='Line')
        if p.perform:
            controls(c, x0, y + 40, W, H - 46)
        elif pr.empty:
            c.text(x0 + 22, y + 64, 'No Devices yet. Add an effect, or an Instrument on a MIDI Track.', 14, fill='muted')
        else:
            chain(c, x0 + 8, y + 42, W - 16, H - 50, t)


TILES = [('Tone', '62 %', .62, None), ('Space', '35 %', .35, None), ('Motion', '48 %', .48, None), ('Dirt', '12 %', .12, None),
         ('Cutoff', '1.84 kHz', .58, ('L1', 'LFO', 'Offset', .34, .82)), ('Feedback', '42 %', .42, ('F1', 'Follower', 'Range', .2, .7)), ('Drive', '4.0 dB', .3, None), ('Mix', '25 %', .25, None),
         ('Attack', '480 ms', .55, None), ('Release', '2.1 s', .7, None), ('Width', '80 %', .8, None), ('Size', '74 %', .74, None)]


def controls(c, x0, y, W, H):
    from parts import hatch
    n = 8 if W < 1700 else 12
    rows = max(1, int((H + 4) // 46))
    h = (H - 4 * (rows - 1)) / rows
    w = (W - 16 - 6 * (n - 1)) / n
    for i, (l, v, q, m) in enumerate(TILES[:n * rows]):
        x, yy = x0 + 8 + (i % n) * (w + 6), y + (i // n) * (h + 4)
        c.box(x, yy, w, h, 'panel', r=2, stroke='edge', name=l, edge=True)
        vw = c.text(x + w - 9, yy + 15, v, 18, 700, align='right')
        t = c.text(x + 9, yy + 15, l, 16, width=w - vw - 24 - (20 if m else 0))
        if m:
            c.text(x + 9 + t + 6, yy + 15, m[0], 14, 700, 'source ' + m[1])
        gy, gh, gw = yy + h - 13, 8, w - 18
        c.box(x + 9, gy, gw, gh, 'well', stroke='edge', name='Groove', edge=True)
        if not m:
            c.box(x + 9, gy, gw * q, gh, 'ink', name='Value')
        elif m[2] == 'Offset':
            hatch(c, x + 9 + gw * m[3], gy, gw * (m[4] - m[3]), gh, 'source ' + m[1])
            c.box(x + 6 + gw * q, gy - 3, 7, gh + 6, 'ink', r=1, name='Handle')
        else:
            c.box(x + 9 + gw * m[3], gy, gw * (m[4] - m[3]), gh, 'source ' + m[1], name='Range')
            c.box(x + 6 + gw * q, gy - 3, 8, gh + 6, 'ground', r=1, stroke='ink', sw=2, name='Handle')
        c.target(x, yy, w, h, l)


FILTER = [('Type', 'Low pass', 'menu'), ('Slope', '24 dB', 'menu'), ('Frequency', '1.84 kHz', .58, ('L1', 'LFO', 'Offset', .34, .82)), ('Resonance', '31 %', .31), ('Drive', '4.0 dB', .3),
          ('Envelope', '0 %', .5), ('Attack', '10 ms', .2), ('Release', '200 ms', .4), ('LFO', '0 %', .5), ('LFO Wave', 'Sine', 'menu'),
          ('LFO Sync', '', 'on'), ('LFO Cycle', '1/4', 'menu'), ('LFO Rate', '1.0 Hz', .4), ('Stereo Phase', '0°', .02), ('Mix', '100 %', 1)]
DELAY = [('Sync', '', 'on'), ('Link', '', 'on'), ('Left Note', '3/16', 'menu'), ('Right Note', '3/16', 'menu'), ('Offset', '0 %', .5),
         ('Feedback', '42 %', .42, ('F1', 'Follower', 'Range', .2, .7)), ('Ping-pong', '', 'off'), ('Change', 'Fade', 'menu'), ('Freeze', '', 'off'), ('Mix', '25 %', .25),
         ('Low Cut', '', 'on'), ('Low Cut Freq', '180 Hz', .3), ('High Cut', '', 'on'), ('High Cut Freq', '7.2 kHz', .8)]
PLUGIN = [('Detune', '12 ct', .4), ('Attack', '480 ms', .55), ('Release', '2.1 s', .7), ('Spread', '64 %', .64, ('E1', 'Envelope', 'Offset', .64, .9)), ('Level', '−3.0 dB', .8)]


def chain(c, x, y, W, H, t):
    audio = t.kind == 'Audio'
    cards = [] if audio else [('Instrument', PLUGIN, 190, True)]
    cards += [('Filter', FILTER, None, True), ('Delay', DELAY, None, True)]
    per = max(1, int((H - 34) // 34))
    end = x + W
    if not audio:
        with c.area('Notes in', x, y, 104, H, 'panel', r=4):
            c.text(x + 10, y + 16, 'Notes in', 14, 600)
            field(c, x + 8, y + 34, 88, 24, 'All ports', menu=True)
            field(c, x + 8, y + 62, 88, 24, 'All ch', menu=True)
        x += 110
    for name, ps, w, on in cards:
        cols = math.ceil(len(ps) / per)
        w = max(w or 0, cols * 142 + (cols + 1) * 12)
        if x + w > end - 46 * (2 + len(cards) - 1 - [q[0] for q in cards].index(name)) + 6:
            folded(c, x, y, 40, H, name, on)
            x += 46
            continue
        with c.area(name, x, y, w, H, 'panel', r=4):
            card_head(c, x, y, w, name, on)
            for i, q in enumerate(ps):
                cw = (w - 12 * (cols + 1)) / cols
                param(c, x + 12 + (i // per) * (cw + 12), y + 33 + (i % per) * 34, cw, q)
        x += w + 6
    for name, on in (('Reverb', True), ('Utility', False)):
        if x + 40 > end:
            break
        folded(c, x, y, 40, H, name, on)
        x += 46


def power(c, x, y, on, name):
    c.dot(x + 6, y + 6, 14, 'live' if on else None, None if on else 'edge', 2, name + ' on', edge=True)
    if on:
        c.box(x + 12, y + 9, 2, 5, 'ink on light', name='On')
    c.target(x, y, 26, 26, name + ' On')


def card_head(c, x, y, w, name, on):
    c.box(x, y + 31, w, 1, 'line', name='Line')
    power(c, x + 4, y + 3, on, name)
    r = x + w - 30
    fold_button(c, r, y + 3, True, 26)
    r -= 28
    for k in range(3):
        c.dot(r + 5 + k * 6, y + 14, 4, 'ink', name='More')
    c.target(r, y + 3, 26, 26, name + ' menu')
    if w > 300:
        r -= 78
        c.box(r, y + 4, 74, 24, 'field', r=3, stroke='edge', name='Presets', edge=True)
        c.text(r + 8, y + 16, 'Presets', 13)
        arrow_down(c, r + 58, y + 16)
        c.target(r, y + 4, 74, 24, name + ' Presets')
        r -= 56
        segments(c, r, y + 4, ['A', 'B'], 'A', 24, 13, [26, 26], name + ' state')
    c.text(x + 32, y + 16, name, 15, 600, width=r - x - 36)


def folded(c, x, y, w, H, name, on):
    with c.area(name + ', folded', x, y, w, H, 'panel', r=4):
        fold_button(c, x + 6, y + 3, False)
        power(c, x + 7, y + 32, on, name)
        c.text(x + 13, y + H - 10, name, 14, 600, 'ink' if on else 'muted', up=True)
        if not on:
            c.text(x + w / 2, y + 66, 'Off', 13, 600, 'muted', 'centre')
        else:
            meter_pair(c, x + 23, y + 64, H - 74, .6, 5)


# ---------------------------------------------------------------- the status bar
def status(c, p, pr):
    y = p.y_status
    cy = y + STATUS / 2
    size = 15 if p.perform else 13
    with c.area('Status bar', 0, y, p.w, STATUS, 'bar'):
        c.box(0, y, p.w, 1, 'line', name='Line')
        x = 10
        if pr.problems:
            title, text = pr.problems[0]
            n = len(pr.problems)
            label = f'{n} problem' + 's' * (n > 1)
            bw = text_width(label, size, 600) + 32
            c.box(x, y + 3, bw, 24, 'warning', r=3, name='Problems', edge=True)
            warn_sign(c, x + 7, cy, 11, 'ink on light')
            c.text(x + 24, cy, label, size, 600, 'ink on light')
            c.target(x, y + 3, bw, 24, 'Problems')
            x += bw + 10
            t = c.text(x, cy, title, size, 600, 'warning')
            if p.w > 1300:
                c.text(x + t + 10, cy, text, size, width=p.w - 640 - x - t)
        else:
            c.text(x, cy, 'No problems', size, fill='muted')
        r = p.w - 8
        bw = text_width('Settings...', size) + 20
        r -= bw
        button(c, r, y + 3, bw, 24, 'Settings...', size=size)
        items = [('', 'JACK, 48 kHz, 128 frames'), ('Saved', pr.saved), ('CPU', '18 %' if not pr.empty else '2 %'), ('Dropouts', '0'), ('Clock out', 'sending' if not pr.empty else 'off')]
        for l, v in items:
            r -= 16
            vw = text_width(v, size, 400 if not l else 600)
            c.text(r - vw, cy, v, size, 400 if not l else 600, 'muted' if not l else 'ink')
            r -= vw
            if l:
                lw = text_width(l, size)
                c.text(r - 5 - lw, cy, l, size, fill='muted')
                r -= lw + 5
