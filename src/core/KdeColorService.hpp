#pragma once

#include <QObject>
#include <QString>

namespace nvwayland {

struct ColorResult {
    bool ok = false;
    QString errorMessage;
};

enum class NightLightMode { Never, Always, SunsetToSunrise };

struct NightLightConfig {
    NightLightMode mode = NightLightMode::Never;
    int dayTemperature = 6500;
    int nightTemperature = 4500;
    bool operator==(const NightLightConfig& other) const = default;
};

// KWin Night Light color-temperature service over the session D-Bus.
//
// Talks to org.kde.KWin at /org/kde/KWin/NightLight (interface
// org.kde.KWin.NightLight), verified by `gdbus introspect` against a live
// Plasma 6 session:
//   properties (readonly): currentTemperature (u), running (b), enabled (b),
//                          available (b)
//   methods:               preview(in u temperature), stopPreview()
// All calls fail gracefully (ColorResult{false, ...}) when KWin is absent
// or the service is unavailable; nothing here blocks the application.
class KdeColorService : public QObject {
    Q_OBJECT
public:
    static constexpr int kMinTemperatureK = 1000;
    static constexpr int kMaxTemperatureK = 6500;
    static constexpr int kDefaultTemperatureK = 2800;
    static constexpr int kDefaultDayTemperatureK = 6500;
    static constexpr int kDefaultNightTemperatureK = 4500;

    // Read the current Night Light temperature (1000-6500 K).
    ColorResult readCurrentTemperature(int& kelvinOut) const;
    // True when Night Light is currently running (property `running`).
    ColorResult isNightLightActive(bool& activeOut) const;
    // True when Night Light is available on this system (property `available`).
    ColorResult isNightLightAvailable(bool& availableOut) const;
    // Preview a temperature via the `preview(u)` method. Input is clamped
    // to 1000-6500 K.
    ColorResult previewTemperature(int kelvin) const;
    // Stop an active preview via the `stopPreview()` method.
    ColorResult stopPreview() const;
    // Read the Night Light configuration (mode + day/night temperatures) from
    // the real kwinrc. A missing file yields the defaults as ok.
    ColorResult readNightLightConfig(NightLightConfig& configOut) const;
    // Write the Night Light configuration to the real kwinrc via
    // kwriteconfig6, then ask KWin to reconfigure. If the live temperature
    // has not caught up within ~250 ms, fall back to stopPreview() +
    // preview(target) so the change is visible immediately. Never restarts
    // KWin. Non-const so the delayed fallback can schedule itself.
    ColorResult applyConfig(const NightLightConfig& config);
    // Compatibility wrapper: delegates to applyConfig().
    ColorResult saveNightLightConfig(const NightLightConfig& config);
    // File-based variants, testable without a real kwinrc or D-Bus.
    ColorResult readNightLightConfigFromFile(const QString& filePath,
                                             NightLightConfig& configOut) const;
    ColorResult writeNightLightConfigToFile(const QString& filePath,
                                            const NightLightConfig& config) const;
    // kwriteconfig6-based file writer used by applyConfig(); public for
    // parity with writeNightLightConfigToFile and testability.
    ColorResult writeNightLightConfigViaKwriteconfig(const QString& filePath,
                                                     const NightLightConfig& config) const;

    // Explains which NVIDIA Control Panel color features have no Wayland
    // equivalent (Digital Vibrance, XNVCtrl per-pixel RGB curves) and what
    // to use instead (ICC profiles, Night Light).
    static QString unsupportedFeaturesExplanation();
};

} // namespace nvwayland
