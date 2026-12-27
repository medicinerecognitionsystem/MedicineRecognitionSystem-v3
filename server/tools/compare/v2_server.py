"""
Runs v2's own server without changing anything in v2's folder: it is started in
another folder, which gets copies of the few files v2 opens by a relative path.

    <v2>/.venv/Scripts/python v2_server.py <v2> <empty folder> [--port 8002]
"""

import argparse
import os
import shutil
import sys
from pathlib import Path

parser = argparse.ArgumentParser()
parser.add_argument("v2", type=Path)
parser.add_argument("folder", type=Path)
parser.add_argument("--port", type=int, default=8002)
arguments = parser.parse_args()
v2 = arguments.v2.resolve()

sys.dont_write_bytecode = True
sys.path.insert(0, str(v2))
(arguments.folder / "MRS/database").mkdir(parents=True, exist_ok=True)
for name in ("ndc_generic-names.txt", "ingredients.txt", "ingredients_extra.txt", "brands_nepal.csv"):
    shutil.copy(v2 / "MRS/database" / name, arguments.folder / "MRS/database")
shutil.copytree(v2 / "static", arguments.folder / "static", dirs_exist_ok=True)
os.chdir(arguments.folder)

import main  # noqa: E402  v2's
import uvicorn  # noqa: E402

print("pid", os.getpid(), flush=True)  # a .venv's python.exe only starts another one
uvicorn.run(main.app, host="127.0.0.1", port=arguments.port, log_level="warning")
