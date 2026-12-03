#include "dtchistory.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <cmath>

namespace dtchistory {

namespace {

// The last clear in the list, or -1.
qsizetype lastClear(const QList<Entry> &list)
{
    for (qsizetype i = list.size() - 1; i >= 0; --i) {
        if (list[i].clear)
            return i;
    }
    return -1;
}

void cap(QList<Entry> &list)
{
    while (list.size() > kMaxEntries)
        list.removeFirst();
}

// km between two distances, or -1 when they cannot be compared.
double kmBetween(const Distance &from, const Distance &to)
{
    if (to.sinceClear >= 0)
        return to.sinceClear; // PID 31 restarts at the clear
    if (from.odometer >= 0 && to.odometer >= 0 && from.appDistance == to.appDistance)
        return std::max(0.0, to.odometer - from.odometer);
    return -1;
}

QJsonObject distanceJson(const Distance &d)
{
    QJsonObject o;
    if (d.odometer >= 0) {
        o.insert(QStringLiteral("km"), std::round(d.odometer * 10) / 10);
        if (d.appDistance)
            o.insert(QStringLiteral("app"), true);
    }
    if (d.sinceClear >= 0)
        o.insert(QStringLiteral("sinceClear"), d.sinceClear);
    if (d.withLight >= 0)
        o.insert(QStringLiteral("withLight"), d.withLight);
    return o;
}

Distance distanceFrom(const QJsonObject &o)
{
    Distance d;
    d.odometer = o.value(QStringLiteral("km")).toDouble(-1);
    d.appDistance = o.value(QStringLiteral("app")).toBool();
    d.sinceClear = o.value(QStringLiteral("sinceClear")).toDouble(-1);
    d.withLight = o.value(QStringLiteral("withLight")).toDouble(-1);
    return d;
}

} // namespace

QList<Code> addRead(QList<Entry> &list, const QList<Code> &codes, const QDateTime &time, const Distance &at)
{
    QList<Code> fresh;
    const qsizetype since = lastClear(list);
    for (const Code &c : codes) {
        // The open episode of this code and kind: after the last clear, or
        // for a permanent code at all (a clear does not erase those).
        const bool permanent = c.kind == QLatin1String("permanent");
        qsizetype open = -1;
        for (qsizetype i = list.size() - 1; i > (permanent ? -1 : since); --i) {
            if (!list[i].clear && list[i].code == c.code && list[i].kind == c.kind) {
                open = i;
                break;
            }
        }
        if (open >= 0) {
            Entry &e = list[open];
            e.last = time;
            ++e.times;
            if (!c.description.isEmpty())
                e.description = c.description;
            continue;
        }
        Entry e;
        e.code = c.code;
        e.kind = c.kind;
        e.description = c.description;
        e.first = e.last = time;
        e.times = 1;
        e.at = at;
        list << e;
        // A code already open under another kind (pending -> stored) is not news.
        const bool known = std::any_of(list.begin() + since + 1, list.end() - 1,
                                       [&](const Entry &x) { return !x.clear && x.code == c.code; });
        if (!known)
            fresh << c;
    }
    cap(list);
    return fresh;
}

void addClear(QList<Entry> &list, const QDateTime &time, const Distance &at)
{
    Entry e;
    e.clear = true;
    e.first = e.last = time;
    e.at = at;
    list << e;
    cap(list);
}

QList<Summary> summarize(const QList<Entry> &list)
{
    QList<Summary> out;
    const auto find = [&out](const QString &code) -> Summary * {
        for (Summary &s : out) {
            if (s.code == code)
                return &s;
        }
        return nullptr;
    };
    QStringList sinceClear; // codes seen since the last clear
    Distance clearAt;
    for (const Entry &e : list) {
        if (e.clear) {
            for (const QString &code : std::as_const(sinceClear)) {
                if (Summary *s = find(code))
                    s->cleared << e.first;
            }
            sinceClear.clear();
            clearAt = e.at;
            continue;
        }
        const bool permanent = e.kind == QLatin1String("permanent");
        Summary *s = find(e.code);
        if (!s) {
            out << Summary{e.code, e.description, {}, e.first, e.last, 0, {}, {}};
            s = &out.last();
        } else if (!permanent && !sinceClear.contains(e.code) && !s->cleared.isEmpty()) {
            s->cameBackKm << kmBetween(clearAt, e.at); // back after a clear
        }
        if (!permanent && !sinceClear.contains(e.code))
            sinceClear << e.code;
        if (!s->kinds.contains(e.kind))
            s->kinds << e.kind;
        s->first = std::min(s->first, e.first);
        s->last = std::max(s->last, e.last);
        s->times += e.times;
        if (!e.description.isEmpty())
            s->description = e.description;
    }
    std::sort(out.begin(), out.end(), [](const Summary &a, const Summary &b) { return a.last > b.last; });
    return out;
}

QString toJson(const QHash<QString, QList<Entry>> &cars)
{
    QJsonObject root;
    for (auto it = cars.cbegin(); it != cars.cend(); ++it) {
        QJsonArray array;
        for (const Entry &e : it.value()) {
            QJsonObject o{{QStringLiteral("time"), e.first.toString(Qt::ISODate)}};
            if (e.clear) {
                o.insert(QStringLiteral("cleared"), true);
            } else {
                o.insert(QStringLiteral("code"), e.code);
                o.insert(QStringLiteral("kind"), e.kind);
                o.insert(QStringLiteral("description"), e.description);
                o.insert(QStringLiteral("last"), e.last.toString(Qt::ISODate));
                o.insert(QStringLiteral("times"), e.times);
            }
            const QJsonObject at = distanceJson(e.at);
            if (!at.isEmpty())
                o.insert(QStringLiteral("at"), at);
            array.append(o);
        }
        root.insert(it.key(), array);
    }
    return QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact));
}

QHash<QString, QList<Entry>> fromJson(const QString &json)
{
    QHash<QString, QList<Entry>> cars;
    const QJsonObject root = QJsonDocument::fromJson(json.toUtf8()).object();
    for (auto it = root.constBegin(); it != root.constEnd(); ++it) {
        QList<Entry> list;
        for (const QJsonValue &value : it.value().toArray()) {
            const QJsonObject o = value.toObject();
            Entry e;
            e.clear = o.value(QStringLiteral("cleared")).toBool();
            e.first = QDateTime::fromString(o.value(QStringLiteral("time")).toString(), Qt::ISODate);
            if (!e.first.isValid())
                continue;
            if (!e.clear) {
                e.code = o.value(QStringLiteral("code")).toString();
                if (e.code.isEmpty())
                    continue;
                e.kind = o.value(QStringLiteral("kind")).toString();
                e.description = o.value(QStringLiteral("description")).toString();
                e.last = QDateTime::fromString(o.value(QStringLiteral("last")).toString(), Qt::ISODate);
                if (!e.last.isValid())
                    e.last = e.first;
                e.times = std::max(1, o.value(QStringLiteral("times")).toInt(1));
            } else {
                e.last = e.first;
            }
            e.at = distanceFrom(o.value(QStringLiteral("at")).toObject());
            list << e;
        }
        cars.insert(it.key(), list);
    }
    return cars;
}

QString carKey(const QString &vin)
{
    return vin.trimmed().isEmpty() ? QStringLiteral("unknown") : vin.trimmed().toUpper();
}

} // namespace dtchistory
