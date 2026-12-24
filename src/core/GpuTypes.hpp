#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace nvwayland {

enum class GpuPerfMode {
    Adaptive,
    PowerSaving,
    MaxPerformance
};

struct ClockOffsetRange {
    bool supported = false;
    int minMHz = 0;
    int maxMHz = 0;
    int currentMHz = 0;
    // True only when currentMHz was read from the device on the last
    // capabilities() call. A real offset of 0 is indistinguishable from a
    // failed read without this flag, so callers must not overwrite UI state
    // with currentMHz when it is false.
    bool currentMHzValid = false;
};

struct GpuTelemetry {
    std::string deviceName;
    int temperatureC = 0;
    double powerWatts = 0.0;
    int coreClockMHz = 0;
    int memoryClockMHz = 0;
    std::uint64_t memoryUsedMB = 0;
    std::uint64_t memoryTotalMB = 0;
    std::vector<std::uint32_t> fanSpeedsPercent; // one entry per fan, 0..100
    std::uint32_t fanSpeedPercent = 0; // max of fanSpeedsPercent, 0..100; 0 if unknown
    std::string driverVersion;
    std::string vbiosVersion;
    std::optional<std::string> uuid; // empty when NVML cannot report it
    std::optional<unsigned int> cudaCores; // empty when unsupported
    std::optional<unsigned int> memoryBusWidthBits; // empty when unsupported
    std::optional<unsigned int> gpuUtilizationPercent; // empty when unsupported
    std::optional<unsigned int> encoderUtilizationPercent; // empty when unsupported
    std::optional<unsigned int> decoderUtilizationPercent; // empty when unsupported
    std::optional<unsigned int> irq; // empty when sysfs irq unreadable
    std::string pciBusId; // e.g. "0000:01:00.0"; empty when unknown
    std::optional<unsigned int> pciVendorId; // 16-bit vendor id; empty when unknown
    std::optional<unsigned int> pciDeviceId; // 16-bit device id; empty when unknown
    int pcieGen = 0;
    int pcieWidth = 0;
    std::optional<unsigned int> maxPcieGen; // empty when unsupported
    std::optional<unsigned int> maxPcieLinkWidth; // empty when unsupported
    std::optional<double> pcieLinkSpeedGTs; // current link speed in GT/s
    std::optional<double> pcieTxKBps; // empty when unsupported
    std::optional<double> pcieRxKBps; // empty when unsupported
    std::optional<std::uint64_t> bar1SizeMB; // BAR1 size in MB; empty when unreadable
    std::optional<bool> resizableBarEnabled; // empty when bar1SizeMB unreadable
    bool persistenceMode = false;
    bool valid = false;
};

struct PowerRange {
    bool supported = false;
    double minWatts = 0.0;
    double maxWatts = 0.0;
    double currentWatts = 0.0;
};

struct GpuCapabilities {
    ClockOffsetRange coreOffset;
    ClockOffsetRange memoryOffset;
    PowerRange powerLimit;
    bool fanControlSupported = false;
    std::uint32_t fanCount = 0;
};

struct GpuResult {
    bool ok = false;
    std::string errorMessage;
    // True when the operation failed with NVML_ERROR_NO_PERMISSION and may
    // succeed when retried with root/Polkit privileges.
    bool needsRoot = false;
};

struct FanCurvePoint {
    int tempC = 0;
    int fanPercent = 0;
};

// Sorted by increasing tempC.
using FanCurve = std::vector<FanCurvePoint>;

inline FanCurve fanCurveQuiet() {
    return {{30, 30}, {50, 35}, {65, 50}, {80, 70}, {85, 85}};
}
inline FanCurve fanCurveBalanced() {
    return {{30, 35}, {50, 45}, {65, 60}, {80, 80}, {85, 95}};
}
inline FanCurve fanCurveAggressive() {
    return {{30, 40}, {50, 60}, {65, 80}, {80, 95}, {85, 100}};
}

// Linearly interpolate fan percent for tempC; clamp outside the curve range.
// Empty curve -> 0; single point -> that point's fan percent.
inline int evaluateFanCurve(const FanCurve& curve, int tempC) {
    if (curve.empty()) {
        return 0;
    }
    if (curve.size() == 1 || tempC <= curve.front().tempC) {
        return curve.front().fanPercent;
    }
    if (tempC >= curve.back().tempC) {
        return curve.back().fanPercent;
    }
    for (std::size_t i = 1; i < curve.size(); ++i) {
        if (tempC <= curve[i].tempC) {
            const auto& lo = curve[i - 1];
            const auto& hi = curve[i];
            if (hi.tempC == lo.tempC) {
                return hi.fanPercent;
            }
            const double t = static_cast<double>(tempC - lo.tempC) / static_cast<double>(hi.tempC - lo.tempC);
            return static_cast<int>(lo.fanPercent + t * static_cast<double>(hi.fanPercent - lo.fanPercent) + 0.5);
        }
    }
    return curve.back().fanPercent;
}

} // namespace nvwayland
