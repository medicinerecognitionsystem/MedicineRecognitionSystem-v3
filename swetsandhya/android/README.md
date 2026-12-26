# SwetSandhya for Android, v3

Point the camera at a medicine packet, and the phone reads the name itself. It then asks openFDA what the medicine is for and
who should avoid it. The app does not need our server, and without internet it still shows the name.

It looks like v2's app. The reading is done by [the C++ core](../../core/README.md), with the same RapidOCR models and name
matching as v2's server, and one smaller model for the small print.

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
when one of these two redirects to it. The app has no analytics.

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

`connectedDebugAndroidTest` installs on every connected device. To use only one, set `ANDROID_SERIAL` to its name in `adb devices`.

## How it works

| File | What it does |
|---|---|
| `cpp/jni.cpp`, `data/NativeCore.kt` | The core's C interface for Kotlin |
| `data/MedicineCore.kt`, `data/Shared.kt` | One core for the whole app: loading, scanning, looking up, saving labels, freeing memory |
| `data/LabelWeb.kt` | The two hosts, time limits, redirects |
| `data/Photo.kt`, `data/Shrink.kt` | Cropping, shrinking, dark and blurred |
| `ui/ScannerViewModel.kt` | The steps of a scan and what the screen shows |

**The largest lines come first.** The core finds all the lines, reads the 12 tallest and gives an early result. If it has a
name, the app shows it at once and asks openFDA while the smaller lines are being read. Any other early result, such as "Could
be X or Y", is not shown. A line above the button says "Still reading the packet", then "Whole packet read" or "Also in the
packet: Clavulanic Acid". An added medicine appears below the others. If the rest cannot be read, the name stays with
"Couldn't read the rest of the packet".

**A smaller model reads the rest, once there is a name.** The small PP-OCRv6 model finds the lines and reads the 12 largest. If
they give a name, the tiny model reads the others, which is much faster. If not, the small model reads them too, because tiny
would miss some names. On 211 photos the names were the same as with the small model alone
([the core's README](../../core/README.md#a-mix-of-models)). This still needs a test on new photos, because tiny could misread a
second medicine in small print.

**Labels follow the names.** "Fetching information from openFDA" stands where the purpose and warnings will be. If they cannot be fetched, the
name stays with the reason and "Try again", which does not read the photo again. When a medicine is added, its lookup waits for the first
one, so no label is fetched twice.

**Strengths and match percentages are not shown.** The strength was sometimes misread, so read it from the packet. When a result
is read aloud, it says if a name was not read clearly. A name can be wrong even without that warning.

**The camera is off while a photo is read.** The photo takes its place, and the camera and light come back about 0.7 seconds after
the reading ends. The brackets and the spinner move 25 times a second, with their own clock (`ui/ScanMotion.kt`). Compose's
own animations drew 90 times a second, which alone doubled the time to the name. The core gets the smaller photo as pixels, not as a
file.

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
known only after reading, so that message has no "Scan anyway".

**A scan can be stopped** with the shutter or Back. Closing an early result stops the rest too. The core stops after the
lines it is at, or once all lines are found: 0.6 and 1.4 seconds on the phone. The next scan can wait that long.

**Time limits.** The core sets them for whole requests, and the app keeps them, so a connection that trickles ends too. A failed
request is tried once more, one that took too long is not.

**Memory.** The models are loaded when the app opens and freed when Android asks for memory while the app is in the background.
Photos over 25 megapixels are made smaller first, because the core opens a photo in full.

**Reading aloud** starts with the name, goes on with the label when it is there, and says "The packet also has ..." for a medicine that is added. Stopping it also stops what would follow.

The app always uses its light colours, also when the phone is set to dark.

## Speed

Measured on one phone, except where the table says emulator: an OPPO A5 Pro (CPH2711, Snapdragon SM6115, 8 GB, Android 17).

**From the tap to the name,** in the app with a saved photo in place of the camera's: median 6.0 seconds (5.4 to 7.3). With the
camera left on and the faster animation it was 12.9 (11.0 to 14.2). Recording the screen makes a scan slower.

**One real packet,** a worn strip with ibuprofen and paracetamol, scanned four times: median 5.6 seconds to the name (5.5 to 6.3),
and 5.6 to 7.3 for the whole packet. Each scan showed both medicines.

**Reading alone,** without the camera, on ten saved photos of 1600 pixels shrunk to 1000. Medians of the eight whose largest lines
give a name:

| | First name | Whole packet read |
|---|---:|---:|
| Tiny model for the rest (now) | 3.9 s | 5.6 s |
| Small model for everything | 3.9 s | 10.1 s |

The other two took about 13 seconds both ways. The peak was 465 to 471 MB of memory, about 10 MB more than with the small model alone.

**The 143 photos in full size,** with the small model alone (medians):

| | Seconds, web photo | Seconds, phone photo | Slowest | Models load | Memory, at most |
|---|---:|---:|---:|---:|---:|
| OPPO CPH2711 (Snapdragon SM6115, 8 GB, Android 17, `arm64-v8a`) | 3.2 | 12.1 | 22.1 | 1.9 s | 742 MB |
| Emulator on a busy laptop (`x86_64`, Android 17), not a phone's speed | 3.3 | 9.6 | 17.0 | 0.8 s | 638 MB |

The phone read for 14 minutes without a break and warmed from 32 to 40 °C, which probably made the last photos slower. A single scan on
a cool phone should be faster, but we have not measured that.

## Known gaps

- On the real phone we tried the 143 photos, the light, the camera button, "Too dark", two packets with their labels, and a scan in
  airplane mode. "Try again", the gallery and rotation were tried only in the emulator.
- One real packet was timed. That says nothing about accuracy.
- A photo without a medicine takes longest, because it is read twice.
- The licences of the parts made by others are in the app as `assets/licences.txt`, but no screen shows them.
