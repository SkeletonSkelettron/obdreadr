#pragma once

#include <QVariantMap>

#include <deque>

// Driving style over a drive: harsh accelerations and brakings, time and
// fuel spent idling, and time over 120 km/h. Fed speed (PID 0D), engine
// speed (0C) and fuel flow (L/h) as they come. Pure, so the tests drive it
// directly; FuelMeter keeps one per drive, recording::summarize one per CSV.
namespace drivestyle {

struct Result {
    int harshAccel = 0;
    int harshBrake = 0;
    double idleSeconds = 0;
    double idleLiters = 0;     // raw, before the fuel correction
    double fastSeconds = 0;    // over 120 km/h
    double drivingSeconds = 0; // with the engine running or the car moving

    bool empty() const { return drivingSeconds <= 0; }
    double fastShare() const { return drivingSeconds > 0 ? fastSeconds / drivingSeconds : 0; }
};

QVariantMap toMap(const Result &result);
Result fromMap(const QVariantMap &map);

class Tracker
{
public:
    static constexpr double kHarshAccel = 3.0;   // m/s²
    static constexpr double kHarshBrake = -3.5;  // m/s²
    static constexpr double kMinSeconds = 1.0;   // the change in speed is taken over at least this
    static constexpr double kMaxSeconds = 3.0;   // ...and at most this, else it is a gap
    static constexpr double kMaxGap = 5.0;       // readings further apart add no time
    static constexpr double kFastKmh = 120;

    void addSpeed(double t, double kmh);
    void addRpm(double t, double rpm);
    void addFuelRate(double t, double litersPerHour);

    // A new connection: its clock starts again; the totals stay.
    void resetTime();

    const Result &result() const { return m_result; }
    void setResult(const Result &result) { m_result = result; }

private:
    struct Sample {
        double t;
        double v;
    };
    void tick(double t);
    bool idle(double t) const;

    Result m_result;
    std::deque<Sample> m_speeds; // the last few seconds
    double m_speed = -1, m_speedAt = -1e9;
    double m_rpm = -1, m_rpmAt = -1e9;
    double m_lastTick = -1e9;
    double m_rate = -1, m_rateAt = -1e9;
    bool m_accelerating = false;
    bool m_braking = false;
};

} // namespace drivestyle
