"""
The tiny model for the rest of the lines ("A mix of models" in README.md), with the
app's steps: the photo shrunk to 1000 pixels, the 12 tallest lines first, then the
rest, and the full size only if nothing was found. A, all small, comes from a saved
result of first_lines.py. "score" also takes the saved results of the rejected mixes
B, C and D (<mix>-<groups>.json), which this can no longer read again.

    python tools/compare/mixed.py --v2 <v2> --small first.json --folder <results> read english test
    python tools/compare/mixed.py --v2 <v2> --small first.json --folder <results> score english test
    python tools/compare/mixed.py --v2 <v2> --small first.json --folder <results> time

Needs the tiny model: cmake -DTINY_MODEL=ON -DPLATFORM=... -P deps/build.cmake
"""

import csv
import json
import statistics
from collections import Counter

import common

MIXES = ("A", "B", "C", "D", "mixed")
LONGEST = 1000

arguments = common.parser(__doc__)
arguments.add_argument("--small", type=common.Path, required=True)
arguments.add_argument("--folder", type=common.Path, required=True)
arguments.add_argument("--threads", type=int, default=0)
arguments.add_argument("what", choices=["read", "score", "time"])
arguments.add_argument("which", nargs="*", help="groups")
arguments = arguments.parse_args()
small, folder, tool = arguments.small.resolve(), arguments.folder.resolve(), arguments.tool.resolve()
v2 = common.use_v2(arguments.v2)

import logging  # noqa: E402

logging.disable(logging.CRITICAL)
from benchmark import score as rules  # noqa: E402

labels = rules.load_labels()
with open(v2 / "dataset/labels.csv", encoding="utf-8", newline="") as file:
    order = [row["photo"] for row in csv.DictReader(file)]
saved = json.loads(small.read_text("utf-8"))
large = saved["1000"].keys()


def path_of(name):
    """The photo as the app gives it to the core."""
    if name not in large:
        return v2 / "dataset/photos" / name
    path = folder / "photos" / f"{name}.png"
    if not path.exists():
        import cv2
        import numpy
        from PIL import Image, ImageOps

        image = numpy.array(ImageOps.exif_transpose(Image.open(v2 / "dataset/photos" / name)).convert("RGB"))
        height, width = image.shape[:2]
        size = tuple(max(1, int(side * LONGEST / max(width, height) + 0.5)) for side in (width, height))
        path.parent.mkdir(parents=True, exist_ok=True)
        Image.fromarray(cv2.resize(image, size, interpolation=cv2.INTER_AREA)).save(path)
    return path


def run(photos, threads):
    chosen = common.Path("photos.txt").resolve()  # in the empty folder
    chosen.write_text("\n".join(map(str, photos)) + "\n", "utf-8")
    output = common.run_tool(tool, "mixed", chosen, threads, stdout=common.subprocess.PIPE).stdout.decode()
    results = list(map(json.loads, output.splitlines()))
    assert len(results) == len(photos)
    return results


def read(groups):
    names = [n for n in order if labels[n]["group"] in groups]
    first = dict(zip(names, run([path_of(n) for n in names], arguments.threads)))
    again = [n for n in names if first[n]["full"]["status"] == "nothing" and n in large]
    second = dict(zip(again, run([v2 / "dataset/photos" / n for n in again], arguments.threads))) if again else {}
    (folder / f"mixed-{'-'.join(groups)}.json").write_text(
        json.dumps({"1000": first, "full": second}, ensure_ascii=False), "utf-8")


def early_and_final(first, second):
    """What the app would show early (or None), and in the end."""
    tries = [first] + ([second] if second else [])
    early = next((t["first"] for t in tries if t["more"] and t["first"]["status"] == "found"), None)
    return early, tries[-1]["full"], next((t["first"] for t in tries if t["first"]["status"] == "found"), tries[-1]["first"])


def results_of(mix, groups):
    names = [n for n in order if labels[n]["group"] in groups]
    if mix == "A":
        def pair(n):
            first = saved["1000"].get(n, saved["full"][n])
            return first, saved["full"][n] if n in large and first["full"]["status"] == "nothing" else None
    else:
        data = json.loads((folder / f"{mix}-{'-'.join(groups)}.json").read_text("utf-8"))

        def pair(n):
            return data["1000"][n], data["full"].get(n)
    return {n: early_and_final(*pair(n)) for n in names}


def verdict(name, scan):
    return rules.outcome(labels[name], {m["name"].lower() for m in scan["medicines"]}, bool(scan["uncertain"]))


def names_in(scan):
    return sorted(m["name"] for m in scan["medicines"])


def score(groups):
    mixes = [m for m in MIXES if m == "A" or (folder / f"{m}-{'-'.join(groups)}.json").exists()]
    results = {m: results_of(m, groups) for m in mixes}
    print(f"## {'+'.join(groups)}, {len(results['A'])} photos")
    print("| mix | result | " + " | ".join(rules.OUTCOMES) + " |")
    for mix in mixes:
        for title, part in (("first", 2), ("final", 1)):
            c = Counter(verdict(n, r[part]) for n, r in results[mix].items())
            print(f"| {mix} | {title} | " + " | ".join(str(c[o]) for o in rules.OUTCOMES) + " |")
    for mix in mixes:
        print(f"\n### {mix}")
        shown = {n: r for n, r in results[mix].items() if r[0]}
        print(f"names shown early: {len(shown)}; wrong early:", [n for n, r in shown.items() if verdict(n, r[0]) == "wrong"] or "none")
        for n, (early, final, _) in shown.items():
            if gone := set(names_in(early)) - set(names_in(final)):
                print(f"  TAKEN BACK {n}: {sorted(gone)} -> {names_in(final)} {final['uncertain'] or ''}")
        added = {n: sorted(set(names_in(f)) - set(names_in(e))) for n, (e, f, _) in shown.items()}
        print("  added later:", {n: a for n, a in added.items() if a})
        if mix == "A":
            continue
        for n, (_, final, _) in results[mix].items():
            old = results["A"][n][1]
            if (names_in(old), old["uncertain"]) != (names_in(final), final["uncertain"]):
                print(f"  {n}: {verdict(n, old)} -> {verdict(n, final)} | {names_in(old)} {old['uncertain'] or ''} -> "
                      f"{names_in(final)} {final['uncertain'] or ''}")
                printed = {m["printedAs"] for s in (old, final) for m in s["medicines"]}
                near = [l["text"] for l in old["lines"] if any(p.split()[0] in l["text"].lower() for p in printed)]
                print("       A read ", near[:5])
                boxes = [l["corners"] for l in old["lines"] if l["text"] in near[:5]]
                print("       now    ", [l["text"] for l in final["lines"] if any(
                    abs(l["corners"][0][1] - b[0][1]) < 15 and l["corners"][0][0] < b[1][0] and b[0][0] < l["corners"][1][0]
                    for b in boxes)][:8])


def time():
    names = [n for n in order if n in large and labels[n]["group"] in ("english", "test")]
    print(f"{len(names)} photos over {LONGEST} pixels, shrunk; median seconds (and the sum)")
    print("| finding lines | first 12 | the rest | together | lines found |")
    r = run([path_of(n) for n in names], 0)
    (folder / "time-mixed.json").write_text(json.dumps(dict(zip(names, r)), ensure_ascii=False), "utf-8")
    parts = [[x["find_seconds"] for x in r], [x["first_seconds"] - x["find_seconds"] for x in r],
             [x["rest_seconds"] for x in r], [x["first_seconds"] + x["rest_seconds"] for x in r]]
    print("| " + " | ".join(f"{statistics.median(p):.2f} ({sum(p):.0f})" for p in parts)
          + f" | {sum(x['found'] for x in r)} |")


folder.mkdir(parents=True, exist_ok=True)
if arguments.what == "read":
    read(arguments.which)
elif arguments.what == "score":
    score(arguments.which)
else:
    time()
