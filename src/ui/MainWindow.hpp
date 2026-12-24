#pragma once

#include <QMainWindow>

#include <memory>
#include <vector>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFileDialog;
class QLabel;
class QLineEdit;
class QProcess;
class QPushButton;
class QString;
class QSlider;
class QSpinBox;
class QStackedWidget;
class QTimer;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;
class QVBoxLayout;

namespace nvwayland {

class DashboardWidget;
class FanCurveWidget;
class IGpuBackend;
class KdeColorService;
class KdeDisplayBackend;
struct DisplayOutput;
struct GpuResult;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

private slots:
    void refreshTelemetry();
    void refreshCapabilities();
    void refreshOutputs();
    void applyPowerLimit();
    void onPersistenceToggled(bool enabled);
    void applyFan(int fan);
    void resetFan(int fan);
    void applyFanCurve();
    void resetFanCurveToAuto();
    void onFanCurveEnabledToggled(bool enabled);
    void onFanCurvePresetChanged(int index);
    void onFanCurveIntervalChanged(int seconds);
    void saveFanCurveFile();
    void loadFanCurveFile();
    void applyCoreClockOffset();
    void applyMemClockOffset();
    void resetClockOffsets();
    void applyPerfMode();
    void resetPerfMode();
    void onSafeModeToggled(bool enabled);
    void onOutputChanged(int index);
    void applyDisplaySettings();
    void resetDisplaySettings();
    void refreshColorStatus();
    void previewTemperature();
    void stopPreviewColor();
    void applyNightLightConfig();
    void onSidebarClicked(QTreeWidgetItem* item, int column);
    void unlockHelper();
    void lockHelper();

private:
    void buildSidebarAndStack();
    void buildPowerPage(QWidget* page);
    void buildClockPage(QWidget* page);
    void buildDisplayPage(QWidget* page);
    void buildColorPage(QWidget* page);

    // Prefill the core/memory offset spinboxes from the backend's current
    // values (only when a valid read succeeded) and gate their enabled state
    // on Safe Mode. Called at init, on page open, on Safe Mode toggle and
    // after a successful Apply/Reset -- never from the telemetry tick.
    void refreshOffsetSpins();

    // Returns true if the operation applied (directly or via elevation).
    bool handleGpuResult(const GpuResult& result, const QStringList& elevatedArgs);
    bool confirmRootElevation();
    bool launchElevated(const QStringList& elevatedArgs);
    bool ensureHelper();
    GpuResult sendHelperCommand(const QString& command, int timeoutMs = 5000);
    GpuResult tryHelper(const QStringList& elevatedArgs);
    void shutdownHelper();
    void updateHelperStatus();

    const DisplayOutput* currentDisplayOutput() const;
    void rebuildFanCurveTextControls();
    void applyFanCurve(bool force);
    void saveFanCurveSettings();
    void restoreFanCurveSettings();
    void disableFanCurveAfterRootCancel();
    void updateGSyncBadge();
    void onToggleGSyncBadge(bool checked);
    void populateResolutionCombo(const DisplayOutput* output);
    void populateRefreshCombo(const DisplayOutput* output);

    std::unique_ptr<IGpuBackend> m_backend;
    KdeDisplayBackend* m_kde = nullptr;
    std::unique_ptr<KdeColorService> m_color;

    QTreeWidget* m_sidebar = nullptr;
    QStackedWidget* m_stack = nullptr;
    DashboardWidget* m_dashboard = nullptr;
    QTimer* m_timer = nullptr;

    // Persistent privileged helper session (`--helper` under pkexec).
    QProcess* m_helperProcess = nullptr;
    bool m_helperUnlocked = false;
    QLabel* m_helperStatusLabel = nullptr;
    QPushButton* m_helperButton = nullptr;

    // Page indices in m_stack.
    static constexpr int kPageGpu = 0;
    static constexpr int kPagePower = 1;
    static constexpr int kPageClock = 2;
    static constexpr int kPageDisplay = 3;
    static constexpr int kPageColor = 4;

    // Power & Cooling page
    QDoubleSpinBox* m_powerSpin = nullptr;
    QPushButton* m_powerApply = nullptr;
    QCheckBox* m_persistenceCheck = nullptr;
    QVBoxLayout* m_fanLayout = nullptr;
    QLabel* m_fanUnsupportedLabel = nullptr;
    std::vector<QSpinBox*> m_fanSpins;
    std::vector<QPushButton*> m_fanApplyButtons;
    std::vector<QPushButton*> m_fanResetButtons;

    // Custom Fan Curve (Power & Cooling page)
    QCheckBox* m_fanCurveEnable = nullptr;
    QComboBox* m_fanCurvePreset = nullptr;
    FanCurveWidget* m_fanCurveWidget = nullptr;
    QVBoxLayout* m_fanCurveTextLayout = nullptr;
    std::vector<QSpinBox*> m_curveTempSpins;
    std::vector<QSlider*> m_curveFanSliders;
    std::vector<QSpinBox*> m_curveFanSpins;
    QSpinBox* m_fanCurveHysteresis = nullptr;
    QSpinBox* m_fanCurveInterval = nullptr;
    QPushButton* m_fanCurveApplyButton = nullptr;
    QPushButton* m_fanCurveResetButton = nullptr;
    QPushButton* m_fanCurveSaveButton = nullptr;
    QPushButton* m_fanCurveLoadButton = nullptr;
    QTimer* m_fanCurveTimer = nullptr;
    bool m_syncingCurveText = false;
    bool m_applyingPreset = false;
    int m_lastAppliedTempC = -1;
    int m_lastAppliedFanPercent = -1;
    bool m_rootWarningAccepted = false;
    bool m_inFanCurveApply = false;

    // Clock Offsets page (Safe Mode)
    QCheckBox* m_safeModeCheck = nullptr;
    QSpinBox* m_coreOffsetSpin = nullptr;
    QSpinBox* m_memOffsetSpin = nullptr;
    QPushButton* m_coreOffsetApply = nullptr;
    QPushButton* m_memOffsetApply = nullptr;
    QPushButton* m_resetOffsetsButton = nullptr;
    QComboBox* m_perfModeCombo = nullptr;
    QPushButton* m_perfModeApply = nullptr;
    QPushButton* m_perfModeReset = nullptr;

    // Display page
    QComboBox* m_outputCombo = nullptr;
    QComboBox* m_resolutionCombo = nullptr;
    QSlider* m_scaleSlider = nullptr;
    QSpinBox* m_scaleSpin = nullptr;
    QButtonGroup* m_rotationGroup = nullptr;
    std::vector<QToolButton*> m_rotationButtons;
    QComboBox* m_refreshCombo = nullptr;
    QCheckBox* m_hdrCheck = nullptr;
    QSlider* m_sdrSlider = nullptr;
    QSpinBox* m_sdrSpin = nullptr;
    QCheckBox* m_wcgCheck = nullptr;
    QLineEdit* m_iccLineEdit = nullptr;
    QComboBox* m_vrrCombo = nullptr;
    QPushButton* m_gsyncBadge = nullptr;
    QPushButton* m_resetDisplayButton = nullptr;
    QPushButton* m_applyDisplayButton = nullptr;
    std::vector<DisplayOutput> m_outputs;

    // Color page
    QLabel* m_colorAvailabilityLabel = nullptr;
    QLabel* m_colorStatusLabel = nullptr;
    QComboBox* m_nightLightModeCombo = nullptr;
    QSlider* m_daySlider = nullptr;
    QSpinBox* m_daySpin = nullptr;
    QSlider* m_nightSlider = nullptr;
    QSpinBox* m_nightSpin = nullptr;
    QPushButton* m_previewButton = nullptr;
    QPushButton* m_stopPreviewButton = nullptr;
    QPushButton* m_applyColorButton = nullptr;
    QLabel* m_colorExplanationLabel = nullptr;
};

} // namespace nvwayland
