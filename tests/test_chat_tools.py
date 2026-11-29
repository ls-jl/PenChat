#!/usr/bin/env python3
"""Native UI and local fake-service coverage for PenChat's independent chat tools."""
import base64
import http.server
import json
import os
from pathlib import Path
import re
import sqlite3
import struct
import tempfile
import threading
import time
import urllib.parse
import zlib

from image_gestures import capture, drag, pinch
from test_lvgl_app import Native, ROOT, wait_for

OUT = Path(os.environ.get('PENCHAT_CHAT_TOOLS_OUT',ROOT / '.work/chat-tools-v1/ui'))
OUT.mkdir(parents=True, exist_ok=True)
BINARY = Path(os.environ.get('PENCHAT_TEST_BINARY', ROOT/'build/host/penchat-lvgl'))
SCHEMA = (ROOT/'native/lvgl-app/src/schema.hpp').read_text().split('R"SQL(')[1].split(')SQL"')[0]
PNG = b'\x89PNG\r\n\x1a\n'
def png_chunk(kind, data):
    return struct.pack('!I',len(data))+kind+data+struct.pack('!I',zlib.crc32(kind+data))
PNG += png_chunk(b'IHDR',struct.pack('!2I5B',72,48,8,2,0,0,0))
PNG += png_chunk(b'IDAT',zlib.compress((b'\0'+bytes([34,132,198])*72)*48))
PNG += png_chunk(b'IEND',b'')
ENCODED = base64.b64encode(PNG).decode()

class Fixture(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    def log_message(self,*args):
        pass

    def do_GET(self):
        url=urllib.parse.urlsplit(self.path)
        self.server.model_queries.append((url.path,urllib.parse.parse_qs(url.query),
            self.headers.get('Authorization'),self.headers.get('x-goog-api-key')))
        if url.path=='/v1/models':
            return self.reply({'data':[{'id':'chat-only'}, {'id':'test-image-model'}, {'id':'test-image-model'}]})
        if url.path=='/image/v1beta/models':
            if urllib.parse.parse_qs(url.query).get('pageToken')==['next+/=']:
                return self.reply({'models':[{'name':'models/gemini-test-image','supportedGenerationMethods':['generateContent']}]})
            return self.reply({'models':[{'name':'models/gemini-text','supportedGenerationMethods':['generateContent']},
                {'name':'models/imagen-predict','supportedGenerationMethods':['predict']}], 'nextPageToken':'next+/='})
        return self.reply({'error':{'message':'Fixture does not expose a model list'}},404)

    def do_POST(self):
        config=self.server
        body=json.loads(self.rfile.read(int(self.headers['Content-Length'])))
        if self.path.endswith('/images/generations') or self.path.endswith(':generateContent'):
            config.images.append((self.path,body,self.headers.get('Authorization'),self.headers.get('x-goog-api-key')))
            if config.image_pause:
                config.image_pause.wait(12)
            if config.image_error:
                return self.reply({'error':{'message':'private test-only image fixture'}},429)
            if self.path.endswith(':generateContent'):
                return self.reply({'candidates':[{'finishReason':'STOP','content':{'parts':[
                    {'inlineData':{'mimeType':'image/png','data':ENCODED}}]}}]})
            return self.reply({'data':[{'url':config.image_url} if config.image_url else {'b64_json':ENCODED}]})
        config.chat.append(body)
        call=config.calls.pop(0) if config.calls else None
        if config.pause and call is None:
            config.pause.wait(10)
        if config.protocol=='chat':
            message={'role':'assistant','content':'Fixture answer'}
            if config.echo_image_ref:
                ref=re.search(r'penchat-image:[\w-]+',json.dumps(body))
                if ref:
                    message['content']+=f"\n\n![Echoed image]({ref[0]})"
            finish='stop'
            if call:
                name,args=call
                message={'role':'assistant','content':None,'tool_calls':[{'type':'function',
                    'id':'read_'+str(len(config.chat)),'function':{'name':name,'arguments':json.dumps(args,ensure_ascii=False)}}]}
                finish='tool_calls'
            return self.reply({'choices':[{'index':0,'message':message,'finish_reason':finish}]})
        if config.protocol=='anthropic':
            output=[{'type':'text','text':'Fixture answer'}]
            if call:
                output=[{'type':'tool_use','id':'use_'+str(len(config.chat)),'name':call[0],'input':call[1]}]
            return self.reply({'type':'message','role':'assistant','content':output,'stop_reason':'tool_use' if call else 'end_turn'})
        output=[{'type':'message','id':'m1','role':'assistant','status':'completed',
            'content':[{'type':'output_text','text':'Fixture answer','annotations':[]}]}]
        if call:
            output=[{'type':'function_call','id':'fc1','call_id':'call_'+str(len(config.chat)),
                'name':call[0],'arguments':json.dumps(call[1],ensure_ascii=False),'status':'completed'}]
        return self.reply({'status':'completed','output':output})

    def reply(self,value,status=200):
        data=json.dumps(value).encode()
        self.send_response(status);self.send_header('Content-Type','application/json')
        self.send_header('Content-Length',str(len(data)));self.end_headers()
        try:
            self.wfile.write(data)
        except (BrokenPipeError,ConnectionResetError):
            pass

def settings(path,values):
    with sqlite3.connect(path/'penchat.db') as db:
        for key,value in values.items():
            db.execute('insert or replace into app_settings values(?,?,1)',(key,json.dumps(value,ensure_ascii=False)))

def fixture(path,port,protocol,question,**overrides):
    with sqlite3.connect(path/'penchat.db') as db:
        db.executescript(SCHEMA)
        settings_meta={'api':protocol,'compatibility':{'enabled':True,'streaming':False}}
        base=f'http://127.0.0.1:{port}/v1'
        db.execute('''insert into providers(id,name,type,base_url,api_key,metadata_json,created_at,updated_at)
                      values('p','Chat Fixture','openai-compatible',?,'fixture-chat',?,1,1)''',(base,json.dumps(settings_meta)))
        db.execute('''insert into providers(id,name,type,base_url,api_key,created_at,updated_at)
                      values('img','Image Fixture','openai-compatible',?,'fixture-image',1,1)''',(base,))
        db.execute('''insert into model_configs(id,provider_id,name,display_name,model_type,is_default,created_at,updated_at)
                      values('a','p','fixture','Fixture','chat',1,1,1)''')
        db.execute('insert into chat_drafts(draft_key,text) values(?,?)',('new',question))
    settings(path,{'new_chat_web':'off','auto_title_enabled':False,'auto_context_compression':False,**overrides})

def send(app):
    state=app.diag()
    app.tap(state['send_center_x2']//2,state['send_center_y2']//2)

def done(app):
    return wait_for(lambda:next((row for row in app.read_messages()
        if row[0]=='assistant' and row[1] in ('complete','cancelled','error')),None),15)

def artifacts(path):
    with sqlite3.connect(path/'penchat.db') as db:
        return db.execute('select stored_path,mime_type,width,height from message_assets order by created_at').fetchall()

def setting_value(path,key,default=None):
    with sqlite3.connect(path/'penchat.db') as db:
        row=db.execute('select value_json from app_settings where key=?',(key,)).fetchone()
        return json.loads(row[0]) if row else default

def memory(path):
    return setting_value(path,'chat_memory',[])

def app_for(path,w=960,h=266,**options):
    return Native(BINARY,path,official_adapter=False,screen={'width':w,'height':h},**options)

def reset(server,protocol,calls):
    server.chat=[];server.images=[];server.protocol=protocol;server.calls=list(calls)
    server.pause=None;server.image_error=False
    server.image_pause=None;server.image_url=None;server.echo_image_ref=False

def tools(body,protocol):
    return {((tool.get('function') or tool)['name']) for tool in body.get('tools',[])}

def open_chat_image(app,h):
    state=wait_for(lambda: d if (d:=app.diag())['chat_images'] else None)
    for _ in range(4):
        image=state['chat_images'][0]
        top=max(0,state['chat_header']['reader_bounds'][1])
        bottom=h-1 if state['composer_hidden'] else state['composer_bounds'][1]-1
        y0,y1=max(top,image['y']),min(bottom,image['y']+image['height']-1)
        if y1-y0>=20:
            app.tap(image['x']+image['width']//2,(y0+y1)//2)
            break
        app.settings_swipe(120 if image['y']<top else -120)
        time.sleep(.35)
        state=app.diag()
    else:
        raise AssertionError('Chat image is outside the visible reader')
    return wait_for(lambda: state if (state:=app.diag()['image_viewer']).get('loaded') else None)

def test_plots(server):
    for (w,h),protocol in zip(((960,266),(640,260),(568,1210)),('chat','responses','anthropic')):
        with tempfile.TemporaryDirectory(dir=OUT) as directory:
            path=Path(directory)
            expressions=['y=x^2','1/x','x*sin(1/x)+cos(x)/(2+x^2)-sqrt(1+x^2)+sin(x)/4']
            reset(server,protocol,[('plot_function',{'curves':[{'expression':item} for item in expressions],'x_min':-4,'x_max':4})])
            fixture(path,server.server_port,protocol,'画一下函数图像')
            app=app_for(path,w,h)
            try:
                send(app);row=done(app)
                assert row[1]=='complete' and 'penchat-image:' in row[2],row
                assert 'plot_function' in tools(server.chat[0],protocol)
                assert not any(name.startswith('web_') for name in tools(server.chat[0],protocol))
                assert len(server.chat)==2 and not server.images
                assert 'data:image' not in json.dumps(server.chat)
                stored,mime,width,height=artifacts(path)[0]
                assert (mime,width,height)==('image/png',800,480) and Path(stored).is_file()
                capture(app,OUT/f'plot-{w}.png')
                graph=open_chat_image(app,h)['plot']
                plot=lambda:app.diag()['image_viewer']['plot']
                assert [curve['expression'] for curve in graph['curves']]==expressions
                assert all(curve['visible'] for curve in graph['curves'])
                assert 'zoom_in' not in graph and 'zoom_out' not in graph
                assert graph['curves'][1]['latex']==[r'y=\frac{1}{x}']
                assert r'x\cdot \sin\left(\frac{1}{x}\right)' in graph['curves'][2]['latex'][0]
                first,long_curve=(graph['curves'][i]['bounds'] for i in (0,2))
                if w>h:
                    assert graph['reset'][2]<graph['canvas'][0] and graph['canvas'][1]<=graph['reset'][1]
                    assert long_curve[3]-long_curve[1]>first[3]-first[1]
                x0,y0,x1,y1=graph['canvas']
                xmin,xmax,ymin,ymax=graph['range']
                assert abs((xmax-xmin)/(x1-x0)-(ymax-ymin)/(y1-y0))<1e-6
                capture(app,OUT/f'plot-viewer-{w}.png')
                app.tap(*center(graph['curves'][1]['bounds']))
                wait_for(lambda:not plot()['curves'][1]['visible'])
                pinch(app,*center(graph['canvas']),distance=56,scale=1.4)
                zoomed=wait_for(lambda: r if (r:=plot()['range'])!=graph['range'] else None)
                assert zoomed[1]-zoomed[0]<xmax-xmin
                assert abs(sum(zoomed[:2])-xmin-xmax)<.25
                drag(app,*center(graph['canvas']),40,14)
                shifted=plot()['range']
                assert shifted[0]<zoomed[0] and shifted[2]>zoomed[2]
                pinch(app,*center(graph['canvas']),distance=56,scale=1.5)
                assert plot()['range'][1]-plot()['range'][0]<shifted[1]-shifted[0]
                app.tap(*center(graph['reset']))
                wait_for(lambda:plot()['range']==graph['range'])
                assert not plot()['curves'][1]['visible']
                app.tap(*center(graph['curves'][1]['bounds']))
                wait_for(lambda:plot()['curves'][1]['visible'])
                app.tap(*center(graph['close']))
                wait_for(lambda:not app.diag()['image_viewer']['open'])
            finally:
                app.close()
            settings(path,{'theme_mode':'light','ui_scale_percent':150 if w==640 else 100})
            app=app_for(path,w,h)
            try:
                assert len(artifacts(path))==1 and 'penchat-image:' in done(app)[2]
                restored=open_chat_image(app,h)['plot']
                assert [curve['expression'] for curve in restored['curves']]==expressions
                if w==640:
                    left,top,right,bottom=restored['equation_list']
                    for _ in range(6):
                        x0,y0,x1,y1=app.diag()['image_viewer']['plot']['curves'][2]['bounds']
                        visible_top,visible_bottom=max(y0,top),min(y1,bottom)
                        if visible_bottom-visible_top>=24:break
                        drag(app,(left+right)//2,bottom-12,0,-(bottom-top-24))
                    else:raise AssertionError('Long equation is not reachable by scrolling')
                    app.tap((x0+x1)//2,(visible_top+visible_bottom)//2)
                    wait_for(lambda:not app.diag()['image_viewer']['plot']['curves'][2]['visible'])
                else:
                    assert restored['range']==graph['range']
                capture(app,OUT/f'plot-viewer-light-{w}.png')
            finally:
                app.close()
            if w==960:
                with sqlite3.connect(path/'penchat.db') as db:
                    db.execute("""update chat_messages set metadata_json=
                        json_remove(metadata_json,'$.web_images[0].plot') where role='assistant'""")
                app=app_for(path,w,h)
                try:
                    fallback=open_chat_image(app,h)
                    assert 'plot' not in fallback and fallback['frame']==[800,480]
                finally:
                    app.close()

def image_settings(server,protocol,automatic=False):
    return {'provider':'img','protocol':protocol,'model':'image-fixture','shape':'wide',
        'base_url':f'http://127.0.0.1:{server.server_port}/'+('v1beta' if protocol=='gemini' else 'images-custom/v1'),
        'automatic':automatic}

def center(box):
    return ((box[0]+box[2])//2,(box[1]+box[3])//2)

def test_images(server):
    for scenario,protocol,automatic,mode in [('accept','openai',False,'confirmed'),
        ('decline','openai',False,'declined'),('gemini','gemini',True,'generated'),
        ('provider_error','openai',True,'error'),('not_configured','openai',False,'unavailable'),
        ('leave','openai',False,'cancelled')]:
        with tempfile.TemporaryDirectory(dir=OUT) as directory:
            path=Path(directory)
            planned=[('generate_image',{'prompt':'Blue paper plane, no words'})]
            if scenario=='gemini':
                planned+=planned
            reset(server,'chat',planned)
            server.image_error=scenario=='provider_error'
            config={} if scenario=='not_configured' else image_settings(server,protocol,automatic)
            fixture(path,server.server_port,'chat','生成图片，画一张蓝色纸飞机',image_generation=config)
            app=app_for(path)
            try:
                send(app)
                if scenario in ('accept','decline','leave'):
                    state=wait_for(lambda:(d if (d:=app.diag())['image_approval_pending'] else None))
                    assert not server.images and not state['image_progress']
                    capture(app,OUT/f'image-{scenario}.png')
                    x,y=center(state['chat_tool_confirmation'])
                    if scenario=='leave':
                        app.send('visibility',visible=False)
                    else:
                        app.tap(x+(110 if scenario=='decline' else 0),y)
                row=done(app)
                assert row[1]=='complete',row
                assert len(server.images)==(1 if mode in ('confirmed','generated','error') else 0),scenario
                if server.images:
                    endpoint,body,bearer,key=server.images[0]
                    if protocol=='gemini':
                        assert endpoint=='/v1beta/models/image-fixture:generateContent' and bearer is None and key=='fixture-image'
                        assert body['contents'][0]['parts']==[{'text':'Blue paper plane, no words'}]
                        assert body['generationConfig']['imageConfig']['aspectRatio']=='3:2'
                    else:
                        assert endpoint=='/images-custom/v1/images/generations' and bearer=='Bearer fixture-image' and key is None
                        assert body=={'model':'image-fixture','prompt':'Blue paper plane, no words','n':1,'size':'1536x1024'}
                if mode in ('confirmed','generated'):
                    assert len(artifacts(path))==1 and 'penchat-image:' in row[2]
                    capture(app,OUT/f'image-result-{scenario}.png')
                else:
                    assert not artifacts(path),scenario
                    progress=app.diag()['image_progress']
                    if scenario=='provider_error':
                        assert progress['phase']=='failed' and progress['card'] is None
                    else:
                        assert not progress
            finally:
                app.close()

def image_download_worker(workspace):
    worker=workspace/'assets/bin/penchat-web-search'
    worker.parent.mkdir(parents=True)
    for asset in (ROOT/'assets').iterdir():
        if asset.name!='bin':
            (workspace/'assets'/asset.name).symlink_to(asset)
    worker.write_text('''#!/usr/bin/env python3
import json, socket, struct, sys, time
from pathlib import Path

with socket.socket(fileno=int(sys.argv[1])) as conn, conn.makefile('rb') as requests:
    while size := requests.read(4):
        job=json.loads(requests.read(struct.unpack('!I',size)[0]))
        if job['name']=='hello':
            result={'component':'fixture','protocol':1}
        else:
            assert job['name']=='fetch_generated_image'
            assert job['arguments']=={'url':'https://example.org/generated.png'}
            gate=Path(__file__).parents[2]/'allow-download'
            until=time.monotonic()+10
            while not gate.exists() and time.monotonic()<until:
                time.sleep(.02)
            result={'image':{'data':''' +repr(ENCODED)+ '''}}
        reply=json.dumps({'request':job['request'],'ok':True,'result':result}).encode()
        conn.sendall(struct.pack('!I',len(reply))+reply)
''')
    worker.chmod(0o700)

def test_image_progress(server):
    cases=((960,266,'wide','dark',100,'openai'),
           (640,260,'tall','light',150,'openai'),
           (568,1210,'square','light',100,'gemini'))
    for w,h,shape,theme,scale,protocol in cases:
        with tempfile.TemporaryDirectory(dir=OUT) as directory:
            path=Path(directory)
            reset(server,'chat',[('generate_image',{'prompt':'Blue paper plane'})])
            server.image_pause=threading.Event()
            server.pause=threading.Event()
            server.echo_image_ref=True
            options={}
            if w==640:
                workspace=path/'workspace'
                image_download_worker(workspace)
                server.image_url='https://example.org/generated.png'
                options['workspace']=workspace
            fixture(path,server.server_port,'chat','生成图片',
                    image_generation={**image_settings(server,protocol,w!=960),'shape':shape},
                    theme_mode=theme,ui_scale_percent=scale)
            app=app_for(path,w,h,**options)
            try:
                send(app)
                if w==960:
                    confirm=wait_for(lambda:app.diag()['chat_tool_confirmation'])
                    assert not server.images and not app.diag()['image_progress']
                    app.tap(*center(confirm))
                def progress(phase):
                    state=app.diag()['image_progress']
                    return state if state.get('phase')==phase else None
                pending=wait_for(lambda:progress('generating'))
                assert pending['shape']==shape and pending['segment']
                assert not app.diag()['generation_hint_present']
                x0,y0,x1,y1=pending['card']
                card_size=(x1-x0+1,y1-y0+1)
                ratio={'wide':1.5,'tall':2/3,'square':1}[shape]
                assert card_size[1]>=64,(w,h,pending)
                if w==640:
                    assert card_size[0]>=180  # Keep the short landscape progress strip readable.
                else:
                    assert abs(card_size[0]/card_size[1]-ratio)<.025
                assert 0<=y0<y1<pending['status'][1]<=pending['status'][3]<h,(w,h,pending)
                running=wait_for(lambda: p if (p:=progress('generating')) and '1 秒' in p['caption'] else None)
                assert pending['segment']!=running['segment']
                capture(app,OUT/f'image-progress-{w}.png')
                anchor=None
                if w==960:
                    app.settings_swipe(100)
                    wait_for(lambda:not app.diag()['reader_interacting'] and not app.diag()['following_latest'])
                    anchor=app.diag()['scroll_y']
                if w==568:
                    app.send('visibility',visible=False)
                    paused=app.diag()['image_progress']
                    time.sleep(.25)
                    assert app.diag()['image_progress']==paused
                    app.send('visibility',visible=True)
                server.image_pause.set()
                if w==640:
                    assert '正在下载图片' in wait_for(lambda:progress('downloading'))['caption']
                    (workspace/'allow-download').touch()
                if anchor is not None:
                    wait_for(lambda:len(app.diag()['chat_images'])==1)
                    detached=app.diag()
                    assert not detached['following_latest'] and detached['scroll_y']==anchor
                    app.tap(detached['to_bottom_x']+22,detached['to_bottom_y']+22)
                ready=wait_for(lambda:progress('ready'))
                u0,v0,u1,v1=ready['card']
                assert (u1-u0+1,v1-v0+1)==card_size and ready['segment'] is None
                assert app.diag()['receiving_reply'] and len(app.diag()['chat_images'])==1
                assert not any(row[0]=='assistant' and row[1]=='complete' for row in app.read_messages())
                time.sleep(.17)
                capture(app,OUT/f'image-ready-{w}.png')
                server.pause.set()
                row=done(app)
                assert row[1]=='complete' and row[2].count('penchat-image:')==1
                assert len(artifacts(path))==1 and len(app.diag()['chat_images'])==1
                assert open_chat_image(app,h)['frame']==[72,48]
            finally:
                server.image_pause.set()
                server.pause.set()
                app.close()
            app=app_for(path,w,h,**options)
            try:
                wait_for(lambda:len(app.diag()['chat_images'])==1)
                assert not app.diag()['image_progress']
            finally:
                app.close()
    with tempfile.TemporaryDirectory(dir=OUT) as directory:
        path=Path(directory)
        reset(server,'chat',[('generate_image',{'prompt':'Blue paper plane'})])
        server.image_pause=threading.Event()
        fixture(path,server.server_port,'chat','生成图片',image_generation=image_settings(server,'openai',True))
        app=app_for(path)
        try:
            send(app)
            wait_for(lambda:app.diag()['image_progress'].get('phase')=='generating')
            send(app)
            assert done(app)[1]=='cancelled'
            result=wait_for(lambda: p if (p:=app.diag()['image_progress']).get('phase')=='cancelled' else None)
            assert result['card'] is None and not artifacts(path)
            app.open_navigation()
            before=app.diag()['session']
            app.tap(*center(app.diag()['navigation_footer']['newchat']['bounds']))
            wait_for(lambda:app.diag()['session']!=before)
            assert not app.diag()['image_progress']
        finally:
            server.image_pause.set()
            app.close()

def test_memory(server):
    with tempfile.TemporaryDirectory(dir=OUT) as directory:
        path=Path(directory)
        original='我喜欢简短回答'
        reset(server,'chat',[('memory_change',{'operation':'add','text':original,'evidence':original})])
        fixture(path,server.server_port,'chat',original)
        app=app_for(path)
        try:
            send(app);assert done(app)[1]=='complete'
            assert 'memory_search' in tools(server.chat[0],'chat')
            assert setting_value(path,'chat_memory_enabled') is None
            saved=memory(path)
            assert len(saved)==1 and saved[0]['text']==original and saved[0]['source']=='model'
            assert saved[0]['source_message']
        finally:
            app.close()
        with sqlite3.connect(path/'penchat.db') as db:
            db.execute("insert or replace into chat_drafts(draft_key,text) values('new','之后如何回复我？')")
        settings(path,{'active_session_id':''})
        reset(server,'chat',[])
        app=app_for(path)
        try:
            send(app)
            wait_for(lambda:bool(server.chat))
            assert original in json.dumps(server.chat[0],ensure_ascii=False)
        finally:
            app.close()

    for guard in ('off','paused','unsupported','conflict','failed','unattributed'):
        with tempfile.TemporaryDirectory(dir=OUT) as directory:
            path=Path(directory)
            fresh='Prefer detailed answers'
            prior={'id':'memory_existing','text':'Prefer short answers','source':'user','updated_at':1,'revision':1}
            mutation=('memory_change',{'operation':'update','id':prior['id'],'text':fresh,'evidence':fresh})
            reset(server,'chat',[mutation] if guard in ('conflict','failed','unattributed') else [])
            fixture(path,server.server_port,'chat',fresh if guard!='unattributed' else 'What is saved?',
                    chat_memory=[prior],chat_memory_enabled=guard!='off')
            if guard in ('paused','unsupported'):
                with sqlite3.connect(path/'penchat.db') as db:
                    if guard=='paused':
                        db.execute("insert into chat_sessions(id,title,status,created_at,updated_at,last_message_at,metadata_json) values('s','Fixture','active',1,1,1,?)",
                            (json.dumps({'chat_preferences':{'memory_paused':True}}),))
                        db.execute("update chat_drafts set draft_key='s'")
                    else:
                        db.execute("update model_configs set capabilities_json=?", (json.dumps({'tool_support':'unsupported'}),))
                if guard=='paused':
                    settings(path,{'active_session_id':'s'})
            if guard in ('conflict','failed'):
                server.pause=threading.Event()
            app=app_for(path)
            try:
                send(app)
                if guard in ('conflict','failed'):
                    wait_for(lambda:len(server.chat)==2)
                    assert memory(path)==[prior]
                    if guard=='failed':
                        state=app.diag()
                        app.tap(state['send_center_x2']//2,state['send_center_y2']//2)
                        assert done(app)[1]=='cancelled'
                    else:
                        manual=dict(prior,text='Prefer numbered lists',revision=2)
                        # A second writer in this fixture models the setting's revision
                        # conflict on the same row, including cache invalidation on reopen.
                        settings(path,{'chat_memory':[manual]})
                        server.pause.set()
                        assert done(app)[1]=='complete'
                        assert memory(path)==[manual]
                else:
                    assert done(app)[1]=='complete'
                if guard in ('off','paused','unsupported'):
                    assert 'memory_search' not in tools(server.chat[0],'chat')
                    assert prior['text'] not in json.dumps(server.chat[0])
                if guard in ('failed','unattributed'):
                    assert memory(path)==[prior]
            finally:
                if server.pause:
                    server.pause.set()
                app.close()

def test_tool_settings(server):
    from choice_ui import select
    server.model_queries=[]

    def enter_field(app, name, value):
        app.setting(name)
        wait_for(lambda:app.diag()['editor']['active'])
        app.editor_action('official')
        request=app.receive('keyboard.open')
        app.send('keyboard.result',requestId=request['requestId'],confirmed=True,text=value)
        wait_for(lambda:not app.diag()['editor']['active'])

    for w,h in ((960,266),(640,260),(568,1210)):
        with tempfile.TemporaryDirectory(dir=OUT) as directory:
            path=Path(directory)
            fixture(path,server.server_port,'chat','',quick_official_keyboard=True)
            app=app_for(path,w,h)
            try:
                app.open_settings();app.setting('chat_memory')
                wait_for(lambda:app.diag()['view']=='chat_memory')
                assert app.diag()['settings']['rows']['memory_enabled']['checked']
                app.setting('memory_enabled')
                wait_for(lambda:not app.diag()['settings']['rows']['memory_enabled']['checked'])
                assert setting_value(path,'chat_memory_enabled') is False
                app.close()
                app=app_for(path,w,h)
                app.open_settings();app.setting('chat_memory')
                wait_for(lambda:app.diag()['view']=='chat_memory')
                assert not app.diag()['settings']['rows']['memory_enabled']['checked']
                app.setting('memory_enabled')
                state=wait_for(lambda:(d if (d:=app.diag())['chat_tool_confirmation'] else None))
                app.tap(*center(state['chat_tool_confirmation']))
                wait_for(lambda:app.diag()['settings']['rows']['memory_enabled']['checked'])
                enter_field(app,'memory_add','Prefer metric units')
                wait_for(lambda:bool(memory(path)))
                entry=memory(path)[0]
                assert entry['text']=='Prefer metric units' and entry['source']=='user'
                capture(app,OUT/f'memory-settings-{w}.png')
                app.setting('memory:'+entry['id'])
                select(app,'forget')
                wait_for(lambda:not memory(path))
                app.to_chat()
                app.open_settings();app.setting('image_generation')
                wait_for(lambda:app.diag()['view']=='image_generation')
                panel=app.diag()['settings']
                assert [g['id'] for g in panel['groups']]==['image_api','image_options']
                first=panel['rows']['image_provider']['bounds']
                second=panel['rows']['image_protocol']['bounds']
                if w==960:
                    assert first[1]==second[1] and first[2]<second[0]
                else:
                    assert first[0]==second[0] and first[3]<second[1]
                capture(app,OUT/f'image-api-settings-{w}.png')
                app.setting('image_provider');select(app,'img')
                app.setting('image_model')
                query=('/v1/models',{},'Bearer fixture-image',None)
                openai='image_model_option:test-image-model'
                def model_rows():
                    return app.diag()['settings']['rows']
                wait_for(lambda:openai in model_rows())
                assert server.model_queries[-1]==query
                assert model_rows()[openai]['bounds'][1]<model_rows()['image_model_option:chat-only']['bounds'][1]
                app.setting(openai)
                wait_for(lambda:app.diag()['view']=='image_generation')
                assert setting_value(path,'image_generation')['model']=='test-image-model'

                app.setting('image_protocol');select(app,'gemini')
                base=f'http://127.0.0.1:{server.server_port}/image/v1beta'
                enter_field(app,'image_url',base)
                app.setting('image_model')
                gemini='image_model_option:gemini-test-image'
                wait_for(lambda:gemini in model_rows())
                assert 'image_model_option:imagen-predict' not in model_rows()
                assert server.model_queries[-2:]==[
                    ('/image/v1beta/models',{},None,'fixture-image'),
                    ('/image/v1beta/models',{'pageToken':['next+/=']},None,'fixture-image')]
                capture(app,OUT/f'image-model-list-{w}.png')
                app.setting(gemini)
                wait_for(lambda:app.diag()['view']=='image_generation')
                app.setting('image_shape');select(app,'wide')
                app.setting('image_approval');select(app,'auto')
                assert setting_value(path,'image_generation')=={
                    'provider':'img','protocol':'gemini','model':'gemini-test-image',
                    'base_url':base,'shape':'wide','automatic':True}
                capture(app,OUT/f'image-settings-{w}.png')
                if w==960:
                    bad=f'http://127.0.0.1:{server.server_port}/unavailable'
                    enter_field(app,'image_url',bad)
                    app.setting('image_model')
                    wait_for(lambda:server.model_queries[-1][0]=='/unavailable/models')
                    assert setting_value(path,'image_generation')['model']=='gemini-test-image'
                    enter_field(app,'image_model_manual','private-image-model')
                    wait_for(lambda:app.diag()['view']=='image_generation')
                    assert setting_value(path,'image_generation')['model']=='private-image-model'
            finally:
                app.close()

    with tempfile.TemporaryDirectory(dir=OUT) as directory:
        app=app_for(Path(directory),seed_model=False)
        try:
            app.open_settings();app.setting('image_generation')
            wait_for(lambda:app.diag()['view']=='image_generation')
            app.setting('image_provider')
            wait_for(lambda:app.diag()['view']=='provider')
        finally:
            app.close()


if __name__=='__main__':
    with http.server.ThreadingHTTPServer(('127.0.0.1',0),Fixture) as server:
        threading.Thread(target=server.serve_forever,daemon=True).start()
        try:
            test_plots(server)
            print('Plots through all three chat protocols and UI sizes passed',flush=True)
            test_images(server)
            print('Image request confirmation, no-call paths, two protocols and duplicate guard passed',flush=True)
            test_image_progress(server)
            print('Image progress, early preview, download, cancellation and restart passed',flush=True)
            test_memory(server)
            print('Cross-chat memory, pause, provenance, rollback and manual conflict passed',flush=True)
            test_tool_settings(server)
            print('Memory and image settings interactions passed in all layouts',flush=True)
        finally:
            server.shutdown()
