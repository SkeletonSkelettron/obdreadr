#pragma once

#include <QDateTime>
#include <QList>
#include <QString>

#include <vector>

// A battery test around starting the engine: the resting voltage with the
// ignition on, the lowest voltage while the starter cranks, and the charging
// voltage once the engine runs. Fed the adapter's voltage and the engine
// speed as fast as they come; pure, so the tests drive it directly.
namespace battery {

enum class Phase {
    Resting, // the first seconds: measuring the resting voltage, don't start yet
    Crank,   // start the engine now
    Running, // started: measuring the charging voltage
    Done,
};

enum class Verdict { None, Ok, Watch, Bad };

class Test
{
public:
    static constexpr double kRestSeconds = 3;     // resting voltage, before asking to crank
    static constexpr double kStartRpm = 500;      // the engine counts as started above this
    static constexpr double kChargeFrom = 5;      // charging voltage: seconds after the start...
    static constexpr double kChargeTo = 10;       // ...up to this, which ends the test once one was read
    static constexpr double kChargeGiveUp = 30;   // without a charging reading by then it ends anyway
    static constexpr double kGiveUpSeconds = 60;  // no start within this ends it too
    // The automatic test, which begins with the engine off, takes these
    // while it measures the resting voltage as the start already under
    // way: the driver does not wait for the test.
    static constexpr double kCrankRpm = 50;       // the starter turns the engine
    static constexpr double kCrankDrop = 1.0;     // volts under the resting voltage

    // `waitForStart`: the automatic test at every start, which waits for
    // the engine as long as it is off instead of giving up after a minute.
    explicit Test(double startTime, bool waitForStart = false);

    void addVolts(double t, double volts);
    void addRpm(double t, double rpm);
    // Moves the phase on by the clock, also without new readings.
    void tick(double t);

    Phase phase() const { return m_phase; }
    bool engineStarted() const { return m_startedAt >= 0; }
    // The engine was already running when the test began.
    bool engineWasRunning() const { return m_wasRunning; }

    // -1 when not measured.
    double rest() const;
    double cranking() const { return m_crankMin; }
    double charging() const;

    static Verdict restVerdict(double volts);
    static Verdict crankVerdict(double volts);
    static Verdict chargeVerdict(double volts);

private:
    double m_start;
    bool m_waitForStart;
    Phase m_phase = Phase::Resting;
    std::vector<double> m_rest;
    std::vector<double> m_charge;
    double m_crankMin = -1;
    double m_startedAt = -1;
    bool m_wasRunning = false;
    double m_lastRestAt = -1; // the latest resting voltage
    double m_quietAt = -1;    // the latest engine speed under kCrankRpm
};

// One measured start (or a resting voltage alone, when the engine was not
// started while connected), kept in the history `battery/history`.
struct Record {
    QDateTime time;
    double rest = -1;      // volts, -1 when not measured
    double crank = -1;
    double charge = -1;
    double coolant = kUnknownCoolant; // °C when the test began
    bool automatic = false;

    static constexpr double kUnknownCoolant = -1000;
    static constexpr double kColdBelow = 40; // a start below this coolant counts as cold

    bool coldKnown() const { return coolant > kUnknownCoolant; }
    bool cold() const { return coldKnown() && coolant < kColdBelow; }
};

// Newest first, at most `max` entries.
void addRecord(QList<Record> &history, const Record &record, int max = 100);
QString historyToJson(const QList<Record> &history);
QList<Record> historyFromJson(const QString &json);

// The battery needs testing: a cold start cranked below 9.6 V, or it
// rested below 12.2 V before the start.
bool weak(const Record &record);

// Whether the engine runs, from the answers to engine speed: off at a
// reading under 50 rpm or at NO DATA (with the ignition off the ECU goes
// quiet), running again above Test::kStartRpm. Sensors that do not answer
// meanwhile say nothing about themselves (ObdSession keeps them).
class EngineWatch
{
public:
    enum class Change { None, Stopped, Started };
    static constexpr double kOffBelow = 50; // rpm

    Change rpm(double value);
    Change noData();
    bool off() const { return m_off; }
    // The engine ran (above Test::kStartRpm) since the reset.
    bool ran() const { return m_ran; }
    void reset() { m_off = m_ran = false; }

private:
    bool m_off = false;
    bool m_ran = false;
};

} // namespace battery
