# Changelog

## 1.5.0

- Notter is part of Quester: voice notes, tasks and an assistant, under Notter on the main screen. It works together with the separate Notter app on a Mac.
- Hold BOOT for half a second to record a voice note from any screen except SOS, also with the screen off. Hold it again to stop. Notes stay on the device until they are synced or deleted.
- Tasks from the Notter app can be read and ticked off on the device.
- Notes and tasks sync with the Notter app over USB, or encrypted over Wi-Fi after setting it up once by cable. While Quester's Wi-Fi is off, Notter turns it on only for a short time to sync, and never in power saving unless the assistant is open.
- Assistant: ask something out loud and hear the answer. The Mac does the work, so the Notter app has to be open and connected. Each of the ten themes has its own animation for it.
- Several recordings can be selected and deleted at once.
- Voice notes from earlier versions stay where they are and can still be played, under Older notes. Import to Notter moves one over so that it syncs.
- The screens use less of the scarce internal memory, so the device no longer restarts when it runs out of it with Wi-Fi on.
- Sound works again after a recording or playback that could not start.

Known limits

- Notes and the assistant need a version of the Notter app that supports Quester. Notter 0.0.5 does not.
- Only one app can use the cable at a time: quit Quester's app before syncing with Notter over USB, and the other way round.

## 1.4.1

- The rim is a real compass in every theme: its arrow and N always point to true north, and the top of the screen is where the device points. The position dot no longer turns with the compass; while you move it still points the way you are travelling.
- The map turns with you: the way the device points is up, and names stay upright. Settings has a switch to keep north up instead.
- While navigating, a blue bar with a flag on the rim shows the real direction of the target. It turns green when the device points at it.
- Settings has a switch for the compass rim and a slider for its thickness, for all themes. With the rim off, the arrow sits at the edge of the screen and the buttons get more room.
- Save and Recall on the map: Save keeps the place where you are, Recall lists saved places, closest first, and navigates to one. They can be renamed and deleted, and used as a start or target.
- A short, soft sound when the battery starts charging, different in each theme.
- Settings has an Audio page with the volume of the charging sound and of voice note playback.
- Five new themes, each with its own map drawing: Blueprint, Terminal, Arctic, Red planet and Nordic.
- The Fantasy map is drawn in pen and ink like the maps in old quest novels: hatched mountains, red lettering, inked shores and its own typefaces.
- Themes are chosen from a list, on the device and in the laptop app.
- Names with a long dash no longer show an empty box.

## 1.4.0

- Compass: a BNO055 sensor (Adafruit 2472) on the I2C lines is found by itself. The position arrow and the pointer in the compass theme then show which way the device points, also when standing still.
- Settings has a Compass page with calibration, offset and which way the sensor faces. The difference between magnetic and true north is corrected anywhere in the world.

## 1.3.0

- Power saving: swipe down from the top and hold in the middle, or use Settings. Wi-Fi goes off, the screen is dimmer and turns off after 15 seconds, the map is dark and the processor runs slower. GPS and recording carry on.
- Charging speed can be chosen under Settings: 200, 400 or 800 mA. The faster steps need a battery of at least 800 or 1600 mAh.

## 1.2.0

- Start to target: routes for walking, hiking, biking, driving and public transport, with turn by turn directions, on the laptop and on the device. The device works them out offline.
- Driving follows one-way streets. Biking prefers cycle paths and quiet roads. Hiking prefers trails and avoids needless climbing.
- Public transport uses lines and stops from OpenStreetMap, saved with a map. They can be added to a map that is already on the device.
- The laptop app sends a route together with a map of the strip along it.
- Roads are now joined correctly across map tile edges, which could make Find take a detour.
- Running short of memory no longer restarts the device.

Known limits

- Public transport has usual intervals, not timetables. Night lines are left out.
- Driving knows no traffic and no turn bans.
- Very long or dense trips can be too large for the device. Plan those on the laptop and send them.

## 1.1.0

- Find: a button in the middle of the main screen lists the closest water, trails, roads, towns, shelter, food, help, toilets, parking, transit, parks, peaks and views from the maps on the device.
- Choosing a place draws a walking path to it, shows the distance left, and works out a new path if you leave it.

Known limits

- Paths are the shortest walkable way on the map. They do not take climbing into account.
- Searches for rare places can take up to 45 seconds.

## 1.0.0

First release.

- Offline vector maps with contours, hill shading and street names, for any place in the world, on SD card or internal storage.
- Trail recording to GPX, and following a GPX route.
- Five themes that change the screens, the map drawing and the battery indicator.
- SOS screen and voice notes.
- Laptop app for Mac, Windows and Linux: pick an area, build its map and send it by USB or Wi-Fi; choose the theme and what the map shows.
- Device updates over USB or Wi-Fi with automatic rollback, and first install by cable without other tools.

Known limits

- Copying large maps is slow: about 8 minutes for 67 MB.
- USB on Windows and Linux has not been tried with a real device yet.
- The SOS light and sound, and the battery reading, have not been tested on hardware.
