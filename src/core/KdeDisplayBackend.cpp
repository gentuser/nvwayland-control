#include "core/KdeDisplayBackend.hpp"

#include <QJsonArray>
#include <QProcess>

namespace nvwayland {

namespace {
constexpr int kKScreenTimeoutMs = 5000;

QString formatNumber(double value) {
    QString s = QStringLiteral("%1").arg(value, 0, 'f', 2);
    while (s.endsWith(QChar('0'))) {
        s.chop(1);
    }
    if (s.endsWith(QChar('.'))) {
        s.chop(1);
    }
    return s;
}

// First present key wins; KScreen JSON key spellings are not all documented.
template <typename F>
auto firstPresent(const QJsonObject& o, std::initializer_list<const char*> keys, F&& get) {
    for (const char* k : keys) {
        if (o.contains(QString::fromLatin1(k))) {
            return get(o.value(QString::fromLatin1(k)));
        }
    }
    return get(QJsonValue());
}

// KScreen rotation bitmask: 1=normal, 2=left, 4=inverted, 8=right.
// Accept numeric bitmask or case-insensitive string; absent/unknown -> 1.
int parseRotation(const QJsonValue& v) {
    if (v.isString()) {
        const QString s = v.toString().trimmed().toLower();
        if (s == QStringLiteral("normal") || s == QStringLiteral("none")) {
            return 1;
        }
        if (s == QStringLiteral("left")) {
            return 2;
        }
        if (s == QStringLiteral("inverted")) {
            return 4;
        }
        if (s == QStringLiteral("right")) {
            return 8;
        }
        return 1;
    }
    if (v.isDouble()) {
        const int r = static_cast<int>(v.toInt(1));
        return (r == 1 || r == 2 || r == 4 || r == 8) ? r : 1;
    }
    return 1;
}

KdeResult runKScreenDoctor(const QStringList& args) {
    QProcess proc;
    proc.start(QStringLiteral("kscreen-doctor"), args);
    if (!proc.waitForStarted(kKScreenTimeoutMs)) {
        return {false, QStringLiteral("kscreen-doctor not found or failed to start")};
    }
    if (!proc.waitForFinished(kKScreenTimeoutMs)) {
        proc.kill();
        proc.waitForFinished(1000);
        return {false, QStringLiteral("kscreen-doctor timed out")};
    }
    if (proc.exitCode() != 0) {
        QString msg = QStringLiteral("kscreen-doctor exited with code %1").arg(proc.exitCode());
        const QString stderrText = QString::fromUtf8(proc.readAllStandardError()).trimmed();
        if (!stderrText.isEmpty()) {
            msg += QStringLiteral(": ") + stderrText;
        }
        return {false, msg};
    }
    // kscreen-doctor reports argument-parse failures on stdout/stderr
    // ("Unable to parse arguments: ...") while still exiting 0, and
    // aborts the whole atomic invocation. Treat that as a failure so
    // a bad arg does not silently look like success.
    const QString outputText =
        QString::fromUtf8(proc.readAllStandardOutput()) + QString::fromUtf8(proc.readAllStandardError());
    if (outputText.contains(QStringLiteral("Unable to parse arguments"))) {
        const QString trimmed = outputText.trimmed();
        return {false, trimmed.isEmpty()
                           ? QStringLiteral("kscreen-doctor rejected the arguments")
                           : QStringLiteral("kscreen-doctor rejected the arguments: %1").arg(trimmed)};
    }
    return {true, QString()};
}
} // namespace

std::vector<DisplayOutput> KdeDisplayBackend::parseKScreenJson(const QJsonDocument& doc) {
    std::vector<DisplayOutput> outputs;
    if (!doc.isObject()) {
        return outputs;
    }
    const QJsonObject root = doc.object();
    const QJsonArray arr = root.value(QStringLiteral("outputs")).toArray();
    for (const QJsonValue& v : arr) {
        if (!v.isObject()) {
            continue;
        }
        const QJsonObject o = v.toObject();
        DisplayOutput out;
        out.id = static_cast<std::uint32_t>(o.value(QStringLiteral("id")).toInt(0));
        out.name = o.value(QStringLiteral("name")).toString();
        out.connected = o.value(QStringLiteral("connected")).toBool(false);
        out.enabled = o.value(QStringLiteral("enabled")).toBool(false);
        out.vrrPolicy = o.value(QStringLiteral("vrrPolicy")).toInt(0);
        // Default to supported when KScreen reports no capability key:
        // absence must not dim the badge. An explicit false is respected.
        out.vrrSupported = firstPresent(o, {"vrrSupported", "vrr_supported", "isVrrSupported", "vrrCapable",
                                            "vrr_capable", "supportsVrr"},
                                       [](const QJsonValue& v) { return v.toBool(true); });
        if (out.vrrPolicy != static_cast<int>(VrrPolicy::Never)) {
            out.vrrSupported = true;
        }
        out.currentModeId = o.value(QStringLiteral("currentModeId")).toString();
        out.scale = firstPresent(o, {"scale"}, [](const QJsonValue& v) { return v.toDouble(1.0); });
        out.rotation = firstPresent(o, {"rotation"}, [](const QJsonValue& v) { return parseRotation(v); });
        const QJsonObject pos = firstPresent(o, {"pos", "position"},
                                             [](const QJsonValue& v) { return v.toObject(); });
        out.posX = pos.value(QStringLiteral("x")).toInt(0);
        out.posY = pos.value(QStringLiteral("y")).toInt(0);
        out.hdrEnabled = firstPresent(o, {"hdr"}, [](const QJsonValue& v) { return v.toBool(false); });
        out.hdrCapable = firstPresent(o, {"hdrCapable", "hdr_capable", "isHdrCapable", "hdrSupported"},
                                      [](const QJsonValue& v) { return v.toBool(false); });
        if (out.hdrEnabled) {
            out.hdrCapable = true;
        }
        out.sdrBrightness = firstPresent(o, {"sdr-brightness", "sdrBrightness", "sdr_brightness"},
                                         [](const QJsonValue& v) { return v.toInt(200); });
        out.wideColorGamut =
            firstPresent(o, {"wcg", "wideColorGamut"}, [](const QJsonValue& v) { return v.toBool(false); });
        out.iccProfilePath = firstPresent(o, {"iccProfilePath", "icc-profile", "iccProfile",
                                              "iccprofile", "icc_profile"},
                                          [](const QJsonValue& v) { return v.toString(); });

        // All modes; current mode (by id) also fills width/height/refreshRateHz.
        // Fall back to the first mode when currentModeId is empty or unmatched.
        const QJsonArray modes = o.value(QStringLiteral("modes")).toArray();
        bool foundCurrent = false;
        for (const QJsonValue& mv : modes) {
            if (!mv.isObject()) {
                continue;
            }
            const QJsonObject m = mv.toObject();
            DisplayMode dm;
            dm.id = m.value(QStringLiteral("id")).toString();
            const QJsonObject size = m.value(QStringLiteral("size")).toObject();
            dm.width = size.value(QStringLiteral("width")).toInt(0);
            dm.height = size.value(QStringLiteral("height")).toInt(0);
            dm.refreshRateHz = m.value(QStringLiteral("refreshRate")).toDouble(0.0);
            out.availableModes.append(dm);
            if (!out.currentModeId.isEmpty() && dm.id == out.currentModeId) {
                out.width = dm.width;
                out.height = dm.height;
                out.refreshRateHz = dm.refreshRateHz;
                foundCurrent = true;
            }
        }
        if (!foundCurrent && !out.availableModes.isEmpty()) {
            const DisplayMode& first = out.availableModes.first();
            out.width = first.width;
            out.height = first.height;
            out.refreshRateHz = first.refreshRateHz;
        }
        outputs.push_back(out);
    }
    return outputs;
}

KdeResult KdeDisplayBackend::listOutputs(std::vector<DisplayOutput>& out) {
    out.clear();
    QProcess proc;
    proc.start(QStringLiteral("kscreen-doctor"), {QStringLiteral("-j")});
    if (!proc.waitForStarted(kKScreenTimeoutMs)) {
        return {false, QStringLiteral("kscreen-doctor not found or failed to start")};
    }
    if (!proc.waitForFinished(kKScreenTimeoutMs)) {
        proc.kill();
        proc.waitForFinished(1000);
        return {false, QStringLiteral("kscreen-doctor timed out")};
    }
    if (proc.exitCode() != 0) {
        return {false,
                QStringLiteral("kscreen-doctor exited with code %1").arg(proc.exitCode())};
    }
    const QJsonDocument doc = QJsonDocument::fromJson(proc.readAllStandardOutput());
    if (!doc.isObject()) {
        return {false, QStringLiteral("invalid JSON from kscreen-doctor")};
    }
    out = parseKScreenJson(doc);
    return {true, QString()};
}

QString KdeDisplayBackend::vrrPolicyArg(const QString& outputName, VrrPolicy policy) {
    // CLI spelling is all-lowercase "vrrpolicy" (the JSON key "vrrPolicy"
    // is different). The camelCase form makes kscreen-doctor reject the
    // whole atomic invocation with exit code 0.
    return QStringLiteral("output.%1.vrrpolicy.%2")
        .arg(outputName)
        .arg(vrrPolicyToString(policy));
}

KdeResult KdeDisplayBackend::setVrrPolicy(const QString& outputName, VrrPolicy policy) {
    return runKScreenDoctor({vrrPolicyArg(outputName, policy)});
}

QString KdeDisplayBackend::vrrPolicyToString(VrrPolicy policy) {
    switch (policy) {
    case VrrPolicy::Never:
        return QStringLiteral("never");
    case VrrPolicy::Always:
        return QStringLiteral("always");
    case VrrPolicy::Automatic:
        return QStringLiteral("automatic");
    }
    return QStringLiteral("never");
}

QString KdeDisplayBackend::modeArg(const QString& outputName, const QString& modeId) {
    return QStringLiteral("output.%1.mode.%2").arg(outputName, modeId);
}

QString KdeDisplayBackend::scaleArg(const QString& outputName, double scale) {
    return QStringLiteral("output.%1.scale.%2").arg(outputName, formatNumber(scale));
}

QString KdeDisplayBackend::rotationArg(const QString& outputName, int rotation) {
    return QStringLiteral("output.%1.rotation.%2").arg(outputName, rotationToString(rotation));
}

QString KdeDisplayBackend::positionArg(const QString& outputName, int x, int y) {
    return QStringLiteral("output.%1.position.%2,%3").arg(outputName).arg(x).arg(y);
}

QString KdeDisplayBackend::hdrArg(const QString& outputName, bool enabled) {
    return QStringLiteral("output.%1.hdr.%2")
        .arg(outputName)
        .arg(enabled ? QStringLiteral("enable") : QStringLiteral("disable"));
}

QString KdeDisplayBackend::sdrBrightnessArg(const QString& outputName, int nits) {
    return QStringLiteral("output.%1.sdr-brightness.%2").arg(outputName).arg(nits);
}

QString KdeDisplayBackend::wcgArg(const QString& outputName, bool enabled) {
    return QStringLiteral("output.%1.wcg.%2")
        .arg(outputName)
        .arg(enabled ? QStringLiteral("enable") : QStringLiteral("disable"));
}

QString KdeDisplayBackend::iccProfileArg(const QString& outputName, const QString& path) {
    return QStringLiteral("output.%1.iccprofile.%2").arg(outputName, path);
}

// KScreen rotation bitmask: 1=normal, 2=left, 4=inverted, 8=right.
// Unknown values fall back to "normal".
QString KdeDisplayBackend::rotationToString(int rotation) {
    switch (rotation) {
    case 1:
        return QStringLiteral("normal");
    case 2:
        return QStringLiteral("left");
    case 4:
        return QStringLiteral("inverted");
    case 8:
        return QStringLiteral("right");
    default:
        return QStringLiteral("normal");
    }
}

KdeResult KdeDisplayBackend::setMode(const QString& outputName, const QString& modeId) {
    return runKScreenDoctor({modeArg(outputName, modeId)});
}

KdeResult KdeDisplayBackend::setScale(const QString& outputName, double scale) {
    return runKScreenDoctor({scaleArg(outputName, scale)});
}

KdeResult KdeDisplayBackend::setRotation(const QString& outputName, int rotation) {
    return runKScreenDoctor({rotationArg(outputName, rotation)});
}

KdeResult KdeDisplayBackend::setPosition(const QString& outputName, int x, int y) {
    return runKScreenDoctor({positionArg(outputName, x, y)});
}

KdeResult KdeDisplayBackend::setHdrEnabled(const QString& outputName, bool enabled) {
    return runKScreenDoctor({hdrArg(outputName, enabled)});
}

KdeResult KdeDisplayBackend::setSdrBrightness(const QString& outputName, int nits) {
    return runKScreenDoctor({sdrBrightnessArg(outputName, nits)});
}

KdeResult KdeDisplayBackend::setWideColorGamut(const QString& outputName, bool enabled) {
    return runKScreenDoctor({wcgArg(outputName, enabled)});
}

KdeResult KdeDisplayBackend::setIccProfile(const QString& outputName, const QString& path) {
    return runKScreenDoctor({iccProfileArg(outputName, path)});
}

namespace {

// Convert a DisplayOutput::vrrPolicy int (Never=0, Always=1, Automatic=2)
// back to the enum used by vrrPolicyArg(). Unknown values map to Never.
VrrPolicy vrrPolicyFromInt(int value) {
    switch (value) {
    case static_cast<int>(VrrPolicy::Always):
        return VrrPolicy::Always;
    case static_cast<int>(VrrPolicy::Automatic):
        return VrrPolicy::Automatic;
    default:
        return VrrPolicy::Never;
    }
}

} // namespace

KdeResult KdeDisplayBackend::applySnapshot(const DisplayOutput& snapshot) {
    if (snapshot.name.isEmpty()) {
        return {false, QStringLiteral("snapshot has no output name")};
    }
    QStringList args;
    if (!snapshot.currentModeId.isEmpty()) {
        args.append(modeArg(snapshot.name, snapshot.currentModeId));
    }
    args.append(scaleArg(snapshot.name, snapshot.scale));
    args.append(rotationArg(snapshot.name, snapshot.rotation));
    args.append(positionArg(snapshot.name, snapshot.posX, snapshot.posY));
    args.append(hdrArg(snapshot.name, snapshot.hdrEnabled));
    args.append(sdrBrightnessArg(snapshot.name, snapshot.sdrBrightness));
    args.append(wcgArg(snapshot.name, snapshot.wideColorGamut));
    args.append(vrrPolicyArg(snapshot.name, vrrPolicyFromInt(snapshot.vrrPolicy)));
    if (!snapshot.iccProfilePath.isEmpty()) {
        args.append(iccProfileArg(snapshot.name, snapshot.iccProfilePath));
    }
    return runKScreenDoctor(args);
}

KdeResult KdeDisplayBackend::applyChanges(const DisplayOutput& previous,
                                           const DisplayOutput& desired) {
    const QString name = desired.name.isEmpty() ? previous.name : desired.name;
    if (name.isEmpty()) {
        return {false, QStringLiteral("no output name for applyChanges")};
    }
    QStringList args;
    if (desired.currentModeId != previous.currentModeId && !desired.currentModeId.isEmpty()) {
        args.append(modeArg(name, desired.currentModeId));
    }
    if (qAbs(desired.scale - previous.scale) > 1e-9) {
        args.append(scaleArg(name, desired.scale));
    }
    if (desired.rotation != previous.rotation) {
        args.append(rotationArg(name, desired.rotation));
    }
    if (desired.posX != previous.posX || desired.posY != previous.posY) {
        args.append(positionArg(name, desired.posX, desired.posY));
    }
    if (desired.hdrEnabled != previous.hdrEnabled) {
        args.append(hdrArg(name, desired.hdrEnabled));
    }
    if (desired.sdrBrightness != previous.sdrBrightness) {
        args.append(sdrBrightnessArg(name, desired.sdrBrightness));
    }
    if (desired.wideColorGamut != previous.wideColorGamut) {
        args.append(wcgArg(name, desired.wideColorGamut));
    }
    if (desired.vrrPolicy != previous.vrrPolicy) {
        args.append(vrrPolicyArg(name, vrrPolicyFromInt(desired.vrrPolicy)));
    }
    if (desired.iccProfilePath != previous.iccProfilePath) {
        // An empty ICC path means "no profile"; kscreen-doctor has no
        // dedicated clear spelling, so skip clearing when it would be the
        // only change.
        if (!desired.iccProfilePath.isEmpty()) {
            args.append(iccProfileArg(name, desired.iccProfilePath));
        }
    }
    if (args.isEmpty()) {
        return {true, QString()};
    }
    return runKScreenDoctor(args);
}

} // namespace nvwayland
