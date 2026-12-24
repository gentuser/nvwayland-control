#include "core/NvmlBackend.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>

#if HAS_NVML
#include <nvml.h>
#endif

namespace {

std::optional<std::uint64_t> readBar1SizeMB(const std::string& resourcePath) {
    std::ifstream in(resourcePath);
    if (!in)
        return std::nullopt;
    std::string line;
    unsigned int row = 0;
    while (std::getline(in, line)) {
        if (row++ != 1)
            continue;
        std::istringstream tokens(line);
        std::string startToken;
        std::string endToken;
        if (!(tokens >> startToken >> endToken))
            return std::nullopt;
        try {
            std::size_t pos = 0;
            const auto start = std::stoull(startToken, &pos, 16);
            if (pos == 0)
                return std::nullopt;
            pos = 0;
            const auto end = std::stoull(endToken, &pos, 16);
            if (pos == 0 || end <= start)
                return std::nullopt;
            return (end - start + 1) / (1024ULL * 1024ULL);
        } catch (...) {
            return std::nullopt;
        }
    }
    return std::nullopt;
}

std::optional<unsigned int> readSysfsUnsigned(const std::string& path) {
    std::ifstream in(path);
    if (!in)
        return std::nullopt;
    std::string value;
    std::getline(in, value);
    try {
        std::size_t pos = 0;
        const unsigned long parsed = std::stoul(value, &pos);
        if (pos == 0)
            return std::nullopt;
        return static_cast<unsigned int>(parsed);
    } catch (...) {
        return std::nullopt;
    }
}

} // namespace

namespace nvwayland {

#if HAS_NVML
struct NvmlBackend::Impl {
    bool initialized = false;
    nvmlDevice_t device = nullptr;

    Impl() {
        if (nvmlInit_v2() != NVML_SUCCESS)
            return;
        initialized = true;
        if (nvmlDeviceGetHandleByIndex_v2(0, &device) != NVML_SUCCESS)
            device = nullptr;
    }

    ~Impl() {
        if (initialized)
            nvmlShutdown();
    }
};
#endif

NvmlBackend::NvmlBackend()
#if HAS_NVML
    : m_impl(new Impl())
#endif
{
}

NvmlBackend::~NvmlBackend() {
#if HAS_NVML
    delete m_impl;
#endif
}

bool NvmlBackend::ensureInit() {
#if HAS_NVML
    return m_impl && m_impl->initialized && m_impl->device != nullptr;
#else
    return false;
#endif
}

GpuResult NvmlBackend::fail(const char* what, unsigned int result) const {
#if HAS_NVML
    std::string msg(what);
    const bool needsRoot = result == NVML_ERROR_NO_PERMISSION;
    if (needsRoot) {
        msg += ": NVML_ERROR_NO_PERMISSION - root or Polkit privileges required";
    } else {
        const char* s = nvmlErrorString(static_cast<nvmlReturn_t>(result));
        if (s)
            msg += ": ";
        msg += s ? s : "unknown NVML error";
    }
    return {false, msg, needsRoot};
#else
    (void)what;
    (void)result;
    return {false, "NVML not available"};
#endif
}

bool NvmlBackend::isAvailable() const {
#if HAS_NVML
    return m_impl && m_impl->initialized && m_impl->device != nullptr;
#else
    return false;
#endif
}

GpuTelemetry NvmlBackend::readTelemetry() {
    GpuTelemetry t;
#if HAS_NVML
    if (!ensureInit())
        return t;
    auto* dev = m_impl->device;

    char name[256] = {};
    if (nvmlDeviceGetName(dev, name, sizeof(name)) == NVML_SUCCESS)
        t.deviceName = name;

    unsigned int v = 0;
    if (nvmlDeviceGetTemperature(dev, NVML_TEMPERATURE_GPU, &v) == NVML_SUCCESS)
        t.temperatureC = static_cast<int>(v);

    if (nvmlDeviceGetPowerUsage(dev, &v) == NVML_SUCCESS)
        t.powerWatts = v / 1000.0;

    if (nvmlDeviceGetClock(dev, NVML_CLOCK_GRAPHICS, NVML_CLOCK_ID_CURRENT, &v) == NVML_SUCCESS)
        t.coreClockMHz = static_cast<int>(v);
    if (nvmlDeviceGetClock(dev, NVML_CLOCK_MEM, NVML_CLOCK_ID_CURRENT, &v) == NVML_SUCCESS)
        t.memoryClockMHz = static_cast<int>(v);

    nvmlMemory_t mem{};
    if (nvmlDeviceGetMemoryInfo(dev, &mem) == NVML_SUCCESS) {
        t.memoryUsedMB = static_cast<std::uint64_t>(mem.used >> 20);
        t.memoryTotalMB = static_cast<std::uint64_t>(mem.total >> 20);
    }

    unsigned int numFans = 0;
    if (nvmlDeviceGetNumFans(dev, &numFans) == NVML_SUCCESS) {
        t.fanSpeedsPercent.clear();
        for (unsigned int i = 0; i < numFans; ++i) {
            unsigned int speed = 0;
            if (nvmlDeviceGetFanSpeed_v2(dev, i, &speed) == NVML_SUCCESS)
                t.fanSpeedsPercent.push_back(speed);
        }
        if (!t.fanSpeedsPercent.empty())
            t.fanSpeedPercent =
                *std::max_element(t.fanSpeedsPercent.begin(), t.fanSpeedsPercent.end());
    }

    {
        char version[64] = {};
        if (nvmlSystemGetDriverVersion(version, sizeof(version)) == NVML_SUCCESS)
            t.driverVersion = version;
    }
    {
        char version[64] = {};
        if (nvmlDeviceGetVbiosVersion(dev, version, sizeof(version)) == NVML_SUCCESS)
            t.vbiosVersion = version;
    }
    {
        char uuid[NVML_DEVICE_UUID_V2_BUFFER_SIZE] = {};
        if (nvmlDeviceGetUUID(dev, uuid, sizeof(uuid)) == NVML_SUCCESS && uuid[0] != '\0')
            t.uuid = uuid;
    }
    unsigned int cores = 0;
    if (nvmlDeviceGetNumGpuCores(dev, &cores) == NVML_SUCCESS)
        t.cudaCores = cores;
    unsigned int busWidth = 0;
    if (nvmlDeviceGetMemoryBusWidth(dev, &busWidth) == NVML_SUCCESS)
        t.memoryBusWidthBits = busWidth;
    {
        nvmlUtilization_t util{};
        if (nvmlDeviceGetUtilizationRates(dev, &util) == NVML_SUCCESS)
            t.gpuUtilizationPercent = util.gpu;
    }
    {
        unsigned int periodUs = 0;
        if (nvmlDeviceGetEncoderUtilization(dev, &cores, &periodUs) == NVML_SUCCESS)
            t.encoderUtilizationPercent = cores;
        if (nvmlDeviceGetDecoderUtilization(dev, &cores, &periodUs) == NVML_SUCCESS)
            t.decoderUtilizationPercent = cores;
    }
    {
        nvmlPciInfo_t pci{};
        if (nvmlDeviceGetPciInfo(dev, &pci) == NVML_SUCCESS) {
            // Display the raw NVML busId (domain printed with 8 digits, e.g. "00000000:07:00.0").
            if (pci.busId[0] != '\0')
                t.pciBusId = pci.busId;
            // pciDeviceId packs 16-bit device id high, 16-bit vendor id low.
            if (pci.pciDeviceId != 0) {
                t.pciVendorId = pci.pciDeviceId & 0xFFFFu;
                t.pciDeviceId = (pci.pciDeviceId >> 16) & 0xFFFFu;
            }
            // sysfs uses the legacy 4-digit domain format (e.g. "0000:07:00.0"),
            // so build the lookup path from the numeric fields instead.
            char sysfsBusId[16];
            std::snprintf(sysfsBusId, sizeof(sysfsBusId), "%04X:%02X:%02X.0", pci.domain, pci.bus,
                          pci.device);
            t.irq = readSysfsUnsigned(std::string("/sys/bus/pci/devices/") + sysfsBusId + "/irq");
            t.bar1SizeMB =
                readBar1SizeMB(std::string("/sys/bus/pci/devices/") + sysfsBusId + "/resource");
            if (t.bar1SizeMB)
                t.resizableBarEnabled = (*t.bar1SizeMB > 256);
        }
    }

    unsigned int gen = 0;
    if (nvmlDeviceGetCurrPcieLinkGeneration(dev, &gen) == NVML_SUCCESS) {
        t.pcieGen = static_cast<int>(gen);
        static constexpr double kLinkSpeedGTs[] = {0.0, 2.5, 5.0, 8.0, 16.0, 32.0};
        if (gen >= 1 && gen <= 5)
            t.pcieLinkSpeedGTs = kLinkSpeedGTs[gen];
    }
    unsigned int width = 0;
    if (nvmlDeviceGetCurrPcieLinkWidth(dev, &width) == NVML_SUCCESS)
        t.pcieWidth = static_cast<int>(width);
    unsigned int maxGen = 0;
    if (nvmlDeviceGetMaxPcieLinkGeneration(dev, &maxGen) == NVML_SUCCESS)
        t.maxPcieGen = maxGen;
    unsigned int maxWidth = 0;
    if (nvmlDeviceGetMaxPcieLinkWidth(dev, &maxWidth) == NVML_SUCCESS)
        t.maxPcieLinkWidth = maxWidth;
    {
        unsigned int txKBps = 0;
        if (nvmlDeviceGetPcieThroughput(dev, NVML_PCIE_UTIL_TX_BYTES, &txKBps) == NVML_SUCCESS)
            t.pcieTxKBps = static_cast<double>(txKBps);
        unsigned int rxKBps = 0;
        if (nvmlDeviceGetPcieThroughput(dev, NVML_PCIE_UTIL_RX_BYTES, &rxKBps) == NVML_SUCCESS)
            t.pcieRxKBps = static_cast<double>(rxKBps);
    }

    nvmlEnableState_t persistence = NVML_FEATURE_DISABLED;
    if (nvmlDeviceGetPersistenceMode(dev, &persistence) == NVML_SUCCESS)
        t.persistenceMode = (persistence == NVML_FEATURE_ENABLED);

    t.valid = true;
#endif
    return t;
}

GpuCapabilities NvmlBackend::capabilities() {
    GpuCapabilities caps;
#if HAS_NVML
    if (!ensureInit())
        return caps;
    auto* dev = m_impl->device;

    int mn = 0, mx = 0, cur = 0;
    if (nvmlDeviceGetGpcClkMinMaxVfOffset(dev, &mn, &mx) == NVML_SUCCESS) {
        caps.coreOffset.supported = true;
        caps.coreOffset.minMHz = mn;
        caps.coreOffset.maxMHz = mx;
    }
    if (nvmlDeviceGetGpcClkVfOffset(dev, &cur) == NVML_SUCCESS) {
        caps.coreOffset.currentMHz = cur;
        caps.coreOffset.currentMHzValid = true;
    }
    if (nvmlDeviceGetMemClkMinMaxVfOffset(dev, &mn, &mx) == NVML_SUCCESS) {
        caps.memoryOffset.supported = true;
        caps.memoryOffset.minMHz = mn;
        caps.memoryOffset.maxMHz = mx;
    }
    if (nvmlDeviceGetMemClkVfOffset(dev, &cur) == NVML_SUCCESS) {
        caps.memoryOffset.currentMHz = cur;
        caps.memoryOffset.currentMHzValid = true;
    }

    unsigned int lo = 0, hi = 0, limit = 0;
    if (nvmlDeviceGetPowerManagementLimitConstraints(dev, &lo, &hi) == NVML_SUCCESS) {
        caps.powerLimit.supported = true;
        caps.powerLimit.minWatts = lo / 1000.0;
        caps.powerLimit.maxWatts = hi / 1000.0;
    }
    if (nvmlDeviceGetPowerManagementLimit(dev, &limit) == NVML_SUCCESS)
        caps.powerLimit.currentWatts = limit / 1000.0;

    unsigned int fans = 0;
    if (nvmlDeviceGetNumFans(dev, &fans) == NVML_SUCCESS) {
        caps.fanCount = fans;
        caps.fanControlSupported = fans > 0;
    }
#endif
    return caps;
}

GpuResult NvmlBackend::setPowerLimitWatts(double watts) {
#if HAS_NVML
    if (!ensureInit())
        return {false, "NVML not initialised"};
    auto range = capabilities().powerLimit;
    if (!range.supported)
        return {false, "power limit not supported"};
    const double clamped = std::clamp(watts, range.minWatts, range.maxWatts);
    nvmlPowerValue_v2_t pv{};
    pv.version = nvmlPowerValue_v2;
    pv.powerScope = NVML_POWER_SCOPE_GPU;
    pv.powerValueMw = static_cast<unsigned int>(clamped * 1000.0);
    const auto res = nvmlDeviceSetPowerManagementLimit_v2(m_impl->device, &pv);
    if (res != NVML_SUCCESS)
        return fail("setPowerLimitWatts", static_cast<unsigned int>(res));
    return {true, ""};
#else
    (void)watts;
    return {false, "NVML not available"};
#endif
}

GpuResult NvmlBackend::setFanSpeedPercent(int fan, int percent) {
#if HAS_NVML
    if (!ensureInit())
        return {false, "NVML not initialised"};
    (void)fan; // apply to all fans
    auto caps = capabilities();
    if (!caps.fanControlSupported || caps.fanCount == 0)
        return {false, "fan not available"};
    const auto clamped = std::clamp(percent, 0, 100);
    for (unsigned int i = 0; i < caps.fanCount; ++i) {
        auto res = nvmlDeviceSetFanControlPolicy(m_impl->device, i, NVML_FAN_POLICY_MANUAL);
        if (res != NVML_SUCCESS)
            return fail("setFanControlPolicy", static_cast<unsigned int>(res));
        res = nvmlDeviceSetFanSpeed_v2(m_impl->device, i, static_cast<unsigned int>(clamped));
        if (res != NVML_SUCCESS)
            return fail("setFanSpeedPercent", static_cast<unsigned int>(res));
    }
    return {true, ""};
#else
    (void)fan;
    (void)percent;
    return {false, "NVML not available"};
#endif
}

GpuResult NvmlBackend::resetFanToAuto(int fan) {
#if HAS_NVML
    if (!ensureInit())
        return {false, "NVML not initialised"};
    (void)fan; // reset all fans
    auto caps = capabilities();
    if (!caps.fanControlSupported || caps.fanCount == 0)
        return {false, "fan not available"};
#if defined(NVML_FAN_POLICY_TEMPERATURE_CONTROLS)
    const unsigned int autoPolicy = NVML_FAN_POLICY_TEMPERATURE_CONTROLS;
#elif defined(NVML_FAN_POLICY_TEMPERATURE_CONTINOUS_SW)
    const unsigned int autoPolicy = NVML_FAN_POLICY_TEMPERATURE_CONTINOUS_SW;
#else
    const unsigned int autoPolicy = 0;
#endif
    for (unsigned int i = 0; i < caps.fanCount; ++i) {
        const auto res = nvmlDeviceSetFanControlPolicy(m_impl->device, i, autoPolicy);
        if (res != NVML_SUCCESS)
            return fail("resetFanToAuto", static_cast<unsigned int>(res));
    }
    return {true, ""};
#else
    (void)fan;
    return {false, "NVML not available"};
#endif
}

GpuResult NvmlBackend::setCoreClockOffsetMHz(int offsetMHz) {
#if HAS_NVML
    if (!ensureInit())
        return {false, "NVML not initialised"};
    auto range = capabilities().coreOffset;
    if (!range.supported)
        return {false, "core clock offset not supported"};
    const auto clamped = std::clamp(offsetMHz, range.minMHz, range.maxMHz);
    const auto res = nvmlDeviceSetGpcClkVfOffset(m_impl->device, clamped);
    if (res != NVML_SUCCESS)
        return fail("setCoreClockOffsetMHz", static_cast<unsigned int>(res));
    return {true, ""};
#else
    (void)offsetMHz;
    return {false, "NVML not available"};
#endif
}

GpuResult NvmlBackend::setMemClockOffsetMHz(int offsetMHz) {
#if HAS_NVML
    if (!ensureInit())
        return {false, "NVML not initialised"};
    auto range = capabilities().memoryOffset;
    if (!range.supported)
        return {false, "memory clock offset not supported"};
    const auto clamped = std::clamp(offsetMHz, range.minMHz, range.maxMHz);
    const auto res = nvmlDeviceSetMemClkVfOffset(m_impl->device, clamped);
    if (res != NVML_SUCCESS)
        return fail("setMemClockOffsetMHz", static_cast<unsigned int>(res));
    return {true, ""};
#else
    (void)offsetMHz;
    return {false, "NVML not available"};
#endif
}

GpuResult NvmlBackend::resetClockOffsets() {
#if HAS_NVML
    if (!ensureInit())
        return {false, "NVML not initialised"};
    auto core = setCoreClockOffsetMHz(0);
    auto mem = setMemClockOffsetMHz(0);
    if (!core.ok)
        return core;
    if (!mem.ok)
        return mem;
    return {true, ""};
#else
    return {false, "NVML not available"};
#endif
}

GpuResult NvmlBackend::setPersistenceMode(bool enabled) {
#if HAS_NVML
    if (!ensureInit())
        return {false, "NVML not initialised"};
    const auto res = nvmlDeviceSetPersistenceMode(
        m_impl->device,
        enabled ? NVML_FEATURE_ENABLED : NVML_FEATURE_DISABLED);
    if (res != NVML_SUCCESS)
        return fail("setPersistenceMode", static_cast<unsigned int>(res));
    return {true, ""};
#else
    (void)enabled;
    return {false, "NVML not available"};
#endif
}

GpuResult NvmlBackend::resetGpuLockedClocks() {
#if HAS_NVML
    if (!ensureInit())
        return {false, "NVML not initialised"};
    const auto res = nvmlDeviceResetGpuLockedClocks(m_impl->device);
    if (res != NVML_SUCCESS)
        return fail("resetGpuLockedClocks", static_cast<unsigned int>(res));
    return {true, ""};
#else
    return {false, "NVML not available"};
#endif
}

GpuResult NvmlBackend::setPerfMode(GpuPerfMode mode) {
#if HAS_NVML
    if (!ensureInit())
        return {false, "NVML not initialised"};
    switch (mode) {
    case GpuPerfMode::Adaptive: {
        const auto gpuRes = nvmlDeviceResetGpuLockedClocks(m_impl->device);
        if (gpuRes != NVML_SUCCESS)
            return fail("setPerfMode(Adaptive) gpu", static_cast<unsigned int>(gpuRes));
        const auto memRes = nvmlDeviceResetMemoryLockedClocks(m_impl->device);
        if (memRes != NVML_SUCCESS)
            return fail("setPerfMode(Adaptive) memory", static_cast<unsigned int>(memRes));
        return {true, ""};
    }
    case GpuPerfMode::PowerSaving: {
        const auto res = nvmlDeviceSetGpuLockedClocks(m_impl->device, 210, 600);
        if (res == NVML_ERROR_NOT_SUPPORTED || res == NVML_ERROR_INVALID_ARGUMENT)
            return {false, "Power Saving mode not supported on this GPU"};
        if (res != NVML_SUCCESS)
            return fail("setPerfMode(PowerSaving)", static_cast<unsigned int>(res));
        return {true, ""};
    }
    case GpuPerfMode::MaxPerformance: {
        unsigned int maxClk = 0;
        const auto queryRes = nvmlDeviceGetMaxClockInfo(m_impl->device, NVML_CLOCK_GRAPHICS, &maxClk);
        if (queryRes != NVML_SUCCESS)
            return fail("setPerfMode(MaxPerformance) query", static_cast<unsigned int>(queryRes));
        if (maxClk == 0)
            return {false, "Maximum GPU clock unavailable"};
        const auto minClk = static_cast<unsigned int>(maxClk * 0.8);
        const auto res = nvmlDeviceSetGpuLockedClocks(m_impl->device, minClk, maxClk);
        if (res != NVML_SUCCESS)
            return fail("setPerfMode(MaxPerformance)", static_cast<unsigned int>(res));
        return {true, ""};
    }
    }
    return {false, "Unknown performance mode"};
#else
    (void)mode;
    return {false, "NVML not available"};
#endif
}

} // namespace nvwayland
