#pragma once

#include "core/IGpuBackend.hpp"

namespace nvwayland {

// NVML backend for NVIDIA GPUs. Initialises NVML (nvmlInit_v2) on
// construction and shuts it down (nvmlShutdown) on destruction.
// When HAS_NVML is 0, every operation fails gracefully.
class NvmlBackend : public IGpuBackend {
public:
    NvmlBackend();
    ~NvmlBackend() override;

    NvmlBackend(const NvmlBackend&) = delete;
    NvmlBackend& operator=(const NvmlBackend&) = delete;

    bool isAvailable() const override;
    GpuTelemetry readTelemetry() override;
    GpuCapabilities capabilities() override;

    GpuResult setPowerLimitWatts(double watts) override;
    GpuResult setFanSpeedPercent(int fan, int percent) override;
    GpuResult resetFanToAuto(int fan) override;
    GpuResult setCoreClockOffsetMHz(int offsetMHz) override;
    GpuResult setMemClockOffsetMHz(int offsetMHz) override;
    GpuResult resetClockOffsets() override;
    GpuResult setPersistenceMode(bool enabled) override;
    GpuResult resetGpuLockedClocks() override;
    GpuResult setPerfMode(GpuPerfMode mode) override;

private:
    bool ensureInit();
    GpuResult fail(const char* what, unsigned int result) const;

#ifdef HAS_NVML
    // NVML handle guarded by HAS_NVML; see .cpp for implementation details.
    struct Impl;
    Impl* m_impl = nullptr;
#else
    bool m_available = false;
#endif
};

} // namespace nvwayland
