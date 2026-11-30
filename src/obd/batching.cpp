#include "batching.h"

namespace obd {

void Batching::start(bool on)
{
    m_maxPids = on ? kMaxPids : 1;
    m_singleFrame = false;
    m_failures = 0;
    m_failedPids = 0;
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
        return Step::SingleFrame;
    }
    m_maxPids = m_failedPids - 1;
    if (m_maxPids > 1)
        return Step::FewerPids;
    m_maxPids = 1;
    return Step::Off;
}

void Batching::answered(int pids)
{
    if (m_failures > 0 && pids >= m_failedPids)
        m_failures = 0;
}

} // namespace obd
