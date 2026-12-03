# Plan: the next batch of features

The owner picked these on 3 Dec 2026, to be continued on the home PC
(Ubuntu: desktop build, tests and `all_qmllint` run there; no Android
toolchain, so the APK comes from CI). None is started. Do them in this
order, one at a time, keeping the build, the tests and `all_qmllint` clean
after each, and tick them off here as they land. The previous batch (v0.5.0)
is in git history (`git show 2a7de24:PLAN.md`).

**No release.** Master is at 0.6.0 (the "Release 0.6.0" commit is pushed,
CI green, the continuous APK has it) but the owner said not to tag it. Tag
or bump only when the owner asks; by then these features may be in, so
it may become v0.7.0.

The owner's car and data, for checking designs against: 2.0 l petrol, CAN,
smart charging, an adapter that takes two PIDs per request (see CLAUDE.md,
Status). Its battery was replaced on 3 Dec 2026 around 14:00. The old one
cranked down to 8 V cold. The first start on the new one, engine warm, gave
12.1 V at rest, 10.5 V cranking and 14.4 V charging. The CSV recordings
are on the work PC (Documents/ddd); ask the owner to copy them if a
design needs real data.

## 1. Battery check at every start — done

Every start becomes a battery test without pressing anything, kept as a
history, so a weakening battery shows before it fails.

- History `battery/history` (JSON, newest first, 100 at most): {time,
  rest, crank, charge, verdicts, auto}. The manual test (Battery tab) is
  saved there too.
- While Running with the engine off (rpm 0, or 010C NO DATA with the
  ignition on) and no manual test, run `battery::Test` (`src/battery.*`)
  automatically. `pollBatteryStep` alternates `ATRV` and `010C` as fast as
  the adapter answers, which catches the cranking minimum. Normal polling
  reads the voltage only every ~27 s; a cranking dip lasts 1–2 s. Unlike
  the manual test, the automatic one has no 60 s limit: it keeps waiting
  while the engine is off, and normal polling resumes once the start is
  measured. Other requests (codes, Car tab) still queue in between.
- Timing: the start is caught only if the app is connected before
  cranking. Auto-connect on start and the car Bluetooth reminder make that
  possible but tight. When the engine is already running at connect, save
  nothing. When the session connects with the engine off but no start
  follows, save the resting voltage alone: a cold morning rest is useful
  by itself.
- Battery tab: below the manual test, the history: date, the three values
  with verdict colours, cold or warm (coolant at the start, PID 05 < 40 °C
  is cold), and a small chart of rest and crank over time.
- Alert (`alerts::Monitor` or directly through `deliver`) when a cold start
  cranks below 9.6 V, or rests below 12.2 V: "Battery weak, have it tested".
- The simulator has no engine-off or cranking state yet. Add one (rpm 0,
  12.5 V, then a 1 s dip to 10.2 V and 14.3 V running) for the demo car and a
  session-level check; keep the verdict logic tested with synthetic samples
  as now.

## 2. Fault code history — done

Which codes came, when, and whether they came back after clearing.

- Pure `src/dtchistory.*`: merges each read into a list keyed by VIN
  (`car/vin`, or "unknown"): {code, kind, description, firstSeen,
  lastSeen, timesSeen, km}. A clear (mode 04) adds {cleared, time, km}.
  Persist as JSON in `dtc/history`; at most 200 entries.
- Km: PID 31 (distance since codes cleared) and PID 21 (with the light on)
  when supported, else the app's own total distance (`FuelMeter` totals),
  labelled as such.
- `pollCheckEngine` (every 60 s) already sees the count rise. Then read the
  codes (03, 07) in the background, so the alert names the code and its
  description and the history gets it even when the Codes tab is never
  opened.
- Codes tab: a "History…" button opening a list per code: first and last
  seen, how many times, cleared on, "came back after N km".
- Tests: merging, clear events, the VIN key, the cap.

## 3. Report for a mechanic — done

One button that makes a text a mechanic can read, shared from the phone.

- `ObdSession::report()` returns plain text in the UI language (code
  descriptions stay English). It covers:
  - the date and the car (make, model, year, VIN);
  - distances (PIDs A6, 31, 21);
  - codes by kind with descriptions, and the freeze frame;
  - readiness, health check verdicts, the last battery test;
  - mode 06 results outside their limits;
  - ECU names and calibration IDs.

  It also includes the code history from item 2.
- Android: share as text through `ACTION_SEND` (`ObdBackground.shareText`,
  no FileProvider needed). Desktop: copy to the clipboard. A PDF
  (QPdfWriter / QTextDocument) and a FileProvider can come later if text is
  not enough.
- Buttons on the Codes tab and in the dashboard menu ("Report…").
- Tests: the report from fixed data contains each section.

## 4. Service reminders — done

- Pure `src/service.*`. Items {name, everyKm, everyMonths, lastDate,
  lastKm}. Defaults: oil and filter (10,000 km / 12 months), air filter,
  spark plugs, brake fluid (24 months), coolant. All of them can be edited.
  Setting `service/items` (JSON).
- Odometer estimate: PID A6 when the car has it. Otherwise the odometer
  the user typed (`service/odometer`, `service/odometerAt`) plus the app's
  distance since then. Drives without the phone are missed, so the user
  can correct it any time.
- Shown on the start page when an item is due or within 10 % of due. A
  notification at connect when something is due.
- A page reached from Settings: the list, "done today" per item, editing.
- Tests: due computation by km, by months, whichever comes first.

## 5. Driving style per drive — done

- Pure `src/drivestyle.*`, fed speed (PID 0D), rpm (0C) and fuel flow
  readings:
  - harsh acceleration (> 3 m/s² over at least 1 s), harsh braking
    (< −3.5 m/s²);
  - idle time (rpm > 0, speed 0) and the fuel burnt idling;
  - share of time over 120 km/h.

  At the owner's ~36 readings/s, speed is read about every second, which
  is enough.
- Stored with each drive (`fuel/drives` entries get idleMinutes, idleFuel,
  harshAccel, harshBrake). Shown in the drive list and the Fuel tab.
- `recording::summarize` gets the same, so old CSVs show it too.
- Tests with synthetic speed traces.

## 6. Deceleration fuel cut-off in the fuel estimate — done

The MAF and speed-density estimates count fuel while coasting in gear,
when the engine computer cuts it, so they read a little high (CLAUDE.md,
Fuel estimates).

- First check real data. PID 03 (fuel system status, bit field) is not in
  the PID table, so recordings do not have it; add it as a recorded status
  column, or detect the cut from what is recorded. An O2 sensor (PID 14...)
  near 0.05 V with the throttle closed and rpm above ~1200 is fuel cut. Try
  that on the owner's CSVs first: the 30 Nov, 1 Dec and 3 Dec ones.
- In `src/fuel.cpp` and `FuelMeter`: flow 0 while cut-off is detected
  (PID 03 = 4 "open loop due to deceleration", or the O2 rule), its inputs
  polled fast.
- Compare the corrected total with the owner's fill-up correction
  (`fuel/correction`) if they have one.
- Tests with synthetic readings.

## 7. Make-specific sensors (mode 22 presets) — last

Custom sensors already work (`src/customsensors.*`, mode 22 with a header).
The car's make is now known (Car tab, VIN).

- First find an openly licensed list of mode 22 identifiers per make and
  model, the way the fault codes came from dtc-database (MIT). For example,
  check the OBDb project's per-vehicle signal sets and their licence. Do not
  copy forum PID lists of unknown licence.
- Bundle it like `data/dtc_codes.tsv` (a script in `data/`, a resource) and
  offer "Add from the list for <make>" on the Custom sensors page. Before
  saving, send the request once and show the answer: identifiers differ
  between models and years.
- Wait for the owner's VIN (Car tab) to know which make matters first.

## Finally

- README and CLAUDE.md for every feature; Georgian for every new string
  (`update_translations`, `i18n/fill_ts.py`, `i18n/ka_translations.py`).
- Commit with the owner's identity (see CLAUDE.md, Git). Push only when the
  owner asks, and do not tag a release unless asked.
