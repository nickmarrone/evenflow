# SPDX-License-Identifier: AGPL-3.0-or-later
"""The main window at any size: what stands where, and what gives way."""
import copy

from kit import Canvas, text_width
from parts import button, chip, cv_large, cv_row, field, fold_button, num, overview, play_sign, scene, segments, slider, slot, source_row, strip, tabs, track_head, volt_bar, warn_sign
from projects import Track
import devices
import perform
import playing
import recording
import timeline as song_view

TOP, STATUS, GAP = 52, 30, 6


class Plan:
    """Sizes of the areas. In a smaller window the left panel folds first, then the
    strips keep only level, Mute and Solo, then the lower area gets shorter, and
    the Grid shrinks last."""

    def __init__(self, w, h, perform, project, left=None, lower=None, patch=False):
        self.w, self.h, self.perform = w, h, perform
        self.left_open = left if left is not None else w >= 1600
        self.left = left if type(left) is int else 244 if self.left_open else 76 if perform else 64 if patch else 40
        self.scene_w = 146 if perform else 124
        self.col = (116 if w < 2200 else 128) if perform else (86 if w < 2200 else 100)
        self.rcol = 94 if perform else self.col
        self.head = 38 if perform else 30
        self.wait = 44 if perform else 0
        self.slot_h, self.pitch = (42, 44) if perform else (24, 26)
        n = len(project.returns)
        self.rows = [] if perform else ['Pan'] + ['Send ' + r.name[0] for r in project.returns] + ['Input', 'Taken at', 'Output', 'Delay', 'Macro 1', 'Macro 2']
        small = 130 if perform else 112
        pref, least = (134, 92) if perform else (344, 252)
        live = getattr(project, 'live', None)
        if live and live.cue:  # Cue and the sides of the crossfader, a row of the strips
            small += 34 if perform else 26
        self.cue_row = 26 if live and live.cue and not perform else 0
        body = h - TOP - STATUS - 28 - self.head - self.wait - 4 * GAP
        want = (8 if perform else 10) * self.pitch
        if w >= 2200 and not perform:
            pref = 440
        # rows of the strips that find room; the strips scroll to the others
        fit = int((body - pref - want - 130) // 26)
        self.compact = perform or fit < min(4, len(self.rows))
        self.rows_seen = 0 if self.compact else min(fit, len(self.rows))
        self.strip = small if self.compact else 130 + self.cue_row + 26 * self.rows_seen
        everything = lower == 'all'  # the lower area fills the window
        self.lower = lower if lower and not everything else max(least, min(pref, body - self.strip - want))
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
        self.filled = everything
        if everything:
            self.y_low = TOP + GAP
            self.lower = self.y_status - self.y_low - GAP


def widths(p, tracks, first=0):
    """As many tracks as fit at the least width, widened a little to fill the room."""
    ws = [p.col + (18 if t.kind == 'Group' and not p.perform else 0) for t in tracks]
    n, a = 0, 0
    while first + n < len(ws) and a + ws[first + n] <= p.tracks_w:
        a += ws[first + n] + 2
        n += 1
    wider = min(22, (p.tracks_w - a + 2) / max(1, n))
    return [w + wider for w in ws], n


def draw(name, w, h, project, perform=False, left=None, first=0, later=False, tab=None, lower_h=None, content=None, mapping=None, more=(), select=None, title=None, add='+ Device', view=None, held=(), still=(), after=None, problems=None, song=None, tab_names=None):
    if title and title[1].startswith('Scene'):
        project = copy.copy(project)
        project.selected_slot = None
    if select:
        project = copy.copy(project)
        project.selected = select
        s = next(t for t in project.tracks if t.name == select)
        project.selected_slot = (select, 3)
        project.launch = (s.clips[3], s.colour, project.launch[2])
    p = Plan(w, h, perform, project, left, lower_h, bool(view))
    p.content, p.more, p.title, p.add = content, more, title, add
    p.song, p.tab_names = song, tab_names  # with names of its own, the window says CV (TOOL-46)
    if song:
        project = song_view.project_for(project, song)
    if song and song.show == 'Grid':  # a line under the names says which is with the Timeline
        p.line = 26
        p.scenes -= 1
        p.grid -= p.pitch
        p.y_grid += p.pitch
    c = Canvas(name, w, h)
    c.map, c.patch, c.held, p.still = mapping, view and view(c), held, still
    live = getattr(project, 'live', None)  # what milestone 5 adds (playing.py)
    c.controls = live.controls if live else None
    if problems:
        project = copy.copy(project)
        project.problems = problems
    transport(c, p, project, later or bool(song))
    left_panel(c, p, project, later)
    if not p.filled:
        grid(c, p, project, first, later)
    lower(c, p, project, tab)
    status(c, p, project)
    if c.patch:
        c.patch.finish()
    if after:
        after(c, p, project)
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
        rec = p.song and p.song.record
        if rec:
            x = recording.buttons(c, x, rec, p)
        elif later:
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
        live = getattr(pr, 'live', None)
        if live:
            x = playing.sync_button(c, x - 6, live)
        # from the right: what says how the window is used
        r = p.w - 8
        tight = (rec or live) and p.w < 1400  # only the signs, while Record needs the room
        lw, pw = (32, 32) if tight else (62, 96)
        r -= lw
        c.box(r, 10, lw, 32, 'field', r=3, stroke='edge', name='Lock', edge=True)
        c.path(r + 10, 18, 'M2 8V5A4 4 0 0 1 9.5 3.2', stroke='ink', sw=2, name='Shackle')
        c.box(r + 9, 25, 14, 10, 'ink', r=1, name='Lock body')
        if not tight:
            c.text(r + 29, 26, 'Lock', 14)
        c.target(r, 10, lw, 32, 'Lock')
        if live:
            r -= 6 + 34
            playing.map_button(c, r, live)
        r -= 6 + pw
        on = bool(c.patch)
        c.box(r, 10, pw, 32, 'ink' if on else 'field', r=3, stroke=None if on else 'edge', name='Patch view', edge=True)
        c.dot(r + 8, 18, 16, 'nickel dark' if on else 'nickel', name='Jack')
        c.dot(r + 12, 22, 8, 'well', name='Hole')
        if not tight:
            c.text(r + 30, 26, 'Patch view', 14, 400, 'ink on light' if on else 'ink')
        c.target(r, 10, pw, 32, 'Patch view')
        if on:
            r -= 8 + 122
            c.text(r, 12, 'Cables', 12, fill='muted')
            segments(c, r, 21, [c.patch.tag, 'All'], 'All' if c.patch.all else c.patch.tag, 24, 13, [28, 30], 'Cables of')
            slider(c, r + 66, 33, 52, c.patch.opacity, handle=(6, 13))
            c.target(r + 64, 21, 56, 24, "The cables' opacity")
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
        if not tight:
            slider(c, x + 40, 33, 44, .5, handle=(6, 13))
            c.target(x + 38, 21, 48, 24, 'Metronome volume')
        x += (54 if tight else 88) + gap
        c.text(x, 12, 'Next Actions', 12, fill='muted')
        button(c, x, 21, 58, 24, 'On', on=True, name='Next Actions')
        x += 62
        c.spare = end - x


# ---------------------------------------------------------------- the left panel
def left_panel(c, p, pr, later):
    top, H = TOP, p.h - TOP - STATUS
    with c.area('Left panel', 0, top, p.left, H, 'ground', clip=True):
        c.box(p.left - 1, top, 1, H, 'line', name='Line')
        live = getattr(pr, 'live', None)
        if live and live.browser and p.left_open:
            return playing.browser(c, p, top, H, live)
        if not p.left_open:
            return rail(c, p, pr, top, H)
        c.box(0, top, p.left - 1, 34, 'bar', name='Tabs ground')
        tabs(c, 8, top + 6, ['CV' if p.tab_names else 'Sources'] + (['Browser'] if later else []), 'Browser' if later else 'CV' if p.tab_names else 'Sources')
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
        c.text(10, y + 11, 'Hardware CV out' if p.tab_names else 'CV outputs', 14, 600)
        if not pr.cv:
            c.text(10, y + 34, 'None yet. Choose them in Settings', 13, fill='muted')
        for i, it in enumerate(pr.cv):
            if big:
                rh = 58 if H > 800 else 48
                cv_large(c, 8, y + 28 + i * rh, W, rh - 4, i, it, i == 3)
            else:
                cv_row(c, 8, y + 26 + i * 26, W, i, it, i == 3)


def rail(c, p, pr, top, H):
    """The panel folded: the Sources' tags, and the CV outputs with their voltage."""
    w = p.left - 1
    big = p.perform
    fold_button(c, 6, top + 6, False, w - 12)
    y = top + 42
    if getattr(pr, 'live', None):
        playing.browser_button(c, 6, top + 38, w - 12)
        y += 34
    cvh = len(pr.cv) * (40 if big else 27)
    end = top + H - cvh - 30
    x = 6
    for title, _, rows in pr.sources:
        if title == 'Notes and voices':
            continue
        for s in rows:
            if y + 24 > end:
                break
            if c.patch:
                chip(c, 6, y, 28, 24, s[0], s[1])
                c.target(6, y, 28, 24, s[2])
                c.patch.source(50 if big else 48, y + 12, s[0], s[1], bool(s[3]))
                y += 28
                continue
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
    timeline = later or bool(p.song and p.song.show == 'Timeline')
    # the row above: what is shown, and every track
    y = p.y_strip_top
    # Grid | Timeline is shown once there is a Timeline; until then its place is free
    if timeline or p.song:
        segments(c, p.gx, y, ['Grid', 'Timeline'], 'Timeline' if timeline else 'Grid', 28, 14 if big else 13, [p.scene_w * .42, p.scene_w * .58], 'Grid or Timeline')
    add = 78
    ox = p.tx
    if p.song and any(p.song.clips.get(k) for k in p.song.with_grid):
        wd = 160 if big else 132
        song_view.back(c, ox, y + 14, wd, None, 'All', big, 'All back to Timeline')
        ox += wd + 6
    ow = p.w - GAP - ox - add - 6
    seen = list(range(first, first + count))
    if timeline:
        seen = [0, len(T) - 1]
    overview(c, ox, y, ow, 28, T, (seen[0], seen[-1]))
    button(c, p.w - GAP - add, y, add, 28, '+ Track')
    if timeline:
        timeline_view(c, p, pr) if later else song_view.view(c, p, pr, p.song)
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
                if p.title and p.title[1] == f'Scene {i + 1}':
                    c.box(p.gx + 1, p.y_grid + i * p.pitch + 1, p.scene_w - 2, p.slot_h - 2, None, stroke='ink', sw=2, name='Selected')
        if p.rows:
            names(c, p, getattr(pr, 'live', None))
        elif not p.perform:
            button(c, p.gx + 6, p.y_mix + p.strip - 28, p.scene_w - 12, 24, 'Show all rows')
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


def names(c, p, live=None):
    """What the strips' rows are, once at the left. Each can be hidden."""
    y = p.y_mix + p.strip - 4 - len(p.rows) * 26
    c.text(p.gx + 10, p.y_mix + 14, 'Volume', 13, fill='muted')
    if live and live.cue:
        c.text(p.gx + 10, y - 13, 'Cue, A or B', 13, fill='muted')
        button(c, p.gx + p.scene_w - 44, y - 25, 38, 24, 'Hide', name='Hide Cue and the crossfader')
    done = False
    for k, r in enumerate(p.rows):
        cy = y + k * 26 + 13
        label = r
        c.text(p.gx + 10, cy, label, 13, fill='muted')
        if r.startswith('Macro') and r != 'Macro 1' or r == 'Taken at':
            continue
        if r.startswith('Send'):
            if done:
                continue
            done = True
            what = 'Sends'
        else:
            what = 'Macros' if r == 'Macro 1' else r + 's'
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
        if p.song:
            song_view.row_in_grid(c, p, x, p.y_grid - p.line - 2, w, p.line, t, p.song)
        if p.perform:
            y = p.y_head + p.head
            c.box(x, y, w, p.wait - 2, 'bar', name='Next Action')
            nx = {'Breaks': ('4.2.2', 'Amen full'), 'Pad': ('4.2.2', 'Wide'), 'Keys': ('8.2.2', 'Chords'), 'Vox': ('0.2.2', 'Hook')}.get(t.name)
            for kind, words, _ in getattr(t, 'rec', {}).values():  # a recording that starts or ends counts too
                nx = (words[0], 'records') if kind == 'waits' else ('4.2.2', 'then plays') if kind == 'records' else nx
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
    live = getattr(pr, 'live', None)
    if live and live.cue:
        main.cue = (False, None)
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
    live = getattr(pr, 'live', None)
    if live and live.cue:
        bottom = playing.cue_and_crossfader(c, x0, bottom, W, live, big)
    with c.area('Next', x0, top, W, bottom - top, 'bar', clip=True, r=4):
        H = bottom - top
        x = x0 + 12
        if big:
            c.text(x, top + 16, 'Next', 16, fill='muted')
            if p.still:
                perform.still_sounding(c, x0, top, W, H, pr, p.still)
                pr = copy.copy(pr)
                pr.next = None
            if pr.next and live and live.places:  # smaller, to make room for the places
                left, tr, now, then, bar = pr.next
                c.text(x, top + 50, left, 48, 700, name='Countdown')
                c.text(x, top + 86, tr, 20, 600)
                c.text(x, top + 108, f'then {then}, at bar {bar}', 16)
                playing.places_list(c, x, top + 126, W - 24, bottom - 64, live.places)
            elif pr.next:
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
        if live and live.places:
            playing.places_list(c, x, top + 40, W - 24, by - 6, live.places)
        elif pr.launch and not timeline and by - (top + 36) >= 28 + 5 * 27:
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
        name, kind, colour = p.title or (t.name, kind, t.colour)
        c.box(x0 + 10, cy - 9, 5, 18, colour if ' ' in colour else 'track ' + colour, name='Colour')
        tw = c.text(x0 + 22, cy, name, 18, 600)
        c.text(x0 + 22 + tw + 8, cy + 1, kind, 13, fill='muted')
        names_ = p.tab_names if p.tab_names and not p.perform else ['Controls', 'Devices'] if p.perform else ['Chain', 'Clip', 'Scene', 'Source']
        end = tabs(c, x0 + 210, y + 6, names_, tab or names_[0], 28, 15 if p.perform else 14)
        full = p.y_low < 120
        fw = 84 if tab == 'CV' else 28  # there one wants it often, so it says its name
        r = p.w - GAP - fw
        c.box(r, y + 7, fw, 26, 'ink' if full else 'field', r=3, stroke=None if full else 'edge', name='Fill the window', edge=True)
        c.path(r + 8, y + 14, 'M4 0V4H0M8 0V4H12M12 8H8V12M4 12V8H0' if full else 'M0 4V0H4M8 0H12V4M12 8V12H8M4 12H0V8', stroke='ink on light' if full else 'ink', sw=1.8, name='Fill sign')
        if fw > 28:
            c.text(r + 27, y + 20, 'Shrink' if full else 'Expand', 13, 600 if full else 400, 'ink on light' if full else 'ink')
        c.target(r, y + 7, fw, 26, 'Fill the window')
        r -= 34
        for k in range(3):
            c.box(r + 4, y + 15 + k * 4, 20, 2, 'edge', name='Grip', edge=k == 1)
        c.target(r, y + 7, 28, 26, 'Drag taller')
        if p.more or not p.perform:
            for label, wd in ((p.add, 82),) * bool(p.add and not p.perform) + tuple(p.more):
                r -= wd + 8
                button(c, r, y + 7, wd, 26, label)
        c.box(x0, y + 34, W, 1, 'line', name='Line')
        if p.content:
            p.content(c, x0 + 8, y + 42, W - 16, H - 50, pr, t, (end, y + 7, r - 10))
        elif p.perform:
            controls(c, x0, y + 40, W, H - 46)
        elif pr.empty:
            c.text(x0 + 22, y + 64, 'No Devices yet. Add an effect, or an Instrument on a MIDI Track.', 14, fill='muted')
        else:
            devices.sketch(c, x0 + 8, y + 42, W - 16, H - 50, t)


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
        jw = 24 if c.patch else 0
        held = l in c.held
        if jw:
            c.patch.jack(x + w - 16, yy + 15, l)
        vw = jw + c.text(x + w - 9 - jw, yy + (11 if held else 15), v, 18, 700, align='right')
        t = c.text(x + 9, yy + (11 if held else 15), l, 16, width=w - vw - 24 - (20 if m and not jw else 0))
        if held:
            button(c, x + w - 78, yy + h - 25, 72, 22, 'Release ' + m[0], on=True, name=l + ' Release')
            c.targets[-1] = (x + w - 78, yy + h - 26, x + w - 6, yy + h - 2, l + ' Release')
        if m and not held and not jw:
            c.text(x + 9 + t + 6, yy + 15, m[0], 14, 700, 'source ' + m[1])
        gy, gh, gw = yy + h - 13, 8, w - 18 - (76 if held else 0)
        c.box(x + 9, gy, gw, gh, 'well', stroke='edge', name='Groove', edge=True)
        if not m:
            c.box(x + 9, gy, gw * q, gh, 'ink', name='Value')
        elif held:
            c.box(x + 9 + gw * m[3], gy - 2, gw * (m[4] - m[3]), gh + 4, None, stroke='source ' + m[1], sw=1.5, dash=[3, 3], name='Range, paused')
            c.box(x + 6 + gw * q, gy - 3, 8, gh + 6, 'ink', r=1, name='Handle')
        elif m[2] == 'Offset':
            hatch(c, x + 9 + gw * m[3], gy, gw * (m[4] - m[3]), gh, 'source ' + m[1])
            c.box(x + 6 + gw * q, gy - 3, 7, gh + 6, 'ink', r=1, name='Handle')
        else:
            c.box(x + 9 + gw * m[3], gy, gw * (m[4] - m[3]), gh, 'source ' + m[1], name='Range')
            c.box(x + 6 + gw * q, gy - 3, 8, gh + 6, 'ground', r=1, stroke='ink', sw=2, name='Handle')
        c.target(x, yy, w - (30 if jw else 0), h, l)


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
                c.text(x + t + 10, cy, text, size, width=p.w - (640 if not (p.song and p.song.record) else 740) - x - t)
        else:
            c.text(x, cy, 'No problems', size, fill='muted')
        r = p.w - 8
        bw = text_width('Settings...', size) + 20
        r -= bw
        button(c, r, y + 3, bw, 24, 'Settings...', size=size)
        items = [('', 'JACK, 48 kHz, 128 frames'), ('Saved', pr.saved), ('CPU', '18 %' if not pr.empty else '2 %'), ('Dropouts', '0'), ('Clock out', 'sending' if not pr.empty else 'off')]
        if p.song and p.song.record and p.song.record.get('disk'):
            items.append(('Disk', p.song.record['disk']))
        for l, v in items:
            r -= 16
            vw = text_width(v, size, 400 if not l else 600)
            c.text(r - vw, cy, v, size, 400 if not l else 600, 'muted' if not l else 'ink')
            r -= vw
            if l:
                lw = text_width(l, size)
                c.text(r - 5 - lw, cy, l, size, fill='muted')
                r -= lw + 5
