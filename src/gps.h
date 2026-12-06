#pragma once

#include <QString>

#include <optional>

// The phone's GPS in recordings: its speed as a sensor of its own, and the
// position (latitude, longitude, altitude) written on every row.
namespace gps {

// Sensor and recording column ids (next to -1, the adapter voltage, and
// -2, a column the app does not know).
constexpr int kSpeedPid = -3;
constexpr int kLatitudePid = -4;
constexpr int kLongitudePid = -5;
constexpr int kAltitudePid = -6;

// Column names in recordings, in English whatever the UI language.
inline QString speedName() { return QStringLiteral("GPS speed"); }
inline QString latitudeName() { return QStringLiteral("Latitude"); }
inline QString longitudeName() { return QStringLiteral("Longitude"); }
inline QString altitudeName() { return QStringLiteral("Altitude"); }

// The column id for a recording column's name (without its unit), or -2.
int pidByName(const QString &name);
bool isPosition(int pid);

struct Fix {
    double t = 0;          // seconds, the session's clock
    double latitude = 0;   // degrees
    double longitude = 0;
    double accuracy = -1;  // metres, -1 unknown
};

// Great-circle distance in metres.
double distanceMeters(double lat1, double lon1, double lat2, double lon2);

// Speed in km/h between two fixes, for a GPS that does not report its own:
// -1 when they are too far apart in time (over 10 s) or too inaccurate
// (over 30 m) to say.
double speedKmh(const Fix &previous, const Fix &current);

// A fix this long ago no longer gives the position of a reading.
constexpr double kStaleSeconds = 10;

// Whether the phone's location is on, checked again and again while the
// GPS records: warns once each time it is found off (also at the start)
// and says to start the GPS again when it comes back.
class LocationWatch
{
public:
    enum class Action { None, Warn, Restart };
    Action report(bool on);
    void reset() { m_on.reset(); }

private:
    std::optional<bool> m_on;
};

} // namespace gps
