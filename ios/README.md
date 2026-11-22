# bh-lab for iPad (AUv3)

As of 2026 the only way to ship a third-party plugin to iPad is **AUv3 as an
App Extension (`.appex`)** inside a container `.app` — Apple docs: "iOS
supports third-party plug-ins built using the latest Audio Unit standard
(AUv3), which is based on the App Extensions model." AUv2 `.component` /
XCFramework files are macOS-only for third parties.

The `.app` does two things:

1. Carries the `.appex`, which is what iPad hosts actually load
   (AUM, GarageBand, Cubasis, BeatMaker, Loopy Pro, Logic Pro for iPad).
2. Acts as a dev/test host — install it on the iPad first so the extension
   gets registered, then the AU shows up in every other AUv3 host.

## What this is

An **AUv3 app extension** (the only third-party plugin form on iPad), built on the
**public `AUAudioUnit` base class** -- the shape of Apple's "Creating custom audio
effects" sample. (The older `AUv3MIDIProcessor`/`AUv3Base`/`AUv3ViewController`
classes are private to Apple's own hosts and are not in the SDK.)

The `.app` does two things:

## Layout

```
ios/
  CMakeLists.txt          iOS build (Xcode generator, iphoneos sysroot)
  auv3/
    BhLabAUv3.h/.mm       AUv3MIDIProcessor over bhl_core (UMP <-> bhl::Event)
  ui/
    BhLabUIView.h/.mm     UIKit port of bhl_gui.mm (drawing is the TODO)
    BhLabViewController.mm AUv3ViewController wrapper
  compat/bhl_gui_stub.mm  no-op gui* symbols until the UIKit port lands
  host/HostApp.swift      minimal container app (launch = registration)
  Info.appex.plist        NSExtension com.apple.AudioUnit-UI + AudioComponents
  Info.app.plist          container app plist
```

## Building (macOS, full Xcode — the CLI tools alone lack the iOS SDKs)

Simulator:

```sh
cmake -S ios -B build-ios-sim -G Xcode \
  -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_SYSTEM_PROCESSOR=arm64 \
  -DCMAKE_OSX_SYSROOT=iphonesimulator \
  -DCMAKE_OSX_DEPLOYMENT_TARGET=16.4
cmake --build build-ios-sim --config Release
```

Device (ad-hoc or development signing):

```sh
cmake -S ios -B build-ios-device -G Xcode \
  -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_SYSTEM_PROCESSOR=arm64 \
  -DCMAKE_OSX_SYSROOT=iphoneos \
  -DCMAKE_OSX_DEPLOYMENT_TARGET=16.4 \
  -DCMAKE_XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY="Apple Development" \
  -DCMAKE_XCODE_ATTRIBUTE_DEVELOPMENT_TEAM="<TEAM_ID>" \
  -DCMAKE_XCODE_ATTRIBUTE_CODE_SIGN_STYLE=Automatic
cmake --build build-ios-device --config Release
```

Gotcha: the bundle ids `com.mayreh.bhlab.host` *and*
`com.mayreh.bhlab.host.appex` must exist in Apple Developer > Identifiers
before Automatic signing can find a profile.

## Installing on the iPad

```sh
xcrun devicectl list devices
xcrun devicectl device install app --device <UDID> \
  build-ios-device/Release-iphoneos/bh-lab.app
```

Launch the app once — that registers the AUv3 extension system-wide. The
AU (Mayh/BhLb, `aumi`) then appears in AUM, GarageBand, Cubasis, etc.

App Store / TestFlight: same `.app` built with an Apple Distribution identity,
uploaded via Transporter. (An `.appex` cannot be submitted on its own; the
host app is required — and doubles as the marketing page.)

## What is shared with macOS

- `src/chord_engine.cpp` and `src/bhl_core.{h,cpp}` are reused unchanged. The core is
  format-agnostic (extracted out of the CLAP implementation): an adapter converts
  host events into `bhl::Event` and implements the `bhl::Sink`. The macOS AUv2 is
  the CLAP adapter (`src/bhl_plugin.cpp` via clap-wrapper); the AUv3 extension here
  talks to the core directly -- **no CLAP dependency on iOS**.
- `src/bhl_gui.mm` (Cocoa) is *not* reused: the UI is a UIKit port
  (`ui/BhLabUIView.mm`). Until the port is done, `compat/bhl_gui_stub.mm`
  provides no-op `gui*` symbols so the core links.

## Build notes

- CMake's `MACOSX_BUNDLE` is macOS-only, so the `.appex` and `.app` are assembled
  by hand from a dylib + executable after the build (`<build>/bh-lab.appex`,
  `<build>/bh-lab.app`). Code signing is left to Xcode / a codesign pass.
- The appex sources are compiled with ARC (`-fobjc-arc`); the rest of the project
  is MRC.

## Verified / unverified

- Verified: the whole stack configures and builds for the iOS simulator
  (arm64 + x86_64), with the `.appex` embedded in the `.app`.
- Unverified (needs a real host on a device/simulator): MIDI I/O through
  AUM/GarageBand, parameter-tree hosting, view configuration, and code signing
  for device install.

## Open TODOs

1. Port `bhl_gui.mm` drawing + hit-testing to `ui/BhLabUIView.mm` (NSView ->
   UIView; the layout helpers `guiStepperRect` etc. already return plain
   rects, so the arithmetic transfers directly).
2. Parameter tree: build the `AUParameterTree` (one `AUParameter` per `kParamDefs`
   entry) and wire `implementorValueObserver`/`implementorValueProvider` to the
   core; until then hosts show an empty tree and GUI clicks only reach the core
   (`paramGesture` is stubbed, so values land in core state without a host
   gesture).
3. Note expressions: map CLAP expression ids to UMP pressure packets in the sink
   (stubbed).
4. Decide whether the host app gets a real UI (a mini dev-host like
   `tools/dev_host.mm` ported to UIKit) or stays a shell.
