"""python3 -m unittest, in this folder. The save here is made up: no player's file is in the repo."""

import base64
import http.client
import io
import json
import tempfile
import threading
import time
import unittest
import zipfile
import zlib
from pathlib import Path

import collector

REPORT = """Dark Chronicle crash report
kind:       abort
session:    20261221-103657-ed3c
time:       2026-12-21T16:52:20Z

== game state ==
loop: edit
map: 16

== stack trace ==
#0  abort at /apex/libc.so
#1  ?? at /data/app/libmain.so
#2  mgCMemory::stSetBuffer(unsigned __int128*, int) at /data/app/libmain.so
#3  EditDraw() at /data/app/libmain.so
#4  MainLoop() at /data/app/libmain.so

== environment ==
"""
LOG = "2026-12-21 10:36:57.240 INFO  [11033] session  session started\n"
META = {"app": "chronicletwo-thor", "build": 1286, "device": "AYN Thor", "android": "13", "exit_reason": "SIGNALED", "exit_status": 6}


def save_text(**changes) -> str:
    # 1e-05 and 0.10000000149011612 check that numbers are summed as written.
    body = '"user_data":{"money":451,"rate":1e-05,"x":0.10000000149011612}'
    fields = {
        "format": '"chronicletwo-save"', "schema_version": "1", "towns": "[]", "pc": "{}", "save": "{" + body + "}",
        "header": '{"game_progress":4,"map_no":65,"play_time":1069370}', **changes,
    }
    text = ",".join(f'"{k}":{fields[k]}' for k in sorted(fields))
    crc = zlib.crc32(("{" + text + "}").encode())
    return "{" + text + f',"checksum":"crc32:{crc:08X}"' + "}"


def archive(files: dict, compression=zipfile.ZIP_DEFLATED) -> bytes:
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w", compression) as z:
        for name, data in files.items():
            z.writestr(name, data)
    return out.getvalue()


def good(**more) -> dict:
    return {"meta.json": json.dumps(META), "report.txt": REPORT, "darkchronicle.log": LOG, "config.json": "{}", **more}


class CollectorTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.store = collector.Store(Path(self.temp.name), 64 * collector.MIB, 90)
        self.public = collector.public_server(self.store, "127.0.0.1", 0, per_hour=1000)
        self.admin = collector.admin_server(self.store, "127.0.0.1", 0, "correct horse battery")
        for server in (self.public, self.admin):
            threading.Thread(target=server.serve_forever, daemon=True).start()
            self.addCleanup(server.server_close)
            self.addCleanup(server.shutdown)

    def ask(self, server, method, path, body=None, headers=None):
        connection = http.client.HTTPConnection(*server.server_address, timeout=10)
        connection.request(method, path, body, headers or {})
        answer = connection.getresponse()
        data = answer.read()
        connection.close()
        return answer, data

    def send(self, files) -> tuple[int, dict]:
        answer, data = self.ask(self.public, "POST", "/v1/crash", files if isinstance(files, bytes) else archive(files))
        return answer.status, json.loads(data)

    def look(self, path, password="correct horse battery"):
        token = base64.b64encode(b"admin:" + password.encode()).decode()
        return self.ask(self.admin, "GET", path, headers={"Authorization": "Basic " + token})

    def test_a_report_is_stored_grouped_and_readable(self):
        status, first = self.send(good(**{"autosave.json": save_text(), "save.json": save_text(pc='{"a":1}')}))
        self.assertEqual(status, 201)
        self.assertRegex(first["code"], r"^[2-9A-Z]{5}$")
        self.assertEqual(self.send(good())[0], 201)
        _, body = self.look("/")
        self.assertIn(b"abort in mgCMemory::stSetBuffer &lt; EditDraw", body)
        self.assertIn(b"<td>2<td>", body)
        answer, body = self.look(f"/report/{first['code']}/autosave.json")
        self.assertEqual(body.decode(), save_text())
        self.assertIn("attachment", answer.getheader("Content-Disposition"))

    def test_the_same_upload_twice_is_one_report(self):
        body = archive(good())
        self.assertEqual(self.send(body), self.send(body))
        self.assertEqual(len(self.store.query("SELECT * FROM report")), 1)

    def test_an_exit_without_a_report(self):
        meta = {**META, "exit_reason": "LOW_MEMORY"}
        self.assertEqual(self.send({"meta.json": json.dumps(meta)})[0], 201)
        self.assertEqual(self.send({"meta.json": json.dumps({k: v for k, v in meta.items() if "exit" not in k})})[0], 400)

    def test_another_port_is_listed_under_its_name(self):
        meta = json.dumps({"app": "ico-thor", "build": 13170, "device": "AYN Thor", "android": "13", "exit_reason": "SIGNALED", "exit_status": 6})
        text = "ICO Dual Screen crash report\nbuild: 13170\n<b>log</b>\n"
        status, answer = self.send({"meta.json": meta, "report.txt": text})
        self.assertEqual(status, 201)
        self.assertIn("ICO Dual Screen: SIGNALED", str(self.look("/")))
        self.assertNotIn("<b>log", str(self.look(f"/report/{answer['code']}")))
        for bad in ({"meta.json": meta}, {"meta.json": meta, "report.txt": REPORT}, {"meta.json": meta, "report.txt": text, "config.json": "{}"},
                    {"meta.json": meta.replace("ico-thor", "other-thor"), "report.txt": text}):
            self.assertEqual(self.send(bad)[0], 400)

    def test_what_is_not_a_save_is_rejected(self):
        damaged = save_text().replace("451", "452")
        for text in ("{}", "[]", "hello", "[" * 100_000, damaged, save_text(format='"other"'), save_text(extra="1"),
                     save_text(header='{"map_no":true,"play_time":1,"game_progress":1}'), save_text(pc='{"a":NaN}')):
            with self.subTest(text[:40]):
                self.assertEqual(self.send(good(**{"autosave.json": text}))[0], 400)

    def test_what_is_not_a_report_is_rejected(self):
        for files in (b"", b"hello", good(**{"report.txt": "hi"}), good(**{"evil.sh": "x"}), good(**{"../meta.json": "x"}),
                      good(**{"darkchronicle.log": "MZ\0"}), good(**{"darkchronicle.log": "words"}), good(**{"config.json": "[]"}),
                      good(**{"meta.json": json.dumps({**META, "build": "1"})}), good(**{"meta.json": json.dumps({**META, "email": "x"})}),
                      {"report.txt": REPORT}):
            self.assertEqual(self.send(files)[0], 400)
        self.assertEqual(list((Path(self.temp.name) / "reports").iterdir()), [])

    def test_a_small_archive_cannot_unpack_large(self):
        bomb = archive(good(**{"config.json": b" " * (50 * collector.MIB)}))
        self.assertLess(len(bomb), collector.MAX_BODY)
        self.assertEqual(self.send(bomb)[0], 413)

    def test_a_large_body_is_refused_before_it_is_read(self):
        answer, _ = self.ask(self.public, "POST", "/v1/crash", b"", {"Content-Length": str(collector.MAX_BODY + 1)})
        self.assertEqual(answer.status, 413)

    def test_the_rate_limit_and_the_storage_limit(self):
        self.public.rate = collector.RateLimit(2, 3600)
        self.assertEqual([self.send(good(**{"config.json": f'{{"n":{n}}}'}))[0] for n in range(3)], [201, 201, 429])
        self.public.rate = collector.RateLimit(100, 3600)
        self.store.max_bytes = 10
        self.assertEqual(self.send(good(**{"config.json": '{"n":9}'}))[0], 507)

    def test_the_list_needs_the_password_and_the_public_port_has_no_list(self):
        self.assertEqual(self.ask(self.admin, "GET", "/")[0].status, 401)
        self.assertEqual(self.look("/", "wrong")[0].status, 401)
        self.assertEqual(self.ask(self.public, "GET", "/")[0].status, 404)
        for path in ("/report/../../etc/passwd", "/report/AAAAA/reports.sqlite", "/group/x"):
            self.assertEqual(self.look(path)[0].status, 404)

    def test_an_upload_cannot_put_html_in_the_list(self):
        meta = {**META, "exit_description": "<script>alert(1)</script>", "device": "<img src=x>"}
        code = self.send({"meta.json": json.dumps(meta)})[1]["code"]
        group = self.store.query("SELECT signature FROM report")[0][0]
        for path in ("/", f"/group/{group}", f"/report/{code}"):
            body = self.look(path)[1]
            self.assertNotIn(b"<script", body)
            self.assertNotIn(b"<img", body)

    def test_old_reports_go(self):
        code = self.send(good())[1]["code"]
        with self.store.connect() as db:
            db.execute("UPDATE report SET received = ?", (int(time.time()) - 91 * 86400,))
        self.assertEqual(self.store.expire(), 1)
        self.assertFalse((Path(self.temp.name) / "reports" / code).exists())


if __name__ == "__main__":
    unittest.main()
