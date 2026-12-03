#include "report.h"

#include <QCoreApplication>
#include <QLocale>

namespace report {

namespace {

QString statusName(const QString &status)
{
    if (status == QLatin1String("ok"))
        return QCoreApplication::translate("Report", "OK");
    if (status == QLatin1String("warn"))
        return QCoreApplication::translate("Report", "Watch");
    if (status == QLatin1String("bad"))
        return QCoreApplication::translate("Report", "Problem");
    if (status == QLatin1String("info"))
        return QCoreApplication::translate("Report", "Waiting");
    return QCoreApplication::translate("Report", "No data");
}

QString kindName(const QString &kind)
{
    if (kind == QLatin1String("stored"))
        return QCoreApplication::translate("Report", "Stored");
    if (kind == QLatin1String("pending"))
        return QCoreApplication::translate("Report", "Pending");
    if (kind == QLatin1String("permanent"))
        return QCoreApplication::translate("Report", "Permanent");
    return kind;
}

} // namespace

QString build(const Data &d)
{
    QStringList out;
    const auto section = [&out](const QString &title) {
        out << QString() << title << QString(title.size(), QLatin1Char('-'));
    };

    const QLocale locale;
    out << QCoreApplication::translate("Report", "OBD Reader report, %1")
               .arg(locale.toString(d.time.date(), QLocale::LongFormat) + QLatin1Char(' ')
                    + locale.toString(d.time.time(), QLocale::ShortFormat));
    QStringList car;
    for (const QString &part : {d.make, d.model, d.year > 0 ? QString::number(d.year) : QString()}) {
        if (!part.isEmpty())
            car << part;
    }
    out << QCoreApplication::translate("Report", "Car: %1").arg(car.isEmpty() ? QCoreApplication::translate("Report", "not given") : car.join(QLatin1Char(' ')));
    out << QCoreApplication::translate("Report", "VIN: %1").arg(d.vin.isEmpty() ? QCoreApplication::translate("Report", "not read") : d.vin);
    for (const Item &item : d.distances)
        out << QStringLiteral("%1: %2").arg(item.name, item.value);

    section(QCoreApplication::translate("Report", "Fault codes"));
    if (d.checkEngine >= 0)
        out << (d.checkEngine ? QCoreApplication::translate("Report", "Check engine light: ON") : QCoreApplication::translate("Report", "Check engine light: off"));
    if (!d.codesRead) {
        out << QCoreApplication::translate("Report", "Not read.");
    } else if (d.codes.isEmpty()) {
        out << QCoreApplication::translate("Report", "No fault codes.");
    } else {
        for (const char *kind : {"stored", "pending", "permanent"}) {
            QStringList lines;
            for (const Code &c : d.codes) {
                if (c.kind == QLatin1String(kind))
                    lines << QStringLiteral("  %1  %2").arg(c.code, c.description);
            }
            if (lines.isEmpty())
                continue;
            out << kindName(QLatin1String(kind)) + QLatin1Char(':');
            out << lines;
        }
    }
    if (!d.freezeFrame.isEmpty()) {
        out << QString() << QCoreApplication::translate("Report", "Freeze frame (%1):").arg(d.freezeCode);
        for (const Item &item : d.freezeFrame)
            out << QStringLiteral("  %1: %2").arg(item.name, item.value);
    }
    if (!d.history.isEmpty()) {
        out << QString() << QCoreApplication::translate("Report", "History:");
        for (const QString &line : d.history)
            out << QStringLiteral("  ") + line;
    }

    section(QCoreApplication::translate("Report", "Readiness monitors"));
    if (d.readiness.isEmpty()) {
        out << QCoreApplication::translate("Report", "Not read.");
    } else {
        for (const Item &item : d.readiness)
            out << QStringLiteral("  %1: %2").arg(item.name, item.value);
    }

    section(QCoreApplication::translate("Report", "Health checks"));
    if (d.health.isEmpty())
        out << QCoreApplication::translate("Report", "No data yet.");
    for (const Check &c : d.health) {
        QString line = QStringLiteral("  [%1] %2").arg(statusName(c.status), c.title);
        if (!c.value.isEmpty())
            line += QStringLiteral(": ") + c.value;
        out << line;
        if ((c.status == QLatin1String("warn") || c.status == QLatin1String("bad")) && !c.detail.isEmpty())
            out << QStringLiteral("      ") + c.detail;
    }

    section(QCoreApplication::translate("Report", "Battery"));
    out << (d.battery.isEmpty() ? QCoreApplication::translate("Report", "No test yet.") : d.battery);

    section(QCoreApplication::translate("Report", "The car's own tests (mode 06)"));
    if (!d.testsRead)
        out << QCoreApplication::translate("Report", "Not read.");
    else if (d.testsOutside.isEmpty())
        out << QCoreApplication::translate("Report", "%n result(s), all within their limits.", nullptr, d.testsCount);
    for (const Test &t : d.testsOutside)
        out << QStringLiteral("  %1, %2: %3 (%4)").arg(t.monitor, t.test, t.value, t.limits);

    section(QCoreApplication::translate("Report", "Control units"));
    if (d.ecus.isEmpty() && d.calibrations.isEmpty() && d.cvns.isEmpty())
        out << QCoreApplication::translate("Report", "Not read.");
    if (!d.ecus.isEmpty())
        out << QCoreApplication::translate("Report", "Names:") + QLatin1Char(' ') + d.ecus.join(QStringLiteral(", "));
    if (!d.calibrations.isEmpty())
        out << QCoreApplication::translate("Report", "Calibration IDs:") + QLatin1Char(' ') + d.calibrations.join(QStringLiteral(", "));
    if (!d.cvns.isEmpty())
        out << QCoreApplication::translate("Report", "Calibration verification numbers:") + QLatin1Char(' ') + d.cvns.join(QStringLiteral(", "));

    return out.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

} // namespace report
