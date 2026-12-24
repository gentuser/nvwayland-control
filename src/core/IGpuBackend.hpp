#pragma once

#include "core/GpuTypes.hpp"

namespace nvwayland {

// Pure interface for GPU backends. All setters must clamp inputs to the
// ranges reported by capabilities() before applying them.
class IGpuBackend {
public:
    virtual ~IGpuBackend() = default;

    virtual bool isAvailable() const = 0;
    virtual GpuTelemetry readTelemetry() = 0;
    virtual GpuCapabilities capabilities() = 0;

    virtual GpuResult setPowerLimitWatts(double watts) = 0;
    virtual GpuResult setFanSpeedPercent(int fan, int percent) = 0;
    virtual GpuResult resetFanToAuto(int fan) = 0;
    virtual GpuResult setCoreClockOffsetMHz(int offsetMHz) = 0;
    virtual GpuResult setMemClockOffsetMHz(int offsetMHz) = 0;
    virtual GpuResult resetClockOffsets() = 0;
    virtual GpuResult setPersistenceMode(bool enabled) = 0;
    virtual GpuResult resetGpuLockedClocks() = 0;
    virtual GpuResult setPerfMode(GpuPerfMode mode) = 0;
};

} // namespace nvwayland
