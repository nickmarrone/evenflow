# SPDX-License-Identifier: AGPL-3.0-or-later
"""One sheet with every state of a Slot, Scene, track, strip, Device, control and the transport."""
import devices
from kit import Canvas, text_width
from parts import button, chip, field, param, play_sign, scene, segments, slot, source_row, strip, switch, track_head, warn_sign
from perform import focus
from projects import Track

W = 1690


def rows(c, y):
    """Draws rows of states at y[0], and moves it on."""
    def row(group, w, h, items, gap=14, x=24, title=None, down=True):
        c.text(x, y[0], title or group, 14, 600)
        cells = c.cells.setdefault(group, [])
        for label, f in items:
            top = y[0] + 20
            f(x, top)
            cells.append((label, (x - 6, top - 6, x + w + 6, top + h + 6)))
            words, line, yy = label.split(' '), '', top + h + 14
            for q in words + ['\n']:  # broken into lines as wide as the cell
                t = (line + ' ' + q).strip()
                if q == '\n' or text_width(t, 12) > w + gap - 6:
                    c.text(x, yy, line, 12, fill='muted')
                    line, yy = q, yy + 14
                else:
                    line = t
            x += w + gap
        if down:
            y[0] += h + 72
        return x
    return row


def sheet():
    c = Canvas('states-5-every-state', W, 1424)
    c.text(24, 28, 'Every state', 22, 700)
    c.text(24, 54, 'The name in a row is the same everywhere, so that only the state makes the difference. Hatching means an Offset and nothing else.', 14, fill='muted')
    y = [84]

    row = rows(c, y)

    def one(w, h, big, selected=False, foc=False, **k):
        def f(x, top):
            t = Track('Pad', 'Blue', clips=[k.pop('clip', 'Wide')], **k)
            slot(c, x, top, w, h, t, 0, selected, big)
            if foc:
                focus(c, x, top, w, h)
        return f

    def slots(w, h, big):
        s = [('Empty, stops the track', one(w, h, big, clip='')), ('Holds a clip', one(w, h, big)), ('Waits to start', one(w, h, big, waiting=(0, '0.2.2'))), ('Plays', one(w, h, big, playing=(0, .55))),
             ('Waits to stop', one(w, h, big, playing=(0, .55), stops='0.2.2')), ('Clip switched off', one(w, h, big, inactive=(0,))), ('File missing', one(w, h, big, missing=(0,))),
             ('Selected', one(w, h, big, True)), ('Selected, plays', one(w, h, big, True, playing=(0, .55))), ('Keyboard focus', one(w, h, big, foc=True)), ('Selected, with focus', one(w, h, big, True, True))]
        if not big:
            s += [('Has a Next Action', one(w, h, big, nexts=(0,))), ('Gate', one(w, h, big, modes={0: 'Gate'})), ('Toggle', one(w, h, big, modes={0: 'Toggle'})), ('Repeat', one(w, h, big, modes={0: 'Repeat'}))]
        return s
    row('Slot in Build', 94, 24, slots(94, 24, False), 13)
    row('Slot in Perform', 126, 42, slots(126, 42, True), 21)

    S = lambda foc=False, sel=False, **k: lambda x, top: (scene(c, x, top, 146, 42, 3, 'Drop', k.get('playing', False), True, k.get('waiting')), sel and c.box(x + 1, top + 1, 144, 40, None, stroke='ink', sw=2, name='Selected'), foc and focus(c, x, top, 146, 42))
    end = row('Scene', 146, 42, [('Stopped', S()), ('Waits to start', S(waiting='0.2.2')), ('Plays', S(playing=True)), ('Selected', S(sel=True)), ('Keyboard focus', S(True))], 14, down=False)

    def head(foc=False, selected=False, group=False, folded=False):
        def f(x, top):
            t = Track('Pad', 'Blue', kind='Group' if group else 'MIDI')
            track_head(c, x, top + 6, 110, 30, t, selected)
            if folded:
                c.box(x + 5, top + 14, 16, 18, 'panel', name='Fold ground')
                c.path(x + 9, top + 18, 'M0 0V12L7.5 6Z', 'ink', name='Folded')
            if foc:
                focus(c, x, top + 6, 110, 30)
        return f
    row('Track name', 110, 42, [('Track', head()), ('Selected', head(selected=True)), ('Group, open', head(group=True)), ('Group, folded', head(group=True, folded=True)), ('Keyboard focus', head(True))], 14, x=end + 26)

    def st(kind='Audio', foc=False, **k):
        k = dict(dict(playing=(0, .5)), **k)

        def f(x, top):
            strip(c, x, top, 94, 112, Track('Pad', 'Blue', -6.5, kind=kind, **k), [])
            if foc:
                focus(c, x + 6, top + 27, 28, 48)
        return f
    row('Strip', 94, 112, [('Plays', st()), ('Nothing plays', st(playing=None)), ('Muted', st(mute=True)), ('Soloed', st(solo=True)), ('Silent, another is soloed', st(hushed=True)), ('Return, solo safe', st('Return', safe=True)),
                           ('Clipped', st(clips_over=True)), ('Volume with an Offset', st(mark=('L1', 'LFO', .55, .85))), ('Focus on the volume', st(foc=True)), ('CV', st('CV', volts=(1.25, 5.0))), ('CV clips', st('CV', volts=(1.25, 5.0), clips_over=True))], 14, down=False)

    def dev(foc=False, **k):
        def f(x, top):
            devices.folded(c, x, top, 144, 'Delay', **k)
            if foc:
                focus(c, x, top, 40, 144)
        return f
    row('Device', 40, 144, [('On', dev()), ('Off', dev(on=False)), ('Selected', dev(selected=True)), ('Focus', dev(True)), ('Frozen', dev(state='Frozen')), ('Loads', dev(state='Loading')), ('Crashed', dev(state='Crashed')), ('Not installed', dev(state='Missing'))], 16, x=1220)

    P = ('Feedback', '42 %', .42)

    def par(p=P, foc=False, map=None, held=False, idle=False):
        def f(x, top):
            c.map, c.held = map, ('Feedback',) if held else ()
            if idle:
                c.text(x, top + 10, p[0], 13, fill='muted')
                c.text(x + 142, top + 10, p[1], 13, fill='muted', align='right')
                c.box(x, top + 23, 142, 4, None, stroke='edge', dash=[3, 3], name='Groove, not in use')
            else:
                param(c, x, top, 142, p)
            if foc:
                focus(c, x, top + 1, 142, 32)
            c.map, c.held = None, ()
        return f

    def two(x, top):
        param(c, x, top, 142, P[:3] + (('L1', 'LFO', 'Offset', .26, .6),))
        c.text(x + 70, top + 10, '+2', 12, 700)
    row('Control', 142, 34, [('Nothing moves it', par()), ('An Offset', par(P + (('L1', 'LFO', 'Offset', .26, .6),))), ('A Range', par(P + (('F1', 'Follower', 'Range', .2, .7),))), ('Three mappings; a click lists them', two),
                             ('Taken over by hand, the Range waits', par(P + (('F1', 'Follower', 'Range', .2, .7),), held=True)), ('A Source waits to be mapped', par(map=('L1', 'LFO'))), ('Keyboard focus', par(foc=True)), ('Not in use now', par(idle=True))], 24)

    def sw(on, foc=False, idle=False):
        def f(x, top):
            c.text(x, top + 12, 'Sync', 13, fill='muted')
            if idle:
                c.box(x + 52, top + 5, 26, 14, None, r=7, stroke='edge', dash=[3, 3], name='Switch, not in use')
            else:
                switch(c, x + 52, top + 12, on)
            if foc:
                focus(c, x, top, 82, 24)
        return f

    def bt(on=False, foc=False, idle=False):
        def f(x, top):
            if idle:
                c.box(x, top, 82, 24, None, r=3, stroke='edge', dash=[3, 3], name='Button, not in use')
                c.text(x + 41, top + 12, 'Listen', 13, fill='muted', align='centre')
            else:
                button(c, x, top, 82, 24, 'Listen', on)
            if foc:
                focus(c, x, top, 82, 24)
        return f

    def fl(foc=False, warn=False, typing=False):
        def f(x, top):
            if warn:
                c.box(x, top, 126, 24, 'well', r=3, stroke='warning', name='Output field', edge=True)
                warn_sign(c, x + 7, top + 12, 10)
                c.text(x + 22, top + 12, 'Phones (missing)', 13, width=100)
            elif typing:
                c.box(x, top, 126, 24, 'ink', r=3, name='Field, typed in', edge=True)
                c.text(x + 7, top + 12, 'Phones', 13, fill='ink on light')
                c.box(x + 50, top + 5, 1.5, 14, 'ink on light', name='Caret')
            else:
                field(c, x, top, 126, 24, 'Phones', menu=True)
            if foc:
                focus(c, x, top, 126, 24)
        return f
    e = row('Switch', 82, 24, [('Off', sw(False)), ('On', sw(True)), ('Focus', sw(True, True)), ('Not in use now', sw(False, idle=True))], 14, down=False)
    e = row('Button', 82, 24, [('Off', bt()), ('On', bt(True)), ('Focus', bt(foc=True)), ('Not in use now', bt(idle=True))], 14, x=e + 24, down=False)
    e = row('Field', 126, 24, [('Chosen', fl()), ('Typed in', fl(typing=True)), ('Focus', fl(True)), ('The output is not there', fl(warn=True))], 14, x=e + 24)

    def src(selected=False, foc=False, off=False, waits=False):
        def f(x, top):
            if off or waits:
                c.box(x, top, 220, 28, 'panel', name='Wobble')
                c.text(x + 40, top + 14, 'Wobble', 13)
                if waits:
                    chip(c, x + 2, top + 2, 30, 24, 'L1', 'LFO')
                else:
                    c.text(x + 212, top + 14, '3', 13, 600, 'muted', 'right')
            else:
                source_row(c, x, top, 220, ('L1', 'LFO', 'Wobble', '3'), selected)
            if off:
                c.box(x + 2, top + 2, 30, 24, 'panel', r=3, stroke='source LFO', name='Switched off', edge=True)
                c.text(x + 17, top + 14, 'L1', 13, 700, 'source LFO', 'centre')
                c.path(x + 5, top + 23, 'M0 0L24 -18', stroke='source LFO', sw=1.5, name='Struck out')
                c.text(x + 150, top + 14, 'Off', 13, 600, 'muted')
            if waits:
                c.box(x + 102, top + 2, 116, 24, 'source LFO', r=3, name='Waits', edge=True)
                c.text(x + 160, top + 14, 'Pick a Destination', 12, 600, 'ink on light', 'centre')
            if foc:
                focus(c, x, top, 220, 28)
        return f

    def jk(tag=None, wanted=False, foc=False):
        def f(x, top):
            from patch import Patch
            p = Patch(c, 'L1', {})
            if tag:
                p.plug(x + 14, top + 14, tag)
            else:
                p.ring(x + 14, top + 14, 'Jack', wanted)
            if foc:
                focus(c, x + 3, top + 3, 22, 22)
        return f
    e = row('Source', 220, 28, [('A click shows it', src()), ('Selected', src(True)), ('Switched off', src(off=True)), ('Waits for what it is to move', src(waits=True)), ('Keyboard focus', src(foc=True))], 16, down=False)
    row('Jack', 28, 28, [('Free', jk()), ('Plug', jk('L1')), ('Can be moved', jk(wanted=True)), ('Focus', jk(foc=True))], 40, x=e + 30)

    # ---- the transport
    def play(on, foc=False):
        def f(x, top):
            c.box(x, top, 46, 36, 'live' if on else 'field', r=3, stroke=None if on else 'edge', name='Play', edge=True)
            play_sign(c, x + 16, top + 18, 17, 'ink on light' if on else 'ink')
            if foc:
                focus(c, x, top, 46, 36)
        return f

    def tempo(kind):
        def f(x, top):
            c.text(x, top + 18, '124.00', 31, 700, 'muted' if kind == 'lost' else 'ink')
            tx = x + 100
            if kind == 'own':
                c.text(tx, top + 24, 'BPM', 13, fill='muted')
            else:
                bad = kind == 'lost'
                c.box(tx, top + 2, 66, 32, 'warning' if bad else None, r=3, stroke=None if bad else 'edge', name='Clock', edge=True)
                c.text(tx + (22 if bad else 8), top + 11, 'MIDI', 12, 600, 'ink on light' if bad else 'ink')
                c.text(tx + (22 if bad else 8), top + 25, 'lost' if bad else 'clock', 12, 600, 'ink on light' if bad else 'ink')
                if bad:
                    warn_sign(c, tx + 6, top + 18, 12, 'ink on light')
        return f

    def lock(on):
        def f(x, top):
            c.box(x, top + 2, 74, 32, 'ink' if on else 'field', r=3, stroke=None if on else 'edge', name='Lock', edge=True)
            fg = 'ink on light' if on else 'ink'
            c.path(x + 10, top + 10, 'M2 8V4A4 4 0 0 1 10 4V8' if on else 'M2 8V5A4 4 0 0 1 9.5 3.2', stroke=fg, sw=2, name='Shackle')
            c.box(x + 9, top + 17, 14, 10, fg, r=1, name='Lock body')
            c.text(x + 29, top + 18, 'Locked' if on else 'Lock', 14, 400, fg)
        return f

    def pv(on):
        def f(x, top):
            c.box(x, top + 2, 96, 32, 'ink' if on else 'field', r=3, stroke=None if on else 'edge', name='Patch view', edge=True)
            c.dot(x + 8, top + 10, 16, 'nickel dark' if on else 'nickel', name='Jack')
            c.dot(x + 12, top + 14, 8, 'well', name='Hole')
            c.text(x + 30, top + 18, 'Patch view', 14, 400, 'ink on light' if on else 'ink')
        return f

    def stop_all(foc):
        def f(x, top):
            c.box(x, top, 92, 36, 'stop all', r=18, stroke='white', sw=1.5, name='Stop all sound', edge=True)
            c.path(x + 13, top + 11, 'M0 4H4L9 0V14L4 10H0Z', 'white', name='Loudspeaker')
            c.path(x + 25, top + 14.5, 'M0 0L7 7M7 0L0 7', stroke='white', sw=2, name='Crossed out')
            c.text(x + 38, top + 11, 'Stop all', 13, 700, 'white')
            c.text(x + 38, top + 25, 'sound', 13, 700, 'white')
            if foc:
                focus(c, x, top, 92, 36)
        return f
    e = row('Play', 46, 36, [('Stopped', play(False)), ('Plays', play(True)), ('Focus', play(True, True))], 18, down=False)
    e = row('Stop all sound', 92, 36, [('Always there', stop_all(False)), ('Focus', stop_all(True))], 18, x=e + 14, down=False)
    e = row('Tempo', 168, 36, [('Its own', tempo('own')), ('Follows a MIDI clock', tempo('following')), ('The clock is lost', tempo('lost'))], 14, x=e + 14, down=False)
    e = row('Lock', 74, 36, [('Off', lock(False)), ('On', lock(True))], 14, x=e + 14, down=False)
    e = row('Patch view', 96, 36, [('Off', pv(False)), ('On', pv(True))], 14, x=e + 14, down=False)

    def prob(n):
        def f(x, top):
            if not n:
                c.text(x, top + 18, 'No problems', 13, fill='muted')
            else:
                c.box(x, top + 6, 90, 24, 'warning', r=3, name='Problems', edge=True)
                warn_sign(c, x + 7, top + 18, 11, 'ink on light')
                c.text(x + 24, top + 18, '2 problems', 13, 600, 'ink on light')
        return f
    row('Problems', 90, 36, [('None', prob(0)), ('Some', prob(2))], 14, x=e + 14)
    c.root['height'] = c.h = y[0]
    return c


def grey(png, out):
    """The same picture without colour, as bright as each colour is."""
    from PIL import Image
    im = Image.open(png).convert('RGB')
    lin = lambda v: v / 3294.6 if v <= 10 else ((v / 255 + .055) / 1.055) ** 2.4
    T = [lin(v) for v in range(256)]
    back = lambda q: round(255 * (12.92 * q if q <= .0031308 else 1.055 * q ** (1 / 2.4) - .055))
    B = [back(i / 4095) for i in range(4096)]
    g = Image.new('L', im.size)
    g.putdata([B[round(4095 * (.2126 * T[r] + .7152 * T[v] + .0722 * T[b]))] for r, v, b in im.getdata()])
    g.convert('RGB').save(out)


def told_apart(c, png, least=24):
    """For every two states of a group: how many points of the grey picture differ by 3:1 or more."""
    from PIL import Image
    im = Image.open(png).convert('L')
    T = [(v / 3294.6 if v <= 10 else ((v / 255 + .055) / 1.055) ** 2.4) + .05 for v in range(256)]
    bad = 0
    for g, cells in c.cells.items():
        if len(cells) < 2:
            continue
        pics = [(n, list(im.crop(tuple(round(v) for v in b)).getdata())) for n, b in cells]
        worst = min((sum(1 for p, q in zip(a, b) if max(T[p], T[q]) / min(T[p], T[q]) >= 3), n, m) for i, (n, a) in enumerate(pics) for m, b in pics[i + 1:])
        print(f'   {g}: {len(cells)} states; the two most alike, "{worst[1]}" and "{worst[2]}", differ in {worst[0]} points')
        if worst[0] < least:
            print('   FAIL told apart in grey', g, worst)
            bad += 1
    return bad
