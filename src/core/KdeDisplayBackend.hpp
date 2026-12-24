#pragma once

#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QList>

#include <cstdint>
#include <vector>

namespace nvwayland {

// Variable refresh rate policy, mirroring the KScreen vrrPolicy enum order
// (Never=0, Always=1, Automatic=2) as reported by `kscreen-doctor -j`.
enum class VrrPolicy { Never = 0, Always = 1, Automatic = 2 };

struct DisplayMode {
    QString id;
    int width = 0;
    int height = 0;
    double refreshRateHz = 0.0;
};

struct DisplayOutput {
    std::uint32_t id = 0;
    QString name;
    bool connected = false;
    bool enabled = false;
    int vrrPolicy = 0; // VrrPolicy: 0 Never, 1 Always, 2 Automatic
    bool vrrSupported = true; // whether the monitor supports VRR (G-SYNC)
    QString currentModeId;
    int width = 0;
    int height = 0;
    double refreshRateHz = 0.0;
    QList<DisplayMode> availableModes;
    double scale = 1.0;
    // KScreen rotation bitmask from `kscreen-doctor -j`: 1=normal, 2=left
    // (90 deg counter-clockwise), 4=inverted (180 deg), 8=right (90 deg
    // clockwise). Safe default: 1 (normal).
    int rotation = 1;
    int posX = 0;
    int posY = 0;
    bool hdrEnabled = false;
    bool hdrCapable = false;
    int sdrBrightness = 200;
    bool wideColorGamut = false;
    QString iccProfilePath;
};

struct KdeResult {
    bool ok = false;
    QString errorMessage;
};

// KDE Plasma display backend wrapping `kscreen-doctor -j` (read) and
// `kscreen-doctor output.<name>.<setting>.<value>` (write).
class KdeDisplayBackend {
public:
    // Parse the JSON document produced by `kscreen-doctor -j`.
    static std::vector<DisplayOutput> parseKScreenJson(const QJsonDocument& doc);

    // Query the current outputs. Fails gracefully if kscreen-doctor is
    // missing or times out.
    KdeResult listOutputs(std::vector<DisplayOutput>& out);

    // Build the kscreen-doctor argument for a VRR policy change without
    // executing anything. The CLI spelling (never|always|automatic) is
    // inferred from the KScreen enum; it is not verified by execution.
    static QString vrrPolicyArg(const QString& outputName, VrrPolicy policy);

    // Apply a VRR policy via kscreen-doctor.
    KdeResult setVrrPolicy(const QString& outputName, VrrPolicy policy);

    static QString vrrPolicyToString(VrrPolicy policy);

    // Argument builders (pure, testable; no execution).
    static QString modeArg(const QString& outputName, const QString& modeId);
    static QString scaleArg(const QString& outputName, double scale);
    static QString rotationArg(const QString& outputName, int rotation);
    static QString positionArg(const QString& outputName, int x, int y);
    static QString hdrArg(const QString& outputName, bool enabled);
    static QString sdrBrightnessArg(const QString& outputName, int nits);
    static QString wcgArg(const QString& outputName, bool enabled);
    static QString iccProfileArg(const QString& outputName, const QString& path);
    static QString rotationToString(int rotation);

    // Setters: run kscreen-doctor and check exit code / stderr.
    KdeResult setMode(const QString& outputName, const QString& modeId);
    KdeResult setScale(const QString& outputName, double scale);
    KdeResult setRotation(const QString& outputName, int rotation);
    KdeResult setPosition(const QString& outputName, int x, int y);
    KdeResult setHdrEnabled(const QString& outputName, bool enabled);
    KdeResult setSdrBrightness(const QString& outputName, int nits);
    KdeResult setWideColorGamut(const QString& outputName, bool enabled);
    KdeResult setIccProfile(const QString& outputName, const QString& path);

    // Re-apply a previously captured snapshot (used for auto-revert).
    // Returns the first failure, if any; otherwise ok.
    KdeResult applySnapshot(const DisplayOutput& snapshot);

    // Apply only the fields that differ between previous and desired.
    // Invokes kscreen-doctor at most once, and not at all when there is
    // no difference. Returns ok when nothing changed or all changes apply.
    KdeResult applyChanges(const DisplayOutput& previous,
                           const DisplayOutput& desired);
};

} // namespace nvwayland
