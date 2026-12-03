#pragma once

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

// Which fault codes came, when, and whether they came back after clearing.
// One list per car (keyed by VIN, "unknown" without one): episodes of a
// code, each from its first sighting to its last, and the clears between
// them. A code seen again after a clear starts a new episode, which is how
// "came back after N km" shows; permanent codes, which a clear does not
// erase, just go on. Pure, so the tests drive it directly.
namespace dtchistory {

// Where a distance comes from.
struct Distance {
    double odometer = -1;   // km: PID A6, or the app's own total (see appDistance)
    bool appDistance = false;
    double sinceClear = -1; // PID 31, distance since the codes were cleared
    double withLight = -1;  // PID 21, distance with the check engine light on
};

struct Entry {
    bool clear = false; // a clear (mode 04) rather than a code
    QString code;
    QString kind;       // "stored", "pending" or "permanent"
    QString description;
    QDateTime first;    // a clear's time is in `first`
    QDateTime last;
    int times = 0;      // code reads that found it in this episode
    Distance at;        // at the first sighting, or at the clear
};

struct Code {
    QString code;
    QString kind;
    QString description;
};

constexpr int kMaxEntries = 200; // per car

// Merges one read (all kinds) into a car's list. Returns the codes seen for
// the first time in their episode (new, or back after a clear).
QList<Code> addRead(QList<Entry> &list, const QList<Code> &codes, const QDateTime &time, const Distance &at);
void addClear(QList<Entry> &list, const QDateTime &time, const Distance &at);

// What the Codes tab shows per code, newest sighting first.
struct Summary {
    QString code;
    QString description;
    QStringList kinds;
    QDateTime first;
    QDateTime last;
    int times = 0;
    QList<QDateTime> cleared;   // clears after it was seen
    QList<double> cameBackKm;   // each return after a clear, km after it (-1 unknown)
};
QList<Summary> summarize(const QList<Entry> &list);

QString toJson(const QHash<QString, QList<Entry>> &cars);
QHash<QString, QList<Entry>> fromJson(const QString &json);

// The key of a car's list.
QString carKey(const QString &vin);

} // namespace dtchistory
