#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

#include <optional>

namespace obd {

// One SAE J1979 mode 01 PID that can be shown as a number over time.
struct PidInfo {
    quint8 pid;
    const char *name;   // UTF-8
    const char *unit;   // UTF-8
    double min;         // nominal range, used to scale charts
    double max;
    int decimals;       // digits shown after the decimal point
    int bytes;          // data bytes the decoder reads
    bool favorite;      // charted by default
    double (*decode)(const quint8 *data);
};

// The table entry for a PID, or nullptr if the PID is not a plain number
// (bit fields such as monitor status or fuel system status).
const PidInfo *findPid(quint8 pid);

// The name shown in the UI language (the table's names are English).
QString displayName(const PidInfo &info);

// The PID a sensor name of the table belongs to (as recordings name their
// columns): -1 for the adapter's battery reading, -2 when unknown.
int pidByName(const QString &name);
// The name the session gives the adapter's battery reading.
QString adapterVoltageName();

// PID 1C: the OBD standard the car was built to ("EOBD (Europe)"), or
// empty for a value not known.
QString standardName(int value);

// PID 51: the fuel the engine uses ("Petrol"), or empty.
QString fuelTypeName(int value);

// Decodes the data bytes that follow "41 <pid>" in a response.
std::optional<double> decode(quint8 pid, const QByteArray &data);

// How quickly a sensor's value changes, which sets how often it is read:
// engine speed many times a second, coolant temperature every few seconds.
enum class Pace { Fast, Medium, Slow };
Pace pace(quint8 pid);

// PIDs 00, 20, 40, ... answer with a bit mask of the 32 PIDs that follow them.
bool isSupportMaskPid(quint8 pid);
QList<quint8> pidsFromMask(quint32 mask, quint8 basePid);

// "0C" for 0x0C.
QString hex2(quint8 value);

} // namespace obd
