#!/usr/bin/env python3
"""Check the production AMR against staged, locked native resources."""
import hashlib, json, pathlib, re, struct, zipfile, subprocess, sys, runpy, tempfile
from runtime_policy import check_native_payload
from rescue_payload import check_rescue
from emoji_payload import check_emoji
ROOT = pathlib.Path(__file__).resolve().parents[1]
def current_payload(name,build='rk3562'):
    # Compare with a freshly stripped current build, never a global stale stage.
    strip=subprocess.check_output(['bash','-c','source scripts/native-target.sh rk3562; printf "%s" "$PENCHAT_BUILD_STRIP"'],cwd=ROOT,text=True)
    with tempfile.TemporaryDirectory(prefix='penchat-package-check-') as folder:
        file=pathlib.Path(folder)/name;file.write_bytes((ROOT/'build'/build/name).read_bytes())
        subprocess.run([strip,'--strip-unneeded',str(file)],check=True)
        return file.read_bytes()
APP=json.loads((ROOT/'package.json').read_text())
path = pathlib.Path(sys.argv[1]) if len(sys.argv)>1 else ROOT / ('dist/'+APP['appid']+'.'+APP['version'].replace('.', '_')+'-rk3562.amr')
subprocess.run([sys.executable,str(ROOT/'tests/check_licenses.py'),'--amr',str(path)],check=True)
with zipfile.ZipFile(path) as archive:
    check_emoji(archive)
    names = archive.namelist()
    assert len(names) == len(set(names)), 'Duplicate package entries'
    manifest = json.loads(archive.read('manifest.json'))
    assert manifest['appName'] == APP['name']
    assert (manifest['appid'], manifest['version']) == (APP['appid'], APP['version'])
    icon = (ROOT / APP['icon']).read_bytes()
    assert APP['icon'] == 'icon-' + hashlib.sha256(icon).hexdigest()[:8] + '.png', 'Changed icon requires a new content-addressed filename'
    assert manifest['icon'] == APP['icon'] and archive.read(APP['icon']) == icon
    assert [n for n in names if n.endswith('.bin')] == ['app.js.bin']
    assert not any(re.search(r'(?i)(jsapi_(camera|openai)|openh264|features/|scanning/)', n) for n in names)
    assert [n for n in names if n.endswith('.rknn')] == ['assets/scanner/pintu_32.rknn']
    pinyin_lock=json.loads((ROOT/'native/pinyin/source-lock.json').read_text())
    dictionary_lock=json.loads((ROOT/'native/pinyin/dictionary-lock.json').read_text())
    assert sorted(n for n in names if n.startswith('assets/pinyin/') and not n.endswith('/'))==['assets/pinyin/dictionary.data','assets/pinyin/pinyin.txt']
    for name in ['dictionary.data','pinyin.txt']:
        assert hashlib.sha256(archive.read('assets/pinyin/'+name)).hexdigest()==dictionary_lock['resources'][name]['sha256']
    binary = archive.read('assets/bin/penchat-lvgl')
    format_resources=runpy.run_path(str(ROOT/'scripts/compile-transfer-format.py'))['resources']()
    for name, content in format_resources.items():
        assert content in binary, 'Stale/missing format spec resource: '+name
    assert b'https://cdn.ls-jl.cn/penchat-rk/' in binary, 'Update source missing from native package'
    assert b'https://cdn.ls-jl.cn/penchat/' not in binary, 'Obsolete update source in native package'
    assert b'PENCHAT_TEST_FEEDBACK_KEYS' not in binary
    assert b'PENCHAT_TEST_UPDATE_CONFIG' not in binary and b'update.test' not in binary
    assert b'PENCHAT_TEST_CA' not in binary, 'Test-only CA override leaked into production'
    assert b'8.17.0' in binary, 'Source-built libcurl version missing'
    assert binary[:5] == b'\x7fELF\x02' and struct.unpack_from('<H', binary, 18)[0] == 183
    assert binary == current_payload('penchat-lvgl')
    catalog = (ROOT/'build/rk3562/generated/model_catalog_data.bin').read_bytes()
    assert catalog[:4] == b'PCMC' and len(catalog) < 128*1024
    assert binary.count(catalog) == 1, 'Production executable must embed the freshly built capability catalog'
    assert not any(n.endswith(('.xlsx','.xls')) or 'model-catalog/source' in n for n in names)

    for field in ['author', 'aiContributor', 'homepage']:
        assert APP[field].encode('utf-8') in binary, 'Missing About metadata: ' + field
    assert sorted(n for n in names if n.startswith('assets/bin/') and not n.endswith('/')) == ['assets/bin/penchat-lvgl','assets/bin/penchat-scanner','assets/bin/penchat-sensor-guard','assets/bin/penchat-web-search']
    web = archive.read('assets/bin/penchat-web-search')
    check_native_payload(web,'penchat-web-search')
    assert web == (ROOT/'assets/bin/penchat-web-search').read_bytes()
    assert archive.read('assets/web-search/source-lock.json') == (ROOT/'native/web-search/source-lock.json').read_bytes()
    assert sorted(n for n in names if n.startswith('assets/web-search/lib/') and not n.endswith('/')) == ['assets/web-search/lib/libedge-curl-impersonate.so.4']
    scanner = archive.read('assets/bin/penchat-scanner')
    assert scanner[:5] == b'\x7fELF\x02' and struct.unpack_from('<H',scanner,18)[0] == 183
    assert scanner == current_payload('penchat-scanner','scanner-rk3562')
    assert b'test.press' not in scanner and b'scanner.test' not in binary
    assert b'PENCHAT_TEST_SCAN_FAIL_PREPARE' not in scanner
    assert b'PENCHAT_TEST_SCAN_BAD_TAIL' not in scanner
    scanlock=json.loads((ROOT/'native/scanner/dependencies.lock.json').read_text())
    assert archive.read('assets/scanner/dependencies.lock.json') == (ROOT/'native/scanner/dependencies.lock.json').read_bytes()
    expected_scan_files=set(scanlock['resources']) | {'NOTICE','dependencies.lock.json',
        'libpng-LICENSE','OpenCV-NOTICE','zlib-NOTICE','libstdc++-NOTICE'} | {'lib/'+name for name in scanlock['runtime']}
    assert {n[len('assets/scanner/'):] for n in names if n.startswith('assets/scanner/') and not n.endswith('/')}==expected_scan_files
    for name,entry in scanlock['resources'].items():
        assert hashlib.sha256(archive.read('assets/scanner/'+name)).hexdigest()==entry['sha256'],name
    for name,entry in scanlock['runtime'].items():
        assert hashlib.sha256(archive.read('assets/scanner/lib/'+name)).hexdigest()==entry['sha256'],name
    assert sorted(n.split('/')[-1] for n in names if n.startswith('assets/scanner/lib/') and not n.endswith('/'))==sorted(scanlock['runtime'])
    guard = archive.read('assets/bin/penchat-sensor-guard')
    assert guard[:5] == b'\x7fELF\x02' and struct.unpack_from('<H',guard,18)[0] == 183
    assert b'--test-report' not in guard
    bridge = check_rescue(archive,'rk3562')
    for name, payload in [('penchat-lvgl', binary), ('penchat-scanner', scanner),
                          ('penchat-sensor-guard', guard), ('launcher', bridge)]:
        check_native_payload(payload, name)
    assert not any(n.endswith(('.sh', '.bash')) for n in names), 'Shell script in production package'
    obsolete = [b'im_search', b'im_get_candidate', b'im_reset_search', b'ime.request', b'ime.result', b'imeReset']
    assert not any(symbol in bridge or symbol in binary for symbol in obsolete), 'Obsolete shared pinyin adapter in production binary'
    assert b'libpinyinime.so' not in binary, 'Pinyin must be built statically from locked sources'
    for name, digest in json.loads((ROOT / 'native/lvgl-app/math-resources.sha256.json').read_text()).items():
        assert hashlib.sha256(archive.read('assets/' + name)).hexdigest() == digest, name
    assert archive.read('assets/licenses/miniz.txt') == (ROOT/'.deps/miniz/LICENSE').read_bytes()
    assert archive.read('assets/licenses/dependencies.lock.json') == (ROOT / 'native/lvgl-app/dependencies.lock.json').read_bytes()
print(f'AMR: launcher-only JS, AArch64 native payload, bridges, dependency lock and all math resource hashes passed; {path.stat().st_size} bytes; SHA256 {hashlib.sha256(path.read_bytes()).hexdigest()}')

# Reject former application identifiers anywhere in packaged content.
forbidden=[bytes.fromhex(s) for s in ['70656e677074','6c6974746c6570','6c6974746c652d70','e5b08f502b2b','38303031373739373939333630333633']]
with zipfile.ZipFile(path) as archive:
    for member in archive.namelist():
        data=archive.read(member).lower()
        assert not any(word.lower() in data or word.lower() in member.lower().encode() for word in forbidden), member
print('PenChat identity: no former identifiers in production payload.')

fontlock=json.loads((ROOT/'native/fonts/lock.json').read_text())
with zipfile.ZipFile(path) as archive:
    assert hashlib.sha256(archive.read('assets/fonts/'+fontlock['file'])).hexdigest()==fontlock['sha256']
    assert archive.read('assets/fonts/LICENSE.txt')==(ROOT/'native/fonts/LICENSE.txt').read_bytes()
print('Fallback font and redistribution license verified.')

# Dynamic symbols remain for the loader; private/debug symbols must not ship.
with zipfile.ZipFile(path) as archive:
    elf_count=0
    for member in archive.namelist():
        data=archive.read(member)
        if not data.startswith(b'\x7fELF'):continue
        elf_count+=1
        check_native_payload(data, member)
        assert data[4:6]==(b'\x01\x01' if member.startswith('libs/arm/libjsapi_penchat_rescue_') else b'\x02\x01'),member
        is64=data[4]==2
        offset=struct.unpack_from('<Q' if is64 else '<I',data,40 if is64 else 32)[0]
        entry_size,count,names_index=struct.unpack_from('<HHH',data,58 if is64 else 46)
        assert entry_size==(64 if is64 else 40) and 0<names_index<count and offset+count*entry_size<=len(data),member
        names_header=offset+names_index*entry_size
        names_offset,names_size=struct.unpack_from('<QQ' if is64 else '<II',data,names_header+(24 if is64 else 16))
        names=data[names_offset:names_offset+names_size]
        for i in range(count):
            name_offset=struct.unpack_from('<I',data,offset+i*entry_size)[0]
            name=names[name_offset:].split(b'\0',1)[0].decode('ascii')
            assert name not in ('.symtab','.gnu_debugdata') and not name.startswith(('.debug_','.zdebug_')), (member,name)
print(f'Production ELF stripping verified: {elf_count} files, no private symbol tables or debug sections.')
