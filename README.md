# Thermal Viewer

A Mac app for the **Topdon TC001 Mini** thermal camera: live picture, temperature readings anywhere in
the picture, and the camera's measuring settings (emissivity, distance, room temperature, range,
contrast, detail, shutter). Includes TISR, an AI super-resolution option like the phone app's.

![Thermal Viewer showing a live thermal picture from the camera with hottest and coldest markers, a colour bar, and the side panel of readings and settings](docs/screenshot.png)

Thermal Viewer is an independent project. It is not made by, affiliated with, or endorsed by Topdon or
HIKMICRO; their names are used only to say which camera it works with.

## Install

Download `Thermal-Viewer-<version>.dmg`, open it and drag Thermal Viewer to Applications.
The first time, macOS may need you to Control-click the app and choose **Open**.
When the camera is plugged in, the app asks to restart as administrator: macOS only lets an
administrator take a USB camera over from its own camera driver.

Help is built in: **File > Thermal Viewer Help**.

## Build from source

Requires macOS 13 or later, Xcode command-line tools, and Homebrew packages:

```sh
brew install cmake qt opencv libuvc
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j8
sh run.sh                 # builds if needed, then runs it with sudo
sh package.sh             # self-contained app, signed, plus .dmg and .pkg in dist/
```

`package.sh` signs ad hoc by default. With an Apple Developer ID it signs and notarizes properly; see the
comments at the top of the script.

## How it works

| File | What it does |
|---|---|
| `src/main.cpp` | Start-up and command-line options |
| `src/mainwindow.*` | The window, side panel, menus and the update loop |
| `src/imageview.*` | The picture widget |
| `src/render.*` | Turns a camera frame into the picture: palettes, colour bar, markers |
| `src/camera.*` | Opens the camera with libuvc, receives frames, sends settings on a worker thread |
| `src/upscaler.*` | TISR: Real-ESRGAN with OpenCV DNN on a worker thread |
| `src/helpwindow.*` | The built-in help viewer |
| `hik_proto.h` | The camera's settings protocol |
| `docs/PROTOCOL.md` | The protocol and video format, written up |
| `docs/help/` | Help pages shown in the app |
| `packaging/` | Icon, Info.plist, the bundler and licence texts |
| `models/` | The TISR model (BSD-3-Clause) |

Every source file starts with a comment explaining its part.

## Safety

Thermal Viewer only sends the everyday settings the official app sends. Firmware update, factory
calibration and other service commands are deliberately not implemented.

## Licences

Thermal Viewer's own code: MIT License (see LICENSE).
Bundled components keep their own licences (Qt LGPL-3.0, OpenCV Apache-2.0, libuvc BSD-3-Clause,
libusb LGPL-2.1, Real-ESRGAN model BSD-3-Clause and others); the packaged app lists them all under
**About > Third-Party Licences**.
