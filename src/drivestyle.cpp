#include "drivestyle.h"

#include <algorithm>

namespace drivestyle {

namespace {
constexpr double kFresh = 5;        // seconds a reading counts as current
constexpr double kRunningRpm = 300;
} // namespace

QVariantMap toMap(const Result &r)
{
    return {
        {QStringLiteral("harshAccel"), r.harshAccel},
        {QStringLiteral("harshBrake"), r.harshBrake},
        {QStringLiteral("idleMinutes"), r.idleSeconds / 60},
        {QStringLiteral("idleFuel"), r.idleLiters},
        {QStringLiteral("fastMinutes"), r.fastSeconds / 60},
        {QStringLiteral("drivingMinutes"), r.drivingSeconds / 60},
    };
}

Result fromMap(const QVariantMap &m)
{
    Result r;
    r.harshAccel = m.value(QStringLiteral("harshAccel")).toInt();
    r.harshBrake = m.value(QStringLiteral("harshBrake")).toInt();
    r.idleSeconds = m.value(QStringLiteral("idleMinutes")).toDouble() * 60;
    r.idleLiters = m.value(QStringLiteral("idleFuel")).toDouble();
    r.fastSeconds = m.value(QStringLiteral("fastMinutes")).toDouble() * 60;
    r.drivingSeconds = m.value(QStringLiteral("drivingMinutes")).toDouble() * 60;
    return r;
}

bool Tracker::idle(double t) const
{
    return t - m_rpmAt <= kFresh && m_rpm > kRunningRpm && t - m_speedAt <= kFresh && m_speed < 1;
}

void Tracker::tick(double t)
{
    // The time since the last reading goes to the state it was in.
    const double dt = t - m_lastTick;
    if (dt > 0 && dt <= kMaxGap) {
        const bool running = (t - m_rpmAt <= kFresh && m_rpm > kRunningRpm) || (t - m_speedAt <= kFresh && m_speed >= 1);
        if (running)
            m_result.drivingSeconds += dt;
        if (idle(t))
            m_result.idleSeconds += dt;
        if (t - m_speedAt <= kFresh && m_speed > kFastKmh)
            m_result.fastSeconds += dt;
    }
    if (t > m_lastTick)
        m_lastTick = t;
}

void Tracker::addSpeed(double t, double kmh)
{
    tick(t);
    m_speed = kmh;
    m_speedAt = t;

    // Acceleration over the shortest stretch of at least a second.
    m_speeds.push_back({t, kmh});
    while (m_speeds.size() > 2 && m_speeds.front().t < t - kMaxSeconds)
        m_speeds.pop_front();
    for (auto it = m_speeds.rbegin() + 1; it != m_speeds.rend(); ++it) {
        const double dt = t - it->t;
        if (dt < kMinSeconds)
            continue;
        if (dt > kMaxSeconds)
            break;
        const double a = (kmh - it->v) / 3.6 / dt;
        if (a > kHarshAccel && !m_accelerating) {
            ++m_result.harshAccel;
            m_accelerating = true;
        } else if (a < kHarshAccel * 0.6) {
            m_accelerating = false;
        }
        if (a < kHarshBrake && !m_braking) {
            ++m_result.harshBrake;
            m_braking = true;
        } else if (a > kHarshBrake * 0.6) {
            m_braking = false;
        }
        break;
    }
}

void Tracker::addRpm(double t, double rpm)
{
    tick(t);
    m_rpm = rpm;
    m_rpmAt = t;
}

void Tracker::addFuelRate(double t, double litersPerHour)
{
    litersPerHour = std::max(0.0, litersPerHour);
    const double dt = t - m_rateAt;
    if (dt > 0 && dt <= kMaxGap && idle(t))
        m_result.idleLiters += (m_rate + litersPerHour) / 2 * dt / 3600;
    m_rate = litersPerHour;
    m_rateAt = t;
}

void Tracker::resetTime()
{
    m_speeds.clear();
    m_speed = m_rpm = m_rate = -1;
    m_speedAt = m_rpmAt = m_rateAt = m_lastTick = -1e9;
    m_accelerating = m_braking = false;
}

} // namespace drivestyle
