# Medicine Recognition System v3

Take a photo of a medicine packet to see what the medicine is for and who should avoid it.

This is the fourth version. [v2](https://github.com/medicinerecognitionsystem/MedicineRecognitionSystem-v2) is rewritten in C++, so the
phone can read the packet itself, without our server. The same C++ core runs in two places:

- **SwetSandhya**, the phone app in `swetsandhya/`. It works without internet: it reads the packet on the phone
  and carries the descriptions.
- **RxIntel**, the web page. It looks the same as v2's and uses a small C++ server made with
  [Crow](https://crowcpp.org).

Results on 143 photos of packets with English names. None was used while writing the name matching.

| | v2 | v3, web page | v3, Android app |
| --- | ---: | ---: | ---: |
| Every medicine right | 136 (95%) | 136 (95%) | 135 (94%) |
| Some right, none wrong | 1 | 1 | 2 |
| A wrong medicine named | 0 | 0 | 0 |
| Nothing found | 6 | 6 | 6 |

Claude, an AI model, read the correct answers from the photos, and Manish Majhi then checked all 143 by
comparing each photo with the saved answer. The [website](https://medicinerecognitionsystem.github.io) compares all the versions.

**This is not medical advice.** The program can misread a packet or pick the wrong name, and a wrong
answer looks just like a right one. The label information is for US products, which may differ from
yours. Always read the packet, and ask a pharmacist or doctor if you are unsure.

Strengths are not shown, because they were sometimes misread. When a result is read aloud, it says if a name
was not read clearly.

## What changed from v2

| | v2 | v3 (this) |
| --- | --- | --- |
| Reading and matching | Python, with RapidOCR | The same steps, in C++. The app adds a smaller model |
| Server | FastAPI, for the page and the apps | Crow, for the page only |
| Phone app | Sends the photo to the server | Reads the photo itself; it never leaves the phone |
| Without a connection to the server | The app cannot scan | The app does everything |
| Name on the phone | A quick read, then the server confirms it | The 12 largest lines are read first, then the rest |
| Uploaded photos | Kept on the server | Not kept |

## How it works

```
        web page (RxIntel)                 phone app (SwetSandhya)
               |  photo                            |  photo, stays on the phone
               v                                   |
        server/  Crow, C++                         |
               |                                   |
               +----------------+------------------+
                                v
                  core/  the C++ core
                  read the text      RapidOCR's steps, ONNX Runtime, OpenCV
                  find the names     v2's rules and name lists
                                |
                                v
                  core/data/ingredient_descriptions.db
                  the stored descriptions, an SQLite file
```

Nothing here uses the internet. The descriptions were made beforehand from openFDA's drug labels
([how](core/tools/descriptions/README.md)), with the core's own rules for label text.

| Folder | What is in it |
|---|---|
| `core/` | The C++ library, its tests, and the comparisons with v2. [README](core/README.md) |
| `server/` | The Crow server and the web page. [README](server/README.md) |
| `swetsandhya/android/` | The Android app, in Kotlin. [README](swetsandhya/android/README.md) |
| `swetsandhya/ios/` | The iPhone app. Not tried on an iPhone yet. [README](swetsandhya/ios/README.md) |

## Building and running

We have built the core, the server and the Android app on Windows only. The first build downloads the libraries
and models into the project folder and checks them. It installs nothing on the computer.

### 1. The core

Needs CMake 3.24 or later (for the server) and Visual Studio with C++. In `core`:

```powershell
cmake -DPLATFORM=windows-x64 -P deps/build.cmake
```

```powershell
cmake -S . -B build -A x64
```

```powershell
cmake --build build --config Release --parallel
```

The first command took 13 minutes on our laptop. To read one photo:

```powershell
build\Release\medrec_tool.exe scan photo.jpg
```

### 2. The server and the web page

Needs the first command above. In `server`:

```powershell
cmake -S . -B build -A x64
```

```powershell
cmake --build build --config Release --parallel
```

```powershell
build\Release\medrec_server.exe
```

Then open http://localhost:8003. The server listens only to this computer unless told otherwise. Its
options are in [its README](server/README.md#running).

### 3. The Android app

Needs JDK 17, Android SDK 36, its CMake 3.22.1 and NDK 28.2.13676358. First build the core's
libraries for Android, with the commands in [the core's README](core/README.md#building). Then, in
`swetsandhya/android`, with a phone connected or an emulator running:

```powershell
.\gradlew installDebug
```

Android 9 or later. The app has no address to set.

## Testing

| In | Command | Needs |
|---|---|---|
| `core` | `ctest --test-dir build -C Release --output-on-failure` | Nothing else |
| `server` | `ctest --test-dir build -C Release --output-on-failure` | Node 22 or later for the page's tests |
| `swetsandhya/android` | `.\gradlew testDebugUnitTest lintDebug` | No phone |
| `swetsandhya/android` | `.\gradlew connectedDebugAndroidTest` | A phone or an emulator |

The first three need no network and no photos. Each folder's README explains how to repeat the comparison with v2.

## Results

**Web page.** It gave the same answers as v2 on all 143 photos. It was not measurably faster on a laptop, but used
less memory: 411 MB at most, against 526 MB.

**Android app.** It shrinks each photo to 1000 pixels to save time, and reads it in full size only if it found
nothing. This cost one photo, where it missed the second of two medicines. We scored the smaller photos on a laptop.

**Time on a phone.** The name appears about 6 seconds after the tap. We measured this in the app on an OPPO A5 Pro, a
budget phone, with two saved photos:

| | Tap to the name, median | Whole packet read |
|---|---:|---:|
| Camera left on, animation at 90 frames a second | 12.9 s | about 15 to 17 s |
| Camera off, animation at 25 frames a second (now) | 6.0 s | about 8 to 9 s |

The live camera and the animation were using much of the phone's processor, so the app now stops the camera while it
reads. We also scanned six real packets, ten scans in all, without internet. Every name was right. The name came after 5.9
seconds (median). Two scans took about 11 seconds.

**Descriptions.** The app finds a stored description in about 1 millisecond. Asking openFDA from the same phone took 1.1 seconds
for one ingredient (median).

**Two reading models.** The app uses PP-OCRv6 small, v2's model, to find the lines and read the 12 largest. If they
contain a medicine name, the lighter PP-OCRv6 tiny reads the rest. On eight large photos this cut the time to read all
the text from 10.1 to 5.6 seconds (medians, without the camera or the app's screen). Two other photos were no faster.

We checked this on the saved text of 211 photos and on 72 sample scans, and the names stayed the same. It still needs a
full test on new photos. Letting tiny find the lines too was faster, but it turned Betamethasone into Methadone, a
different medicine, on two photos.

Every photo's answer and all the times are in the
[Performance](https://github.com/medicinerecognitionsystem/MedicineRecognitionSystem-Performance) repository.
Pictures of the page and the app are in
[Screenshots](https://github.com/medicinerecognitionsystem/MedicineRecognitionSystem-Screenshots).

## Limits

- **The Android app has been tried on six real packets, on one phone.**
- **The iPhone app has not been tried on an iPhone yet.** It passes its tests in a simulator, which has no camera.
- **A photo without a medicine takes longest,** because it is read twice.
- **The photos are mostly Indian packets,** and only 32 of the 143 are larger than 1000 pixels. Large camera
  photos may give different results.
- **Some medicines have no description.** The program knows 1,943 ingredient names and describes 1,107. For 718 of the
  others openFDA has no usable label; many, such as domperidone and cinnarizine, are not sold in the US. For 118 the label
  does not fit the ingredient, so none is shown.
- **The descriptions are from 25 December 2026.** The app shows that date. New ones come only with a new version of the app
  ([how they are made](core/tools/descriptions/README.md)).
- **The server is for a trusted network.** It has no sign-in, no https and no limit on how many photos are sent.
- **The app is large,** about 110 MB for the test build.

## License

Free for personal, non-commercial use. You may use, study and modify the software for
yourself. You may not use it commercially, or share or publish it, modified or not. The full
terms are in [LICENSE](LICENSE).

Work by others keeps its own licence: [core/THIRD_PARTY.md](core/THIRD_PARTY.md) and
[server/THIRD_PARTY.md](server/THIRD_PARTY.md).

## Contributors

- Manish Majhi
