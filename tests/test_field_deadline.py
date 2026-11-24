"""Exercise the detached executable over real loopback sockets and process exits."""
from concurrent.futures import ThreadPoolExecutor
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import subprocess
import tempfile
import threading
import time
import unittest
import uuid

ROOT = Path(__file__).resolve().parents[1]
SENDER = ROOT / 'build/host/rescue/penchat-field-upload'


class Endpoint(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_POST(self):
        self.rfile.read(int(self.headers['Content-Length']))
        self.server.started[self.path].set()
        if self.path in ('/stall','/kill'):
            self.server.release.wait(42)
        try:
            self.send_response(201)
            reply = b'{"ok":true}'
            self.send_header('Content-Length', str(len(reply)))
            self.end_headers()
            for i in range(0, len(reply), 2):
                self.wfile.write(reply[i:i+2])
                self.wfile.flush()
                if self.path == '/slow' and i+2 < len(reply):
                    time.sleep(7)
        except (BrokenPipeError, ConnectionResetError):
            pass


class Deadlines(unittest.TestCase):
    def test_progress_stall_interrupt(self):
        server = ThreadingHTTPServer(('127.0.0.1',0), Endpoint)
        server.started = {p:threading.Event() for p in ['/kill','/slow','/stall','/resume']}
        server.release = threading.Event()
        threading.Thread(target=server.serve_forever, daemon=True).start()
        self.addCleanup(server.server_close)
        self.addCleanup(server.shutdown)
        self.addCleanup(server.release.set)
        def run(mode):
            with tempfile.TemporaryDirectory(dir=ROOT/'.work') as folder:
                entry = Path(folder) / ('1'*64+'.json')
                event = str(uuid.uuid4())
                entry.write_text(json.dumps(dict(id=event,state='pending',payload=dict(event_id=event))))
                env = dict(os.environ,PENCHAT_FIXTURE_REPORT_URL=f'http://127.0.0.1:{server.server_port}/{mode}')
                begin = time.monotonic()
                child = subprocess.Popen([SENDER,folder],env=env)
                self.assertTrue(server.started["/"+mode].wait(5))
                if mode=='kill':
                    child.kill()
                    child.wait()
                    self.assertEqual(json.loads(entry.read_text())['id'],event)
                    env['PENCHAT_FIXTURE_REPORT_URL']=env['PENCHAT_FIXTURE_REPORT_URL'].replace('/kill','/resume')
                    subprocess.run([SENDER,folder],env=env,timeout=6)
                else:
                    child.wait(timeout=55)
                record=json.loads(entry.read_text())
                self.assertEqual(record['id'],event)
                return mode, record['state'], round(time.monotonic()-begin)
        with ThreadPoolExecutor() as pool:
            results=dict((m,(s,t)) for m,s,t in pool.map(run,['slow','stall','kill']))
        self.assertEqual(results['kill'][0],'sent')
        self.assertEqual(results['slow'][0],'sent')
        self.assertGreaterEqual(results['slow'][1],34)
        self.assertEqual(results['stall'][0],'pending')
        self.assertTrue(29<=results['stall'][1]<=36,results)
        print('Transport results',results)


if __name__=='__main__':
    unittest.main()
