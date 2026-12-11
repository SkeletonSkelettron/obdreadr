#include "battery.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <cmath>

namespace battery {

namespace {

double median(std::vector<double> values)
{
    if (values.empty())
        return -1;
    const auto middle = values.begin() + std::ptrdiff_t(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    return *middle;
}

} // namespace

Test::Test(double startTime, bool waitForStart)
    : m_start(startTime)
    , m_waitForStart(waitForStart)
{
}

void Test::tick(double t)
{
    // In order, so that one late tick can pass several phases.
    if (m_phase == Phase::Resting && t - m_start >= kRestSeconds)
        m_phase = Phase::Crank;
    if (m_phase == Phase::Crank && !m_waitForStart && t - m_start >= kRestSeconds + kGiveUpSeconds)
        m_phase = Phase::Done;
    // The charging voltage may not have been read in its window (the
    // adapter can be slow just after connecting): wait for one a while.
    if (m_phase == Phase::Running && t - m_startedAt >= kChargeTo
        && (!m_charge.empty() || t - m_startedAt >= kChargeGiveUp))
        m_phase = Phase::Done;
}

void Test::addVolts(double t, double volts)
{
    tick(t);
    switch (m_phase) {
    case Phase::Resting:
        // A dip this deep with the engine off is the starter: the driver
        // started without waiting for the resting voltage.
        if (m_waitForStart && !m_rest.empty() && volts < median(m_rest) - kCrankDrop) {
            m_phase = Phase::Crank;
            m_crankMin = volts;
        } else {
            m_rest.push_back(volts);
            m_lastRestAt = t;
        }
        break;
    case Phase::Crank:
        m_crankMin = m_crankMin < 0 ? volts : std::min(m_crankMin, volts);
        break;
    case Phase::Running:
        // The starter may still turn for a moment after the engine fires.
        if (t - m_startedAt < 0.5)
            m_crankMin = m_crankMin < 0 ? volts : std::min(m_crankMin, volts);
        else if (t - m_startedAt >= kChargeFrom)
            m_charge.push_back(volts);
        break;
    case Phase::Done:
        break;
    }
}

void Test::addRpm(double t, double rpm)
{
    tick(t);
    if (rpm < kCrankRpm)
        m_quietAt = t;
    if (m_phase == Phase::Resting && m_waitForStart && rpm >= kCrankRpm) {
        // The automatic test began with the engine off. A voltage read after
        // the last engine speed at rest may be the starter's already: on
        // 11 Dec 2026 a test began as the key turned, and its first reading,
        // 10.9 V while cranking, became the resting voltage and a "battery
        // weak" alert.
        m_phase = Phase::Crank;
        if (!m_rest.empty() && m_lastRestAt > m_quietAt) {
            m_crankMin = m_crankMin < 0 ? m_rest.back() : std::min(m_crankMin, m_rest.back());
            m_rest.pop_back();
        }
    }
    if (rpm <= kStartRpm)
        return;
    if (m_phase == Phase::Resting) {
        m_wasRunning = true;
        m_phase = Phase::Done;
    } else if (m_phase == Phase::Crank) {
        m_startedAt = t;
        m_phase = Phase::Running;
    }
}

double Test::rest() const
{
    return median(m_rest);
}

double Test::charging() const
{
    return median(m_charge);
}

Verdict Test::restVerdict(double volts)
{
    if (volts < 0)
        return Verdict::None;
    return volts >= 12.4 ? Verdict::Ok : volts >= 12.2 ? Verdict::Watch : Verdict::Bad;
}

Verdict Test::crankVerdict(double volts)
{
    if (volts < 0)
        return Verdict::None;
    return volts >= 10.0 ? Verdict::Ok : volts >= 9.6 ? Verdict::Watch : Verdict::Bad;
}

Verdict Test::chargeVerdict(double volts)
{
    if (volts < 0)
        return Verdict::None;
    if (volts >= 13.5 && volts <= 14.8)
        return Verdict::Ok;
    if (volts >= 13.0 && volts <= 15.2)
        return Verdict::Watch;
    return Verdict::Bad;
}

void addRecord(QList<Record> &history, const Record &record, int max)
{
    history.prepend(record);
    while (history.size() > max)
        history.removeLast();
}

QString historyToJson(const QList<Record> &history)
{
    QJsonArray array;
    for (const Record &r : history) {
        QJsonObject o{
            {QStringLiteral("time"), r.time.toString(Qt::ISODate)},
            {QStringLiteral("auto"), r.automatic},
        };
        const auto put = [&o](const char *key, double value) {
            if (value >= 0)
                o.insert(QLatin1String(key), std::round(value * 100) / 100);
        };
        put("rest", r.rest);
        put("crank", r.crank);
        put("charge", r.charge);
        if (r.coldKnown())
            o.insert(QStringLiteral("coolant"), r.coolant);
        array.append(o);
    }
    return QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
}

QList<Record> historyFromJson(const QString &json)
{
    QList<Record> history;
    const QJsonArray array = QJsonDocument::fromJson(json.toUtf8()).array();
    for (const QJsonValue &value : array) {
        const QJsonObject o = value.toObject();
        Record r;
        r.time = QDateTime::fromString(o.value(QStringLiteral("time")).toString(), Qt::ISODate);
        if (!r.time.isValid())
            continue;
        r.rest = o.value(QStringLiteral("rest")).toDouble(-1);
        r.crank = o.value(QStringLiteral("crank")).toDouble(-1);
        r.charge = o.value(QStringLiteral("charge")).toDouble(-1);
        r.coolant = o.value(QStringLiteral("coolant")).toDouble(Record::kUnknownCoolant);
        r.automatic = o.value(QStringLiteral("auto")).toBool();
        history << r;
    }
    return history;
}

bool weak(const Record &record)
{
    if (record.cold() && record.crank >= 0 && record.crank < 9.6)
        return true;
    return record.rest >= 0 && record.rest < 12.2;
}

EngineWatch::Change EngineWatch::rpm(double value)
{
    if (value < kOffBelow)
        return noData();
    if (value > Test::kStartRpm)
        m_ran = true;
    if (m_off && value > Test::kStartRpm) {
        m_off = false;
        return Change::Started;
    }
    return Change::None;
}

EngineWatch::Change EngineWatch::noData()
{
    if (m_off)
        return Change::None;
    m_off = true;
    return Change::Stopped;
}

} // namespace battery
