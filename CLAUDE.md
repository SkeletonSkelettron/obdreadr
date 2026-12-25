# OBD Reader — notes for Claude

An Android app in C++17 / Qt 6 (Qt Quick, Material style) that talks to a car
through an ELM327 OBD-II adapter: it finds the sensors the car supports, polls
them, charts them, records them to CSV and runs diagnostics. README.md is the
user-facing description; this file is how the code works and how to keep
working on it.

The owner talks to Claude in Georgian; answer in Georgian and keep it short.
The code (identifiers, comments, commit messages) is English; the UI is
English with a Georgian translation (see Translation below).

## Status

[PLAN.md](PLAN.md) holds the last batch the owner asked for (3 Dec 2026),
with the design of each item: all done in v1.0.0 except the mode 22
presets, which the owner dropped. New batches go there the same way.

Released: v0.2.0 (colors, four views, fault codes, CSV recording/export),
v0.3.0 (Diagnostics: health checks, readiness, mode 06), v0.4.0 (Fuel
tab, background service with automatic reconnect) and v0.5.0 (PLAN.md's
batch: auto-connect, alerts, freeze frame, drives with cost, battery test,
recording viewer, custom sensors, 0–100 timer and HUD, car Bluetooth
reminder, Settings page, Georgian), v0.5.1 (smart charging in the
charging check and alert), v0.5.2 (shorter combined requests, response
counts), v0.5.3 (Faster requests setting that turns itself off, unplug
hint for a silent adapter), v0.5.4 (combined requests settle on as
many PIDs as the adapter answers), v0.5.5 (low fuel alert by a
minute's average) and v1.0.0 (3 Dec 2026: the graphite restyle, fault
code lookup by make, the Car tab, then PLAN.md's batch: battery check at
every start, fault code history, report for a mechanic, service
reminders, driving style, fuel cut-off in the fuel estimate; 0.6.0 was
never tagged), v1.0.1 (tabs in two rows, `RowTabs`, so the Georgian
names show in full), v1.0.2 (the launcher icon) v1.0.3 (Palenight-inspired
colours for the interface, diagnostics and charts) , v1.0.4 (the demo
car never starts by itself), v1.1.0 (5 Dec 2026: GPS speed and
position in recordings), v1.1.1 (6 Dec 2026: an alert when the
phone's Location is off, ✕ on the service card and alert banners),
v1.2.0 (6 Dec 2026: each car's own settings by VIN, engine torque and
power, lambda from PIDs 34-3B, catalyst overheating alert), v1.2.1
(7 Dec 2026: the battery check catches a start in its first seconds and
waits for the charging voltage; the PIDs per request are remembered per
adapter), v1.2.2 (11 Dec 2026: sensors kept through a key-off, fuel
meter inputs polled as shown, Disconnect in the notification and on the
dashboard), v1.2.3 (11 Dec 2026: the adapter's limits kept through a
key-off, a start already under way measured as a crank, no battery
record from just after a drive), v1.3.0 (11 Dec 2026: Statistics
for each recording in the list, a fuller recording summary), v1.3.1
(14 Dec 2026: the summary's speed figures by the car's sensor and by the
GPS apart) and v1.4.0 (25 Dec 2026: names for recordings, the summary's
labels in full). Every push to
`master` also refreshes the rolling "continuous" pre-release, which the owner
installs on the phone from
`https://github.com/SkeletonSkelettron/obdreadr/releases/download/continuous/obdreadr-arm64-v8a.apk`.

The first version was confirmed working on a phone with a real car. The
features after it (views, codes, recording, diagnostics, fuel, background
service) pass the unit tests and the demo car but have not been reported back
from a real car yet. Things most likely to need a fix once tried:

- **CSV export** uses `FileDialog` in SaveFile mode, which on Android should
  open the system "create document" dialog and return a `content://` URL that
  `QFile` writes through the content resolver (`ObdSession::exportRecording`).
  If it misbehaves, the alternative is an Android share intent (needs a
  FileProvider in a custom manifest).
- **BLE adapters** (`BleTransport`) have never met real hardware; classic
  Bluetooth SPP is the one that worked.
- **Mode 06 scaling** of rarer unit/scaling IDs (`src/obd/monitors.cpp`);
  pass/fail is computed on raw values, so only the displayed numbers could be off.
- **Health check limits** (`src/health.cpp`) are general rules of thumb.
  The owner's car (2.0 l petrol, CAN, ~650 rpm warm idle) has smart charging:
  the alternator rests at 11.8–12.3 V for up to 14 minutes and charges at
  14.4 V mostly while coasting, so `charging()` only calls a low voltage a
  fault after 10 minutes without any reading of 13.8 V or more, or under
  11.5 V, and `alerts::Monitor` alerts after 15 minutes without charging or
  20 s under 11.5 V. Voltage was read only every ~27 s there, so checks must not need
  readings closer together than that (replaying the CSV files through
  `health::evaluate` found the earlier 3-readings-in-30-s rule never gave a
  verdict).
- **Background service** (`android/`, `src/background.cpp`): the 18 Nov 2026
  recordings (65 and 39 minutes) have no gaps, so polling goes on with the
  screen off. Not reported yet: whether the notification appears and whether
  an automatic reconnect works. The notification's Disconnect button (a
  native method called from Java, see Background below) has not been tried
  on a phone.
- **Several PIDs per request** (`ObdSession::pollBatch`, `elm::stripCanHeaders`):
  the owner's car read fine one PID at a time with headers on: 6.7
  requests/s, about 143 ms each, so each fast sensor every ~2.8 s (18 and
  19 Nov 2026 recordings). The 19 Nov one (v0.5.0, adapter "OBDII", 33
  sensors) shows why there was not one combined reading (those share a
  timestamp): every combined request timed out (a 10.7 s pause after the
  first round: three times 2 s plus the 1.5 s drain) and combining switched
  itself off. After that came the fallback to batches that fit in one CAN
  frame and the response count (below). With v0.5.2 the owner's adapter
  then stopped connecting while still visible over Bluetooth: most likely
  its chip hung on one of these and, powered by the car, stayed hung. Since
  v0.5.3 they sit behind the "Faster requests" setting, which turns itself
  off when the adapter goes quiet (see Response count below). Not yet known
  which request it was; the Log keeps "trying shorter ones" / "response
  counts" and the timeouts. The demo car went from ~24 to ~95 readings/s
  with batches. The 30 Nov recording (v0.5.3, cold start, 44 minutes)
  shows the counts work: about 53 ms per request, ~16 readings/s, no hang.
  The adapter answered two PIDs in one request but nothing at all to three
  (2.5 s lost each); every working pair used to clear the failure count,
  so for three minutes the triples kept failing and most fast sensors went
  unread. `obd::Batching` now keeps those apart and settles on pairs: on
  1 Dec (v0.5.4, 54 minutes) it got there after ~15 s of failed long and
  triple requests, then read pairs at ~40 ms each, 36 readings/s, with no
  pause over 1.5 s. That relearning cost a 12.6 s gap at every connection
  (7 Dec 2026), so the limits that held are now remembered per adapter
  (`connect/batching`) and the next connection starts from them. That
  still cost ~16 s at both connections of 11 Dec evening (v1.2.2, pairs at
  ~40 ms, 30-40 readings/s otherwise): switching the engine off at the end
  of each drive made the car answer NO DATA to the pairs, three of those
  turned combining off and removed the remembered limits. NO DATA now
  counts only once engine speed alone answers (see below). The harness
  (real `ObdSession` against `SimEcu` over TCP, an adapter silent to more
  than two PIDs) showed both the fault and the fix.
- **Fuel estimates** (`src/fuel.cpp`): the MAF and speed-density ones count
  no fuel during deceleration fuel cut-off (`fuel::cutOff`, `fuelCut`): a
  wideband O2 sensor (PIDs 24-2B) at λ ≥ 1.3 above 900 rpm, else the fuel
  system status (PID 03, now in the table and recorded) at 4 with load
  under 20 %, else a narrowband one (14-1B) under 0.1 V above 1200 rpm and
  under 20 % load; those PIDs join the fuel meter's inputs. On the owner's
  car the wideband sensor saturates at 1.375 while coasting (7.6 % of the
  1 Dec drive), which took the drive from 13.4 to 12.8 L/100 km; a cold
  engine did not cut off. The narrowband rear sensor agreed only ~89 %
  and lags. Speed-density assumes 85 % volumetric efficiency.

## Layout and data flow

```
Transport (BT classic / BLE / TCP / simulator)
   └─ Elm327: one command at a time, answer collected up to the '>' prompt
        └─ ObdSession (QML singleton): connect → init → discover → poll
             ├─ SensorModel: one Entry per sensor, each with a SensorSeries
             │     (15 min of samples) and flags active / pinned / available
             ├─ SensorFilterModel ×2: active sensors (Charts, Values tabs),
             │     pinned sensors (Overlay, Selected tabs)
             ├─ Recorder: every reading to a CSV file per session
             ├─ health::evaluate every 2 s on the series
             ├─ FuelMeter: distance and fuel from the readings (now, drive,
             │     measurement, total), its sensors always polled
             ├─ background::start/update/stop → ObdService (Android)
             └─ fault codes, readiness, mode 06 on request
QML (qml/): Main → ConnectPage → DashboardPage (5 tabs) → DiagnosticsPage,
            RecordingsPage, LogPage; ConnectPage → FuelPage, RecordingsPage
```

| Path | What it does |
| --- | --- |
| `src/obd/pids.*` | Mode 01 PID table (name, unit, range, decimals, formula, favorite) and `pace()` |
| `src/obd/elmparser.*` | ELM327 text: lines, errors, payloads, support masks, ISO-TP messages, CAN headers, multi-PID answers, VIN |
| `src/obd/dtc.*` | Fault codes (modes 03/07/0A) and their lookup in `data/dtc_codes.tsv` by make |
| `src/obd/vin.*` | Make (WMI table), country and model year from a VIN |
| `data/` | `dtc_codes.tsv` (from dtc-database, MIT, made by `make_dtc_codes.py`), bundled as `:/data/dtc_codes.tsv` |
| `src/obd/monitors.*` | Readiness (PID 01) and mode 06 test results |
| `src/obd/batching.*` | How many PIDs go in one request, learned from the adapter's failures |
| `src/obd/simecu.*` | Simulated adapter + car (engine 7E8, transmission 7E9), headers on or off, multi-PID, response counts: demo mode and the tests |
| `src/transport/*` | Byte pipes; Bluetooth ones only built when Qt Bluetooth exists |
| `src/elm327.*` | Command queue with timeouts; after a timeout it drains the late answer; strips CAN headers once set |
| `src/obdsession.*` | The state machine and everything QML calls |
| `src/sensormodel.*`, `src/sensorseries.*` | Sensors, their samples and colors |
| `src/recorder.*` | CSV writer, keeps the newest 50 files in AppDataLocation/recordings; optional position columns |
| `src/cars.*` | Each car's own settings: the car in use at the usual keys, others under `cars/<VIN>/` |
| `src/derived.*` | Sensors worked out from others: torque (-7), power (-8), lambda from PIDs 34-3B |
| `src/gps.*` | GPS column ids (`kSpeedPid` -3, latitude -4, longitude -5, altitude -6) and names, distance and speed between fixes |
| `src/language.*`, `i18n/` | UI language: translator, Georgian .ts and the filling script |
| `src/accel.*` | 0–60 and 0–100 km/h timer |
| `src/customsensors.*` | User-defined sensors: storage, validation, formulas |
| `src/recording.*`, `src/recordingviewer.*` | Reading a recording back: parsing, summary, series for the charts |
| `src/recordingnames.*` | The user's names for recordings, by file name, and the exported file's name |
| `src/health.*` | Health checks on live data |
| `src/battery.*` | Battery test around starting the engine |
| `src/alerts.*` | Alerts while driving: overheating, charging, check engine light, rpm limit, low fuel, catalyst |
| `src/fuel.*` | Fuel flow from fuel rate, MAF or speed-density; trapezoid integrator |
| `src/fuelmeter.*` | Fuel tab's data: now, this drive, measurement, total, history; persisted |
| `src/background.*` | JNI calls into `ObdBackground.java`; no-ops off Android |
| `android/` | Custom manifest (Qt 6.10 template + service, receiver, permissions, background running), Java service and helpers, launcher icon (adaptive, vectors: a gauge in the app's teal on graphite, with a monochrome layer for themed icons; the manifest names `@mipmap/ic_launcher` instead of Qt's icon placeholder), notification icon, debug keystore |
| `src/chartbase.*`, `linechart.*`, `overlaychart.*` | `QQuickPaintedItem` charts |
| `tests/tst_obd.cpp` | QtTest unit tests of all the pure logic |

Things worth knowing before changing them:

- **Stale callbacks.** Every connection bumps `ObdSession::m_generation`; every
  `Elm327::send` callback captures it and returns early when it no longer
  matches. Keep that pattern for any new request.
- **Polling** (`ObdSession::pollNext`) picks the sensor most overdue relative to
  `pollIntervalMs()`: fast/medium/slow pace from `obd::pace()`, shorter when
  the sensor is on screen. With "Record all sensors" (setting `record/all`,
  default on) sensors that are not on screen are polled too. Other requests
  (codes, mode 06) just queue between polls.
- **Several PIDs per request** (CAN protocols 6–9 only): after `ATDPN` the
  session sends `ATH1` and `Elm327::setCanHeaderLength(3 or 8)`, so every
  answer goes through `elm::stripCanHeaders` (frames regrouped per ECU, one
  hex line per message) and the rest of the parsing is unchanged. A sensor
  joins combined requests once its single answer gave its data length; the
  most overdue sensor goes out with up to five others at least half due
  (`01 0C 0D 10 ...`), split by `elm::mode01Values`, which drops any message
  that does not split exactly. A sensor missing twice from combined answers
  is read on its own. The fallback is `obd::Batching` (`src/obd/batching.*`):
  three combined requests with nothing usable limit them to PIDs whose
  answer fits in one CAN frame (`elm::mode01AnswerBytes` at most 7: usually
  two or three PIDs, no ISO-TP flow control); three more cap the PIDs per
  request at one less than the fewest that failed, down to one at a time
  for the rest of the connection. A usable answer clears only the failures
  of requests for as many PIDs or fewer. NO DATA to a combined request is
  not counted at once (`Batching::noData`): on CAN every ECU takes up to
  six PIDs, so it usually means the car answers nothing (ignition off).
  The next request is engine speed alone (`Batching::waiting`); answered,
  the combined request counts as failed (`Batching::single`), NO DATA, the
  car is silent, and that NO DATA also marks the engine off (`m_engine`),
  so no sensor is dropped and the automatic battery test starts as the
  engine stops. Combined requests time out after
  1 s. Misses there never make a sensor unavailable. The first answer for
  several PIDs under lowered limits (`Batching::answered` returns true)
  stores them as `connect/batching` = "<adapter>|<max PIDs>|<single frame
  1/0>" for `m_adapterKey` (`bt:<address>`, `wifi:<host>:<port>`, `demo`;
  one adapter only, the last one lowered); the next connection to that
  adapter starts `Batching` from them, and going Off removes them, so the
  connection after that learns from the start again.
- **Response count.** After `ATH1` the session sends `01001`; when
  `elm::takesResponseCount` sees exactly one answer, single requests and
  single-frame batches end with a hex digit: the number of ECUs that
  answered the PID on its own (`Entry::responders`, learned from its first
  answer), so the adapter returns as soon as those are in instead of
  waiting out its timeout. Long batches go without it, since how an adapter
  counts the frames of a multi-frame answer is not known.
- **Faster requests** (`fastRequests`, setting `connect/fast`, default on):
  without it the session never sends `ATH1`, so no headers, batches, probe
  or counts (the v0.4.0 way). It goes off by itself when twelve failures in
  a row end a connection that used it with `TIMEOUT` (no answer at all, not
  NO DATA as when the engine stops), and when the adapter answers neither
  `ATZ` nor `ATE0` at the start; that second case fails at once with "Unplug
  it from the car for a few seconds", since a hung clone stays hung while
  the OBD port powers it. The Log is cleared only on a connection the user
  starts, so automatic reconnects keep what went wrong.
- A sensor answering NO DATA six times in a row becomes unavailable; twelve
  failures in a row across all sensors ends the session. Not while the
  engine is off (`battery::EngineWatch m_engine`: 010C NO DATA or under
  50 rpm, running again above 500): with the key off the ECU answers
  nothing, and on 11 Dec 2026 half a minute of that during a warm-up (the
  automatic battery test's ATRV answers kept the session alive) dropped
  vehicle speed, load, MAP, throttle and three more for the rest of the
  drive, so the fuel meter counted no distance. `restoreSensors` brings
  back the dropped ones when the engine runs again.
  `SimEcu::setIgnitionOff(from, to)` plays that drive for the tests.
- **Charts** repaint only while visible (`ChartBase::requestRepaint`); the
  dashboard uses a `StackLayout`, not a `SwipeView`, so hidden tabs stay idle.
- Each sensor's color comes from `SensorSeries::paletteColor(index)`
  (Palenight and Material 200 tones) and is used in every view.
- **Adding a PID:** a row in `kPids` (`pids.cpp`), its pace in `pace()`, and,
  so the demo and tests cover it, an answer in `SimEcu::pidData`.
- **Adding any protocol feature:** teach `SimEcu` to answer it and add a test
  that runs it against the simulator.
- **Fuel meter.** `ObdSession` feeds every reading to `FuelMeter::addSample`;
  the meter picks a method from the available PIDs and the fuel type, and its
  `inputs()` are polled as if on screen, also with "Record all sensors" off:
  behind the sensors shown, one PID at a time (Faster requests off), mass
  air flow came every 13 s on 11 Dec 2026, over the integrator's limit, and
  a warm-up's fuel went uncounted. Distance and fuel are integrated per
  sample with a 10 s maximum gap. Fuel is stored raw; the correction is applied when shown.
  "This drive" starts from zero only on a connection the user starts, not on
  Retry or an automatic reconnect. The drive is persisted (`fuel/drive/*`);
  it is finished into `fuel/drives` (newest first, 50 at most, not when
  shorter than 0.2 km and 2 minutes) by the next new drive, by
  `disconnectAdapter()` (`FuelMeter::finishDrive`) or, after the app was
  stopped, by the next start. With `fuel/price` above 0 every totals map has
  a `cost`. **Driving style:** `FuelMeter` feeds speed, rpm and its fuel
  flow to a `drivestyle::Tracker` (`src/drivestyle.*`: harsh acceleration
  > 3 m/s² and braking < −3.5 m/s² over the shortest stretch of 1–3 s,
  idle time and fuel with the engine running at speed 0, time over 120
  km/h); it is persisted as `fuel/drive/style` and added to the entry in
  `fuel/drives` (idleMinutes, idleFuel, harshAccel, harshBrake, fastMinutes,
  drivingMinutes), shown as `style` on "This drive" and the drive list.
  `recording::summarize` runs the same tracker over a CSV.
- **Background.** With `background/enabled` (default on, Android only) a
  connection starts `ObdService` (foreground, type connectedDevice, partial
  wake lock); the notification text is refreshed every 5 s. `fail()` schedules
  a reconnect every 15 s while the car answered within the last 15 minutes;
  `disconnectAdapter()` stops both. The notification's Disconnect button
  (`ObdService.ACTION_DISCONNECT`, label from `background::setDisconnectLabel`)
  calls the native `ObdBackground.disconnectRequested`, registered by
  `background::onDisconnectRequested`, which runs `disconnectAdapter()` on
  Qt's thread and emits `disconnectedFromNotification` (Main.qml goes back to
  the start page); the dashboard's menu and its "connection lost" banner
  have Disconnect too, as leaving the dashboard always did. Android does not let an app start a
  foreground service from the background, so an automatic reconnect only
  updates the running one. When upgrading Qt, compare `android/AndroidManifest.xml`
  with the new `qtbase/src/android/templates/AndroidManifest.xml`.
- **Starting by itself.** `ConnectPage` calls `connectOnStart()` once per app
  start; with `connect/auto` it runs `connectLast()`, which follows
  `connect/last` (`bt` or `wifi`, written by `connectBluetooth` and
  `connectWifi`). The demo car is never remembered, so it never starts by
  itself: on 4 Dec 2026 a try of the demo made the next start in the car
  record it for 2.5 hours instead of the adapter. A `demo` left by an
  older version falls back to the saved Bluetooth adapter.
  `updateScreenOn()` sets the window's keep-screen-on flag (through
  `ObdBackground.keepScreenOn`) while connected or reconnecting.
- **Freeze frame.** When `readCodes` finds stored codes it calls
  `readFreezeFrame`: the mask (`020000`, `022000`, ...), the code (`020200`)
  and then each supported PID of the table, parsed by `elm::mode02Payload`
  into `freezeFrame` {code, values}; CodesView shows it under that code.
- **Code history.** Every finished `readCodes` merges the codes into
  `dtc/history` (`src/dtchistory.*`: one list per car keyed by VIN or
  "unknown", episodes of a code and clear events, 200 entries per car;
  `recordCodes`), and a successful clear adds a clear event. Distances:
  PID A6, else the app's total (`appDistance`), plus PIDs 31 and 21; "came
  back after N km" uses PID 31 when there, else the odometer difference.
  Permanent codes are not closed by a clear. `pollCheckEngine` runs also
  with alerts off; the first poll of a connection reads the codes when the
  count is above 0, and a light coming on or a higher count reads them and
  holds the alert (`m_milAlerts`) until it can name the new codes.
- **Report.** `makeReport()` reads what this connection lacks (codes,
  `readCarInfo`, `readTests`), waits for them through `checkReport` (on
  dtcChanged, carInfoChanged, testsChanged; 45 s at most), then
  `reportText()` fills a `report::Data` and `report::build`
  (`src/report.*`, context "Report") writes the text, shared through
  `background::shareText` (`ObdBackground.shareText`, ACTION_SEND) on
  Android or put on the clipboard elsewhere.
- **Car Bluetooth reminder.** `CarBluetoothReceiver` (manifest receiver for
  `ACL_CONNECTED`) compares the device with the address in the app's
  SharedPreferences (`ObdBackground.setReminderDevice`, mirrored from
  `reminder/address` at every start) and posts "Car connected" opening the
  app, unless `ObdService` runs. `loadPairedDevices()` lists bonded devices
  through `ObdBackground.bondedDevices` (JSON).
- **Focus PIDs, timer and HUD.** Pages set `focusPids`; those are polled as
  if on screen, also with "Record all sensors" off. `recordValue` feeds speed
  to `accel::Timer` (`src/accel.*`) while `accelActive` (the timer page);
  `seriesFor(pid)` gives QML a sensor's series; `setFullBrightness` calls
  `ObdBackground.setBrightness`.
- **Custom sensors.** `custom::load()` (`custom/sensors`) is read in
  `setUpSensors`; each valid one becomes an entry with pid -100, -101, ...,
  `command`, `header` and a formula compiled by `custom::Evaluator`
  (QJSEngine, variables A–H). `pollEntry` sends `ATSH<header>` before it and
  the functional address (`7DF` or `18DB33F1`, from `m_canHeaderChars`)
  after it on CAN; `elm::customPayload` finds the answer. Never batched,
  medium pace, unknown to fuel, health and alerts.
- **Fault code lookup.** `dtc::lookup(code, make)` reads `data/dtc_codes.tsv`
  (CODE, MAKE, TEXT; MAKE empty for generic) once from the resource. A
  generic code (not P1xxx, P30-P33xx, B1/B2, C1/C2, U1/U2) gets its generic
  text even when a maker has its own row, since those rows are often causes,
  not meanings; a maker's code gets the car's make's text, else one of its
  group (`family()`: Lexus/Toyota, Kia/Hyundai, the GM makes, ...), else
  nothing and `describe` gives the category. The make is `car/make`, else
  the VIN's (`vin::make`, the last VIN kept in `car/vin`); setting it
  redescribes the codes read. The descriptions stay in English (the owner
  wants the originals). To refresh the list: download dtc-database's
  `data/dtc_codes.db` and run `python data/make_dtc_codes.py <db>`.
- **Car tab** (`CarView.qml`, Diagnostics): `carMake`/`carModel`/`carYear`
  (settings `car/make`, `car/model`, `car/year`), `vinInfo` and
  `readCarInfo()`: PIDs 1C (standard) and 51 (fuel type) through
  `obd::standardName`/`fuelTypeName`, A6, 31, 21, 30, 4E, 4D when
  supported, then 090A (ECU names), 0904 (calibration IDs) and 0906 (CVNs),
  split by `elm::mode09Items`. Mode 09 answers from several ECUs need
  headers on (Faster requests) to come apart on CAN; without them the
  frames of two ECUs could mix, and items that do not split exactly are
  dropped. `codeSearchUrl` builds a Google search for code, make, model and
  year.
- **Recording viewer.** `RecordingViewer` (QML type, `path`) parses a CSV
  with `recording::parse`, makes one `SensorSeries` per column with
  readings (retention unlimited) and a summary with `recording::summarize`
  (the Fuel tab's settings). Columns map back to PIDs by their English
  names (`obd::pidByName`), so `startRecording` writes the table names, not
  translated ones. Charts on that page set `endTime` (fixed right edge).
  The list's **Statistics** button opens a dialog with the same summary
  from `RecordingSummary` (QML type, `load(path)`), which parses and sums
  up on a `QThreadPool` thread with no series (a 13 MB recording: ~120 ms
  on the desktop) and reloads each time, so the recording being written
  shows what it has so far. Since 11 Dec 2026 the summary also has
  readings per second, time moving and the average speed over it,
  altitude (GPS), time with the fuel cut off, the tank level (middle
  reading of the first and the last three minutes, since it sloshes),
  coolant at the start, and the battery at the first start, replayed
  through `battery::Test` from the first engine speed under 50 rpm with
  the adapter's voltage, as the automatic test measures it.
- **Recording names** (`src/recordingnames.*`, 25 Dec 2026): Rename in the
  list calls `renameRecording`, which keeps the name in
  `recordings/names/<file name>` (60 characters at most, empty removes it).
  The file is never renamed, so the recording being written can be named
  too. `refreshRecordings` puts `name`, `date`, `title` (the name, else the
  date), `details` (with the date when named) and `exportName`
  (`obd_<date>_<time>_<name>.csv`, only letters, digits and `.,()-`) in
  each entry, and forgets the names of files that are gone. A name does not
  keep a recording from being removed once 50 newer ones exist. The list's model
  is replaced on every refresh, which scrolls it, so the dialog puts the
  recording back where it was on the screen.
- **Battery test.** `startBatteryTest()` creates a `battery::Test`
  (`src/battery.*`: phases resting 3 s → crank → running → done 10 s after
  the start once a charging voltage (5 s after the start or later) was
  read, else 30 s after it; or 60 s without a start); while it exists
  `pollNext` only calls
  `pollBatteryStep`, which reads `ATRV` and `010C` in turn and still records
  the values. A dropped connection ends it. **Automatically at every
  start:** an engine speed reading under 50 rpm (or 010C NO DATA while other
  sensors answer, which then does not count against the sensor) starts
  `startAutoBatteryTest()`, a `battery::Test` with `waitForStart` (no 60 s
  limit; and since it begins with the engine off, a start in its resting
  phase counts: 50 rpm or more, or a voltage 1 V under the resting one,
  is the starter, as on 7 Dec 2026 when the crank came a second after the
  test began; a voltage read after the last engine speed under 50 rpm goes
  to the crank, not the rest, since on 11 Dec 2026 a test that began as
  the key turned took its first reading, 10.9 V while cranking, for the
  resting voltage and called the battery weak); it lets every third poll
  through to the other sensors.
  Cancelling it holds it off until the engine runs. When the test ends,
  or the connection drops first, `saveBatteryRecord` adds a
  `battery::Record` (rest, crank and charge when started, coolant at the
  start from PID 05, cold below 40 °C) to `battery/history` (JSON, newest
  first, 100), and `battery::weak` (cold crank < 9.6 V or rest < 12.2 V)
  raises the "Battery weak" alert. A test that began as the engine
  stopped and saw no start is not kept when the connection ends
  (`EngineWatch::ran`): just after a drive the battery shows the
  alternator's surface charge (13.1 V), not a resting voltage. The demo car (`SimEcu::setEngineStart`,
  12 s after connecting in `SimTransport`) starts its engine for it.
- **Alerts.** `recordValue` feeds every reading to `alerts::Monitor`
  (`src/alerts.*`: thresholds, hysteresis, cooldowns; low fuel by the
  average of the last minute, since the level sloshes), and `pollCheckEngine`
  sends `0101` every 60 s for the check engine light. `deliver()` logs each
  alert, emits `alertRaised` (Main.qml's banner) and calls
  `background::alert` (Android notification on the high-importance "alerts"
  channel). The monitor is reset only on a connection the user starts.
  The catalyst (PIDs 3C-3F, one trigger each) alerts after 10 s at
  950 °C or more and clears under 900 °C; the Jetta of 6 Dec 2026 idled
  at 400-430 °C.
- **Several cars** (`src/cars.*`). `finishDiscovery` now sends `0902`
  first; `useCar` takes the VIN (or "demo" for `SimEcu::vin()`, which is
  no valid VIN) and, when it is not `cars/current`, saves the fuel meter,
  runs `cars::swap` (the per-car keys at the usual places move under
  `cars/<old>/`, the new car's come back) and reloads what the session
  keeps (`m_service`, `m_batteryHistory`, make/model/year) and
  `FuelMeter::load()`; then `setUpSensors` (custom sensors, the fuel
  meter's session) and polling. The first time, the settings so far
  belong to `car/vin` as it was before this connection (the last car
  seen). Per car: `car/make|model|year`, `service/*`, `battery/history`,
  `fuel/type|engineLiters|correction|total|trip|history|drive|drives`,
  `custom/sensors`, `accel/best100`; `fuel/price`, alerts, views and the
  adapter stay shared, and `dtc/history` was already keyed by VIN. A car
  without a VIN stays on the current car's settings. An A6 reading now
  stores `service/odometerVin`; `forgetForeignOdometer` drops a
  `service/odometer` from "car" without one when this car has no A6 (on
  6 Dec 2026 a Jetta's 150652 km became the owner's car's odometer).
  Settings → Cars lists `knownCars` and `forgetCar` deletes one.
- **Derived sensors** (`src/derived.*`, `Entry::derived`, never polled):
  "Engine torque" (-7, Nm: PID 62 % × 63) and "Engine power" (-8, kW,
  with the latest 0C under 2 s old) when 62 and 63 are supported,
  computed in `recordValue` on each 62; and for a PID 34-3B (lambda and
  current) without its 24-2B, an entry under the 24-2B PID filled by
  `recordLambda` from the same answer, so the fuel meter's cut-off,
  recordings and the viewer see an ordinary lambda. `pollNext` reads a
  derived sensor's sources as if they were wanted/shown themselves
  (`m_shownSources`). `SimEcu::addSupported({0x34, 0x3C, 0x60, 0x62,
  0x63})` and `setVin` give the tests such a car.
- **Service reminders.** `service::` (`src/service.*`): items with km and
  month intervals, `due()` (due when either ran out, soon in the last 10 %),
  `odometer()`; the list in `service/items` (JSON; the defaults until the
  first change, so their names follow the language). The odometer: PID A6
  read this connection, else `service/odometer` (typed with `setOdometer`,
  or the first A6 reading of a connection) plus the Fuel total's km since
  (`service/odometerAppKm`; a total that went back counts from zero).
  `pollCheckEngine` refreshes the list every minute and its first poll
  calls `notifyServiceDue` (once a day, `service/notifiedOn`).
  ServicePage is reached from Settings and from the start page's card.
  The card's ✕ (`dismissServiceAttention`) stores the "name|state" of
  every due or soon item in `service/dismissed`; `serviceAttention` and
  `notifyServiceDue` skip those, so an item comes back only when its state
  changes. Main.qml's alert banner closes with its ✕ or a tap.
- **GPS in recordings** (`gpsLogging`, setting `record/gps`, default on;
  Qt Positioning, `OBD_HAVE_POSITIONING`, required on Android). Decided at
  each connection: `setUpSensors` adds a "GPS speed" entry (pid
  `gps::kSpeedPid`, key `GPS`, never polled: `pollNext` skips it) and
  `startRecording` turns on the recorder's position columns (Latitude,
  Longitude, Altitude [m]) after the sensor columns. `startGps` (end of
  `startPolling`) asks for `QLocationPermission` (precise, while in use),
  then runs `QGeoPositionInfoSource::createDefaultSource` every second:
  each fix sets `Recorder::setPosition`, so every following row carries
  it, and records the GPS speed (the fix's GroundSpeed, else
  `gps::speedKmh` between fixes) through `recordValue`; a fix older than
  10 s clears the position. With the phone's Location switch off the
  source just stays silent (the 6 Dec 2026 drive to Sagarejo has no
  position at all), so on Android `m_locationTimer` asks
  `background::locationEnabled()` (`ObdBackground.locationEnabled`) every
  10 s and `checkLocation` feeds `gps::LocationWatch`: an alert ("Location
  is off", key `gps`, delivered also with alerts off) once each time it is
  found off, and `stopUpdates`/`startUpdates` when it comes back; the
  watch is reset only on a connection the user starts, so automatic
  reconnects do not repeat the alert. `teardown` calls `stopGps`. Android lets an
  app read the location in the background only from a foreground service
  of type location (manifest: `connectedDevice|location`,
  FOREGROUND_SERVICE_LOCATION, ACCESS_COARSE_LOCATION; Qt Positioning
  adds ACCESS_FINE_LOCATION itself), so `updateServiceLocation` calls
  `background::start(..., true)` again once the GPS is on, and
  `ObdService` adds the location type only with the permission granted
  (falling back to connectedDevice alone). `recording::parse` knows the
  GPS columns (`gps::pidByName`) and keeps only changes of the position;
  the viewer charts GPS speed but not the position. `summarize` gives
  every speed figure (distance, time moving, the average over it, time
  over 120 km/h, top speed) once by the car's sensor ("(car)") and once
  by the GPS ("(GPS)", when the column is there; the owner asked for
  them apart on 14 Dec 2026), and "Car's speed against GPS" (both
  integrated over the same stretches with the GPS above 3 km/h). On the
  move means above 0 for the car and above 3 km/h for the GPS, which
  wanders up to 2-5 km/h standing still. Confirmed on a phone on 6 Dec
  2026 (Sagarejo to Tbilisi, 58 km; the car's speed reads 0.7 % under the
  GPS's at 50–100 km/h).
- **Settings page.** Everything that is not about one tab (connection,
  background, reminder, recording, alerts, custom sensors, language) is on
  `SettingsPage.qml`, reached from the start page's header and the dashboard
  menu.
- Settings (QSettings): `ui/language`, `wifi/*`, `bt/*`, `connect/auto`, `connect/last`, `connect/fast`,
  `connect/batching`,
  `alerts/enabled`, `alerts/rpm`, `custom/sensors`, `accel/best100`,
  `car/make`, `car/model`, `car/year`, `car/vin`,
  `reminder/address`, `reminder/name`,
  `sensors/active`, `sensors/pinned`, `view/window`, `view/tab`,
  `view/keepScreenOn`, `record/all`, `record/gps`, `recordings/names/<file>`,
  `background/enabled`, `fuel/type`,
  `fuel/engineLiters`, `fuel/correction`, `fuel/price`, `fuel/total/*`,
  `fuel/trip/*`, `fuel/history`, `fuel/drive/*`, `fuel/drives`,
  `battery/history`, `dtc/history`, `service/items`, `service/odometer`,
  `service/odometerAt`, `service/odometerAppKm`, `service/odometerSource`,
  `service/notifiedOn`, `service/dismissed`, `service/odometerVin`,
  `cars/current`, `cars/<VIN>/...` (other cars' per-car keys).

## Build and test

Desktop (development; Bluetooth is optional, Wi-Fi and the demo car always
work):

```sh
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
cmake --build build --target all_qmllint   # QML lint, keep it warning-free
```

Android: Qt for Android 6.10 (with qtconnectivity), JDK 17, Android SDK and
NDK r27c:

```sh
<qt-android>/bin/qt-cmake -S . -B build-android -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DQT_HOST_PATH=<qt-desktop> -DANDROID_SDK_ROOT=<sdk> -DANDROID_NDK_ROOT=<ndk>
cmake --build build-android --target apk
```

On the owner's work PC Qt for Android is not installed and AppLocker blocks
running the built executables, so there only the desktop compile and the QML
lint were run locally; the tests and the APK came from CI. The home PC
(Ubuntu) has the distribution's Qt 6.10 dev packages, cmake and ninja, and
since 3 Dec 2026 `qt6-l10n-tools` and `qt6-tools-dev` (lupdate, lrelease and
the LinguistTools CMake package), so the desktop build, the tests, the QML
lint and the translations run there; no Android toolchain.

QML conventions: `pragma ComponentBehavior: Bound`, delegates with `required`
properties, ids qualified — that keeps `all_qmllint` clean. Dialogs use
`ConfirmButtons` for translated labels. The `Theme` singleton (`qml/Theme.qml`)
holds the Palenight-inspired palette for surfaces, text, accents and status
indicators, plus the corner radius. `Card` (`qml/Card.qml`) groups related
content. Dialogs, menus and popups set `Material.background: Theme.card`.

### Translation

Georgian lives in `i18n/obdreadr_ka.ts`, compiled by `qt_add_translations`
into `:/i18n/obdreadr_ka.qm` when Qt's LinguistTools are found (optional, so
a Qt without them still builds). `language::apply` (`src/language.*`)
installs it at start and when `ObdSession.language` changes, then the QML
engine retranslates. After adding or changing UI strings:

```sh
cmake --build build --target update_translations   # lupdate into the .ts
python i18n/fill_ts.py                              # fills from i18n/ka_translations.py, lists what is missing
```

Add the missing ones to `i18n/ka_translations.py` (keyed by English
source; `"Context|source"` for a context of its own) and run it again.
C++ outside QObject classes uses `QCoreApplication::translate("Context",
"...")` with a literal context (Health, Alerts, Recording, CustomSensors,
Monitors) so lupdate finds it; table strings use `QT_TRANSLATE_NOOP`
(PID names: `obd::displayName`). Recordings keep the English PID names in
their CSV header, which the viewer maps back with `obd::pidByName`. The
fault code descriptions stay in English on purpose (the owner prefers the
originals).

## CI and releases

`.github/workflows/build.yml`:

- **desktop**: Ubuntu, Qt 6.10.3 with qtconnectivity, builds and runs the tests.
- **android**: builds the APK for arm64-v8a, signs it with
  `android/debug.keystore` (a debug key committed on purpose so every build
  installs over the last one; repository secrets `ANDROID_KEYSTORE_*` would
  replace it), uploads it as an artifact.
- **release**: on a push to `master` it replaces the `continuous`
  pre-release; on a `v*` tag it creates a versioned release. A failed run
  leaves `continuous` as it was (re-running a job needs a signed-in admin,
  so the fix from here is another push). Maven Central answered GitHub's
  runners with 429 Too Many Requests on 5 Dec 2026, so a Gradle init
  script (`~/.gradle/init.d/maven-mirror.gradle`, written by the workflow)
  puts Google's mirror of it first, and the APK step tries up to three
  times when downloads are still refused.

To release a version: bump `project(... VERSION x.y.z)` in CMakeLists.txt,
push to master, then `git tag -a vX.Y.Z -m "OBD Reader X.Y.Z"` and push the tag.

There is no `gh` CLI on the work PC. CI can be followed through the public API,
for example:

```sh
curl -s "https://api.github.com/repos/SkeletonSkelettron/obdreadr/actions/runs?head_sha=$(git rev-parse HEAD)&per_page=1"
curl -s "https://api.github.com/repos/SkeletonSkelettron/obdreadr/actions/runs/<run>/jobs"
curl -s "https://api.github.com/repos/SkeletonSkelettron/obdreadr/check-runs/<job>/annotations"
```

Job logs need a signed-in admin, but annotations are public: when configuring
or building the APK fails, the workflow puts the matching output lines into an
error annotation. Unauthenticated API calls are limited to 60 an hour.

## Git

- Remote `git@github.com:SkeletonSkelettron/obdreadr.git` over SSH, branch `master`.
- Commit with the same author identity as the existing commits (`git log -1`),
  which is the owner's personal one, not a work identity.
- Commit messages: an imperative title, then prose paragraphs on what changed
  and why, ending with the `Co-Authored-By:` line for Claude.
- Push only when the owner asks; they usually ask for a release right after.

## Ideas not done yet

- Mode 22 presets per make (PLAN.md item 7, dropped by the owner on 3 Dec
  2026): custom sensors work, but no list is bundled. Writing settings
  (coding) was deliberately left out because it is maker-specific and risky.
- Starting with no tap at all when the adapter appears (a Qt service
  process); today the car Bluetooth reminder needs one tap.
