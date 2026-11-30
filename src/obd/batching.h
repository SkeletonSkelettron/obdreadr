#pragma once

namespace obd {

// How many PIDs go into one mode 01 request on CAN, learned from what the
// adapter answers: up to six with answers of any length; after three
// requests with nothing usable, only answers that fit in one CAN frame;
// after three more, fewer PIDs than the fewest of those that failed; at
// one PID, one at a time. A usable answer clears only the failures of
// requests for as many PIDs or fewer, so pairs that work do not hide
// triples that never do (the owner's adapter: two PIDs answer, three get
// no answer at all).
class Batching
{
public:
    static constexpr int kMaxPids = 6; // the OBD limit on CAN
    static constexpr int kFailuresPerStep = 3;

    enum class Step { None, SingleFrame, FewerPids, Off };

    // A new connection: everything allowed again, or nothing.
    void start(bool on);

    bool on() const { return m_maxPids > 1; }
    bool singleFrame() const { return m_singleFrame; }
    int maxPids() const { return m_maxPids; }

    // A request for `pids` PIDs gave nothing usable; returns what changed.
    Step failed(int pids);
    // A request for `pids` PIDs gave at least one value.
    void answered(int pids);

private:
    int m_maxPids = 1;
    bool m_singleFrame = false;
    int m_failures = 0;
    int m_failedPids = 0; // the fewest PIDs among the counted failures
};

} // namespace obd
