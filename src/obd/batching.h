#pragma once

namespace obd {

// What one adapter took per request (Batching::Limits); outside the class
// so that it can be a default argument of Batching::start.
struct BatchLimits {
    int maxPids = 6; // Batching::kMaxPids
    bool singleFrame = false;
};

// How many PIDs go into one mode 01 request on CAN, learned from what the
// adapter answers: up to six with answers of any length; after three
// requests with nothing usable, only answers that fit in one CAN frame;
// after three more, fewer PIDs than the fewest of those that failed; at
// one PID, one at a time. A usable answer clears only the failures of
// requests for as many PIDs or fewer, so pairs that work do not hide
// triples that never do (the owner's adapter: two PIDs answer, three get
// no answer at all). The limits that held can start the next connection
// to the same adapter, which then loses no time on requests that fail.
// NO DATA is not the adapter's failure until a single request shows the
// car answering: on CAN every ECU takes up to six PIDs per request, so it
// usually means the car answers nothing at all (the ignition is off).
class Batching
{
public:
    static constexpr int kMaxPids = 6; // the OBD limit on CAN
    static constexpr int kFailuresPerStep = 3;

    enum class Step { None, SingleFrame, FewerPids, Off };

    using Limits = BatchLimits;

    // A new connection: everything allowed again (or what this adapter
    // took before), or nothing.
    void start(bool on, Limits from = {});

    bool on() const { return m_maxPids > 1; }
    bool singleFrame() const { return m_singleFrame; }
    int maxPids() const { return m_maxPids; }
    Limits limits() const { return {m_maxPids, m_singleFrame}; }

    // A request for `pids` PIDs gave nothing usable; returns what changed.
    Step failed(int pids);
    // A request for `pids` PIDs gave at least one value. True for the
    // first answer under limits lowered on this connection: those held,
    // so they are worth remembering for the adapter.
    bool answered(int pids);
    // A request for `pids` PIDs got NO DATA: the next request goes alone
    // (waiting), and single() says whether the car answered that one.
    void noData(int pids);
    bool waiting() const { return m_unconfirmed > 0; }
    // A single request after noData: answered, it was the combined request
    // that failed, which then counts as failed(); NO DATA, the car is silent.
    Step single(bool answered);

private:
    int m_maxPids = 1;
    bool m_singleFrame = false;
    int m_failures = 0;
    int m_failedPids = 0; // the fewest PIDs among the counted failures
    bool m_lowered = false; // lowered, and no answer under the new limits yet
    int m_unconfirmed = 0; // PIDs of the request that got NO DATA, until single()
};

} // namespace obd
