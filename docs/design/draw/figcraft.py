# SPDX-License-Identifier: AGPL-3.0-or-later
"""Talks to FigCraft's command line without a window, never to a running app."""
import base64
import itertools
import json
import subprocess


class FigCraft:
    def __init__(self, folder):
        conf = f'{folder}/fonts.conf'
        self.p = subprocess.Popen(
            ['flatpak', 'run', f'--filesystem={folder}', f'--env=FONTCONFIG_FILE={conf}', '--command=figcraft-cli', 'ai.storyteller.figcraft',
             'mcp', '--headless', '--automation-read-root', folder, '--automation-write-root', folder],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
        self.n = itertools.count(1)
        self.rpc('initialize', {'protocolVersion': '2025-03-26', 'capabilities': {}, 'clientInfo': {'name': 'script', 'version': '1'}})
        self.send({'jsonrpc': '2.0', 'method': 'notifications/initialized'})

    def send(self, message):
        self.p.stdin.write(json.dumps(message) + '\n')
        self.p.stdin.flush()

    def rpc(self, method, params):
        i = next(self.n)
        self.send({'jsonrpc': '2.0', 'id': i, 'method': method, 'params': params})
        while True:
            line = self.p.stdout.readline()
            if not line:
                raise SystemExit('FigCraft closed')
            d = json.loads(line)
            if d.get('id') == i:
                if 'error' in d:
                    raise RuntimeError(d['error'])
                return d['result']

    def tool(self, name, args):
        r = self.rpc('tools/call', {'name': name, 'arguments': args})
        if r.get('isError'):
            raise RuntimeError(r['content'][0]['text'][:600])
        return r['content']

    def command(self, command, **params):
        t = self.tool('run_command', {'command': command, 'params': params})[0]['text']
        try:
            return json.loads(t)
        except json.JSONDecodeError:
            return t

    def picture(self, node, path, scale=1):
        for c in self.tool('export', {'ids': [node], 'format': 'png', 'scale': scale}):
            if c['type'] == 'image':
                with open(path, 'wb') as f:
                    f.write(base64.b64decode(c['data']))
                return
        raise RuntimeError('no picture')
