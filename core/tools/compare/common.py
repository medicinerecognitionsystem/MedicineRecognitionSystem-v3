"""
What the comparisons share. They need v2's folder with its .venv and its photos,
and change nothing in it:

    <v2>/.venv/Scripts/python tools/compare/rules.py  --v2 <v2>
    <v2>/.venv/Scripts/python tools/compare/steps.py  --v2 <v2>
    <v2>/.venv/Scripts/python tools/compare/photos.py --v2 <v2>
"""

import argparse
import atexit
import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

CORE = Path(__file__).resolve().parents[2]
sys.dont_write_bytecode = True
sys.stdout.reconfigure(encoding="utf-8")


def parser(description):
    result = argparse.ArgumentParser(description=description)
    result.add_argument("--v2", type=Path, required=True, help="v2's folder")
    result.add_argument("--tool", type=Path, default=CORE / "build/Release/medrec_tool.exe")
    return result


def use_v2(folder: Path) -> Path:
    """Makes v2's modules importable. v2 opens its database where it is started,
    so that is an empty folder."""
    folder = folder.resolve()
    sys.path.insert(0, str(folder))
    started, empty = os.getcwd(), tempfile.mkdtemp(prefix="medrec-compare-")
    os.chdir(empty)

    @atexit.register
    def leave():
        os.chdir(started)
        shutil.rmtree(empty, ignore_errors=True)

    return folder


def run_tool(tool: Path, *arguments, **options):
    environment = {**os.environ, "MEDREC_FOLDER": str(CORE)}
    return subprocess.run([str(tool.resolve()), *map(str, arguments)], env=environment, check=True, **options)


def ask(tool: Path, questions: list) -> list:
    """The answers of `medrec_tool rules`."""
    text = "\n".join(json.dumps(question) for question in questions) + "\n"
    output = run_tool(tool, "rules", input=text.encode(), capture_output=True).stdout.decode()
    answers = [json.loads(line) for line in output.split("\n") if line]
    assert len(answers) == len(questions), (len(answers), len(questions))
    return answers


def comparison_photos(v2: Path) -> list:
    """The 143 photos of the comparison, in the order of labels.csv."""
    import csv

    with open(v2 / "dataset/labels.csv", encoding="utf-8", newline="") as file:
        return [row["photo"] for row in csv.DictReader(file) if row["group"] in ("english", "test")]
