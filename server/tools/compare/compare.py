"""
Compares a running v3 server with a running v2 server, over HTTP.

    <v2>/.venv/Scripts/python compare.py --v2 <v2> photos [--part 1/2] --save results.json
    <v2>/.venv/Scripts/python compare.py --v2 <v2> report results.json ...
    <v2>/.venv/Scripts/python compare.py --v2 <v2> uploads     # bad and odd uploads
    <v2>/.venv/Scripts/python compare.py --v2 <v2> together    # several at once
    <v2>/.venv/Scripts/python compare.py --v2 <v2> down        # when openFDA cannot be reached

The servers are on ports 8002 (v2) and 8003 (v3); see README.md for starting them.
"""

import argparse
import http.client
import json
import struct
import sys
import time
import zlib
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

parser = argparse.ArgumentParser()
parser.add_argument("--v2", type=Path, required=True)
parser.add_argument("what", choices=["photos", "report", "uploads", "together", "down"])
parser.add_argument("files", nargs="*", type=Path)
parser.add_argument("--part", default="1/1")
parser.add_argument("--save", type=Path)
arguments = parser.parse_args()
v2 = arguments.v2.resolve()
files = [file.resolve() for file in arguments.files]
sys.stdout.reconfigure(encoding="utf-8")
PORTS = {"v2": 8002, "v3": 8003}
PHOTOS = v2 / "dataset/photos"


def send(who, body, content_type="multipart/form-data; boundary=XyZ", method="POST", path="/api/upload", chunked=False):
    connection = http.client.HTTPConnection("127.0.0.1", PORTS[who], timeout=120)
    headers = {"Content-Type": content_type} if content_type else {}
    if chunked:
        parts = (body[i:i + 65536] for i in range(0, len(body), 65536))
        connection.request(method, path, parts, headers, encode_chunked=True)
    else:
        connection.request(method, path, body, headers)
    reply = connection.getresponse()
    text = reply.read().decode("utf-8", "replace")
    connection.close()
    try:
        return reply.status, json.loads(text)
    except ValueError:
        return reply.status, text


def form(name, contents, field="photo", disposition=None):
    disposition = disposition or f'form-data; name="{field}"; filename="{name}"'
    return (f"--XyZ\r\nContent-Disposition: {disposition}\r\nContent-Type: image/jpeg\r\n\r\n".encode()
            + contents + b"\r\n--XyZ--\r\n")


def photo(name):
    return form(name, (PHOTOS / name).read_bytes())


def white_png(width, height):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    rows = (b"\0" + b"\xff" * width * 3) * height
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def photos():
    part, parts = map(int, arguments.part.split("/"))
    results = {}
    for name in names()[part - 1::parts]:
        results[name] = {who: send(who, photo(name)) for who in PORTS}
    arguments.save.write_text(json.dumps(results, ensure_ascii=False), "utf-8")


def names():
    import csv
    with open(v2 / "dataset/labels.csv", encoding="utf-8", newline="") as file:
        return [row["photo"] for row in csv.DictReader(file) if row["group"] in ("english", "test")]


def report():
    """Scores both with v2's own rules, next to v2's saved text."""
    import os
    import tempfile
    sys.path.insert(0, str(v2))
    sys.dont_write_bytecode = True
    empty = tempfile.TemporaryDirectory()  # v2 makes a database where it is started
    os.chdir(empty.name)
    import logging
    logging.disable(logging.CRITICAL)
    from benchmark import score as rules
    from utils.helper.medicine_matcher import MedicineMatcher
    data = v2 / "MRS/database"
    matcher = MedicineMatcher([data / "ingredients.txt", data / "ingredients_extra.txt"], [data / "brands_nepal.csv"])
    saved = json.loads((v2 / "benchmark/ocr/rapidocr.json").read_text("utf-8"))
    labels = rules.load_labels()

    results = {}
    for file in files:
        results.update(json.loads(file.read_text("utf-8")))
    assert sorted(results) == sorted(names()) and len(results) == 143

    outcomes = {"v2, saved": Counter(), "v2, running": Counter(), "v3, running": Counter()}
    different, not_saved, statuses = [], [], Counter()
    for name, replies in results.items():
        reading = matcher.read(rules.lines_of(saved[name]))
        old = [[m.name.title(), round(m.confidence), m.matched_by, m.printed_as] for m in reading.matches]
        outcomes["v2, saved"][rules.outcome(labels[name], {m.name for m in reading.matches}, bool(reading.uncertain))] += 1
        for who, (status, answer) in replies.items():
            found = answer.get("medicines", [])
            outcomes[f"{who}, running"][rules.outcome(labels[name], {m["name"].lower() for m in found}, status == 409)] += 1
            statuses[who, status] += 1
            statuses.update((who, m["labelStatus"]) for m in found)
        new = [[m["name"], m["confidence"], m["matchedBy"], m["printedAs"]]
               for m in replies["v3"][1].get("medicines", [])]
        if old != new:
            not_saved.append((name, old, new))
        if replies["v2"] != replies["v3"]:
            different.append((name, replies))
    print("| | " + " | ".join(rules.OUTCOMES) + " |")
    for who, counts in outcomes.items():
        print(f"| {who} | " + " | ".join(str(counts[o]) for o in rules.OUTCOMES) + " |")
    print(dict(statuses))
    print(len(not_saved), "photos whose medicines differ from v2's saved result", *not_saved, sep="\n  ")
    os.chdir(v2)
    print(len(different), "photos whose whole answer differs from the running v2's", *different, sep="\n  ")


def uploads():
    jpeg = (PHOTOS / names()[0]).read_bytes()
    png = white_png(60, 40)
    big = png + b"\0" * (10 * 1024 * 1024)
    cases = {
        "white picture": form("white.png", png),
        "no text, large": form("white.png", white_png(900, 900)),
        "5 x 3000 strip": form("strip.png", white_png(3000, 5)),
        "empty file": form("a.png", b""),
        "empty name and file": form("", b""),
        "empty name": form("", png),
        "text as .txt": form("notes.txt", b"this is not an image"),
        "script as .png": form("shell.png", b"<?php system($_GET['c']); ?>"),
        "png as .php": form("shell.php", png),
        "png as .webp": form("a.webp", png),
        "png as .PNG": form("a.PNG", png),
        "no extension": form("photo", png),
        "name ends in a dot": form("photo.", png),
        "folders in the name": form("../../x.png", png),
        "Windows path": form("C:\\photos\\x.png", png),
        "folder with a dot": form("x.png/y", png),
        "semicolon in the name": form("box; front.png", png),
        "quote in the name": form("a%22b.png", png),
        "escaped quote in the name": form('a\\"b.png', png),
        "unicode name": form("औषधि.png", png),
        "heic": form("a.heic", b"\0\0\0\x18ftypheic" + b"\0" * 50),
        "gif": form("a.gif", b"GIF89a" + b"\0" * 50),
        "cut-off jpeg": form("a.jpg", jpeg[:3000]),
        "only the start of a jpeg": form("a.jpg", jpeg[:3]),
        "over 10 MB": form("a.png", big),
        "other field": form("a.png", png, field="image"),
        "text field called photo": form("", png, disposition='form-data; name="photo"'),
        "nothing": b"--XyZ--\r\n",
        "cut-off form": form("a.png", png)[:100],
        "not a form": b"hello",
    }
    for case, body in cases.items():
        show(case, {who: send(who, body) for who in PORTS})
    show("chunked", {who: send(who, form("a.png", png), chunked=True) for who in PORTS})
    show("chunked, over 10 MB", {who: send(who, form("a.png", big), chunked=True) for who in PORTS})
    show("json", {who: send(who, b"{}", "application/json") for who in PORTS})
    show("no type", {who: send(who, b"", "") for who in PORTS})
    show("GET /api/upload", {who: send(who, None, "", "GET") for who in PORTS})
    show("GET /nowhere", {who: send(who, None, "", "GET", "/nowhere") for who in PORTS})
    show("the server goes on", {who: send(who, photo("english_000.jpg"))[0] for who in PORTS})


def show(case, replies):
    same = replies["v2"] == replies["v3"]
    print(f"{'same     ' if same else 'DIFFERENT'} {case}: {replies['v3'] if same else replies}")


def together():
    """Eight people at once, with photos the servers have not seen yet; then each alone."""
    bodies = [photo(f"english_{i:03}.jpg") for i in range(8)]
    for who in PORTS:
        send(who, photo("english_008.jpg"))  # v2 loads its models now
        started = time.perf_counter()
        with ThreadPoolExecutor(9) as pool:
            replies = [pool.submit(send, who, body) for body in bodies]
            time.sleep(0.3)
            asked = time.perf_counter()
            page = pool.submit(send, who, None, "", "GET", "/").result()[0]
            page_seconds = time.perf_counter() - asked
            replies = [reply.result() for reply in replies]
        seconds = time.perf_counter() - started
        same = sum(reply == send(who, body) for reply, body in zip(replies, bodies))
        print(f"{who}: 8 at once in {seconds:.1f} s, {same} of 8 the same as alone, "
              f"page {page} after {page_seconds:.3f} s meanwhile, statuses {sorted(r[0] for r in replies)}")


def down():
    for name in ("english_000.jpg", "test_01.jpg"):
        for turn in ("first", "again"):
            replies, seconds = {}, {}
            for who in PORTS:
                started = time.perf_counter()
                replies[who] = send(who, photo(name))
                seconds[who] = round(time.perf_counter() - started, 1)
            show(f"{name} {turn} {seconds}", replies)


globals()[arguments.what]()
