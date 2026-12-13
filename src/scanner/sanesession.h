// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "activejobstore.h"
#include "deviceprotocol.h"

#include <QJsonArray>

#include <sane/sane.h>

#include <functional>
#include <variant>

namespace NanoScanStudio {

class SaneCancellation;

// Lives exclusively on the worker's device thread.
class SaneSession final
{
public:
    SaneSession() = default;
    ~SaneSession();
    SaneSession(const SaneSession &) = delete;
    SaneSession &operator=(const SaneSession &) = delete;

    Device::Reply discover();
    Device::Reply open(const QString &id);
    Device::Reply close();
    Device::Reply options();
    Device::Reply setOption(const Device::Change &change);
    bool isOpen() const { return m_handle != nullptr; }
    std::variant<Capture::Problem, Capture::Image> capture(
        const Capture::Target &target, SaneCancellation &cancel,
        const std::function<void(Capture::Progress)> &progress);

private:
    SANE_Status initialize();
    void release();
    Device::Reply reply(Device::Error error = Device::Error::None,
                        std::optional<int> status = std::nullopt) const;
    Device::Reply backendError(SANE_Status status, Device::Error fallback) const;
    Capture::Geometry captureGeometry() const;

    SANE_Handle m_handle = nullptr;
    bool m_initialized = false;
    bool m_snapshotValid = false;
    QJsonArray m_descriptors;
    int m_count = 0;
    int m_generation = 0;
    int m_parameterRevision = 0;
};

} // namespace NanoScanStudio
