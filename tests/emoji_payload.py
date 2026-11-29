"""Check the staged Emoji resource and its sequence/offset contract."""
from pathlib import Path
import json
import struct

ROOT = Path(__file__).resolve().parents[1]
REQUIRED = {'index.json','pixels.dat','NOTO-LICENSE.txt','FLAGS-LICENSE.txt','UNICODE-LICENSE.txt'}

def check_emoji(archive):
    prefix = 'assets/emoji/'
    actual = {name.removeprefix(prefix) for name in archive.namelist() if name.startswith(prefix) and not name.endswith('/')}
    assert actual == REQUIRED, actual
    for name in REQUIRED:
        assert archive.read(prefix+name) == (ROOT/prefix/name).read_bytes(), name
    pixels = archive.read(prefix+'pixels.dat')
    index = json.loads(archive.read(prefix+'index.json'))
    assert 1500 < len(index['entries']) < 4096
    end = 0
    for offset,size in sorted(index['entries']):
        assert offset == end
        assert pixels[offset:offset+8] == b'\x89PNG\r\n\x1a\n'
        w,h = struct.unpack_from('>II',pixels,offset+16)
        assert 0 < w <= 128 and 0 < h <= 128
        end += size
    assert end == len(pixels)
    aliases=index['aliases']
    assert aliases['👍']==aliases['👍🏽'] and '☀︎' not in aliases
    assert all(value in aliases for value in ('🙂','👨‍👩‍👧','❤️','🇨🇳','1️⃣'))
    for _,items in index['keyboard']:
        assert items and all(item in aliases and not any(0x1f3fb<=ord(c)<=0x1f3ff for c in item) for item in items)
