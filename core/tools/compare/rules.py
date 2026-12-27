"""
Asks v2 and the core the same questions about matching and label text, and
counts the answers that differ.

* the text saved for every photo in v2's benchmark/ocr/*.json
* the same with letters changed, dropped and glued together
* every character there is, for the case and accent rules
* whole lookups with made-up answers from RxNav and openFDA
* with --labels: files of real openFDA answers (see fetch_labels.py), also cut
  and shuffled

Needs v2 as it was at its commit ebceac3, when it still asked openFDA.

    python tools/compare/rules.py --v2 <v2> [--labels <folder>]
"""

import json
import random
import sys
import unicodedata

import common

arguments = common.parser(__doc__)
arguments.add_argument("--labels", type=common.Path)
arguments.add_argument("--only", choices=["matching", "characters", "lookups", "labels"], help="to run parts side by side")
arguments = arguments.parse_args()
parts = [arguments.only] if arguments.only else ["matching", "characters", "lookups", "labels"]
labels_folder = arguments.labels.resolve() if arguments.labels else None
tool = arguments.tool.resolve()
v2 = common.use_v2(arguments.v2)

import logging  # noqa: E402

logging.disable(logging.CRITICAL)
from src import http_client  # noqa: E402
from src.label_words import words_in  # noqa: E402
from utils.helper import fda_client, label_text  # noqa: E402
from utils.helper.drug_information import DrugInformation  # noqa: E402
from utils.helper.fda_client import FDAClient  # noqa: E402
from utils.helper.medicine_matcher import MedicineMatcher  # noqa: E402

data = v2 / "MRS/database"
matcher = MedicineMatcher([data / "ingredients.txt", data / "ingredients_extra.txt"], [data / "brands_nepal.csv"])
chance = random.Random(3)
failed = 0


def compare(title, questions, wanted):
    global failed
    answers = common.ask(tool, questions)
    different = [i for i, (a, w) in enumerate(zip(answers, wanted)) if a != json.loads(json.dumps(w))]
    failed += len(different)
    print(f"{title}: {len(questions) - len(different)} of {len(questions)} the same", flush=True)
    for i in different[:3]:
        print("   asked ", json.dumps(questions[i], ensure_ascii=False)[:600])
        print("   v2    ", json.dumps(wanted[i], ensure_ascii=False)[:600])
        print("   core  ", json.dumps(answers[i], ensure_ascii=False)[:600])


def reading(lines):
    result = matcher.read(lines)
    return {"matches": [[m.name, m.confidence, m.printed_as, m.matched_by] for m in result.matches], "uncertain": [[u.printed_as, list(u.candidates)] for u in result.uncertain]}


# --- Matching -----------------------------------------------------------------

if "matching" in parts:
    photos = []
    for path in sorted((v2 / "benchmark/ocr").glob("*.json")):
        for result in json.loads(path.read_text("utf-8")).values():
            photos.append([t.lower() for t, score in result["lines"] if len(t) > 3 and score * 100 > 25])
    compare("saved text of photos, all engines", [{"ask": "read", "lines": p} for p in photos], [reading(p) for p in photos])


    def misread(line):
        letters = list(line)
        for _ in range(chance.choice([1, 1, 2, 3])):
            at = chance.randrange(len(letters) + 1)
            what = chance.random()
            if what < 0.4 and at < len(letters):
                letters[at] = chance.choice("abcdefghijklmnopqrstuvwxyz01-é ")
            elif what < 0.7 and at < len(letters):
                del letters[at]
            else:
                letters.insert(at, chance.choice("aeilnorst15 "))
        return "".join(letters)


    names = sorted(matcher.ingredients)
    words = ["tablets", "ip", "500 mg", "500mg", "5 mg/ml", "0,5 g", "1%", "bp", "hydrochloride", "and", "+", "/5 ml", "forte", "250µg"]
    made = []
    for _ in range(2500):
        line = " ".join(chance.sample(names, chance.choice([1, 1, 2])) + chance.sample(words, chance.randrange(4)))
        if chance.random() < 0.3:
            line = line.replace(" ", "")
        made.append([misread(line), misread(chance.choice(names))])
    compare("made-up packets", [{"ask": "read", "lines": p} for p in made], [reading(p) for p in made])

    texts = sorted({t for p in photos for t in p} | {t for p in made for t in p})
    compare("words", [{"ask": "words", "text": t} for t in texts], [words_in(t) for t in texts])


# --- Characters ---------------------------------------------------------------

# utf8proc has Unicode 17 and Python 3.12 has 15, so left out are the characters
# this Python does not know, and five phonetic letters that have changed since.
CHANGED = "\u019b\u0264\u0295\ua7d3\ua7d5"
everything = [chr(c) for c in range(sys.maxunicode + 1)
              if unicodedata.category(chr(c)) not in ("Cs", "Cn") and chr(c) not in CHANGED]
pieces = [f"{c}a{c} b" for c in everything]


def case_rules(s):
    plain = "".join(c for c in unicodedata.normalize("NFKD", s) if not unicodedata.combining(c))
    return [s.lower(), s.upper(), s.capitalize(), s.title(), s.strip(), plain, s.split(), s.splitlines()]


if "characters" in parts:
    compare("every character", [{"ask": "case", "text": p} for p in pieces], [case_rules(p) for p in pieces])


# --- Whole lookups --------------------------------------------------------------

fda_client.RETRY_DELAY_SECONDS = 0


class Memory:
    """v2's database, in memory."""

    def __init__(self):
        self.medicines, self.synonyms = {}, {}

    def get_medicine(self, name, any_version=False):
        return self.medicines.get(name)

    def save_medicine(self, info):
        self.medicines.setdefault(info["generic_name"], info)

    def get_synonym(self, name, path):
        return self.synonyms.get(name)

    def save_synonym(self, source_name, resolved_name, rxcui, source, path):
        self.synonyms[source_name] = dict(source_name=source_name, resolved_name=resolved_name, rxcui=rxcui, source=source)


def v2_lookup(names, answers):
    asked, left = [], list(answers)

    def get(url, timeout=None, params=None, **_):
        if params:
            url += "?" + http_client.urllib.parse.urlencode(params)
        # The one intended difference: the core writes the quotes as %22.
        asked.append([url.replace('"', "%22"), timeout * 1000])
        outcome, status, body = left.pop(0) if left else ["failed", 0, ""]
        if outcome == "timeout":
            raise http_client.Timeout("slow")
        if outcome == "failed":
            raise http_client.ConnectionError("offline")
        return http_client.Response(status, body.encode())

    http_client.get = get
    memory = Memory()
    service = DrugInformation()
    service.database = memory
    service.fda_client.resolver._database = memory
    results = service.lookup_all(names)
    return [asked, [[r.status, r.info and [r.info["generic_name"], r.info["purpose"], r.info["do_not_use"]]] for r in results]]


def body_for():
    name = chance.choice(["ACETAMINOPHEN", "Ibuprofen", "IBUPROFEN AND FAMOTIDINE", "folic acid"])
    label = {}
    if chance.random() < 0.8:
        label["openfda"] = {"generic_name": [name] * chance.choice([0, 1, 1, 1, 2])}
    for key, text in [("purpose", "Pain reliever"), ("do_not_use", "Do not use with Acetaminophen • if allergic"),
                      ("indications_and_usage", "1 INDICATIONS AND USAGE Folic acid is used. It ( 1 ) is."),
                      ("contraindications", "4 CONTRAINDICATIONS Known allergy ( 4 ). None [see Warnings (5)].")]:
        if chance.random() < 0.6:
            label[key] = chance.choice([[text], [text], [text], [""], []])
    return label


def answer_for():
    kind = chance.random()
    if kind < 0.12:
        return [chance.choice(["timeout", "failed", "failed"]), 0, ""]
    if kind < 0.24:
        return ["response", chance.choice([404, 429, 500, 503]), "{}"]
    body = chance.choice([
        {"idGroup": {"rxnormId": ["161"]}}, {"idGroup": {"rxnormId": ["161"]}}, {"idGroup": {}}, {"idGroup": None}, [], None, 5,
        {"relatedGroup": {"conceptGroup": [{"tty": "IN"}, {"conceptProperties": [{"name": ""}, {"name": "Acetaminophen"}]}]}},
        {"relatedGroup": {"conceptGroup": None}}, {"properties": {"name": "Folic Acid"}}, {"properties": None},
        *[{"results": [body_for() for _ in range(chance.choice([0, 1, 2, 3]))]} for _ in range(12)],
    ])
    return ["response", 200, chance.choice(["<html>"] + [json.dumps(body)] * 12)]


flows = []
for _ in range(3000 if "lookups" in parts else 0):
    chosen = chance.sample(["paracetamol", "ibuprofen", "folic acid", "adrenaline", "zinc", "Vitamin C "], chance.choice([1, 1, 2, 3]))
    flows.append({"ask": "lookup", "names": chosen, "answers": [answer_for() for _ in range(chance.randrange(1, 12))]})
if flows:
    compare("whole lookups", flows, [v2_lookup(f["names"], f["answers"]) for f in flows])


# --- Label text -----------------------------------------------------------------

def v2_label(body, name):
    info = FDAClient()._parse_response(json.loads(body), name)
    return info and [info["generic_name"], info["purpose"], info["do_not_use"]]


if labels_folder and "labels" in parts:
    KEYS = ("purpose", "indications_and_usage", "do_not_use", "contraindications")
    real, sections = [], []
    for path in sorted(labels_folder.glob("*.json")):
        for label in json.loads(path.read_text("utf-8"))["results"]:
            name = (label.get("openfda", {}).get("generic_name") or ["ibuprofen"])[0].lower()
            small = {key: label[key] for key in (*KEYS, "openfda") if key in label}
            real.append((json.dumps({"results": [small]}), name))
            real.append((json.dumps({"results": [small]}), name.split()[0].strip(",")))
            sections += [(text, name) for key in KEYS for text in label.get(key, [])]
    # Three labels at a time, as v2 asks for them.
    for at in range(0, len(real) - 6, 6):
        group = [json.loads(real[at + i][0])["results"][0] for i in (0, 2, 4)]
        real.append((json.dumps({"results": group}), real[at + 5][1]))
    compare("real labels", [{"ask": "label", "body": b, "name": n} for b, n in real], [v2_label(b, n) for b, n in real])

    cut = []
    for text, name in sections:
        parts = text.split(" ")
        begin = chance.randrange(len(parts))
        piece = parts[begin:begin + chance.randrange(5, 120)]
        for _ in range(chance.randrange(4)):
            piece.insert(chance.randrange(len(piece) + 1), chance.choice(
                ["( 4 )", "(4.1,", "[see Warnings (5.1)]", "•", "o", "( )", ".", "-", "are contraindicated in patients with", name, ":", "do not use"]))
        cut.append((" ".join(piece), name))
    texts = sections + cut
    compare("sections, whole and cut", [{"ask": "points", "text": t, "name": n} for t, n in texts], [label_text.points(t, n) for t, n in texts])
    compare("references", [{"ask": "references", "text": t} for t, _ in texts], [label_text.mark_references(t) for t, _ in texts])

print("ALL THE SAME" if not failed else f"{failed} DIFFERENT")
sys.exit(bool(failed))
