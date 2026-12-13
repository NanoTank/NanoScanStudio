// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QMutex>
#include <QThreadPool>
#include <QWaitCondition>

#include <memory>

#include <sane/sane.h>

namespace NanoScanStudio {

// One per capture. The control loop requests cancellation, and a separate
// thread calls sane_cancel only while the device executor has exposed a
// cancellable call. All other calls and handle ownership stay on the executor.
class SaneCancellation final : public std::enable_shared_from_this<SaneCancellation>
{
public:
    bool requested() const
    {
        const QMutexLocker lock(&m_mutex);
        return m_requested;
    }

    void request()
    {
        const QMutexLocker lock(&m_mutex);
        if (m_requested)
            return;
        m_requested = true;
        if (!m_pendingHandle)
            return;

        m_cancelling = true;
        QThreadPool::globalInstance()->start([self = shared_from_this(), handle = m_pendingHandle] {
            sane_cancel(handle);
            const QMutexLocker lock(&self->m_mutex);
            self->m_cancelling = false;
            self->m_cancelReturned.wakeOne();
        });
    }

    template <class Call>
    SANE_Status call(SANE_Handle handle, Call operation)
    {
        {
            const QMutexLocker lock(&m_mutex);
            if (m_requested)
                return SANE_STATUS_CANCELLED;
            m_pendingHandle = handle;
        }
        const auto status = operation();
        const QMutexLocker lock(&m_mutex);
        m_pendingHandle = nullptr;
        // Hold the device executor until both backend calls have returned.
        while (m_cancelling)
            m_cancelReturned.wait(&m_mutex);
        return status;
    }

private:
    mutable QMutex m_mutex;
    QWaitCondition m_cancelReturned;
    SANE_Handle m_pendingHandle = nullptr;
    bool m_requested = false;
    bool m_cancelling = false;
};

} // namespace NanoScanStudio
