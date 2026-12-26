"""
Time and peak memory of v2's server and this one, taking turns on the same photos.

    <v2>/.venv/Scripts/python speed.py --v2 <v2> --labels <folder of labels.py> [--rounds 5]

Each photo is new to both servers each time (a byte is added at its end, and v2's
saved text is deleted), but its label is already there. Close everything else.
"""

import argparse
import ctypes
import http.client
import shutil
import statistics
import subprocess
import sys
import tempfile
import time
from ctypes import wintypes
from pathlib import Path

parser = argparse.ArgumentParser()
parser.add_argument("--v2", type=Path, required=True)
parser.add_argument("--labels", type=Path, required=True)
parser.add_argument("--rounds", type=int, default=5)
parser.add_argument("--photos", nargs="*", default=["english_008.jpg", "english_060.jpg", "test_02.jpg", "test_12.jpg"])
arguments = parser.parse_args()
here = Path(__file__).resolve().parent
server = here.parents[1]
v2 = arguments.v2.resolve()
work = Path(tempfile.mkdtemp(prefix="medrec-speed-"))
stand_in = "http://127.0.0.1:9000"
PORTS = {"v2": 8002, "v3": 8003}
COMMANDS = {
    "v2": [sys.executable, here / "v2_server.py", v2, work / "v2", "--labels", stand_in],
    "v3": [server / "build/Release/medrec_server.exe", "--data", work / "v3", "--label-service", stand_in],
}


def send(who, name, extra=b"\0"):
    body = (b'--XyZ\r\nContent-Disposition: form-data; name="photo"; filename="a.jpg"\r\n\r\n'
            + (v2 / "dataset/photos" / name).read_bytes() + extra + b"\r\n--XyZ--\r\n")
    started = time.perf_counter()
    connection = http.client.HTTPConnection("127.0.0.1", PORTS[who], timeout=120)
    connection.request("POST", "/api/upload", body, {"Content-Type": "multipart/form-data; boundary=XyZ"})
    reply = connection.getresponse()
    reply.read()
    connection.close()
    assert reply.status == 200, (who, name, reply.status)
    return time.perf_counter() - started


def forget():
    for file in (work / "v2/MRS/cache").glob("*"):
        file.unlink()


def is_up(who):
    try:
        connection = http.client.HTTPConnection("127.0.0.1", PORTS[who], timeout=2)
        connection.request("GET", "/health")
        return connection.getresponse().status == 200
    except OSError:
        return False


def peak_mb(pid):
    class Counters(ctypes.Structure):
        _fields_ = [("cb", wintypes.DWORD), ("faults", wintypes.DWORD)] + [
            (name, ctypes.c_size_t) for name in ("peak", "now", "a", "b", "c", "d", "e", "f")]
    kernel = ctypes.WinDLL("kernel32")
    kernel.OpenProcess.restype = wintypes.HANDLE
    kernel.K32GetProcessMemoryInfo.argtypes = [wintypes.HANDLE, ctypes.POINTER(Counters), wintypes.DWORD]
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    handle = kernel.OpenProcess(0x1000, False, pid)
    counters = Counters(cb=ctypes.sizeof(Counters))
    assert kernel.K32GetProcessMemoryInfo(handle, ctypes.byref(counters), counters.cb)
    kernel.CloseHandle(handle)
    return counters.peak / 1024 / 1024, counters.now / 1024 / 1024


programs, pids = {}, {}
labels = subprocess.Popen([sys.executable, here / "labels.py", arguments.labels], stdout=subprocess.DEVNULL)
try:
    for who in PORTS:
        assert not is_up(who), f"something already runs on port {PORTS[who]}"
        log = open(work / f"{who}.log", "w+")
        started = time.perf_counter()
        programs[who] = subprocess.Popen(COMMANDS[who], stdout=log, stderr=subprocess.DEVNULL, cwd=server)
        log.close()
        while not is_up(who):
            assert programs[who].poll() is None, f"{who} stopped"
            time.sleep(0.05)
        ready = time.perf_counter() - started
        send(who, arguments.photos[0])
        answered = time.perf_counter() - started
        text = (work / f"{who}.log").read_text()
        pids[who] = int(text.split("pid ")[1].split()[0]) if who == "v2" else programs[who].pid
        print(f"{who}: ready {ready:.1f} s after its start, first answer after {answered:.1f} s, "
              f"{peak_mb(pids[who])[0]:.0f} MB at most until then", flush=True)
    for who in PORTS:  # labels and models warm
        for name in arguments.photos:
            send(who, name)

    times = {(who, name): [] for who in PORTS for name in arguments.photos}
    for turn in range(arguments.rounds):
        forget()
        for name in arguments.photos:
            for who in sorted(PORTS, reverse=turn % 2 == 1):
                times[who, name].append(send(who, name, bytes([turn + 1])))
    print("| Photo | " + " | ".join(f"{who}, seconds: median (lowest to highest)" for who in PORTS) + " |")
    for name in arguments.photos:
        cells = (times[who, name] for who in PORTS)
        print(f"| {name} | " + " | ".join(f"{statistics.median(t):.2f} ({min(t):.2f} to {max(t):.2f})" for t in cells) + " |")
    again = {who: statistics.median(send(who, arguments.photos[-1], bytes([arguments.rounds])) for _ in range(5)) for who in PORTS}
    print("the same large photo again:", {who: f"{t * 1000:.0f} ms" for who, t in again.items()})
    print("memory at most, and at the end:", {who: "{:.0f} MB, {:.0f} MB".format(*peak_mb(pid)) for who, pid in pids.items()})
finally:
    if "v2" in pids:
        subprocess.run(["taskkill", "/F", "/PID", str(pids["v2"])], capture_output=True)
    for program in (*programs.values(), labels):
        program.kill()
        program.wait()
    shutil.rmtree(work, ignore_errors=True)
