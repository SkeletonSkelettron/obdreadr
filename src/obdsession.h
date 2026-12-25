#pragma once

#include "accel.h"
#include "alerts.h"
#include "battery.h"
#include "dtchistory.h"
#include "service.h"
#include "customsensors.h"
#include "elm327.h"
#include "fuelmeter.h"
#include "gps.h"
#include "obd/batching.h"
#include "recorder.h"
#include "sensormodel.h"

#include <QAbstractItemModel>
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QStringListModel>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <functional>
#include <optional>

class QGeoPositionInfo;
class QGeoPositionInfoSource;

#ifdef OBD_HAVE_BLUETOOTH
#include <QBluetoothDeviceInfo>
class QBluetoothDeviceDiscoveryAgent;
#endif

class Transport;

// Connects to an adapter, finds the sensors the car supports and keeps
// polling the ones the user picked.
class ObdSession : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(State state READ state NOTIFY stateChanged)
    Q_PROPERTY(QString stateText READ stateText NOTIFY stateChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusTextChanged)
    Q_PROPERTY(QString connectionName READ connectionName NOTIFY infoChanged)
    Q_PROPERTY(QString adapterInfo READ adapterInfo NOTIFY infoChanged)
    Q_PROPERTY(QString protocol READ protocol NOTIFY infoChanged)
    Q_PROPERTY(QString vin READ vin NOTIFY infoChanged)
    Q_PROPERTY(QAbstractItemModel *sensors READ sensors CONSTANT)
    Q_PROPERTY(QAbstractItemModel *activeSensors READ activeSensors CONSTANT)
    Q_PROPERTY(QAbstractItemModel *pinnedSensors READ pinnedSensors CONSTANT)
    Q_PROPERTY(QList<QObject *> pinnedSeries READ pinnedSeries NOTIFY pinnedSeriesChanged)
    Q_PROPERTY(QAbstractItemModel *log READ log CONSTANT)
    Q_PROPERTY(int sensorCount READ sensorCount NOTIFY sensorCountChanged)
    Q_PROPERTY(double sampleRate READ sampleRate NOTIFY sampleRateChanged)
    Q_PROPERTY(bool paused READ paused WRITE setPaused NOTIFY pausedChanged)
    Q_PROPERTY(int windowSeconds READ windowSeconds WRITE setWindowSeconds NOTIFY windowSecondsChanged)
    Q_PROPERTY(int viewTab READ viewTab WRITE setViewTab NOTIFY viewTabChanged)
    Q_PROPERTY(bool recordAll READ recordAll WRITE setRecordAll NOTIFY recordAllChanged)
    // The phone's GPS in recordings (setting `record/gps`, default on): its
    // speed as a sensor, the position on every row; from the next connection.
    Q_PROPERTY(bool gpsLogging READ gpsLogging WRITE setGpsLogging NOTIFY gpsChanged)
    Q_PROPERTY(QString gpsStatus READ gpsStatus NOTIFY gpsChanged)
    Q_PROPERTY(bool recording READ recording NOTIFY recordingChanged)
    Q_PROPERTY(QVariantList recordings READ recordings NOTIFY recordingsChanged)
    Q_PROPERTY(bool dtcBusy READ dtcBusy NOTIFY dtcChanged)
    Q_PROPERTY(bool dtcRead READ dtcRead NOTIFY dtcChanged)
    Q_PROPERTY(bool milOn READ milOn NOTIFY dtcChanged)
    Q_PROPERTY(QString dtcStatus READ dtcStatus NOTIFY dtcChanged)
    Q_PROPERTY(QVariantList dtcCodes READ dtcCodes NOTIFY dtcChanged)
    Q_PROPERTY(QVariantList readiness READ readiness NOTIFY dtcChanged)
    Q_PROPERTY(QVariantMap freezeFrame READ freezeFrame NOTIFY dtcChanged)
    Q_PROPERTY(QVariantMap batteryTest READ batteryTest NOTIFY batteryTestChanged)
    Q_PROPERTY(QVariantList batteryHistory READ batteryHistory NOTIFY batteryHistoryChanged)
    Q_PROPERTY(QVariantList dtcHistory READ dtcHistory NOTIFY dtcHistoryChanged)
    Q_PROPERTY(bool reportBusy READ reportBusy NOTIFY reportChanged)
    Q_PROPERTY(QVariantList serviceItems READ serviceItems NOTIFY serviceChanged)
    Q_PROPERTY(QVariantList serviceAttention READ serviceAttention NOTIFY serviceChanged)
    Q_PROPERTY(double odometer READ odometer NOTIFY serviceChanged)
    Q_PROPERTY(QString odometerSource READ odometerSource NOTIFY serviceChanged)
    Q_PROPERTY(QString reportStatus READ reportStatus NOTIFY reportChanged)
    Q_PROPERTY(QVariantList customSensors READ customSensors NOTIFY customSensorsChanged)
    Q_PROPERTY(QVariantList focusPids READ focusPids WRITE setFocusPids NOTIFY focusPidsChanged)
    Q_PROPERTY(bool accelActive READ accelActive WRITE setAccelActive NOTIFY accelChanged)
    Q_PROPERTY(QVariantMap accel READ accel NOTIFY accelChanged)
    Q_PROPERTY(QString reminderDevice READ reminderDevice NOTIFY settingsChanged)
    Q_PROPERTY(QString reminderDeviceName READ reminderDeviceName NOTIFY settingsChanged)
    Q_PROPERTY(QVariantList pairedDevices READ pairedDevices NOTIFY pairedDevicesChanged)
    Q_PROPERTY(QString language READ language WRITE setLanguage NOTIFY languageChanged)
    Q_PROPERTY(QVariantList healthChecks READ healthChecks NOTIFY healthChanged)
    Q_PROPERTY(bool testsBusy READ testsBusy NOTIFY testsChanged)
    Q_PROPERTY(bool testsRead READ testsRead NOTIFY testsChanged)
    Q_PROPERTY(QString testsStatus READ testsStatus NOTIFY testsChanged)
    Q_PROPERTY(QVariantList testResults READ testResults NOTIFY testsChanged)
    Q_PROPERTY(bool bluetoothAvailable READ bluetoothAvailable CONSTANT)
    Q_PROPERTY(bool scanning READ scanning NOTIFY scanningChanged)
    Q_PROPERTY(QVariantList devices READ devices NOTIFY devicesChanged)
    Q_PROPERTY(QString lastHost READ lastHost NOTIFY settingsChanged)
    Q_PROPERTY(int lastPort READ lastPort NOTIFY settingsChanged)
    Q_PROPERTY(QString lastBtAddress READ lastBtAddress NOTIFY settingsChanged)
    Q_PROPERTY(QString lastBtName READ lastBtName NOTIFY settingsChanged)
    Q_PROPERTY(bool lastBtBle READ lastBtBle NOTIFY settingsChanged)
    Q_PROPERTY(FuelMeter *fuel READ fuel CONSTANT)
    Q_PROPERTY(bool backgroundSupported READ backgroundSupported CONSTANT)
    Q_PROPERTY(bool background READ background WRITE setBackground NOTIFY backgroundChanged)
    Q_PROPERTY(bool batteryRestricted READ batteryRestricted NOTIFY backgroundChanged)
    Q_PROPERTY(bool reconnecting READ reconnecting NOTIFY stateChanged)
    Q_PROPERTY(bool autoConnect READ autoConnect WRITE setAutoConnect NOTIFY settingsChanged)
    // Several PIDs per request and response counts (CAN only); turned off
    // by itself when the adapter stops answering while they are on.
    Q_PROPERTY(bool fastRequests READ fastRequests WRITE setFastRequests NOTIFY settingsChanged)
    Q_PROPERTY(bool keepScreenOn READ keepScreenOn WRITE setKeepScreenOn NOTIFY settingsChanged)
    Q_PROPERTY(bool alertsEnabled READ alertsEnabled WRITE setAlertsEnabled NOTIFY settingsChanged)
    Q_PROPERTY(int alertRpm READ alertRpm WRITE setAlertRpm NOTIFY settingsChanged)
    // The car, for fault codes and web searches: what the user gave
    // (settings car/*), empty or 0 where the VIN should tell.
    Q_PROPERTY(QString carMake READ carMake WRITE setCarMake NOTIFY carChanged)
    Q_PROPERTY(QString carModel READ carModel WRITE setCarModel NOTIFY carChanged)
    Q_PROPERTY(int carYear READ carYear WRITE setCarYear NOTIFY carChanged)
    // What the last VIN read (kept in car/vin) says: {vin, make, country, year}.
    Q_PROPERTY(QVariantMap vinInfo READ vinInfo NOTIFY carChanged)
    // The cars this phone has met, each with its own settings (src/cars.*):
    // [{id (VIN, or "demo"), make, model, year, current}].
    Q_PROPERTY(QVariantList knownCars READ knownCars NOTIFY carChanged)
    // Read from the car by readCarInfo(): {busy, read, standard, fuelType,
    // ecus, calibrations, cvns, values: [{name, value}]}.
    Q_PROPERTY(QVariantMap carInfo READ carInfo NOTIFY carInfoChanged)

public:
    enum State { Disconnected, Connecting, Initializing, Discovering, Running, Failed };
    Q_ENUM(State)

    explicit ObdSession(QObject *parent = nullptr);
    ~ObdSession() override;

    State state() const { return m_state; }
    QString stateText() const;
    QString statusText() const { return m_statusText; }
    QString connectionName() const { return m_connectionName; }
    QString adapterInfo() const { return m_adapterInfo; }
    QString protocol() const { return m_protocol; }
    QString vin() const { return m_vin; }
    QAbstractItemModel *sensors() const { return m_sensors; }
    QAbstractItemModel *activeSensors() const { return m_activeSensors; }
    QAbstractItemModel *pinnedSensors() const { return m_pinnedSensors; }
    QList<QObject *> pinnedSeries() const;
    QAbstractItemModel *log() const { return m_log; }
    int sensorCount() const { return m_sensors->size(); }
    double sampleRate() const { return m_sampleRate; }
    bool paused() const { return m_paused; }
    void setPaused(bool paused);
    int windowSeconds() const { return m_windowSeconds; }
    void setWindowSeconds(int seconds);
    int viewTab() const { return m_viewTab; }
    void setViewTab(int tab);
    bool recordAll() const { return m_recordAll; }
    void setRecordAll(bool on);
    bool gpsLogging() const { return m_gpsLogging; }
    void setGpsLogging(bool on);
    QString gpsStatus() const { return m_gpsStatus; }
    bool recording() const { return m_recorder.isRecording(); }
    QVariantList recordings() const { return m_recordings; }
    bool dtcBusy() const { return m_dtcBusy; }
    bool dtcRead() const { return m_dtcRead; }
    bool milOn() const { return m_milOn; }
    QString dtcStatus() const { return m_dtcStatus; }
    QVariantList dtcCodes() const { return m_dtcCodes; }
    QString carMake() const { return m_carMake; }
    void setCarMake(const QString &make);
    QString carModel() const { return m_carModel; }
    void setCarModel(const QString &model);
    int carYear() const { return m_carYear; }
    void setCarYear(int year);
    QVariantMap vinInfo() const;
    QVariantMap carInfo() const { return m_carInfo; }
    // The OBD standard, fuel type, distances (mode 01) and the ECUs' names
    // and calibrations (mode 09).
    Q_INVOKABLE void readCarInfo();
    // A code typed by hand: {valid, code, carMake (looked up for), description,
    // make (whose definition), makerSpecific, found}; read codes have the same.
    Q_INVOKABLE QVariantMap lookupCode(const QString &text) const;
    // A web search for the code with this car's make, model and year.
    Q_INVOKABLE QUrl codeSearchUrl(const QString &code) const;
    QVariantList readiness() const { return m_readiness; }
    // The freeze frame (mode 02): {code, values: [{name, value}]}, read after
    // the codes when there are stored ones; empty when the car keeps none.
    QVariantMap freezeFrame() const { return m_freezeFrame; }
    QVariantList healthChecks() const { return m_healthChecks; }
    bool testsBusy() const { return m_testsBusy; }
    bool testsRead() const { return m_testsRead; }
    QString testsStatus() const { return m_testsStatus; }
    QVariantList testResults() const { return m_testResults; }
    bool bluetoothAvailable() const;
    bool scanning() const;
    QVariantList devices() const { return m_devices; }
    QString lastHost() const;
    int lastPort() const;
    QString lastBtAddress() const;
    QString lastBtName() const;
    bool lastBtBle() const;
    FuelMeter *fuel() const { return m_fuel; }

    // Background: on Android a foreground service keeps the app reading the
    // car with the screen off, and a lost connection is retried for a while
    // (setting `background/enabled`).
    bool backgroundSupported() const;
    bool background() const { return m_background; }
    void setBackground(bool on);
    bool batteryRestricted() const;
    bool reconnecting() const { return m_reconnectTimer.isActive(); }
    // Asks Android to stop optimizing the app's battery use.
    Q_INVOKABLE void allowBackground();

    // Connecting by itself: the last adapter when the app starts (setting
    // `connect/auto`), and the screen kept on while connected
    // (`view/keepScreenOn`).
    bool autoConnect() const { return m_autoConnect; }
    void setAutoConnect(bool on);
    bool fastRequests() const { return m_fastRequests; }
    void setFastRequests(bool on);
    bool keepScreenOn() const { return m_keepScreenOn; }
    void setKeepScreenOn(bool on);
    // Connects to the adapter used last (`connect/last`: Bluetooth or Wi-Fi,
    // never the demo car); false if there is none.
    Q_INVOKABLE bool connectLast();
    // Called when the start page appears; connects once per app start.
    Q_INVOKABLE void connectOnStart();

    // Alerts while driving (setting `alerts/enabled`), shown in the app and,
    // on Android, as a notification that sounds; `alerts/rpm` is an engine
    // speed limit, 0 for none.
    bool alertsEnabled() const { return m_alertsEnabled; }
    void setAlertsEnabled(bool on);
    int alertRpm() const { return m_alertRpm; }
    void setAlertRpm(int rpm);

    Q_INVOKABLE void startScan();
    Q_INVOKABLE void stopScan();
    Q_INVOKABLE void connectBluetooth(const QString &address, const QString &name, bool ble);
    Q_INVOKABLE void connectWifi(const QString &host, int port);
    Q_INVOKABLE void connectDemo();
    Q_INVOKABLE void reconnect();
    Q_INVOKABLE void disconnectAdapter();
    Q_INVOKABLE void setAllSensorsActive(bool active);
    Q_INVOKABLE void setAllSensorsPinned(bool pinned);

    // Fault codes: reads stored (03), pending (07) and permanent (0A) codes
    // and the check engine light; clearing (04) is the one standard write.
    Q_INVOKABLE void readCodes();
    Q_INVOKABLE void clearCodes();

    // The car's own test results (mode 06, CAN cars): how close each
    // monitored component is to failing, before a fault code is set.
    Q_INVOKABLE void readTests();
    // Re-runs the health checks on the latest sensor data.
    Q_INVOKABLE void evaluateHealth();

    // Battery test around starting the engine (Diagnostics → Battery): while
    // it runs only the voltage and the engine speed are read, in turn, as
    // fast as the adapter answers. batteryTest is {phase ("idle", "resting",
    // "crank", "running", "done"), volts, rest, restVerdict, cranking,
    // crankVerdict, charging, chargeVerdict, message}.
    QVariantMap batteryTest() const { return m_batteryResult; }
    Q_INVOKABLE void startBatteryTest();
    Q_INVOKABLE void cancelBatteryTest();
    // Every start is measured without pressing anything: while connected
    // with the engine off, the same test runs ("auto": true in batteryTest),
    // waits for the start as long as it takes and is kept in the history
    // (`battery/history`, newest first, 100 at most), with the manual tests.
    // batteryHistory is [{date, rest, crank, charge, restVerdict,
    // crankVerdict, chargeVerdict, temperature ("cold", "warm", ""), auto,
    // restValue, crankValue, time}].
    QVariantList batteryHistory() const;
    Q_INVOKABLE void clearBatteryHistory();

    // Fault code history of this car (`dtc/history`, by VIN): every code
    // read and clear merged by dtchistory. [{code, description, kinds,
    // first, last, times, cleared: [date], cameBack: ["N km" or ""]}].
    QVariantList dtcHistory() const;
    Q_INVOKABLE void clearDtcHistory();

    // A plain text report for a mechanic (src/report.*). When connected it
    // first reads what is missing (codes, the car's units, mode 06), then
    // opens Android's share sheet, or copies it to the clipboard elsewhere.
    Q_INVOKABLE void makeReport();
    // The report from what is known now, without reading anything.
    Q_INVOKABLE QString reportText();
    bool reportBusy() const { return m_reportPending; }

    // Service reminders (`service/items`, src/service.*): [{name, everyKm,
    // everyMonths, lastDate (ISO), lastDateText, lastKm, state ("due",
    // "soon", "ok", "unknown"), next}]; serviceAttention the due and soon
    // ones. The odometer is the car's (PID A6) or the one typed in
    // setOdometer plus the app's distance since; -1 when not known, its
    // source "car", "typed" or "".
    QVariantList serviceItems() const;
    QVariantList serviceAttention() const;
    double odometer() const;
    QString odometerSource() const;
    Q_INVOKABLE void setOdometer(double km);
    Q_INVOKABLE void serviceDone(int index);
    // index -1 adds; returns an error text, or empty when saved.
    Q_INVOKABLE QString saveServiceItem(int index, const QVariantMap &item);
    Q_INVOKABLE void removeServiceItem(int index);
    // Closes the start page's service card: the reminders it shows now stay
    // off it, and out of the daily notification, until one changes state
    // (soon to due, or a new one); the Service page still lists them all.
    Q_INVOKABLE void dismissServiceAttention();
    QVariantList knownCars() const;
    // Forgets a car that is not the one in use, with everything kept for it.
    Q_INVOKABLE void forgetCar(const QString &id);
    QString reportStatus() const { return m_reportStatus; }

    // Custom sensors (setting `custom/sensors`): [{name, unit, header,
    // command, formula, min, max}]. Changes apply on the next connection.
    QVariantList customSensors() const;
    // An error message, or an empty string when the definition works.
    Q_INVOKABLE QString validateCustomSensor(const QVariantMap &sensor) const;
    // Adds (index -1) or replaces a sensor; returns an error or "".
    Q_INVOKABLE QString saveCustomSensor(int index, const QVariantMap &sensor);
    Q_INVOKABLE void removeCustomSensor(int index);

    // PIDs a page needs fast (the 0–100 timer, the HUD): read as if on
    // screen, also with "Record all sensors" off.
    QVariantList focusPids() const;
    void setFocusPids(const QVariantList &pids);
    // The series of a PID (-1: the adapter voltage), or null.
    Q_INVOKABLE QObject *seriesFor(int pid) const;
    // Full brightness for the head-up display, or back to the user's.
    Q_INVOKABLE void setFullBrightness(bool on);

    // The 0–100 km/h timer, fed while its page is open: {state ("idle",
    // "ready", "running", "done", "aborted"), elapsed, t60, t100, best100}.
    bool accelActive() const { return m_accelActive; }
    void setAccelActive(bool on);
    QVariantMap accel() const;
    Q_INVOKABLE void resetAccel();
    Q_INVOKABLE void clearAccelBest();

    // Car Bluetooth reminder (Android): when the picked device (the car's
    // stereo) connects, a notification offers to open the app, which then
    // connects by itself. Settings `reminder/address`, `reminder/name`.
    QString reminderDevice() const;
    QString reminderDeviceName() const;
    Q_INVOKABLE void setReminderDevice(const QString &address, const QString &name);
    QVariantList pairedDevices() const { return m_pairedDevices; }
    // Lists the phone's paired devices (asks for the Bluetooth permission).
    Q_INVOKABLE void loadPairedDevices();

    // The UI language: "" the phone's, "en", "ka" (setting `ui/language`).
    QString language() const;
    void setLanguage(const QString &code);

    // Recordings: one CSV file per connection, kept in the app's storage.
    Q_INVOKABLE void refreshRecordings();
    // Copies a recording to `target` (a file or, on Android, a content:// URL
    // from the system save dialog); returns a message for the user.
    Q_INVOKABLE QString exportRecording(const QString &path, const QUrl &target);
    Q_INVOKABLE void deleteRecording(const QString &path);
    // The user's own name for a recording, shown instead of its date; an
    // empty one brings the date back. The one being written can be named too.
    Q_INVOKABLE void renameRecording(const QString &path, const QString &name);

signals:
    void stateChanged();
    void statusTextChanged();
    void infoChanged();
    void sensorCountChanged();
    void sampleRateChanged();
    void pausedChanged();
    void windowSecondsChanged();
    void viewTabChanged();
    void pinnedSeriesChanged();
    void dtcChanged();
    void batteryTestChanged();
    void batteryHistoryChanged();
    void dtcHistoryChanged();
    void reportChanged();
    void serviceChanged();
    void customSensorsChanged();
    void focusPidsChanged();
    void accelChanged();
    void pairedDevicesChanged();
    void languageChanged();
    void healthChanged();
    void testsChanged();
    void recordAllChanged();
    void gpsChanged();
    void recordingChanged();
    void recordingsChanged();
    void scanningChanged();
    void devicesChanged();
    void settingsChanged();
    void backgroundChanged();
    void alertRaised(const QString &title, const QString &text);
    // The notification's Disconnect button ended the connection.
    void disconnectedFromNotification();
    void carChanged();
    void carInfoChanged();

private:
    using TransportFactory = std::function<Transport *()>;

    // A new drive unless reconnecting to the same adapter.
    void startTransport(const QString &name, TransportFactory factory, bool newDrive = true);
    void teardown();
    void fail(const QString &message);
    void setState(State state);
    void setStatus(const QString &text);
    void appendLog(const QString &line);

    void onOpened();
    void discoverRange(quint8 basePid);
    void addSupported(quint8 basePid, quint32 mask);
    void finishDiscovery();
    void startPolling();
    void pollNext();
    void pollEntry(int row);
    void handlePollReply(int row, const Elm327::Reply &reply);
    // CAN cars: up to six sensors in one request.
    bool canBatch(const SensorModel::Entry &e) const;
    void pollBatch(const QList<int> &rows);
    // The digit telling the adapter how many answers to wait for, or empty.
    QString responseCount(int responders) const;
    void handleBatchReply(const QList<int> &rows, const Elm327::Reply &reply);
    void recordValue(int row, double t, double value);
    void countFailure(const QString &error);
    int pollIntervalMs(const SensorModel::Entry &e) const;
    QSet<int> availablePids() const;
    bool keepRunning() const;
    void startService();
    void updateService();
    void stopService();
    void scheduleReconnect();
    void rememberConnection(const QString &kind);
    obd::Batching::Limits rememberedBatching() const;
    void rememberBatching(bool keep);
    void batchingStepped(obd::Batching::Step step);
    void deliver(const QList<alerts::Alert> &raised);
    void pollCheckEngine();
    int rowOfPid(int pid) const;
    void pollBatteryStep();
    void startAutoBatteryTest();
    // The sensor's latest value, or `fallback` when it has none.
    double latestValue(int pid, double fallback) const;
    void saveBatteryRecord(const battery::Test &test, bool automatic);
    dtchistory::Distance currentDistance() const;
    // Merges the codes just read into the history; returns the new ones.
    QList<dtchistory::Code> recordCodes();
    void saveDtcHistory();
    void checkReport();
    void finishReport();
    void saveService();
    void notifyServiceDue();
    QString serviceNext(const service::Due &due) const;
    void updateBatteryTest(double t, const QString &message = QString());
    void updateScreenOn();
    void startRecording();
    void stopRecording();
    void discoverTests(quint8 baseMid);
    void queryTests(QList<quint8> mids);
    void resetDiagnostics();
    bool isCurrent(quint64 generation) const { return generation == m_generation; }

    FuelMeter *m_fuel;
    QSet<int> m_fuelPids;   // read for the fuel meter even when not on screen
    bool m_newDrive = true; // the next discovery starts "this drive" from zero
    bool m_background = true;
    bool m_serviceOn = false;
    bool m_serviceLocation = false; // the service may use the location
    QString m_serviceText;
    QTimer m_serviceTimer;   // refreshes the notification
    QTimer m_reconnectTimer;
    QElapsedTimer m_sinceData; // since the car last answered, for giving up on reconnecting
    bool m_autoConnect = true;
    bool m_fastRequests = true;
    bool m_fastUsed = false; // this connection sent headers-on requests (ATH1 and after)
    bool m_startConnectDone = false;
    bool m_keepScreenOn = true;
    bool m_screenKeptOn = false;
    alerts::Monitor m_alerts;
    bool m_alertsEnabled = true;
    int m_alertRpm = 0;
    QString m_carMake;
    QString m_carModel;
    int m_carYear = 0;
    QVariantMap m_carInfo;
    QString lastVin() const;
    QString codeMake() const; // the make fault codes are looked up for
    QVariantMap codeEntry(const QString &code) const;
    void redescribeCodes();
    QTimer m_milTimer; // polls the check engine light for alerts
    std::optional<battery::Test> m_battery;
    bool m_batteryAuto = false;       // m_battery is the automatic test
    bool m_batteryAutoHeld = false;   // cancelled: not again until the engine runs
    battery::EngineWatch m_engine;    // while it is off, sensors that do not answer stay
    int m_batteryStep = 0;            // the automatic test lets every third poll through
    double m_batteryCoolant = battery::Record::kUnknownCoolant;
    double m_batteryStartedAt = 0;    // session time the test began
    QList<battery::Record> m_batteryHistory;
    QHash<QString, QList<dtchistory::Entry>> m_dtcHistory;
    QList<alerts::Alert> m_milAlerts; // waiting for the codes, to name them
    bool m_milBaselineDone = false;   // the first check engine poll of a connection
    bool m_reportPending = false;     // gathering data for the report
    QString m_reportStatus;
    QTimer m_reportTimer;             // gives up waiting and reports what is there
    QList<service::Item> m_service;
    bool m_carOdometerSeen = false;   // PID A6 read this connection
    bool m_batteryVoltsNext = true;
    double m_batteryVolts = -1;
    QVariantMap m_batteryResult;
    QSet<int> m_focusPids;
    accel::Timer m_accel;
    bool m_accelActive = false;
    QTimer m_accelTick; // the running time on screen
    QVariantList m_pairedDevices;

    void withBluetoothPermission(std::function<void()> action);

    // After the VIN: the sensors, then polling.
    void setUpSensors();
    // Makes `id`'s settings the ones in use (cars::swap) and reloads what
    // the session and the fuel meter keep of them; `lastVin` is the VIN
    // seen before this connection, the owner of the settings so far the
    // first time.
    void useCar(const QString &id, const QString &lastVin);
    void forgetForeignOdometer();

    // The phone's GPS while polling, when gpsLogging was on at the start of
    // the connection (m_gpsRow >= 0: the GPS speed sensor's row).
    void startGps();
    void stopGps();
    void gpsPosition(const QGeoPositionInfo &info);
    void setGpsStatus(const QString &status);
    void updateServiceLocation();
    void checkLocation(bool on);
    bool m_gpsLogging = true;
    QString m_gpsStatus;
    QGeoPositionInfoSource *m_gps = nullptr;
    int m_gpsRow = -1;
    // Sensors worked out from others (src/derived.*): their rows, the
    // lambdas by the PID (34-3B) they come with, and the sources of those
    // on screen, read as often as the derived ones would be.
    void recordLambda(int pid, const QByteArray &data, double t);
    // Sensors dropped from the dashboard come back once the engine runs.
    void restoreSensors();
    int m_torqueRow = -1;
    int m_powerRow = -1;
    QHash<int, int> m_lambdaRows;
    QSet<int> m_shownSources;
    std::optional<gps::Fix> m_lastFix;
    QTimer m_locationTimer; // looks at the phone's Location switch
    gps::LocationWatch m_locationWatch; // reset on a connection the user starts
#ifdef OBD_HAVE_BLUETOOTH
    void onDeviceDiscovered(const QBluetoothDeviceInfo &info);
    QBluetoothDeviceDiscoveryAgent *m_agent = nullptr;
    QHash<QString, QBluetoothDeviceInfo> m_deviceInfos;
#endif

    State m_state = Disconnected;
    QString m_statusText;
    QString m_connectionName;
    QString m_adapterInfo;
    QString m_protocol;
    bool m_isCan = false;
    int m_canHeaderChars = 0; // 3 (11 bit) or 8 (29 bit) on CAN, for custom headers
    custom::Evaluator m_customFormulas;
    QString m_vin;
    SensorModel *m_sensors;
    SensorFilterModel *m_activeSensors;
    SensorFilterModel *m_pinnedSensors;
    QStringListModel *m_log;
    QVariantList m_devices;

    Elm327 m_elm;
    Transport *m_transport = nullptr;
    QString m_lastName;
    TransportFactory m_lastFactory;
    // Which adapter ("bt:<address>", "wifi:<host>:<port>", "demo"): what
    // it took per request is remembered under it (connect/batching).
    QString m_adapterKey;
    quint64 m_generation = 0;
    QElapsedTimer m_clock;
    QDateTime m_clockStart; // wall time when m_clock started
    Recorder m_recorder;
    bool m_recordAll = true;
    QVariantList m_recordings;
    QTimer m_connectTimeout;
    QTimer m_idleTimer;
    QTimer m_rateTimer;
    QSet<quint8> m_supported;

    bool m_paused = false;
    bool m_polling = false;
    obd::Batching m_batching; // CAN with headers on: several PIDs per request
    bool m_responseCount = false; // the adapter takes "010C1" (see elm::takesResponseCount)
    int m_failStreak = 0;
    int m_samples = 0;
    double m_sampleRate = 0;
    int m_windowSeconds = 60;
    int m_viewTab = 0;

    void resetCodes();
    void readFreezeFrame(quint8 basePid = 0x00, QList<quint8> pids = {});
    void readFreezeFrameValues(const QList<quint8> &pids);
    void finishCodes(const QString &status);
    bool m_dtcBusy = false;
    bool m_dtcRead = false;
    bool m_milOn = false;
    int m_milCount = 0;
    QString m_dtcStatus;
    QString m_dtcNote; // shown with the next read, e.g. after clearing
    QVariantList m_dtcCodes;
    QVariantList m_readiness;
    QVariantMap m_freezeFrame;
    QVariantList m_healthChecks;
    QTimer m_healthTimer;
    QHash<int, SensorSeries *> m_seriesByPid; // -1 for the adapter voltage
    bool m_testsBusy = false;
    bool m_testsRead = false;
    QString m_testsStatus;
    QVariantList m_testResults;
    QList<quint8> m_testMids;
};
