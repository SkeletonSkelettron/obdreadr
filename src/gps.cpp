#include "gps.h"

#include <cmath>
#include <utility>

namespace gps {

namespace {

constexpr double kEarthRadius = 6371008.8; // metres, mean
constexpr double kMaxGap = 10;             // seconds
constexpr double kMaxAccuracy = 30;        // metres

double radians(double degrees)
{
    return degrees * M_PI / 180.0;
}

} // namespace

int pidByName(const QString &name)
{
    if (name == speedName())
        return kSpeedPid;
    if (name == latitudeName())
        return kLatitudePid;
    if (name == longitudeName())
        return kLongitudePid;
    if (name == altitudeName())
        return kAltitudePid;
    return -2;
}

bool isPosition(int pid)
{
    return pid == kLatitudePid || pid == kLongitudePid || pid == kAltitudePid;
}

double distanceMeters(double lat1, double lon1, double lat2, double lon2)
{
    const double dLat = radians(lat2 - lat1);
    const double dLon = radians(lon2 - lon1);
    const double a = std::sin(dLat / 2) * std::sin(dLat / 2)
                     + std::cos(radians(lat1)) * std::cos(radians(lat2)) * std::sin(dLon / 2) * std::sin(dLon / 2);
    return 2 * kEarthRadius * std::asin(std::min(1.0, std::sqrt(a)));
}

double speedKmh(const Fix &previous, const Fix &current)
{
    const double dt = current.t - previous.t;
    if (dt <= 0 || dt > kMaxGap)
        return -1;
    if (previous.accuracy > kMaxAccuracy || current.accuracy > kMaxAccuracy)
        return -1;
    const double metres = distanceMeters(previous.latitude, previous.longitude, current.latitude, current.longitude);
    return metres / dt * 3.6;
}

LocationWatch::Action LocationWatch::report(bool on)
{
    const std::optional<bool> before = std::exchange(m_on, on);
    if (!on)
        return before == false ? Action::None : Action::Warn;
    return before == false ? Action::Restart : Action::None;
}

} // namespace gps
