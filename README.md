# OBD Reader

An Android app, written in C++ with Qt 6, that reads live sensor data from a
car through an ELM327 OBD-II adapter and draws it as scrolling charts.

- **Finds the sensors by itself.** After connecting it asks the car which
  mode 01 PIDs it supports (PIDs 00, 20, 40, …) and lists every one it can
  decode: engine speed, vehicle speed, coolant, intake and oil temperatures,
  load, throttle, MAF, manifold pressure, fuel trims, O2 sensors, fuel level,
  fuel rate, control module voltage and about 80 more.
- **Faster on CAN cars** (most cars from 2008 on): up to six sensors are read
  with one request, which multiplies how often each sensor updates.
- **Bluetooth, BLE and Wi-Fi adapters.** Classic Bluetooth (SPP), Bluetooth
  Low Energy (finds the adapter's serial service by itself) and Wi-Fi
  (`192.168.0.10:35000` by default).
- **Four sensor views and a fuel tab**, each sensor in its own light color everywhere:
  - **Charts**: one card per sensor with its current value and a chart of the
    last 30 seconds to 10 minutes; tap a card to enlarge it.
  - **Values**: the same sensors as a list of names and current values.
  - **Overlay**: a few chosen sensors on one time axis. Each line has its own
    scale; tap a sensor in the legend to show its scale on the chart.
  - **Selected**: the chosen sensors' current values in large tiles.
  - **Fuel**: consumption in L/100 km right now (L/h when standing), and
    distance, fuel, average and time for a **measurement** you start and stop
    by hand, for this drive and in total over every drive, plus the earlier
    measurements. It uses the engine's fuel rate (PID 5E) when the car reports
    it, else estimates it from the air flow sensor (MAF) or, without one, from
    intake pressure, engine speed and the engine size you enter (petrol and
    LPG; a diesel needs the fuel rate PID), counting no fuel while coasting
    with the fuel cut off. A correction in percent, found by
    comparing with a fill-up, scales every figure. Every drive is kept in a
    list, and with a fuel price set every figure also shows what it cost (₾).
    Each drive also shows its driving style: time and fuel spent idling,
    harsh accelerations (over 3 m/s²) and brakings (over 3.5 m/s²), and the
    share of time over 120 km/h.

  Pick the charted sensors in ⋮ → Charted sensors and the compared ones in
  ⋮ → Compared sensors.
- **Diagnostics** (⋮ → Diagnostics), in six tabs:
  - **Codes**: the check engine light, stored (mode 03), pending (07) and
    permanent (0A) fault codes with their descriptions, the freeze frame
    (mode 02: engine speed, load, temperatures and more at the moment the
    code was stored), and clearing them (04). Any code can be looked up by
    hand, and each has a button that searches the web for it with the car's
    make, model and year. About 16,000 definitions are built in: the
    generic ones, and for the makers' own codes (P1xxx, B1, C1, U1 ...)
    those of 33 makes, looked up for the car's make. A history per car
    (History…) shows when each code was first and last seen, how often,
    when it was cleared and whether it came back, and after how many km.
    When the check engine light comes on, the app reads the codes by itself
    and names them in the alert. **Report for a mechanic…** (also in the
    dashboard menu) gathers the codes with the freeze frame and history,
    distances, readiness, health checks, the last battery test, the mode 06
    results outside their limits and the control units' names and software
    versions into one text, shared from the phone (copied on a computer).
  - **Car**: the make, model and year (for the codes and searches; left
    empty, the make and year come from the VIN), what the VIN tells (make,
    country, model year), and what the car reports over OBD: the standard
    it was built to, fuel type, distance since the codes were cleared and
    with the light on, the odometer where the car has one, and each control
    unit's name and calibration (software) IDs (mode 09).
  - **Health**: checks on the live sensor data for problems that develop
    before a fault code: fuel trims (with a vacuum leak or fuel delivery
    pattern), charging and battery voltage, thermostat and overheating,
    temperature sensor agreement on a cold start, idle stability, air flow and
    load at idle, O2 sensor activity, catalyst efficiency from the sensors
    before and after it, knock-related timing retard and intake air heat.
    The limits are general rules of thumb.
  - **Readiness**: which of the car's emission self-tests have completed.
  - **Battery**: a test while starting the engine: the voltage at rest,
    the lowest voltage while the starter turns and the charging voltage
    afterwards, each with a verdict. It runs by itself at every start while
    the app is connected with the engine off, and keeps a history of the
    starts (cold or warm, with a chart), so a weakening battery shows before
    it fails; a weak one raises an alert.
  - **Tests**: the car's own measurements (mode 06, CAN cars) against the
    limits at which it would set a code, and misfire counts per cylinder.
- **Recordings in the app**: tap a recording to see its summary and a
  chart of every sensor over the whole drive, or tap **Statistics** for the
  summary alone: duration, gaps, readings per second, distance, time moving
  and the average speed over it, the car's speed against the GPS,
  altitude, fuel, average and cost, coasting with the fuel cut off, tank
  level at the start and the end, idling, harsh accelerations and
  brakings, time over 120 km/h, top speed and engine speed, coolant
  temperature at the start and the highest, voltage range, the battery at
  the start (resting, cranking, charging), warm idle and fuel trim. The
  speed figures (distance, time moving, average and top speed, time over
  120 km/h) come twice when the recording has GPS: by the car's speed
  sensor and by the GPS. **Rename** gives a recording a name of your own,
  shown instead of its date and used in the exported file's name.
- **Recordings for a computer.** Every connection is saved as a CSV file
  (a time column, a timestamp column and one column per sensor, one row per
  reading). ⋮ → Recordings exports a file through Android's save dialog, to
  Downloads or a cloud drive. With **Record all sensors** (on by default) every
  sensor the car supports is read in the background, each at its own pace:
  fast-changing ones such as engine speed every second, slow ones such as
  temperatures every few seconds; sensors on screen are read more often.
- **GPS in recordings.** With **Record GPS speed and position** (Settings,
  on by default) the phone's GPS speed is a sensor of its own, charted and
  recorded like the car's, and every row of a recording ends with the
  latitude, longitude and altitude of the latest fix (empty when there was
  none for 10 s). The app asks for the location permission at the first
  connection; the background notification then also keeps the GPS running.
  When the phone's Location switch is off, an alert says so (once each
  time it is found off), and the GPS starts again when it is turned back on.
- **Counts in the background.** On Android, while connected, a notification
  with the current figures keeps the app reading the car with the screen off
  or another app open (a foreground service with a wake lock). A connection
  that drops is retried every 15 seconds for 15 minutes after the car last
  answered, and the measurement and the total carry on. Leaving the dashboard,
  Disconnect in its menu or the notification's Disconnect button ends the
  connection and the retries. Some phones also need battery optimization off for the app
  (Fuel tab → Allow running in the background).
- **0–100 km/h timer** (⋮ → 0–100 km/h timer): arms when the car stands,
  times 0–60 and 0–100 km/h and keeps the best.
- **Head-up display** (⋮ → Head-up display): speed, engine speed and
  consumption, large on black at full brightness, with a mirror switch for
  reading it as a reflection in the windscreen.
- **Custom sensors**: any request your car answers, typically a mode 22
  data identifier from your make's list (gearbox temperature, oil level...),
  with the ECU's CAN header and a formula over the data bytes A–H such as
  `A-40` or `(A*256+B)/4`. They are charted, recorded and shown like the
  others (Settings → Custom sensors).
- **Alerts while driving**: an overheating engine (108 °C), a battery that
  stops charging or overcharges, the check engine light coming on, low fuel,
  an overheating catalytic converter (over 950 °C for 10 s, on cars that
  report its temperature) and an optional engine speed limit. They show over the app and, on Android,
  as a notification that sounds even with the screen off.
- **Connects by itself.** When the app starts it connects to the adapter
  used last, and the screen stays on while connected (both switchable in
  Settings). Android does not let an app open itself, so
  instead pick the car's own Bluetooth (the stereo): when it connects, a
  notification "Car connected – tap to start reading" opens the app.
- **Several cars.** Each car keeps its own service reminders and odometer,
  fuel figures and drives, battery tests, make and model, custom sensors
  and best 0–100 time; the VIN tells them apart when a car connects, so
  trying the app in a friend's car leaves your own car's figures alone
  (Settings → Cars lists them and forgets one).
- **Engine torque and power** (Nm, kW) on cars that report the actual and
  reference torque (PIDs 62 and 63), and the oxygen sensors' lambda on
  cars whose wide-range sensors report it with a current (PIDs 34-3B),
  which the fuel estimate also uses.
- **English or Georgian** (Settings → Language; the phone's language by default).
- **Palenight-inspired dark theme** with a lavender accent and coordinated
  colours for charts, diagnostics and alerts.
- **Service reminders.** Oil and filter, air filter, spark plugs, brake
  fluid and coolant (all editable, more can be added), each due after so
  many km or months since it was last done. The distance comes from the
  car's odometer when it reports one, else from a reading you type plus
  what the app measured since. Items due or nearly due show on the start
  page, and connecting raises an alert once a day when one is due. The
  card's ✕ closes it (and stops that alert) until a reminder changes, from
  nearly due to due or a new one; alert banners have a ✕ too.
- **Demo car**, a built-in simulated ELM327, for trying the app without a car.
- Shows the VIN, the protocol and the battery voltage, and keeps a log of the
  conversation with the adapter (⋮ → Log).

### Writing to the car

Standard OBD-II gives an app one way to change the car: clearing the fault
codes. Coding and adaptations (changing settings in the car's modules) use
each maker's own diagnostic services, data identifiers and security access,
so they are not part of this app.

## Install

Every push to `master` builds an APK. Download `obdreadr-arm64-v8a.apk` from
the [Latest build](../../releases/tag/continuous) release on the phone and open
it (Android will ask to allow installing apps from the browser).

## Use

1. Plug the adapter into the OBD-II port (under the dashboard, near the
   steering column) and turn the ignition on.
2. Bluetooth: press **Scan** and pick the adapter. A classic Bluetooth adapter
   may ask to pair, with PIN `1234` or `0000`.
   Wi-Fi: join the adapter's Wi-Fi network, then **Connect**. If it won't
   connect, turn mobile data off; Android otherwise sends traffic over it.
3. The app initializes the adapter, finds the protocol and the supported
   sensors, and starts charting the common ones. Each sensor you add makes
   all of them update less often, as the adapter answers one request at a time
   (on CAN cars, with **Faster requests** in Settings, several at once when
   the adapter can).
4. If the adapter stops answering, unplug it for a few seconds: the car's
   port keeps powering it, and some cheap adapters hang until they lose power.
   The app then turns **Faster requests** off by itself.

## Build

Needs Qt 6.8 or newer with the Qt Bluetooth module (`qtconnectivity`).

Android (Qt for Android, JDK 17, Android SDK and NDK r27c):

```sh
<qt-android>/bin/qt-cmake -S . -B build-android -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DQT_HOST_PATH=<qt-desktop> -DANDROID_SDK_ROOT=<sdk> -DANDROID_NDK_ROOT=<ndk>
cmake --build build-android --target apk
```

Desktop (for development; Bluetooth is optional, Wi-Fi and the demo car always work):

```sh
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build
```

The GitHub Actions workflow in `.github/workflows/build.yml` does both and
publishes the APK.

### Signing

CI signs the APK with `android/debug.keystore`, a debug key committed on
purpose so that each new build installs over the previous one. For a key of
your own, add the repository secrets `ANDROID_KEYSTORE_BASE64`,
`ANDROID_KEYSTORE_PASSWORD`, `ANDROID_KEY_ALIAS` and `ANDROID_KEY_PASSWORD`
(an app signed with a different key must be uninstalled once first).

## Code

| Path | What it does |
| --- | --- |
| `src/obd/pids.*` | Table of mode 01 PIDs: names, units, ranges and formulas |
| `src/obd/elmparser.*` | Parsing ELM327 answers: errors, supported-PID masks, VIN |
| `src/obd/dtc.*` | Fault codes: parsing modes 03/07/0A and looking them up by make |
| `src/obd/vin.*` | What a VIN tells: make, country, model year |
| `data/` | The fault code list (`dtc_codes.tsv`) and the script that makes it |
| `src/obd/monitors.*` | Readiness monitors and mode 06 test results |
| `src/health.*` | Health checks on the live sensor data |
| `src/fuel.*`, `src/fuelmeter.*` | Fuel consumption: estimates, integration, measurement, totals |
| `src/cars.*` | Each car's own settings, kept apart by VIN |
| `src/derived.*` | Sensors worked out from others: torque, power, lambda from PIDs 34-3B |
| `src/background.*`, `android/` | The Android foreground service (Java) and the manifest that declares it |
| `src/obd/simecu.*` | The simulated adapter and car used by the demo and the tests |
| `src/transport/*` | Byte pipes to the adapter: Bluetooth, BLE, TCP, simulator |
| `src/elm327.*` | Command queue: one command at a time, answer up to the `>` prompt |
| `src/obdsession.*` | Connecting, initializing, discovering sensors, polling |
| `src/recorder.*` | Writing each session's readings to a CSV file |
| `src/gps.*` | GPS helpers: column ids and names, distance and speed between fixes |
| `src/chartbase.*`, `src/linechart.*`, `src/overlaychart.*` | The charts, painted with `QQuickPaintedItem` |
| `qml/` | The user interface (Qt Quick Controls, Material style) |
| `tests/` | Unit tests of the parser (CAN headers, multi-PID answers), PID formulas, fault codes, monitors, health checks, fuel consumption, the recorder and the simulator |

## License

MIT, see [LICENSE](LICENSE).

The fault code descriptions in `data/dtc_codes.tsv` come from
[dtc-database](https://github.com/Wal33D/dtc-database) by Wal33D (Waleed
Judah), MIT licensed, see [data/dtc_codes_LICENSE.txt](data/dtc_codes_LICENSE.txt).
