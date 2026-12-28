import io
import json
import os
import sys
import zipfile

from PIL import Image

root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
sprites = os.path.join(root, 'resources')
dll, out = sys.argv[1:3]

with open(os.path.join(root, 'mod.json'), encoding='utf-8') as f:
    mod_id = json.load(f)['id']

with zipfile.ZipFile(out + '.part', 'w', zipfile.ZIP_DEFLATED) as z:
    for name in ('mod.json', 'logo.png', 'about.md', 'changelog.md'):
        z.write(os.path.join(root, name), name)
    z.write(dll, mod_id + '.dll')
    for name in sorted(os.listdir(sprites)):
        sprite = Image.open(os.path.join(sprites, name)).convert('RGBA')
        for suffix, div in (('-uhd', 1), ('-hd', 2), ('', 4)):
            size = max(1, sprite.width // div), max(1, sprite.height // div)
            png = io.BytesIO()
            sprite.resize(size, Image.LANCZOS).save(png, 'PNG')
            z.writestr(f'resources/{mod_id}/{name[:-4]}{suffix}.png', png.getvalue())

os.replace(out + '.part', out)
print(out, os.path.getsize(out) // 1024, 'KB')
