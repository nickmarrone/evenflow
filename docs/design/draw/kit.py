# SPDX-License-Identifier: AGPL-3.0-or-later
"""Draws windows as FigCraft layers, and keeps what is needed to measure them.

A Canvas takes shapes in window coordinates. It keeps the layer tree for
FigCraft, and beside it a flat list in the order of painting, from which
check() measures contrast, target sizes, clipped text and overlaps.
"""
import math
import os

from PIL import ImageFont

FONTS = os.environ.get('EVENFLOW_DESIGN_FONTS', os.path.join(os.path.dirname(__file__), '..', '..', '..', 'app', 'fonts'))
FAMILY = 'IBM Plex Sans Condensed'
FILES = {
    'IBM Plex Sans Condensed': {400: 'IBMPlexSansCondensed-Regular.ttf', 600: 'IBMPlexSansCondensed-SemiBold.ttf', 700: 'IBMPlexSansCondensed-Bold.ttf'},
    'Archivo Narrow': {k: 'ArchivoNarrow.ttf' for k in (400, 600, 700)},
    'Roboto Condensed': {k: 'RobotoCondensed.ttf' for k in (400, 600, 700)},
}

THEME = {
    'ground': '#12302a', 'bar': '#0d2620', 'panel': '#1a3d34', 'field': '#2a5245', 'well': '#0b211b',
    'line': '#3f6b5c',   # divides areas; never the only sign of a control
    'edge': '#6b9a88',   # outlines a control: 3:1 or more on ground, bar, panel and well
    'ink': '#eef4e8', 'muted': '#a9c6b8', 'ink on light': '#10231d',
    'live': '#f4e04d', 'meter': '#74c796', 'warning': '#ffb9a3',
    'stop all': '#d0392e', 'white': '#ffffff', 'nickel': '#c6d1ca', 'nickel dark': '#5d7268',
}
TRACK = {'Amber': '#e9b949', 'Clay': '#d9a587', 'Blue': '#9db8f2', 'Violet': '#d7a4e0', 'Green': '#9fd0a4', 'Neutral': '#a9c6b8'}
SOURCE = {'LFO': '#ff7a5c', 'Envelope': '#5cc8ff', 'Sequencer': '#ff8fd6', 'Follower': '#b6f06a', 'Random': '#c9a2ff', 'Macro': '#ffd27a', 'Note': '#c6d1ca', 'Shape': '#6fe0cc'}


def rgb(h):
    return [int(h[i:i + 2], 16) for i in (1, 3, 5)]


def mix(a, b, t):
    return '#' + ''.join(f'{round(p + (q - p) * t):02x}' for p, q in zip(rgb(a), rgb(b)))


COLOURS = dict(THEME)
COLOURS.update({f'track {k}': v for k, v in TRACK.items()})
COLOURS.update({f'tint {k}': mix(THEME['ground'], v, .2) for k, v in TRACK.items()})
COLOURS.update({f'source {k}': v for k, v in SOURCE.items()})


def luminance(h):
    c = [v / 255 for v in rgb(h)]
    c = [v / 12.92 if v <= .04045 else ((v + .055) / 1.055) ** 2.4 for v in c]
    return .2126 * c[0] + .7152 * c[1] + .0722 * c[2]


def contrast(a, b):
    a, b = sorted((luminance(a), luminance(b)), reverse=True)
    return (a + .05) / (b + .05)


_faces = {}


def text_width(s, size, weight=400, family=None):
    family = family or FAMILY
    key = (family, weight)
    if key not in _faces:
        f = ImageFont.truetype(os.path.join(FONTS, FILES[family][weight]), 200)
        if len(set(FILES[family].values())) == 1:
            f.set_variation_by_axes([weight])
        _faces[key] = f
    return _faces[key].getlength(s) * size / 200


def fit(s, size, weight, width, family=None):
    """The text, cut with an ellipsis where it is wider than width."""
    if text_width(s, size, weight, family) <= width:
        return s
    while s and text_width(s + '…', size, weight, family) > width:
        s = s[:-1]
    return s.rstrip() + '…'


class Canvas:
    def __init__(self, name, w, h, fill='ground'):
        self.name, self.w, self.h = name, w, h
        self.root = dict(type='frame', x=0, y=0, width=w, height=h, name=name, children=[], props={'fill': self._c(fill), 'clip': True})
        self.stack = [(self.root, 0, 0, (0, 0, w, h))]
        self.flat = [dict(kind='box', box=(0, 0, w, h), fill=fill, clip=(0, 0, w, h))]
        self.targets, self.cut = [], []
        self.map = None  # (tag, kind) of the Source that waits for a Destination
        self.patch = None  # Patch view: a patch.Patch while it is on
        self.scroll_end = None  # where a list that scrolls is cut: what is below is no fault
        self.controls = None  # while controllers are mapped: name -> what moves it
        self.held = ()  # the controls taken over by hand
        self.cells = {}  # on the sheet of states: group -> [(state, box)]

    def _c(self, name):
        return {'$var': name} if name else 'none'

    # ---- areas
    def area(self, name, x, y, w, h, fill=None, clip=False, r=0):
        return _Area(self, name, x, y, w, h, fill, clip, r)

    def _add(self, node, x, y):
        top, ox, oy, _ = self.stack[-1]
        node.update(x=round(x - ox, 2), y=round(y - oy, 2))
        top['children'].append(node)

    # ---- shapes
    def box(self, x, y, w, h, fill=None, r=0, stroke=None, sw=1, dash=None, name='Box', edge=False):
        """edge: this box is what shows where a control is, so it needs 3:1.
        A text of l, r, t and b names the sides that show it, where not all do."""
        p = dict(fill=self._c(fill), cornerRadius=r)
        if stroke:
            p.update(stroke=self._c(stroke), strokeWeight=sw, strokeAlign='inside')
        if dash:
            p['dashes'] = dash
        self._add(dict(type='rectangle', width=round(max(w, .1), 2), height=round(max(h, .1), 2), name=name, props=p), x, y)
        self.flat.append(dict(kind='box', box=(x, y, x + w, y + h), fill=fill, stroke=stroke, edge=edge, clip=self.stack[-1][3], name=name))

    def dot(self, x, y, d, fill=None, stroke=None, sw=1.5, name='Dot', edge=False):
        p = dict(fill=self._c(fill))
        if stroke:
            p.update(stroke=self._c(stroke), strokeWeight=sw, strokeAlign='inside')
        self._add(dict(type='ellipse', width=d, height=d, name=name, props=p), x, y)
        self.flat.append(dict(kind='box', box=(x, y, x + d, y + d), fill=fill, stroke=stroke, edge=edge, clip=self.stack[-1][3], name=name))

    def path(self, x, y, d, fill=None, stroke=None, sw=2, name='Shape', box=None, opacity=None, dash=None):
        """box: the size of the drawn sign, given where its contrast has to be measured."""
        p = dict(fill=self._c(fill), strokeCap='round', strokeJoin='round')
        if stroke:
            p.update(stroke=self._c(stroke), strokeWeight=sw, strokeAlign='center')
        else:
            p['stroke'] = 'none'
        if dash:
            p['dashes'] = dash
        node = dict(type='vector', path=d, name=name, props=p)
        if opacity is not None:
            node['props']['opacity'] = opacity
        self._add(node, x, y)
        if box:
            self.flat.append(dict(kind='sign', box=(x, y, x + box[0], y + box[1]), colour=fill or stroke, clip=self.stack[-1][3], name=name))

    def text(self, x, cy, s, size=13, weight=400, fill='ink', align='left', width=None, family=None, name=None, up=False):
        """Text centred on cy. align right: x is its right end; centre: x is its middle.
        width: the room it has; what does not fit is cut with an ellipsis, and noted."""
        family = family or FAMILY
        if width is not None:
            t = fit(s, size, weight, width, family)
            if t != s:
                self.cut.append((s, t))
                s = t
        tw = text_width(s, size, weight, family)
        lh = math.ceil(size * 1.25)
        p = dict(fontFamily=family, fontSize=size, fontWeight=weight, lineHeight=lh, fill=self._c(fill))
        node = dict(type='text', text=s, name=name or s, props=p)
        if up:  # reads upwards, centred on x, its start at cy
            p['rotation'] = 90
            self._add(node, x - tw / 2, cy - tw / 2 - lh / 2)  # it turns about its middle
            b = (x - size * .4, cy - tw, x + size * .4, cy)
        else:
            left = x if align == 'left' else x - tw if align == 'right' else x - tw / 2
            if align != 'left':
                p['textAlign'] = 'right' if align == 'right' else 'center'
                node['width'] = math.ceil(tw) + 2
                p['textAutoResize'] = 'none'
                node['height'] = lh
                left0 = left - (2 if align == 'right' else 1)
                self._add(node, left0, cy - lh / 2)
            else:
                self._add(node, left, cy - lh / 2)
            b = (left, cy - size * .37, left + tw, cy + size * .37)
        self.flat.append(dict(kind='text', box=b, colour=fill, size=size, weight=weight, text=s, clip=self.stack[-1][3]))
        return tw

    def target(self, x, y, w, h, name):
        """A place to click or drag."""
        c = self.stack[-1][3]
        if c[3] == self.scroll_end and y + h > c[3]:
            return
        self.targets.append((max(x, c[0]), max(y, c[1]), min(x + w, c[2]), min(y + h, c[3]), name))

    # ---- measuring
    def under(self, index, px, py):
        """The colour painted below entry index at a point."""
        for e in reversed(self.flat[:index]):
            if e['kind'] != 'box' or not e.get('fill'):
                continue
            x0, y0, x1, y1 = e['box']
            c = e['clip']
            if x0 <= px <= x1 and y0 <= py <= y1 and c[0] <= px <= c[2] and c[1] <= py <= c[3]:
                return COLOURS[e['fill']]
        return COLOURS['ground']

    def check(self):
        out = dict(text=[], edge=[], sign=[], target=[], clipped=[], overlap=[])
        texts = []
        for i, e in enumerate(self.flat):
            x0, y0, x1, y1 = e['box']
            c = e['clip']
            if c[3] == self.scroll_end and y1 > c[3]:
                continue
            if e['kind'] == 'text':
                r = min(contrast(COLOURS[e['colour']], self.under(i, x0 + (x1 - x0) * f, y0 + (y1 - y0) * g)) for f in (.02, .25, .5, .75, .98) for g in (.1, .5, .9))
                out['text'].append((r, e['text'], e['size']))
                if x0 < c[0] - .5 or x1 > c[2] + .5 or y0 < c[1] - 1 or y1 > c[3] + 1:
                    out['clipped'].append((e['text'], [round(v) for v in e['box']], [round(v) for v in c]))
                # a later filled box over the text
                for f in self.flat[i + 1:]:
                    if f['kind'] == 'box' and f.get('fill') and f['box'][0] < x1 - 1 and f['box'][2] > x0 + 1 and f['box'][1] < y1 - 1 and f['box'][3] > y0 + 1 and f['clip'][0] < x1 and f['clip'][2] > x0 and f['clip'][1] < y1 and f['clip'][3] > y0:
                        out['overlap'].append((e['text'], 'under ' + f.get('name', 'box'), [round(v) for v in e['box']]))
                        break
                for t, b in texts:
                    if b[0] < x1 - .5 and b[2] > x0 + .5 and b[1] < y1 - .5 and b[3] > y0 + .5:
                        out['overlap'].append((e['text'], t, [round(v) for v in e['box']]))
                texts.append((e['text'], e['box']))
            elif e['kind'] == 'sign':
                out['sign'].append((contrast(COLOURS[e['colour']], self.under(i, (x0 + x1) / 2, (y0 + y1) / 2)), e['name']))
            elif e.get('edge'):
                around = [self.under(i, px, py) for s, px, py in (('l', x0 - 1.5, (y0 + y1) / 2), ('r', x1 + 1.5, (y0 + y1) / 2), ('t', x0 * .55 + x1 * .45, y0 - 1.5), ('b', x0 * .55 + x1 * .45, y1 + 1.5)) if (e['edge'] is True or s in e['edge']) and 0 <= px <= self.w and 0 <= py <= self.h]
                if around:
                    r = min(max(contrast(COLOURS[k], a) for k in (e.get('stroke'), e.get('fill')) if k) for a in around)
                    out['edge'].append((r, e['name']))
        T = [t for t in self.targets if t[2] > t[0] and t[3] > t[1]]
        for i, t in enumerate(T):
            w, h = t[2] - t[0], t[3] - t[1]
            if w >= 23.99 and h >= 23.99:
                continue
            cx, cy = (t[0] + t[2]) / 2, (t[1] + t[3]) / 2
            hit = None
            for j, o in enumerate(T):
                if i == j:
                    continue
                d = math.hypot(max(o[0] - cx, 0, cx - o[2]), max(o[1] - cy, 0, cy - o[3]))
                if d < 12 - 1e-6:
                    hit = o[4]
                    break
            out['target'].append((t[4], round(w, 1), round(h, 1), hit))
        out['targets'] = len(T)
        return out


class _Area:
    def __init__(self, cv, name, x, y, w, h, fill, clip, r):
        self.cv, self.a = cv, (name, x, y, w, h, fill, clip, r)

    def __enter__(self):
        cv = self.cv
        name, x, y, w, h, fill, clip, r = self.a
        node = dict(type='frame', width=round(w, 2), height=round(h, 2), name=name, children=[], props={'fill': cv._c(fill), 'clip': clip, 'cornerRadius': r})
        cv._add(node, x, y)
        c = cv.stack[-1][3]
        if clip:
            c = (max(c[0], x), max(c[1], y), min(c[2], x + w), min(c[3], y + h))
        cv.stack.append((node, x, y, c))
        if fill:
            cv.flat.append(dict(kind='box', box=(x, y, x + w, y + h), fill=fill, clip=c, name=name))
        return cv

    def __exit__(self, *a):
        self.cv.stack.pop()
