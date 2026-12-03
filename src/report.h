#pragma once

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>

// A plain text report for a mechanic: the car, its distances, the fault
// codes with the freeze frame and their history, readiness, the health
// checks, the last battery test, the mode 06 results outside their limits
// and the control units. In the UI's language; code descriptions stay as
// the code list has them. Pure, so the tests drive it directly.
namespace report {

struct Item {
    QString name;
    QString value;
};

struct Code {
    QString code;
    QString kind; // "stored", "pending", "permanent"
    QString description;
};

struct Check {
    QString title;
    QString status; // health::statusKey
    QString value;
    QString detail;
};

struct Test {
    QString monitor;
    QString test;
    QString value;
    QString limits;
};

struct Data {
    QDateTime time;
    QString make;
    QString model;
    int year = 0;
    QString vin;
    QList<Item> distances;

    bool codesRead = false;
    int checkEngine = -1; // 1 on, 0 off, -1 unknown
    QList<Code> codes;
    QString freezeCode;
    QList<Item> freezeFrame;
    QStringList history; // a line per code

    QList<Item> readiness; // name, "complete" / "incomplete"
    QList<Check> health;
    QString battery;       // the last battery test, one line, or empty

    bool testsRead = false;
    int testsCount = 0;
    QList<Test> testsOutside;

    QStringList ecus;
    QStringList calibrations;
    QStringList cvns;
};

QString build(const Data &data);

} // namespace report
