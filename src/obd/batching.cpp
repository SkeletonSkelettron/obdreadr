#include "batching.h"

#include <algorithm>
#include <utility>

namespace obd {

static_assert(BatchLimits{}.maxPids == Batching::kMaxPids);

void Batching::start(bool on, Limits from)
{
    m_maxPids = on ? std::clamp(from.maxPids, 1, kMaxPids) : 1;
    m_singleFrame = on && from.singleFrame;
    m_failures = 0;
    m_failedPids = 0;
    m_lowered = false;
    m_unconfirmed = 0;
}

Batching::Step Batching::failed(int pids)
{
    if (!on())
        return Step::None;
    if (m_failures == 0 || pids < m_failedPids)
        m_failedPids = pids;
    if (++m_failures < kFailuresPerStep)
        return Step::None;
    m_failures = 0;
    if (!m_singleFrame) {
        m_singleFrame = true;
        m_lowered = true;
        return Step::SingleFrame;
    }
    m_maxPids = m_failedPids - 1;
    if (m_maxPids > 1) {
        m_lowered = true;
        return Step::FewerPids;
    }
    m_maxPids = 1;
    m_lowered = false;
    return Step::Off;
}

bool Batching::answered(int pids)
{
    if (m_failures > 0 && pids >= m_failedPids)
        m_failures = 0;
    if (!m_lowered || pids < 2)
        return false;
    m_lowered = false;
    return true;
}

void Batching::noData(int pids)
{
    if (on())
        m_unconfirmed = pids;
}

Batching::Step Batching::single(bool answered)
{
    const int pids = std::exchange(m_unconfirmed, 0);
    return answered && pids > 0 ? failed(pids) : Step::None;
}

} // namespace obd
