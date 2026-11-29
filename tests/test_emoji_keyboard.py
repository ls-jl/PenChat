#!/usr/bin/env python3
"""Drive the native globe menu, emoji picker and draft through real LVGL."""
import http.server
import os
from pathlib import Path
import struct
import tempfile
import threading
import time
import zlib

from image_gestures import capture
import test_lvgl_app as transport
from test_lvgl_app import Native, ROOT, wait_for

OUT = ROOT/'.work/emoji-voice/ui'
OUT.mkdir(parents=True, exist_ok=True)
os.environ.setdefault('PENCHAT_TEST_TIMEOUT','20')


def editor(app):
    return app.diag()['editor']


def middle(bounds):
    x1,y1,x2,y2=bounds
    return (x1+x2)//2,(y1+y2)//2


def swipe_picker(app, x, start, end, space):
    for i in range(9):
        y=start+(end-start)*i//8
        app.send('touch',x=round(x*space['native_width']/space['width']),
                 y=round(y*space['native_height']/space['height']),pressed=True)
        time.sleep(.025)
    app.send('touch',x=round(x*space['native_width']/space['width']),
             y=round(end*space['native_height']/space['height']),pressed=False)
    time.sleep(.3)


def emoji_colors(path, bounds):
    data = path.read_bytes()
    width,height,depth,kind = struct.unpack('>IIBB',data[16:26])
    assert (depth,kind) == (8,6)
    chunks, offset = [], 8
    while offset<len(data):
        size = struct.unpack_from('>I',data,offset)[0]
        if data[offset+4:offset+8] == b'IDAT':
            chunks.append(data[offset+8:offset+8+size])
        offset += size+12
    scan = zlib.decompress(b''.join(chunks))
    stride = width*4
    previous = bytearray(stride)
    yellow = red = 0
    for y in range(min(height,bounds[3]+1)):
        offset = y*(stride+1)
        mode = scan[offset]
        row = bytearray(scan[offset+1:offset+stride+1])
        for i in range(stride):
            left, up = (row[i-4] if i>=4 else 0), previous[i]
            if mode == 1: predictor = left
            elif mode == 2: predictor = up
            elif mode == 3: predictor = (left+up)//2
            elif mode == 4:
                diagonal = previous[i-4] if i>=4 else 0
                guess = left+up-diagonal
                predictor = min((left,up,diagonal),key=lambda v:abs(v-guess))
            else:
                assert not mode
                predictor = 0
            row[i] = (row[i]+predictor)&255
        if y>=bounds[1]:
            for x in range(max(0,bounds[0]),min(width,bounds[2]+1)):
                r,g,b = row[x*4:x*4+3]
                yellow += r>180 and g>110 and b<100
                red += r>160 and g<105 and b<110
        previous = row
    return yellow,red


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
            actions=editor(app)['actions']
            tabs=[actions[f'emoji-tab:{i}'] for i in range(6)]
            delete=actions['delete']
            assert not {'emoji-group','emoji-prev','emoji-next'}.intersection(actions)
            assert all(b[1]==delete[1] and b[3]==delete[3] for b in tabs)
            assert all(a[2]<b[0] for a,b in zip(tabs,tabs[1:]+[delete]))
            assert delete[3]<height and delete[1]>actions['emoji-insert:😀'][3]
            picker=OUT/f'{width}x{height}-emoji.png'
            capture(app,picker)
            assert emoji_colors(picker,tabs[0])[0]>10
            assert emoji_colors(picker,tabs[-1])[1]>10
            app.editor_action('emoji-insert:😀')
            wait_for(lambda:editor(app)['length']==1)
            if width==640:
                last='emoji-insert:😬'
                assert last not in actions
                x=middle(actions['emoji-insert:😀'])[0]
                top=actions['emoji-close'][3]
                swipe_picker(app,x,delete[1]-8,top-25,space)
                scrolled=editor(app)
                assert scrolled['emoji_panel'] and scrolled['length']==1
                assert last in scrolled['actions'], scrolled['actions'].keys()
                assert 'emoji-insert:😀' not in scrolled['actions']
                assert scrolled['actions']['delete']==delete
                assert [scrolled['actions'][f'emoji-tab:{i}'] for i in range(6)]==tabs
                capture(app,OUT/f'{width}x{height}-emoji-scrolled.png')
                app.editor_action(last)
                wait_for(lambda:editor(app)['length']==2)
                app.editor_action('delete')
                wait_for(lambda:editor(app)['length']==1)
                assert last in editor(app)['actions']
                swipe_picker(app,x,top+8,delete[3]-4,space)
                restored=editor(app)
                assert restored['actions']['emoji-insert:😀']==actions['emoji-insert:😀']
                assert last not in restored['actions'] and restored['length']==1
                swipe_picker(app,x,delete[1]-8,top-25,space)
            for group,example in [(5,'❤️'),(1,'👋'),(0,'😀')]:
                app.editor_action(f'emoji-tab:{group}')
                wait_for(lambda:f'emoji-insert:{example}' in editor(app)['actions'])
                assert editor(app)['length']==1
            app.editor_action('emoji-insert:😂')
            wait_for(lambda:editor(app)['length']==2)
            assert editor(app)['emoji_panel']
            capture(app,OUT/f'{width}x{height}-emoji-text.png')
            app.editor_action('delete')
            wait_for(lambda:editor(app)['length']==1)
            assert editor(app)['emoji_panel']
            app.editor_action('emoji-insert:😂')
            wait_for(lambda:editor(app)['length']==2)

            # Start in the ordinary input field and drag through the picker.
            x1, y1, x2, y2 = editor(app)['text_bounds']
            y = round((y1+y2)*height/(2*space['height']))
            x = round((x2-8)*width/space['width'])
            app.send('touch',x=x,y=y,pressed=True)
            time.sleep(.55)
            app.send('touch',x=-40,y=y,pressed=True)
            wait_for(lambda:editor(app)['cursor_drag'] and editor(app)['cursor']==0)
            app.send('touch',x=-40,y=y,pressed=False)
            assert editor(app)['emoji_panel'] and editor(app)['length']==2
            app.editor_action('emoji-insert:😀')
            wait_for(lambda:editor(app)['length']==3 and editor(app)['cursor']==1)
            app.editor_action('delete')
            wait_for(lambda:editor(app)['length']==2 and editor(app)['cursor']==0)
            app.editor_action('emoji-close')
            wait_for(lambda:not editor(app)['emoji_panel'])
            assert editor(app)['layout']==initial
        finally:
            app.close()
        print(width,height,scale,'emoji bottom categories, insertion, delete and caret drag passed; compact scrolling verified')

with http.server.ThreadingHTTPServer(('127.0.0.1',0),transport.Server) as server, tempfile.TemporaryDirectory(dir=OUT) as directory:
    transport.port = server.server_port
    transport.REPLY = 'OK'
    threading.Thread(target=server.serve_forever,daemon=True).start()
    app = Native(ROOT/'build/host/penchat-lvgl',Path(directory))
    try:
        text = '😀 **❤️**'
        app.edit(text)
        display = app.diag()
        app.tap(display['send_center_x2']//2,display['send_center_y2']//2)
        wait_for(lambda:any(role=='user' and output==text for role,_,output,_ in app.read_messages()))
        wait_for(lambda:any(role=='assistant' and status=='complete' for role,status,_,_ in app.read_messages()))
        bubbles = wait_for(lambda:app.diag()['message_interactions']['bubbles'])
        path = OUT/'sent-emoji.png'
        capture(app,path)
        colors = emoji_colors(path,next(iter(bubbles.values())))
        assert min(colors)>10, colors
    finally:
        app.close()
        server.shutdown()
    print('Sent emoji render as color glyphs and retain the literal original text')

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
