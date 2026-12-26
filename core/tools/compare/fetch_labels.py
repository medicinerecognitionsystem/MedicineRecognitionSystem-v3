"""
Saves real openFDA labels for rules.py: 50 in each file.

    python tools/compare/fetch_labels.py <folder> [files]
"""

import gzip
import sys
import urllib.request
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

folder = Path(sys.argv[1])
folder.mkdir(parents=True, exist_ok=True)


def fetch(number):
    kind = ("contraindications", "do_not_use")[number % 2]
    target = folder / f"{number:02}.json"
    if target.exists():
        return f"{target.name} is there"
    url = (f"https://api.fda.gov/drug/label.json?search=_exists_:{kind}+AND+_exists_:openfda.generic_name"
           f"&limit=50&skip={number * 700}")
    try:
        with urllib.request.urlopen(urllib.request.Request(url, headers={"Accept-Encoding": "gzip"}), timeout=300) as answer:
            body = answer.read()
    except OSError as error:
        return f"{target.name} failed: {error}"
    target.write_bytes(gzip.decompress(body) if body[:2] == b"\x1f\x8b" else body)
    return f"{target.name} {target.stat().st_size}"


with ThreadPoolExecutor(4) as pool:
    for line in pool.map(fetch, range(int(sys.argv[2]) if len(sys.argv) > 2 else 16)):
        print(line, flush=True)
