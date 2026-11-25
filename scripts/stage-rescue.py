#!/usr/bin/env python3
"""Stage only ABI-selected rescue bridges; the normal runtime is lazy-loaded."""
import argparse,hashlib,json,os,pathlib,shutil,subprocess,uuid
ROOT=pathlib.Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser(description=__doc__);p.add_argument('target',choices=['rk3562','cv1826-s']);p.add_argument('stage',type=pathlib.Path);a=p.parse_args()
stage=a.stage.resolve()
test_run=os.environ.get('PENCHAT_RESCUE_TEST_RUN')
extended=os.environ.get('PENCHAT_RESCUE_EXTENDED_DIAGNOSTICS')=='1'
if test_run and str(uuid.UUID(test_run))!=test_run:
    raise ValueError('PENCHAT_RESCUE_TEST_RUN must be a canonical UUID')
if extended and (not test_run or os.environ.get('PENCHAT_PUBLIC_DEV_BUILD')=='1'):
    raise ValueError('Extended startup diagnostics require a private, tagged test build')
def stripped(source,target):
    strip=subprocess.check_output(['bash','-c','source scripts/native-target.sh "$1"; printf "%s" "$PENCHAT_BUILD_STRIP"','stage',target],cwd=ROOT,text=True)
    shutil.copy2(source,stage/'rescue-stripping.tmp')
    subprocess.run([strip,'--strip-unneeded',str(stage/'rescue-stripping.tmp')],check=True)
    data=(stage/'rescue-stripping.tmp').read_bytes();(stage/'rescue-stripping.tmp').unlink();return data
shutil.rmtree(stage/'libs',ignore_errors=True)
for target,abi in [('rk3562','arm64'),('cv1826-s','arm')]:
    subprocess.run(['bash',str(ROOT/'scripts/build-rescue.sh'),target],check=True)
    data=stripped(ROOT/'build'/target/'rescue/libjsapi_penchat_rescue.so',target)
    folder=stage/'libs'/abi;folder.mkdir(parents=True,exist_ok=True)
    name='libjsapi_penchat_rescue_'+hashlib.sha256(data).hexdigest()[:16]+'.so';(folder/name).write_bytes(data)
subprocess.run(['cmake','--build',str(ROOT/'build'/a.target),'--target','jsapi_penchat_launcher','-j4'],check=True)
runtime=stripped(ROOT/'build'/a.target/'libjsapi_penchat_launcher.so',a.target)
digest=hashlib.sha256(runtime).hexdigest();relative='assets/runtime/libpenchat_runtime_'+digest[:16]+'.so'
shutil.rmtree(stage/'assets/runtime',ignore_errors=True);(stage/'assets/runtime').mkdir(parents=True)
(stage/relative).write_bytes(runtime)
(stage/'assets/rescue').mkdir(parents=True,exist_ok=True)
payload={'format':1,'platform':a.target,'abi_bits':64 if a.target=='rk3562' else 32,'runtime':relative,'runtime_sha256':digest}
if os.environ.get('PENCHAT_VOICE_TRIAL') == '1':
    if not test_run or os.environ.get('PENCHAT_PUBLIC_DEV_BUILD') == '1':
        raise ValueError('Voice trials require a private, tagged package')
    payload['voice_trial'] = True
shutil.copy2(ROOT/'native/rescue/voice-profiles.json',stage/'assets/rescue/voice-profiles.json')
if test_run:
    payload['test_run']=test_run
if extended and a.target=='cv1826-s':
    subprocess.run(['cmake','--build',str(ROOT/'build'/a.target),'--target','penchat-field-upload','-j4'],check=True)
    helper=stripped(ROOT/'build'/a.target/'rescue/penchat-field-upload',a.target)
    (stage/'assets/rescue/penchat-field-upload').write_bytes(helper)
    payload.update(independent_reporter=True,reporter_sha256=hashlib.sha256(helper).hexdigest())
if extended:
    payload['extended_startup_diagnostics']=True
(stage/'assets/rescue/payload.json').write_text(json.dumps(payload,indent=2)+'\n')
print('Rescue ABI pair and lazy runtime staged:',a.target)
