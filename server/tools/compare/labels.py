"""
Stands in for RxNav and openFDA: answers from a folder of saved replies.

    python labels.py <folder>             # serve on http://127.0.0.1:9000
    python labels.py <folder> --record    # also fetch what is missing, once each

http://127.0.0.1:9000/api.fda.gov/drug/... stands for https://api.fda.gov/drug/...
Without --record, a question that was never saved is answered with 599, so that
it is noticed.
"""

import argparse
import hashlib
import json
import sys
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
from gzip import decompress
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

parser = argparse.ArgumentParser()
parser.add_argument("folder", type=Path)
parser.add_argument("--record", action="store_true")
parser.add_argument("--port", type=int, default=9000)
arguments = parser.parse_args()
arguments.folder.mkdir(parents=True, exist_ok=True)
at_most = threading.Semaphore(3)  # be gentle


def fetch(address):
    with at_most:
        time.sleep(0.5)
        request = urllib.request.Request("https:/" + address.replace('"', "%22").replace(" ", "%20"),
                                         headers={"Accept": "application/json", "Accept-Encoding": "gzip"})
        try:
            with urllib.request.urlopen(request, timeout=60) as reply:
                status, body = reply.status, reply.read()
        except urllib.error.HTTPError as error:
            status, body = error.code, error.read()
    if status not in (200, 404):
        raise OSError(f"status {status}")
    return {"status": status, "body": (decompress(body) if body[:2] == b"\x1f\x8b" else body).decode()}


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def do_GET(self):
        address = urllib.parse.unquote_plus(self.path)  # v2 and v3 write the quotes differently
        file = arguments.folder / (hashlib.sha256(address.encode()).hexdigest()[:24] + ".json")
        if file.exists():
            saved = json.loads(file.read_text("utf-8"))
        elif arguments.record:
            try:
                saved = {"address": address, **fetch(address)}
            except OSError as error:
                print("failed", address, error, flush=True)
                saved = {"status": 503, "body": ""}
            else:
                file.write_text(json.dumps(saved), "utf-8")
        else:
            print("never saved:", address, flush=True)
            saved = {"status": 599, "body": ""}
        body = saved["body"].encode()
        self.send_response(saved["status"])
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *_):
        pass


class Server(ThreadingHTTPServer):
    def handle_error(self, *_):
        pass  # a server under test was stopped with its connection open


print("ready", flush=True)
try:
    Server(("127.0.0.1", arguments.port), Handler).serve_forever()
except KeyboardInterrupt:
    sys.exit()
