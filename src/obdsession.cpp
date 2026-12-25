#include "obdsession.h"

#include "background.h"
#include "cars.h"
#include "derived.h"
#include "recordingnames.h"
#include "report.h"
#include "obd/elmparser.h"
#include "health.h"
#include "language.h"
#include "obd/dtc.h"
#include "obd/monitors.h"
#include "obd/pids.h"
#include "obd/simecu.h"
#include "obd/vin.h"
#include "sensorseries.h"
#include "transport/simtransport.h"
#include "transport/tcptransport.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDate>
#include <QDir>
#include <QQmlEngine>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLocale>
#include <QSettings>
#include <QUrlQuery>

#include <algorithm>
#include <iterator>
#include <memory>
#include <utility>

#ifdef OBD_HAVE_BLUETOOTH
#include "transport/bletransport.h"
#include "transport/btclassictransport.h"

#include <QBluetoothAddress>
#include <QBluetoothDeviceDiscoveryAgent>
#include <QBluetoothLocalDevice>
#endif

#if QT_CONFIG(permissions)
#include <QPermissions>
#endif

#ifdef OBD_HAVE_POSITIONING
#include <QGeoCoordinate>
#include <QGeoPositionInfo>
#include <QGeoPositionInfoSource>
#endif

namespace {

constexpr int kConnectTimeoutMs = 20000;
constexpr int kMissesBeforeUnavailable = 6;  // NO DATA answers in a row for one sensor
constexpr int kFailuresBeforeLost = 12;      // failed answers in a row for all sensors
constexpr int kMaxLogLines = 500;
constexpr double kBatchDueRatio = 0.5;     // others join a request once half due
constexpr int kBatchMissesBeforeSingle = 2;
constexpr int kBatchTimeoutMs = 1000;      // answers normally take 100-200 ms
constexpr int kReconnectDelayMs = 15000;        // between automatic reconnects
constexpr qint64 kReconnectForMs = 15 * 60000;  // since the car last answered
constexpr int kServiceRefreshMs = 5000;
constexpr int kMilPollMs = 60000; // check engine light, for alerts
constexpr int kCustomPidBase = -100; // custom sensors: -100, -101, ...

const char kVoltageKey[] = "ATRV";

QString modeKey(quint8 pid)
{
    return QStringLiteral("01:") + obd::hex2(pid);
}

#ifdef OBD_HAVE_BLUETOOTH
bool looksLikeObd(const QString &name)
{
    static const char *kHints[] = {"OBD", "ELM", "LINK", "VGATE", "ICAR", "KONNWEI", "VEEPEAK", "CARISTA", "BAFX"};
    const QString upper = name.toUpper();
    return std::any_of(std::begin(kHints), std::end(kHints),
                       [&](const char *hint) { return upper.contains(QLatin1String(hint)); });
}
#endif

} // namespace

ObdSession::ObdSession(QObject *parent)
    : QObject(parent)
    , m_fuel(new FuelMeter(&m_clock, this))
    , m_sensors(new SensorModel(this))
    , m_activeSensors(new SensorFilterModel(SensorModel::ActiveRole, this))
    , m_pinnedSensors(new SensorFilterModel(SensorModel::PinnedRole, this))
    , m_log(new QStringListModel(this))
{
    m_activeSensors->setSourceModel(m_sensors);
    m_pinnedSensors->setSourceModel(m_sensors);
    background::onDisconnectRequested([this] {
        disconnectAdapter();
        emit disconnectedFromNotification();
    });

    QSettings settings;
    m_windowSeconds = settings.value(QStringLiteral("view/window"), 60).toInt();
    m_viewTab = settings.value(QStringLiteral("view/tab"), 0).toInt();
    m_recordAll = settings.value(QStringLiteral("record/all"), true).toBool();
    m_gpsLogging = settings.value(QStringLiteral("record/gps"), true).toBool();
    m_background = settings.value(QStringLiteral("background/enabled"), true).toBool();
    m_autoConnect = settings.value(QStringLiteral("connect/auto"), true).toBool();
    m_fastRequests = settings.value(QStringLiteral("connect/fast"), true).toBool();
    m_keepScreenOn = settings.value(QStringLiteral("view/keepScreenOn"), true).toBool();
    m_alertsEnabled = settings.value(QStringLiteral("alerts/enabled"), true).toBool();
    m_batteryHistory = battery::historyFromJson(settings.value(QStringLiteral("battery/history")).toString());
    m_dtcHistory = dtchistory::fromJson(settings.value(QStringLiteral("dtc/history")).toString());
    m_service = service::fromJson(settings.value(QStringLiteral("service/items")).toString());
    m_reportTimer.setSingleShot(true);
    m_reportTimer.setInterval(45000);
    connect(&m_reportTimer, &QTimer::timeout, this, &ObdSession::finishReport);
    connect(this, &ObdSession::dtcChanged, this, &ObdSession::checkReport);
    connect(this, &ObdSession::carInfoChanged, this, &ObdSession::checkReport);
    connect(this, &ObdSession::testsChanged, this, &ObdSession::checkReport);
    m_alertRpm = settings.value(QStringLiteral("alerts/rpm"), 0).toInt();
    m_alerts.setRpmLimit(m_alertRpm);
    m_carMake = settings.value(QStringLiteral("car/make")).toString();
    m_carModel = settings.value(QStringLiteral("car/model")).toString();
    m_carYear = settings.value(QStringLiteral("car/year"), 0).toInt();
    background::setReminderDevice(reminderDevice()); // the Java side keeps its own copy
    refreshRecordings();

    connect(m_fuel, &FuelMeter::inputsChanged, this, [this] {
        const QList<int> inputs = m_fuel->inputs();
        m_fuelPids = QSet<int>(inputs.begin(), inputs.end());
        if (m_state == Running)
            pollNext();
    });

    m_serviceTimer.setInterval(kServiceRefreshMs);
    connect(&m_serviceTimer, &QTimer::timeout, this, &ObdSession::updateService);
    connect(this, &ObdSession::stateChanged, this, &ObdSession::updateService);
    connect(this, &ObdSession::stateChanged, this, &ObdSession::updateScreenOn);
    m_reconnectTimer.setSingleShot(true);
    connect(&m_reconnectTimer, &QTimer::timeout, this, [this] {
        if (m_lastFactory)
            startTransport(m_lastName, m_lastFactory, false);
    });
    if (qGuiApp) {
        connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
            if (state == Qt::ApplicationActive)
                emit backgroundChanged(); // the battery setting may have changed meanwhile
            else
                m_fuel->save();
        });
    }

    connect(&m_elm, &Elm327::logLine, this, &ObdSession::appendLog);
    connect(m_sensors, &SensorModel::selectionChanged, this, [this] {
        if (m_sensors->size() > 0) {
            QSettings s;
            s.setValue(QStringLiteral("sensors/active"), m_sensors->keys(SensorModel::ActiveRole));
            s.setValue(QStringLiteral("sensors/pinned"), m_sensors->keys(SensorModel::PinnedRole));
        }
        emit pinnedSeriesChanged();
        if (m_state == Running)
            pollNext();
    });

    m_connectTimeout.setSingleShot(true);
    connect(&m_connectTimeout, &QTimer::timeout, this,
            [this] { fail(tr("Could not connect to %1 (timed out)").arg(m_connectionName)); });

    m_idleTimer.setSingleShot(true);
    connect(&m_idleTimer, &QTimer::timeout, this, &ObdSession::pollNext);

    m_accelTick.setInterval(100);
    connect(&m_accelTick, &QTimer::timeout, this, &ObdSession::accelChanged);

    m_milTimer.setInterval(kMilPollMs);
    connect(&m_milTimer, &QTimer::timeout, this, &ObdSession::pollCheckEngine);
    m_locationTimer.setInterval(10000);
    connect(&m_locationTimer, &QTimer::timeout, this, [this] { checkLocation(background::locationEnabled()); });

    m_healthTimer.setInterval(2000);
    connect(&m_healthTimer, &QTimer::timeout, this, &ObdSession::evaluateHealth);

    m_rateTimer.setInterval(1000);
    connect(&m_rateTimer, &QTimer::timeout, this, [this] {
        m_sampleRate = m_samples;
        m_samples = 0;
        emit sampleRateChanged();
    });
}

ObdSession::~ObdSession()
{
    m_reconnectTimer.stop();
    teardown();
    stopService();
}

QString ObdSession::stateText() const
{
    switch (m_state) {
    case Disconnected: return tr("Disconnected");
    case Connecting: return tr("Connecting…");
    case Initializing: return tr("Initializing adapter…");
    case Discovering: return tr("Discovering sensors…");
    case Running: return m_paused ? tr("Paused") : tr("Live");
    case Failed: return reconnecting() ? tr("Reconnecting…") : tr("Error");
    }
    return {};
}

void ObdSession::setPaused(bool paused)
{
    if (m_paused == paused)
        return;
    m_paused = paused;
    emit pausedChanged();
    emit stateChanged(); // stateText
    if (!paused)
        pollNext();
}

void ObdSession::setWindowSeconds(int seconds)
{
    seconds = std::clamp(seconds, 10, 900);
    if (m_windowSeconds == seconds)
        return;
    m_windowSeconds = seconds;
    QSettings().setValue(QStringLiteral("view/window"), seconds);
    for (int row = 0; row < m_sensors->size(); ++row)
        m_sensors->entry(row).series->setRangeWindow(seconds);
    emit windowSecondsChanged();
}

void ObdSession::setViewTab(int tab)
{
    if (m_viewTab == tab)
        return;
    m_viewTab = tab;
    QSettings().setValue(QStringLiteral("view/tab"), tab);
    emit viewTabChanged();
}

QList<QObject *> ObdSession::pinnedSeries() const
{
    QList<QObject *> series;
    for (int row = 0; row < m_sensors->size(); ++row) {
        const SensorModel::Entry &e = m_sensors->entry(row);
        if (e.pinned && e.available)
            series << e.series;
    }
    return series;
}

QString ObdSession::lastHost() const
{
    return QSettings().value(QStringLiteral("wifi/host"), QStringLiteral("192.168.0.10")).toString();
}

int ObdSession::lastPort() const
{
    return QSettings().value(QStringLiteral("wifi/port"), 35000).toInt();
}

QString ObdSession::lastBtAddress() const
{
    return QSettings().value(QStringLiteral("bt/address")).toString();
}

QString ObdSession::lastBtName() const
{
    return QSettings().value(QStringLiteral("bt/name")).toString();
}

bool ObdSession::lastBtBle() const
{
    return QSettings().value(QStringLiteral("bt/ble"), false).toBool();
}

void ObdSession::setAllSensorsActive(bool active)
{
    m_sensors->setAll(SensorModel::ActiveRole, active);
}

void ObdSession::setAllSensorsPinned(bool pinned)
{
    m_sensors->setAll(SensorModel::PinnedRole, pinned);
}

// --- Connecting -------------------------------------------------------------

void ObdSession::connectDemo()
{
    // Not remembered: the demo car never starts by itself, and the next
    // start still connects to the real adapter used before it.
    m_adapterKey = QStringLiteral("demo");
    startTransport(tr("Demo car"), [this] { return new SimTransport(this); });
}

void ObdSession::connectWifi(const QString &host, int port)
{
    if (host.trimmed().isEmpty() || port <= 0 || port > 65535) {
        setStatus(tr("Enter the adapter's IP address and port"));
        return;
    }
    QSettings settings;
    settings.setValue(QStringLiteral("wifi/host"), host.trimmed());
    settings.setValue(QStringLiteral("wifi/port"), port);
    rememberConnection(QStringLiteral("wifi"));
    const QString h = host.trimmed();
    m_adapterKey = QStringLiteral("wifi:%1:%2").arg(h).arg(port);
    startTransport(QStringLiteral("%1:%2").arg(h).arg(port),
                   [this, h, port] { return new TcpTransport(h, quint16(port), this); });
}

void ObdSession::connectBluetooth(const QString &address, const QString &name, bool ble)
{
#ifdef OBD_HAVE_BLUETOOTH
    const QBluetoothAddress addr(address.trimmed().toUpper());
    if (addr.isNull()) {
        setStatus(tr("\"%1\" is not a Bluetooth address").arg(address));
        return;
    }
    withBluetoothPermission([this, addr, name, ble] {
        stopScan(); // discovery slows down or breaks connecting on Android
        QSettings settings;
        settings.setValue(QStringLiteral("bt/address"), addr.toString());
        settings.setValue(QStringLiteral("bt/name"), name);
        settings.setValue(QStringLiteral("bt/ble"), ble);
        rememberConnection(QStringLiteral("bt"));

        const QString label = name.isEmpty() ? addr.toString() : name;
        m_adapterKey = QStringLiteral("bt:") + addr.toString();
        if (ble) {
            QBluetoothDeviceInfo info = m_deviceInfos.value(addr.toString());
            if (!info.isValid()) {
                info = QBluetoothDeviceInfo(addr, name, 0);
                info.setCoreConfigurations(QBluetoothDeviceInfo::LowEnergyCoreConfiguration);
            }
            startTransport(label, [this, info] { return new BleTransport(info, this); });
        } else {
            startTransport(label, [this, addr] { return new BtClassicTransport(addr, this); });
        }
    });
#else
    Q_UNUSED(address)
    Q_UNUSED(name)
    Q_UNUSED(ble)
    setStatus(tr("This build has no Bluetooth support"));
#endif
}

// What the adapter took per request, "<adapter>|<max PIDs>|<1 for single
// frame>", for one adapter (the last one whose limits were lowered).
obd::Batching::Limits ObdSession::rememberedBatching() const
{
    const QStringList parts = QSettings().value(QStringLiteral("connect/batching")).toString().split(QLatin1Char('|'));
    obd::Batching::Limits limits;
    if (parts.size() == 3 && !m_adapterKey.isEmpty() && parts[0] == m_adapterKey) {
        bool ok = false;
        const int maxPids = parts[1].toInt(&ok);
        if (ok && maxPids >= 2) {
            limits.maxPids = maxPids;
            limits.singleFrame = parts[2] == QLatin1String("1");
        }
    }
    return limits;
}

void ObdSession::rememberBatching(bool keep)
{
    if (m_adapterKey.isEmpty())
        return;
    QSettings settings;
    const QString key = QStringLiteral("connect/batching");
    if (keep) {
        const obd::Batching::Limits limits = m_batching.limits();
        settings.setValue(key, QStringLiteral("%1|%2|%3")
                                   .arg(m_adapterKey)
                                   .arg(limits.maxPids)
                                   .arg(limits.singleFrame ? 1 : 0));
    } else if (settings.value(key).toString().startsWith(m_adapterKey + QLatin1Char('|'))) {
        settings.remove(key);
    }
}

void ObdSession::rememberConnection(const QString &kind)
{
    QSettings().setValue(QStringLiteral("connect/last"), kind);
    emit settingsChanged();
}

bool ObdSession::connectLast()
{
    QString last = QSettings().value(QStringLiteral("connect/last")).toString();
    // Empty when set up before connect/last existed; "demo" when an older
    // version remembered the demo car, which never starts by itself now.
    if (last != QLatin1String("wifi") && !lastBtAddress().isEmpty())
        last = QStringLiteral("bt");
    if (last == QLatin1String("bt") && !lastBtAddress().isEmpty()) {
        connectBluetooth(lastBtAddress(), lastBtName(), lastBtBle());
        return true;
    }
    if (last == QLatin1String("wifi")) {
        connectWifi(lastHost(), lastPort());
        return true;
    }
    return false;
}

void ObdSession::connectOnStart()
{
    if (m_startConnectDone)
        return;
    m_startConnectDone = true;
    if (m_autoConnect && m_state == Disconnected)
        connectLast();
}

void ObdSession::setAutoConnect(bool on)
{
    if (m_autoConnect == on)
        return;
    m_autoConnect = on;
    QSettings().setValue(QStringLiteral("connect/auto"), on);
    emit settingsChanged();
}

void ObdSession::setFastRequests(bool on)
{
    if (m_fastRequests == on)
        return;
    m_fastRequests = on;
    QSettings().setValue(QStringLiteral("connect/fast"), on);
    emit settingsChanged();
}

void ObdSession::setAlertsEnabled(bool on)
{
    if (m_alertsEnabled == on)
        return;
    m_alertsEnabled = on;
    QSettings().setValue(QStringLiteral("alerts/enabled"), on);
    emit settingsChanged();
}

void ObdSession::setCarMake(const QString &make)
{
    const QString value = make.trimmed();
    if (m_carMake == value)
        return;
    m_carMake = value;
    QSettings().setValue(QStringLiteral("car/make"), value);
    emit carChanged();
    redescribeCodes();
}

void ObdSession::setCarModel(const QString &model)
{
    const QString value = model.trimmed();
    if (m_carModel == value)
        return;
    m_carModel = value;
    QSettings().setValue(QStringLiteral("car/model"), value);
    emit carChanged();
}

void ObdSession::setCarYear(int year)
{
    if (year < 1900 || year > 2100)
        year = 0;
    if (m_carYear == year)
        return;
    m_carYear = year;
    QSettings().setValue(QStringLiteral("car/year"), year);
    emit carChanged();
}

QString ObdSession::lastVin() const
{
    return m_vin.isEmpty() ? QSettings().value(QStringLiteral("car/vin")).toString() : m_vin;
}

QVariantMap ObdSession::vinInfo() const
{
    const QString v = lastVin();
    if (v.isEmpty())
        return {};
    return {
        {QStringLiteral("vin"), v},
        {QStringLiteral("make"), vin::make(v)},
        {QStringLiteral("country"), vin::country(v)},
        {QStringLiteral("year"), vin::year(v, QDate::currentDate().year())},
    };
}

QString ObdSession::codeMake() const
{
    return m_carMake.isEmpty() ? vin::make(lastVin()) : m_carMake;
}

QVariantMap ObdSession::codeEntry(const QString &code) const
{
    const QString make = codeMake();
    const dtc::Definition d = dtc::lookup(code, make);
    return {
        {QStringLiteral("code"), code},
        {QStringLiteral("carMake"), make},
        {QStringLiteral("description"), d.text.isEmpty() ? dtc::describe(code) : d.text},
        {QStringLiteral("make"), d.make},
        {QStringLiteral("makerSpecific"), d.makerSpecific},
        {QStringLiteral("found"), !d.text.isEmpty()},
    };
}

void ObdSession::redescribeCodes()
{
    if (m_dtcCodes.isEmpty())
        return;
    for (QVariant &item : m_dtcCodes) {
        QVariantMap code = item.toMap();
        const QVariantMap fresh = codeEntry(code.value(QStringLiteral("code")).toString());
        for (auto it = fresh.begin(); it != fresh.end(); ++it)
            code.insert(it.key(), it.value());
        item = code;
    }
    emit dtcChanged();
}

QVariantMap ObdSession::lookupCode(const QString &text) const
{
    const QString code = dtc::normalize(text);
    if (code.isEmpty())
        return {{QStringLiteral("valid"), false}};
    QVariantMap entry = codeEntry(code);
    entry.insert(QStringLiteral("valid"), true);
    return entry;
}

QUrl ObdSession::codeSearchUrl(const QString &code) const
{
    QStringList words = {code};
    if (const QString make = codeMake(); !make.isEmpty())
        words << make;
    if (!m_carModel.isEmpty())
        words << m_carModel;
    const int year = m_carYear > 0 ? m_carYear : vinInfo().value(QStringLiteral("year")).toInt();
    if (year > 0)
        words << QString::number(year);
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("q"), words.join(QLatin1Char(' ')));
    QUrl url(QStringLiteral("https://www.google.com/search"));
    url.setQuery(query);
    return url;
}

void ObdSession::readCarInfo()
{
    if (m_state != Running || m_carInfo.value(QStringLiteral("busy")).toBool())
        return;
    m_carInfo = {{QStringLiteral("busy"), true}};
    emit carInfoChanged();
    const quint64 generation = m_generation;

    // Mode 01: what the car was built to and the distances it keeps.
    const auto askByte = [this, generation](quint8 pid, const QString &key, QString (*name)(int)) {
        if (!m_supported.contains(pid))
            return;
        m_elm.send(QStringLiteral("01") + obd::hex2(pid), [this, generation, pid, key, name](const Elm327::Reply &reply) {
            if (!isCurrent(generation))
                return;
            const auto payload = elm::mode01Payload(reply.lines, pid);
            if (payload && !payload->isEmpty()) {
                const int value = quint8(payload->at(0));
                const QString text = name(value);
                m_carInfo.insert(key, text.isEmpty() ? QString::number(value) : text);
                emit carInfoChanged();
            }
        });
    };
    askByte(0x1C, QStringLiteral("standard"), obd::standardName);
    askByte(0x51, QStringLiteral("fuelType"), obd::fuelTypeName);
    static const quint8 kValuePids[] = {0xA6, 0x31, 0x21, 0x30, 0x4E, 0x4D};
    for (const quint8 pid : kValuePids) {
        const obd::PidInfo *info = obd::findPid(pid);
        if (!info || !m_supported.contains(pid))
            continue;
        m_elm.send(QStringLiteral("01") + obd::hex2(pid), [this, generation, pid, info](const Elm327::Reply &reply) {
            if (!isCurrent(generation))
                return;
            const auto payload = elm::mode01Payload(reply.lines, pid);
            const std::optional<double> value = payload ? obd::decode(pid, *payload) : std::nullopt;
            if (!value)
                return;
            QString text = QLocale().toString(*value, 'f', info->decimals);
            if (*info->unit)
                text += QLatin1Char(' ') + QString::fromUtf8(info->unit);
            QVariantList values = m_carInfo.value(QStringLiteral("values")).toList();
            values << QVariantMap{{QStringLiteral("name"), obd::displayName(*info)}, {QStringLiteral("value"), text}};
            m_carInfo.insert(QStringLiteral("values"), values);
            emit carInfoChanged();
        });
    }

    // Mode 09: every control unit's name, its calibrations and their checksums.
    struct Item {
        quint8 pid;
        int bytes;
        const char *key;
    };
    static const Item kItems[] = {{0x0A, 20, "ecus"}, {0x04, 16, "calibrations"}, {0x06, 4, "cvns"}};
    for (const Item &item : kItems) {
        const bool last = &item == &kItems[std::size(kItems) - 1];
        m_elm.send(QStringLiteral("09") + obd::hex2(item.pid), [this, generation, item, last](const Elm327::Reply &reply) {
            if (!isCurrent(generation))
                return;
            QStringList texts;
            for (const QByteArray &bytes : elm::mode09Items(reply.lines, item.pid, item.bytes)) {
                const QString text = item.pid == 0x06 ? QString::fromLatin1(bytes.toHex()).toUpper()
                                                      : elm::printable(bytes);
                if (!text.isEmpty())
                    texts << text;
            }
            if (!texts.isEmpty())
                m_carInfo.insert(QString::fromLatin1(item.key), texts);
            if (last) {
                m_carInfo.insert(QStringLiteral("busy"), false);
                m_carInfo.insert(QStringLiteral("read"), true);
            }
            emit carInfoChanged();
        }, 5000);
    }
}

void ObdSession::setAlertRpm(int rpm)
{
    rpm = std::clamp(rpm, 0, 12000);
    if (m_alertRpm == rpm)
        return;
    m_alertRpm = rpm;
    m_alerts.setRpmLimit(rpm);
    QSettings().setValue(QStringLiteral("alerts/rpm"), rpm);
    emit settingsChanged();
}

void ObdSession::deliver(const QList<alerts::Alert> &raised)
{
    for (const alerts::Alert &alert : raised) {
        appendLog(QStringLiteral("! %1: %2").arg(alert.title, alert.text));
        emit alertRaised(alert.title, alert.text);
        background::alert(alert.title, alert.text);
    }
}

QVariantList ObdSession::customSensors() const
{
    QVariantList list;
    for (const custom::Sensor &s : custom::load())
        list << s.toMap();
    return list;
}

QString ObdSession::validateCustomSensor(const QVariantMap &sensor) const
{
    return custom::validate(custom::Sensor::fromMap(sensor));
}

QString ObdSession::saveCustomSensor(int index, const QVariantMap &map)
{
    const custom::Sensor sensor = custom::Sensor::fromMap(map);
    const QString error = custom::validate(sensor);
    if (!error.isEmpty())
        return error;
    QList<custom::Sensor> sensors = custom::load();
    for (qsizetype i = 0; i < sensors.size(); ++i) {
        if (i != index && sensors[i].name == sensor.name)
            return tr("There is already a sensor called %1.").arg(sensor.name);
    }
    if (index >= 0 && index < sensors.size()) {
        sensors[index] = sensor;
    } else {
        sensors << sensor;
        // A new sensor is charted from its first connection.
        QSettings settings;
        QStringList active = settings.value(QStringLiteral("sensors/active")).toStringList();
        active << QStringLiteral("custom:") + sensor.name;
        settings.setValue(QStringLiteral("sensors/active"), active);
    }
    custom::save(sensors);
    emit customSensorsChanged();
    return QString();
}

void ObdSession::removeCustomSensor(int index)
{
    QList<custom::Sensor> sensors = custom::load();
    if (index < 0 || index >= sensors.size())
        return;
    sensors.removeAt(index);
    custom::save(sensors);
    emit customSensorsChanged();
}

QString ObdSession::language() const
{
    return language::setting();
}

void ObdSession::setLanguage(const QString &code)
{
    if (code == language::setting())
        return;
    language::setSetting(code);
    language::apply(code);
    if (QQmlEngine *engine = qmlEngine(this))
        engine->retranslate();
    emit languageChanged();
    evaluateHealth(); // its texts come from C++
}

QString ObdSession::reminderDevice() const
{
    return QSettings().value(QStringLiteral("reminder/address")).toString();
}

QString ObdSession::reminderDeviceName() const
{
    return QSettings().value(QStringLiteral("reminder/name")).toString();
}

void ObdSession::setReminderDevice(const QString &address, const QString &name)
{
    QSettings settings;
    settings.setValue(QStringLiteral("reminder/address"), address);
    settings.setValue(QStringLiteral("reminder/name"), address.isEmpty() ? QString() : name);
    background::setReminderDevice(address);
    emit settingsChanged();
}

void ObdSession::loadPairedDevices()
{
    withBluetoothPermission([this] {
        m_pairedDevices.clear();
        const QJsonArray devices = QJsonDocument::fromJson(background::pairedDevicesJson().toUtf8()).array();
        for (const QJsonValue &device : devices)
            m_pairedDevices << device.toObject().toVariantMap();
        emit pairedDevicesChanged();
    });
}

QVariantList ObdSession::focusPids() const
{
    QVariantList list;
    for (int pid : m_focusPids)
        list << pid;
    return list;
}

void ObdSession::setFocusPids(const QVariantList &pids)
{
    QSet<int> set;
    for (const QVariant &pid : pids)
        set.insert(pid.toInt());
    if (set == m_focusPids)
        return;
    m_focusPids = set;
    emit focusPidsChanged();
    if (m_state == Running)
        pollNext();
}

QObject *ObdSession::seriesFor(int pid) const
{
    const int row = rowOfPid(pid);
    return row >= 0 ? m_sensors->entry(row).series : nullptr;
}

void ObdSession::setFullBrightness(bool on)
{
    background::setBrightness(on ? 1.0 : -1.0);
}

void ObdSession::setAccelActive(bool on)
{
    if (m_accelActive == on)
        return;
    m_accelActive = on;
    m_accel.reset();
    m_accelTick.stop();
    emit accelChanged();
}

void ObdSession::resetAccel()
{
    m_accel.reset();
    m_accelTick.stop();
    emit accelChanged();
}

void ObdSession::clearAccelBest()
{
    QSettings().remove(QStringLiteral("accel/best100"));
    emit accelChanged();
}

QVariantMap ObdSession::accel() const
{
    static const char *kStates[] = {"idle", "ready", "running", "done", "aborted"};
    const auto seconds = [](std::optional<double> s) {
        return s ? QLocale::c().toString(*s, 'f', 2) + QStringLiteral(" s") : QString();
    };
    const double best = QSettings().value(QStringLiteral("accel/best100"), 0.0).toDouble();
    return {
        {QStringLiteral("state"), QString::fromLatin1(kStates[int(m_accel.state())])},
        {QStringLiteral("elapsed"), QLocale::c().toString(m_accel.elapsed(m_clock.isValid() ? m_clock.elapsed() / 1000.0 : 0), 'f', 1)},
        {QStringLiteral("t60"), seconds(m_accel.time60())},
        {QStringLiteral("t100"), seconds(m_accel.time100())},
        {QStringLiteral("best100"), best > 0 ? seconds(best) : QString()},
    };
}

int ObdSession::rowOfPid(int pid) const
{
    for (int row = 0; row < m_sensors->size(); ++row) {
        if (m_sensors->entry(row).pid == pid)
            return row;
    }
    return -1;
}

void ObdSession::startBatteryTest()
{
    if (m_battery && m_batteryAuto) {
        // The automatic test gives way to the one the user asked for.
        m_battery.reset();
        m_batteryAuto = false;
    }
    if (m_state != Running) {
        updateBatteryTest(0, tr("Connect to the car first."));
        return;
    }
    const int rpmRow = rowOfPid(0x0C);
    if (rpmRow < 0) {
        updateBatteryTest(0, tr("The car does not report engine speed, which the test needs to see the start."));
        return;
    }
    const SensorSeries *rpm = m_sensors->entry(rpmRow).series;
    const double now = m_clock.elapsed() / 1000.0;
    if (rpm->hasValue() && rpm->samples().back().t > now - 10 && rpm->value() > 300) {
        updateBatteryTest(0, tr("Switch the engine off and leave the ignition on, then press Start."));
        return;
    }
    m_battery.emplace(now);
    m_batteryAuto = false;
    m_batteryVoltsNext = true;
    m_batteryVolts = -1;
    m_batteryCoolant = latestValue(0x05, battery::Record::kUnknownCoolant);
    m_batteryStartedAt = now;
    appendLog(tr("Battery test started"));
    updateBatteryTest(now);
    pollNext();
}

void ObdSession::startAutoBatteryTest()
{
    // While connected with the engine off: measure the next start.
    if (m_battery || m_batteryAutoHeld || m_state != Running || rowOfPid(-1) < 0)
        return;
    const double now = m_clock.elapsed() / 1000.0;
    m_battery.emplace(now, true);
    m_batteryAuto = true;
    m_batteryStep = 0;
    m_batteryVoltsNext = true;
    m_batteryVolts = -1;
    m_batteryCoolant = latestValue(0x05, battery::Record::kUnknownCoolant);
    m_batteryStartedAt = now;
    appendLog(tr("Engine off: the next start will be measured"));
    updateBatteryTest(now);
}

void ObdSession::cancelBatteryTest()
{
    if (!m_battery)
        return;
    if (m_batteryAuto)
        m_batteryAutoHeld = true;
    m_battery.reset();
    m_batteryAuto = false;
    updateBatteryTest(0, tr("Cancelled."));
    pollNext();
}

double ObdSession::latestValue(int pid, double fallback) const
{
    const int row = rowOfPid(pid);
    if (row < 0)
        return fallback;
    const SensorSeries *series = m_sensors->entry(row).series;
    return series->hasValue() ? series->value() : fallback;
}

void ObdSession::pollBatteryStep()
{
    // Voltage and engine speed in turn, nothing else.
    const bool volts = m_batteryVoltsNext;
    m_batteryVoltsNext = !volts;
    const int pid = volts ? -1 : 0x0C;
    const int row = rowOfPid(pid);
    const quint64 generation = m_generation;
    m_polling = true;
    m_elm.send(volts ? QString::fromLatin1(kVoltageKey) : QStringLiteral("010C"),
               [this, generation, pid, row](const Elm327::Reply &reply) {
        if (!isCurrent(generation))
            return;
        m_polling = false;
        const double t = m_clock.elapsed() / 1000.0;
        std::optional<double> value;
        if (pid < 0) {
            value = elm::parseVoltage(reply.lines);
        } else if (const auto payload = elm::mode01Payload(reply.lines, quint8(pid))) {
            value = obd::decode(quint8(pid), *payload);
        }
        if (pid == 0x0C && reply.error == QLatin1String("NO DATA"))
            m_engine.noData();
        if (value && m_battery) {
            if (row >= 0)
                recordValue(row, t, *value);
            if (pid < 0) {
                m_batteryVolts = *value;
                m_battery->addVolts(t, *value);
            } else {
                m_battery->addRpm(t, *value);
            }
        }
        if (m_battery)
            updateBatteryTest(t);
        if (m_state == Running)
            QMetaObject::invokeMethod(this, &ObdSession::pollNext, Qt::QueuedConnection);
    }, 1500);
}

void ObdSession::updateBatteryTest(double t, const QString &message)
{
    const auto volts = [](double v) { return v < 0 ? QString() : QLocale::c().toString(v, 'f', 2) + QStringLiteral(" V"); };
    const auto verdict = [](battery::Verdict v) {
        switch (v) {
        case battery::Verdict::Ok: return QStringLiteral("ok");
        case battery::Verdict::Watch: return QStringLiteral("watch");
        case battery::Verdict::Bad: return QStringLiteral("bad");
        case battery::Verdict::None: break;
        }
        return QString();
    };

    if (!m_battery) {
        // Not running: keep the last results, with the new message.
        if (!message.isEmpty()) {
            if (m_batteryResult.value(QStringLiteral("phase")).toString() != QLatin1String("done"))
                m_batteryResult = {{QStringLiteral("phase"), QStringLiteral("idle")}};
            m_batteryResult.insert(QStringLiteral("message"), message);
            emit batteryTestChanged();
        }
        return;
    }

    battery::Test &test = *m_battery;
    test.tick(t);
    static const char *kPhases[] = {"resting", "crank", "running", "done"};
    QVariantMap map{
        {QStringLiteral("phase"), QString::fromLatin1(kPhases[int(test.phase())])},
        {QStringLiteral("auto"), m_batteryAuto},
        {QStringLiteral("volts"), volts(m_batteryVolts)},
        {QStringLiteral("rest"), volts(test.rest())},
        {QStringLiteral("restVerdict"), verdict(battery::Test::restVerdict(test.rest()))},
        {QStringLiteral("cranking"), volts(test.cranking())},
        {QStringLiteral("crankVerdict"), verdict(battery::Test::crankVerdict(test.cranking()))},
        {QStringLiteral("charging"), volts(test.charging())},
        {QStringLiteral("chargeVerdict"), verdict(battery::Test::chargeVerdict(test.charging()))},
    };
    if (test.phase() == battery::Phase::Done) {
        QString text;
        if (test.engineWasRunning())
            text = tr("The engine was running. Switch it off, leave the ignition on and start the test again.");
        else if (!test.engineStarted())
            text = tr("The engine did not start within a minute, so only the resting voltage was measured.");
        else if (m_batteryAuto)
            text = tr("Measured by itself at the start. Readings come a few times a second, so the real lowest voltage may be a little lower.");
        else
            text = tr("Readings come a few times a second, so the real lowest voltage while cranking may be a little lower.");
        map.insert(QStringLiteral("message"), text);
        appendLog(tr("Battery test: rest %1, cranking %2, charging %3")
                      .arg(map.value(QStringLiteral("rest")).toString(), map.value(QStringLiteral("cranking")).toString(),
                           map.value(QStringLiteral("charging")).toString()));
        if (!test.engineWasRunning())
            saveBatteryRecord(test, m_batteryAuto);
        m_battery.reset();
        m_batteryAuto = false;
    }
    m_batteryResult = map;
    emit batteryTestChanged();
}

void ObdSession::pollCheckEngine()
{
    // Also with alerts off: the code history needs to see new codes.
    if (m_state != Running)
        return;
    const quint64 generation = m_generation;
    m_elm.send(QStringLiteral("0101"), [this, generation](const Elm327::Reply &reply) {
        if (!isCurrent(generation))
            return;
        const auto payload = elm::mode01Payload(reply.lines, 0x01);
        if (!payload || payload->isEmpty())
            return;
        const auto a = quint8(payload->at(0));
        const bool baseline = !m_milBaselineDone;
        m_milBaselineDone = true;
        const QList<alerts::Alert> raised = m_alerts.setCheckEngine(m_clock.elapsed() / 1000.0, a & 0x80, a & 0x7F);
        emit serviceChanged(); // the distance went on
        if (baseline)
            notifyServiceDue();
        // Read the codes in the background, so the alert can name them and
        // the history gets them without the Codes tab being opened.
        if (!raised.isEmpty()) {
            if (m_alertsEnabled)
                m_milAlerts << raised;
            readCodes();
        } else if (baseline && (a & 0x7F) > 0) {
            readCodes();
        }
    }, 3000);
}

void ObdSession::setKeepScreenOn(bool on)
{
    if (m_keepScreenOn == on)
        return;
    m_keepScreenOn = on;
    QSettings().setValue(QStringLiteral("view/keepScreenOn"), on);
    emit settingsChanged();
    updateScreenOn();
}

void ObdSession::updateScreenOn()
{
    // While connected or about to reconnect; a lost connection that is not
    // retried lets the screen go off again.
    const bool want = m_keepScreenOn && (m_state != Disconnected && (m_state != Failed || reconnecting()));
    if (want == m_screenKeptOn)
        return;
    m_screenKeptOn = want;
    background::keepScreenOn(want);
}

void ObdSession::reconnect()
{
    if (m_lastFactory)
        startTransport(m_lastName, m_lastFactory, false);
}

void ObdSession::disconnectAdapter()
{
    m_reconnectTimer.stop();
    teardown();
    m_fuel->finishDrive();
    setState(Disconnected);
    setStatus(QString());
    stopService();
}

void ObdSession::startTransport(const QString &name, TransportFactory factory, bool newDrive)
{
    m_reconnectTimer.stop();
    teardown();
    const quint64 generation = m_generation;
    // A reconnect carries on with the drive (and the time since the car last
    // answered, which limits automatic reconnecting).
    if (newDrive) {
        m_newDrive = true;
        m_sinceData.invalidate();
        m_alerts.reset();
        m_locationWatch.reset();
    }

    m_lastName = name;
    m_lastFactory = factory;
    m_connectionName = name;
    m_adapterInfo.clear();
    m_protocol.clear();
    m_vin.clear();
    m_supported.clear();
    m_batching.start(false);
    m_responseCount = false;
    m_fastUsed = false;
    m_paused = false;
    emit pausedChanged();
    emit infoChanged();
    m_sensors->clear();
    emit sensorCountChanged();
    // The log of a failed attempt stays until the user connects again, so
    // automatic reconnects do not wipe what went wrong (kMaxLogLines caps it).
    if (newDrive)
        m_log->setStringList({});
    resetCodes();
    resetDiagnostics();
    m_clock.start();
    m_clockStart = QDateTime::currentDateTime();

    m_transport = factory();
    connect(m_transport, &Transport::opened, this, [this, generation] {
        if (isCurrent(generation))
            onOpened();
    });
    connect(m_transport, &Transport::errorOccurred, this, [this, generation](const QString &message) {
        if (isCurrent(generation))
            fail(message);
    });
    connect(m_transport, &Transport::closed, this, [this, generation] {
        if (isCurrent(generation))
            fail(tr("The adapter closed the connection"));
    });
    m_elm.setTransport(m_transport);

    appendLog(newDrive ? tr("Connecting to %1").arg(name) : tr("Reconnecting to %1").arg(name));
    setStatus(tr("Connecting to %1…").arg(name));
    setState(Connecting);
    startService();
    m_connectTimeout.start(kConnectTimeoutMs);
    m_transport->open();
}

void ObdSession::teardown()
{
    ++m_generation;
    m_connectTimeout.stop();
    m_idleTimer.stop();
    m_rateTimer.stop();
    m_polling = false;
    m_elm.setTransport(nullptr);
    stopGps();
    stopRecording();
    m_fuel->endSession();
    m_healthTimer.stop();
    m_milTimer.stop();
    if (m_battery && m_batteryAuto) {
        // Connected with the engine off but no start followed, or the
        // connection dropped while waiting for the charging voltage: what
        // was measured is still worth keeping. Not when the test began as
        // the engine stopped at the end of a drive: right after it, the
        // battery shows the alternator's surface charge (13.1 V on 11 Dec
        // 2026), not a resting voltage.
        if (m_battery->engineStarted() || !m_engine.ran())
            saveBatteryRecord(*m_battery, true);
        m_battery.reset();
        m_batteryAuto = false;
        m_batteryResult = {{QStringLiteral("phase"), QStringLiteral("idle")}};
        emit batteryTestChanged();
    } else if (m_battery) {
        m_battery.reset();
        m_batteryResult = {{QStringLiteral("phase"), QStringLiteral("idle")},
                           {QStringLiteral("message"), tr("The connection dropped during the test. Some adapters restart while the starter turns.")}};
        emit batteryTestChanged();
    }
    m_batteryAutoHeld = false;
    m_milBaselineDone = false;
    m_milAlerts.clear();
    m_carOdometerSeen = false;
    if (m_testsBusy) {
        m_testsBusy = false;
        emit testsChanged();
    }
    if (m_transport) {
        m_transport->disconnect(this);
        m_transport->close();
        m_transport->deleteLater();
        m_transport = nullptr;
    }
    if (m_dtcBusy) {
        m_dtcBusy = false;
        emit dtcChanged();
    }
    if (m_sampleRate != 0) {
        m_sampleRate = 0;
        emit sampleRateChanged();
    }
}

void ObdSession::fail(const QString &message)
{
    teardown();
    appendLog(QStringLiteral("! ") + message);
    setStatus(message);
    scheduleReconnect();
    setState(Failed);
    if (!reconnecting())
        stopService();
}

void ObdSession::setState(State state)
{
    if (m_state == state)
        return;
    m_state = state;
    emit stateChanged();
}

void ObdSession::setStatus(const QString &text)
{
    if (m_statusText == text)
        return;
    m_statusText = text;
    emit statusTextChanged();
}

void ObdSession::appendLog(const QString &line)
{
    const double seconds = m_clock.isValid() ? m_clock.elapsed() / 1000.0 : 0.0;
    const int row = m_log->rowCount();
    m_log->insertRows(row, 1);
    m_log->setData(m_log->index(row), QStringLiteral("%1  %2").arg(seconds, 7, 'f', 2).arg(line));
    if (m_log->rowCount() > kMaxLogLines)
        m_log->removeRows(0, m_log->rowCount() - kMaxLogLines);
}

// --- Initialization and discovery ------------------------------------------

void ObdSession::onOpened()
{
    m_connectTimeout.stop();
    setState(Initializing);
    setStatus(tr("Initializing the ELM327 adapter…"));
    m_elm.setVerbose(true);

    const quint64 generation = m_generation;
    auto resetTimedOut = std::make_shared<bool>(false);
    m_elm.send(QStringLiteral("ATZ"), [this, generation, resetTimedOut](const Elm327::Reply &reply) {
        if (!isCurrent(generation))
            return;
        *resetTimedOut = reply.error == QLatin1String("TIMEOUT");
        for (const QString &line : reply.lines) {
            if (line.contains(QLatin1String("ELM")) || line.contains(QLatin1String("STN"))) {
                m_adapterInfo = line;
                break;
            }
        }
        emit infoChanged();
    }, 5000);

    // Echo, linefeeds, spaces and headers off; adaptive timing; automatic protocol.
    // The first command may get lost on a fresh link, but when the next one
    // goes unanswered too, the adapter itself is stuck: a cheap one can hang
    // until it loses power, which the car's OBD port never cuts.
    // The faster requests of an earlier connection may be what hung it, so
    // they go off too.
    m_elm.send(QStringLiteral("ATE0"), [this, generation, resetTimedOut](const Elm327::Reply &reply) {
        if (!isCurrent(generation) || !*resetTimedOut || reply.error != QLatin1String("TIMEOUT"))
            return;
        if (m_fastRequests) {
            setFastRequests(false);
            appendLog(tr("Faster requests turned off: the adapter stopped answering while they were on"));
        }
        fail(tr("The adapter does not answer. Unplug it from the car for a few seconds, then try again."));
    });
    for (const char *command : {"ATL0", "ATS0", "ATH0", "ATAT1", "ATSP0"})
        m_elm.send(QString::fromLatin1(command));

    m_elm.send(QStringLiteral("ATRV"), [this, generation](const Elm327::Reply &reply) {
        if (!isCurrent(generation))
            return;
        if (const auto volts = elm::parseVoltage(reply.lines))
            appendLog(tr("Battery: %1 V").arg(*volts, 0, 'f', 1));
        setStatus(tr("Waiting for the car's ECU (the ignition must be on)…"));
    });

    // The first request makes the adapter search for the car's protocol,
    // which can take several seconds.
    m_elm.send(QStringLiteral("0100"), [this, generation](const Elm327::Reply &reply) {
        if (!isCurrent(generation))
            return;
        const auto mask = elm::supportedMask(reply.lines, 0x00);
        if (!mask) {
            const QString why = reply.error.isEmpty() ? tr("no answer") : reply.error;
            fail(tr("The car did not answer (%1). Is the ignition on?").arg(why));
            return;
        }
        m_elm.send(QStringLiteral("ATDPN"), [this, generation](const Elm327::Reply &r) {
            if (!isCurrent(generation) || r.lines.isEmpty())
                return;
            m_protocol = elm::protocolName(r.lines.first());
            m_isCan = elm::isCanProtocol(r.lines.first());
            emit infoChanged();
            // On CAN, headers tell the ECUs' answers apart, which lets one
            // request ask for several PIDs (see pollBatch).
            const int headerChars = elm::canHeaderLength(r.lines.first());
            m_canHeaderChars = headerChars;
            if (headerChars == 0 || !m_fastRequests)
                return;
            m_fastUsed = true;
            m_elm.send(QStringLiteral("ATH1"), [this, generation, headerChars](const Elm327::Reply &h) {
                if (!isCurrent(generation) || !h.lines.contains(QStringLiteral("OK")))
                    return;
                m_elm.setCanHeaderLength(headerChars);
                const obd::Batching::Limits limits = rememberedBatching();
                m_batching.start(true, limits);
                if (limits.maxPids < obd::Batching::kMaxPids || limits.singleFrame)
                    appendLog(tr("This adapter took up to %1 sensors per request before; starting from that")
                                  .arg(limits.maxPids));
                // With headers each ECU's answer is told apart, so the number
                // of answers to expect can be learned and sent with requests.
                m_elm.send(QStringLiteral("01001"), [this, generation](const Elm327::Reply &probe) {
                    if (!isCurrent(generation))
                        return;
                    m_responseCount = elm::takesResponseCount(probe.lines);
                    appendLog(m_responseCount ? tr("The adapter takes response counts: requests end sooner")
                                              : tr("The adapter does not take response counts"));
                });
            });
        });
        setState(Discovering);
        setStatus(tr("Discovering sensors…"));
        addSupported(0x00, *mask);
        if (*mask & 1u)
            discoverRange(0x20);
        else
            finishDiscovery();
    }, 20000);
}

void ObdSession::discoverRange(quint8 basePid)
{
    const quint64 generation = m_generation;
    m_elm.send(QStringLiteral("01") + obd::hex2(basePid), [this, generation, basePid](const Elm327::Reply &reply) {
        if (!isCurrent(generation))
            return;
        const auto mask = elm::supportedMask(reply.lines, basePid);
        if (mask)
            addSupported(basePid, *mask);
        if (mask && (*mask & 1u) && basePid < 0xC0)
            discoverRange(quint8(basePid + 0x20));
        else
            finishDiscovery();
    }, 5000);
}

void ObdSession::addSupported(quint8 basePid, quint32 mask)
{
    const QList<quint8> pids = obd::pidsFromMask(mask, basePid);
    for (quint8 pid : pids)
        m_supported.insert(pid);
}

void ObdSession::finishDiscovery()
{
    // The VIN first: it says which car this is, and so whose settings (its
    // custom sensors, fuel figures, service reminders) the rest uses.
    const quint64 generation = m_generation;
    m_elm.send(QStringLiteral("0902"), [this, generation](const Elm327::Reply &reply) {
        if (!isCurrent(generation))
            return;
        m_vin = elm::parseVin(reply.lines);
        const QString lastVin = QSettings().value(QStringLiteral("car/vin")).toString();
        if (!m_vin.isEmpty()) {
            appendLog(QStringLiteral("VIN: ") + m_vin);
            emit infoChanged();
            if (vin::isValid(m_vin))
                QSettings().setValue(QStringLiteral("car/vin"), m_vin);
            emit carChanged();
        }
        const QString car = vin::isValid(m_vin) ? m_vin : m_vin == SimEcu::vin() ? QStringLiteral("demo") : QString();
        if (!car.isEmpty())
            useCar(car, lastVin);
        setUpSensors();
        startPolling();
    }, 5000);
}

void ObdSession::setUpSensors()
{
    QList<quint8> pids(m_supported.begin(), m_supported.end());
    std::sort(pids.begin(), pids.end());

    std::vector<SensorModel::Entry> entries;
    QStringList charted;
    QStringList other;

    // Each sensor keeps one color in every tab.
    const auto nextColor = [&entries] { return SensorSeries::paletteColor(int(entries.size())); };

    SensorModel::Entry voltage;
    voltage.key = QString::fromLatin1(kVoltageKey);
    voltage.favorite = true;
    voltage.series = new SensorSeries(tr("Battery voltage (adapter)"), QStringLiteral("V"), 1, 0, 16,
                                      nextColor(), &m_clock, this);
    entries.push_back(voltage);

    for (quint8 pid : std::as_const(pids)) {
        if (obd::isSupportMaskPid(pid))
            continue;
        const obd::PidInfo *info = obd::findPid(pid);
        if (!info) {
            other << obd::hex2(pid);
            continue;
        }
        SensorModel::Entry e;
        e.key = modeKey(pid);
        e.pid = pid;
        e.favorite = info->favorite;
        e.series = new SensorSeries(obd::displayName(*info), QString::fromUtf8(info->unit), info->decimals,
                                    info->min, info->max, nextColor(), &m_clock, this);
        entries.push_back(e);
        charted << obd::hex2(pid);
    }

    // Worked out from other sensors: lambda from a current-type oxygen
    // sensor (34-3B) when the car has no voltage-type one (24-2B) for it,
    // and the engine's torque and power.
    for (quint8 pid : std::as_const(pids)) {
        const int lambdaPid = derived::lambdaPidFor(pid);
        if (lambdaPid < 0 || m_supported.contains(quint8(lambdaPid)))
            continue;
        const obd::PidInfo *info = obd::findPid(quint8(lambdaPid));
        SensorModel::Entry e;
        e.key = modeKey(quint8(lambdaPid));
        e.pid = lambdaPid;
        e.derived = true;
        e.series = new SensorSeries(obd::displayName(*info), QString::fromUtf8(info->unit), info->decimals,
                                    info->min, info->max, nextColor(), &m_clock, this);
        entries.push_back(e);
    }
    if (m_supported.contains(0x62) && m_supported.contains(0x63)) {
        SensorModel::Entry torque;
        torque.key = QStringLiteral("torque");
        torque.pid = derived::kTorquePid;
        torque.derived = true;
        torque.favorite = true;
        torque.series = new SensorSeries(tr("Engine torque"), QStringLiteral("Nm"), 0, 0, 400, nextColor(), &m_clock, this);
        entries.push_back(torque);
        if (m_supported.contains(0x0C)) {
            SensorModel::Entry power;
            power.key = QStringLiteral("power");
            power.pid = derived::kPowerPid;
            power.derived = true;
            power.favorite = true;
            power.series = new SensorSeries(tr("Engine power"), QStringLiteral("kW"), 0, 0, 200, nextColor(), &m_clock, this);
            entries.push_back(power);
        }
    }

    // The user's own sensors, after the standard ones.
    m_customFormulas.clear();
    const QList<custom::Sensor> customs = custom::load();
    for (qsizetype i = 0; i < customs.size(); ++i) {
        const custom::Sensor &c = customs[i];
        QString error;
        const int formula = custom::validate(c).isEmpty() ? m_customFormulas.compile(c.formula, &error) : -1;
        if (formula < 0) {
            appendLog(tr("Custom sensor %1 skipped: %2").arg(c.name, error.isEmpty() ? custom::validate(c) : error));
            continue;
        }
        SensorModel::Entry e;
        e.key = QStringLiteral("custom:") + c.name;
        e.pid = kCustomPidBase - int(i);
        e.favorite = true;
        e.command = c.command;
        e.header = c.header;
        e.formula = formula;
        e.series = new SensorSeries(c.name, c.unit, 2, c.min, c.max, nextColor(), &m_clock, this);
        entries.push_back(e);
    }

#ifdef OBD_HAVE_POSITIONING
    // The phone's GPS speed, read by startGps rather than polled.
    if (m_gpsLogging) {
        const obd::PidInfo *speed = obd::findPid(0x0D);
        SensorModel::Entry e;
        e.key = QStringLiteral("GPS");
        e.pid = gps::kSpeedPid;
        e.series = new SensorSeries(tr("GPS speed"), QStringLiteral("km/h"), 0, speed ? speed->min : 0,
                                    speed ? speed->max : 200, nextColor(), &m_clock, this);
        entries.push_back(e);
    }
#endif

    // Keep the user's previous choices if they fit this car, else the defaults.
    const auto restore = [&entries](const QString &settingsKey, const auto &byDefault) {
        const QStringList saved = QSettings().value(settingsKey).toStringList();
        const bool useSaved = std::any_of(entries.begin(), entries.end(), [&](const SensorModel::Entry &e) {
            return e.pid >= 0 && saved.contains(e.key);
        });
        QList<bool> flags;
        for (const SensorModel::Entry &e : entries)
            flags << (useSaved ? saved.contains(e.key) : byDefault(e));
        return flags;
    };
    const QList<bool> active = restore(QStringLiteral("sensors/active"),
                                       [](const SensorModel::Entry &e) { return e.favorite; });
    const QList<bool> pinned = restore(QStringLiteral("sensors/pinned"), [](const SensorModel::Entry &e) {
        return e.pid == 0x0C || e.pid == 0x0D || e.pid == 0x11 || e.pid == 0x04;
    });
    for (size_t i = 0; i < entries.size(); ++i) {
        entries[i].active = active[qsizetype(i)];
        entries[i].pinned = pinned[qsizetype(i)];
        entries[i].series->setRangeWindow(m_windowSeconds);
    }

    m_sensors->setEntries(std::move(entries));
    m_seriesByPid.clear();
    for (int row = 0; row < m_sensors->size(); ++row)
        m_seriesByPid.insert(m_sensors->entry(row).pid, m_sensors->entry(row).series);
    m_gpsRow = rowOfPid(gps::kSpeedPid);
    m_torqueRow = rowOfPid(derived::kTorquePid);
    m_powerRow = rowOfPid(derived::kPowerPid);
    m_lambdaRows.clear();
    for (int row = 0; row < m_sensors->size(); ++row) {
        const SensorModel::Entry &e = m_sensors->entry(row);
        if (e.derived && e.pid >= 0)
            m_lambdaRows.insert(e.pid + 0x10, row);
    }
    emit sensorCountChanged();
    m_fuel->startSession(availablePids(), std::exchange(m_newDrive, false));
    appendLog(tr("Sensors: %1").arg(charted.join(QLatin1Char(' '))));
    if (!other.isEmpty())
        appendLog(tr("Supported but not charted (status PIDs): %1").arg(other.join(QLatin1Char(' '))));
    forgetForeignOdometer();
}

// --- Cars ----------------------------------------------------------------------

void ObdSession::useCar(const QString &id, const QString &lastVin)
{
    QSettings settings;
    QString from = cars::current(settings);
    if (from.isEmpty()) {
        // The first car since cars were kept apart: what is there so far
        // belongs to the last car seen, else to this one.
        from = vin::isValid(lastVin) ? lastVin : id;
        settings.setValue(QStringLiteral("cars/current"), from);
    }
    if (from == id)
        return;
    m_fuel->save();
    cars::swap(settings, from, id);
    settings.sync();
    m_batteryHistory = battery::historyFromJson(settings.value(QStringLiteral("battery/history")).toString());
    m_service = service::fromJson(settings.value(QStringLiteral("service/items")).toString());
    m_carMake = settings.value(QStringLiteral("car/make")).toString();
    m_carModel = settings.value(QStringLiteral("car/model")).toString();
    m_carYear = settings.value(QStringLiteral("car/year"), 0).toInt();
    m_fuel->load();
    appendLog(tr("Another car (%1): its own service reminders, fuel figures and battery tests are in use")
                  .arg(id == QLatin1String("demo") ? tr("Demo car") : id));
    emit carChanged();
    emit serviceChanged();
    emit batteryHistoryChanged();
    emit customSensorsChanged();
    emit accelChanged();
}

void ObdSession::forgetForeignOdometer()
{
    // Before cars were kept apart, any car's odometer (PID A6) became the
    // reminders' one, so a car without it may have another car's; one read
    // since then carries the car's VIN.
    QSettings settings;
    if (settings.value(QStringLiteral("service/odometerSource")).toString() != QLatin1String("car")
        || !settings.value(QStringLiteral("service/odometerVin")).toString().isEmpty() || m_supported.contains(0xA6))
        return;
    for (const char *key : {"service/odometer", "service/odometerAppKm", "service/odometerAt", "service/odometerSource"})
        settings.remove(QString::fromLatin1(key));
    appendLog(tr("The odometer saved for the service reminders was another car's; type this car's in Service reminders"));
    emit serviceChanged();
}

QVariantList ObdSession::knownCars() const
{
    return cars::list(QSettings());
}

void ObdSession::forgetCar(const QString &id)
{
    QSettings settings;
    cars::forget(settings, id);
    emit carChanged();
}

// --- Polling -----------------------------------------------------------------

void ObdSession::startPolling()
{
    m_elm.setVerbose(false);
    m_failStreak = 0;
    m_engine.reset();
    m_samples = 0;
    m_rateTimer.start();
    startRecording();
    m_healthTimer.start();
    m_milTimer.start();
    setState(Running);
    setStatus(tr("%n sensor(s) found", nullptr, m_sensors->size() - 1));
    appendLog(m_batching.on() ? tr("Polling started, up to %1 sensors per request").arg(m_batching.maxPids())
                             : tr("Polling started"));
    pollNext();
    pollCheckEngine(); // the baseline for check engine alerts
    startGps();
}

int ObdSession::pollIntervalMs(const SensorModel::Entry &e) const
{
    // Sensors on screen as often as the adapter allows (fast ones) or every
    // second or two; the rest, recorded in the background, less often. The
    // fuel meter's count as on screen: read only every 10 s or so behind the
    // sensors shown when the adapter takes one PID at a time, their gaps
    // went over FuelMeter's limit and a warm-up's fuel went uncounted
    // (11 Dec 2026, mass air flow every 13 s).
    const obd::Pace pace = e.pid < 0 ? obd::Pace::Medium : obd::pace(quint8(e.pid));
    const bool shown = e.shown() || m_focusPids.contains(e.pid) || m_fuelPids.contains(e.pid)
                       || m_shownSources.contains(e.pid);
    switch (pace) {
    case obd::Pace::Fast: return shown ? 100 : 1000;
    case obd::Pace::Medium: return shown ? 1000 : 2000;
    case obd::Pace::Slow: return shown ? 2000 : 5000;
    }
    return 1000;
}

QSet<int> ObdSession::availablePids() const
{
    QSet<int> pids;
    for (int row = 0; row < m_sensors->size(); ++row) {
        const SensorModel::Entry &e = m_sensors->entry(row);
        if (e.available && e.pid >= 0)
            pids.insert(e.pid);
    }
    return pids;
}

void ObdSession::pollNext()
{
    if (m_state != Running || m_paused || m_polling)
        return;
    if (m_battery && (!m_batteryAuto || ++m_batteryStep % 3 != 0)) {
        // The automatic test, which may wait a long time for the start,
        // lets every third poll through so the other sensors go on.
        pollBatteryStep();
        return;
    }
    if (m_batching.waiting()) {
        // NO DATA to several PIDs: engine speed alone tells whether the car
        // answers at all, and if not, it marks the engine off (m_engine),
        // which keeps the sensors on the dashboard.
        if (const int rpm = rowOfPid(0x0C); rpm >= 0 && m_sensors->entry(rpm).available) {
            pollEntry(rpm);
            return;
        }
    }
    // Ask for the sensor that is most overdue relative to its interval, so
    // that when the adapter cannot keep up every sensor slows down evenly.
    const qint64 nowMs = m_clock.elapsed();
    int best = -1;
    double bestRatio = 1.0;
    qint64 nextDueMs = 500;
    QList<std::pair<double, int>> due; // (ratio, row) of sensors that may join a batch
    // A sensor worked out from others has them read as it would be itself.
    QSet<int> wantedSources;
    m_shownSources.clear();
    for (int row = 0; row < m_sensors->size(); ++row) {
        const SensorModel::Entry &e = m_sensors->entry(row);
        if (!e.derived)
            continue;
        const bool shown = e.shown() || m_focusPids.contains(e.pid) || m_fuelPids.contains(e.pid);
        const bool wanted = shown || m_recordAll;
        const QList<int> sources = e.pid == derived::kTorquePid  ? QList<int>{0x62, 0x63}
                                   : e.pid == derived::kPowerPid ? QList<int>{0x62, 0x63, 0x0C}
                                                                 : QList<int>{e.pid + 0x10};
        for (int source : sources) {
            if (wanted)
                wantedSources.insert(source);
            if (shown)
                m_shownSources.insert(source);
        }
    }
    for (int row = 0; row < m_sensors->size(); ++row) {
        const SensorModel::Entry &e = m_sensors->entry(row);
        // The fuel meter's sensors are read whenever connected, so that it
        // keeps counting with the screen off or another tab open.
        if (!e.available
            || !(e.shown() || m_recordAll || m_fuelPids.contains(e.pid) || m_focusPids.contains(e.pid) || wantedSources.contains(e.pid)))
            continue;
        if (e.pid == gps::kSpeedPid || e.derived)
            continue; // read from the GPS, or worked out from other sensors
        const int interval = pollIntervalMs(e);
        const qint64 waited = nowMs - e.lastPollMs;
        const double ratio = double(waited) / interval;
        if (m_batching.on() && ratio >= kBatchDueRatio && canBatch(e))
            due.append({ratio, row});
        if (ratio >= bestRatio) {
            best = row;
            bestRatio = ratio;
        } else {
            nextDueMs = std::min(nextDueMs, interval - waited);
        }
    }
    if (best < 0) {
        m_idleTimer.start(int(std::max<qint64>(nextDueMs, 20)));
        return;
    }
    // After NO DATA to several PIDs one goes alone (see handleBatchReply).
    if (m_batching.on() && !m_batching.waiting() && canBatch(m_sensors->entry(best))) {
        // The most overdue sensor, and the others that are at least half due;
        // after long answers failed, only as many as one CAN frame carries,
        // and after that as few PIDs as worked (see obd::Batching).
        std::sort(due.begin(), due.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
        QList<int> rows = {best};
        QList<int> lengths = {m_sensors->entry(best).dataLength};
        for (const auto &[ratio, row] : std::as_const(due)) {
            if (rows.size() >= m_batching.maxPids())
                break;
            if (row == best)
                continue;
            const int length = m_sensors->entry(row).dataLength;
            if (m_batching.singleFrame() && elm::mode01AnswerBytes(lengths + QList<int>{length}) > elm::kSingleFrameBytes)
                continue;
            rows << row;
            lengths << length;
        }
        if (rows.size() > 1) {
            pollBatch(rows);
            return;
        }
    }
    pollEntry(best);
}

bool ObdSession::canBatch(const SensorModel::Entry &e) const
{
    return e.pid >= 0 && e.dataLength > 0 && e.batchMisses < kBatchMissesBeforeSingle;
}

void ObdSession::pollBatch(const QList<int> &rows)
{
    QString command = QStringLiteral("01");
    int responders = 0;
    for (int row : rows) {
        SensorModel::Entry &e = m_sensors->entry(row);
        e.lastPollMs = m_clock.elapsed();
        command += obd::hex2(quint8(e.pid));
        responders = std::max(responders, e.responders);
    }
    // How the adapter counts the frames of a longer answer is not known,
    // so the count goes only with answers of one frame per ECU.
    if (m_batching.singleFrame())
        command += responseCount(responders);
    const quint64 generation = m_generation;
    m_polling = true;
    m_elm.send(command, [this, generation, rows](const Elm327::Reply &reply) {
        if (!isCurrent(generation))
            return;
        m_polling = false;
        handleBatchReply(rows, reply);
        if (m_state == Running)
            QMetaObject::invokeMethod(this, &ObdSession::pollNext, Qt::QueuedConnection);
    }, kBatchTimeoutMs);
}

QString ObdSession::responseCount(int responders) const
{
    if (!m_responseCount || responders < 1 || responders > 15)
        return {};
    return QString::number(responders, 16).toUpper();
}

void ObdSession::handleBatchReply(const QList<int> &rows, const Elm327::Reply &reply)
{
    QHash<quint8, int> lengths;
    for (int row : rows) {
        const SensorModel::Entry &e = m_sensors->entry(row);
        lengths.insert(quint8(e.pid), e.dataLength);
    }
    const QHash<quint8, QByteArray> values = elm::mode01Values(reply.lines, lengths);
    const double t = m_clock.elapsed() / 1000.0;
    QList<int> missing;
    for (int row : rows) {
        SensorModel::Entry &e = m_sensors->entry(row);
        const auto data = values.constFind(quint8(e.pid));
        const std::optional<double> value = data == values.cend() ? std::nullopt : obd::decode(quint8(e.pid), *data);
        if (value) {
            recordValue(row, t, *value);
            recordLambda(e.pid, *data, t);
            e.batchMisses = 0;
        } else {
            missing << row;
        }
    }
    if (missing.size() == rows.size()) {
        // Nothing usable: the car or the adapter may not take several PIDs
        // at once, or the adapter may fail answers longer than one CAN
        // frame or requests for more than a few PIDs, so shorter and then
        // smaller ones are tried next. The sensors themselves are not
        // blamed; they are read singly later. NO DATA counts only once a
        // single request shows the car answering: switching the engine off
        // at the end of every drive on 11 Dec 2026 turned combined requests
        // off and forgot the adapter's limits, which the next connection
        // spent 16 s learning again.
        if (reply.error == QLatin1String("NO DATA"))
            m_batching.noData(int(rows.size()));
        else
            batchingStepped(m_batching.failed(int(rows.size())));
        countFailure(reply.error);
        return;
    }
    if (m_batching.answered(int(rows.size())))
        rememberBatching(true);
    for (int row : std::as_const(missing)) {
        SensorModel::Entry &e = m_sensors->entry(row);
        if (++e.batchMisses == kBatchMissesBeforeSingle)
            appendLog(tr("%1: missing from combined requests, read on its own").arg(e.series->name()));
    }
}

void ObdSession::batchingStepped(obd::Batching::Step step)
{
    switch (step) {
    case obd::Batching::Step::SingleFrame:
        appendLog(tr("Long requests for several sensors failed; trying shorter ones"));
        break;
    case obd::Batching::Step::FewerPids:
        appendLog(tr("Requests for more sensors at once failed; now at most %1 per request").arg(m_batching.maxPids()));
        break;
    case obd::Batching::Step::Off:
        appendLog(tr("Requests for several sensors failed; reading one sensor at a time"));
        // Not remembered: the next connection learns again from the start.
        rememberBatching(false);
        break;
    case obd::Batching::Step::None:
        break;
    }
}

void ObdSession::pollEntry(int row)
{
    SensorModel::Entry &e = m_sensors->entry(row);
    e.lastPollMs = m_clock.elapsed();
    const QString command = e.isCustom() ? e.command
                            : e.pid < 0  ? QString::fromLatin1(kVoltageKey)
                                         : QStringLiteral("01") + obd::hex2(quint8(e.pid)) + responseCount(e.responders);
    const quint64 generation = m_generation;
    m_polling = true;
    // A custom sensor with a CAN header: address that ECU for this one
    // request, then the default (functional) address again.
    const bool header = e.isCustom() && !e.header.isEmpty() && m_canHeaderChars > 0;
    if (header)
        m_elm.send(QStringLiteral("ATSH") + e.header);
    m_elm.send(command, [this, generation, row](const Elm327::Reply &reply) {
        if (!isCurrent(generation))
            return;
        m_polling = false;
        handlePollReply(row, reply);
        if (m_state == Running)
            QMetaObject::invokeMethod(this, &ObdSession::pollNext, Qt::QueuedConnection);
    });
    if (header)
        m_elm.send(QStringLiteral("ATSH") + (m_canHeaderChars == 8 ? QStringLiteral("18DB33F1") : QStringLiteral("7DF")));
}

void ObdSession::handlePollReply(int row, const Elm327::Reply &reply)
{
    SensorModel::Entry &e = m_sensors->entry(row);
    std::optional<double> value;
    if (e.isCustom()) {
        if (const auto payload = elm::customPayload(reply.lines, e.command))
            value = m_customFormulas.evaluate(e.formula, *payload);
    } else if (e.pid < 0) {
        value = elm::parseVoltage(reply.lines);
    } else if (const auto payload = elm::mode01Payload(reply.lines, quint8(e.pid))) {
        value = obd::decode(quint8(e.pid), *payload);
        if (value)
            recordLambda(e.pid, *payload, m_clock.elapsed() / 1000.0);
        // Its length, to find it in answers to several PIDs at once, and
        // how many ECUs answer it, learned from a request without a count.
        if (value && m_batching.on())
            e.dataLength = int(payload->size());
        if (value && m_canHeaderChars > 0 && e.responders == 0)
            e.responders = elm::mode01Responders(reply.lines, quint8(e.pid));
    }
    // After NO DATA to several PIDs: was the car silent, or did only the
    // combined request fail?
    if (m_batching.waiting() && e.pid >= 0 && !e.isCustom())
        batchingStepped(m_batching.single(value.has_value()));

    if (value) {
        recordValue(row, m_clock.elapsed() / 1000.0, *value);
        return;
    }

    // A sensor the car stopped answering is dropped from the dashboard;
    // timeouts and bus errors say nothing about the sensor itself, and
    // neither does silence with the engine off: with the ignition off the
    // ECU answers nothing (on 11 Dec 2026 half a minute of it during a
    // warm-up dropped vehicle speed for the rest of the drive).
    const bool sensorProblem = reply.error.isEmpty() || reply.error == QLatin1String("NO DATA");
    if (e.pid == 0x0C && reply.error == QLatin1String("NO DATA"))
        m_engine.noData();
    if (e.pid == 0x0C && reply.error == QLatin1String("NO DATA") && m_failStreak < 3) {
        // Some cars do not answer engine speed with the engine off; the
        // sensor stays, and the next start gets measured.
        startAutoBatteryTest();
        countFailure(reply.error);
        return;
    }
    if (sensorProblem && !m_engine.off() && (e.pid >= 0 || e.isCustom()) && ++e.misses >= kMissesBeforeUnavailable) {
        appendLog(tr("%1: no data, removed from the dashboard").arg(e.series->name()));
        m_sensors->setAvailable(row, false);
        m_fuel->setAvailablePids(availablePids());
    }
    countFailure(reply.error);
}

void ObdSession::recordValue(int row, double t, double value)
{
    if (m_lastFix && t - m_lastFix->t > gps::kStaleSeconds) {
        // No fix for a while (a tunnel, an underground car park): readings
        // get no position rather than an old one.
        m_lastFix.reset();
        m_recorder.clearPosition();
        setGpsStatus(tr("Waiting for a GPS fix…"));
    }
    SensorModel::Entry &e = m_sensors->entry(row);
    e.series->append(t, value);
    m_recorder.record(row, t, value);
    m_fuel->addSample(e.pid, t, value);
    if (m_alertsEnabled)
        deliver(m_alerts.addReading(e.pid, t, value));
    if (e.pid == 0x62 && m_torqueRow >= 0) {
        // Torque from its share of the reference (PID 63, read once in a
        // while), power from that and the latest engine speed.
        const double reference = latestValue(0x63, -1);
        if (reference > 0) {
            const double nm = derived::torqueNm(value, reference);
            recordValue(m_torqueRow, t, nm);
            const int rpmRow = rowOfPid(0x0C);
            const SensorSeries *rpm = rpmRow >= 0 ? m_sensors->entry(rpmRow).series : nullptr;
            if (m_powerRow >= 0 && rpm && rpm->hasValue() && t - rpm->lastTime() <= 2)
                recordValue(m_powerRow, t, derived::powerKw(nm, rpm->value()));
        }
    }
    if (e.pid == 0xA6 && !m_carOdometerSeen) {
        // The car's own odometer becomes the reference for later, offline.
        m_carOdometerSeen = true;
        QSettings settings;
        settings.setValue(QStringLiteral("service/odometer"), value);
        settings.setValue(QStringLiteral("service/odometerAppKm"), m_fuel->totalTotals().km);
        settings.setValue(QStringLiteral("service/odometerSource"), QStringLiteral("car"));
        settings.setValue(QStringLiteral("service/odometerVin"), m_vin);
        emit serviceChanged();
    }
    if (e.pid == 0x0C && m_engine.rpm(value) == battery::EngineWatch::Change::Started)
        restoreSensors();
    if (e.pid == 0x0C && !m_battery) {
        if (value < 50)
            startAutoBatteryTest();
        else if (value > battery::Test::kStartRpm)
            m_batteryAutoHeld = false;
    }
    if (m_accelActive && e.pid == 0x0D) {
        const accel::State before = m_accel.state();
        m_accel.addSpeed(t, value);
        if (m_accel.state() == accel::State::Done && before != accel::State::Done) {
            const double time = *m_accel.time100();
            QSettings settings;
            const double best = settings.value(QStringLiteral("accel/best100"), 0.0).toDouble();
            if (best <= 0 || time < best)
                settings.setValue(QStringLiteral("accel/best100"), time);
            appendLog(tr("0–100 km/h in %1 s").arg(time, 0, 'f', 2));
        }
        if (m_accel.state() == accel::State::Running)
            m_accelTick.start();
        else
            m_accelTick.stop();
        emit accelChanged();
    }
    m_sinceData.start();
    e.misses = 0;
    m_failStreak = 0;
    ++m_samples;
}

void ObdSession::restoreSensors()
{
    QStringList names;
    for (int row = 0; row < m_sensors->size(); ++row) {
        SensorModel::Entry &e = m_sensors->entry(row);
        if (e.available || e.misses < kMissesBeforeUnavailable)
            continue;
        e.misses = 0;
        m_sensors->setAvailable(row, true);
        names << e.series->name();
    }
    if (names.isEmpty())
        return;
    m_fuel->setAvailablePids(availablePids());
    appendLog(tr("Engine running, back on the dashboard: %1").arg(names.join(QStringLiteral(", "))));
}

void ObdSession::recordLambda(int pid, const QByteArray &data, double t)
{
    // PIDs 34-3B start with the same lambda as 24-2B.
    const int row = m_lambdaRows.value(pid, -1);
    if (row < 0)
        return;
    if (const auto lambda = obd::decode(quint8(derived::lambdaPidFor(pid)), data))
        recordValue(row, t, *lambda);
}

void ObdSession::countFailure(const QString &error)
{
    if (++m_failStreak >= kFailuresBeforeLost) {
        // No answer at all, not even NO DATA as when the engine stops: the
        // adapter itself went quiet. Some cheap ones hang on the faster
        // requests, so those stay off from now on (Settings turns them on).
        if (error == QLatin1String("TIMEOUT") && m_fastUsed) {
            setFastRequests(false);
            appendLog(tr("Faster requests turned off: the adapter stopped answering while they were on"));
            fail(tr("The adapter stopped answering. Faster requests are now off; if it does not come back, unplug it from the car for a few seconds."));
            return;
        }
        const QString why = error.isEmpty() ? tr("no valid data") : error;
        fail(tr("Lost contact with the car (%1)").arg(why));
    }
}

// --- Recording -----------------------------------------------------------------

void ObdSession::setGpsLogging(bool on)
{
    if (m_gpsLogging == on)
        return;
    m_gpsLogging = on;
    QSettings().setValue(QStringLiteral("record/gps"), on);
    emit gpsChanged();
}

void ObdSession::setGpsStatus(const QString &status)
{
    if (m_gpsStatus == status)
        return;
    m_gpsStatus = status;
    emit gpsChanged();
}

void ObdSession::startGps()
{
#ifdef OBD_HAVE_POSITIONING
    if (m_gpsRow < 0 || m_gps)
        return;
    const quint64 generation = m_generation;
    const auto begin = [this, generation] {
        if (!isCurrent(generation) || m_state != Running || m_gps)
            return;
        m_gps = QGeoPositionInfoSource::createDefaultSource(this);
        if (!m_gps) {
            setGpsStatus(tr("This device has no GPS"));
            appendLog(QStringLiteral("! ") + m_gpsStatus);
            return;
        }
        m_gps->setPreferredPositioningMethods(QGeoPositionInfoSource::SatellitePositioningMethods);
        m_gps->setUpdateInterval(1000);
        connect(m_gps, &QGeoPositionInfoSource::positionUpdated, this, &ObdSession::gpsPosition);
        connect(m_gps, &QGeoPositionInfoSource::errorOccurred, this, [this](QGeoPositionInfoSource::Error error) {
            switch (error) {
            case QGeoPositionInfoSource::AccessError:
                setGpsStatus(tr("Location permission was denied"));
                break;
            case QGeoPositionInfoSource::ClosedError:
                setGpsStatus(tr("Location is turned off in the phone's settings"));
                checkLocation(background::locationEnabled());
                break;
            case QGeoPositionInfoSource::UpdateTimeoutError:
                setGpsStatus(tr("No GPS fix"));
                break;
            default:
                setGpsStatus(tr("GPS error"));
                break;
            }
            appendLog(QStringLiteral("! GPS: ") + m_gpsStatus);
        });
        m_gps->startUpdates();
        setGpsStatus(tr("Waiting for a GPS fix…"));
        appendLog(tr("GPS on: speed and position recorded"));
        updateServiceLocation();
        // With the phone's Location switch off the GPS just stays silent, so
        // the switch itself is watched (Android only).
        if (background::supported()) {
            m_locationTimer.start();
            checkLocation(background::locationEnabled());
        }
    };
#if QT_CONFIG(permissions)
    QLocationPermission permission;
    permission.setAccuracy(QLocationPermission::Precise);
    permission.setAvailability(QLocationPermission::WhenInUse);
    switch (qApp->checkPermission(permission)) {
    case Qt::PermissionStatus::Undetermined:
        qApp->requestPermission(permission, this, [this, begin](const QPermission &result) {
            if (result.status() == Qt::PermissionStatus::Granted) {
                begin();
            } else {
                setGpsStatus(tr("Location permission was denied"));
                appendLog(QStringLiteral("! GPS: ") + m_gpsStatus);
            }
        });
        return;
    case Qt::PermissionStatus::Denied:
        setGpsStatus(tr("Location permission was denied. Allow \"Location\" for this app in Android settings."));
        appendLog(QStringLiteral("! GPS: ") + m_gpsStatus);
        return;
    case Qt::PermissionStatus::Granted:
        break;
    }
#endif
    begin();
#endif
}

void ObdSession::stopGps()
{
    m_locationTimer.stop();
#ifdef OBD_HAVE_POSITIONING
    if (m_gps) {
        m_gps->stopUpdates();
        disconnect(m_gps, nullptr, this, nullptr);
        m_gps->deleteLater();
        m_gps = nullptr;
    }
#endif
    m_lastFix.reset();
    m_recorder.clearPosition();
    setGpsStatus(QString());
}

#ifdef OBD_HAVE_POSITIONING
void ObdSession::gpsPosition(const QGeoPositionInfo &info)
{
    if (m_state != Running || m_gpsRow < 0 || !info.isValid() || !info.coordinate().isValid())
        return;
    const QGeoCoordinate c = info.coordinate();
    gps::Fix fix;
    fix.t = m_clock.elapsed() / 1000.0;
    fix.latitude = c.latitude();
    fix.longitude = c.longitude();
    if (info.hasAttribute(QGeoPositionInfo::HorizontalAccuracy))
        fix.accuracy = info.attribute(QGeoPositionInfo::HorizontalAccuracy);
    // The GPS's own speed (Doppler) when it gives one, which is steadier
    // than the distance between two fixes.
    double kmh = -1;
    if (info.hasAttribute(QGeoPositionInfo::GroundSpeed))
        kmh = info.attribute(QGeoPositionInfo::GroundSpeed) * 3.6;
    else if (m_lastFix)
        kmh = gps::speedKmh(*m_lastFix, fix);
    m_lastFix = fix;
    m_recorder.setPosition(fix.latitude, fix.longitude,
                           c.type() == QGeoCoordinate::Coordinate3D ? c.altitude() : qQNaN());
    if (kmh >= 0)
        recordValue(m_gpsRow, fix.t, kmh);
    setGpsStatus(fix.accuracy >= 0 ? tr("GPS fix, ±%1 m").arg(qRound(fix.accuracy)) : tr("GPS fix"));
}
#endif

// The phone's Location switch (every 10 s while the GPS records): a warning
// once each time it is found off, and when it comes back the GPS is started
// again, since a source that found it off may have given up.
void ObdSession::checkLocation(bool on)
{
    switch (m_locationWatch.report(on)) {
    case gps::LocationWatch::Action::Warn:
        setGpsStatus(tr("Location is turned off in the phone's settings"));
        deliver({{QStringLiteral("gps"), tr("Location is off"),
                  tr("GPS speed and position are not being recorded. Turn on Location in the phone's quick settings.")}});
        break;
    case gps::LocationWatch::Action::Restart:
#ifdef OBD_HAVE_POSITIONING
        if (m_gps) {
            m_gps->stopUpdates();
            m_gps->startUpdates();
        }
#endif
        setGpsStatus(tr("Waiting for a GPS fix…"));
        appendLog(tr("Location is on again: GPS restarted"));
        break;
    case gps::LocationWatch::Action::None:
        break;
    }
}

void ObdSession::updateServiceLocation()
{
    // A service may only use the location while the app is in front when it
    // was started for that; it started before the GPS, so it is told again.
    if (!m_serviceOn || m_serviceLocation || !m_gps)
        return;
    m_serviceLocation = true;
    background::start(tr("OBD Reader · %1").arg(m_connectionName), m_serviceText, true);
}

void ObdSession::setRecordAll(bool on)
{
    if (m_recordAll == on)
        return;
    m_recordAll = on;
    QSettings().setValue(QStringLiteral("record/all"), on);
    emit recordAllChanged();
    if (m_state == Running)
        pollNext();
}

void ObdSession::startRecording()
{
    // Column names stay in English whatever the UI language, so that the
    // recording viewer can map them back to PIDs (obd::pidByName).
    QStringList columns;
    for (int row = 0; row < m_sensors->size(); ++row) {
        const SensorModel::Entry &e = m_sensors->entry(row);
        const obd::PidInfo *info = e.pid >= 0 ? obd::findPid(quint8(e.pid)) : nullptr;
        const QString name = e.pid == -1                ? obd::adapterVoltageName()
                             : e.pid == gps::kSpeedPid ? gps::speedName()
                             : e.pid == derived::kTorquePid ? derived::torqueName()
                             : e.pid == derived::kPowerPid ? derived::powerName()
                             : info                     ? QString::fromUtf8(info->name)
                                                        : e.series->name();
        columns << (e.series->unit().isEmpty() ? name : QStringLiteral("%1 [%2]").arg(name, e.series->unit()));
    }
    m_recorder.setPositionColumns(m_gpsRow >= 0);
    m_recorder.clearPosition();
    if (m_recorder.start(Recorder::defaultDirectory(), m_connectionName, columns, m_clockStart))
        appendLog(tr("Recording to %1").arg(QFileInfo(m_recorder.filePath()).fileName()));
    else
        appendLog(tr("! Cannot record: %1").arg(m_recorder.errorString()));
    emit recordingChanged();
    refreshRecordings();
}

void ObdSession::stopRecording()
{
    if (!m_recorder.isRecording())
        return;
    m_recorder.stop();
    emit recordingChanged();
    refreshRecordings();
}

void ObdSession::refreshRecordings()
{
    m_recorder.flush(); // so the current file shows its real size
    const QDir dir(Recorder::defaultDirectory());
    const QFileInfoList files = dir.entryInfoList({QStringLiteral("obd_*.csv")}, QDir::Files, QDir::Time);
    const QLocale locale;
    QSettings settings;
    QStringList fileNames;
    for (const QFileInfo &file : files)
        fileNames << file.fileName();
    recordingnames::keepOnly(settings, fileNames);
    m_recordings.clear();
    for (const QFileInfo &file : files) {
        // obd_<yyyyMMdd>_<HHmmss>_<connection>.csv
        const QStringList parts = file.completeBaseName().split(QLatin1Char('_'));
        const QDateTime started = parts.size() >= 3
                                      ? QDateTime::fromString(parts[1] + parts[2], QStringLiteral("yyyyMMddHHmmss"))
                                      : file.lastModified();
        QString connection = parts.size() >= 4 ? parts.mid(3).join(QLatin1Char(' ')) : QString();
        const bool current = m_recorder.isRecording() && file.absoluteFilePath() == QFileInfo(m_recorder.filePath()).absoluteFilePath();
        QVariantMap item;
        item.insert(QStringLiteral("path"), file.absoluteFilePath());
        const QString name = recordingnames::name(settings, file.fileName());
        const QString date = locale.toString(started.isValid() ? started : file.lastModified(), QLocale::ShortFormat);
        QStringList details{connection.replace(QLatin1Char('-'), QLatin1Char(' ')), locale.formattedDataSize(file.size())};
        if (!name.isEmpty())
            details.prepend(date);
        item.insert(QStringLiteral("exportName"), recordingnames::exportFileName(file.fileName(), name));
        item.insert(QStringLiteral("name"), name);
        item.insert(QStringLiteral("date"), date);
        item.insert(QStringLiteral("title"), name.isEmpty() ? date : name);
        item.insert(QStringLiteral("details"), details.join(QStringLiteral(" · ")));
        item.insert(QStringLiteral("current"), current);
        m_recordings << item;
    }
    emit recordingsChanged();
}

QString ObdSession::exportRecording(const QString &path, const QUrl &target)
{
    if (QFileInfo(path).absoluteFilePath() == QFileInfo(m_recorder.filePath()).absoluteFilePath())
        m_recorder.flush();

    QFile source(path);
    if (!source.open(QIODevice::ReadOnly))
        return tr("Cannot read the recording: %1").arg(source.errorString());

    // On Android the save dialog returns a content:// URL, which QFile opens
    // through the system's content resolver.
    const QString destinationName = target.isLocalFile() ? target.toLocalFile() : target.toString();
    QFile destination(destinationName);
    if (!destination.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return tr("Cannot write the file: %1").arg(destination.errorString());

    qint64 copied = 0;
    while (!source.atEnd()) {
        const QByteArray chunk = source.read(256 * 1024);
        if (chunk.isEmpty() || destination.write(chunk) != chunk.size())
            return tr("Writing the file failed: %1").arg(destination.errorString());
        copied += chunk.size();
    }
    destination.close();
    appendLog(tr("Exported %1 to %2").arg(QFileInfo(path).fileName(), destinationName));
    return tr("Saved %1").arg(QLocale().formattedDataSize(copied));
}

void ObdSession::deleteRecording(const QString &path)
{
    if (QFileInfo(path).absoluteFilePath() == QFileInfo(m_recorder.filePath()).absoluteFilePath()
        && m_recorder.isRecording())
        return; // the current session's file stays while it is written
    // Only files in the recordings folder.
    if (QFileInfo(path).absolutePath() != QFileInfo(Recorder::defaultDirectory()).absoluteFilePath())
        return;
    if (QFile::remove(path)) {
        QSettings settings;
        recordingnames::setName(settings, QFileInfo(path).fileName(), {});
    }
    refreshRecordings();
}

void ObdSession::renameRecording(const QString &path, const QString &name)
{
    QSettings settings;
    recordingnames::setName(settings, QFileInfo(path).fileName(), name);
    refreshRecordings();
}

// --- Fault codes ---------------------------------------------------------------

void ObdSession::resetDiagnostics()
{
    m_isCan = false;
    m_seriesByPid.clear();
    m_readiness.clear();
    m_healthChecks.clear();
    m_testsBusy = false;
    m_testsRead = false;
    m_testsStatus.clear();
    m_testResults.clear();
    m_carInfo.clear();
    emit healthChanged();
    emit testsChanged();
    emit carInfoChanged();
}

void ObdSession::evaluateHealth()
{
    if (m_sensors->size() == 0)
        return;
    const health::Lookup lookup = [this](int pid) -> const SensorSeries * { return m_seriesByPid.value(pid); };
    m_healthChecks.clear();
    for (const health::Check &check : health::evaluate(lookup, m_clock.elapsed() / 1000.0)) {
        m_healthChecks << QVariantMap{
            {QStringLiteral("title"), check.title},
            {QStringLiteral("status"), health::statusKey(check.status)},
            {QStringLiteral("value"), check.value},
            {QStringLiteral("detail"), check.detail},
        };
    }
    emit healthChanged();
}

void ObdSession::readTests()
{
    if (m_state != Running || m_testsBusy)
        return;
    if (!m_isCan) {
        m_testsRead = true;
        m_testsStatus = tr("Test results need a car on a CAN protocol (most cars from 2008 on). This car uses %1.").arg(m_protocol);
        emit testsChanged();
        return;
    }
    m_testsBusy = true;
    m_testResults.clear();
    m_testMids.clear();
    m_testsStatus = tr("Asking which tests the car has…");
    emit testsChanged();
    discoverTests(0x00);
}

void ObdSession::discoverTests(quint8 baseMid)
{
    const quint64 generation = m_generation;
    m_elm.send(QStringLiteral("06") + obd::hex2(baseMid), [this, generation, baseMid](const Elm327::Reply &reply) {
        if (!isCurrent(generation))
            return;
        const auto mask = elm::supportedMask(reply.lines, baseMid, 0x06);
        if (mask) {
            for (quint8 mid : obd::pidsFromMask(*mask, baseMid)) {
                if (!obd::isSupportMaskPid(mid))
                    m_testMids << mid;
            }
        }
        if (mask && (*mask & 1u) && baseMid < 0xE0) {
            discoverTests(quint8(baseMid + 0x20));
            return;
        }
        if (m_testMids.isEmpty()) {
            m_testsBusy = false;
            m_testsRead = true;
            m_testsStatus = tr("The car reports no test results (%1).")
                                .arg(reply.error.isEmpty() ? tr("no answer") : reply.error);
            emit testsChanged();
            return;
        }
        m_testsStatus = tr("Reading %n monitor(s)…", nullptr, int(m_testMids.size()));
        emit testsChanged();
        queryTests(m_testMids);
    }, 5000);
}

void ObdSession::queryTests(QList<quint8> mids)
{
    const quint64 generation = m_generation;
    const quint8 mid = mids.takeFirst();
    m_elm.send(QStringLiteral("06") + obd::hex2(mid), [this, generation, mid, mids](const Elm327::Reply &reply) {
        if (!isCurrent(generation))
            return;
        for (const obd::TestResult &r : obd::parseTests(reply.lines)) {
            if (r.mid != mid)
                continue;
            const QLocale c = QLocale::c();
            const auto format = [&](double v) {
                return c.toString(v, 'f', r.decimals) + (r.unit.isEmpty() ? QString() : QStringLiteral(" ") + r.unit);
            };
            // Where the value sits between the limits, for a bar (0..1).
            double position = -1;
            if (r.hasLimits && r.max > r.min)
                position = std::clamp((r.value - r.min) / (r.max - r.min), 0.0, 1.0);
            m_testResults << QVariantMap{
                {QStringLiteral("monitor"), obd::monitorName(r.mid)},
                {QStringLiteral("test"), obd::testName(r.mid, r.tid)},
                {QStringLiteral("value"), format(r.value)},
                {QStringLiteral("limits"), r.hasLimits ? tr("limits %1 … %2").arg(format(r.min), format(r.max)) : QString()},
                {QStringLiteral("status"), !r.hasLimits ? QStringLiteral("info") : r.passed ? QStringLiteral("pass") : QStringLiteral("fail")},
                {QStringLiteral("position"), position},
            };
        }
        if (!mids.isEmpty()) {
            queryTests(mids);
            return;
        }
        int failed = 0;
        for (const QVariant &v : std::as_const(m_testResults))
            failed += v.toMap().value(QStringLiteral("status")).toString() == QLatin1String("fail");
        m_testsBusy = false;
        m_testsRead = true;
        m_testsStatus = failed > 0 ? tr("%n test(s) outside their limits", nullptr, failed)
                                   : tr("%n test result(s), all within limits", nullptr, int(m_testResults.size()));
        appendLog(QStringLiteral("Mode 06: ") + m_testsStatus);
        emit testsChanged();
    }, 4000);
}

void ObdSession::resetCodes()
{
    m_dtcBusy = false;
    m_dtcRead = false;
    m_milOn = false;
    m_milCount = -1;
    m_dtcStatus.clear();
    m_dtcCodes.clear();
    m_freezeFrame.clear();
    emit dtcChanged();
}

void ObdSession::readFreezeFrame(quint8 basePid, QList<quint8> pids)
{
    // The PIDs the frame holds come as a mask, like the live ones: 02 00 00,
    // then 02 20 00 while bit 0 is set.
    const quint64 generation = m_generation;
    m_elm.send(QStringLiteral("02") + obd::hex2(basePid) + QStringLiteral("00"),
               [this, generation, basePid, pids](const Elm327::Reply &reply) mutable {
        if (!isCurrent(generation))
            return;
        const auto payload = elm::mode02Payload(reply.lines, basePid, 0);
        if (payload && payload->size() >= 4) {
            const quint32 mask = quint32(quint8(payload->at(0))) << 24 | quint32(quint8(payload->at(1))) << 16
                                 | quint32(quint8(payload->at(2))) << 8 | quint32(quint8(payload->at(3)));
            pids << obd::pidsFromMask(mask, basePid);
            if ((mask & 1u) && basePid < 0xC0) {
                readFreezeFrame(quint8(basePid + 0x20), pids);
                return;
            }
        }
        if (!pids.isEmpty())
            readFreezeFrameValues(pids);
    }, 3000);
}

void ObdSession::readFreezeFrameValues(const QList<quint8> &pids)
{
    const quint64 generation = m_generation;
    // PID 02 of mode 02 is the code that stored the frame.
    m_elm.send(QStringLiteral("020200"), [this, generation](const Elm327::Reply &reply) {
        if (!isCurrent(generation))
            return;
        const auto payload = elm::mode02Payload(reply.lines, 0x02, 0);
        if (!payload || payload->size() < 2 || (payload->at(0) == 0 && payload->at(1) == 0))
            return;
        m_freezeFrame.insert(QStringLiteral("code"), dtc::fromBytes(quint8(payload->at(0)), quint8(payload->at(1))));
        m_freezeFrame.insert(QStringLiteral("values"), QVariantList());
        emit dtcChanged();
    }, 3000);

    for (quint8 pid : pids) {
        const obd::PidInfo *info = obd::findPid(pid);
        if (!info)
            continue;
        m_elm.send(QStringLiteral("02") + obd::hex2(pid) + QStringLiteral("00"),
                   [this, generation, pid, info](const Elm327::Reply &reply) {
            if (!isCurrent(generation) || !m_freezeFrame.contains(QStringLiteral("code")))
                return;
            const auto payload = elm::mode02Payload(reply.lines, pid, 0);
            const auto value = payload ? obd::decode(pid, *payload) : std::nullopt;
            if (!value)
                return;
            QVariantList values = m_freezeFrame.value(QStringLiteral("values")).toList();
            const QString unit = QString::fromUtf8(info->unit);
            values << QVariantMap{
                {QStringLiteral("name"), obd::displayName(*info)},
                {QStringLiteral("value"), QLocale::c().toString(*value, 'f', info->decimals)
                                              + (unit.isEmpty() ? QString() : QStringLiteral(" ") + unit)},
            };
            m_freezeFrame.insert(QStringLiteral("values"), values);
            emit dtcChanged();
        }, 3000);
    }
}

void ObdSession::readCodes()
{
    if (m_state != Running || m_dtcBusy)
        return;
    m_dtcBusy = true;
    m_dtcCodes.clear();
    m_freezeFrame.clear();
    m_milOn = false;
    m_milCount = -1;
    m_dtcStatus = tr("Reading fault codes…");
    emit dtcChanged();

    // The requests queue up between the sensor polls.
    const quint64 generation = m_generation;
    m_elm.send(QStringLiteral("0101"), [this, generation](const Elm327::Reply &reply) {
        if (!isCurrent(generation))
            return;
        const auto payload = elm::mode01Payload(reply.lines, 0x01);
        if (payload && !payload->isEmpty()) {
            const auto a = quint8(payload->at(0));
            m_milOn = a & 0x80;
            m_milCount = a & 0x7F;
            m_readiness.clear();
            for (const obd::Monitor &monitor : obd::readiness(*payload)) {
                m_readiness << QVariantMap{
                    {QStringLiteral("name"), monitor.name},
                    {QStringLiteral("supported"), monitor.supported},
                    {QStringLiteral("complete"), monitor.complete},
                };
            }
        }
    }, 3000);

    struct Kind {
        const char *command;
        quint8 service;
        const char *name;
    };
    static const Kind kKinds[] = {
        {"03", 0x03, "stored"},
        {"07", 0x07, "pending"},
        {"0A", 0x0A, "permanent"},
    };
    for (const Kind &kind : kKinds) {
        const bool last = &kind == &kKinds[std::size(kKinds) - 1];
        m_elm.send(QString::fromLatin1(kind.command), [this, generation, kind, last](const Elm327::Reply &reply) {
            if (!isCurrent(generation))
                return;
            const QStringList codes = dtc::parse(reply.lines, kind.service);
            for (const QString &code : codes) {
                QVariantMap entry = codeEntry(code);
                entry.insert(QStringLiteral("kind"), QString::fromLatin1(kind.name));
                m_dtcCodes << entry;
            }
            appendLog(QStringLiteral("%1 (%2): %3")
                          .arg(QString::fromLatin1(kind.name), QString::fromLatin1(kind.command),
                               codes.isEmpty() ? (reply.error.isEmpty() ? tr("none") : reply.error)
                                               : codes.join(QStringLiteral(", "))));
            if (last) {
                finishCodes(std::exchange(m_dtcNote, QString()));
                const QList<dtchistory::Code> fresh = recordCodes();
                if (!m_milAlerts.isEmpty()) {
                    QList<alerts::Alert> raised = std::exchange(m_milAlerts, {});
                    QStringList named;
                    for (const dtchistory::Code &c : fresh.isEmpty() ? QList<dtchistory::Code>() : fresh)
                        named << QStringLiteral("%1: %2").arg(c.code, c.description);
                    if (!named.isEmpty()) {
                        raised.first().text = named.mid(0, 3).join(QLatin1Char('\n'))
                                              + QLatin1Char('\n') + tr("Open Diagnostics for the freeze frame and history.");
                        raised = {raised.first()};
                    }
                    deliver(raised);
                }
                const bool stored = std::any_of(m_dtcCodes.begin(), m_dtcCodes.end(), [](const QVariant &code) {
                    return code.toMap().value(QStringLiteral("kind")).toString() == QLatin1String("stored");
                });
                if (stored)
                    readFreezeFrame();
            }
        }, 5000);
    }
}

void ObdSession::finishCodes(const QString &prefix)
{
    m_dtcBusy = false;
    m_dtcRead = true;
    QStringList parts;
    if (!prefix.isEmpty())
        parts << prefix;
    if (m_milCount >= 0)
        parts << (m_milOn ? tr("Check engine light ON") : tr("Check engine light off"));
    parts << (m_dtcCodes.isEmpty() ? tr("No fault codes") : tr("%n fault code(s)", nullptr, int(m_dtcCodes.size())));
    m_dtcStatus = parts.join(QStringLiteral(" · "));
    emit dtcChanged();
}

void ObdSession::clearCodes()
{
    if (m_state != Running || m_dtcBusy)
        return;
    m_dtcBusy = true;
    m_dtcStatus = tr("Clearing fault codes…");
    emit dtcChanged();
    appendLog(tr("Clearing fault codes (mode 04)"));

    const quint64 generation = m_generation;
    m_elm.send(QStringLiteral("04"), [this, generation](const Elm327::Reply &reply) {
        if (!isCurrent(generation))
            return;
        bool cleared = false;
        bool refused = false;
        for (const QString &line : reply.lines) {
            const QString c = elm::compact(line);
            cleared = cleared || c.startsWith(QLatin1String("44"));
            refused = refused || c.startsWith(QLatin1String("7F04"));
        }
        m_dtcBusy = false;
        if (cleared) {
            appendLog(tr("Fault codes cleared"));
            dtchistory::addClear(m_dtcHistory[dtchistory::carKey(lastVin())], QDateTime::currentDateTime(), currentDistance());
            saveDtcHistory();
            m_dtcNote = tr("Codes cleared");
            m_freezeFrame.clear();
            readCodes();
            return;
        }
        m_dtcStatus = refused
                          ? tr("The car refused to clear the codes. Switch the engine off, leave the ignition on and try again.")
                          : tr("Clearing failed: %1")
                                .arg(reply.error.isEmpty() ? reply.lines.join(QLatin1Char(' ')) : reply.error);
        appendLog(QStringLiteral("! ") + m_dtcStatus);
        emit dtcChanged();
    }, 10000);
}

// --- Bluetooth -----------------------------------------------------------------

bool ObdSession::bluetoothAvailable() const
{
#ifdef OBD_HAVE_BLUETOOTH
    return true;
#else
    return false;
#endif
}

bool ObdSession::scanning() const
{
#ifdef OBD_HAVE_BLUETOOTH
    return m_agent && m_agent->isActive();
#else
    return false;
#endif
}

void ObdSession::withBluetoothPermission(std::function<void()> action)
{
#if QT_CONFIG(permissions) && defined(OBD_HAVE_BLUETOOTH)
    QBluetoothPermission permission;
    permission.setCommunicationModes(QBluetoothPermission::Access);
    switch (qApp->checkPermission(permission)) {
    case Qt::PermissionStatus::Undetermined:
        qApp->requestPermission(permission, this, [this, action](const QPermission &result) {
            if (result.status() == Qt::PermissionStatus::Granted)
                action();
            else
                setStatus(tr("Bluetooth permission was denied"));
        });
        return;
    case Qt::PermissionStatus::Denied:
        setStatus(tr("Bluetooth permission was denied. Allow \"Nearby devices\" for this app in Android settings."));
        return;
    case Qt::PermissionStatus::Granted:
        break;
    }
#endif
    action();
}

void ObdSession::startScan()
{
#ifdef OBD_HAVE_BLUETOOTH
    withBluetoothPermission([this] {
        QBluetoothLocalDevice local;
        if (!local.isValid()) {
            setStatus(tr("This device has no Bluetooth"));
            return;
        }
        if (local.hostMode() == QBluetoothLocalDevice::HostPoweredOff) {
            local.powerOn();
            setStatus(tr("Turning Bluetooth on… press Scan again"));
            return;
        }
        if (!m_agent) {
            m_agent = new QBluetoothDeviceDiscoveryAgent(this);
            m_agent->setLowEnergyDiscoveryTimeout(10000);
            connect(m_agent, &QBluetoothDeviceDiscoveryAgent::deviceDiscovered, this, &ObdSession::onDeviceDiscovered);
            connect(m_agent, &QBluetoothDeviceDiscoveryAgent::finished, this, [this] {
                emit scanningChanged();
                if (m_state == Disconnected || m_state == Failed)
                    setStatus(tr("Scan finished: %n device(s)", nullptr, int(m_devices.size())));
            });
            connect(m_agent, &QBluetoothDeviceDiscoveryAgent::canceled, this, &ObdSession::scanningChanged);
            connect(m_agent, &QBluetoothDeviceDiscoveryAgent::errorOccurred, this, [this] {
                setStatus(tr("Bluetooth scan failed: %1").arg(m_agent->errorString()));
                emit scanningChanged();
            });
        }
        m_devices.clear();
        m_deviceInfos.clear();
        emit devicesChanged();
        m_agent->start(QBluetoothDeviceDiscoveryAgent::ClassicMethod | QBluetoothDeviceDiscoveryAgent::LowEnergyMethod);
        setStatus(tr("Scanning for Bluetooth devices…"));
        emit scanningChanged();
    });
#else
    setStatus(tr("This build has no Bluetooth support"));
#endif
}

void ObdSession::stopScan()
{
#ifdef OBD_HAVE_BLUETOOTH
    if (m_agent && m_agent->isActive()) {
        m_agent->stop();
        emit scanningChanged();
    }
#endif
}

#ifdef OBD_HAVE_BLUETOOTH
void ObdSession::onDeviceDiscovered(const QBluetoothDeviceInfo &info)
{
    const QBluetoothAddress address = info.address();
    if (address.isNull())
        return;
    const auto config = info.coreConfigurations();
    const bool ble = (config & QBluetoothDeviceInfo::LowEnergyCoreConfiguration)
                     && !(config & QBluetoothDeviceInfo::BaseRateCoreConfiguration);
    const QString key = address.toString();
    m_deviceInfos.insert(key, info);

    QVariantMap device;
    device.insert(QStringLiteral("name"), info.name().isEmpty() ? tr("(no name)") : info.name());
    device.insert(QStringLiteral("address"), key);
    device.insert(QStringLiteral("ble"), ble);
    device.insert(QStringLiteral("likelyObd"), looksLikeObd(info.name()));

    auto existing = std::find_if(m_devices.begin(), m_devices.end(), [&](const QVariant &v) {
        return v.toMap().value(QStringLiteral("address")).toString() == key;
    });
    if (existing != m_devices.end())
        *existing = device;
    else
        m_devices << device;

    std::stable_sort(m_devices.begin(), m_devices.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value(QStringLiteral("likelyObd")).toBool() > b.toMap().value(QStringLiteral("likelyObd")).toBool();
    });
    emit devicesChanged();
}
#endif

// --- Background ------------------------------------------------------------------

bool ObdSession::backgroundSupported() const
{
    return background::supported();
}

bool ObdSession::keepRunning() const
{
    return m_background && background::supported();
}

void ObdSession::setBackground(bool on)
{
    if (m_background == on)
        return;
    m_background = on;
    QSettings().setValue(QStringLiteral("background/enabled"), on);
    emit backgroundChanged();
    if (on) {
        if (m_state != Disconnected && m_state != Failed)
            startService();
    } else {
        m_reconnectTimer.stop();
        stopService();
        emit stateChanged(); // no longer reconnecting
    }
}

bool ObdSession::batteryRestricted() const
{
    return background::batteryRestricted();
}

void ObdSession::allowBackground()
{
    background::requestUnrestricted();
}

void ObdSession::startService()
{
    if (!keepRunning())
        return;
    if (m_serviceOn) {
        // Android does not let an app start a service from the background,
        // as after an automatic reconnect; the running one just gets news.
        updateService();
        return;
    }
    m_serviceOn = true;
    m_serviceText = m_statusText;
    m_serviceLocation = m_gps != nullptr;
    background::setDisconnectLabel(tr("Disconnect"));
    background::start(tr("OBD Reader · %1").arg(m_connectionName), m_serviceText, m_serviceLocation);
    m_serviceTimer.start();
}

void ObdSession::updateService()
{
    if (!m_serviceOn)
        return;
    QString text;
    switch (m_state) {
    case Running:
        text = m_paused ? tr("Paused") : m_fuel->summary().join(QLatin1Char('\n'));
        break;
    case Failed:
        text = reconnecting() ? tr("Connection lost, reconnecting…") : m_statusText;
        break;
    default:
        text = m_statusText;
        break;
    }
    if (text == m_serviceText)
        return;
    m_serviceText = text;
    background::setDisconnectLabel(tr("Disconnect")); // the language may have changed
    background::update(tr("OBD Reader · %1").arg(m_connectionName), text);
}

void ObdSession::stopService()
{
    m_serviceTimer.stop();
    if (!m_serviceOn)
        return;
    m_serviceOn = false;
    m_serviceLocation = false;
    background::stop();
}

void ObdSession::scheduleReconnect()
{
    // Only a connection that worked is retried, and only for a while after
    // the car last answered: a parked car is left alone.
    if (!keepRunning() || !m_lastFactory || !m_sinceData.isValid() || m_sinceData.elapsed() > kReconnectForMs)
        return;
    m_reconnectTimer.start(kReconnectDelayMs);
    appendLog(tr("Reconnecting in %1 s").arg(kReconnectDelayMs / 1000));
}

// --- Battery history -------------------------------------------------------------

void ObdSession::saveBatteryRecord(const battery::Test &test, bool automatic)
{
    battery::Record record;
    record.time = QDateTime::currentDateTime();
    record.rest = test.rest();
    if (test.engineStarted()) {
        record.crank = test.cranking();
        record.charge = test.charging();
    }
    record.coolant = m_batteryCoolant;
    if (!record.coldKnown()) {
        // Coolant is read slowly: its first reading after the test began.
        if (const int row = rowOfPid(0x05); row >= 0) {
            for (const SensorSeries::Sample &sample : m_sensors->entry(row).series->samples()) {
                if (sample.t >= m_batteryStartedAt) {
                    record.coolant = sample.v;
                    break;
                }
            }
        }
    }
    record.automatic = automatic;
    if (record.rest < 0 && record.crank < 0)
        return;
    battery::addRecord(m_batteryHistory, record);
    QSettings().setValue(QStringLiteral("battery/history"), battery::historyToJson(m_batteryHistory));
    emit batteryHistoryChanged();

    if (m_alertsEnabled && battery::weak(record)) {
        const QString volts = QLocale::c().toString(record.cold() && record.crank >= 0 && record.crank < 9.6 ? record.crank : record.rest, 'f', 1);
        const QString text = record.cold() && record.crank >= 0 && record.crank < 9.6
                                 ? tr("A cold start cranked down to %1 V. Have the battery tested before it fails to start the car.").arg(volts)
                                 : tr("The battery rested at %1 V before the start: it is weak or discharged. Have it tested.").arg(volts);
        deliver({alerts::Alert{QStringLiteral("battery-weak"), tr("Battery weak"), text}});
    }
}

QVariantList ObdSession::batteryHistory() const
{
    const auto volts = [](double v) { return v < 0 ? QString() : QLocale::c().toString(v, 'f', 2) + QStringLiteral(" V"); };
    const auto verdict = [](battery::Verdict v) {
        switch (v) {
        case battery::Verdict::Ok: return QStringLiteral("ok");
        case battery::Verdict::Watch: return QStringLiteral("watch");
        case battery::Verdict::Bad: return QStringLiteral("bad");
        case battery::Verdict::None: break;
        }
        return QString();
    };
    const QLocale locale;
    QVariantList list;
    for (const battery::Record &r : m_batteryHistory) {
        list << QVariantMap{
            {QStringLiteral("date"), locale.toString(r.time, QLocale::ShortFormat)},
            {QStringLiteral("rest"), volts(r.rest)},
            {QStringLiteral("crank"), volts(r.crank)},
            {QStringLiteral("charge"), volts(r.charge)},
            {QStringLiteral("restVerdict"), verdict(battery::Test::restVerdict(r.rest))},
            {QStringLiteral("crankVerdict"), verdict(battery::Test::crankVerdict(r.crank))},
            {QStringLiteral("chargeVerdict"), verdict(battery::Test::chargeVerdict(r.charge))},
            {QStringLiteral("temperature"), !r.coldKnown() ? QString() : r.cold() ? QStringLiteral("cold") : QStringLiteral("warm")},
            {QStringLiteral("auto"), r.automatic},
            {QStringLiteral("restValue"), r.rest},
            {QStringLiteral("crankValue"), r.crank},
            {QStringLiteral("time"), r.time.toMSecsSinceEpoch()},
        };
    }
    return list;
}

void ObdSession::clearBatteryHistory()
{
    m_batteryHistory.clear();
    QSettings().remove(QStringLiteral("battery/history"));
    emit batteryHistoryChanged();
}

// --- Fault code history ------------------------------------------------------------

dtchistory::Distance ObdSession::currentDistance() const
{
    dtchistory::Distance d;
    d.odometer = latestValue(0xA6, -1);
    if (d.odometer < 0) {
        // The app's own distance, counted only while connected.
        d.odometer = m_fuel->totalTotals().km;
        d.appDistance = true;
    }
    d.sinceClear = latestValue(0x31, -1);
    d.withLight = latestValue(0x21, -1);
    return d;
}

QList<dtchistory::Code> ObdSession::recordCodes()
{
    QList<dtchistory::Code> codes;
    for (const QVariant &v : std::as_const(m_dtcCodes)) {
        const QVariantMap m = v.toMap();
        codes << dtchistory::Code{m.value(QStringLiteral("code")).toString(), m.value(QStringLiteral("kind")).toString(),
                                  m.value(QStringLiteral("description")).toString()};
    }
    if (codes.isEmpty())
        return {};
    const QList<dtchistory::Code> fresh = dtchistory::addRead(m_dtcHistory[dtchistory::carKey(lastVin())], codes,
                                                              QDateTime::currentDateTime(), currentDistance());
    saveDtcHistory();
    return fresh;
}

void ObdSession::saveDtcHistory()
{
    QSettings().setValue(QStringLiteral("dtc/history"), dtchistory::toJson(m_dtcHistory));
    emit dtcHistoryChanged();
}

QVariantList ObdSession::dtcHistory() const
{
    const QLocale locale;
    QVariantList list;
    for (const dtchistory::Summary &s : dtchistory::summarize(m_dtcHistory.value(dtchistory::carKey(lastVin())))) {
        QStringList cleared;
        for (const QDateTime &t : s.cleared)
            cleared << locale.toString(t, QLocale::ShortFormat);
        QStringList cameBack;
        for (double km : s.cameBackKm)
            cameBack << (km < 0 ? QString() : tr("%1 km").arg(QLocale::c().toString(km, 'f', 0)));
        list << QVariantMap{
            {QStringLiteral("code"), s.code},
            {QStringLiteral("description"), s.description},
            {QStringLiteral("kinds"), s.kinds},
            {QStringLiteral("first"), locale.toString(s.first, QLocale::ShortFormat)},
            {QStringLiteral("last"), locale.toString(s.last, QLocale::ShortFormat)},
            {QStringLiteral("times"), s.times},
            {QStringLiteral("cleared"), cleared},
            {QStringLiteral("cameBack"), cameBack},
        };
    }
    return list;
}

void ObdSession::clearDtcHistory()
{
    m_dtcHistory.remove(dtchistory::carKey(lastVin()));
    saveDtcHistory();
}

// --- Report for a mechanic ---------------------------------------------------------

void ObdSession::makeReport()
{
    if (m_reportPending)
        return;
    m_reportPending = true;
    m_reportStatus = tr("Preparing the report…");
    emit reportChanged();
    if (m_state == Running) {
        // Fresh data for what has not been read this connection.
        if (!m_dtcRead && !m_dtcBusy)
            readCodes();
        if (!m_carInfo.value(QStringLiteral("read")).toBool())
            readCarInfo();
        if (!m_testsRead && !m_testsBusy)
            readTests();
        m_reportTimer.start();
    }
    checkReport();
}

void ObdSession::checkReport()
{
    if (!m_reportPending)
        return;
    const bool done = m_state != Running
                      || (m_dtcRead && !m_dtcBusy && m_carInfo.value(QStringLiteral("read")).toBool()
                          && !m_carInfo.value(QStringLiteral("busy")).toBool() && m_testsRead && !m_testsBusy);
    if (done)
        QMetaObject::invokeMethod(this, &ObdSession::finishReport, Qt::QueuedConnection);
}

void ObdSession::finishReport()
{
    if (!m_reportPending)
        return;
    m_reportPending = false;
    m_reportTimer.stop();
    const QString text = reportText();
    const QString subject = tr("Car report %1").arg(QLocale().toString(QDate::currentDate(), QLocale::ShortFormat));
    if (background::supported()) {
        background::shareText(subject, text);
        m_reportStatus = tr("Choose where to send the report.");
    } else {
        QGuiApplication::clipboard()->setText(text);
        m_reportStatus = tr("The report is copied to the clipboard.");
    }
    appendLog(tr("Report made (%n line(s))", nullptr, int(text.count(QLatin1Char('\n')))));
    emit reportChanged();
}

QString ObdSession::reportText()
{
    evaluateHealth();
    report::Data d;
    d.time = QDateTime::currentDateTime();
    const QVariantMap vin = vinInfo();
    d.make = codeMake();
    d.model = m_carModel;
    d.year = m_carYear > 0 ? m_carYear : vin.value(QStringLiteral("year")).toInt();
    d.vin = lastVin();
    for (const QVariant &v : m_carInfo.value(QStringLiteral("values")).toList()) {
        const QVariantMap m = v.toMap();
        d.distances << report::Item{m.value(QStringLiteral("name")).toString(), m.value(QStringLiteral("value")).toString()};
    }

    d.codesRead = m_dtcRead;
    d.checkEngine = m_milCount >= 0 ? (m_milOn ? 1 : 0) : -1;
    for (const QVariant &v : std::as_const(m_dtcCodes)) {
        const QVariantMap m = v.toMap();
        d.codes << report::Code{m.value(QStringLiteral("code")).toString(), m.value(QStringLiteral("kind")).toString(),
                                m.value(QStringLiteral("description")).toString()};
    }
    d.freezeCode = m_freezeFrame.value(QStringLiteral("code")).toString();
    for (const QVariant &v : m_freezeFrame.value(QStringLiteral("values")).toList()) {
        const QVariantMap m = v.toMap();
        d.freezeFrame << report::Item{m.value(QStringLiteral("name")).toString(), m.value(QStringLiteral("value")).toString()};
    }
    for (const QVariant &v : dtcHistory()) {
        const QVariantMap m = v.toMap();
        QString line = tr("%1: first seen %2, last %3, seen %n time(s)", nullptr, m.value(QStringLiteral("times")).toInt())
                           .arg(m.value(QStringLiteral("code")).toString(), m.value(QStringLiteral("first")).toString(),
                                m.value(QStringLiteral("last")).toString());
        const QStringList cleared = m.value(QStringLiteral("cleared")).toStringList();
        const QStringList back = m.value(QStringLiteral("cameBack")).toStringList();
        for (int i = 0; i < cleared.size(); ++i) {
            line += QStringLiteral("; ") + (i >= back.size() ? tr("cleared %1").arg(cleared[i])
                                            : back[i].isEmpty() ? tr("cleared %1, came back").arg(cleared[i])
                                                                : tr("cleared %1, came back after %2").arg(cleared[i], back[i]));
        }
        d.history << line;
    }

    for (const QVariant &v : std::as_const(m_readiness)) {
        const QVariantMap m = v.toMap();
        if (m.value(QStringLiteral("supported")).toBool())
            d.readiness << report::Item{m.value(QStringLiteral("name")).toString(),
                                        m.value(QStringLiteral("complete")).toBool() ? tr("complete") : tr("not complete")};
    }
    for (const QVariant &v : std::as_const(m_healthChecks)) {
        const QVariantMap m = v.toMap();
        d.health << report::Check{m.value(QStringLiteral("title")).toString(), m.value(QStringLiteral("status")).toString(),
                                  m.value(QStringLiteral("value")).toString(), m.value(QStringLiteral("detail")).toString()};
    }
    if (!m_batteryHistory.isEmpty()) {
        const battery::Record &r = m_batteryHistory.first();
        const auto volts = [](double v) { return v < 0 ? QStringLiteral("–") : QLocale::c().toString(v, 'f', 2) + QStringLiteral(" V"); };
        d.battery = tr("%1: at rest %2, cranking %3, charging %4%5")
                        .arg(QLocale().toString(r.time, QLocale::ShortFormat), volts(r.rest), volts(r.crank), volts(r.charge),
                             !r.coldKnown() ? QString() : r.cold() ? tr(" (cold engine)") : tr(" (warm engine)"));
    }

    d.testsRead = m_testsRead;
    d.testsCount = int(m_testResults.size());
    for (const QVariant &v : std::as_const(m_testResults)) {
        const QVariantMap m = v.toMap();
        if (m.value(QStringLiteral("status")).toString() == QLatin1String("fail"))
            d.testsOutside << report::Test{m.value(QStringLiteral("monitor")).toString(), m.value(QStringLiteral("test")).toString(),
                                           m.value(QStringLiteral("value")).toString(), m.value(QStringLiteral("limits")).toString()};
    }
    d.ecus = m_carInfo.value(QStringLiteral("ecus")).toStringList();
    d.calibrations = m_carInfo.value(QStringLiteral("calibrations")).toStringList();
    d.cvns = m_carInfo.value(QStringLiteral("cvns")).toStringList();
    return report::build(d);
}

// --- Service reminders -------------------------------------------------------------

double ObdSession::odometer() const
{
    const QSettings settings;
    const double car = m_carOdometerSeen ? latestValue(0xA6, -1) : -1;
    return service::odometer(car, settings.value(QStringLiteral("service/odometer"), -1.0).toDouble(),
                             settings.value(QStringLiteral("service/odometerAppKm"), 0.0).toDouble(),
                             m_fuel->totalTotals().km);
}

QString ObdSession::odometerSource() const
{
    if (m_carOdometerSeen)
        return QStringLiteral("car");
    return QSettings().value(QStringLiteral("service/odometerSource")).toString();
}

void ObdSession::setOdometer(double km)
{
    if (km < 0)
        return;
    QSettings settings;
    settings.setValue(QStringLiteral("service/odometer"), km);
    settings.setValue(QStringLiteral("service/odometerAppKm"), m_fuel->totalTotals().km);
    settings.setValue(QStringLiteral("service/odometerAt"), QDate::currentDate().toString(Qt::ISODate));
    settings.setValue(QStringLiteral("service/odometerSource"), QStringLiteral("typed"));
    settings.remove(QStringLiteral("service/odometerVin"));
    emit serviceChanged();
}

QString ObdSession::serviceNext(const service::Due &due) const
{
    if (due.state == service::State::Unknown)
        return tr("Not known when it was last done: set it with Edit.");
    QStringList parts;
    if (due.hasKm) {
        const QString km = QLocale().toString(std::abs(due.kmLeft), 'f', 0);
        parts << (due.kmLeft > 0 ? tr("in %1 km").arg(km) : tr("%1 km overdue").arg(km));
    }
    if (due.hasDays) {
        const int days = std::abs(due.daysLeft);
        const QString when = days < 60 ? tr("%n day(s)", nullptr, days) : tr("%n month(s)", nullptr, days / 30);
        parts << (due.daysLeft > 0 ? tr("in %1").arg(when) : tr("%1 overdue").arg(when));
    }
    return parts.join(QStringLiteral(" · "));
}

QVariantList ObdSession::serviceItems() const
{
    static const char *kStates[] = {"unknown", "ok", "soon", "due"};
    const double km = odometer();
    const QDate today = QDate::currentDate();
    const QLocale locale;
    QVariantList list;
    for (const service::Item &item : m_service) {
        const service::Due due = service::due(item, km, today);
        QStringList last;
        if (item.lastDate.isValid())
            last << locale.toString(item.lastDate, QLocale::ShortFormat);
        if (item.lastKm >= 0)
            last << tr("%1 km").arg(locale.toString(item.lastKm, 'f', 0));
        list << QVariantMap{
            {QStringLiteral("name"), item.name},
            {QStringLiteral("everyKm"), item.everyKm},
            {QStringLiteral("everyMonths"), item.everyMonths},
            {QStringLiteral("lastDate"), item.lastDate.isValid() ? item.lastDate.toString(Qt::ISODate) : QString()},
            {QStringLiteral("lastText"), last.join(QStringLiteral(", "))},
            {QStringLiteral("lastKm"), item.lastKm},
            {QStringLiteral("state"), QString::fromLatin1(kStates[int(due.state)])},
            {QStringLiteral("next"), serviceNext(due)},
        };
    }
    return list;
}

namespace {

// A reminder closed on the start page stays closed while it keeps this key.
QString attentionKey(const QVariantMap &item)
{
    return item.value(QStringLiteral("name")).toString() + QLatin1Char('|')
           + item.value(QStringLiteral("state")).toString();
}

QStringList dismissedService()
{
    return QSettings().value(QStringLiteral("service/dismissed")).toStringList();
}

} // namespace

QVariantList ObdSession::serviceAttention() const
{
    const QStringList dismissed = dismissedService();
    QVariantList list;
    for (const QVariant &v : serviceItems()) {
        const QVariantMap m = v.toMap();
        const QString state = m.value(QStringLiteral("state")).toString();
        if ((state == QLatin1String("due") || state == QLatin1String("soon")) && !dismissed.contains(attentionKey(m)))
            list << v;
    }
    return list;
}

void ObdSession::dismissServiceAttention()
{
    // Only the keys of what is due or soon now, so the old ones go.
    QStringList keys;
    for (const QVariant &v : serviceItems()) {
        const QVariantMap m = v.toMap();
        const QString state = m.value(QStringLiteral("state")).toString();
        if (state == QLatin1String("due") || state == QLatin1String("soon"))
            keys << attentionKey(m);
    }
    QSettings().setValue(QStringLiteral("service/dismissed"), keys);
    emit serviceChanged();
}

void ObdSession::serviceDone(int index)
{
    if (index < 0 || index >= m_service.size())
        return;
    m_service[index].lastDate = QDate::currentDate();
    const double km = odometer();
    if (km >= 0)
        m_service[index].lastKm = km;
    saveService();
}

QString ObdSession::saveServiceItem(int index, const QVariantMap &map)
{
    service::Item item;
    item.name = map.value(QStringLiteral("name")).toString().trimmed();
    item.everyKm = map.value(QStringLiteral("everyKm")).toInt();
    item.everyMonths = map.value(QStringLiteral("everyMonths")).toInt();
    const QString date = map.value(QStringLiteral("lastDate")).toString().trimmed();
    item.lastDate = QDate::fromString(date, Qt::ISODate);
    bool ok = false;
    const double lastKm = map.value(QStringLiteral("lastKm")).toString().trimmed().toDouble(&ok);
    item.lastKm = ok && lastKm >= 0 ? lastKm : -1;
    if (item.name.isEmpty())
        return tr("Give it a name.");
    if (item.everyKm <= 0 && item.everyMonths <= 0)
        return tr("Give a distance, a number of months, or both.");
    if (!date.isEmpty() && !item.lastDate.isValid())
        return tr("Write the date as year-month-day, e.g. 2026-12-03.");
    if (index < 0 || index >= m_service.size())
        m_service << item;
    else
        m_service[index] = item;
    saveService();
    return QString();
}

void ObdSession::removeServiceItem(int index)
{
    if (index < 0 || index >= m_service.size())
        return;
    m_service.removeAt(index);
    saveService();
}

void ObdSession::saveService()
{
    QSettings().setValue(QStringLiteral("service/items"), service::toJson(m_service));
    emit serviceChanged();
}

void ObdSession::notifyServiceDue()
{
    // Once a day at most, at the first check of a connection.
    QSettings settings;
    const QString today = QDate::currentDate().toString(Qt::ISODate);
    if (!m_alertsEnabled || settings.value(QStringLiteral("service/notifiedOn")).toString() == today)
        return;
    const QStringList dismissed = dismissedService();
    QStringList lines;
    for (const QVariant &v : serviceItems()) {
        const QVariantMap m = v.toMap();
        if (m.value(QStringLiteral("state")).toString() == QLatin1String("due") && !dismissed.contains(attentionKey(m)))
            lines << QStringLiteral("%1: %2").arg(m.value(QStringLiteral("name")).toString(), m.value(QStringLiteral("next")).toString());
    }
    if (lines.isEmpty())
        return;
    settings.setValue(QStringLiteral("service/notifiedOn"), today);
    deliver({alerts::Alert{QStringLiteral("service"), tr("Service due"), lines.join(QLatin1Char('\n'))}});
}
