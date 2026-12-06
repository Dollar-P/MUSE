"""Offline integration checks: MQTT payload -> local preview -> approval -> fake AI."""
import base64
import hashlib
import json
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor
from io import BytesIO
from pathlib import Path
from unittest.mock import patch

from fastapi.testclient import TestClient
from PIL import Image

import server
from muse_auto import AutoComposer
from mqtt_image_receiver import CHUNK_SIZE, fnv1a


def jpeg(color):
    out = BytesIO()
    Image.new('RGB', (320, 240), color).save(out, format='JPEG')
    return out.getvalue()


def chunks(image_id, data):
    total = (len(data) + CHUNK_SIZE - 1) // CHUNK_SIZE
    return [json.dumps(dict(image_id=image_id, chunk_index=i, total_chunks=total,
                            size=len(data), fnv1a=fnv1a(data),
                            data=base64.b64encode(data[i*CHUNK_SIZE:(i+1)*CHUNK_SIZE]).decode())).encode()
            for i in range(total)]


class ReviewTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.calls, self.cancelled = [], []
        def fake(data, key, model):
            self.calls.append(data)
            return dict(title='Test', mood='Test', key='C', image_description='Test', explanation='Test',
                        bpm=100, notes=[dict(midi=60+i%5, ticks=4) for i in range(12)]), .01, {}
        self.auto = AutoComposer(self.root, 'fake', 'fake', 2, fake, self.cancelled.append)
        self.patches = [patch.object(server, 'LATEST', self.root/'latest.jpg'),
                        patch.object(server, 'COMPOSITIONS', self.root/'compositions')]
        for p in self.patches: p.start()
        server.app.state.composer = self.auto
        self.http = TestClient(server.app, base_url='http://127.0.0.1:8000')

    def tearDown(self):
        self.http.close()
        server.app.state.composer = None
        for p in self.patches: p.stop()
        self.tmp.cleanup()

    def receive(self, n, data):
        payloads = chunks(f'{n:016x}', data)
        for chunk in payloads: self.auto.accept(chunk)
        cap = self.http.get('/api/dashboard').json()['latest_capture']
        self.assertEqual(self.http.get(cap['url']).content, data)
        return cap, payloads

    def decision(self, cap, action='confirm', **kwargs):
        return self.http.post(f"/api/captures/{cap['review_id']}/{action}", json={'sha256':cap['sha256']}, **kwargs)

    def test_no_ai_until_confirm_and_exact_bytes(self):
        data=jpeg('green'); cap, payloads=self.receive(1,data)
        self.assertEqual(cap['state'],'awaiting_confirmation')
        self.assertTrue(self.auto.jobs.empty()); self.assertEqual(self.calls,[])
        for payload in payloads: self.auto.accept(payload)
        self.assertEqual(self.auto.snapshot()['review_id'],cap['review_id'])
        self.assertEqual(self.decision(cap).status_code,202)
        self.assertEqual(self.decision(cap).status_code,409)
        review_id, image_id, approved=self.auto.jobs.get_nowait()
        # A different file on disk must not change approved data.
        (self.root/'latest.jpg').write_bytes(jpeg('red'))
        packet=json.loads(self.auto.compose(image_id,approved)); self.auto.finish(review_id,'completed','broker_ack')
        self.assertEqual(self.calls,[data]); self.assertEqual(packet['image_id'],cap['image_id'])
        self.assertEqual(self.http.get(f'/api/compositions/{image_id}/image').content,data)
        self.assertEqual(self.http.get(f'/api/compositions/{image_id}').json()['image_sha256'],hashlib.sha256(data).hexdigest())
        self.assertEqual(self.auto.snapshot()['state'],'completed')

    def test_new_image_invalidates_old_and_discard_never_calls_ai(self):
        old,_=self.receive(1,jpeg('red')); new,_=self.receive(2,jpeg('blue'))
        self.assertEqual(self.decision(old).status_code,409)
        self.assertEqual(self.http.get(old['url']).status_code,404)
        self.assertEqual(self.decision(new,'discard').status_code,200)
        self.assertEqual(self.decision(new).status_code,409)
        self.assertEqual(self.cancelled,[old['image_id'],new['image_id']]); self.assertEqual(self.auto.submitted,0)
        self.assertTrue(self.auto.jobs.empty())

    def test_expiry_and_budget(self):
        cap,_=self.receive(1,jpeg('green')); self.auto.capture['deadline']=0
        self.assertEqual(self.decision(cap).status_code,409)
        self.assertEqual(self.auto.snapshot()['state'],'expired'); self.assertTrue(self.auto.jobs.empty())
        self.auto.submitted=2
        cap,_=self.receive(2,jpeg('white'))
        self.assertEqual(cap['state'],'budget_reached'); self.assertEqual(self.decision(cap).status_code,409)

    def test_concurrent_confirmation(self):
        cap,_=self.receive(1,jpeg('green'))
        with ThreadPoolExecutor(max_workers=8) as pool:
            results=list(pool.map(lambda _:self.decision(cap).status_code, range(8)))
        self.assertEqual(results.count(202),1); self.assertEqual(results.count(409),7)
        self.assertEqual(self.auto.submitted,1); self.assertEqual(self.auto.jobs.qsize(),1)

    def test_wrong_hash_cross_origin_and_standalone(self):
        cap,_=self.receive(1,jpeg('green'))
        self.assertEqual(self.decision({**cap,'sha256':'wrong'}).status_code,409)
        self.assertEqual(self.decision(cap,headers={'Origin':'https://unrelated.example'}).status_code,403)
        self.assertTrue(self.auto.jobs.empty())
        server.app.state.composer=None
        self.assertEqual(self.decision(cap).status_code,503)
        self.assertEqual(self.http.get('/api/dashboard').json()['latest_capture']['state'],'read_only')

    def test_no_preview_for_partial_capture(self):
        payloads=chunks('0000000000000001',jpeg('black'))
        self.auto.accept(payloads[0]); self.assertIsNone(self.auto.snapshot()); self.assertTrue(self.auto.jobs.empty())

if __name__=='__main__': unittest.main()
