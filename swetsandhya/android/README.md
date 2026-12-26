# SwetSandhya for Android, v3

Point the camera at a medicine packet and the phone reads the name itself. What the medicine is for and its warnings
then come from openFDA. There is no server of ours: the app needs no computer beside it, and without internet it still
names the medicine.

It keeps the name and look of v2's app. Inside, v2's photo upload is replaced by [the C++ core](../../core/README.md), which
runs the same RapidOCR models and the same name matching as v2's server, and one smaller model for the small print.

Kotlin, Jetpack Compose and CameraX. Android 9 (API 28) or later, on `arm64-v8a` (phones) and `x86_64` (emulators).

Pictures of every screen, taken in the emulator: [docs/screenshots](docs/screenshots). For `uncertain`, `no-text`, `too-dark` and
`too-blurry` a picture was made or altered on purpose.

## What leaves the phone

**Photos never do.** The app contacts two services, only over https:

| Host | What it is asked | When |
|---|---|---|
| `rxnav.nlm.nih.gov` (US National Library of Medicine) | The US name of a medicine | A name is new to this phone |
| `api.fda.gov` (openFDA) | The label of that medicine | A label is new to this phone |

They see the medicine's name and, like any website, the phone's internet address. `LabelWeb` refuses every other host, also
when one of these two redirects to it. The app has no analytics, and ML Kit, which reported usage figures to Google, is gone.

Labels already looked up are kept on the phone in the app's own folder (`labels.json`), so the same medicine needs no internet
the next time. The file shows which medicines were scanned. It is not backed up, and clearing the app's storage deletes it.

## Building

Needs JDK 17, Android SDK 36, its CMake 3.22.1 and NDK 28.2.13676358.

1. Build the core's libraries for both kinds of processor, once: the two `deps/build.cmake` commands for Android in
   [the core's README](../../core/README.md#building). They also download the four models. The build stops with a message if
   something is missing.
2. Set `JAVA_HOME` to the JDK 17 and `ANDROID_HOME` to the SDK.
3. In this folder:

```bash
./gradlew assembleDebug     # app/build/outputs/apk/debug/app-debug.apk
./gradlew installDebug      # on a connected phone or a running emulator
```

Gradle compiles the core itself. Debug builds use an optimised core too, because a scan would otherwise take minutes.

## Testing

```bash
./gradlew testDebugUnitTest lintDebug assembleDebug
```

These need no phone. The next ones need a phone or an emulator:

```bash
./gradlew connectedDebugAndroidTest
```

runs the real core through JNI: reading a name, nothing found, a label, saved labels, what is asked again, and which model reads the smaller lines.

```bash
./gradlew assembleDebug assembleDebugAndroidTest
<v2>/.venv/Scripts/python tools/comparison_photos.py --v2 <v2> --device emulator-5554 --save results.json
```

reads the 143 comparison photos on the device in full size, without the app's shrinking, and scores them with v2's rules. `<v2>` is v2's folder with its photos.

Results on 2026-12-25, the same on the phone and in the emulator:

| | Every medicine right | Some of them | Wrong medicine | Only "Could be X or Y" | Nothing |
|---|---:|---:|---:|---:|---:|
| v2's server | 136 | 1 | 0 | 0 | 6 |
| This app's library | 136 | 1 | 0 | 0 | 6 |

Every name and match is v2's, and all text is the same as the core's on Windows.

| | Seconds, web photo | Seconds, phone photo | Slowest | Models load | Memory, at most |
|---|---:|---:|---:|---:|---:|
| OPPO CPH2711 (Snapdragon SM6115, 8 GB, Android 17, `arm64-v8a`) | 3.2 | 12.1 | 22.1 | 1.9 s | 742 MB |
| Emulator on a busy laptop (`x86_64`, Android 17), not a phone's speed | 3.3 | 9.6 | 17.0 | 0.8 s | 638 MB |

The seconds are medians. The phone read for 14 minutes without a break and warmed from 32 to 40 °C (battery 43 to 41%, battery saver
off). Compared with Windows on the same photos, the last third took about 45% longer than the first two thirds, probably from
the heat. The phone photos came last, so a single scan on a cool phone should be faster than 12 seconds. That was not measured.

`connectedDebugAndroidTest` installs on every connected device. To use only one, set `ANDROID_SERIAL` to its name in `adb devices`.

## How it works

| File | What it does |
|---|---|
| `cpp/jni.cpp`, `data/NativeCore.kt` | The core's C interface for Kotlin |
| `data/MedicineCore.kt`, `data/Shared.kt` | One core for the whole app: loading, scanning, looking up, saving labels, freeing memory |
| `data/LabelWeb.kt` | The two hosts, time limits, redirects |
| `data/Photo.kt`, `data/Shrink.kt` | Cropping, shrinking, dark and blurred |
| `ui/ScannerViewModel.kt` | The steps of a scan and what the screen shows |

**The largest lines come first.** The core finds all lines, reads the 12 tallest and gives an early result. If it has a name, the name is shown at
once and openFDA is asked, while the smaller lines are still being read. Anything else early, such as "Could be X or Y", is not shown. A line above
the button says "Still reading the packet", then "Whole packet read" or "Also in the packet: Clavulanic Acid". It is outside the
part that scrolls, because a long label would hide it, and it stays, so that the sheet does not move. A medicine that is added comes below
the ones on screen. If the rest cannot be read, the name stays with "Couldn't read the rest of the packet".

**A smaller model reads the rest, once there is a name.** The small PP-OCRv6 model always finds the lines and reads the 12 largest. If they give
a name, the tiny one reads the remaining lines, which is much faster. Otherwise the small one reads them too, because tiny would miss
some names. On 211 photos the names are the same as with the small model for everything
([the core's README](../../core/README.md#a-mix-of-models)). The rule was found on these photos, so new ones are needed as proof: tiny could misread
a second medicine in small print.

**Labels follow the names.** "Fetching information from openFDA" stands where the purpose and warnings will be. If they cannot be fetched, the
name stays with the reason and "Try again", which does not read the photo again. When a medicine is added, its lookup waits for the first
one, so no label is fetched twice.

**No strength and no match percentage are shown.** The strength was sometimes misread, so read it from the packet. When the result is read aloud,
it says if a name was not read clearly. Without that caution a name can still be wrong: a clearly printed name may not be
the medicine in the packet.

**While a photo is read, the phone does little else.** The camera and its light are off and the photo stands in their place. Both come back
when all lines are read or the scan is stopped, about 0.7 seconds later. The brackets and the spinner move 25 times a second, with a clock of their own (`ui/ScanMotion.kt`):
Compose's endless animations drew 90 times a second, and that alone doubled the time to the name. The core gets the shrunk photo as pixels, not as a file.

**A small copy is read first.** A camera photo is cropped to the brackets, with an 8% margin. For a gallery photo you choose the part
yourself, and the rest is not read, because it may be another medicine. That part is shrunk until its longest side is 1000 pixels
(`Photo.READING_EDGE`), by averaging areas, and never enlarged. Only if no medicine is found, the app says "Taking a little longer" and
reads in full: the whole camera photo, or the chosen part of a gallery photo. "Could be X or Y" is not read again.

What shrinking costs, on the 143 photos with the same averaging (32 of them are larger than 1000 pixels):

| | Every medicine right | Some | Wrong | Nothing |
|---|---:|---:|---:|---:|
| Full size | 136 | 1 | 0 | 6 |
| 1000 first, full size if nothing is found (the app) | 135 | 2 | 0 | 6 |

`test_21` loses its second medicine. Reading in two steps gives the same totals, and no early name was taken back.

**Too dark or too blurred** is checked on the part in its full size, before shrinking, with "Scan anyway" beside the advice. That there is no text is now
known only after reading, so it is an answer of its own and has no "Scan anyway".

**A scan can be stopped** with the shutter or Back. Closing an early result stops the rest too. The core stops after the
lines it is at, or once all lines are found: 0.6 and 1.4 seconds on the phone. The next scan can wait that long.

**Time limits.** The core sets them for whole requests, and the app keeps them, so a connection that trickles ends too. A failed
request is tried once more, one that took too long is not.

**Memory.** The models are loaded when the app opens and freed when Android asks for memory while the app is in the background.
Photos over 25 megapixels are made smaller first, because the core opens a photo in full.

**Reading aloud** starts with the name, goes on with the label when it is there, and says "The packet also has ..." for a medicine that is added. Stopping it also stops what would follow.

The look is always light, on purpose, also when the phone is set to dark: white is SwetSandhya's identity.

## Known gaps

- On a real phone (OPPO CPH2711) these were tried: the 143 photos, the light, the camera button, "Too dark", two packets with their labels, and a
  scan in airplane mode, which gave the name and the message. "Try again", the gallery and rotation were tried only in the emulator.
- **Speed on that phone** (2026-12-26, ten saved photos of 1600 pixels shrunk to 1000, both ways in turn in one run, 25 to 31 °C, battery 70%):

  | Median of the eight photos whose largest lines give a name | First name | Whole packet read |
  |---|---:|---:|
  | Tiny model for the rest (now) | 3.9 s | 5.6 s |
  | Small model for everything (before) | 3.9 s | 10.1 s |

  On the other two everything took about 13 seconds both ways. The peak was 465 to 471 MB of memory, about 10 MB more than before. This is the reading alone,
  without the camera.
- **From the tap to the name in the app,** with the camera screen open and a saved photo in place of the camera's (33 to 37 °C): 5.4 to 7.3 seconds, median 6.0.
  It was 11.0 to 14.2, median 12.9, before the camera stopped and the animation got cheaper. Recording the screen makes a scan slower.
- **One real packet,** a worn strip with ibuprofen and paracetamol, scanned four times since: 5.5 to 6.3 seconds to the name, median 5.6, and 5.6 to 7.3 for
  the whole packet. Each scan showed both medicines. It is one packet, so it says nothing about accuracy.
- A photo without a medicine takes longest, because it is read twice.
- The licences of the parts made by others are in the app as `assets/licences.txt`, but no screen shows them.
