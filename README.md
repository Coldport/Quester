# Quester

Offline topographic maps and a trail recorder for the Waveshare ESP32-S3-Touch-AMOLED-1.75-G, plus a laptop app for Mac, Windows and Linux that loads it. Everything is C++.

## Install

Get the files from the latest release.

| System | File | Notes |
| --- | --- | --- |
| Mac, macOS 13 or later | `Quester-*-mac.pkg` | Not signed with an Apple developer certificate. If macOS blocks it, allow it in System Settings, Privacy & Security. |
| Windows 10 or later, 64-bit | `Quester-*-windows-x64.zip` | Unpack and run `quester.exe`. Not signed, so SmartScreen may ask first. |
| Ubuntu 22.04, Debian 12 or later, 64-bit | `Quester-*-linux-amd64.deb` | Includes the USB permission rule. |
| Other Linux with glibc 2.35 or later | `Quester-*-linux-x86_64.tar.gz` | Copy `70-quester.rules` to `/etc/udev/rules.d/`. |
| The device | `Quester-*-firmware.bin` | Already inside the laptop app. |

## Put Quester on the device

1. Plug the device in with USB and open the app.
2. In the Device tab choose **Install by cable**. This works on a new board, and on one that no longer starts.
3. After that, **Update** works over USB or Wi-Fi.

An update goes into a second app slot. If the new version does not start properly, the device returns to the previous one by itself.
Updates keep maps, trails and settings. The first install on a board erases its internal storage; the SD card is not touched.

The firmware file can also be written at address 0 with esptool. That way erases settings too.

## Use

- Swipe up from the bottom for the main screen, down from the top to turn the display off. Touch wakes it.
- **Find**, in the middle of the main screen, lists the closest water, trails, roads, towns, shelter and more, and draws a path to the one you choose. It works offline, from the maps on the device. Tap the blue bar on the map to stop.
- **Start to target**: choose it under Find on the device, or use the Route tab in the laptop app. Pick walk, hike, bike, drive or transit. The blue bar shows the next turn; tap it for all directions.
- Routes planned in the app can be sent to the device with a map of everything along the way. Open one under Trails and press Follow.
- **Save** on the map keeps the place where you are. **Recall** lists your saved places; choose one and press Go there.
- Transit needs line data: tick it when you make a map, or press the bus button beside a map in the app. The app asks the public OpenStreetMap service (Overpass) for a rounded area, never for your start or target.
- **Power saving**: swipe down from the top and hold in the middle until the message changes. Do the same to end it. Swiping down and letting go still just turns the screen off.
- **Compass** (optional): connect a BNO055 board such as Adafruit 2472 to the I2C pins (SDA, SCL, 3V3, GND). It is found at the next start. Then open Settings, Compass, Calibrate. Do it outdoors, away from metal. The rim then turns like a real compass: its arrow points to true north. The map turns with it, or stays north up if you choose that in Settings. The rim can be switched off or made thicker or thinner in Settings, for every theme. While you navigate, a bar on the rim shows where the target is; turn until it is at the top.
- Ten themes, most with their own map drawing: Trail sign, Compass, Street racer, Vice coast, Fantasy map, Blueprint, Terminal, Arctic, Red planet, Nordic. The app's Look tab picks the theme and what the map shows.
- The SOS screen shows your position, and can flash the screen and sound SOS. **It cannot call for help.**
- **Voice notes**: hold BOOT for half a second to record, and hold it again to stop. They play back on the device, under Notter on the main screen.
- Over Wi-Fi, the app and device use an access code. Plugging in the cable once sets it up.

## Notter

Notter on the main screen has four pages; swipe sideways between them: tasks, assistant, recorder and recordings.

- It works together with the Notter app for Mac, a separate project. The app writes down what was said, keeps the tasks and answers questions. It has to be a version that supports Quester; 0.0.5 does not.
- **Sync**: connect the cable and open Notter. Quit the Quester app first: only one app can use the cable at a time. For Wi-Fi, join a network on Quester, connect the cable once and choose **Set up Wi-Fi** on the app's Device page.
- **Assistant**: tap the picture, or press BOOT briefly on that page, and ask. Do the same to send the question early or to interrupt. It needs the Notter app open and connected; nothing is answered on the device itself, and questions are not kept as notes.
- Recordings are in `/notter` on the SD card. Voice notes from before 1.5.0 are listed under **Older notes**.

## Maps

Any area of the world. Vector map data comes from OpenStreetMap via the Protomaps daily build, elevation from Terrain Tiles on AWS.
Maps are standard `.pmtiles` files in `/maps`, with contours in a `.qdem` file of the same name. Trails are GPX files in `/tracks` and `/routes`.
SD cards must be FAT32.

## Build

    tools/build.sh                 # firmware (needs arduino-cli); "flash" also writes it to the board
    tools/build-app.sh             # build/Quester.app (needs cmake, ninja, pkgconf)
    tools/build-other.sh linux     # or windows; needs Docker
    tools/release.sh               # all of it, into dist/
    tools/restore-original.sh      # put back the firmware the board came with, from backups/

- `firmware/quester`: the device. `src/core` is portable and shared with the laptop app.
- `desktop`: the laptop app (SDL3, Dear ImGui).
- `firmware/quester/src/notter`: voice notes, tasks and the assistant, and the link to the Notter app.
- `test/host`: tests that run on the Mac.
- `backups`: the original firmware. Not in git: it can contain saved Wi-Fi passwords.

The version is in `firmware/quester/src/core/version.h`.

## Themes

Add an entry to `firmware/quester/src/app/theme.cpp`. The compass ring and its arrow use the theme's colours.
