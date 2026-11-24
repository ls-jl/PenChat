"""Real private CVI producer/worker boundary, tested with a local receiver."""
import hashlib
import http.server
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import threading
import time
import unittest
import uuid

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / 'build/host/rescue'


class Receiver(http.server.BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_POST(self):
        body = json.loads(self.rfile.read(int(self.headers['Content-Length'])))
        self.server.events.append(body)
        self.server.received.set()
        self.server.release.wait(8)
        reply = b'{"ok":true}'
        self.send_response(self.server.status)
        self.send_header('Content-Length', str(len(reply)))
        self.end_headers()
        self.wfile.write(reply)


class FieldReports(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(dir=ROOT / '.work')
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Receiver)
        self.addCleanup(self.server.server_close)
        self.addCleanup(self.server.shutdown)
        self.server.events = []
        self.server.received = threading.Event()
        self.server.release = threading.Event()
        self.server.status = 201
        self.addCleanup(self.server.release.set)
        threading.Thread(target=self.server.serve_forever, daemon=True).start()
        self.url = 'http://127.0.0.1:' + str(self.server.server_port) + '/'
        self.env = dict(os.environ, PENCHAT_FIXTURE_REPORT_URL=self.url)
        self.helper = self.root / 'assets/rescue/penchat-field-upload'
        self.helper.parent.mkdir(parents=True)
        shutil.copy2(BUILD / 'penchat-field-upload', self.helper)
        self.spool = self.root / 'data/.rescue/field-reports'
        (self.root / 'data').mkdir()
        self.payload = dict(platform='cv1826-s', test_run=str(uuid.uuid4()),
                            extended_startup_diagnostics=True, independent_reporter=True,
                            reporter_sha256=hashlib.sha256(self.helper.read_bytes()).hexdigest())

    def produce(self, events):
        fixture = dict(platform='cv1826-s', host_abi='armhf', abi_bits=32, payload=self.payload)
        commands = [dict(root=self.url, endpoint=self.url, workspace=str(self.root), public=str(self.root/'public'),
                         data=str(self.root/'data'), startup_fixture=fixture)]
        commands += [dict(op='report', code='runtime', **event) for event in events]
        commands.append(dict(op='quit'))
        subprocess.run([BUILD/'penchat-rescue-probe'], input=''.join(json.dumps(c)+'\n' for c in commands),
                       text=True, capture_output=True, timeout=8, check=True, env=self.env)

    def wait_state(self, state, n):
        until = time.monotonic() + 8
        while time.monotonic() < until:
            current = [json.loads(f.read_text()) for f in self.spool.glob('*.json')]
            if len(current) == n and all(r['state'] == state for r in current):
                return current
            time.sleep(.05)
        self.fail(str([(r['state'], r['attempts']) for r in current]))

    def test_page_exit_during_upload_and_queue_drain(self):
        operations = ['scan_error','camera_error','context_error','network_error','save_error','image_error',
                      'keyboard.action.error','rollback_error','transfer_error','backup_error','update_state',
                      'ocr.prepared','balance_result']
        self.produce([dict(operation=op, http_status=429, secret='SECRET_TEXT') for op in operations] +
                     [dict(operation='network_error', cancelled=True),dict(operation='unknown', error='SECRET_TEXT')])
        self.assertTrue(self.server.received.wait(3))
        self.assertEqual(len(self.server.events), 1)
        self.server.release.set()
        records = self.wait_state('sent', len(operations))
        self.assertEqual({e['feature']['operation'] for e in self.server.events}, set(operations))
        self.assertNotIn('SECRET_TEXT', json.dumps(records))
        self.assertTrue(all(e['feature']['http_status']==429 for e in self.server.events))
        self.assertEqual(len({e['event_id'] for e in self.server.events}),len(operations))

    def test_retry_keeps_id_and_resumes_after_restart(self):
        self.server.status = 503
        self.server.release.set()
        self.produce([dict(operation='scan_error')]*3)
        self.wait_state('pending', 1)
        self.assertTrue(self.server.received.wait(3))
        until = time.monotonic() + 5
        while time.monotonic() < until:
            f = next(self.spool.glob('*.json'))
            job = json.loads(f.read_text())
            if job['attempts'] == 1:
                break
            time.sleep(.05)
        self.assertEqual(job['attempts'],1)
        self.assertEqual(job['count'],3)
        time.sleep(max(0,(job['due_ms']/1000)-time.time())+.1)
        self.server.status = 201
        self.produce([])
        self.wait_state('sent', 1)
        self.assertEqual([e['event_id'] for e in self.server.events],[job['id']]*2)


if __name__ == '__main__':
    unittest.main()
