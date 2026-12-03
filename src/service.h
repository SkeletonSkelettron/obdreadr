#pragma once

#include <QDate>
#include <QList>
#include <QString>

// Service reminders: items such as the oil change, each due after so many
// km or months since it was last done, whichever comes first. Pure, so the
// tests drive it directly; ObdSession keeps the list in `service/items`.
namespace service {

struct Item {
    QString name;
    int everyKm = 0;      // 0: no distance rule
    int everyMonths = 0;  // 0: no time rule
    QDate lastDate;       // invalid: not known
    double lastKm = -1;   // odometer when last done, -1 not known
};

// Oil and filter, air filter, spark plugs, brake fluid, coolant.
QList<Item> defaults();

QString toJson(const QList<Item> &items);
QList<Item> fromJson(const QString &json); // the defaults for an empty or broken text

enum class State { Unknown, Ok, Soon, Due };

struct Due {
    State state = State::Unknown;
    double kmLeft = 0;    // valid when hasKm
    bool hasKm = false;
    int daysLeft = 0;     // valid when hasDays
    bool hasDays = false;
};

// Due when either rule has run out, soon within the last 10 % of either.
// `odometer` is -1 when not known.
Due due(const Item &item, double odometer, const QDate &today);

// The odometer: the car's own (PID A6, -1 without it), else the one the
// user typed plus the app's distance since then. `appKmThen` is the app's
// distance counter when it was typed; a counter that went back (reset)
// counts from zero. -1 when nothing is known.
double odometer(double carKm, double typedKm, double appKmThen, double appKmNow);

} // namespace service
