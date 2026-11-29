#!/usr/bin/env python3
"""Stage the locked default-tone Noto Emoji collection and keyboard index."""
import hashlib
import json
import pathlib
import re
import shutil
import subprocess
import tarfile
import urllib.request

ROOT = pathlib.Path(__file__).resolve().parents[1]
CACHE = ROOT / '.deps/penchat-emoji'
STAGE = ROOT / 'assets/emoji'
VERSION = '22e564626297b4df0a40570ad81d6c05cc7c38bd'
INPUTS = {
    'noto.tar.gz': (f'https://codeload.github.com/googlefonts/noto-emoji/tar.gz/{VERSION}',
                   'd841b5761c3b633905ffead6399683971cea33735e4c05833a2d6efbb3ba1a00'),
    'emoji-test.txt': ('https://unicode.org/Public/emoji/16.0/emoji-test.txt',
                       '24f0c534e86cf142e2496953e8f0e46a3e702392911eddcd29c6cced85139697'),
    'unicode-LICENSE.txt': ('https://www.unicode.org/license.txt', 'e7a93b009565cfce55919a381437ac4db883e9da2126fa28b91d12732bc53d96'),
}

def fetch(name, url, digest):
    file = CACHE / name
    if not file.exists():
        tmp = file.with_suffix('.part')
        with urllib.request.urlopen(url, timeout=60) as response, tmp.open('wb') as target:
            shutil.copyfileobj(response, target)
        tmp.replace(file)
    if digest:
        with file.open('rb') as source:
            sha = hashlib.sha256()
            for block in iter(lambda: source.read(1024 * 1024), b''):
                sha.update(block)
        if sha.hexdigest() != digest:
            raise SystemExit(f'Emoji dependency checksum mismatch: {file}')
    return file

def default_tone(points):
    return tuple(x for x in points if not 0x1f3fb <= x <= 0x1f3ff)

def printable(points):
    return ''.join(chr(x) for x in points)

def main():
    CACHE.mkdir(parents=True, exist_ok=True)
    files = {name: fetch(name, *info) for name, info in INPUTS.items()}
    # Keyboard intentionally uses a short fixed list. Every entry is resolved
    # against the same Unicode index used by chat.
    keyboard = [
        ('笑脸', '😀😃😄😁😆😅😂🤣🙂🙃😉😊😍🥰😘😋😎🤩🤔😐😴🥺😢😭😡😱🤯🥳😇🙄😅😬'),
        ('手势', '👋🤚✋🖐️👌✌️🤞🤟🤘🤙👈👉👆👇👍👎✊👊👏🙌👐🤝🙏💪🫶✍️🫡'),
        ('自然', '🐶🐱🐭🐹🐰🦊🐻🐼🐨🐯🦁🐮🐷🐸🐵🐔🐧🐦🐤🐢🐟🦋🌸🌻🌷🌹🌲🍀🌞🌙⭐🌈'),
        ('食物', '🍎🍐🍊🍋🍌🍉🍇🍓🍒🍑🥝🍍🥑🥕🌽🍞🍔🍟🍕🍜🍚🍙🍣🍦🍰🍫🍿🍵☕🥛'),
        ('物品', '🎉🎁🎈🎂🎵🎮⚽🏀🏆🎨🎬🎧🎸🚗🚲🚀✈️📚📖✏️📝💡📌📎📷💻📱🔔⏰'),
        ('符号', '❤️🧡💛💚💙💜🤍🖤💔💕💖🔥✨💯✅❌❗❓⚠️♻️☀️☁️☔❄️🇨🇳🇺🇸🇬🇧1️⃣'),
    ]
    if STAGE.is_symlink():
        raise SystemExit('Emoji staging directory is a symlink')
    STAGE.mkdir(parents=True, exist_ok=True)
    prefix = f'noto-emoji-{VERSION}/'
    entries, aliases, canonical = [], {}, {}
    pending = []
    with tarfile.open(files['noto.tar.gz'], 'r:gz') as archive, (STAGE / 'pixels.dat').open('wb') as data:
        members = {m.name: m for m in archive if m.isfile()}
        # Read the selected members in archive order to avoid repeated decompression.
        assets = {m.name.rsplit('/', 1)[-1]: m for m in members.values()
                  if m.name.startswith(prefix + 'png/72/') and m.name.endswith('.png')}
        for line in files['emoji-test.txt'].read_text().splitlines():
            row = line.partition('#')[0].strip()
            if not row:
                continue
            code, status = row.split(';')
            points = tuple(int(x, 16) for x in code.split())
            if status.strip() == 'component':
                continue
            if status.strip() != 'fully-qualified' or points != default_tone(points):
                pending.append(points)
                continue
            basename = 'emoji_u' + '_'.join(f'{x:04x}' for x in points if x != 0xfe0f) + '.png'
            if basename not in assets and len(points)==2 and all(0x1f1e6 <= cp <= 0x1f1ff for cp in points):
                country = ''.join(chr(ord('A') + cp - 0x1f1e6) for cp in points)
                flag = members.get(prefix + 'third_party/region-flags/waved-svg/' + basename.replace('.png', '.svg'))
                if not flag:
                    flag = members.get(prefix + 'third_party/region-flags/svg/' + country + '.svg')
                if flag:
                    assets[basename] = flag
            if basename not in assets:
                continue
            if basename not in canonical:
                canonical[basename] = [len(entries), assets[basename]]
                entries.append(None)
            aliases[printable(points)] = canonical[basename][0]
        for basename, (i, member) in sorted(canonical.items(), key=lambda pair: pair[1][1].offset):
            png = archive.extractfile(member).read()
            if member.name.endswith('.svg'):
                if not shutil.which('rsvg-convert'):
                    raise SystemExit('Install librsvg2-bin to build PenChat emoji flag resources.')
                png = subprocess.run(['rsvg-convert', '--keep-aspect-ratio', '--width', '72', '--height', '72'],
                                     input=png, stdout=subprocess.PIPE, check=True).stdout
            if len(png) > 64 * 1024 or png[:8] != b'\x89PNG\r\n\x1a\n':
                raise ValueError(basename)
            entries[i] = [data.tell(), len(png)]
            data.write(png)
        stripped = {s.replace('\ufe0f', ''): i for s, i in aliases.items()}
        for points in pending:
            mapped = printable(default_tone(points)).replace('\ufe0f', '')
            if mapped in stripped:
                aliases[printable(points)] = stripped[mapped]
        for old, new in [('LICENSE', 'NOTO-LICENSE.txt'), ('third_party/region-flags/LICENSE', 'FLAGS-LICENSE.txt')]:
            (STAGE / new).write_bytes(archive.extractfile(members[prefix + old]).read())

    groups = []
    for title, contents in keyboard:
        # Longest sequence wins for flags, keycaps and presentation selectors.
        matches = re.findall('|'.join(re.escape(s) for s in sorted(aliases, key=len, reverse=True)), contents)
        unique = list(dict.fromkeys(matches))
        if not unique:
            raise ValueError(title)
        groups.append([title, unique])
    (STAGE / 'index.json').write_text(json.dumps(dict(entries=entries, aliases=aliases, keyboard=groups),
                                                ensure_ascii=False, separators=(',', ':')) + '\n')
    shutil.copyfile(files['unicode-LICENSE.txt'], STAGE / 'UNICODE-LICENSE.txt')
    print(f'Emoji: {len(entries)} images, {len(aliases)} sequences, {sum(len(g[1]) for g in groups)} keyboard entries')

if __name__ == '__main__':
    main()
