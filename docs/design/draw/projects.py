# SPDX-License-Identifier: AGPL-3.0-or-later
"""The invented Projects that the drawings show."""


class Track:
    def __init__(self, name, colour, gain=0., out='Main', kind='Audio', clips=(), playing=None, waiting=None, inactive=(), mark=None,
                 group=None, depth=0, mute=False, solo=False, clips_over=False, volts=None, inp=None, pan=.5, sends=(), pre=(), tap='Post fx', delay='0', macros=(), nexts=(), modes=None, missing=(), hushed=False, safe=False, stops=None):
        self.__dict__.update(locals())
        del self.__dict__['self']
        self.members = []


class Project:
    def __init__(self, tracks, returns, scenes, playing_scene, sources, cv, **k):
        self.tracks, self.returns, self.scenes, self.playing_scene, self.sources, self.cv = tracks, returns, scenes, playing_scene, sources, cv
        self.selected = k.get('selected')           # a track's name
        self.selected_slot = k.get('selected_slot')  # (track's name, Scene)
        self.next = k.get('next')                   # time left, track, clip now, clip then, bar
        self.empty = k.get('empty', False)
        self.position = k.get('position', '33.2.3')
        self.tempo = k.get('tempo', '124.00')
        self.problems = k.get('problems', [])
        self.saved = k.get('saved', '2 min ago')
        self.launch = k.get('launch')
        by = {t.name: t for t in tracks}
        for t in tracks:
            if t.group:
                by[t.group].members.append(t)


SCENES = ['Intro', 'Verse', 'Lift', 'Drop', 'Drop wide', 'Bridge', 'Build', 'Last', 'Out', 'Encore', 'Spare', '', '', '', '', '', '', '', '', '', '', '', '', '', '', '', '', '', '', '']
CV = [('Bass pitch', 1.25, None), ('Bass gate', 5.0, None), ('Acid pitch', .58, ('Q1', 'Sequencer')), ('Acid gate', 5.0, None), ('Rack filter', -1.9, ('L1', 'LFO')), ('Clock', 5.0, None), ('Free', 0., None), ('Free', 0., None)]
SOURCES = [
    ('This track', 'Pad', [('L1', 'LFO', 'LFO 1', '3'), ('E1', 'Envelope', 'Envelope 1', '1'), ('M1', 'Macro', 'Macro 1: Tone', '2')]),
    ('Notes and voices', 'Pad', [('N1', 'Note', 'Velocity', '1'), ('N2', 'Note', 'Pitch', ''), ('N3', 'Note', 'Random', '')]),
    ('Project', '', [('Q1', 'Sequencer', 'Steps 1', '2'), ('F1', 'Follower', 'Follower 1', '2'), ('R1', 'Random', 'Random 1', '')]),
]
LAUNCH = [('Launch', 'Trigger'), ('At', '1 bar'), ('Next Action', 'After 8 bars'), ('A, 75 %', 'Next'), ('B, 25 %', 'Other')]


def small():
    A, C, B, V, G = 'Amber', 'Clay', 'Blue', 'Violet', 'Green'
    S = lambda s: (s.split('|') + [''] * 30)[:30]
    t = [
        Track('Drums', A, -2, kind='Group', sends=(.2, 0)),
        Track('Kick', A, -3, 'Drums', clips=S('|Kick 4|Kick 4|Kick hard|Kick hard||Kick roll|Kick hard'), playing=(3, .55), group='Drums', depth=1, sends=(0, 0)),
        Track('Hats', A, -9.5, 'Drums', clips=S('||Hats 16|Hats open|Hats open||Hats 16|Hats open'), playing=(3, .55), group='Drums', depth=1, pan=.6, sends=(.3, .1)),
        Track('Breaks', A, -7, 'Drums', clips=S('|||Amen cut|Amen full|||Amen full'), playing=(3, .27), nexts=(3,), inactive=(7,), group='Drums', depth=1, sends=(.1, .2)),
        Track('Bass', C, 0, 'CV 1 2', kind='CV', clips=S('|Root|Root|Walk|Walk|Root||Walk'), playing=(3, .55), volts=(1.25, 5.0)),
        Track('Acid', C, 0, 'CV 3 4', kind='CV', clips=S('||Line A|Line B|Line B||Line A|Line C'), playing=(3, .27), volts=(.58, 5.0), clips_over=True),
        Track('Pad', B, -6.5, kind='MIDI', clips=S('Wash|Wash|Rise|Wide|Wide|Wash|Rise|Wide|Wash'), playing=(3, .82), nexts=(3,), mark=('L1', 'LFO', .55, .85), sends=(.6, .3), pre=(1,), macros=(('M1', .62, None), ('M2', .35, None))),
        Track('Keys', B, -10, kind='MIDI', clips=S('|Stabs||Stabs|Chords|Chords||Chords'), playing=(3, .55), mark=('F1', 'Follower', .4, .68), sends=(.4, .2)),
        Track('Vox', V, -4, clips=S('|Verse 1||Hook|Hook|Verse 2||Hook'), playing=(1, .27), waiting=(3, '0.2.2'), inp='In 1', sends=(.35, .5), delay='-12'),
        Track('Field', G, -14, clips=S('Rain|Rain||||Rain|Rain||Rain'), inp='In 3 4', sends=(.5, .1), mute=True),
    ]
    r = [Track('A Hall', 'Neutral', -8, kind='Return', sends=(0, .1)), Track('B Echo', 'Neutral', -11, kind='Return', sends=(.3, 0))]
    return Project(t, r, SCENES, 3, SOURCES, CV, selected='Pad', selected_slot=('Pad', 3), next=('0.2.2', 'Vox', 'Verse 1', 'Hook', '34'), launch=('Wide', 'Blue', LAUNCH),
                   problems=[('CV 4 is clipping', 'Acid asks for 5.4 V, the output reaches 5.0 V')])


def forty():
    cols = {'Drums': 'Amber', 'Perc': 'Amber', 'Bass': 'Clay', 'Modular': 'Clay', 'Pads': 'Blue', 'Keys': 'Blue', 'Leads': 'Green', 'Vox': 'Violet'}
    plan = [('Drums', None, ['Kick', 'Snare', 'Clap', 'Hats', 'Ride', '>Perc', 'Breaks']), ('Bass', None, ['Sub', 'Acid', 'Reese']), ('Modular', None, ['Voice 1', 'Voice 2', 'Drone', 'Noise']),
            ('Pads', None, ['Wash', 'Choir', 'Strings', 'Glass']), ('Keys', None, ['Rhodes', 'Organ', 'Stabs', 'Bells']), ('Leads', None, ['Lead A', 'Lead B', 'Arp', 'Pluck']), ('Vox', None, ['Lead vox', 'Double', 'Harmony', 'Chops'])]
    sub = {'Perc': ['Conga', 'Shaker', 'Rim']}
    words = ['Main', 'Alt', 'Fill', 'Wide', 'Thin', 'Low', 'High', 'Break']
    out, n = [], [0]

    def track(name, colour, group, depth):
        i = n[0]
        n[0] += 1
        clips = [(f'{name.split()[0]} {words[(i * 3 + s) % 8].lower()}' if (i * 7 + s * 5) % 9 < 5 else '') for s in range(12)] + [''] * 18
        cv = name in ('Voice 1', 'Voice 2', 'Acid')
        if name == 'Hats':
            clips[4] = 'Hats break'
        if name in ('Ride', 'Voice 2'):
            clips[3] = clips[3] or name.split()[0] + ' long'
        play = 3 if clips[3] and i % 5 != 4 else 1 if clips[1] and i % 3 == 0 else None
        play = 3 if name in ('Ride', 'Voice 2') else play
        wait = (4, '0.2.2') if name == 'Hats' else None
        out.append(Track(name, colour, -3 - (i * 5 % 12), 'CV ' + {'Voice 1': '1 2', 'Voice 2': '3 4', 'Acid': '5 6'}[name] if cv else group, kind='CV' if cv else 'Audio', clips=clips,
                         playing=(play, (.3 + i * .13) % 1) if play is not None else None, waiting=wait, volts=(1.25, 5.0) if cv else None, group=group, depth=depth, pre=(3,) if i % 4 == 1 else (), macros=(('M1', .62, None), ('M2', .35, None)) if name == 'Sub' else (), mute=i in (2, 17), solo=False,
                         clips_over=name in ('Ride', 'Voice 2'), pan=.5 + ((i % 5) - 2) * .1, sends=[((i * 3 + k * 4) % 9) / 14 for k in range(6)], inp='In 1' if i in (31, 32) else {'Rim': 'Shaker', 'Breaks': 'In 3 4'}.get(name)))
    for g, _, names in plan:
        out.append(Track(g, cols[g], -2, kind='Group', sends=[.1, 0, .2, 0, 0, 0]))
        for m in names:
            if m[0] == '>':
                out.append(Track(m[1:], cols[m[1:]], -4, g, kind='Group', group=g, depth=1, sends=[0] * 6))
                for q in sub[m[1:]]:
                    track(q, cols[g], m[1:], 2)
            else:
                track(m, cols[g], g, 1)
    r = [Track(f'{c} {nm}', 'Neutral', -8 - i, kind='Return', sends=[0] * 6) for i, (c, nm) in enumerate(zip('ABCDEF', ['Hall', 'Echo', 'Plate', 'Tape', 'Room', 'Shimmer']))]
    src = [('This track', 'Snare', [('L4', 'LFO', 'Snare drift', '2'), ('E7', 'Envelope', 'Envelope 7', '1')]),
           ('Notes and voices', 'Snare', [('N1', 'Note', 'Velocity', '1'), ('N2', 'Note', 'Pitch', ''), ('N3', 'Note', 'Random', '')]),
           ('Project', '', [('L1', 'LFO', 'Slow LFO', '14'), ('L2', 'LFO', 'Wobble', '3'), ('Q1', 'Sequencer', 'Steps 1', '5'), ('F1', 'Follower', 'Kick follower', '9'), ('R1', 'Random', 'Random 1', '4')])]
    cv = [('Voice 1 pitch', 1.25, None), ('Voice 1 gate', 5.0, None), ('Voice 2 pitch', .58, ('Q1', 'Sequencer')), ('Voice 2 gate', 5.0, None), ('Acid pitch', 1.25, None), ('Acid gate', 0., None), ('Clock', 5.0, None), ('Free', 0., None)]
    s = next(t for t in out if t.name == 'Snare')
    slot = next(i for i, c in enumerate(s.clips) if c)
    w = next((t for t in out if t.waiting), None)
    nx = ('0.2.2', w.name, w.clips[w.playing[0]], w.clips[4], '34') if w else None
    return Project(out, r, SCENES, 3, src, cv, selected='Snare', selected_slot=('Snare', slot), next=nx, launch=(s.clips[slot], 'Amber', LAUNCH),
                   problems=[('CV 4 is clipping', 'Voice 2 asks for 5.4 V, the output reaches 5.0 V'), ('Ride is clipping', 'It reached +2.1 dB')])


def empty():
    t = [Track('Audio 1', 'Neutral', 0, clips=[''] * 30)]
    src = [('This track', 'Audio 1', []), ('Notes and voices', '', []), ('Project', '', [])]
    return Project(t, [], [''] * 30, None, src, [], selected='Audio 1', empty=True, position='1.1.1', tempo='120.00', saved='never')
