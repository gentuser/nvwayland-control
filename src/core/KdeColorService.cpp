#include "core/KdeColorService.hpp"

#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusReply>
#include <QDBusError>
#include <QFile>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QVariant>
#include <vector>

namespace nvwayland {
namespace {

// D-Bus coordinates of the KWin Night Light service (verified via
// `gdbus introspect --session --dest org.kde.KWin --object-path
// /org/kde/KWin/NightLight`).
constexpr const char* kService = "org.kde.KWin";
constexpr const char* kPath = "/org/kde/KWin/NightLight";
constexpr const char* kInterface = "org.kde.KWin.NightLight";

ColorResult dbusError(const QDBusError& error, const char* what) {
    ColorResult result;
    result.errorMessage = QStringLiteral("%1 failed: %2 (%3)")
        .arg(QString::fromUtf8(what),
             error.name(),
             error.message());
    return result;
}

// Read a single readonly property through org.freedesktop.DBus.Properties::Get.
ColorResult readProperty(const char* name, QVariant& out) {
    QDBusInterface properties(kService, kPath,
                              "org.freedesktop.DBus.Properties",
                              QDBusConnection::sessionBus());
    QDBusReply<QVariant> reply = properties.call("Get", kInterface, name);
    if (!reply.isValid()) {
        return dbusError(reply.error(), "Night Light property read");
    }
    out = reply.value();
    return ColorResult{true, QString()};
}

// Call a void method on the Night Light interface, waiting synchronously.
// The arguments are passed as variadic templates (not a QVariantList) so
// Qt builds the correct D-Bus signature: passing a QVariantList sends it as
// a single "a..." array argument instead of one argument per element.
template <typename... Args>
ColorResult callMethod(const char* name, Args... args) {
    QDBusInterface iface(kService, kPath, kInterface, QDBusConnection::sessionBus());
    QDBusReply<void> reply = iface.call(name, args...);
    if (!reply.isValid()) {
        return dbusError(reply.error(), "Night Light method call");
    }
    return ColorResult{true, QString()};
}

} // namespace

ColorResult KdeColorService::readCurrentTemperature(int& kelvinOut) const {
    QVariant value;
    const ColorResult result = readProperty("currentTemperature", value);
    if (!result.ok) {
        return result;
    }
    kelvinOut = qBound(kMinTemperatureK, static_cast<int>(value.toUInt()), kMaxTemperatureK);
    return ColorResult{true, QString()};
}

ColorResult KdeColorService::isNightLightActive(bool& activeOut) const {
    QVariant value;
    const ColorResult result = readProperty("running", value);
    if (!result.ok) {
        return result;
    }
    activeOut = value.toBool();
    return ColorResult{true, QString()};
}

ColorResult KdeColorService::isNightLightAvailable(bool& availableOut) const {
    QVariant value;
    const ColorResult result = readProperty("available", value);
    if (!result.ok) {
        return result;
    }
    availableOut = value.toBool();
    return ColorResult{true, QString()};
}

ColorResult KdeColorService::previewTemperature(int kelvin) const {
    const quint32 clamped = static_cast<quint32>(qBound(kMinTemperatureK, kelvin, kMaxTemperatureK));
    return callMethod("preview", quint32(clamped));
}

ColorResult KdeColorService::stopPreview() const {
    return callMethod("stopPreview");
}

namespace {

QString defaultKwinrcPath() {
    return QStandardPaths::writableLocation(QStandardPaths::ConfigLocation) +
           QStringLiteral("/kwinrc");
}

// Fire-and-forget org.kde.KWin.reconfigure() on /KWin (NoReply). Best-effort:
// a missing/invalid interface must not fail the durable file write, and
// KWin's Night Light reconfigure is observed to be unreliable, hence the
// preview fallback in applyConfig(). Never a restart.
void callKWinReconfigure() {
    QDBusInterface iface(kService, QStringLiteral("/KWin"), kService,
                         QDBusConnection::sessionBus());
    if (iface.isValid()) {
        iface.asyncCall(QStringLiteral("reconfigure"));
    }
}

// Temperature the screen should show right now for the given config, given
// the live daylight state. Always -> night temperature; SunsetToSunrise ->
// day temperature while daylight holds, else night temperature.
int targetTemperatureFor(const NightLightConfig& config) {
    const int day = qBound(KdeColorService::kMinTemperatureK, config.dayTemperature,
                           KdeColorService::kMaxTemperatureK);
    const int night = qBound(KdeColorService::kMinTemperatureK, config.nightTemperature,
                             KdeColorService::kMaxTemperatureK);
    if (config.mode == NightLightMode::Always) {
        return night;
    }
    if (config.mode == NightLightMode::SunsetToSunrise) {
        QVariant daylight;
        if (readProperty("daylight", daylight).ok && daylight.toBool()) {
            return day;
        }
    }
    return night;
}

} // namespace

ColorResult KdeColorService::readNightLightConfig(NightLightConfig& configOut) const {
    return readNightLightConfigFromFile(defaultKwinrcPath(), configOut);
}

ColorResult KdeColorService::readNightLightConfigFromFile(const QString& filePath,
                                                          NightLightConfig& configOut) const {
    // A missing file means Night Light was never configured: defaults.
    if (!QFile::exists(filePath)) {
        configOut = NightLightConfig{};
        return {true, {}};
    }
    QSettings settings(filePath, QSettings::IniFormat);
    settings.beginGroup(QStringLiteral("NightColor"));
    const bool active = settings.value(QStringLiteral("Active"), false).toBool();
    if (!active) {
        configOut.mode = NightLightMode::Never;
    } else if (settings.value(QStringLiteral("Mode"), QStringLiteral("DarkLight")).toString() ==
               QStringLiteral("Constant")) {
        configOut.mode = NightLightMode::Always;
    } else {
        configOut.mode = NightLightMode::SunsetToSunrise;
    }
    configOut.dayTemperature = qBound(kMinTemperatureK,
                                      settings.value(QStringLiteral("DayTemperature"),
                                                     kDefaultDayTemperatureK)
                                          .toInt(),
                                      kMaxTemperatureK);
    configOut.nightTemperature = qBound(kMinTemperatureK,
                                        settings.value(QStringLiteral("NightTemperature"),
                                                       kDefaultNightTemperatureK)
                                            .toInt(),
                                        kMaxTemperatureK);
    settings.endGroup();
    return {true, {}};
}

ColorResult KdeColorService::saveNightLightConfig(const NightLightConfig& config) {
    return applyConfig(config);
}

ColorResult KdeColorService::writeNightLightConfigViaKwriteconfig(const QString& filePath,
                                                                  const NightLightConfig& config) const {
    // One kwriteconfig6 process per key. `--file` is mandatory (without it
    // the keys land in kdeglobals, not kwinrc); `--type bool`/`--type int`
    // keep the values typed. Order: Active, Mode (only when Active), then
    // both temperatures in every mode.
    struct KeyWrite {
        QString key;
        QString value;
        QString type;
    };
    std::vector<KeyWrite> writes;
    const bool active = config.mode != NightLightMode::Never;
    writes.push_back({QStringLiteral("Active"), active ? QStringLiteral("true") : QStringLiteral("false"),
                      QStringLiteral("bool")});
    if (active) {
        writes.push_back({QStringLiteral("Mode"),
                          config.mode == NightLightMode::Always ? QStringLiteral("Constant")
                                                                : QStringLiteral("DarkLight"),
                          QString()});
    }
    writes.push_back({QStringLiteral("DayTemperature"),
                      QString::number(qBound(kMinTemperatureK, config.dayTemperature, kMaxTemperatureK)),
                      QStringLiteral("int")});
    writes.push_back({QStringLiteral("NightTemperature"),
                      QString::number(qBound(kMinTemperatureK, config.nightTemperature, kMaxTemperatureK)),
                      QStringLiteral("int")});

    for (const KeyWrite& write : writes) {
        QStringList args;
        args << QStringLiteral("--file") << filePath
             << QStringLiteral("--group") << QStringLiteral("NightColor")
             << QStringLiteral("--key") << write.key;
        if (!write.type.isEmpty()) {
            args << QStringLiteral("--type") << write.type;
        }
        args << write.value;
        const int exitCode = QProcess::execute(QStringLiteral("kwriteconfig6"), args);
        if (exitCode != 0) {
            return {false, QStringLiteral("kwriteconfig6 failed for %1 (%2, exit %3)")
                               .arg(write.key)
                               .arg(filePath)
                               .arg(exitCode)};
        }
    }
    return {true, {}};
}

ColorResult KdeColorService::applyConfig(const NightLightConfig& config) {
    const ColorResult written = writeNightLightConfigViaKwriteconfig(defaultKwinrcPath(), config);
    if (!written.ok) {
        return written;
    }
    callKWinReconfigure();

    if (config.mode == NightLightMode::Never) {
        // Return immediately to native white; no preview needed.
        stopPreview();
        return {true, {}};
    }

    // reconfigure() is unreliable for Night Light (verified live on KWin
    // 6.6.6): if the live temperature has not reached the target shortly
    // after, apply it immediately via stopPreview() + preview(target).
    // preview() is only a temporary fallback — the persisted config stays
    // authoritative. Never a KWin restart.
    QTimer::singleShot(250, this, [this, cfg = config]() {
        const int target = targetTemperatureFor(cfg);
        int current = KdeColorService::kDefaultTemperatureK;
        if (readCurrentTemperature(current).ok && qAbs(current - target) <= 5) {
            return; // KWin already applied the new config.
        }
        stopPreview();
        previewTemperature(target);
    });
    return {true, {}};
}

ColorResult KdeColorService::writeNightLightConfigToFile(const QString& filePath,
                                                         const NightLightConfig& config) const {
    QSettings settings(filePath, QSettings::IniFormat);
    settings.beginGroup(QStringLiteral("NightColor"));
    switch (config.mode) {
    case NightLightMode::Never:
        settings.setValue(QStringLiteral("Active"), false);
        break;
    case NightLightMode::Always:
        settings.setValue(QStringLiteral("Active"), true);
        settings.setValue(QStringLiteral("Mode"), QStringLiteral("Constant"));
        break;
    case NightLightMode::SunsetToSunrise:
        settings.setValue(QStringLiteral("Active"), true);
        settings.setValue(QStringLiteral("Mode"), QStringLiteral("DarkLight"));
        break;
    }
    settings.setValue(QStringLiteral("DayTemperature"),
                      qBound(kMinTemperatureK, config.dayTemperature, kMaxTemperatureK));
    settings.setValue(QStringLiteral("NightTemperature"),
                      qBound(kMinTemperatureK, config.nightTemperature, kMaxTemperatureK));
    settings.endGroup();
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        return {false, QStringLiteral("Failed to write kwinrc (%1)").arg(filePath)};
    }
    return {true, {}};
}

QString KdeColorService::unsupportedFeaturesExplanation() {
    return QStringLiteral(
        "Digital Vibrance and per-pixel RGB curves (XNVCtrl) are X11-only "
        "features of the NVIDIA Control Panel. They do not exist on Wayland "
        "and cannot be driven from this application. On Wayland, color is "
        "managed with ICC profiles and KWin Night Light instead.");
}

} // namespace nvwayland
