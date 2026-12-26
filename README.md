# Medicine Recognition System

Photograph a medicine packet; get back what the medicine is for and who should
avoid it.

**This is v3, an experiment.** It asks one question: can the phone do all the work, without
a server of ours? For that, v2's steps were rewritten as one C++ core. Two things use it:

- **SwetSandhya**, the phone app in `swetsandhya/`. It reads the packet on the phone and then
  asks openFDA itself.
- **RxIntel**, the web page. It looks the same as v2's and gets its answers from a small C++
  server made with [Crow](https://crowcpp.org).

The names, the design and the matching rules are v2's. So are the reading models, but the phone app
also uses a smaller one.

On 143 photos of packets with English names, unseen while the matcher was written:

| | v2 | v3, web page | v3, Android app |
| --- | ---: | ---: | ---: |
| Every medicine right | 136 (95%) | 136 (95%) | 135 (94%) |
| Some right, none wrong | 1 | 1 | 2 |
| A wrong medicine named | 0 | 0 | 0 |
| Nothing found | 6 | 6 | 6 |

**The correct answers were read from the photos by Claude, an AI model, and no person has checked
them yet.** Treat these figures as provisional.

## What changed from v2

| | v2 | v3 (this) |
| --- | --- | --- |
| Reading and matching | Python, with RapidOCR | The same steps, in C++. The app adds a smaller model |
| Server | FastAPI, for the page and the apps | Crow, for the page only |
| Phone app | Sends the photo to the server | Reads the photo itself; it never leaves the phone |
| Without internet | The app cannot scan | The app names the medicine, without its label |
| Name on the phone | A quick read, then the server confirms it | The 12 largest lines are read first, then the rest |
| Uploaded photos | Kept on the server | Not kept |

Because the app needs no server, v2's address sheet and "Not confirmed yet" are gone.
"Could be X or Y" stays.

---

## Read this before using it on a real medicine

**This tells you what a medicine probably is. It does not tell you what to
take.** The text can be misread, the closest name is not always the right one, and openFDA
describes US products, which may differ from the packet in your hand.

So: **always check the packet before acting on anything this returns.** It is a reading aid,
not medical advice, and it does not replace a pharmacist.

The strength is not shown, because it was sometimes misread. Read it from the packet. When the
result is read aloud, it says if a name was not read clearly. Without that caution a name can
still be wrong.

---

## How it fits together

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
                  choose the label   says what to ask, and reads the answer
                                |
                                v
           the server or the app asks over https:
           RxNav (the US name), then openFDA (the label)
```

The core never uses the network itself. It gives the names first, then says which address to
fetch. So the app can show a name while the label is still on its way.

| Folder | What is in it |
|---|---|
| `core/` | The C++ library, its tests, and the comparisons with v2. [README](core/README.md) |
| `server/` | The Crow server and the web page. [README](server/README.md) |
| `swetsandhya/android/` | The Android app, in Kotlin. [README](swetsandhya/android/README.md) |
| `swetsandhya/ios/` | The iPhone app. **It is written, but has never been compiled or run** |

---

## Building and running

Only Windows was tried for the core, the server and the Android build. The first build
downloads the libraries and models, checks them against fixed checksums and puts them inside the
project. Nothing is installed on the computer.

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

The first command took 13 minutes on the project's laptop, most of it OpenCV. To read one photo:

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

---

## Testing

| In | Command | Needs |
|---|---|---|
| `core` | `ctest --test-dir build -C Release --output-on-failure` | Nothing else |
| `server` | `ctest --test-dir build -C Release --output-on-failure` | Node 22 or later for the page's tests |
| `swetsandhya/android` | `.\gradlew testDebugUnitTest lintDebug` | No phone |
| `swetsandhya/android` | `.\gradlew connectedDebugAndroidTest` | A phone or an emulator |

None of the first three uses the network or the photos. Each README also explains how to repeat the
comparison with v2, which needs v2's folder and its photos.

---

## Results

**The web page gives v2's answers.** On all 143 photos the server's whole answer was the same as v2's.

**The Android app trades one photo for time.** It shrinks a photo to 1000 pixels before reading it, and
reads it in full size only if nothing was found. On one photo it then missed the second medicine.
These shrunken photos were scored on the laptop.

**The phone apps mix two reading models.** v2's model, PP-OCRv6 small, finds all the lines and reads the 12
largest. If they give a name, the lighter PP-OCRv6 tiny reads the rest. Otherwise small does. The web page
uses only small. By the saved text of all 211 photos with English names, the mix gives the same names as small
alone, and a sample of 72 scans on the laptop agreed. There was no full new run. The rule was found on these
same photos, so new ones are needed as proof.

The fastest mix was rejected. When tiny also found the lines, Betamethasone became Methadone, a different
medicine, on two photos.

**v3 is not measurably faster than v2 on the laptop.** Both servers were timed in turn, and the
ranges overlap. v3 used less memory: 411 MB at most, against 526 MB.

**On a phone, the name comes about 6 seconds after the tap.** Measured in the real app on an OPPO A5 Pro, a budget
phone, with two saved photos of camera size:

| | Tap to the name, median | Whole packet read |
|---|---:|---:|
| Camera and fast animation running while reading | 12.9 s | about 15 to 17 s |
| Now | 6.0 s | about 8 to 9 s |

One real packet, a worn strip with ibuprofen and paracetamol, was scanned four times: the name came after 5.6 seconds
(median), and the whole packet was read after 5.6 to 7.3. About 1.2 seconds of that is taking the photo.

**The camera and its light stop while a photo is read.** Our first tests timed only the reading, without the app's
screen, and so missed the main cause of the wait: the live camera and an animation drawn 90 times a second slowed
the reading down. The animation is now drawn 25 times a second.

**Reading only, without the app's screen,** the mix of models read ten large saved photos sooner. For the eight whose
largest lines gave a name, everything was read after 5.6 seconds instead of 10.1 (medians), and the name came after 3.9
both ways. The other two gained nothing. A user waits longer than these times.

Every photo's answer and all the times are in the
[Performance](https://github.com/medicinerecognitionsystem/MedicineRecognitionSystem-Performance) repository.
Pictures of the page and the app are in
[Screenshots](https://github.com/medicinerecognitionsystem/MedicineRecognitionSystem-Screenshots).

---

## Limits

- **The app has been tried on only one real packet.** Those four scans show how long it takes, not how often it is right.
- **Only one phone was tried.** A photo without a medicine takes longest, because it is read twice.
- **The iPhone app has never been compiled or run.**
- **The photos are mostly Indian packets,** and only 32 of the 143 are larger than 1000 pixels. They say
  little about large camera photos.
- **Some medicines are named without a label,** because openFDA does not know the name that is asked. For
  example, `dicyclomine` is looked up as `dicycloverine`. v2 does the same.
- **The server is for a trusted network.** It has no sign-in, no https and no limit on how many photos are sent.
- **The app is large:** the test build for two kinds of processor was about 105 MB, before the
  tiny model added 4.5 MB.

---

## License

Free for personal, non-commercial use. You may use, study and modify this
software for yourself, but you may not use it commercially, and you may not
share or publish it, in its original form or modified. See [LICENSE](LICENSE)
for the full terms.

Work by others keeps its own licence: [core/THIRD_PARTY.md](core/THIRD_PARTY.md) and
[server/THIRD_PARTY.md](server/THIRD_PARTY.md).

## Contributors

- Manish Majhi
