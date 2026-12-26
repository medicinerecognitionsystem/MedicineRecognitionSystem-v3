"""
Runs the core on the 143 comparison photos, scores it with v2's own rules
(benchmark/score.py) and lists every photo whose answer or text differs from
v2's saved result.

    python tools/compare/photos.py --v2 <v2> [--save results.json]
"""

import json
import statistics
from collections import Counter

import common

arguments = common.parser(__doc__)
arguments.add_argument("--save", type=common.Path)
arguments.add_argument("--saved", type=common.Path, help="score this earlier result instead of reading again")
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

names = common.comparison_photos(v2)
labels = rules.load_labels()
saved = json.loads((v2 / "benchmark/ocr/rapidocr.json").read_text("utf-8"))
data = v2 / "MRS/database"
matcher = MedicineMatcher([data / "ingredients.txt", data / "ingredients_extra.txt"], [data / "brands_nepal.csv"])

if arguments.saved:
    results = json.loads(arguments.saved.read_text("utf-8"))
else:
    photos = common.Path("photos.txt").resolve()  # in the empty folder
    photos.write_text("\n".join(str(v2 / "dataset/photos" / name) for name in names) + "\n", "utf-8")
    output = common.run_tool(tool, "batch", photos, arguments.threads, stdout=common.subprocess.PIPE).stdout.decode()
    results = {r["photo"]: r for r in map(json.loads, output.splitlines())}
if arguments.save:
    arguments.save.write_text(json.dumps(results, ensure_ascii=False, indent=0), "utf-8")
assert list(results) == names and len(names) == 143, len(results)


def counts(verdicts):
    c = Counter(verdicts)
    return " | ".join(str(c[o]) for o in rules.OUTCOMES)


def verdict(name, found, unsure):
    return rules.outcome(labels[name], found, unsure)


answers = {"v2": {}, "core": {}}
for name in names:
    reading = matcher.read(rules.lines_of(saved[name]))
    answers["v2"][name] = ([[m.name, round(m.confidence), m.matched_by, m.printed_as] for m in reading.matches],
                           [[c.title() for c in u.candidates] for u in reading.uncertain])
    core = results[name]
    answers["core"][name] = ([[m["name"].lower(), m["confidence"], m["matchedBy"], m["printedAs"]]
                              for m in core["medicines"]], core["uncertain"])

print("| | photos | " + " | ".join(rules.OUTCOMES) + " |")
verdicts = {}
for who, answer in answers.items():
    verdicts[who] = {n: verdict(n, {m[0] for m in answer[n][0]}, bool(answer[n][1])) for n in names}
    for group in ("english", "test", None):
        chosen = [n for n in names if group in (None, labels[n]["group"])]
        print(f"| {who}, {group or 'all'} | {len(chosen)} | {counts(verdicts[who][n] for n in chosen)} |")


lines = same_lines = scores = 0
print("\nPhotos that differ from v2's saved result:")
different = 0
for name in names:
    old = [t for t, _ in saved[name]["lines"]]
    new = [line["text"] for line in results[name]["lines"]]
    lines += len(old)
    same_answer = answers["v2"][name] == answers["core"][name]
    if old == new:
        same_lines += len(old)
        gap = max((abs(s - round(line["score"], 3)) for (_, s), line in zip(saved[name]["lines"], results[name]["lines"])), default=0)
        scores += gap > 0.0005
        if same_answer:
            continue
    different += 1
    print(f"  {name}: answer {'same' if same_answer else 'DIFFERENT'} ({verdicts['v2'][name]} -> {verdicts['core'][name]})")
    if not same_answer:
        print("      v2  ", answers["v2"][name])
        print("      core", answers["core"][name])
    if old != new:
        print("      only v2  ", [t for t in old if t not in new])
        print("      only core", [t for t in new if t not in old])
print(f"{different} photos differ; {scores} more have the same text with a score that differs in the third decimal")

seconds = {name: results[name]["seconds"] for name in names}
for group in ("english", "test"):
    values = [s for n, s in seconds.items() if labels[n]["group"] == group]
    print(f"rough seconds, {group}: median {statistics.median(values):.2f}, slowest {max(values):.2f}")
print(f"rough peak memory: {max(r['peak_mb'] for r in results.values()):.0f} MB")
