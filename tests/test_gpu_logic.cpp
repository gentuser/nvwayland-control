#include "core/GpuTypes.hpp"
#include "core/IGpuBackend.hpp"
#include "core/KdeColorService.hpp"
#include "core/KdeDisplayBackend.hpp"
#include "core/NvmlBackend.hpp"

#include <QtTest/QtTest>

#include <QFile>
#include <QJsonDocument>
#include <QSettings>
#include <QTemporaryDir>

#include <algorithm>

// Mock IGpuBackend that records the last applied values and clamps inputs to
// capabilities(), mirroring the contract real backends must follow.
class MockGpuBackend : public nvwayland::IGpuBackend {
public:
    bool available = true;
    nvwayland::GpuCapabilities caps;
    nvwayland::GpuTelemetry telemetry;

    double appliedPowerWatts = -1.0;
    int appliedFanPercent = -1;
    int appliedFanIndex = -1;
    bool fanResetToAuto = false;
    int appliedCoreOffsetMHz = 0;
    int appliedMemOffsetMHz = 0;
    bool offsetsReset = false;

    bool isAvailable() const override { return available; }
    nvwayland::GpuTelemetry readTelemetry() override { return telemetry; }
    nvwayland::GpuCapabilities capabilities() override { return caps; }

    nvwayland::GpuResult setPowerLimitWatts(double watts) override {
        if (!caps.powerLimit.supported)
            return {false, "power limit not supported"};
        appliedPowerWatts = std::clamp(watts, caps.powerLimit.minWatts, caps.powerLimit.maxWatts);
        return {true, ""};
    }

    nvwayland::GpuResult setFanSpeedPercent(int fan, int percent) override {
        if (!caps.fanControlSupported || fan < 0 ||
            static_cast<std::uint32_t>(fan) >= caps.fanCount)
            return {false, "fan not available"};
        appliedFanIndex = fan;
        appliedFanPercent = std::clamp(percent, 0, 100);
        return {true, ""};
    }

    nvwayland::GpuResult resetFanToAuto(int fan) override {
        if (!caps.fanControlSupported)
            return {false, "fan control not supported"};
        appliedFanIndex = fan;
        fanResetToAuto = true;
        return {true, ""};
    }

    nvwayland::GpuResult setCoreClockOffsetMHz(int offsetMHz) override {
        if (!caps.coreOffset.supported)
            return {false, "core clock offset not supported"};
        appliedCoreOffsetMHz = std::clamp(offsetMHz, caps.coreOffset.minMHz, caps.coreOffset.maxMHz);
        caps.coreOffset.currentMHz = appliedCoreOffsetMHz;
        caps.coreOffset.currentMHzValid = true;
        return {true, ""};
    }

    nvwayland::GpuResult setMemClockOffsetMHz(int offsetMHz) override {
        if (!caps.memoryOffset.supported)
            return {false, "memory clock offset not supported"};
        appliedMemOffsetMHz = std::clamp(offsetMHz, caps.memoryOffset.minMHz, caps.memoryOffset.maxMHz);
        caps.memoryOffset.currentMHz = appliedMemOffsetMHz;
        caps.memoryOffset.currentMHzValid = true;
        return {true, ""};
    }

    nvwayland::GpuResult resetClockOffsets() override {
        appliedCoreOffsetMHz = 0;
        appliedMemOffsetMHz = 0;
        caps.coreOffset.currentMHz = 0;
        caps.coreOffset.currentMHzValid = true;
        caps.memoryOffset.currentMHz = 0;
        caps.memoryOffset.currentMHzValid = true;
        offsetsReset = true;
        return {true, ""};
    }

    bool persistenceMode = false;
    bool lockedClocksReset = false;

    nvwayland::GpuResult setPersistenceMode(bool enabled) override {
        persistenceMode = enabled;
        return {true, ""};
    }

    nvwayland::GpuResult resetGpuLockedClocks() override {
        lockedClocksReset = true;
        return {true, ""};
    }

    nvwayland::GpuPerfMode appliedPerfMode = nvwayland::GpuPerfMode::Adaptive;

    nvwayland::GpuResult setPerfMode(nvwayland::GpuPerfMode mode) override {
        appliedPerfMode = mode;
        return {true, ""};
    }
};

class TestGpuLogic : public QObject {
    Q_OBJECT
private:
    MockGpuBackend makeBackend() {
        MockGpuBackend b;
        b.caps.powerLimit = {true, 50.0, 350.0, 320.0};
        b.caps.coreOffset = {true, -500, 250, 0, true};
        b.caps.memoryOffset = {true, -1000, 1000, 0, true};
        b.caps.fanControlSupported = true;
        b.caps.fanCount = 2;
        b.telemetry.deviceName = "NVIDIA GeForce RTX 3090";
        b.telemetry.temperatureC = 62;
        b.telemetry.powerWatts = 285.0;
        b.telemetry.coreClockMHz = 1785;
        b.telemetry.memoryClockMHz = 12193;
        b.telemetry.memoryUsedMB = 10240;
        b.telemetry.memoryTotalMB = 24576;
        b.telemetry.fanSpeedPercent = 45;
        b.telemetry.driverVersion = "620.73.04";
        b.telemetry.vbiosVersion = "94.04.2E.00.03";
        b.telemetry.uuid = "GPU-9e4c2a10-3f1d-4b7e-8a02-1c5d6e7f8091";
        b.telemetry.cudaCores = 10496;
        b.telemetry.memoryBusWidthBits = 384;
        b.telemetry.gpuUtilizationPercent = 73;
        b.telemetry.encoderUtilizationPercent = 12;
        b.telemetry.decoderUtilizationPercent = 34;
        b.telemetry.irq = 25;
        b.telemetry.pciBusId = "0000:01:00.0";
        b.telemetry.pciVendorId = 0x10de;
        b.telemetry.pciDeviceId = 0x2204;
        b.telemetry.pcieGen = 4;
        b.telemetry.pcieWidth = 16;
        b.telemetry.maxPcieGen = 4;
        b.telemetry.maxPcieLinkWidth = 16;
        b.telemetry.pcieLinkSpeedGTs = 16.0;
        b.telemetry.pcieTxKBps = 830.0;
        b.telemetry.pcieRxKBps = 907519.0;
        b.telemetry.persistenceMode = true;
        b.telemetry.valid = true;
        return b;
    }

private Q_SLOTS:
    void defaultClockOffsetRangeIsUnsupported();
    void powerLimitIsClampedToRange();
    void fanPercentIsClampedTo0to100();
    void fanIndexOutOfRangeIsRejected();
    void evaluateFanCurveClampsBelowAndAboveRange();
    void evaluateFanCurveInterpolatesLinearly();
    void evaluateFanCurveHandlesEmptySingleAndDuplicateTemps();
    void fanCurvePresetsAreMonotonicAndInRange();
    void clockOffsetsAreClamped();
    void clockOffsetsTrackCurrentValues();
    void unsupportedCapabilitiesAreRejected();
    void telemetryIsPassedThrough();
    void resetsClearState();
    void persistenceModeAndLockedClocksRecorded();
    void telemetryPassesThroughNewIdentityFields();
    void telemetryDefaultsToUnavailableHardwareFields();
    void nvmlBackendConstructsSafely();
    void parseKScreenJsonReadsOutputs();
    void parseKScreenJsonHandlesEmptyAndInvalid();
    void vrrPolicyArgConstruction();
    void parseKScreenJsonReadsExtendedDisplayFields();
    void parseKScreenJsonReadsExtendedDisplayFieldsFallbacks();
    void parseKScreenJsonVrrSupportedDefaultsTrueAndHonorsFalse();
    void displayArgConstruction();
    void rotationBitmaskParsing();
    void kdeColorServiceConstantsAndExplanation();
    void nightLightConfigRoundTripsThroughFile();
    void nightLightConfigPreservesUnrelatedKeys();
    void nightLightConfigReadDefaultsAndClamps();
    void nightLightConfigWriteClampsTemps();
};

void TestGpuLogic::defaultClockOffsetRangeIsUnsupported() {
    const nvwayland::ClockOffsetRange r;
    QVERIFY(!r.supported);
    QCOMPARE(r.minMHz, 0);
    QCOMPARE(r.maxMHz, 0);
    QCOMPARE(r.currentMHz, 0);
    QVERIFY(!r.currentMHzValid);
}

void TestGpuLogic::powerLimitIsClampedToRange() {
    MockGpuBackend b = makeBackend();
    QVERIFY(b.setPowerLimitWatts(1000.0).ok);
    QCOMPARE(b.appliedPowerWatts, 350.0);
    QVERIFY(b.setPowerLimitWatts(10.0).ok);
    QCOMPARE(b.appliedPowerWatts, 50.0);
    QVERIFY(b.setPowerLimitWatts(250.0).ok);
    QCOMPARE(b.appliedPowerWatts, 250.0);
}

void TestGpuLogic::fanPercentIsClampedTo0to100() {
    MockGpuBackend b = makeBackend();
    QVERIFY(b.setFanSpeedPercent(0, 250).ok);
    QCOMPARE(b.appliedFanPercent, 100);
    QVERIFY(b.setFanSpeedPercent(1, -5).ok);
    QCOMPARE(b.appliedFanPercent, 0);
    QCOMPARE(b.appliedFanIndex, 1);
}

void TestGpuLogic::fanIndexOutOfRangeIsRejected() {
    MockGpuBackend b = makeBackend();
    QVERIFY(!b.setFanSpeedPercent(2, 50).ok);
    QVERIFY(!b.setFanSpeedPercent(-1, 50).ok);
}

void TestGpuLogic::evaluateFanCurveClampsBelowAndAboveRange() {
    const nvwayland::FanCurve curve = nvwayland::fanCurveBalanced();
    QCOMPARE(nvwayland::evaluateFanCurve(curve, 0), 35);
    QCOMPARE(nvwayland::evaluateFanCurve(curve, 29), 35);
    QCOMPARE(nvwayland::evaluateFanCurve(curve, 30), 35);
    QCOMPARE(nvwayland::evaluateFanCurve(curve, 85), 95);
    QCOMPARE(nvwayland::evaluateFanCurve(curve, 86), 95);
    QCOMPARE(nvwayland::evaluateFanCurve(curve, 200), 95);
}

void TestGpuLogic::evaluateFanCurveInterpolatesLinearly() {
    const nvwayland::FanCurve curve = nvwayland::fanCurveBalanced();
    QCOMPARE(nvwayland::evaluateFanCurve(curve, 40), 40); // halfway 30->50: 35..45
    QCOMPARE(nvwayland::evaluateFanCurve(curve, 50), 45);
    QCOMPARE(nvwayland::evaluateFanCurve(curve, 65), 60);
    QCOMPARE(nvwayland::evaluateFanCurve(curve, 72), 69); // 60 + (7/15)*20 = 69.33 -> 69
}

void TestGpuLogic::evaluateFanCurveHandlesEmptySingleAndDuplicateTemps() {
    const nvwayland::FanCurve empty;
    QCOMPARE(nvwayland::evaluateFanCurve(empty, 50), 0);
    const nvwayland::FanCurve single = {{50, 42}};
    QCOMPARE(nvwayland::evaluateFanCurve(single, 0), 42);
    QCOMPARE(nvwayland::evaluateFanCurve(single, 100), 42);
    const nvwayland::FanCurve dup = {{50, 30}, {50, 70}, {80, 90}};
    QCOMPARE(nvwayland::evaluateFanCurve(dup, 50), 30);
    QCOMPARE(nvwayland::evaluateFanCurve(dup, 65), 80); // 70 + 0.5*20
    QCOMPARE(nvwayland::evaluateFanCurve(dup, 81), 90);
}

void TestGpuLogic::fanCurvePresetsAreMonotonicAndInRange() {
    for (const nvwayland::FanCurve& curve :
         {nvwayland::fanCurveQuiet(), nvwayland::fanCurveBalanced(), nvwayland::fanCurveAggressive()}) {
        QVERIFY(curve.size() >= 2);
        for (std::size_t i = 0; i < curve.size(); ++i) {
            QVERIFY(curve[i].tempC >= 20 && curve[i].tempC <= 100);
            QVERIFY(curve[i].fanPercent >= 0 && curve[i].fanPercent <= 100);
            if (i > 0) {
                QVERIFY(curve[i].tempC > curve[i - 1].tempC);
                QVERIFY(curve[i].fanPercent >= curve[i - 1].fanPercent);
            }
        }
    }
}

void TestGpuLogic::clockOffsetsAreClamped() {
    MockGpuBackend b = makeBackend();
    QVERIFY(b.setCoreClockOffsetMHz(999).ok);
    QCOMPARE(b.appliedCoreOffsetMHz, 250);
    QVERIFY(b.setCoreClockOffsetMHz(-999).ok);
    QCOMPARE(b.appliedCoreOffsetMHz, -500);
    QVERIFY(b.setMemClockOffsetMHz(9999).ok);
    QCOMPARE(b.appliedMemOffsetMHz, 1000);
}

void TestGpuLogic::clockOffsetsTrackCurrentValues() {
    MockGpuBackend b = makeBackend();
    QVERIFY(b.capabilities().coreOffset.currentMHzValid);
    QVERIFY(b.capabilities().memoryOffset.currentMHzValid);

    QVERIFY(b.setCoreClockOffsetMHz(999).ok);
    QCOMPARE(b.capabilities().coreOffset.currentMHz, 250);
    QVERIFY(b.capabilities().coreOffset.currentMHzValid);

    QVERIFY(b.setCoreClockOffsetMHz(-120).ok);
    QCOMPARE(b.capabilities().coreOffset.currentMHz, -120);

    QVERIFY(b.setMemClockOffsetMHz(-300).ok);
    QCOMPARE(b.capabilities().memoryOffset.currentMHz, -300);
    QVERIFY(b.capabilities().memoryOffset.currentMHzValid);

    QVERIFY(b.resetClockOffsets().ok);
    QCOMPARE(b.capabilities().coreOffset.currentMHz, 0);
    QCOMPARE(b.capabilities().memoryOffset.currentMHz, 0);
    QVERIFY(b.capabilities().coreOffset.currentMHzValid);
    QVERIFY(b.capabilities().memoryOffset.currentMHzValid);
}

void TestGpuLogic::unsupportedCapabilitiesAreRejected() {
    MockGpuBackend b = makeBackend();
    b.caps.powerLimit.supported = false;
    b.caps.coreOffset.supported = false;
    b.caps.memoryOffset.supported = false;
    b.caps.fanControlSupported = false;
    QVERIFY(!b.setPowerLimitWatts(200.0).ok);
    QVERIFY(!b.setCoreClockOffsetMHz(100).ok);
    QVERIFY(!b.setMemClockOffsetMHz(100).ok);
    QVERIFY(!b.setFanSpeedPercent(0, 50).ok);
    QVERIFY(!b.resetFanToAuto(0).ok);
}

void TestGpuLogic::telemetryIsPassedThrough() {
    MockGpuBackend b = makeBackend();
    const auto t = b.readTelemetry();
    QVERIFY(t.valid);
    QCOMPARE(t.temperatureC, 62);
    QCOMPARE(t.powerWatts, 285.0);
    QCOMPARE(t.memoryUsedMB, std::uint64_t{10240});
}

void TestGpuLogic::resetsClearState() {
    MockGpuBackend b = makeBackend();
    b.setCoreClockOffsetMHz(100);
    b.setMemClockOffsetMHz(500);
    QVERIFY(b.resetClockOffsets().ok);
    QCOMPARE(b.appliedCoreOffsetMHz, 0);
    QCOMPARE(b.appliedMemOffsetMHz, 0);
    QVERIFY(b.offsetsReset);
    QVERIFY(b.resetFanToAuto(0).ok);
    QVERIFY(b.fanResetToAuto);
}

void TestGpuLogic::persistenceModeAndLockedClocksRecorded() {
    MockGpuBackend b = makeBackend();
    QVERIFY(b.setPersistenceMode(true).ok);
    QVERIFY(b.persistenceMode);
    QVERIFY(b.setPersistenceMode(false).ok);
    QVERIFY(!b.persistenceMode);
    QVERIFY(b.resetGpuLockedClocks().ok);
    QVERIFY(b.lockedClocksReset);
}

void TestGpuLogic::telemetryPassesThroughNewIdentityFields() {
    MockGpuBackend b = makeBackend();
    const auto t = b.readTelemetry();
    QCOMPARE(t.driverVersion, std::string{"620.73.04"});
    QCOMPARE(t.vbiosVersion, std::string{"94.04.2E.00.03"});
    QCOMPARE(t.uuid, std::optional<std::string>{"GPU-9e4c2a10-3f1d-4b7e-8a02-1c5d6e7f8091"});
    QCOMPARE(t.cudaCores, std::optional<unsigned int>{10496});
    QCOMPARE(t.memoryBusWidthBits, std::optional<unsigned int>{384});
    QCOMPARE(t.gpuUtilizationPercent, std::optional<unsigned int>{73});
    QCOMPARE(t.encoderUtilizationPercent, std::optional<unsigned int>{12});
    QCOMPARE(t.decoderUtilizationPercent, std::optional<unsigned int>{34});
    QCOMPARE(t.irq, std::optional<unsigned int>{25});
    QCOMPARE(t.pciBusId, std::string{"0000:01:00.0"});
    QCOMPARE(t.pciVendorId, std::optional<unsigned int>{0x10de});
    QCOMPARE(t.pciDeviceId, std::optional<unsigned int>{0x2204});
    QCOMPARE(t.pcieGen, 4);
    QCOMPARE(t.pcieWidth, 16);
    QCOMPARE(t.maxPcieGen, std::optional<unsigned int>{4});
    QCOMPARE(t.maxPcieLinkWidth, std::optional<unsigned int>{16});
    QCOMPARE(t.pcieLinkSpeedGTs, std::optional<double>{16.0});
    QCOMPARE(t.pcieTxKBps, std::optional<double>{830.0});
    QCOMPARE(t.pcieRxKBps, std::optional<double>{907519.0});
    QVERIFY(t.persistenceMode);
}

void TestGpuLogic::telemetryDefaultsToUnavailableHardwareFields() {
    nvwayland::GpuTelemetry t;
    QVERIFY(!t.uuid.has_value());
    QVERIFY(!t.cudaCores.has_value());
    QVERIFY(!t.memoryBusWidthBits.has_value());
    QVERIFY(!t.gpuUtilizationPercent.has_value());
    QVERIFY(!t.encoderUtilizationPercent.has_value());
    QVERIFY(!t.decoderUtilizationPercent.has_value());
    QVERIFY(!t.irq.has_value());
    QVERIFY(t.pciBusId.empty());
    QVERIFY(!t.pciVendorId.has_value());
    QVERIFY(!t.pciDeviceId.has_value());
    QVERIFY(!t.maxPcieGen.has_value());
    QVERIFY(!t.maxPcieLinkWidth.has_value());
    QVERIFY(!t.pcieLinkSpeedGTs.has_value());
    QVERIFY(!t.pcieTxKBps.has_value());
    QVERIFY(!t.pcieRxKBps.has_value());
    QVERIFY(!t.persistenceMode);
}

void TestGpuLogic::nvmlBackendConstructsSafely() {
    // Construction must not crash whether or not NVML/device is available.
    // isAvailable() reports the real state; no permission-dependent calls here.
    nvwayland::NvmlBackend backend;
    QVERIFY(!backend.setPowerLimitWatts(200.0).ok || backend.isAvailable());
    const auto caps = backend.capabilities();
    QVERIFY(!caps.powerLimit.supported || caps.powerLimit.minWatts <= caps.powerLimit.maxWatts);
}

void TestGpuLogic::parseKScreenJsonReadsOutputs() {
    const QByteArray json = R"({
        "outputs": [{
            "id": 1,
            "name": "DP-1",
            "connected": true,
            "enabled": true,
            "currentModeId": "1",
            "vrrPolicy": 2,
            "modes": [{"id": "1", "name": "3840x2160@60",
                       "refreshRate": 59.997, "size": {"width": 3840, "height": 2160}}]
        }, {
            "id": 2,
            "name": "HDMI-1",
            "connected": false,
            "enabled": false,
            "currentModeId": "",
            "vrrPolicy": 0,
            "modes": []
        }]
    })";
    const auto outputs = nvwayland::KdeDisplayBackend::parseKScreenJson(
        QJsonDocument::fromJson(json));
    QCOMPARE(outputs.size(), std::size_t{2});
    QCOMPARE(outputs[0].name, QStringLiteral("DP-1"));
    QCOMPARE(outputs[0].id, std::uint32_t{1});
    QVERIFY(outputs[0].connected);
    QVERIFY(outputs[0].enabled);
    QCOMPARE(outputs[0].vrrPolicy, 2);
    QVERIFY(outputs[0].vrrSupported); // no capability key -> default supported
    QCOMPARE(outputs[0].width, 3840);
    QCOMPARE(outputs[0].height, 2160);
    QVERIFY(qFuzzyCompare(outputs[0].refreshRateHz, 59.997));
    QVERIFY(!outputs[1].connected);
    QVERIFY(!outputs[1].enabled);
}

void TestGpuLogic::parseKScreenJsonHandlesEmptyAndInvalid() {
    const auto empty = nvwayland::KdeDisplayBackend::parseKScreenJson(
        QJsonDocument::fromJson(R"({"outputs": []})"));
    QVERIFY(empty.empty());
    const auto invalid = nvwayland::KdeDisplayBackend::parseKScreenJson(
        QJsonDocument::fromJson(R"("not an object")"));
    QVERIFY(invalid.empty());
}

void TestGpuLogic::vrrPolicyArgConstruction() {
    // CLI spelling verified against the installed kscreen-doctor:
    // all-lowercase "vrrpolicy"; the camelCase form is rejected.
    QCOMPARE(nvwayland::KdeDisplayBackend::vrrPolicyArg(QStringLiteral("DP-1"),
                                                         nvwayland::VrrPolicy::Never),
             QStringLiteral("output.DP-1.vrrpolicy.never"));
    QCOMPARE(nvwayland::KdeDisplayBackend::vrrPolicyArg(QStringLiteral("DP-1"),
                                                         nvwayland::VrrPolicy::Always),
             QStringLiteral("output.DP-1.vrrpolicy.always"));
    QCOMPARE(nvwayland::KdeDisplayBackend::vrrPolicyArg(QStringLiteral("DP-1"),
                                                         nvwayland::VrrPolicy::Automatic),
             QStringLiteral("output.DP-1.vrrpolicy.automatic"));
    QCOMPARE(nvwayland::KdeDisplayBackend::vrrPolicyToString(nvwayland::VrrPolicy::Automatic),
              QStringLiteral("automatic"));
}

void TestGpuLogic::parseKScreenJsonReadsExtendedDisplayFields() {
    const QByteArray json = R"({
        "outputs": [{
            "id": 1,
            "name": "DP-1",
            "connected": true,
            "enabled": true,
            "currentModeId": "2",
            "vrrPolicy": 2,
            "scale": 1.5,
            "rotation": 8,
            "pos": {"x": 1280, "y": 40},
            "hdr": true,
            "hdrCapable": true,
            "sdr-brightness": 400,
            "wcg": true,
            "iccProfilePath": "/home/carlo/.local/share/icc/monitor.icc",
            "modes": [
                {"id": "1", "name": "1920x1080@60", "refreshRate": 60.0,
                 "size": {"width": 1920, "height": 1080}},
                {"id": "2", "name": "3840x2160@120", "refreshRate": 119.88,
                 "size": {"width": 3840, "height": 2160}}
            ]
        }]
    })";
    const auto outputs = nvwayland::KdeDisplayBackend::parseKScreenJson(
        QJsonDocument::fromJson(json));
    QCOMPARE(outputs.size(), std::size_t{1});
    const auto& o = outputs.front();
    QCOMPARE(o.currentModeId, QStringLiteral("2"));
    QCOMPARE(o.availableModes.size(), 2);
    QCOMPARE(o.availableModes[0].id, QStringLiteral("1"));
    QCOMPARE(o.availableModes[1].width, 3840);
    QVERIFY(qFuzzyCompare(o.availableModes[1].refreshRateHz, 119.88));
    // Current mode wins for width/height/refreshRate.
    QCOMPARE(o.width, 3840);
    QCOMPARE(o.height, 2160);
    QVERIFY(qFuzzyCompare(o.refreshRateHz, 119.88));
    QVERIFY(qFuzzyCompare(o.scale, 1.5));
    QCOMPARE(o.rotation, 8);
    QCOMPARE(o.posX, 1280);
    QCOMPARE(o.posY, 40);
    QVERIFY(o.hdrEnabled);
    QVERIFY(o.hdrCapable);
    QCOMPARE(o.sdrBrightness, 400);
    QVERIFY(o.wideColorGamut);
    QCOMPARE(o.iccProfilePath, QStringLiteral("/home/carlo/.local/share/icc/monitor.icc"));
}

void TestGpuLogic::parseKScreenJsonReadsExtendedDisplayFieldsFallbacks() {
    // Empty currentModeId falls back to the first mode; absent fields use defaults.
    const QByteArray json = R"({
        "outputs": [{
            "id": 3, "name": "HDMI-2", "connected": true, "enabled": true,
            "currentModeId": "", "modes": [
                {"id": "9", "name": "2560x1440@144", "refreshRate": 144.0,
                 "size": {"width": 2560, "height": 1440}}
            ]
        }]
    })";
    const auto outputs = nvwayland::KdeDisplayBackend::parseKScreenJson(
        QJsonDocument::fromJson(json));
    QCOMPARE(outputs.size(), std::size_t{1});
    const auto& o = outputs.front();
    QCOMPARE(o.width, 2560);
    QCOMPARE(o.height, 1440);
    QVERIFY(qFuzzyCompare(o.refreshRateHz, 144.0));
    QVERIFY(qFuzzyCompare(o.scale, 1.0));
    QCOMPARE(o.rotation, 1);
    QCOMPARE(o.posX, 0);
    QCOMPARE(o.posY, 0);
    QVERIFY(!o.hdrEnabled);
    QVERIFY(!o.hdrCapable);
    QCOMPARE(o.sdrBrightness, 200);
    QVERIFY(!o.wideColorGamut);
    QVERIFY(o.iccProfilePath.isEmpty());
    QVERIFY(o.vrrSupported); // no capability key -> default supported
}

void TestGpuLogic::parseKScreenJsonVrrSupportedDefaultsTrueAndHonorsFalse() {
    const auto absent = nvwayland::KdeDisplayBackend::parseKScreenJson(QJsonDocument::fromJson(R"({
        "outputs": [{"id": 1, "name": "DP-1", "connected": true, "enabled": true,
                     "vrrPolicy": 0}]
    })"));
    QCOMPARE(absent.size(), std::size_t{1});
    QVERIFY(absent.front().vrrSupported);

    const auto explicitFalse = nvwayland::KdeDisplayBackend::parseKScreenJson(QJsonDocument::fromJson(R"({
        "outputs": [{"id": 1, "name": "DP-1", "connected": true, "enabled": true,
                     "vrrPolicy": 0, "vrrSupported": false}]
    })"));
    QCOMPARE(explicitFalse.size(), std::size_t{1});
    QVERIFY(!explicitFalse.front().vrrSupported);

    // A non-Never policy implies support even when the key says otherwise.
    const auto enabled = nvwayland::KdeDisplayBackend::parseKScreenJson(QJsonDocument::fromJson(R"({
        "outputs": [{"id": 1, "name": "DP-1", "connected": true, "enabled": true,
                     "vrrPolicy": 2, "vrrSupported": false}]
    })"));
    QCOMPARE(enabled.size(), std::size_t{1});
    QVERIFY(enabled.front().vrrSupported);
}

void TestGpuLogic::displayArgConstruction() {
    using B = nvwayland::KdeDisplayBackend;
    QCOMPARE(B::modeArg(QStringLiteral("DP-1"), QStringLiteral("2")),
              QStringLiteral("output.DP-1.mode.2"));
    QCOMPARE(B::scaleArg(QStringLiteral("DP-1"), 1.5),
              QStringLiteral("output.DP-1.scale.1.5"));
    QCOMPARE(B::scaleArg(QStringLiteral("DP-1"), 1.0),
              QStringLiteral("output.DP-1.scale.1"));
    QCOMPARE(B::scaleArg(QStringLiteral("DP-1"), 2.0),
              QStringLiteral("output.DP-1.scale.2"));
    // KScreen bitmask: 1=normal, 2=left, 4=inverted, 8=right; unknown -> normal.
    QCOMPARE(B::rotationArg(QStringLiteral("DP-1"), 1),
              QStringLiteral("output.DP-1.rotation.normal"));
    QCOMPARE(B::rotationArg(QStringLiteral("DP-1"), 2),
              QStringLiteral("output.DP-1.rotation.left"));
    QCOMPARE(B::rotationArg(QStringLiteral("DP-1"), 4),
              QStringLiteral("output.DP-1.rotation.inverted"));
    QCOMPARE(B::rotationArg(QStringLiteral("DP-1"), 8),
              QStringLiteral("output.DP-1.rotation.right"));
    QCOMPARE(B::rotationArg(QStringLiteral("DP-1"), 0),
              QStringLiteral("output.DP-1.rotation.normal"));
    QCOMPARE(B::rotationToString(99), QStringLiteral("normal"));
    QCOMPARE(B::positionArg(QStringLiteral("DP-1"), 1280, 40),
              QStringLiteral("output.DP-1.position.1280,40"));
    QCOMPARE(B::hdrArg(QStringLiteral("DP-1"), true),
              QStringLiteral("output.DP-1.hdr.enable"));
    QCOMPARE(B::hdrArg(QStringLiteral("DP-1"), false),
              QStringLiteral("output.DP-1.hdr.disable"));
    QCOMPARE(B::sdrBrightnessArg(QStringLiteral("DP-1"), 400),
              QStringLiteral("output.DP-1.sdr-brightness.400"));
    QCOMPARE(B::wcgArg(QStringLiteral("DP-1"), true),
              QStringLiteral("output.DP-1.wcg.enable"));
    QCOMPARE(B::iccProfileArg(QStringLiteral("DP-1"), QStringLiteral("/tmp/monitor.icc")),
              QStringLiteral("output.DP-1.iccprofile./tmp/monitor.icc"));
}

void TestGpuLogic::rotationBitmaskParsing() {
    using B = nvwayland::KdeDisplayBackend;
    // rotation=1 must parse as normal (bitmask), never as "right" (old mapping).
    auto parseRotation = [](const QByteArray& json) -> int {
        const auto outputs = B::parseKScreenJson(QJsonDocument::fromJson(json));
        if (outputs.size() != std::size_t{1}) {
            return -1; // caught by the QCOMPARE against the expected value
        }
        return outputs.front().rotation;
    };
    QCOMPARE(parseRotation(R"({"outputs":[{"name":"DP-1","rotation":1}]})"), 1);
    QCOMPARE(B::rotationToString(1), QStringLiteral("normal"));
    QCOMPARE(parseRotation(R"({"outputs":[{"name":"DP-1","rotation":2}]})"), 2);
    QCOMPARE(parseRotation(R"({"outputs":[{"name":"DP-1","rotation":4}]})"), 4);
    QCOMPARE(parseRotation(R"({"outputs":[{"name":"DP-1","rotation":8}]})"), 8);
    // Unknown / zero ints fall back to normal (1).
    QCOMPARE(parseRotation(R"({"outputs":[{"name":"DP-1","rotation":0}]})"), 1);
    QCOMPARE(parseRotation(R"({"outputs":[{"name":"DP-1","rotation":3}]})"), 1);
    QCOMPARE(parseRotation(R"({"outputs":[{"name":"DP-1","rotation":99}]})"), 1);
    // String forms, case-insensitive; "none" and unknown strings -> normal.
    QCOMPARE(parseRotation(R"({"outputs":[{"name":"DP-1","rotation":"normal"}]})"), 1);
    QCOMPARE(parseRotation(R"({"outputs":[{"name":"DP-1","rotation":"LEFT"}]})"), 2);
    QCOMPARE(parseRotation(R"({"outputs":[{"name":"DP-1","rotation":"inverted"}]})"), 4);
    QCOMPARE(parseRotation(R"({"outputs":[{"name":"DP-1","rotation":"right"}]})"), 8);
    QCOMPARE(parseRotation(R"({"outputs":[{"name":"DP-1","rotation":"none"}]})"), 1);
    QCOMPARE(parseRotation(R"({"outputs":[{"name":"DP-1","rotation":"bogus"}]})"), 1);
    // Absent field -> default normal.
    QCOMPARE(parseRotation(R"({"outputs":[{"name":"DP-1"}]})"), 1);
}

void TestGpuLogic::kdeColorServiceConstantsAndExplanation() {
    QCOMPARE(nvwayland::KdeColorService::kMinTemperatureK, 1000);
    QCOMPARE(nvwayland::KdeColorService::kMaxTemperatureK, 6500);
    QCOMPARE(nvwayland::KdeColorService::kDefaultTemperatureK, 2800);

    const QString explanation = nvwayland::KdeColorService::unsupportedFeaturesExplanation();
    QVERIFY(!explanation.isEmpty());
    QVERIFY(explanation.contains(QStringLiteral("Digital Vibrance"), Qt::CaseInsensitive));
    QVERIFY(explanation.contains(QStringLiteral("XNVCtrl"), Qt::CaseInsensitive));
    QVERIFY(explanation.contains(QStringLiteral("Wayland")));
    QVERIFY(explanation.contains(QStringLiteral("ICC"), Qt::CaseInsensitive));
}

void TestGpuLogic::nightLightConfigRoundTripsThroughFile() {
    using namespace nvwayland;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("kwinrc"));

    KdeColorService service;
    const NightLightConfig cases[] = {
        {NightLightMode::Never, 6500, 4500},
        {NightLightMode::Always, 6500, 4500},
        {NightLightMode::SunsetToSunrise, 6200, 3800},
        {NightLightMode::SunsetToSunrise, 1000, 6500},
    };
    for (const NightLightConfig& expected : cases) {
        const ColorResult write = service.writeNightLightConfigToFile(path, expected);
        QVERIFY2(write.ok, qPrintable(write.errorMessage));
        NightLightConfig readBack;
        const ColorResult read = service.readNightLightConfigFromFile(path, readBack);
        QVERIFY2(read.ok, qPrintable(read.errorMessage));
        QCOMPARE(readBack, expected);
    }

    // `Always` must store Mode=Constant and Active=true; `Never` Active=false.
    QVERIFY(service.writeNightLightConfigToFile(path, NightLightConfig{NightLightMode::Always, 6500, 4500}).ok);
    QSettings settings(path, QSettings::IniFormat);
    settings.beginGroup(QStringLiteral("NightColor"));
    QCOMPARE(settings.value(QStringLiteral("Active"), false).toBool(), true);
    QCOMPARE(settings.value(QStringLiteral("Mode")).toString(), QStringLiteral("Constant"));
    settings.endGroup();

    QVERIFY(service.writeNightLightConfigToFile(path, NightLightConfig{NightLightMode::Never, 6500, 4500}).ok);
    settings.beginGroup(QStringLiteral("NightColor"));
    QCOMPARE(settings.value(QStringLiteral("Active"), true).toBool(), false);
    settings.endGroup();
}

void TestGpuLogic::nightLightConfigPreservesUnrelatedKeys() {
    using namespace nvwayland;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("kwinrc"));

    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
        file.write("[Display]\nfoo=bar\n\n[NightColor]\nActive=true\nMode=Constant\nSomeOtherKey=42\n\n[Shortcuts]\nkey=1\n");
        file.close();
    }

    KdeColorService service;
    QVERIFY(service.writeNightLightConfigToFile(path, NightLightConfig{NightLightMode::SunsetToSunrise, 6000, 4000}).ok);

    QSettings settings(path, QSettings::IniFormat);
    settings.beginGroup(QStringLiteral("Display"));
    QCOMPARE(settings.value(QStringLiteral("foo")).toString(), QStringLiteral("bar"));
    settings.endGroup();
    settings.beginGroup(QStringLiteral("NightColor"));
    QCOMPARE(settings.value(QStringLiteral("SomeOtherKey")).toInt(), 42);
    QCOMPARE(settings.value(QStringLiteral("Mode")).toString(), QStringLiteral("DarkLight"));
    settings.endGroup();
    settings.beginGroup(QStringLiteral("Shortcuts"));
    QCOMPARE(settings.value(QStringLiteral("key")).toString(), QStringLiteral("1"));
    settings.endGroup();
}

void TestGpuLogic::nightLightConfigReadDefaultsAndClamps() {
    using namespace nvwayland;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    KdeColorService service;

    // Missing file -> defaults, ok.
    NightLightConfig config;
    QVERIFY(service.readNightLightConfigFromFile(dir.filePath(QStringLiteral("missing-kwinrc")), config).ok);
    QCOMPARE(config.mode, NightLightMode::Never);
    QCOMPARE(config.dayTemperature, KdeColorService::kDefaultDayTemperatureK);
    QCOMPARE(config.nightTemperature, KdeColorService::kDefaultNightTemperatureK);

    // Out-of-range temps clamp; Active without Mode -> SunsetToSunrise.
    const QString path = dir.filePath(QStringLiteral("kwinrc"));
    QVERIFY(service.writeNightLightConfigToFile(path, NightLightConfig{NightLightMode::SunsetToSunrise, 6500, 4500}).ok);
    QSettings settings(path, QSettings::IniFormat);
    settings.beginGroup(QStringLiteral("NightColor"));
    settings.setValue(QStringLiteral("DayTemperature"), 9999);
    settings.setValue(QStringLiteral("NightTemperature"), 1);
    settings.remove(QStringLiteral("Mode"));
    settings.endGroup();
    settings.sync();

    QVERIFY(service.readNightLightConfigFromFile(path, config).ok);
    QCOMPARE(config.mode, NightLightMode::SunsetToSunrise);
    QCOMPARE(config.dayTemperature, KdeColorService::kMaxTemperatureK);
    QCOMPARE(config.nightTemperature, KdeColorService::kMinTemperatureK);
}

void TestGpuLogic::nightLightConfigWriteClampsTemps() {
    using namespace nvwayland;
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("kwinrc"));
    KdeColorService service;
    QVERIFY(service.writeNightLightConfigToFile(path, NightLightConfig{NightLightMode::Always, 9999, 1}).ok);
    NightLightConfig readBack;
    QVERIFY(service.readNightLightConfigFromFile(path, readBack).ok);
    QCOMPARE(readBack.dayTemperature, KdeColorService::kMaxTemperatureK);
    QCOMPARE(readBack.nightTemperature, KdeColorService::kMinTemperatureK);
}

QTEST_MAIN(TestGpuLogic)
#include "test_gpu_logic.moc"
