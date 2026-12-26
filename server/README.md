# The web server of v3

RxIntel, v2's web page, served by a C++ program. It uses [Crow](https://crowcpp.org) for the web part and
[v3's core](../core/README.md) to read photos and find medicines. Only the web page uses it: v3's phone apps do
everything on the phone.

## Building

Needs CMake 3.24 or later and Visual Studio with C++, and the core's libraries: run the first command of
[the core's README](../core/README.md#building) once, in `core`. Then, in this folder:

```powershell
cmake -S . -B build -A x64
```

```powershell
cmake --build build --config Release --parallel
```

The first command also downloads Crow, Asio, libcurl and zlib to `deps` (10 MB) and checks them against fixed
checksums. Only Windows was tried.

## Running

In this folder:

```powershell
build\Release\medrec_server.exe
```

Then open http://localhost:8003. Ctrl+C stops it.

| Option | Usual value | |
|---|---|---|
| `--port` | `8003` | |
| `--host` | `127.0.0.1` | Only this computer. `0.0.0.0` also lets phones on the same Wi-Fi open the page |
| `--core` | `../core` | The folder with the core's `models` and `data` |
| `--page` | `static` | The files of the page, read once at the start |
| `--data` | `data` | Where the labels are kept |
| `--label-service` | | For tests: a stand-in for RxNav and openFDA |

It is made for a trusted network, as v2's server is: it has no sign-in and no https, and Crow takes in a whole upload before
its size can be checked.

If the internet goes through a proxy, set `HTTPS_PROXY`. Unlike Python, libcurl does not read it from Windows' settings.

## Testing

```powershell
ctest --test-dir build -C Release --output-on-failure
```

This runs the server's tests and, if Node 22 or later is there, v2's tests of the page. They need no network and no photos.

To compare with v2, whose folder must have its `.venv` and photos, start each of these in a window of its own. Python here is v2's
(`<v2>\.venv\Scripts\python.exe`). Nothing in v2's folder changes.

| Command | What it does |
|---|---|
| `python tools/compare/labels.py <folder> --record` | Stands in for RxNav and openFDA. Asks them once for each question and saves the reply; without `--record` it uses only saved ones |
| `python tools/compare/v2_server.py <v2> <empty folder> --labels http://127.0.0.1:9000` | v2's server, on port 8002 |
| `build\Release\medrec_server.exe --data <empty folder> --label-service http://127.0.0.1:9000` | This server |

Then `python tools/compare/compare.py --v2 <v2>` with:

| | What it compares |
|---|---|
| `photos --save results.json`, then `report results.json` | The whole answer for each of the 143 photos, and the score with v2's rules |
| `uploads` | Bad and odd uploads |
| `together` | Eight uploads at once. Start both servers anew first, so that neither knows the photos |
| `down` | Start both servers with `HTTPS_PROXY=http://127.0.0.1:1` and without the stand-in first, so that openFDA cannot be reached |

`python tools/compare/speed.py` measures time and memory. It starts the servers itself.

## Speed

Against v2's server on the project's laptop (Intel Core i5-10210U), 2026-12-25: two sessions of five rounds, taking turns. The median
of each session, and the lowest and highest of both.

| | v2 | v3 |
|---|---:|---:|
| Small photo, 554 x 554 (`english_008`) | 0.80, 0.75 s (0.73 to 1.14) | 0.79, 0.73 s (0.72 to 0.88) |
| Small photo, 645 x 475 (`english_060`) | 1.36, 1.38 s (1.31 to 1.54) | 1.29, 1.23 s (1.15 to 1.40) |
| Large photo, 1591 x 1600 (`test_02`) | 5.54, 5.16 s (4.93 to 6.85) | 5.67, 5.00 s (4.72 to 7.38) |
| Large photo, 1200 x 1600 (`test_12`) | 4.00, 3.51 s (3.19 to 4.09) | 3.76, 3.36 s (3.18 to 5.72) |
| Start until the page answers | 1.0, 1.0 s | 1.0, 1.5 s |
| Start until the first answer to a photo | 2.8, 2.9 s | 1.8, 2.6 s |
| Memory, at most | 526, 526 MB | 411, 410 MB |
| Memory, at the end | 172, 172 MB | 86, 86 MB |

Reading a photo takes as long as in v2: the ranges overlap. Memory is about a fifth lower. v2 loads its models at the first photo, this
server at the start.

## What it answers

As v2's [docs/api.md](https://github.com/medicinerecognitionsystem/MedicineRecognitionSystem-v2/blob/main/docs/api.md):

| | |
|---|---|
| `GET /` and `/static/...` | The page |
| `POST /api/upload` | A form with one `photo`. 200 found, 409 "Could be X or Y", 422 nothing found, 413 or 415 refused, 500 something broke |
| `GET /health` | `{"status": "healthy", ...}` |

## What it keeps

- **No photos.** v2 stored every upload in `MRS/media`, although nothing used them.
- **What was read in the last 200 photos,** in memory only, so that the same file again is answered at once. v2 kept this in files.
- **Labels and US names,** in `data/labels.json`, so that openFDA is asked once for each medicine, also after a restart. Delete the
  file to ask again.
- It prints the time, status and duration of each upload, not what was read. v2's log had the text of every packet.

## How it works

| File | |
|---|---|
| `src/server.cpp` | Routes, the photos already read, and one upload from start to end |
| `src/uploads.cpp` | Finding the photo in the form, and v2's checks and messages |
| `src/fetch.cpp` | Asking RxNav and openFDA, with a limit for the whole request |
| `src/label_file.cpp` | Labels between starts |

Uploads run on 16 threads of their own, so the page still answers while photos are read. Photos are read one at a time, as in v2.
