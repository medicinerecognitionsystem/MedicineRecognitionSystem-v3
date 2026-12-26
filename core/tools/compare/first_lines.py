"""
Reads the comparison photos with the tallest lines first, at full size and with the
longest side shrunk to 1000 pixels as the app does it. Scores the first and the full
result with v2's rules, and lists every name that the full result takes back and
every answer that differs from reading in one step.

    python tools/compare/first_lines.py --v2 <v2> --save results.json [--lines 12]
    python tools/compare/first_lines.py --v2 <v2> --saved results.json
"""

import csv
import json
import statistics
from collections import Counter

import common

arguments = common.parser(__doc__)
arguments.add_argument("--save", type=common.Path)
arguments.add_argument("--saved", type=common.Path, help="score this earlier result instead of reading again")
arguments.add_argument("--lines", type=int, default=12)
arguments.add_argument("--threads", type=int, default=0)
arguments = arguments.parse_args()
for option in ("save", "saved"):
    if getattr(arguments, option):
        setattr(arguments, option, getattr(arguments, option).resolve())
tool = arguments.tool.resolve()
v2 = common.use_v2(arguments.v2)

import logging  # noqa: E402

logging.disable(logging.CRITICAL)
from benchmark import score as rules  # noqa: E402
from utils.helper.medicine_matcher import MedicineMatcher  # noqa: E402

LONGEST = 1000
labels = rules.load_labels()
with open(v2 / "dataset/labels.csv", encoding="utf-8", newline="") as file:
    names = [r["photo"] for r in csv.DictReader(file) if r["group"] in ("english", "test", "foil", "pack")]


def shrunk(name, folder):
    """The photo as the app gives it to the core, or None if it is small already.
    INTER_AREA averages areas, as the app's Shrink.kt does."""
    import cv2
    import numpy
    from PIL import Image, ImageOps

    image = numpy.array(ImageOps.exif_transpose(Image.open(v2 / "dataset/photos" / name)).convert("RGB"))
    height, width = image.shape[:2]
    longest = max(width, height)
    if longest <= LONGEST:
        return None
    size = tuple(max(1, int(side * LONGEST / longest + 0.5)) for side in (width, height))
    path = folder / f"{name}.png"
    Image.fromarray(cv2.resize(image, size, interpolation=cv2.INTER_AREA)).save(path)
    return path


if arguments.saved:
    results = json.loads(arguments.saved.read_text("utf-8"))
else:
    here = common.Path(".").resolve()  # the empty folder
    photos = {str(v2 / "dataset/photos" / name): ("full", name) for name in names}
    for name in names:
        if path := shrunk(name, here):
            photos[str(path)] = ("1000", name)
    (here / "photos.txt").write_text("\n".join(photos) + "\n", "utf-8")
    output = common.run_tool(tool, "steps", here / "photos.txt", arguments.lines, arguments.threads,
                             stdout=common.subprocess.PIPE).stdout.decode()
    results = {"full": {}, "1000": {}}
    for line in output.splitlines():
        result = json.loads(line)
        size, name = photos[result.pop("photo")]
        results[size][name] = result
    assert sum(map(len, results.values())) == len(photos)
    if arguments.save:
        arguments.save.write_text(json.dumps(results, ensure_ascii=False), "utf-8")

data = v2 / "MRS/database"
matcher = MedicineMatcher([data / "ingredients.txt", data / "ingredients_extra.txt"], [data / "brands_nepal.csv"])


def verdict(name, scan):
    return rules.outcome(labels[name], {m["name"].lower() for m in scan["medicines"]}, bool(scan["uncertain"]))


def answer(scan):
    return [(m["name"], m["confidence"], m["matchedBy"]) for m in scan["medicines"]], scan["uncertain"]


def height(line):
    """Of the letters, also in a line that runs up or down."""
    a, b, _, d = line["corners"]
    wide, high = (((a[0] - p[0]) ** 2 + (a[1] - p[1]) ** 2) ** 0.5 for p in (b, d))
    return wide if high / max(wide, 1) >= 1.5 else high


def simulated(name, scan, count):
    """The verdict on the tallest lines of a full reading."""
    lines = scan["lines"]
    chosen = set(sorted(range(len(lines)), key=lambda i: -height(lines[i]))[:count])
    text = {"lines": [[line["text"], line["score"]] for i, line in enumerate(lines) if i in chosen]}
    reading = matcher.read(rules.lines_of(text))
    return rules.outcome(labels[name], {m.name for m in reading.matches}, bool(reading.uncertain))


def table(title, scans):
    outcomes = Counter(verdict(n, s) for n, s in scans.items())
    print(f"| {title} | " + " | ".join(str(outcomes[o]) for o in rules.OUTCOMES) + " |")


for size in ("full", "1000"):
    # Photos that are small already are read the same way at both sizes.
    everything = results["full"] | results[size]
    for groups in (("english", "test"), ("foil", "pack")):
        chosen = {n: everything[n] for n in names if labels[n]["group"] in groups}
        print(f"\n## {'+'.join(groups)}, {len(chosen)} photos, size {size} "
              f"({sum(n in results['1000'] for n in chosen)} are over {LONGEST} pixels)")
        print("| result | " + " | ".join(rules.OUTCOMES) + " |")
        for step in ("one", "first", "full"):
            table({"one": "one step", "first": "first", "full": "full, in two steps"}[step],
                  {n: r[step] for n, r in chosen.items()})
        early = {n: r for n, r in chosen.items() if r["more"] and r["first"]["status"] == "found"}
        print(f"in two steps: {sum(r['more'] for r in chosen.values())} photos; a name shown early: {len(early)}")
        for count in (6, 12, 18):
            print(f"simulated, {count} lines:", dict(Counter(simulated(n, r["one"], count) for n, r in chosen.items())))

        wrong = [n for n, r in early.items() if verdict(n, r["first"]) == "wrong"]
        print("WRONG MEDICINE SHOWN EARLY:", wrong or "none")
        kinds = Counter()
        for n, r in early.items():
            before = {m["name"]: m for m in r["first"]["medicines"]}
            after = {m["name"]: m for m in r["full"]["medicines"]}
            changes = []
            if gone := before.keys() - after.keys():
                changes.append(f"NAME GONE {sorted(gone)}")
            if added := after.keys() - before.keys():
                changes.append(f"added {sorted(added)}")
            if r["full"]["uncertain"] != r["first"]["uncertain"]:
                changes.append(f"uncertain {r['first']['uncertain']} -> {r['full']['uncertain']}")
            kinds.update(c.split(" ")[0] for c in changes)
            if changes:
                print(f"  {n} ({verdict(n, r['first'])} -> {verdict(n, r['full'])}): " + "; ".join(changes))
        print("names that changed:", dict(kinds) or "none")

        different = text = 0
        for n, r in chosen.items():
            one, full = ([line["text"] for line in r[k]["lines"]] for k in ("one", "full"))
            text += one != full
            if answer(r["one"]) != answer(r["full"]):
                different += 1
                print(f"  ANSWER DIFFERS from one step, {n}: {answer(r['one'])} -> {answer(r['full'])}")
                print("     only one step", [t for t in one if t not in full], "only two", [t for t in full if t not in one])
        print(f"answers that differ from one step: {different}; photos with other text: {text}; "
              f"without a second step but not identical: {sum(not r['more'] and r['one'] != r['full'] for r in chosen.values())}")

print("\n## Rough seconds, medians")
for title, part in (("up to 1000 pixels", {n: r for n, r in results["full"].items() if n not in results["1000"]}),
                    ("over 1000, full size", {n: results["full"][n] for n in results["1000"]}),
                    ("over 1000, shrunk", results["1000"])):
    for more in (True, False):
        chosen = [r for r in part.values() if r["more"] == more]
        if chosen:
            one, first, full = (statistics.median(r[f"{k}_seconds"] for r in chosen) for k in ("one", "first", "full"))
            print(f"{title}, {'two steps' if more else 'one step'}: {len(chosen)} photos, "
                  f"one step {one:.2f}, first {first:.2f}, full {full:.2f}")
