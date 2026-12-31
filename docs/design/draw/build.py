# SPDX-License-Identifier: AGPL-3.0-or-later
"""Draws every picture of the design, and measures them.

  python3 build.py --check          only measures, without FigCraft
  python3 build.py <work folder>    also draws main-window.figcraft and the PNGs there

It works FigCraft's command line without a window, never a running app. Give it
a work folder outside the repository, and copy the result to docs/design/.
Needs Python 3 with Pillow, and FigCraft as a Flatpak.
"""
import os
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import clips  # noqa: E402
import cv  # noqa: E402
import devices  # noqa: E402
import kit  # noqa: E402
import patch  # noqa: E402
import perform  # noqa: E402
import playing  # noqa: E402
import projects  # noqa: E402
import recording  # noqa: E402
import sheets  # noqa: E402
import sources  # noqa: E402
import states  # noqa: E402
import timeline  # noqa: E402
from frame import draw  # noqa: E402


def pictures():
    small, forty, empty = projects.small(), projects.forty(), projects.empty()
    out = []

    def add(name, *a, **k):
        c, p = draw(name, *a, **k)
        c.plan = p
        out.append(c)
    add('frame-1-build-1440x800', 1440, 800, small)
    add('frame-2-perform-1440x800', 1440, 800, small, perform=True)
    add('frame-3-forty-tracks-1440x800', 1440, 800, forty, first=0)
    add('frame-4-empty-project-1440x800', 1440, 800, empty, left=True)
    add('frame-5-large-screen-2560x1440', 2560, 1440, forty)
    add('frame-6-perform-large-screen-1920x1080', 1920, 1080, small, perform=True)
    add('frame-7-smallest-1280x720', 1280, 720, small)
    add('frame-8-room-for-later-1920x1080', 1920, 1080, small, later=True)
    if sheets.can_compare():
        out.append(sheets.typefaces())
    out.append(sheets.giving_way())
    add('lower-1-chain-of-eight-1440x800', 1440, 800, small, content=devices.eight, more=(('Stack these', 88),))
    add('lower-2-every-effect-1920x1080', 1920, 1080, small, lower_h='all', left=False, content=devices.all_open)
    add('lower-3-plugins-1440x800', 1440, 800, small, content=devices.with_plugins)
    add('lower-4-cv-devices-1440x800', 1440, 800, small, tab='Chain', content=devices.cv_devices, select='Bass')
    add('lower-5-instrument-stack-1440x800', 1440, 800, small, lower_h=398, content=devices.stack)
    add('lower-6-audio-clip-1440x800', 1440, 800, small, tab='Clip', content=clips.audio, select='Breaks', title=('Amen cut', 'Audio clip', 'Amber'), add=None)
    add('lower-7-notes-1440x800', 1440, 800, small, lower_h=398, tab='Clip', content=clips.notes, select='Keys', title=('Stabs', 'MIDI clip', 'Blue'), add=None)
    add('lower-8-scene-1440x800', 1440, 800, small, tab='Scene', content=clips.scene, title=('Drop wide', 'Scene 5', 'Neutral'), add=None)
    add('lower-9-source-1440x800', 1440, 800, small, tab='Source', content=sources.lfo, title=('LFO 1', 'Pad', 'source LFO'), add='+ Source')
    out.append(sources.others())
    add('lower-11-while-mapping-1440x800', 1440, 800, small, content=devices.eight, mapping=('L1', 'LFO'), more=(('Cancel mapping L1', 126),))
    to = {'Pad volume': 'L1', 'Keys volume': 'F1', 'Frequency': 'L1', 'Cutoff': 'L1', 'Feedback': 'F1', 'Spread': 'E1'}
    away = (('L1', 'Bass: CV level'), ('Q1', 'Pad: Layer Selector'), ('Q1', 'Acid: pitch'))
    add('perform-1-controls-1440x800', 1440, 800, small, perform=True, lower_h=134, held=('Feedback',), more=(('Release all', 92),))
    add('perform-2-devices-1440x800', 1440, 800, small, perform=True, lower_h=134, tab='Devices', content=perform.device_tiles, more=(('Clear sound of Pad', 134),))
    add('perform-3-still-sounding-1440x800', 1440, 800, small, perform=True, still=perform.STILL)
    add('perform-4-patch-view-1440x800', 1440, 800, small, perform=True, lower_h=134, view=lambda c: patch.Patch(c, 'L1', to, away, stub_at=(520, 641)))
    add('states-1-patch-view-1440x800', 1440, 800, small, left=True, view=lambda c: patch.Patch(c, 'L1', to, away, all=True, opacity=.45, stub_at=(780, 524)))
    add('states-2-dragging-a-cable-1440x800', 1440, 800, small, view=lambda c: patch.Patch(c, 'L1', to, away, opacity=.3, drag='Resonance', stub_at=(560, 524)))
    add('states-3-problems-1440x800', 1440, 800, small, problems=[q[:2] for q in perform.PROBLEMS], after=perform.problem_list)
    add('states-4-keyboard-focus-1440x800', 1440, 800, small, after=perform.focus_on('Resonance'))
    out.append(states.sheet())
    song = timeline.song
    add('timeline-1-build-1440x800', 1440, 800, small, song=song(selected=('Breaks', 2)))
    add('timeline-2-perform-1440x800', 1440, 800, small, perform=True, lower_h=92, song=song(with_grid={'Hats': ('Hats open', '0.2.2'), 'Breaks': ('Amen full', None)}))
    add('timeline-3-smallest-1280x720', 1280, 720, small, song=song(bars=24, first=25))
    add('timeline-4-lanes-1440x800', 1440, 800, small, held=('Level',), more=(('Release all', 92),), song=song(**timeline.lanes()))
    big = timeline.lanes()
    big.update(top=0, tempo=timeline.TEMPO, signature=timeline.SIGNATURE, loops=True, selection=('Keys', 41, 45), below=[('Main', timeline.Lane('Volume', 'Main', '-1.0', [(21, .8, 0), (45, .8, 0), (52, .1, 0)]))])
    add('timeline-5-tempo-and-lanes-1920x1080', 1920, 1080, small, held=('Level',), more=(('Release all', 92),), song=song(**big))
    in_grid = {'Vox': ('Verse 1', '0.2.2'), 'Pad': ('Wide', None), 'Breaks': ('Amen cut', None)}
    add('timeline-6-clip-of-the-timeline-1440x800', 1440, 800, small, lower_h=344, tab='Clip', select='Breaks', content=clips.with_curve(clips.audio, clips.MODULATION, True), title=('Amen cut', 'on the Timeline', 'Amber'), add=None, song=song(selected=('Breaks', 1), top=1))
    add('timeline-7-grid-1440x800', 1440, 800, small, song=song(show='Grid', with_grid=in_grid))
    add('timeline-8-clip-automation-1440x800', 1440, 800, small, lower_h=344, tab='Clip', select='Breaks', content=clips.with_curve(clips.audio, clips.AUTOMATION, False), title=('Amen cut', 'Audio clip', 'Amber'), add=None, song=song(show='Grid', with_grid=in_grid))
    out.append(timeline.export())
    out.append(timeline.every_state())
    recording.pictures(add, small)
    out += [recording.tuner(), recording.settings(), recording.files(), recording.every_state()]
    cv.pictures(add, small)
    out += [cv.every_strip(), cv.every_state()]
    playing.pictures(add, small)
    out += [playing.settings(), playing.menus(), playing.every_state()]
    return out


def report(cs):
    bad = 0
    for c in cs:
        r = c.check()
        t, e, s = (min(r[k])[:2] if r[k] else (99, '') for k in ('text', 'edge', 'sign'))
        small = [q for q in r['target'] if q[3]]
        print(f"{c.name}: text {t[0]:.2f}, outlines {e[0]:.2f}, signs {s[0]:.2f}; {r['targets']} targets, {len(r['target'])} under 24 px, {len(small)} of them crowded;"
              f" smallest text {min((q[2] for q in r['text']), default=0)} px")
        for k, low in (('text', 4.5), ('edge', 3), ('sign', 3)):
            for q in sorted(set(q for q in r[k] if q[0] < low))[:12]:
                print('   FAIL', k, f'{q[0]:.2f}', q[1:])
                bad += 1
        for k, l in (('target', small), ('clipped', r['clipped']), ('overlap', r['overlap'])):
            for q in l[:12]:
                print('   FAIL', k, q)
                bad += 1
        if r['target']:
            print('   under 24 px:', ', '.join(sorted({f'{q[0]} {q[1]:g} x {q[2]:g}' for q in r['target']})[:8]))
        if c.cut:
            print('   shortened:', ', '.join(sorted({f'{a} > {b}' for a, b in c.cut})[:14]))
        if hasattr(c, 'plan'):
            p = c.plan
            print(f"   lower area {p.lower}, strips {'level, M, S' if p.compact else 'full'}, {p.scenes} Scenes, {p.returns_seen} Returns, right side {p.right:.0f} px = {p.right / p.w:.0%}, spare in the transport {c.spare:.0f} px")
    return bad


def fonts_conf(folder):
    fonts = os.path.join(folder, 'fonts')
    shutil.copytree(kit.FONTS, fonts, dirs_exist_ok=True)
    with open(os.path.join(folder, 'fonts.conf'), 'w') as f:
        f.write(f'<?xml version="1.0"?><!DOCTYPE fontconfig SYSTEM "fonts.dtd"><fontconfig><dir>{fonts}</dir><cachedir>{folder}/cache</cachedir>'
                '<include ignore_missing="yes">/etc/fonts/fonts.conf</include></fontconfig>')


def main():
    only = [a[7:] for a in sys.argv if a.startswith('--only=')]
    cs = [c for c in pictures() if not only or any(c.name.startswith(o) for o in only)]
    bad = report(cs)
    if '--check' in sys.argv:
        return 1 if bad else 0
    from figcraft import FigCraft
    folder = os.path.abspath(sys.argv[1])
    os.makedirs(folder, exist_ok=True)
    fonts_conf(folder)
    f = FigCraft(folder)
    f.command('variable.createCollection', name='Colours')
    for n, v in kit.COLOURS.items():
        f.command('variable.create', collection='Colours', name=n, type='color', value=v)
    page = f.command('page.list')
    page = (page.get('pages') if isinstance(page, dict) else page)[0]['id']
    f.command('page.rename', id=page, name='Main window')
    f.command('page.setBackground', color='#0b1f1a')
    x = y = row = 0
    for c in cs:
        if x and x + c.w > 5400:
            x, y, row = 0, y + row + 160, 0
        node = dict(c.root, x=x, y=y)
        i = f.command('node.create', select=False, **node)['id']
        f.picture(i, os.path.join(folder, c.name + '.png'))
        x, row = x + c.w + 120, max(row, c.h)
        print('drawn', c.name)
        if c.cells:
            shade = os.path.join(folder, getattr(c, 'grey', 'states-6-every-state-in-grey.png'))
            states.grey(os.path.join(folder, c.name + '.png'), shade)
            bad += states.told_apart(c, shade)
    path = os.path.join(folder, 'main-window.figcraft')
    if os.path.exists(path):
        os.remove(path)
    f.tool('save_file', {'path': path})
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
