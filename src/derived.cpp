#include "derived.h"

#include <algorithm>

namespace derived {

namespace {
constexpr double kPi = 3.14159265358979323846;
}

int pidByName(const QString &name)
{
    if (name == torqueName())
        return kTorquePid;
    if (name == powerName())
        return kPowerPid;
    return -2;
}

double torqueNm(double percent, double referenceNm)
{
    return std::max(0.0, percent / 100.0 * referenceNm);
}

double powerKw(double torqueNm, double rpm)
{
    // P = torque × angular speed; rpm × 2π / 60 is rad/s.
    return std::max(0.0, torqueNm * rpm * 2 * kPi / 60 / 1000);
}

int lambdaPidFor(int pid)
{
    return pid >= 0x34 && pid <= 0x3B ? pid - 0x10 : -1;
}

} // namespace derived
