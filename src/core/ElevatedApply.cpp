#include "core/ElevatedApply.hpp"

#include "core/NvmlBackend.hpp"

namespace nvwayland {
namespace {

bool parseDouble(const QString& text, double& value) {
    bool ok = false;
    value = text.toDouble(&ok);
    return ok;
}

bool parseInt(const QString& text, int& value) {
    bool ok = false;
    value = text.toInt(&ok);
    return ok;
}

bool fail(std::string& error, const std::string& message) {
    error = message;
    return false;
}

bool reportFailure(std::string& error, const GpuResult& result) {
    error = result.errorMessage.empty() ? std::string("Operation failed") : result.errorMessage;
    return false;
}

} // namespace

bool applyElevatedOperation(const QStringList& args, std::string& error) {
    if (args.isEmpty()) {
        return fail(error, "No operation specified");
    }
    const QString operation = args.at(0);

    // Validate the argument count for the operation before touching NVML.
    const int expected = operation == QStringLiteral("power-limit") ? 2
                         : operation == QStringLiteral("fan") ? 3
                          : operation == QStringLiteral("fan-auto") || operation == QStringLiteral("core-offset")
                            || operation == QStringLiteral("mem-offset") || operation == QStringLiteral("persistence")
                            || operation == QStringLiteral("perf-mode")
                            ? 2
                         : (operation == QStringLiteral("reset-offsets")
                                || operation == QStringLiteral("reset-locked-clocks"))
                           ? 1
                         : -1;
    if (expected < 0) {
        return fail(error, "Unknown operation: " + operation.toStdString());
    }
    if (args.size() != expected) {
        return fail(error, "Wrong number of arguments for operation: " + operation.toStdString());
    }

    NvmlBackend backend;
    if (!backend.isAvailable()) {
        return fail(error, "NVML backend unavailable");
    }

    if (operation == QStringLiteral("power-limit")) {
        double watts = 0.0;
        if (!parseDouble(args.at(1), watts)) {
            return fail(error, "Invalid power limit value");
        }
        const GpuResult result = backend.setPowerLimitWatts(watts);
        return result.ok ? true : reportFailure(error, result);
    }
    if (operation == QStringLiteral("fan")) {
        int fan = 0;
        int percent = 0;
        if (!parseInt(args.at(1), fan) || !parseInt(args.at(2), percent)) {
            return fail(error, "Invalid fan arguments");
        }
        const GpuResult result = backend.setFanSpeedPercent(fan, percent);
        return result.ok ? true : reportFailure(error, result);
    }
    if (operation == QStringLiteral("fan-auto")) {
        int fan = 0;
        if (!parseInt(args.at(1), fan)) {
            return fail(error, "Invalid fan argument");
        }
        const GpuResult result = backend.resetFanToAuto(fan);
        return result.ok ? true : reportFailure(error, result);
    }
    if (operation == QStringLiteral("core-offset")) {
        int offset = 0;
        if (!parseInt(args.at(1), offset)) {
            return fail(error, "Invalid core clock offset value");
        }
        const GpuResult result = backend.setCoreClockOffsetMHz(offset);
        return result.ok ? true : reportFailure(error, result);
    }
    if (operation == QStringLiteral("mem-offset")) {
        int offset = 0;
        if (!parseInt(args.at(1), offset)) {
            return fail(error, "Invalid memory clock offset value");
        }
        const GpuResult result = backend.setMemClockOffsetMHz(offset);
        return result.ok ? true : reportFailure(error, result);
    }
    if (operation == QStringLiteral("reset-offsets")) {
        const GpuResult result = backend.resetClockOffsets();
        return result.ok ? true : reportFailure(error, result);
    }
    if (operation == QStringLiteral("persistence")) {
        int value = 0;
        if (!parseInt(args.at(1), value) || (value != 0 && value != 1)) {
            return fail(error, "Invalid persistence value (expected 0 or 1)");
        }
        const GpuResult result = backend.setPersistenceMode(value == 1);
        return result.ok ? true : reportFailure(error, result);
    }
    if (operation == QStringLiteral("perf-mode")) {
        int value = 0;
        if (!parseInt(args.at(1), value) || value < 0 || value > 2) {
            return fail(error, "Invalid perf-mode value (expected 0=Adaptive, 1=PowerSaving, 2=MaxPerformance)");
        }
        const GpuResult result = backend.setPerfMode(static_cast<GpuPerfMode>(value));
        return result.ok ? true : reportFailure(error, result);
    }
    // reset-locked-clocks
    const GpuResult result = backend.resetGpuLockedClocks();
    return result.ok ? true : reportFailure(error, result);
}

} // namespace nvwayland
