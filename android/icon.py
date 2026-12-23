"""app/src/main/res/drawable-nodpi/ic_device.png: 기기 그림(design/assets/x1.25)에 버튼 불과 화면 색을 넣은 아이콘. 에셋을 바꿨을 때만 다시 돌린다."""
import json, os
from PIL import Image
H = os.path.dirname(os.path.abspath(__file__)); A = os.path.join(H, '..', 'design', 'assets')
s = json.load(open(os.path.join(A, 'layout.json'), encoding='utf-8'))['scales']['x1.25']; c = Image.new('RGBA', (s['canvas']['w'], s['canvas']['h']))
for n in ('body', 'switch', None, 'keys', 'glare'):
    if n: o = s['layers'][n + '.png']; c.alpha_composite(Image.open(os.path.join(A, 'x1.25', n + '.png')).convert('RGBA'), (o['x'], o['y']))
    else: o = s['screen']; c.paste((74, 144, 200, 255), (o['x'], o['y'], o['x'] + o['w'], o['y'] + o['h']))
b = s['body']; r = c.crop((b['x'], b['y'], b['x'] + b['w'], b['y'] + b['h'])); h = 268; r = r.resize((round(r.width * h / r.height), h), Image.LANCZOS)
i = Image.new('RGBA', (432, 432)); i.paste(r, ((432 - r.width) // 2, (432 - h) // 2)); i.save(os.path.join(H, 'app/src/main/res/drawable-nodpi/ic_device.png'))
