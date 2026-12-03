#include "service.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <cmath>

namespace service {

QList<Item> defaults()
{
    const auto item = [](const char *name, int km, int months) {
        Item i;
        i.name = QCoreApplication::translate("Service", name);
        i.everyKm = km;
        i.everyMonths = months;
        return i;
    };
    return {
        item(QT_TRANSLATE_NOOP("Service", "Engine oil and filter"), 10000, 12),
        item(QT_TRANSLATE_NOOP("Service", "Air filter"), 20000, 24),
        item(QT_TRANSLATE_NOOP("Service", "Spark plugs"), 40000, 48),
        item(QT_TRANSLATE_NOOP("Service", "Brake fluid"), 0, 24),
        item(QT_TRANSLATE_NOOP("Service", "Coolant"), 60000, 48),
    };
}

QString toJson(const QList<Item> &items)
{
    QJsonArray array;
    for (const Item &i : items) {
        QJsonObject o{{QStringLiteral("name"), i.name},
                      {QStringLiteral("everyKm"), i.everyKm},
                      {QStringLiteral("everyMonths"), i.everyMonths}};
        if (i.lastDate.isValid())
            o.insert(QStringLiteral("lastDate"), i.lastDate.toString(Qt::ISODate));
        if (i.lastKm >= 0)
            o.insert(QStringLiteral("lastKm"), std::round(i.lastKm));
        array.append(o);
    }
    return QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
}

QList<Item> fromJson(const QString &json)
{
    const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8());
    if (!doc.isArray())
        return defaults();
    QList<Item> items;
    for (const QJsonValue &value : doc.array()) {
        const QJsonObject o = value.toObject();
        Item i;
        i.name = o.value(QStringLiteral("name")).toString().trimmed();
        if (i.name.isEmpty())
            continue;
        i.everyKm = std::max(0, o.value(QStringLiteral("everyKm")).toInt());
        i.everyMonths = std::max(0, o.value(QStringLiteral("everyMonths")).toInt());
        i.lastDate = QDate::fromString(o.value(QStringLiteral("lastDate")).toString(), Qt::ISODate);
        i.lastKm = o.value(QStringLiteral("lastKm")).toDouble(-1);
        items << i;
    }
    return items;
}

Due due(const Item &item, double odometer, const QDate &today)
{
    Due d;
    double used = -1; // the larger share of an interval used, 0..1+
    if (item.everyKm > 0 && item.lastKm >= 0 && odometer >= 0) {
        d.hasKm = true;
        d.kmLeft = item.everyKm - (odometer - item.lastKm);
        used = std::max(used, (odometer - item.lastKm) / item.everyKm);
    }
    if (item.everyMonths > 0 && item.lastDate.isValid()) {
        const QDate next = item.lastDate.addMonths(item.everyMonths);
        d.hasDays = true;
        d.daysLeft = int(today.daysTo(next));
        const double span = std::max<qint64>(1, item.lastDate.daysTo(next));
        used = std::max(used, double(item.lastDate.daysTo(today)) / span);
    }
    if (!d.hasKm && !d.hasDays)
        return d;
    if ((d.hasKm && d.kmLeft <= 0) || (d.hasDays && d.daysLeft <= 0))
        d.state = State::Due;
    else if (used >= 0.9)
        d.state = State::Soon;
    else
        d.state = State::Ok;
    return d;
}

double odometer(double carKm, double typedKm, double appKmThen, double appKmNow)
{
    if (carKm >= 0)
        return carKm;
    if (typedKm < 0)
        return -1;
    const double since = appKmNow >= appKmThen ? appKmNow - appKmThen : appKmNow;
    return typedKm + std::max(0.0, since);
}

} // namespace service
