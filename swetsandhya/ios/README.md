# SwetSandhya for iPhone, v3

**This app has never been compiled or run.** It was written on a Windows computer without a Mac, so expect to fix things
before it builds. No result, speed or memory figure in this project comes from an iPhone.

Point the camera at a medicine packet and the phone reads the name itself. What the medicine is for and its warnings then
come from openFDA. There is no server of ours, and without internet the name is still shown. It has the name, look and
screens of v2's iPhone app, and is meant to do what [v3's Android app](../android/README.md) does. That README explains the
reasons and has the measurements, all from Android and Windows.

Swift and SwiftUI, for iOS 17 or later. The reading is done by [the C++ core](../../core/README.md).

## What leaves the phone

**Photos never do.** The app asks two services about a medicine's name, only over https: `rxnav.nlm.nih.gov` for its US name and
`api.fda.gov` for its label. Every other host is refused, also in a redirect. Labels already looked up are kept in the
app's own folder (`labels.json`), which shows what was scanned. The file is left out of backups and goes when the app is deleted.

## Building it on a Mac

Do the steps in order. **Nobody has done them yet**, so one of them may well fail: then go to [If a step fails](#if-a-step-fails). Commands are typed in
the app Terminal. Steps 1 to 5 need no iPhone and no Apple account. On a borrowed Mac, its owner has to type the Mac's password in
step 1, and in step 6 if macOS asks.

1. **Xcode 16 or later**, from the App Store. It needs macOS 14.5 or later, and newer versions of Xcode need a newer macOS. Open it once, accept the
   licence and let it install the **iOS** part. Then type these; the first asks for the Mac's password:

   ```bash
   sudo xcode-select -s /Applications/Xcode.app
   xcodebuild -version
   ```

   The second must print a version. If it does not, open Xcode again and finish what it asks.
2. **CMake 3.22 or later**, the macOS `.dmg` from [cmake.org](https://cmake.org/download/). Drag it to Applications and open it once. Then, in the Terminal window
   that you will use for steps 4 and 5:

   ```bash
   export PATH="/Applications/CMake.app/Contents/bin:$PATH"
   cmake --version
   ```

   With Homebrew, `brew install cmake` does the same and needs no `export`.
3. **The project.** Put the folder that holds `core` and `swetsandhya` in your home folder, not on the Desktop, in Documents or in iCloud, where signing can fail.
   Keep those two next to each other. If you copy it from another computer, you can leave out `core/build`, `swetsandhya/android` and everything in
   `core/deps` except `build.cmake`. They are large and of no use here.
4. **The core.** Type `cd` and a space, drag the folder `swetsandhya/ios` onto the Terminal window and press Return. Then:

   ```bash
   bash build-core.sh 2>&1 | tee build-core.log
   ```

   It downloads about 300 MB and builds for the iPhone and for the simulator, which can take long. It must end with "Ready. Open SwetSandhya.xcodeproj." After that,
   `Frameworks` holds `medrec.xcframework` and `onnxruntime.xcframework`, and `core/models` holds four `.onnx` files. If it stops, it can be started again
   and goes on with what is missing.
5. **The app and its tests, in the simulator.** See which iPhones the simulator has, and put one of those names in the second command:

   ```bash
   xcrun simctl list devices available
   xcodebuild test -project SwetSandhya.xcodeproj -scheme SwetSandhya -destination 'platform=iOS Simulator,name=iPhone 16' 2>&1 | tee build-app.log
   ```

   If the list has no iPhone, add one in Xcode under Window > Devices and Simulators. It must end with "TEST SUCCEEDED". The 103 tests need no internet.
   If the app builds and only some tests fail, keep the log and go on.
6. **On an iPhone** with iOS 17 or later. The simulator has no camera.
   1. Open `SwetSandhya.xcodeproj`. In Xcode's settings, under Accounts, add an Apple account. A free one is enough; the app then works for 7 days.
   2. Click the blue project icon, then the target SwetSandhya, then Signing & Capabilities, and choose your team. If Xcode says that the bundle identifier is not
      available, add something of your own to its end.
   3. Connect the iPhone with a cable, unlock it and tap Trust. Turn on Settings > Privacy & Security > Developer Mode, which restarts the phone.
   4. Choose the iPhone at the top of Xcode and press Run. If the phone refuses to open the app, allow it in Settings > General > VPN & Device
      Management. If Xcode says that it does not support the phone's iOS version, it needs a newer Xcode.
7. **Try it**, with the list in [What to try](#what-to-try).

On a borrowed Mac, remove your Apple account from Xcode when everything is done and the logs are sent, and delete the project folder.

### If a step fails

Stop at the first step that fails, because later ones will fail for the same reason. Please send:

- the number of the step, and what you saw, with a screenshot if it was in Xcode or on the phone;
- `build-core.log` for step 4, or `build-app.log` for step 5, whole and not only the last lines. Both are in `swetsandhya/ios`;
- for a build error in step 6, the text of the error: in Xcode's Report navigator (the last tab on the left), choose the build and Export;
- for steps 1 to 3, what these print: `sw_vers`, `uname -m`, `xcodebuild -version`, `cmake --version`. The log of step 4 begins with them;
- every file that you changed to get further.

If only a download broke off, run the same command again. That writes over the log, so copy it first if you want to send it.

The logs contain the Mac's user name in folder paths. Leave `core/deps` as it is until the problem is solved, because more details are kept there.

### What to try

- **The time from the tap to the name**, in the real app, on a packet with much small print. Also the time until the line above "Scan another" no longer
  says "Still reading the packet". Press Stop in Xcode first and open the app from the phone's own screen. Do not record the screen: on Android
  that alone made a scan much slower. Use a stopwatch, and scan each packet a few times.
- **The camera makes way.** While a photo is read, that photo must stand still in the camera's place and the light must be off. When all is read or the scan
  is stopped, the live picture and the light must come back, without a black moment between. Try it with the light on.
- Quick changes: stop a scan and start the next at once (is that photo bright and sharp?), leave the app during a scan and come back, "Too dark" with
  "Scan anyway" (cover the lens a little), and close the sheet while it still says "Still reading the packet".
- What the movements cost: the brackets, the ring round the shutter, and the small wheel beside "Fetching information from openFDA". In Xcode, look at the app's CPU use
  (Debug navigator) while the wheel turns, and in Instruments at the main thread during a scan. On Android movements had doubled the time to the name.
- The memory that Xcode shows while a photo is read (Debug navigator, Memory).
- Stopping a scan halfway, a scan without internet and then "Try again", and "Choose a photo".
- Whether the result sheet stays open while more is read.

### Where the libraries come from

Looked up on 2026-12-26, but not downloaded or tried:

| Library | For iOS |
|---|---|
| ONNX Runtime 1.32.0 | Microsoft's own iOS build, inside its [NuGet package](https://www.nuget.org/packages/Microsoft.ML.OnnxRuntime/1.32.0). CocoaPods, where Microsoft's guide points, stops at 1.30.0 |
| OpenCV 5.1.0 | Built from the same source and with the same options as for Android. OpenCV also offers a ready [iOS framework](https://github.com/opencv/opencv/releases/tag/5.1.0), which is not used because its options differ |
| PCRE2 10.47, utf8proc 2.11.3 | No ready iOS build was looked for. Built from the same source as elsewhere |
| JSON for Modern C++ 3.12.0, Clipper 6.4.2 | Source code only |

If the ONNX Runtime package does not work, build version 1.32.0 from
[its source](https://github.com/microsoft/onnxruntime/tree/v1.32.0) with
`python3 tools/ci_build/github/apple/build_apple_framework.py tools/ci_build/github/apple/default_full_ios_framework_build_settings.json`
and put the resulting `onnxruntime.xcframework` in place of the other.

## Most likely to need fixing

1. **`build-core.sh` and the iOS part of `core/deps/build.cmake`.** OpenCV is built with CMake's own iOS support, not with OpenCV's own script.
   The folder names inside Microsoft's package are partly assumed; the script stops with a message if they differ.
2. **Linking.** The list of Apple frameworks under "Other Linker Flags" comes from ONNX Runtime 1.30.0 and OpenCV's build files. "Undefined
   symbol" means that one is missing.
3. **Swift errors.** The code was only checked for its grammar, not for types or for the rules about threads. In step 5 they show as "error:" with a file and a line.
4. **The camera coming back.** The photo makes room when Apple's preview layer says that it shows a picture (`isPreviewing`), or after two seconds. How exact that is, only a phone shows.
5. **The result sheet.** It must stay open and update in place while the rest is read and labels arrive.
6. **The tests of redirects** in `LabelWebTests`. They depend on how Apple's test hook behaves.
7. **Shrinking.** The averaging is a copy of Android's, but Apple opens JPEG files itself, so pixels can differ a little. Repeat
   the 143 comparison photos before giving any accuracy for the iPhone.

## How it works

| File | What it does |
|---|---|
| `Core/MedrecBridge.mm`, `Core/NativeCore.swift` | The core's C interface for Swift. Each object frees what it owns |
| `Core/MedicineCore.swift`, `Core/Shared.swift` | One core for the whole app: loading, reading, looking up, saving labels, freeing memory |
| `Core/LabelWeb.swift` | The two hosts, time limits, redirects |
| `Camera/CameraController.swift` | The camera and its light: on, off, paused, taking a photo. Only the newest wish counts |
| `Models/Photo.swift`, `Models/Pixels.swift` | Cropping, shrinking, turning upright |
| `Screens/ScannerModel.swift` | The steps of a scan and what the screen shows |

- **What is read.** The part inside the brackets with an 8% margin, or the part chosen from a library photo, shrunk to 1000 pixels on its longest
  side. Only if that has no medicine, the whole camera photo, or the chosen part, is read in full.
- **Largest lines first.** Their name is shown at once and looked up while the rest is read. A line above "Scan another" says how far the reading is.
- **The camera is off while a photo is read,** and so is the light. The photo stands in its place, also a library photo, until the live picture is back. On Android the running
  camera slowed the reading much. Leaving the app turns the light off for good, as in v2.
- **Movements use only SwiftUI's own effects** (moving, scaling, turning). Apple says that these run
  [off the main thread](https://developer.apple.com/videos/play/wwdc2023/10156/), while a shape that changes is
  [updated by the app for every frame](https://developer.apple.com/documentation/swiftui/animatable). What they cost here was not measured.
- **Two models read the lines.** The small one finds all lines and reads the 12 largest. If they give a name, the faster tiny one reads the rest. If not, the small one
  does. It is always so; there is no switch. The reason and the measurements, none from an iPhone, are under "A mix of models" in
  [the core's README](../../core/README.md). If one of the four models is missing, no photo can be read.
- **No strength and no match percentage** are shown. Read the strength from the packet. The voice says if a name was not read clearly.
- **Stopping.** The shutter stops a scan, and closing the sheet stops what is still being read. The next scan waits until the core has stopped.
- **Memory.** The models are loaded when the app opens, and freed on a memory warning once no scan or lookup uses them.
- **Debug builds are optimised too,** because shrinking a photo goes over every pixel in Swift.

The app has not been prepared for the App Store. The licences of the parts made by others are in `licences.txt` inside the app, but no screen shows them.
