#pragma once

#include "fuel.h"

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QPair>
#include <QString>

#include <optional>
#include <vector>

// Reading back a recording (the CSV files Recorder writes) and summing it up.
namespace recording {

struct Point {
    double t;
    double v;
};

struct Column {
    QString name;
    QString unit;
    int pid;                   // mode 01 PID, -1 the adapter voltage, -2 unknown,
                               // gps::kSpeedPid ... gps::kAltitudePid for the GPS
                               // (the position columns keep only their changes)
    std::vector<Point> points; // in time order
};

struct Data {
    QDateTime start;           // wall time of t = 0
    double firstTime = 0;      // seconds of the first and last rows
    double lastTime = 0;
    QList<double> rowTimes;    // every row, for finding gaps
    QList<Column> columns;
};

// Parses a recording; nullopt (and `error`) if it is not one.
std::optional<Data> parse(const QByteArray &csv, QString *error = nullptr);

struct FuelSettings {
    fuel::Kind kind = fuel::Kind::Petrol;
    double engineLiters = 1.6;
    double correction = 1.0;
    double price = 0;          // lari per litre, 0 for no cost
};

// Label and value pairs: duration, gaps, readings per second, distance,
// time moving and the average speed over it (by the car's sensor and by
// the GPS, each on its own row), the car's speed against the GPS,
// altitude, fuel, average and cost, time with the fuel cut off, tank
// level, driving style (time over 120 km/h by both), top speed (both) and
// engine speed,
// coolant temperature at the start and highest, voltage range, the battery
// at the first start (as the automatic battery test measures it), warm
// idle speed and average fuel trim, as far as the recording has them.
QList<QPair<QString, QString>> summarize(const Data &data, const FuelSettings &settings);

} // namespace recording
