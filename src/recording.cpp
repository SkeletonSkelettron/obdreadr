#include "recording.h"

#include "battery.h"
#include "drivestyle.h"
#include "derived.h"
#include "gps.h"

#include "obd/pids.h"

#include <QCoreApplication>
#include <QLocale>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <cmath>

namespace recording {

namespace {

QString num(double v, int decimals)
{
    return QLocale::c().toString(v, 'f', decimals);
}

QString duration(double seconds)
{
    const auto total = qint64(std::max(0.0, seconds));
    return QStringLiteral("%1:%2:%3")
        .arg(total / 3600)
        .arg(total / 60 % 60, 2, 10, QLatin1Char('0'))
        .arg(total % 60, 2, 10, QLatin1Char('0'));
}

// One CSV line, with "quoted, fields" and "" for a quote inside them.
QStringList splitCsv(const QString &line)
{
    QStringList fields;
    QString field;
    bool quoted = false;
    for (qsizetype i = 0; i < line.size(); ++i) {
        const QChar c = line.at(i);
        if (quoted) {
            if (c == QLatin1Char('"')) {
                if (i + 1 < line.size() && line.at(i + 1) == QLatin1Char('"')) {
                    field += c;
                    ++i;
                } else {
                    quoted = false;
                }
            } else {
                field += c;
            }
        } else if (c == QLatin1Char('"')) {
            quoted = true;
        } else if (c == QLatin1Char(',')) {
            fields << field;
            field.clear();
        } else {
            field += c;
        }
    }
    fields << field;
    return fields;
}

const Column *column(const Data &data, int pid)
{
    for (const Column &c : data.columns) {
        if (c.pid == pid && !c.points.empty())
            return &c;
    }
    return nullptr;
}

// The last value at or before t, if at most maxAge seconds old.
std::optional<double> at(const Column *c, double t, double maxAge)
{
    if (!c)
        return std::nullopt;
    auto it = std::upper_bound(c->points.begin(), c->points.end(), t,
                               [](double time, const Point &p) { return time < p.t; });
    if (it == c->points.begin())
        return std::nullopt;
    --it;
    if (t - it->t > maxAge)
        return std::nullopt;
    return it->v;
}

double mean(const std::vector<double> &v)
{
    double sum = 0;
    for (double x : v)
        sum += x;
    return v.empty() ? 0 : sum / double(v.size());
}

double median(std::vector<double> v)
{
    if (v.empty())
        return -1;
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
}

// The app's automatic battery test, replayed: from the first engine speed
// under 50 rpm, the first start after it (the adapter's voltage, as there).
// GPS speed wanders up to 2-5 km/h standing still (11 Dec 2026: 95 % of
// the fixes with the car at 0 under 2.3 km/h); above 3 km/h its time on
// the move came within 1-3 % of the car's.
constexpr double kGpsMovingKmh = 3;

struct SpeedFigures {
    double km = 0;
    double moving = 0; // seconds
    double movingKm = 0; // over those seconds, without the GPS's wandering
    double top = 0;
};

// Distance, time on the move (stretches of 10 s at most with either end
// above `movingKmh`) and top speed from one speed column.
SpeedFigures speedFigures(const Column &speed, double movingKmh)
{
    SpeedFigures f;
    fuel::Integrator integrator;
    f.top = speed.points.front().v;
    for (size_t i = 0; i < speed.points.size(); ++i) {
        const Point &b = speed.points[i];
        const double km = integrator.add(b.t, b.v).area / 3600.0;
        f.km += km;
        f.top = std::max(f.top, b.v);
        if (i > 0) {
            const Point &a = speed.points[i - 1];
            if (b.t - a.t <= 10 && (a.v > movingKmh || b.v > movingKmh)) {
                f.moving += b.t - a.t;
                f.movingKm += km;
            }
        }
    }
    return f;
}

// The Fuel tab's driving style over one speed column.
drivestyle::Result drivingStyle(const Column &speed, const Column *rpm, const std::vector<Point> &rates)
{
    struct Event {
        double t;
        int kind; // 0 speed, 1 rpm, 2 fuel flow
        double v;
    };
    std::vector<Event> events;
    for (const Point &p : speed.points)
        events.push_back({p.t, 0, p.v});
    if (rpm) {
        for (const Point &p : rpm->points)
            events.push_back({p.t, 1, p.v});
    }
    for (const Point &p : rates)
        events.push_back({p.t, 2, p.v});
    std::stable_sort(events.begin(), events.end(), [](const Event &a, const Event &b) { return a.t < b.t; });
    drivestyle::Tracker style;
    for (const Event &e : events) {
        if (e.kind == 0)
            style.addSpeed(e.t, e.v);
        else if (e.kind == 1)
            style.addRpm(e.t, e.v);
        else
            style.addFuelRate(e.t, e.v);
    }
    return style.result();
}

std::optional<battery::Test> batteryAtStart(const Column *volts, const Column *rpm)
{
    if (!volts || !rpm)
        return std::nullopt;
    const auto off = std::find_if(rpm->points.begin(), rpm->points.end(),
                                  [](const Point &p) { return p.v < battery::Test::kCrankRpm; });
    if (off == rpm->points.end())
        return std::nullopt;
    battery::Test test(off->t, true);
    auto v = std::lower_bound(volts->points.begin(), volts->points.end(), off->t,
                              [](const Point &p, double time) { return p.t < time; });
    auto r = off;
    while (test.phase() != battery::Phase::Done && (v != volts->points.end() || r != rpm->points.end())) {
        if (r == rpm->points.end() || (v != volts->points.end() && v->t < r->t)) {
            test.addVolts(v->t, v->v);
            ++v;
        } else {
            test.addRpm(r->t, r->v);
            ++r;
        }
    }
    if (!test.engineStarted())
        return std::nullopt;
    return test;
}

} // namespace

std::optional<Data> parse(const QByteArray &csv, QString *error)
{
    const QList<QByteArray> lines = csv.split('\n');
    if (lines.isEmpty() || !lines.first().startsWith("time_s,timestamp")) {
        if (error)
            *error = QCoreApplication::translate("Recording", "This is not a recording of this app.");
        return std::nullopt;
    }

    Data data;
    static const QRegularExpression kNameUnit(QStringLiteral("^(.*) \\[(.*)\\]$"));
    const QStringList header = splitCsv(QString::fromUtf8(lines.first().trimmed()));
    for (qsizetype i = 2; i < header.size(); ++i) {
        Column c;
        const QRegularExpressionMatch match = kNameUnit.match(header[i]);
        c.name = match.hasMatch() ? match.captured(1) : header[i];
        c.unit = match.hasMatch() ? match.captured(2) : QString();
        c.pid = obd::pidByName(c.name);
        if (c.pid == -2)
            c.pid = gps::pidByName(c.name);
        if (c.pid == -2)
            c.pid = derived::pidByName(c.name);
        data.columns << c;
    }

    bool first = true;
    for (qsizetype row = 1; row < lines.size(); ++row) {
        const QByteArray line = lines[row].trimmed();
        if (line.isEmpty())
            continue;
        const QList<QByteArray> fields = line.split(',');
        bool ok = false;
        const double t = fields.first().toDouble(&ok);
        if (!ok || fields.size() < 2)
            continue;
        if (first) {
            first = false;
            data.firstTime = t;
            const QDateTime stamp = QDateTime::fromString(QString::fromLatin1(fields[1]),
                                                          QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
            data.start = stamp.isValid() ? stamp.addMSecs(-qint64(t * 1000)) : QDateTime();
        }
        data.lastTime = t;
        data.rowTimes << t;
        for (qsizetype i = 2; i < fields.size() && i - 2 < data.columns.size(); ++i) {
            if (fields[i].isEmpty())
                continue;
            const double v = fields[i].toDouble(&ok);
            if (!ok)
                continue;
            Column &c = data.columns[i - 2];
            // The position is on every row; only its changes are kept.
            if (gps::isPosition(c.pid) && !c.points.empty() && c.points.back().v == v)
                continue;
            c.points.push_back({t, v});
        }
    }
    if (data.rowTimes.isEmpty()) {
        if (error)
            *error = QCoreApplication::translate("Recording", "The recording has no readings.");
        return std::nullopt;
    }
    return data;
}

QList<QPair<QString, QString>> summarize(const Data &data, const FuelSettings &settings)
{
    QList<QPair<QString, QString>> out;
    out << qMakePair(QCoreApplication::translate("Recording", "Duration"), duration(data.lastTime - data.firstTime));

    // Gaps: the adapter or the phone stopped for a while.
    int gaps = 0;
    double missing = 0;
    for (qsizetype i = 1; i < data.rowTimes.size(); ++i) {
        const double dt = data.rowTimes[i] - data.rowTimes[i - 1];
        if (dt > 10) {
            ++gaps;
            missing += dt;
        }
    }
    out << qMakePair(QCoreApplication::translate("Recording", "Gaps"),
                     gaps == 0 ? QCoreApplication::translate("Recording", "none")
                               : QCoreApplication::translate("Recording", "%n gap(s), %1 without data", nullptr, gaps)
                                     .arg(duration(missing)));

    // Readings from the car and the adapter: how fast the polling went.
    qint64 readings = 0;
    for (const Column &c : data.columns) {
        if (!gps::isPosition(c.pid) && c.pid != gps::kSpeedPid && c.pid != derived::kTorquePid && c.pid != derived::kPowerPid)
            readings += qint64(c.points.size());
    }
    const double span = data.lastTime - data.firstTime;
    out << qMakePair(QCoreApplication::translate("Recording", "Readings"),
                     span >= 1 ? QCoreApplication::translate("Recording", "%1 (%2 a second)").arg(readings).arg(num(readings / span, 1))
                               : QString::number(readings));

    const Column *speed = column(data, 0x0D);
    const Column *rpm = column(data, 0x0C);
    const Column *coolant = column(data, 0x05);

    // The car's speed sensor and the phone's GPS, each on its own row.
    const Column *gpsSpeed = column(data, gps::kSpeedPid);
    const std::optional<SpeedFigures> car = speed ? std::optional(speedFigures(*speed, 0)) : std::nullopt;
    const std::optional<SpeedFigures> byGps = gpsSpeed ? std::optional(speedFigures(*gpsSpeed, kGpsMovingKmh)) : std::nullopt;
    const auto kmText = [](double km) { return num(km, km < 10 ? 2 : 1) + QStringLiteral(" km"); };
    const auto average = [](const SpeedFigures &f) { return num(f.movingKm / (f.moving / 3600), 1) + QStringLiteral(" km/h"); };
    const double km = car ? car->km : -1;
    if (car)
        out << qMakePair(QCoreApplication::translate("Recording", "Distance (car)"), kmText(car->km));
    if (byGps)
        out << qMakePair(QCoreApplication::translate("Recording", "Distance (GPS)"), kmText(byGps->km));
    if (car)
        out << qMakePair(QCoreApplication::translate("Recording", "Time moving (car)"), duration(car->moving));
    if (byGps)
        out << qMakePair(QCoreApplication::translate("Recording", "Time moving (GPS)"), duration(byGps->moving));
    if (car && car->moving >= 60)
        out << qMakePair(QCoreApplication::translate("Recording", "Average speed while moving (car)"), average(*car));
    if (byGps && byGps->moving >= 60)
        out << qMakePair(QCoreApplication::translate("Recording", "Average speed while moving (GPS)"), average(*byGps));

    // How far the car's speed is from the GPS's over the same stretches on
    // the move (speedometers usually read high).
    if (gpsSpeed && speed) {
        fuel::Integrator gpsIntegrator;
        fuel::Integrator carIntegrator;
        double bothGpsKm = 0;
        double bothCarKm = 0;
        for (const Point &p : gpsSpeed->points) {
            const auto carKmh = at(speed, p.t, 3);
            if (!carKmh || p.v <= kGpsMovingKmh) {
                gpsIntegrator.reset();
                carIntegrator.reset();
                continue;
            }
            const fuel::Integrator::Step step = gpsIntegrator.add(p.t, p.v);
            const fuel::Integrator::Step carStep = carIntegrator.add(p.t, *carKmh);
            if (carStep.seconds > 0 && step.seconds > 0) {
                bothCarKm += carStep.area / 3600.0;
                bothGpsKm += step.area / 3600.0;
            }
        }
        if (bothGpsKm >= 1 && bothCarKm > 0) {
            const double percent = (bothCarKm / bothGpsKm - 1) * 100;
            out << qMakePair(QCoreApplication::translate("Recording", "Car's speed against GPS"),
                             (percent >= 0 ? QStringLiteral("+") : QString()) + num(percent, 1) + QStringLiteral(" %"));
        }
    }
    if (const Column *altitude = column(data, gps::kAltitudePid)) {
        double lo = altitude->points.front().v;
        double hi = lo;
        for (const Point &p : altitude->points) {
            lo = std::min(lo, p.v);
            hi = std::max(hi, p.v);
        }
        out << qMakePair(QCoreApplication::translate("Recording", "Altitude"),
                         QStringLiteral("%1 → %2 m (%3–%4)")
                             .arg(num(altitude->points.front().v, 0), num(altitude->points.back().v, 0), num(lo, 0), num(hi, 0)));
    }

    // Fuel, the same way as the Fuel tab with the current settings.
    QSet<int> pids;
    for (const Column &c : data.columns) {
        if (!c.points.empty() && c.pid >= 0)
            pids.insert(c.pid);
    }
    const fuel::Method method = fuel::chooseMethod(pids, settings.kind);
    // Coasting with the fuel cut off counts nothing, as in the Fuel tab.
    const fuel::CutOff cutOff = fuel::cutOff(pids);
    const Column *cutColumn = column(data, cutOff.pid);
    const Column *load = column(data, 0x04);
    const auto cut = [&](double t) {
        const auto sensor = at(cutColumn, t, 3);
        return sensor && fuel::fuelCut(cutOff.signal, *sensor, at(rpm, t, 3).value_or(-1), at(load, t, 3).value_or(-1));
    };
    fuel::Integrator rate;
    double liters = 0;
    std::vector<Point> rates; // L/h, for the driving style
    const auto addRate = [&](double t, double litersPerHour) {
        liters += rate.add(t, std::max(0.0, litersPerHour)).area / 3600.0;
        rates.push_back({t, std::max(0.0, litersPerHour)});
    };
    // How long the fuel was cut off: from each cut-off reading to the next.
    double cutSeconds = 0;
    std::optional<Point> lastCut; // t, and 1 while cut off
    const auto cutAt = [&](double t) {
        const bool now = cut(t);
        if (lastCut && lastCut->v > 0 && t - lastCut->t <= 10)
            cutSeconds += t - lastCut->t;
        lastCut = Point{t, now ? 1.0 : 0.0};
        return now;
    };
    switch (method) {
    case fuel::Method::FuelRate:
        for (const Point &p : column(data, 0x5E)->points)
            addRate(p.t, p.v);
        break;
    case fuel::Method::Maf: {
        const Column *lambda = column(data, 0x44);
        for (const Point &p : column(data, 0x10)->points)
            addRate(p.t, cutAt(p.t) ? 0 : fuel::litersPerHour(p.v, settings.kind, at(lambda, p.t, 3).value_or(1.0)));
        break;
    }
    case fuel::Method::SpeedDensity: {
        const Column *intake = column(data, 0x0F);
        for (const Point &p : column(data, 0x0B)->points) {
            const auto r = at(rpm, p.t, 3);
            if (!r)
                continue;
            const double air = fuel::speedDensityAir(p.v, *r, at(intake, p.t, 60).value_or(25.0), settings.engineLiters);
            addRate(p.t, cutAt(p.t) ? 0 : fuel::litersPerHour(air, settings.kind));
        }
        break;
    }
    case fuel::Method::None:
        break;
    }
    if (method != fuel::Method::None) {
        liters *= settings.correction;
        out << qMakePair(QCoreApplication::translate("Recording", "Fuel"), num(liters, liters < 10 ? 2 : 1) + QStringLiteral(" L"));
        if (km >= 1)
            out << qMakePair(QCoreApplication::translate("Recording", "Average"), num(liters / km * 100, 1) + QStringLiteral(" L/100 km"));
        if (settings.price > 0)
            out << qMakePair(QCoreApplication::translate("Recording", "Cost"), num(liters * settings.price, 2) + QStringLiteral(" ₾"));
        if (cutOff.signal != fuel::CutSignal::None && method != fuel::Method::FuelRate)
            out << qMakePair(QCoreApplication::translate("Recording", "Coasting with the fuel cut off"), duration(cutSeconds));
    }
    // The tank level sloshes: the middle reading of the first and of the
    // last three minutes.
    if (const Column *tank = column(data, 0x2F); tank && tank->points.size() >= 2) {
        std::vector<double> first;
        std::vector<double> last;
        for (const Point &p : tank->points) {
            if (p.t <= tank->points.front().t + 180)
                first.push_back(p.v);
            if (p.t >= tank->points.back().t - 180)
                last.push_back(p.v);
        }
        out << qMakePair(QCoreApplication::translate("Recording", "Fuel tank level"),
                         QStringLiteral("%1 → %2 %").arg(num(median(first), 1), num(median(last), 1)));
    }

    // Driving style, the same way as each drive in the Fuel tab.
    if (speed) {
        const drivestyle::Result r = drivingStyle(*speed, rpm, rates);
        if (rpm) {
            QString idle = duration(r.idleSeconds);
            if (method != fuel::Method::None)
                idle += QStringLiteral(" (%1 L)").arg(num(r.idleLiters * settings.correction, 2));
            out << qMakePair(QCoreApplication::translate("Recording", "Idling"), idle);
        }
        out << qMakePair(QCoreApplication::translate("Recording", "Harsh accelerations"), QString::number(r.harshAccel));
        out << qMakePair(QCoreApplication::translate("Recording", "Harsh brakings"), QString::number(r.harshBrake));
        out << qMakePair(QCoreApplication::translate("Recording", "Over 120 km/h (car)"), num(r.fastShare() * 100, 0) + QStringLiteral(" %"));
    }
    if (gpsSpeed) {
        const drivestyle::Result r = drivingStyle(*gpsSpeed, rpm, {});
        out << qMakePair(QCoreApplication::translate("Recording", "Over 120 km/h (GPS)"), num(r.fastShare() * 100, 0) + QStringLiteral(" %"));
    }

    const auto highest = [](const Column *c) {
        double best = c->points.front().v;
        for (const Point &p : c->points)
            best = std::max(best, p.v);
        return best;
    };
    if (car)
        out << qMakePair(QCoreApplication::translate("Recording", "Top speed (car)"), num(car->top, 0) + QStringLiteral(" km/h"));
    if (byGps)
        out << qMakePair(QCoreApplication::translate("Recording", "Top speed (GPS)"), num(byGps->top, 0) + QStringLiteral(" km/h"));
    if (rpm)
        out << qMakePair(QCoreApplication::translate("Recording", "Highest engine speed"), num(highest(rpm), 0) + QStringLiteral(" rpm"));
    if (coolant) {
        out << qMakePair(QCoreApplication::translate("Recording", "Coolant at the start"), num(coolant->points.front().v, 0) + QStringLiteral(" °C"));
        out << qMakePair(QCoreApplication::translate("Recording", "Highest coolant temperature"), num(highest(coolant), 0) + QStringLiteral(" °C"));
    }

    const Column *volts = column(data, 0x42);
    if (!volts)
        volts = column(data, -1);
    if (volts) {
        double lo = volts->points.front().v;
        double hi = lo;
        for (const Point &p : volts->points) {
            lo = std::min(lo, p.v);
            hi = std::max(hi, p.v);
        }
        out << qMakePair(QCoreApplication::translate("Recording", "Voltage"), QStringLiteral("%1–%2 V").arg(num(lo, 1), num(hi, 1)));
    }
    if (const auto test = batteryAtStart(column(data, -1), rpm)) {
        const auto volts = [](double v) { return num(v, 1) + QStringLiteral(" V"); };
        if (test->rest() >= 0)
            out << qMakePair(QCoreApplication::translate("Recording", "Battery before the start"), volts(test->rest()));
        if (test->cranking() >= 0)
            out << qMakePair(QCoreApplication::translate("Recording", "Battery while cranking"), volts(test->cranking()));
        if (test->charging() >= 0)
            out << qMakePair(QCoreApplication::translate("Recording", "Charging after the start"), volts(test->charging()));
    }

    // Warm idle and fuel trim, as in the health checks.
    const auto warm = [&](double t) {
        const auto c = at(coolant, t, 10);
        return !coolant || (c && *c >= 70);
    };
    if (rpm) {
        std::vector<double> idle;
        for (const Point &p : rpm->points) {
            const auto v = at(speed, p.t, 3);
            const bool standing = speed ? (v && *v < 2) : p.v < 1100;
            if (p.v > 400 && standing && warm(p.t))
                idle.push_back(p.v);
        }
        if (idle.size() >= 5)
            out << qMakePair(QCoreApplication::translate("Recording", "Warm idle"), num(mean(idle), 0) + QStringLiteral(" rpm"));
    }
    const Column *shortTrim = column(data, 0x06);
    const Column *longTrim = column(data, 0x07);
    if (shortTrim || longTrim) {
        const Column *base = shortTrim ? shortTrim : longTrim;
        std::vector<double> trims;
        for (const Point &p : base->points) {
            const auto r = at(rpm, p.t, 3);
            if ((rpm && !(r && *r > 400)) || !warm(p.t))
                continue;
            double total = p.v;
            if (shortTrim && longTrim) {
                const auto lt = at(longTrim, p.t, 10);
                if (!lt)
                    continue;
                total += *lt;
            }
            trims.push_back(total);
        }
        if (trims.size() >= 5) {
            const double avg = mean(trims);
            out << qMakePair(QCoreApplication::translate("Recording", "Fuel trim, bank 1"), (avg > 0 ? QStringLiteral("+") : QString()) + num(avg, 1)
                                                          + QStringLiteral(" %"));
        }
    }
    return out;
}

} // namespace recording
