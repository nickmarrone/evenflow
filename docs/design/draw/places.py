# SPDX-License-Identifier: AGPL-3.0-or-later
"""Checks that every control the window's tests list has a place in the drawings.

  python3 places.py [controls.md]    by default tests/ui/controls.md
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
PLACES = os.path.join(HERE, '..', 'places-of-the-controls.md')
CONTROLS = os.path.join(HERE, '..', '..', '..', 'tests', 'ui', 'controls.md')


def rows(path):
    """(section, control) -> the second column."""
    out, section = {}, None
    for line in open(path, encoding='utf-8'):
        if line.startswith('## '):
            section = re.search('`(.*)`', line)[1]
        elif section and line.startswith('| ') and not line.startswith(('| Control |', '| --- |')):
            cells = [q.strip() for q in re.split(r'(?<!\\)\|', line)]
            out[section, cells[1]] = cells[2]
    return out


def main():
    controls, places = rows(sys.argv[1] if len(sys.argv) > 1 else CONTROLS), rows(PLACES)
    text = open(PLACES, encoding='utf-8').read()
    wrong = [f'no place: {s}: {c}' for s, c in controls if not places.get((s, c))]
    wrong += [f'not in the list of controls: {s}: {c}' for s, c in places if (s, c) not in controls]
    pictures = dict(re.findall(r'^\[(.+?)\]: (\S+)$', text, re.M))
    wrong += [f'no picture: {n}' for n in sorted(set(re.findall(r'\[((?:frame|lower|perform|states) \d+)\]', text))) if not os.path.exists(os.path.join(HERE, '..', pictures.get(n, '?')))]
    print('\n'.join(wrong + [f'{len(controls)} rows, {len(wrong)} problems']))
    return bool(wrong)


if __name__ == '__main__':
    sys.exit(main())
