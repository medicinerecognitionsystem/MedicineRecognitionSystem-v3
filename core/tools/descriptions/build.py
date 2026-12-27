"""
Makes data/ingredient_descriptions.db: what each ingredient is for and who should not use it, for apps that
work without internet. See README.md in this folder.

    python tools/descriptions/build.py <folder for the answers>

It asks RxNav for the US names and openFDA for the labels, and keeps every answer in the folder, so that it
can go on where it stopped. The core itself says which US name to look for and cleans up the label text, so both
are as in a lookup on the internet. Only the choice of the label is made here, from more than the three that
a lookup gets.
"""

import argparse
import gzip
import json
import re
import sqlite3
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
from collections import Counter, defaultdict
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

CORE = Path(__file__).resolve().parents[2]
DATA = CORE / "data"
FORMAT = 1  # PRAGMA user_version. The apps refuse any other.
COMBINATION = re.compile(r",|\band\b|/|\bwith\b|;")


class Tool:
    """The core's command line: one JSON question a line, one answer a line."""

    def __init__(self, path):
        self.process = subprocess.Popen([path, "rules"], cwd=CORE, stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.lock = threading.Lock()

    def ask(self, **question):
        with self.lock:
            self.process.stdin.write(json.dumps(question).encode() + b"\n")
            self.process.stdin.flush()
            answer = json.loads(self.process.stdout.readline())
        if isinstance(answer, dict) and "error" in answer:
            raise RuntimeError(f"{question}: {answer['error']}")
        return answer


def spellings():
    """The core's own list: {"alendronate": "alendronic acid", ...}. It reports the second name."""
    source = (CORE / "src/matcher.cpp").read_text("utf-8")
    pairs = re.findall(r'\{"([^"]+)", "([^"]+)"\}', source[source.index("same_medicine()"):source.index("not_the_medicine()")])
    if not pairs:
        raise SystemExit("The list of spellings in matcher.cpp has moved")
    return dict(pairs)


def ingredients():
    """Every name that the core can report."""
    names = set(spellings().values())
    for file in ("ingredients.txt", "ingredients_extra.txt"):
        names.update(line.strip().lower() for line in (DATA / file).read_text("utf-8").splitlines())
    for line in (DATA / "brands_nepal.csv").read_text("utf-8").splitlines()[1:]:
        if "," in line:
            names.update(name.strip().lower() for name in line.split(",", 1)[1].split("+"))
    return sorted(name for name in names if name and not name.startswith("#"))


def left_out(names):
    """Those whose label does not fit them. No description is better than a wrong one."""
    lines = (Path(__file__).parent / "left-out.txt").read_text("utf-8").splitlines()
    found = {line.strip() for line in lines if line.strip() and not line.startswith("#")}
    if unknown := sorted(found - set(names)):
        raise SystemExit(f"left-out.txt has names that the core does not know: {unknown}")
    return found


# --- The US name, from RxNav ---------------------------------------------------------------------------------


class RxNav:
    """Its answers are kept in a file, so that a second run asks for nothing twice."""

    def __init__(self, file):
        self.file = file
        self.answers = json.loads(file.read_text("utf-8")) if file.exists() else {}

    def get(self, url):
        if url not in self.answers:
            for attempt in range(4):
                try:
                    with urllib.request.urlopen(url, timeout=30) as answer:
                        self.answers[url] = [answer.status, answer.read().decode("utf-8")]
                    break
                except urllib.error.HTTPError as error:
                    if error.code not in (429, 500, 502, 503, 504):
                        self.answers[url] = [error.code, ""]
                        break
                except OSError:
                    pass
                time.sleep(2 ** attempt)
            else:
                raise SystemExit(f"RxNav does not answer: {url}")
        return self.answers[url]

    def save(self):
        self.file.write_text(json.dumps(self.answers), "utf-8")


def us_name(tool, rxnav, name):
    """The name the core would ask openFDA for."""
    answers = []
    while True:
        asked, _ = tool.ask(ask="lookup", names=[name], answers=answers)
        url = asked[len(answers)][0]
        if "api.fda.gov" in url:
            return urllib.request.unquote(url.split("%22")[1].replace("+", " "))
        status, body = rxnav.get(url)
        answers.append(["response", status, body])


# --- Labels, from openFDA ------------------------------------------------------------------------------------

API = "https://api.fda.gov/drug/label.json?"
# Homeopathic products use the names of ordinary ingredients for something else.
USABLE = "NOT homeopathic"
ENOUGH = 10  # labels of one ingredient, the newest ones
TOGETHER = 40  # labels in one answer, for several ingredients that have few
FOR_PATIENTS = 0.25  # the least share of an ingredient's labels that must have "Purpose" for one of them to be used
ORAL = "openfda.route.exact:ORAL"
TEXTS = ("purpose", "indications_and_usage", "do_not_use", "contraindications")


class OpenFda:
    """Without a key it allows 240 requests a minute and 1000 a day."""

    def __init__(self, folder):
        self.file = folder / "openfda.jsonl"
        self.answers = {}
        self.lock = threading.Lock()
        self.asked = 0
        if self.file.exists():
            for line in self.file.read_text("utf-8").splitlines():
                url, answer = json.loads(line)
                self.answers[url] = answer

    def get(self, search, **options):
        url = API + urllib.parse.urlencode({"search": search, **options}, safe=':*()",')
        if url not in self.answers:
            answer = self.fetch(url)
            if "count" not in options:
                answer["results"] = [small(label) for label in answer["results"]]
            with self.lock:
                self.asked += 1
                self.answers[url] = answer
                with self.file.open("a", encoding="utf-8", newline="\n") as out:
                    out.write(json.dumps([url, answer], ensure_ascii=False) + "\n")
        return self.answers[url]

    @staticmethod
    def fetch(url):
        for attempt in range(5):
            try:
                request = urllib.request.Request(url, headers={"Accept-Encoding": "gzip"})
                with urllib.request.urlopen(request, timeout=90) as answer:
                    body = answer.read()
                data = json.loads(gzip.decompress(body) if body[:2] == b"\x1f\x8b" else body)
                return {"date": data["meta"]["last_updated"], "results": data["results"]}
            except urllib.error.HTTPError as error:
                if error.code == 404:
                    return {"date": "", "results": []}
                if error.code == 429 and attempt == 4:
                    raise SystemExit("openFDA allows no more requests today. Run this again tomorrow, it goes on from here")
                if error.code not in (429, 500, 502, 503, 504):
                    raise
            except (OSError, EOFError, ValueError):
                pass
            time.sleep(5 * (attempt + 1))
        raise SystemExit(f"openFDA does not answer: {url}")


def small(label):
    kept = {key: label[key] for key in TEXTS if label.get(key)}
    kept["openfda"] = {"generic_name": label["openfda"]["generic_name"]}
    return kept | {key: label.get(key, "") for key in ("id", "set_id", "effective_time")}


def names_at(fda, pool, condition):
    """Every ingredient name that openFDA has, as it stands on the labels, and how many labels have it."""
    found = {}
    starts = list("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789")
    while starts:
        answers = pool.map(lambda start: fda.get(
            f"openfda.generic_name.exact:{start}* AND {condition}", count="openfda.generic_name.exact", limit=1000), starts)
        too_many = []
        for start, answer in zip(starts, answers):
            # A label with two names is counted under both, so other letters can appear.
            found.update({one["term"]: one["count"] for one in answer["results"] if one["term"].startswith(start)})
            if len(answer["results"]) == 1000:
                too_many += [start + letter for letter in "ABCDEFGHIJKLMNOPQRSTUVWXYZ"]
        starts = too_many
    return found


def exact(names):
    return "openfda.generic_name.exact:(" + " ".join(f'"{name}"' for name in names) + ")"


def fetch_labels(fda, pool, wanted):
    """Up to ENOUGH labels for every name in `wanted`."""
    every = names_at(fda, pool, USABLE)
    for_patients = names_at(fda, pool, f"{USABLE} AND _exists_:purpose")
    print(f"openFDA has {len(every)} names", flush=True)
    by_word = defaultdict(list)
    for name in every:
        for word in set(words(name)):
            by_word[word].append(name)

    searches, few, exact_names = [], defaultdict(list), {}
    for name in wanted:
        parts = words(name)
        if not parts or any(part not in by_word for part in parts):
            continue
        found = [one for one in by_word[parts[0]] if has_words(words(one), parts) and '"' not in one]
        alone = [one for one in found if is_alone(one, name)]
        if not alone:
            fewest = min((len(words(one)) for one in found), default=0)
            found = [one for one in found if len(words(one)) == fewest]
        some = alone or found
        if not some:
            continue
        # One odd product with "Purpose" should not speak for hundreds of prescription labels.
        share = sum(for_patients.get(one, 0) for one in some) / sum(every[one] for one in some)
        counts, condition = every, USABLE
        if share >= FOR_PATIENTS:
            counts, condition = for_patients, f"{USABLE} AND _exists_:purpose"
        exact_names[name] = alone
        # The commonest names are enough, and an address cannot be endless.
        names = sorted((one for one in some if one in counts), key=lambda one: -counts[one])[:15]
        if sum(counts[one] for one in names) <= ENOUGH:
            few[condition] += [(one, counts[one]) for one in names]
        else:
            searches.append((names, condition, ENOUGH))
    for condition, names in few.items():
        batch, size = [], 0
        for name, count in dict(names).items():
            if size + count > TOGETHER:
                searches.append((batch, condition, TOGETHER))
                batch, size = [], 0
            batch.append(name)
            size += count
        searches.append((batch, condition, TOGETHER))
    print(f"{len(searches)} searches for labels", flush=True)

    def search(one):
        names, condition, limit = one
        return fda.get(f"{exact(names)} AND {condition}", sort="effective_time:desc", limit=limit)

    answers = []
    for number, answer in enumerate(pool.map(search, searches), 1):
        answers.append(answer)
        if number % 50 == 0:
            print(f"  {number} done", flush=True)
    labels = [label for answer in answers for label in answer["results"]]
    return labels, max(answer["date"] for answer in answers), exact_names


def fetch_oral(fda, pool, exact_names):
    """Labels of what is swallowed, for ingredients whose first labels are about injections, drops or creams."""
    names = sorted(exact_names)
    batches = [names[i:i + 6] for i in range(0, len(names), 6)]

    def search(batch):
        some = [one for name in batch for one in sorted(exact_names[name], key=len)[:5]]
        return fda.get(f"{exact(some)} AND {USABLE} AND {ORAL}", sort="effective_time:desc", limit=60)["results"]

    print(f"{len(batches)} searches for tablets, capsules and syrups", flush=True)
    return [label | {"is_oral": True} for some in pool.map(search, batches) for label in some]


# --- The choice ----------------------------------------------------------------------------------------------


def words(text):
    return tuple(re.findall(r"[a-z0-9]+", text.lower()))


def has_words(name, wanted):
    """Whether these words stand next to each other, which is how openFDA searches."""
    return any(name[i:i + len(wanted)] == wanted for i in range(len(name)))


def is_alone(label_name, name):
    return not COMBINATION.search(label_name.lower()) and words(label_name)[:len(words(name))] == words(name)


def is_for_only(label, name):
    names = label["openfda"]["generic_name"]
    return len(names) == 1 and is_alone(names[0], name)


class Labels:
    def __init__(self, labels):
        self.by_word = defaultdict(list)
        for label in {label["id"]: label for label in labels}.values():  # the later one, which knows if it is oral
            label["names"] = [words(name) for name in label["openfda"]["generic_name"]]
            for word in {word for name in label["names"] for word in name}:
                self.by_word[word].append(label)

    def of(self, name):
        wanted = words(name)
        if not wanted:
            return []
        return [label for label in self.by_word.get(wanted[0], ())
                if any(has_words(one, wanted) for one in label["names"])]


def text_of(label):
    """Purpose and warning in the form that is compared, whichever sections they stand in."""
    purpose = label.get("purpose") or label.get("indications_and_usage") or [""]
    warning = label.get("do_not_use") or label.get("contraindications") or [""]
    return " ".join(words(purpose[0])), " ".join(words(warning[0]))


NOT_SWALLOWED = re.compile(
    r"\b(injection|parenteral|intravenous\w*|intramuscular\w*|infusion|ophthalmic|otic|eye|ear|nasal|topical\w*|cream|"
    r"ointment|gel|lotion|patch|transdermal|vaginal|rectal|inhalation|irrigation)\b", re.IGNORECASE)
# The section ran into another one, or has only its own title.
JUNK = re.compile(r"^\W*(active ingredient|otc\b)|\.{4}|^\W*(uses?|purposes?)?\W*$", re.IGNORECASE)
# How much to take of one product. That must never stand where the use of an ingredient does.
DOSE = re.compile(
    r"\b(one|two|three|half|\d+)\b\W*(\(\d+\)\W*)?(tablet|capsule|caplet|softgel|teaspoon|tablespoon|drop|spray|ml)s?\b[^.]{0,60}"
    r"\b(daily|a day|per day|every|once|twice|times)\b|\bas directed by\b", re.IGNORECASE)


def is_junk(label):
    text = (label.get("purpose") or label.get("indications_and_usage") or [""])[0]
    return bool(JUNK.search(text) or DOSE.search(text[:400]))


def choose(labels, name):
    """
    A label for this ingredient alone, before one for a combination. Then one for sale without prescription,
    which is written for patients, if there are enough of them. Then one for something to swallow. Of those that are left, the wording that most labels share, and its newest
    label: one odd product should not speak for the ingredient.
    """
    def rank(label):
        purpose, warning = text_of(label)
        return (
            not purpose or is_junk(label),
            not is_for_only(label, name),
            bool(label.get("purpose")) != for_patients,
            not label.get("is_oral"),
            not warning,
            min(len(one) for one in label["names"]) if not is_for_only(label, name) else 0,
        )

    labels = [label for label in labels if any(text_of(label))]
    if not labels:
        return None
    # They were fetched because enough labels have "Purpose", and otherwise without regard to it.
    for_patients = sum(bool(label.get("purpose")) for label in labels) * 2 > len(labels)
    best = min(map(rank, labels))
    labels = [label for label in labels if rank(label) == best]
    counts = Counter(map(text_of, labels))
    return max(labels, key=lambda label: (counts[text_of(label)], label["effective_time"], label["id"]))


# Advice that is the same on many labels and stands before what the medicine is for.
ADVICE = re.compile(
    r"^\s*(?:\d+(?:\.\d+)*\s+)?(?:indications?\s*(?:and|&)\s*usage\W*)?"
    r"(?:to reduce the development of drug-resistant bacteria|carefully consider the potential benefits"
    r"|use the lowest effective dose|because of reports of|when culture and susceptibility|in the absence of such data)[^.]*\.(?:\s*\([^)]*\)\s*\.?)?\s+", re.IGNORECASE)


def without_advice(label):
    text = (label.get("indications_and_usage") or [""])[0]
    while (rest := ADVICE.sub("", text, count=1)) != text and "indicated" in rest.lower():
        text = rest
    return label | {"indications_and_usage": [text]} if text else label


def capitalised(text):
    return "\n".join(line[:1].upper() + line[1:] for line in text.split("\n"))


def renamed(text, old, new):
    """The label speaks of the US name. The packet has another one."""
    return text if old == new else text.replace(old, new)


def describe(tool, labels, name, queries):
    for query in queries:
        label = choose(labels.of(query), query)
        if label is None:
            continue
        info = tool.ask(ask="label", body=json.dumps({"results": [without_advice(label)]}), name=query)
        if not info or not (info[1].strip() or info[2].strip()):
            continue
        purpose, warning = (capitalised(renamed(text, query, name)) for text in info[1:])
        if is_junk(label):
            purpose = ""
        if not (purpose or warning):
            continue
        date = label["effective_time"]
        return {
            "name": name, "purpose": purpose, "do_not_use": warning, "us_name": query,
            "is_combination": int(not is_for_only(label, query)), "label": label["set_id"],
            "label_date": f"{date[:4]}-{date[4:6]}-{date[6:]}" if len(date) == 8 else "",
        }
    return None


def write(file, rows, date):
    file.unlink(missing_ok=True)
    db = sqlite3.connect(file)
    db.executescript(f"""
        PRAGMA page_size = 4096;
        PRAGMA user_version = {FORMAT};
        CREATE TABLE about (key TEXT PRIMARY KEY, value TEXT NOT NULL) WITHOUT ROWID;
        -- One row for each ingredient that has a description. Points are on lines of their own.
        CREATE TABLE ingredient (
            name TEXT PRIMARY KEY,            -- as in ingredients.txt
            purpose TEXT NOT NULL,
            do_not_use TEXT NOT NULL,
            us_name TEXT NOT NULL,            -- the name on the label
            is_combination INTEGER NOT NULL,  -- 1: no label for this ingredient alone
            label TEXT NOT NULL,              -- its set id at openFDA and DailyMed
            label_date TEXT NOT NULL
        );
    """)
    db.executemany("INSERT INTO about VALUES (?, ?)", [("source", "openFDA drug labels"), ("date", date)])
    db.executemany(
        "INSERT INTO ingredient VALUES (:name, :purpose, :do_not_use, :us_name, :is_combination, :label, :label_date)",
        rows,
    )
    db.commit()
    db.execute("VACUUM")
    db.close()


def main():
    options = argparse.ArgumentParser()
    options.add_argument("folder", type=Path)
    options.add_argument("--tool", default=str(CORE / "build/Release/medrec_tool.exe"))
    options = options.parse_args()
    options.folder.mkdir(parents=True, exist_ok=True)

    tool = Tool(options.tool)
    names = ingredients()
    rxnav = RxNav(options.folder / "rxnav.json")
    try:
        with ThreadPoolExecutor(6) as pool:  # RxNav allows 20 requests a second
            us_names = dict(zip(names, pool.map(lambda name: us_name(tool, rxnav, name), names)))
    finally:
        rxnav.save()
    print(f"{len(names)} ingredients, {sum(a != b for a, b in us_names.items())} with another US name", flush=True)

    # Some names that RxNav gives have no label, while the name on the packet or another spelling has one.
    others = defaultdict(list)
    for spelling, name in spellings().items():
        others[name].append(spelling)
    queries = {
        name: list(dict.fromkeys([us_names[name], name, *others[name], name.replace("sulph", "sulf")])) for name in names
    }

    fda = OpenFda(options.folder)
    with ThreadPoolExecutor(4) as pool:
        labels, date, exact_names = fetch_labels(
            fda, pool, sorted({query for some in queries.values() for query in some}))
        first = Labels(labels)
        labels += fetch_oral(fda, pool, {
            name: alone for name, alone in exact_names.items()
            if alone and (label := choose(first.of(name), name)) and NOT_SWALLOWED.search(" ".join(text_of(label)))
            and not label.get("purpose")})
    print(f"{len(labels)} labels, {fda.asked} requests this time", flush=True)

    labels = Labels(labels)
    skipped = left_out(names)
    rows = [row for name in names if name not in skipped and (row := describe(tool, labels, name, queries[name]))]
    write(DATA / "ingredient_descriptions.db", rows, date)
    print(f"{len(rows)} described as of {date}, {sum(row['is_combination'] for row in rows)} of them from a combination")
    missing = sorted(set(names) - {row["name"] for row in rows})
    (options.folder / "without-description.txt").write_text("\n".join(missing) + "\n", "utf-8")


if __name__ == "__main__":
    sys.exit(main())
