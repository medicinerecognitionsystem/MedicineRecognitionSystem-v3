# The core of v3

One C++ library that turns a photo of a medicine packet into the medicines' names. The Crow server, the Android app and the iPhone app all use it. It does what v2's Python server does, step by step:

| Step | v2 | Here |
|---|---|---|
| Reading the text | `rapidocr` 3.10.1, `utils/ocr_engines.py`, `utils/image_processor.py` | `src/ocr.cpp`, `src/core.cpp` |
| Finding the names | `utils/helper/medicine_matcher.py`, `src/label_words.py`, `levenshtein.c` | `src/matcher.cpp`, `src/label_words.cpp`, `src/levenshtein.c` |
| Asking openFDA, choosing the label | `fda_client.py`, `drug_information.py`, `synonym_resolver.py` | `src/labels.cpp` |
| Splitting the label text | `label_text.py` | `src/label_text.cpp` |
| Python's text rules | Python itself | `src/text.cpp` |

The last two label steps are used only to [make the stored descriptions](tools/descriptions/README.md). The server and the apps
look in that file and ask nothing over the internet. v2 stopped asking openFDA too, so its label files named here are in its
history, at commit `ebceac3`.

**It gives v2's results.** On the 143 comparison photos (2026-12-25), scored with v2's own rules:

| | Every medicine right | Some of them | Wrong medicine | Only "Could be X or Y" | Nothing |
|---|---:|---:|---:|---:|---:|
| v2, saved result | 136 | 1 | 0 | 0 | 6 |
| This core | 136 | 1 | 0 | 0 | 6 |

The names and confidence are the same on every photo. The text differs on three; see
[Differences from v2](#differences-from-v2).

## Building

Needs CMake 3.22 or later. On Windows also Visual Studio with C++; for Android the NDK (28.2 was used) and Ninja.
The first command downloads what is needed, checks it against fixed checksums and builds it inside `deps`. Nothing is
installed on the computer. On our laptop this took 13 minutes, with the largest downloads already there.

```powershell
cmake -DPLATFORM=windows-x64 -P deps/build.cmake
```

```powershell
cmake -S . -B build -A x64
```

```powershell
cmake --build build --config Release --parallel
```

For Android, once for `arm64-v8a` and once for `x86_64`. Ninja comes with the Android SDK's CMake.

```powershell
$ndk = "$env:LOCALAPPDATA/Android/Sdk/ndk/28.2.13676358".Replace("\", "/")
```

```powershell
$ninja = "$env:LOCALAPPDATA/Android/Sdk/cmake/3.22.1/bin/ninja.exe".Replace("\", "/")
```

```powershell
cmake -DPLATFORM=android-arm64-v8a "-DANDROID_NDK=$ndk" "-DNINJA=$ninja" -P deps/build.cmake
```

```powershell
cmake -S . -B build-android-arm64-v8a -G Ninja "-DCMAKE_MAKE_PROGRAM=$ninja" "-DCMAKE_TOOLCHAIN_FILE=$ndk/build/cmake/android.toolchain.cmake" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-28 -DANDROID_STL=c++_static -DCMAKE_BUILD_TYPE=Release
```

```powershell
cmake --build build-android-arm64-v8a
```

| Library, without debug information | arm64-v8a | x86_64 |
|---|---:|---:|
| `libmedrec.so` (the core with OpenCV and the rest) | 8.3 MB, 3.3 zipped | 14.6 MB, 5.5 zipped |
| `libonnxruntime.so` (Microsoft's) | 36.3 MB, 13.7 zipped | 45.0 MB, 16.5 zipped |

Android's Gradle plugin removes the debug information itself; before that `libmedrec.so` is over 100 MB.

Another CMake project can `add_subdirectory` this folder and link `medrec_core` (the static library) or `medrec` (a shared
library with only the C interface).

**Apple:** GitHub's Mac builds the core for iOS and runs the app's tests with it. `deps/build.cmake` has a part for it
(`ios-arm64`, `ios-simulator-arm64`, `ios-simulator-x86_64`), used by `build-core.sh` in the iPhone app's folder. See
[its README](../swetsandhya/ios/README.md).

## Testing

```powershell
ctest --test-dir build -C Release --output-on-failure
```

The tests need no network and no photos. They are v2's server tests for matching, label choice, label text, name resolving and
the answer, and new ones for the C interface, the picture formats and odd pictures.

The comparisons with v2 need v2's folder, with its `.venv` and its photos, and change nothing in it. Run them with v2's
Python:

| Command | What it compares |
|---|---|
| `python tools/compare/rules.py --v2 <v2>` | Matching, words, letters and whole lookups, on saved and made-up input. Needs v2 as it was at commit `ebceac3` |
| `python tools/compare/fetch_labels.py <folder>`, then `rules.py --v2 <v2> --labels <folder>` | Label choice and label text, on 800 real labels |
| `python tools/compare/steps.py --v2 <v2> [photos]` | Every reading step, number by number |
| `python tools/compare/photos.py --v2 <v2>` | The 143 photos, scored with v2's rules |
| `python tools/compare/first_lines.py --v2 <v2> --save <file>` | Reading the largest lines first, at full size and shrunk to 1000 pixels |

For one photo: `build\Release\medrec_tool.exe scan photo.jpg`, started in this folder.

## Using it

From C++, `include/medrec/core.h`:

```cpp
auto core = medrec::Core::from_folder("path/to/core");       // once: loads the models
medrec::Scan scan = core->scan_encoded(jpeg_bytes);          // the names; no network
medrec::LabelLookup lookup = core->look_up(scan);
while (const medrec::HttpRequest* request = lookup.next()) {
  lookup.answer(your_fetch(*request));
}
std::string json = medrec::response_json(scan, lookup.results());
```

From Kotlin (through JNI) and Swift, `include/medrec/c_api.h` has the same with plain functions and JSON.

- **The names come first.** `scan` never needs the network. Show its result, then look up the labels.
- **The core fetches nothing itself.** It says which address to fetch and what to do with the answer. The caller must
  respect `delay_ms` and `timeout_ms` (for the whole request), send `Accept: application/json`, follow redirects, unzip the
  body, and tell a timeout from a failed connection, because only the second is tried again. At most 5 requests are made
  for a medicine: up to 3 to RxNav for its US name, then openFDA, twice if the first try fails quickly.
- **Threads.** One core can serve several threads. Photos are read one at a time, as in v2.
- **Pictures.** `scan_encoded` takes JPEG, PNG, WebP, BMP and TIFF and turns them by their EXIF note. For anything else, such as HEIC on
  an iPhone, decode it first and use `scan_pixels` with upright pixels.
- **What is remembered.** Labels and US names are kept in memory. To keep them for the next start, save the text of
  `store().to_json()` (`medrec_store_save`), or give `look_up` a `LabelStore` of your own.
- **Files.** Three models in `models` (32 MB; `deps/build.cmake` fetches them), a fourth for the phones (4.5 MB; [A mix of models](#a-mix-of-models)) and three lists in `data`. The fourth file there, `ingredient_descriptions.db`, is for the server and the apps ([how it is made](tools/descriptions/README.md)); the core does not read it. An app can give
  their contents directly with `medrec::Files` or `medrec_core_create`.

### The largest lines first

Most of the time goes into small print, so a photo can also be read in two steps: the 12 tallest lines, then the rest.
No line is found or read twice, and both steps together take about as long as one.

```cpp
auto steps = core->steps_encoded(jpeg_bytes);      // only opens the picture
auto early = steps->first();                       // finds all lines, reads the tallest
if (early && steps->more() && early->status == medrec::ScanStatus::found) show(*early);
auto scan = steps->full();                         // the rest; replaces the early result
```

In C: `medrec_steps_encoded` or `medrec_steps_pixels`, then `medrec_steps_first`, `_more`, `_full` and `_free`.

- **While `more()` is true, only the names of `found` are worth showing.** `uncertain`, `nothing` and the list `uncertain` must wait
  for the full result. That one can add a medicine, also above the first, raise the confidence, and replace a name that came from a brand.
- **When `more()` is false** after `first()`, there were 12 lines or fewer. The result is final and exactly that of `scan_encoded`.
- **`stop()`** may be called from any thread. It ends the reading before the next group of six lines, and `first()` and `full()` then
  give nothing (`NULL` in C). Finding the lines cannot be interrupted.

On photos (2026-12-25), with v2's rules. "Later added": the early names were right, but the packet has another medicine.

| | First result: right / some / wrong / unsure / nothing | Full result | Same in one step | Names shown early | Taken back | Later added |
|---|---|---|---|---:|---:|---:|
| 143 photos, full size | 130 / 2 / 0 / 1 / 10 | 136 / 1 / 0 / 0 / 6 | 136 / 1 / 0 / 0 / 6 | 63 | 0 | 1 |
| 143 photos, at most 1000 pixels | 127 / 6 / 0 / 0 / 10 | 135 / 2 / 0 / 0 / 6 | 135 / 2 / 0 / 0 / 6 | 62 | 0 | 4 |
| 68 others, full size | 57 / 3 / 0 / 0 / 8 | 65 / 2 / 0 / 0 / 1 | 65 / 2 / 0 / 0 / 1 | 39 | 0 | 2 |
| 68 others, at most 1000 pixels | 59 / 3 / 0 / 0 / 6 | 64 / 2 / 0 / 0 / 2 | 64 / 2 / 0 / 0 / 2 | 40 | 0 | 2 |

The other lines share their groups of six differently than in one step, so letters differ on many photos. No medicine
changed; on one photo the order of two did, and on one the confidence.

### A mix of models

The phone apps use this. It is off by default, and the server does not use it. `Files::rest_model`, or `medrec_core_create_mixed` in C, takes a second, faster recognition model for the lines
after the first 12. It reads them **only if the first result was `found`**, which is when an app may show an early name. Otherwise the
usual model reads them too. The smaller "tiny" model comes with `deps/build.cmake` for Android and iOS. On Windows it needs `-DTINY_MODEL=ON`.

| 211 photos (143 + 68), at most 1000 pixels, then full size if nothing was found | Right | Some | Wrong | Nothing |
|---|---:|---:|---:|---:|
| Small for everything, as in the server | 201 | 4 | 0 | 6 |
| **Tiny for the rest, only after a name (the phone apps)** | 201 | 4 | 0 | 6 |
| Tiny for the rest, always (rejected) | 199 | 4 | 0 | 8 |
| Tiny for finding the lines too (rejected) | 195 | 5 | 2 | 9 |

We worked out the second row from the saved text of the first and third rows. Reading 68 of the photos again gave exactly the
same. The rule was found on these photos, so it still needs a test on new ones. Tiny must not find the lines: it cut
"Betamethasone" in two, and "methasone" was then taken for Methadone. `tools/compare/mixed.py` reads and scores this option.

### `scan_json`

```json
{
  "status": "found",
  "message": "",
  "medicines": [{"name": "Ibuprofen", "confidence": 100, "matchedBy": "ingredient", "printedAs": "ibuprofen"}],
  "uncertain": [],
  "lines": [{"text": "Ibuprofen 400 mg", "score": 0.998, "corners": [[60, 95], [610, 95], [610, 160], [60, 160]]}]
}
```

| `status` | Meaning | v2's server answered |
|---|---|---|
| `found` | `medicines` has at least one | 200 |
| `uncertain` | `message` is "Could be X or Y. Check the packet" | 409 |
| `nothing` | No medicine, or no text | 422 |
| `bad_image` | Not a picture that can be read | 415 |

`response_json` is v2's answer to `/api/upload`, field for field, without the strength. Checking the size and type of an upload stays with the
server; v2 does that in `utils/helper/uploads.py`.

## What it is made of

| | Version | v2 has |
|---|---|---|
| OpenCV | 5.1.0, built here from the source of v2's own wheel | 5.1.0 |
| ONNX Runtime | 1.32.0, Microsoft's build | 1.32.0 |
| Models | The same three files, by checksum; the phones have one more | |
| Clipper | 6.4.2, from pyclipper 1.4.0 | the same |
| PCRE2 10.47, utf8proc 2.11.3, nlohmann/json 3.12.0 | | Python's `re`, `str` and `json` |

Licences and what was reused: [THIRD_PARTY.md](THIRD_PARTY.md).

## Differences from v2

1. **Lines of exactly the same shape.** Lines are read six at a time, sorted by shape. Python leaves the order of equal ones to
   NumPy, whose order depends on the processor; the core keeps them in reading order. A line can then share its group with
   another one and get a slightly different width, which can change a letter. On the 143 photos this changed the text of
   three (`test_06`, `english_040`, `english_048`: four lines, none with a medicine's name) and a score by about 0.001 on
   three (`test_16`, `test_17`, `english_087`). With NumPy told to keep the order (`steps.py --stable`), all six are
   identical, number by number.
2. **Quotes in openFDA's address** are written as `%22` instead of `"`, because not every HTTP library does that itself.
   openFDA gave the same answer to both.
3. **Several lookups at once.** v2 keeps labels in SQLite. The core has a memory store, or takes yours.
4. **Letters.** utf8proc knows a newer Unicode than Python 3.12. Of 286,719 characters, five rare phonetic letters have a
   capital here and not there.
5. **Models are loaded at the start**, not at the first photo.
6. **No strength.** v2 also gave the strength printed next to the name. It was removed because it was sometimes misread. Amounts
   such as "500 mg" are still recognised, so that they are left out when a line is compared with the names.

Known problems, the same as in v2:

- A photo longer than 2,000 pixels that is scaled down to 16 pixels or fewer the other way is an error: C++ throws and C gives `NULL`,
  where v2's server answered 500.
- openFDA has no label for the name asked for some medicines. `dicyclomine` is turned into `dicycloverine`, which is the
  international name and not the US one, and RxNorm turns `mefenamic acid` into `mefenamate`. Both end as "no label".

On Android, OpenCV runs without Intel's IPP and ONNX Runtime uses other instructions, but the 143 photos gave the same text as on
Windows, in the emulator and on a phone. That was before reading in two steps and the mix of models. With those, ten large photos gave the
same names on a phone as on Windows.
