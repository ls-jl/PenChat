#!/usr/bin/env python3
"""Drive the native globe menu, emoji picker and draft through real LVGL."""
import os
from pathlib import Path
import tempfile

from image_gestures import capture
from test_lvgl_app import Native, ROOT, wait_for

OUT = ROOT/'.work/emoji-voice/ui'
OUT.mkdir(parents=True, exist_ok=True)
os.environ.setdefault('PENCHAT_TEST_TIMEOUT','20')


def editor(app):
    return app.diag()['editor']


def middle(bounds):
    x1,y1,x2,y2=bounds
    return (x1+x2)//2,(y1+y2)//2


for width,height,scale in [(960,266,100),(640,260,150),(568,1210,150)]:
    with tempfile.TemporaryDirectory(dir=OUT) as directory:
        app=Native(ROOT/'build/host/penchat-lvgl',Path(directory),seed_model=False,official_adapter=False,
                   screen={'width':width,'height':height},ui_scale_percent=scale)
        try:
            app.tap(*middle(app.diag()['composer_text_bounds']))
            wait_for(lambda:editor(app)['active'])
            initial=editor(app)['layout']
            globe=next(k for k in editor(app)['keys'] if k['key']=='language')
            space=editor(app)['coordinate_space']
            x,y=globe['x'],globe['y']
            if space['scaled']:
                x=round(x*space['native_width']/space['width'])
                y=round(y*space['native_height']/space['height'])
            app.long_press(x,y,.62)
            wait_for(lambda:editor(app)['layout_menu'])
            app.editor_action('emoji-open')
            wait_for(lambda:editor(app)['emoji_panel'])
            assert 'voice' not in editor(app)['actions']
            capture(app,OUT/f'{width}x{height}-emoji.png')
            app.editor_action('emoji-insert:😀')
            wait_for(lambda:editor(app)['length']==1)
            app.editor_action('emoji-insert:😂')
            wait_for(lambda:editor(app)['length']==2)
            assert editor(app)['emoji_panel']
            capture(app,OUT/f'{width}x{height}-emoji-text.png')
            app.editor_action('emoji-close')
            wait_for(lambda:not editor(app)['emoji_panel'])
            assert editor(app)['layout']==initial
            key=next(k for k in editor(app)['keys'] if k['key']=='delete')
            app.tap(round(key['x']*space['native_width']/space['width']),
                    round(key['y']*space['native_height']/space['height']))
            wait_for(lambda:editor(app)['length']==1)
        finally:
            app.close()
        print(width,height,scale,'emoji panel, repeated insertion, layout return and delete passed')

with tempfile.TemporaryDirectory(dir=OUT) as directory:
    app=Native(ROOT/'build/host/penchat-lvgl',Path(directory),seed_model=False,official_adapter=False)
    try:
        app.send('voice.capabilities',available=True)
        app.tap(*middle(app.diag()['composer_text_bounds']))
        wait_for(lambda:'voice' in editor(app)['actions'])
        app.editor_action('voice')
        req=app.receive('voice.start')
        payload={'id':req['id'],'editor':req['editor']}
        app.send('voice.result',**payload,state='listening',text='草稿预览')
        wait_for(lambda:editor(app)['voice_state']=='正在听…')
        assert editor(app)['length']==0
        app.editor_action('voice')
        assert app.receive('voice.finish')['id']==req['id']
        app.send('voice.result',**payload,state='done',text='你好')
        wait_for(lambda:editor(app)['length']==2)
        app.send('voice.result',**payload,state='done',text='重复结果')
        assert editor(app)['length']==2
        app.editor_action('voice')
        second=app.receive('voice.start')
        app.editor_action('voice-cancel')
        assert app.receive('voice.cancel')['id']==second['id']
        app.send('voice.result',id=second['id'],editor=second['editor'],state='done',text='迟到结果')
        assert editor(app)['length']==2
    finally:
        app.close()
    print('Native voice preview, final text, finish, cancel and stale-reply checks passed')
