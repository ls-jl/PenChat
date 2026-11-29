#!/usr/bin/env python3
"""Native album viewport, thumb lifetime and attachment behavior."""
import os
import sqlite3
import tempfile
import time
from pathlib import Path

from image_gestures import capture
from test_image_viewer import png
from test_lvgl_app import Native, ROOT, wait_for

OUT=ROOT/'.work/album-scroll/host-ui'
OUT.mkdir(parents=True,exist_ok=True)
BINARY=Path(os.environ.get('PENCHAT_TEST_BINARY',ROOT/'build/host/penchat-lvgl'))


def center(bounds):
    return tuple((bounds[i]+bounds[i+2])//2 for i in (0,1))


def swipe(app, y1, y2):
    page=app.diag()['page']['viewport']
    x=(page[0]+page[2])//2
    for i in range(7):
        app.send('touch',x=x,y=y1+(y2-y1)*i//6,pressed=True)
        time.sleep(.012)
    app.send('touch',x=x,y=y2,pressed=False)
    time.sleep(.18)


for width,height,scale in [(936,280,100),(640,260,150),(568,1210,75)]:
    with tempfile.TemporaryDirectory(prefix='album-scroll-',dir=OUT) as directory:
        path=Path(directory)
        photos=path/'DCIM';photos.mkdir()
        original=path/'fixture.png';png(original,180,120)
        for i in range(150):
            os.link(original,photos/f'picture-{i:03d}.PNG')
        os.link(original,photos/'ignored.jpg.part')
        (photos/'ignored-symlink.png').symlink_to(original)
        app=Native(BINARY,path,screen={'width':width,'height':height},seed_model=False,
                   official_adapter=False,ui_scale_percent=scale)
        try:
            app.attachment_action('album')
            def state():
                display=app.diag()
                assert display['view']=='album'
                return display['album']
            first=wait_for(lambda:a if (a:=state())['loaded'] and a['tiles'] and a['tiles'][0]['loaded'] else None)
            assert first['total']==150 and first['tiles'][0]['index']==0
            assert not app.diag()['page']['actions']
            capture(app,OUT/f'{width}x{height}-{scale}-top.png')
            peak=len(first['tiles'])
            target=149 if width==936 else 48
            for _ in range(64):
                swipe(app,height-24,max(28,height//7))
                al=state();tiles=al['tiles']
                assert tiles and al['total']==150
                peak=max(peak,len(tiles))
                assert peak<=64,peak
                if tiles[-1]['index']>=target and tiles[0]['index']>10:break
            else:raise AssertionError('Could not reach deep album rows')
            def visible_tile():
                display=app.diag()
                assert display['view']=='album'
                if display['page']['scrolling']:
                    return None
                viewport=display['page']['viewport']
                return next((tile for tile in display['album']['tiles']
                            if tile['loaded'] and viewport[1]+10<=center(tile['bounds'])[1]<=viewport[3]-10),None)
            wait_for(visible_tile)
            capture(app,OUT/f'{width}x{height}-{scale}-scrolled.png')
            app.tap(*center(wait_for(visible_tile)['bounds']))
            wait_for(lambda:app.diag()['view']=='chat')
            with sqlite3.connect(path/'penchat.db') as db:
                assert db.execute('select count(*) from draft_attachments').fetchone()==(1,)
                assert db.execute('select count(*) from chat_messages').fetchone()==(0,)
            app.attachment_action('album')
            reopened=wait_for(lambda:a if (a:=state())['loaded'] and a['tiles'] else None)
            assert reopened['tiles'][0]['index']==0
            assert len(list(photos.iterdir()))==152
            print(f'{width}x{height} {scale}%: 150 photos, peak {peak} thumbnail objects, attachment and reopen passed',flush=True)
        finally:
            app.close()
