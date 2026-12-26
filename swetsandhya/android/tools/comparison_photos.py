"""
Reads the 143 comparison photos with the app's own library on a phone or
emulator, and scores them with v2's rules (core/tools/compare/photos.py).

    <v2>/.venv/Scripts/python tools/comparison_photos.py --v2 <v2> --device emulator-5554 --save results.json

Build first: gradlew assembleDebug assembleDebugAndroidTest. It installs the app
and its test, and leaves the photos in /data/local/tmp/mrs-photos. The device must be
named, so that a phone plugged in for something else is never used by accident.
"""

import argparse
import csv
import json
import os
import subprocess
import sys
from pathlib import Path

ANDROID = Path(__file__).resolve().parents[1]
CORE = ANDROID.parents[1] / "core"
APP = "np.edu.mrs.swetsandhya"
PHOTOS = "/data/local/tmp/mrs-photos"
ADB = str(Path(os.environ["ANDROID_HOME"]) / "platform-tools/adb")

arguments = argparse.ArgumentParser(description=__doc__)
arguments.add_argument("--v2", type=Path, required=True, help="v2's folder")
arguments.add_argument("--device", required=True, help="its name in `adb devices`")
arguments.add_argument("--save", type=Path, required=True)
arguments = arguments.parse_args()
v2, save = arguments.v2.resolve(), arguments.save.resolve()


def adb(*command):
    done = subprocess.run([ADB, "-s", arguments.device, *map(str, command)], capture_output=True)
    if done.returncode:
        sys.exit((done.stdout + done.stderr).decode(errors="replace"))
    return done.stdout.decode()


with open(v2 / "dataset/labels.csv", encoding="utf-8", newline="") as file:
    names = [row["photo"] for row in csv.DictReader(file) if row["group"] in ("english", "test")]

apks = ANDROID / "app/build/outputs/apk"
adb("install", "-r", "-t", apks / "debug/app-debug.apk")
adb("install", "-r", "-t", apks / "androidTest/debug/app-debug-androidTest.apk")
adb("shell", f"rm -rf {PHOTOS}; mkdir {PHOTOS}")
adb("push", *(v2 / "dataset/photos" / name for name in names), PHOTOS)
print(adb("shell", "am", "instrument", "-w", "-e", "class", f"{APP}.ComparisonPhotosTest",
          f"{APP}.test/androidx.test.runner.AndroidJUnitRunner"))

results = {}
for line in adb("exec-out", "run-as", APP, "cat", "files/comparison.jsonl").splitlines():
    result = json.loads(line)
    results[result["photo"]] = result
print(f"seconds to load the models: {next(iter(results.values()))['loading']:.2f}")
save.write_text(json.dumps({name: results[name] for name in names}, ensure_ascii=False, indent=0), "utf-8")
sys.exit(subprocess.run([sys.executable, str(CORE / "tools/compare/photos.py"), "--v2", str(v2), "--saved", str(save)]).returncode)
