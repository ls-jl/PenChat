#!/usr/bin/env python3
"""The drawer reveals a gradual chat shade, and Settings slides over retained chat."""
import json,os,pathlib,sqlite3,tempfile,time
import test_lvgl_app as ui
from test_chat_style import seed
from image_gestures import capture
ui.port=1;out=pathlib.Path(os.environ.get('PENCHAT_TEST_ARTIFACT_DIR',ui.ROOT/'.work/resource-residency/settings-motion'));out.mkdir(parents=True,exist_ok=True)
for w,h in [(960,266),(640,260),(568,1210)]:
 for theme in ['dark','light']:
  with tempfile.TemporaryDirectory(prefix='penchat-settings-motion-') as folder:
   seed(folder,'设置动画背景文字。\n\n'*12)
   with sqlite3.connect(pathlib.Path(folder)/'penchat.db') as db:db.execute('insert into app_settings values(?,?,1)',('theme_mode',json.dumps(theme)))
   a=ui.Native(pathlib.Path(os.environ.get('PENCHAT_TEST_BINARY',ui.ROOT/'build/host/penchat-lvgl')),folder,official_adapter=False,screen={'width':w,'height':h})
   try:
    state=a.diag()
    x=state['screen_safety']['navigation_x']+24 if h>w else 40
    y=state['safe_insets'][1]+24 if h>w else 32
    a.send('touch',x=x,y=y,pressed=True);time.sleep(.03);a.send('touch',x=x,y=y,pressed=False)
    samples=[]
    target=88 if theme=='light' else 120
    started=time.monotonic()
    def drawer_at_rest():
     state=a.diag()
     if not state['navigation_open']:return False
     samples.append((state['history_slide_x'],state['history_backdrop_opacity']))
     return samples[-1]==(0,target)
    ui.wait_for(drawer_at_rest)
    elapsed=time.monotonic()-started
    width=w*2//3
    assert samples[0][1]<target//5,samples
    assert any(-width<x<0 and 0<shade<target//2 for x,shade in samples),samples
    assert any(x==0 and shade<target*4//5 for x,shade in samples),samples
    assert all(x1<=x2 and a1<=a2 for (x1,a1),(x2,a2) in zip(samples,samples[1:])),samples
    assert elapsed>=(.37 if theme=='light' else .28),(theme,elapsed,samples)
    capture(a,out/f'{w}-{theme}-history-shade.png')
    b=a.diag()['navigation_footer']['settings']['bounds'];x,y=(b[0]+b[2])//2,(b[1]+b[3])//2
    a.send('touch',x=x,y=y,pressed=True);time.sleep(.03);a.send('touch',x=x,y=y,pressed=False)
    s=ui.wait_for(lambda:(v if (v:=a.diag())['view']=='settings' else None))
    assert s['page_slide_x']>0 and s['surface_motion'],s['page_slide_x']
    capture(a,out/f'{w}-{theme}-enter.png');ui.wait_for(lambda:not a.diag()['surface_motion'])
    assert a.diag()['page_slide_x']==0
    old=a.diag()['surface_snapshot_timing']['count']
    s=a.diag()
    x=s['screen_safety']['navigation_x']+22 if h>w else 40
    y=s['safe_insets'][1]+24 if h>w else 32
    a.tap(x,y)
    assert a.diag()['surface_snapshot_timing']['count']==old+1
    capture(a,out/f'{w}-{theme}-leave.png');ui.wait_for(lambda:not a.diag()['surface_motion'])
    assert a.diag()['view']=='chat' and not a.diag()['surface_motion']
    print('History shade ramps after the slide, Settings right-side entry/exit:',w,h,theme,'passed',flush=True)
   finally:a.close()
