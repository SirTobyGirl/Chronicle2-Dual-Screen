#!/usr/bin/env python3
"""Crash report collector for the Thor build. Python 3.11+, standard library only.

Two listeners: the public one takes reports (POST /v1/crash) and nothing else; the admin one lists them behind a
password and is read-only. Uploads are data: they are checked, stored under names chosen here and only ever sent back
as plain text downloads. README.md has the settings, the format and how to put it behind HTTPS.
"""

from __future__ import annotations

import base64
import binascii
import hashlib
import hmac
import html
import io
import json
import os
import re
import secrets
import shutil
import sqlite3
import sys
import threading
import time
import zipfile
import zlib
from collections import defaultdict, deque
from contextlib import closing
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

KIB = 1024
MIB = 1024 * KIB
MAX_BODY = 4 * MIB
MAX_BUSY = 16  # requests handled at once; more are told to come back
# Every file a report may hold, with its largest unpacked size.
LIMITS = {
    "meta.json": 16 * KIB,
    "report.txt": 256 * KIB,
    "darkchronicle.log": 3 * MIB,
    "config.json": 64 * KIB,
    "autosave.json": 2 * MIB,
    "save.json": 2 * MIB,
}
CODE_ALPHABET = "23456789ABCDEFGHJKMNPQRSTUVWXYZ"  # nothing that reads as something else
# The other ports: the name each sends as "app", and what it is called. They send meta.json and a report.txt with their log in it.
PORTS = {"ico-thor": "ICO Dual Screen"}
KINDS = {"crash", "abort", "terminate", "assert", "unimplemented", "fatal"}
REASONS = {"CRASH", "CRASH_NATIVE", "ANR", "LOW_MEMORY", "SIGNALED", "INITIALIZATION_FAILURE", "EXCESSIVE_RESOURCE_USAGE", "OTHER"}


class Rejected(Exception):
    """An upload that is not a crash report. The text goes back to the sender, so it never quotes the upload."""

    def __init__(self, why: str, status: int = 400):
        super().__init__(why)
        self.status = status


# ---- checks ----


class RawFloat(float):
    """A number that remembers how it was written: the save's checksum is over the text."""

    __slots__ = ("text",)

    def __new__(cls, text: str):
        value = super().__new__(cls, text)
        value.text = text
        return value


def no_constant(_: str):
    raise ValueError("NaN or Infinity")


def parse_json(data: bytes, name: str, raw_floats: bool = False):
    try:
        return json.loads(data.decode("utf-8"), parse_float=RawFloat if raw_floats else float, parse_constant=no_constant)
    except (ValueError, RecursionError):
        raise Rejected(f"{name} is not valid JSON") from None


def canonical(value) -> str:
    """The text the game takes a save's checksum over: compact, keys sorted, numbers as written (save_json.cpp)."""
    if isinstance(value, dict):
        return "{" + ",".join(json.dumps(k, ensure_ascii=False) + ":" + canonical(value[k]) for k in sorted(value)) + "}"
    if isinstance(value, list):
        return "[" + ",".join(map(canonical, value)) + "]"
    if isinstance(value, RawFloat):
        return value.text
    return json.dumps(value, ensure_ascii=False)


def is_int(value, low: int, high: int) -> bool:
    return isinstance(value, int) and not isinstance(value, bool) and low <= value <= high


def check_save(data: bytes, name: str) -> dict:
    save = parse_json(data, name, raw_floats=True)
    if not isinstance(save, dict) or set(save) != {"format", "schema_version", "header", "save", "towns", "pc", "checksum"}:
        raise Rejected(f"{name} is not a save")
    header, body = save["header"], save["save"]
    if (
        save["format"] != "chronicletwo-save"
        or not is_int(save["schema_version"], 1, 1000)
        or not isinstance(header, dict)
        or not isinstance(body, dict)
        or not isinstance(save["towns"], list)
        or not isinstance(save["pc"], dict)
        or not isinstance(body.get("user_data"), dict)
        or not is_int(header.get("map_no"), -1, 100_000)
        or not is_int(header.get("play_time"), 0, 2**31 - 1)
        or not is_int(header.get("game_progress"), -1, 100_000)
    ):
        raise Rejected(f"{name} is not a save")
    stored = save.pop("checksum")
    try:
        actual = f"crc32:{zlib.crc32(canonical(save).encode('utf-8')):08X}"
    except (RecursionError, UnicodeEncodeError):
        raise Rejected(f"{name} is not a save") from None
    if stored != actual:
        raise Rejected(f"{name} is damaged: its checksum does not match")
    return header


def check_text(data: bytes, name: str) -> str:
    if b"\0" in data:
        raise Rejected(f"{name} is not text")
    try:
        return data.decode("utf-8")
    except UnicodeDecodeError:
        raise Rejected(f"{name} is not text") from None


def check_meta(data: bytes) -> dict:
    meta = parse_json(data, "meta.json")
    text = {"device": 80, "android": 40, "exit_reason": 40, "exit_description": 300, "session": 40}
    numbers = {"build": (1, 10_000_000), "exit_status": (-(2**31), 2**31 - 1), "exit_time": (0, 2**53), "exit_rss_kb": (0, 2**40)}
    if not isinstance(meta, dict) or not set(meta) <= {"app"} | set(text) | set(numbers):
        raise Rejected("meta.json has unknown fields")
    if meta.get("app") not in ("chronicletwo-thor", *PORTS) or "build" not in meta:
        raise Rejected("meta.json is not from this app")
    for key, longest in text.items():
        if key in meta and (not isinstance(meta[key], str) or len(meta[key]) > longest):
            raise Rejected(f"meta.json: bad {key}")
    for key, (low, high) in numbers.items():
        if key in meta and not is_int(meta[key], low, high):
            raise Rejected(f"meta.json: bad {key}")
    if "exit_reason" in meta and meta["exit_reason"] not in REASONS:
        raise Rejected("meta.json: bad exit_reason")
    return meta


def check_port(files: dict[str, bytes], meta: dict) -> dict:
    """The summary of another port's report: a text that begins with its name."""
    name = PORTS[meta["app"]]
    if set(files) != {"meta.json", "report.txt"} or "exit_reason" not in meta:
        raise Rejected("not all of a report, or more than one")
    text = check_text(files["report.txt"], "report.txt")
    if not text.startswith(f"{name} crash report\n"):
        raise Rejected("report.txt is not a crash report")
    title = f"{name}: {meta['exit_reason']}: {meta.get('exit_description') or 'no details from Android'}"
    return {
        "title": title,
        "signature": hashlib.sha256(re.sub(r"\d+", "N", title).encode("utf-8", "replace")).hexdigest()[:16],
        "build": meta["build"],
        "kind": meta["exit_reason"],
        "place": name,
        "device": meta.get("device", ""),
        "android": meta.get("android", ""),
        "exit": " ".join(str(meta[k]) for k in ("exit_reason", "exit_status", "exit_description") if meta.get(k) not in (None, "")),
        "saves": 0,
    }


def check_report(data: bytes) -> dict:
    text = check_text(data, "report.txt")
    fields = dict(re.findall(r"^([a-z ]{4,10}): +(.{1,120})$", text[:8192], re.M))
    if (
        not text.startswith("Dark Chronicle crash report\n")
        or fields.get("kind") not in KINDS
        or not re.fullmatch(r"\d{8}-\d{6}-[0-9a-f]{4}", fields.get("session", ""))
    ):
        raise Rejected("report.txt is not a crash report")
    fields["frames"] = stack_names(text)
    return fields


def stack_names(text: str) -> list[str]:
    """The game's own functions on the crashing stack, innermost first: what makes two crashes the same."""
    section = text.partition("== stack trace ==")[2].partition("\n== ")[0]
    names = []
    for line in re.findall(r"^#\d+ +(.*?)(?: at .*)?$", section, re.M):
        name = re.sub(r"\(.*", "", line).strip()[:100]
        if name in ("MainLoop", "SDL_main"):
            break
        if name and name not in ("??", "abort", "__cxa_throw", "raise"):
            names.append(name)
    return names[:4]


def unpack(body: bytes) -> dict[str, bytes]:
    files: dict[str, bytes] = {}
    try:
        with zipfile.ZipFile(io.BytesIO(body)) as archive:
            entries = archive.infolist()
            if len(entries) > len(LIMITS):
                raise Rejected("too many files")
            for entry in entries:
                name = entry.filename
                if name not in LIMITS or name in files:
                    raise Rejected("a file that does not belong in a report")
                if entry.compress_type not in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED) or entry.flag_bits & 1:
                    raise Rejected("unsupported archive")
                # The size an archive claims can be a lie, so the read itself stops at the limit.
                with archive.open(entry) as source:
                    data = source.read(LIMITS[name] + 1)
                if len(data) > LIMITS[name]:
                    raise Rejected(f"{name} is too large", 413)
                files[name] = data
    except (zipfile.BadZipFile, zlib.error, EOFError, OSError, RuntimeError, NotImplementedError, ValueError):
        raise Rejected("not a report archive") from None
    return files


def check_upload(body: bytes) -> tuple[dict[str, bytes], dict]:
    """The report's files and its summary, or Rejected."""
    files = unpack(body)
    if "meta.json" not in files:
        raise Rejected("meta.json is missing")
    meta = check_meta(files["meta.json"])
    if meta["app"] in PORTS:
        return files, check_port(files, meta)
    report = check_report(files["report.txt"]) if "report.txt" in files else {}
    if not report and "exit_reason" not in meta:
        raise Rejected("it says nothing about a crash")
    if "darkchronicle.log" in files:
        log = check_text(files["darkchronicle.log"], "darkchronicle.log")
        if not re.match(r"\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d{3} [A-Z]+ +\[\d+\] ", log):
            raise Rejected("darkchronicle.log is not a session log")
    if "config.json" in files and not isinstance(parse_json(files["config.json"], "config.json"), dict):
        raise Rejected("config.json is not a settings file")
    saves = {name: check_save(files[name], name) for name in ("autosave.json", "save.json") if name in files}

    kind = report.get("kind") or meta["exit_reason"]
    if report.get("frames"):
        title = f"{kind} in {' < '.join(report['frames'])}"
    elif report:
        title = f"{kind} in {report.get('loop', '?')} (no named functions)"
    else:
        title = f"{kind}: {meta.get('exit_description') or 'no details from Android'}"
    summary = {
        "title": title,
        "signature": hashlib.sha256(re.sub(r"\d+", "N", title).encode("utf-8", "replace")).hexdigest()[:16],
        "build": meta["build"],
        "kind": kind,
        "place": " ".join(f"{k} {report[k]}" for k in ("loop", "map", "floor", "event") if k in report),
        "device": meta.get("device", ""),
        "android": meta.get("android", ""),
        "exit": " ".join(str(meta[k]) for k in ("exit_reason", "exit_status", "exit_description") if meta.get(k) not in (None, "")),
        "saves": len(saves),
    }
    return files, summary


# ---- storage ----


class Store:
    def __init__(self, root: Path, max_bytes: int, keep_days: int):
        self.root = root
        self.max_bytes = max_bytes
        self.keep_days = keep_days
        self.lock = threading.Lock()
        (root / "reports").mkdir(parents=True, exist_ok=True, mode=0o700)
        with closing(self.connect()) as db, db:
            db.execute(
                "CREATE TABLE IF NOT EXISTS report (code TEXT PRIMARY KEY, received INTEGER, digest TEXT UNIQUE, bytes INTEGER,"
                " signature TEXT, title TEXT, build INTEGER, kind TEXT, place TEXT, device TEXT, android TEXT, exit TEXT, saves INTEGER)"
            )

    def connect(self) -> sqlite3.Connection:
        db = sqlite3.connect(self.root / "reports.sqlite", timeout=10)
        db.row_factory = sqlite3.Row
        return db

    def add(self, body: bytes, files: dict[str, bytes], summary: dict) -> str:
        digest = hashlib.sha256(body).hexdigest()
        size = sum(map(len, files.values()))
        with self.lock, closing(self.connect()) as db, db:
            row = db.execute("SELECT code FROM report WHERE digest = ?", (digest,)).fetchone()
            if row:
                return row["code"]  # the same report sent twice, such as after a lost answer
            used = db.execute("SELECT COALESCE(SUM(bytes), 0) FROM report").fetchone()[0]
            if used + size > self.max_bytes:
                raise Rejected("the collector is full", 507)
            while True:
                code = "".join(secrets.choice(CODE_ALPHABET) for _ in range(5))
                folder = self.root / "reports" / code
                try:
                    folder.mkdir(mode=0o700)
                    break
                except FileExistsError:
                    continue
            try:
                for name, data in files.items():
                    (folder / name).write_bytes(data)
                row = {**summary, "code": code, "received": int(time.time()), "digest": digest, "bytes": size}
                db.execute(f"INSERT INTO report ({', '.join(row)}) VALUES ({', '.join('?' * len(row))})", tuple(row.values()))
            except BaseException:
                shutil.rmtree(folder, ignore_errors=True)
                raise
        return code

    def delete(self, codes: list[str]) -> None:
        with self.lock, closing(self.connect()) as db, db:
            for code in codes:
                if db.execute("DELETE FROM report WHERE code = ?", (code,)).rowcount:
                    shutil.rmtree(self.root / "reports" / code, ignore_errors=True)

    def expire(self) -> int:
        cutoff = int(time.time()) - self.keep_days * 86400
        old = [row["code"] for row in self.query("SELECT code FROM report WHERE received < ?", cutoff)]
        self.delete(old)
        return len(old)

    def query(self, sql: str, *args) -> list[sqlite3.Row]:
        with closing(self.connect()) as db:
            return db.execute(sql, args).fetchall()


class RateLimit:
    """Counts per address, in memory only: addresses are never written down."""

    def __init__(self, count: int, seconds: float):
        self.count = count
        self.seconds = seconds
        self.seen: dict[str, deque] = defaultdict(deque)
        self.lock = threading.Lock()

    def allow(self, who: str) -> bool:
        now = time.monotonic()
        with self.lock:
            if len(self.seen) > 10_000:
                self.seen = defaultdict(deque, {k: v for k, v in self.seen.items() if v and now - v[-1] < self.seconds})
            times = self.seen[who]
            while times and now - times[0] >= self.seconds:
                times.popleft()
            if len(times) >= self.count:
                return False
            times.append(now)
            return True


# ---- HTTP ----


class Handler(BaseHTTPRequestHandler):
    server_version = "collector"
    sys_version = ""
    timeout = 20  # a client that stalls is dropped

    def log_message(self, *_):
        pass  # the default logs every sender's address

    def reply(self, status: int, body: bytes, kind: str, headers: dict[str, str] | None = None):
        self.send_response(status)
        for key, value in {
            "Content-Type": kind,
            "Content-Length": str(len(body)),
            "Cache-Control": "no-store",
            "X-Content-Type-Options": "nosniff",
            "Content-Security-Policy": "default-src 'none'; style-src 'unsafe-inline'; frame-ancestors 'none'",
            "Referrer-Policy": "no-referrer",
            "Connection": "close",
            **(headers or {}),
        }.items():
            self.send_header(key, value)
        self.end_headers()
        self.close_connection = True
        if self.command != "HEAD":
            self.wfile.write(body)

    def reply_json(self, status: int, **fields):
        self.reply(status, json.dumps(fields).encode(), "application/json")


class PublicHandler(Handler):
    def who(self) -> str:
        if self.server.trust_proxy:
            # The proxy appends the address it saw, so only the last one can be believed.
            forwarded = self.headers.get("X-Forwarded-For", "").rpartition(",")[2].strip()
            if forwarded:
                return forwarded[:64]
        return self.client_address[0]

    def do_GET(self):
        if self.path == "/health":
            return self.reply_json(200, ok=True)
        return self.reply_json(404, error="nothing here")

    def do_POST(self):
        if self.path != "/v1/crash":
            return self.reply_json(404, error="nothing here")
        if not self.server.busy.acquire(blocking=False):
            return self.reply_json(503, error="busy, try again later")
        try:
            code = self.take()
        except Rejected as why:
            print(f"rejected ({why.status}): {why}", flush=True)
            return self.reply_json(why.status, error=str(why))
        except TimeoutError:
            self.close_connection = True
            return None
        except Exception as error:  # a bug here must not show the sender a trace
            print(f"failed: {error!r}", file=sys.stderr, flush=True)
            return self.reply_json(500, error="the collector failed")
        finally:
            self.server.busy.release()
        print(f"stored {code}", flush=True)
        return self.reply_json(201, code=code)

    def take(self) -> str:
        length = self.headers.get("Content-Length", "")
        if not re.fullmatch(r"\d{1,10}", length) or self.headers.get("Transfer-Encoding"):
            raise Rejected("a length is needed", 411)
        if int(length) > MAX_BODY:
            raise Rejected("too large", 413)
        if not self.server.rate.allow(self.who()):
            raise Rejected("too many reports, try again later", 429)
        body = self.rfile.read(int(length))
        if len(body) != int(length):
            raise Rejected("cut short")
        files, summary = check_upload(body)
        return self.server.store.add(body, files, summary)


STYLE = """body{font:15px system-ui;margin:2em;background:#17130d;color:#eadfca}a{color:#e8b85a}
table{border-collapse:collapse;width:100%}td,th{padding:.45em .7em;border-bottom:1px solid #3d3323;text-align:left;vertical-align:top}
pre{white-space:pre-wrap;background:#0e0b07;padding:1em}"""


def page(title: str, body: str) -> bytes:
    return (
        f"<!doctype html><html lang=en><meta charset=utf-8><meta name=viewport content='width=device-width'>"
        f"<title>{html.escape(title)}</title><style>{STYLE}</style><h1>{html.escape(title)}</h1>{body}"
    ).encode("utf-8", "replace")


def table(head: list[str], rows: list[list[str]]) -> str:
    """Cells are HTML already: escape on the way in."""
    return (
        "<table><tr>" + "".join(f"<th>{h}" for h in head) + "".join("<tr>" + "".join(f"<td>{c}" for c in row) for row in rows) + "</table>"
    )


def day(seconds: int) -> str:
    return time.strftime("%Y-%m-%d %H:%M", time.gmtime(seconds))


class AdminHandler(Handler):
    def allowed(self) -> bool:
        scheme, _, given = self.headers.get("Authorization", "").partition(" ")
        try:
            password = base64.b64decode(given, validate=True).partition(b":")[2] if scheme == "Basic" else b""
        except (binascii.Error, ValueError):
            password = b""
        if password and hmac.compare_digest(password, self.server.password):
            return True
        if password:
            time.sleep(1)
        return False

    def do_GET(self):
        if not self.allowed():
            return self.reply(401, b"password needed", "text/plain", {"WWW-Authenticate": 'Basic realm="crash reports", charset="UTF-8"'})
        store, e = self.server.store, html.escape
        if self.path == "/":
            groups = store.query(
                "SELECT signature, title, COUNT(*) n, MIN(build) low, MAX(build) high, MAX(received) last FROM report"
                " GROUP BY signature ORDER BY n DESC, last DESC LIMIT 500"
            )
            rows = [
                [str(g["n"]), f"<a href='/group/{e(g['signature'])}'>{e(g['title'])}</a>", f"{g['low']} to {g['high']}", day(g["last"])]
                for g in groups
            ]
            return self.reply(200, page("Crash reports", table(["Reports", "Crash", "Builds", "Latest (UTC)"], rows)), "text/html; charset=utf-8")
        if match := re.fullmatch(r"/group/([0-9a-f]{16})", self.path):
            reports = store.query("SELECT * FROM report WHERE signature = ? ORDER BY received DESC LIMIT 500", match[1])
            if reports:
                rows = [
                    [f"<a href='/report/{r['code']}'>{r['code']}</a>", str(r["build"]), e(r["place"]), e(f"{r['device']} / {r['android']}"),
                     str(r["saves"]), day(r["received"])]
                    for r in reports
                ]
                body = "<p><a href='/'>All crashes</a></p>" + table(["Code", "Build", "Where", "Device", "Saves", "Received (UTC)"], rows)
                return self.reply(200, page(reports[0]["title"], body), "text/html; charset=utf-8")
        if match := re.fullmatch(rf"/report/([{CODE_ALPHABET}]{{5}})(?:/([a-z.]+))?", self.path):
            code, name = match[1], match[2]
            found = store.query("SELECT * FROM report WHERE code = ?", code)
            folder = store.root / "reports" / code
            if found and name is None:
                report = folder / "report.txt"
                text = report.read_text("utf-8") if report.is_file() else "No report.txt: only Android's reason is known."
                links = " ".join(f"<a href='/report/{code}/{n}'>{n}</a>" for n in LIMITS if (folder / n).is_file())
                body = (
                    f"<p><a href='/group/{found[0]['signature']}'>Same crash</a></p><p>Build {found[0]['build']}. Android: {e(found[0]['exit'] or '-')}</p>"
                    f"<p>{links}</p><pre>{e(text)}</pre>"
                )
                return self.reply(200, page(f"Report {code}", body), "text/html; charset=utf-8")
            if found and name in LIMITS and (folder / name).is_file():
                return self.reply(200, (folder / name).read_bytes(), "text/plain; charset=utf-8",
                                  {"Content-Disposition": f'attachment; filename="{code}-{name}"'})
        return self.reply(404, b"nothing here", "text/plain")


class Server(ThreadingHTTPServer):
    daemon_threads = True

    def handle_error(self, request, client_address):
        pass  # dropped connections; the default prints the address


def public_server(store: Store, host: str, port: int, per_hour: int = 12, trust_proxy: bool = False) -> Server:
    server = Server((host, port), PublicHandler)
    server.store, server.trust_proxy = store, trust_proxy
    server.rate = RateLimit(per_hour, 3600)
    server.busy = threading.BoundedSemaphore(MAX_BUSY)
    return server


def admin_server(store: Store, host: str, port: int, password: str) -> Server:
    server = Server((host, port), AdminHandler)
    server.store, server.password = store, password.encode()
    return server


def main() -> int:
    env = os.environ.get
    os.umask(0o077)
    store = Store(Path(env("CRASH_DATA", "data")), int(env("CRASH_MAX_MB", "2048")) * MIB, int(env("CRASH_KEEP_DAYS", "90")))
    if len(sys.argv) > 2 and sys.argv[1] == "delete":
        store.delete(sys.argv[2:])
        return 0
    if len(sys.argv) > 1:
        print("usage: collector.py [delete CODE ...]", file=sys.stderr)
        return 2
    password = env("CRASH_ADMIN_PASSWORD", "")
    if len(password) < 12:
        print("set CRASH_ADMIN_PASSWORD to at least 12 characters", file=sys.stderr)
        return 2
    public = public_server(store, env("CRASH_HOST", "127.0.0.1"), int(env("CRASH_PORT", "18070")), int(env("CRASH_PER_HOUR", "12")), env("CRASH_TRUST_PROXY") == "1")
    admin = admin_server(store, env("CRASH_ADMIN_HOST", "127.0.0.1"), int(env("CRASH_ADMIN_PORT", "18071")), password)
    for server in (public, admin):
        threading.Thread(target=server.serve_forever, daemon=True).start()
        print("listening on http://{}:{}".format(*server.server_address), flush=True)
    try:
        while True:
            store.expire()
            time.sleep(3600)
    except KeyboardInterrupt:
        return 0


if __name__ == "__main__":
    sys.exit(main())
