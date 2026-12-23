"""Make build/layout.h, build/app.rc and build/app.ico from design/assets. Called by build.bat."""
import json, os
from PIL import Image
HERE = os.path.dirname(os.path.abspath(__file__)); A = os.path.join(HERE, '..', 'design', 'assets'); B = os.path.join(HERE, 'build'); os.makedirs(B, exist_ok=True)
J = json.load(open(os.path.join(A, 'layout.json'), encoding='utf-8')); USE = ['x1', 'x1.25', 'x1.5', 'x2', 'x3', 'x4']
names = ['shadow', 'body', 'switch', 'switch_hold', 'switch_power', 'keys', 'glare', 'button_map']
V = open(os.path.join(HERE, '..', 'VERSION')).read().strip(); N = ','.join((V.split('.') + ['0'] * 4)[:4])
h = ['/* made by gen.py */', f'#define VERSION L"{V}"', 'enum { ' + ', '.join('L_' + ('MAP' if n == 'button_map' else n.upper()) for n in names) + ', NLAYER };', 'struct Layer { int x, y, w, h; };',
     'struct Scale { double dot; int res, w, h; Layer body, screen, layer[NLAYER]; };', f'static const int NSCALES = {len(USE)};', 'static const Scale SCALES[NSCALES] = {']
rc = ['#include "../resource.h"', 'IDI_APP ICON "app.ico"', '1 24 "../app.manifest"']; box = lambda o: '{ %d, %d, %d, %d }' % (o['x'], o['y'], o['w'], o['h'])
for j, k in enumerate(USE):
    s = J['scales'][k]; c = s['canvas']; res = 1000 + 100 * j; full = dict(x=0, y=0, w=c['w'], h=c['h'])
    h.append(f"    {{ {s['screen']['pixel']}, {res}, {c['w']}, {c['h']}, {box(s['body'])}, {box(s['screen'])}, {{ " + ', '.join(box(full if n == 'button_map' else s['layers'][n + '.png']) for n in names) + ' } },')
    rc += [f'{res + i} RCDATA "../../design/assets/{k}/{n}.png"' for i, n in enumerate(names)]
h += ['};']
rc += [f'1 VERSIONINFO FILEVERSION {N} PRODUCTVERSION {N}', 'BEGIN BLOCK "StringFileInfo" BEGIN BLOCK "041204b0" BEGIN', 'VALUE "FileDescription", "t10emu"',
       f'VALUE "FileVersion", "{V}"', f'VALUE "ProductVersion", "{V}"', 'VALUE "ProductName", "t10emu"', 'END END BLOCK "VarFileInfo" BEGIN VALUE "Translation", 0x412, 1200 END END']
open(os.path.join(B, 'layout.h'), 'w').write('\n'.join(h) + '\n'); open(os.path.join(B, 'app.rc'), 'w').write('\n'.join(rc) + '\n')
s = J['scales']['x2']; c = Image.new('RGBA', (s['canvas']['w'], s['canvas']['h']))                         # the player with its keys lit, screen in the menu's blue
for n in ('body', 'switch', None, 'keys', 'glare'):
    if n: o = s['layers'][n + '.png']; c.alpha_composite(Image.open(os.path.join(A, 'x2', n + '.png')).convert('RGBA'), (o['x'], o['y']))
    else: o = s['screen']; c.paste((74, 144, 200, 255), (o['x'], o['y'], o['x'] + o['w'], o['y'] + o['h']))
b = s['body']; r = c.crop((b['x'], b['y'], b['x'] + b['w'], b['y'] + b['h'])); n = max(r.size); i = Image.new('RGBA', (n, n)); i.paste(r, ((n - r.width) // 2, (n - r.height) // 2))
i.resize((256, 256), Image.LANCZOS).save(os.path.join(B, 'app.ico'), sizes=[(s, s) for s in (16, 20, 24, 32, 48, 64, 256)])
