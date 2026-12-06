#pragma once

#include <QString>

// Sensors the app works out from others' answers instead of asking for:
// the engine's torque and power (PIDs 62, 63 and 0C), and, on cars whose
// wide-range oxygen sensors report lambda with a current (PIDs 34-3B), the
// lambda under the PID that reports it with a voltage (24-2B), so the fuel
// meter and recordings treat both kinds alike.
namespace derived {

// Sensor and recording column ids, next to the GPS's (-3 to -6).
constexpr int kTorquePid = -7; // Nm
constexpr int kPowerPid = -8;  // kW

// Column names in recordings, in English whatever the UI language.
inline QString torqueName() { return QStringLiteral("Engine torque"); }
inline QString powerName() { return QStringLiteral("Engine power"); }

// The column id for a recording column's name (without its unit), or -2.
int pidByName(const QString &name);

// Actual engine torque (PID 62, % of the reference) times the reference
// (PID 63, Nm); never below 0.
double torqueNm(double percent, double referenceNm);
// Torque at an engine speed, in kW; never below 0.
double powerKw(double torqueNm, double rpm);

// The voltage-type PID (24-2B) whose lambda a current-type one (34-3B)
// also reports, in the same first two bytes; -1 for any other PID.
int lambdaPidFor(int pid);

} // namespace derived
