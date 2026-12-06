#include "cars.h"

#include <QStringList>
#include <QVariantMap>

namespace cars {

namespace {

const QString kCurrent = QStringLiteral("cars/current");
const QString kGroup = QStringLiteral("cars/");

// Single keys and groups (everything under "name/"). Fuel price, the
// adapter, alerts and the views are the same whatever the car.
const QStringList &perCarKeys()
{
    static const QStringList keys = {
        QStringLiteral("car/make"),       QStringLiteral("car/model"),        QStringLiteral("car/year"),
        QStringLiteral("service"),        QStringLiteral("battery/history"),  QStringLiteral("fuel/type"),
        QStringLiteral("fuel/engineLiters"), QStringLiteral("fuel/correction"), QStringLiteral("fuel/total"),
        QStringLiteral("fuel/trip"),      QStringLiteral("fuel/history"),     QStringLiteral("fuel/drive"),
        QStringLiteral("fuel/drives"),    QStringLiteral("custom/sensors"),   QStringLiteral("accel/best100"),
    };
    return keys;
}

QString stored(const QString &id)
{
    return kGroup + id + QLatin1Char('/');
}

} // namespace

QString current(const QSettings &settings)
{
    return settings.value(kCurrent).toString();
}

bool isPerCar(const QString &key)
{
    for (const QString &k : perCarKeys()) {
        if (key == k || key.startsWith(k + QLatin1Char('/')))
            return true;
    }
    return false;
}

void swap(QSettings &settings, const QString &from, const QString &to)
{
    if (from == to || to.isEmpty())
        return;
    const QStringList keys = settings.allKeys();
    if (!from.isEmpty()) {
        const QString store = stored(from);
        for (const QString &key : keys) {
            if (key.startsWith(store))
                settings.remove(key); // left over; the usual keys are newer
        }
        for (const QString &key : keys) {
            if (isPerCar(key))
                settings.setValue(store + key, settings.value(key));
        }
    }
    for (const QString &key : keys) {
        if (isPerCar(key))
            settings.remove(key);
    }
    const QString load = stored(to);
    for (const QString &key : keys) {
        if (key.startsWith(load)) {
            settings.setValue(key.mid(load.size()), settings.value(key));
            settings.remove(key);
        }
    }
    settings.setValue(kCurrent, to);
}

QVariantList list(const QSettings &settings)
{
    const QString now = current(settings);
    QVariantList out;
    if (!now.isEmpty()) {
        out << QVariantMap{{QStringLiteral("id"), now},
                           {QStringLiteral("make"), settings.value(QStringLiteral("car/make")).toString()},
                           {QStringLiteral("model"), settings.value(QStringLiteral("car/model")).toString()},
                           {QStringLiteral("year"), settings.value(QStringLiteral("car/year"), 0).toInt()},
                           {QStringLiteral("current"), true}};
    }
    QStringList ids;
    for (const QString &key : settings.allKeys()) {
        if (!key.startsWith(kGroup) || key == kCurrent)
            continue;
        const QString id = key.mid(kGroup.size()).section(QLatin1Char('/'), 0, 0);
        if (!id.isEmpty() && id != now && !ids.contains(id))
            ids << id;
    }
    ids.sort();
    for (const QString &id : std::as_const(ids)) {
        const QString store = stored(id);
        out << QVariantMap{{QStringLiteral("id"), id},
                           {QStringLiteral("make"), settings.value(store + QStringLiteral("car/make")).toString()},
                           {QStringLiteral("model"), settings.value(store + QStringLiteral("car/model")).toString()},
                           {QStringLiteral("year"), settings.value(store + QStringLiteral("car/year"), 0).toInt()},
                           {QStringLiteral("current"), false}};
    }
    return out;
}

void forget(QSettings &settings, const QString &id)
{
    if (id.isEmpty() || id == current(settings))
        return;
    const QString store = stored(id);
    for (const QString &key : settings.allKeys()) {
        if (key.startsWith(store))
            settings.remove(key);
    }
}

} // namespace cars
