#include "ui/MainWindow.hpp"

#include "core/GpuTypes.hpp"
#include "core/IGpuBackend.hpp"
#include "core/KdeColorService.hpp"
#include "core/KdeDisplayBackend.hpp"
#include "core/NvmlBackend.hpp"
#include "ui/DashboardWidget.hpp"
#include "ui/FanCurveWidget.hpp"
#include "ui/RevertConfirmDialog.hpp"

#include <QAbstractButton>
#include <QButtonGroup>
#include <QCoreApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QMessageBox>
#include <QMetaObject>
#include <QObject>
#include <QPainter>
#include <QPixmap>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QSet>
#include <QStatusBar>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStringList>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>

namespace nvwayland {

namespace {

void reportResult(QWidget* parent, const GpuResult& result) {
    if (!result.ok) {
        QMessageBox::warning(parent, QStringLiteral("NVIDIA Control"),
                             QString::fromStdString(result.errorMessage));
    }
}

void reportKdeResult(QWidget* parent, const KdeResult& result) {
    if (!result.ok) {
        QMessageBox::warning(parent, QStringLiteral("NVIDIA Control"), result.errorMessage);
    }
}

void reportColorResult(QWidget* parent, const ColorResult& result) {
    if (!result.ok) {
        QMessageBox::warning(parent, QStringLiteral("NVIDIA Control"), result.errorMessage);
    }
}

// Remove every item from layout, recursing into nested layouts so child
// widgets are not orphaned. `preserved` (if non-null) is detached but kept
// alive for re-adding; all other widgets get deleteLater(). Layout items
// and nested layouts are deleted immediately.
void clearLayoutContents(QLayout* layout, QWidget* preserved = nullptr) {
    if (layout == nullptr) {
        return;
    }
    while (QLayoutItem* item = layout->takeAt(0)) {
        if (QWidget* widget = item->widget()) {
            if (widget != preserved) {
                widget->deleteLater();
            }
        } else if (QLayout* sub = item->layout()) {
            // QLayout inherits QLayoutItem and layout() returns `this`, so
            // `item` and `sub` are the same object: deleting the sub-layout
            // is the single delete for this item. Deleting `item` again
            // after this was a double-free segfault on the second refresh.
            clearLayoutContents(sub, preserved);
            delete sub;
            continue;
        }
        delete item;
    }
}

void makeSidebarItem(QTreeWidget* tree, const QString& label, int pageIndex) {
    auto* item = new QTreeWidgetItem(tree);
    item->setText(0, label);
    item->setData(0, Qt::UserRole, pageIndex);
}

// Draw a small monitor icon for one rotation orientation. rotation uses the
// KScreen bitmask: 1 = normal, 2 = left, 4 = inverted, 8 = right.
QIcon makeRotationIcon(int rotation) {
    QPixmap pix(48, 32);
    pix.fill(Qt::transparent);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(Qt::black, 2));
    p.setBrush(QBrush(Qt::white));
    const QRect landscape(4, 4, 32, 20);
    const QRect portrait(4, 4, 20, 24);
    switch (rotation) {
    case 2: // left: screen rotated 90 deg counter-clockwise, stand on the left
        p.drawRect(portrait);
        p.drawLine(10, 28, 10, 31);
        break;
    case 4: // inverted: landscape screen, stand on top
        p.drawRect(landscape);
        p.drawLine(20, 4, 20, 1);
        break;
    case 8: // right: screen rotated 90 deg clockwise, stand on the right
        p.drawRect(QRect(24, 4, 20, 24));
        p.drawLine(30, 28, 30, 31);
        break;
    default: // 1: normal landscape screen, stand at bottom centre
        p.drawRect(landscape);
        p.drawLine(20, 24, 20, 29);
        break;
    }
    p.end();
    return QIcon(pix);
}

void syncSpinSliderPair(QSpinBox* spin, QSlider* slider) {
    QObject::connect(spin, qOverload<int>(&QSpinBox::valueChanged), slider, &QSlider::setValue);
    QObject::connect(slider, &QSlider::valueChanged, spin, &QSpinBox::setValue);
}

// "3840 x 2160 (16:9)" label for a mode size, stored as user data.
QString resolutionLabel(int width, int height) {
    const int g = std::gcd(width, height);
    const int w = (g > 0) ? width / g : width;
    const int h = (g > 0) ? height / g : height;
    return QStringLiteral("%1 x %2 (%3:%4)").arg(width).arg(height).arg(w).arg(h);
}

// Pack (width, height) into one sortable key.
qint64 resolutionKey(int width, int height) {
    return static_cast<qint64>(width) << 32 | static_cast<qint64>(height);
}

} // namespace

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent),
      m_kde(new KdeDisplayBackend()),
      m_color(new KdeColorService())
{
    setWindowTitle(tr("NVIDIA Control (Wayland)"));
    setMinimumSize(800, 600);

    m_backend = std::make_unique<NvmlBackend>();

    buildSidebarAndStack();

    auto* mainLayout = new QHBoxLayout();
    mainLayout->addWidget(m_sidebar);
    mainLayout->addWidget(m_stack, 1);
    auto* central = new QWidget(this);
    central->setLayout(mainLayout);
    setCentralWidget(central);

    m_helperStatusLabel = new QLabel(tr("Read-only (locked)"), this);
    statusBar()->addPermanentWidget(m_helperStatusLabel);
    m_helperButton = new QPushButton(tr("Unlock (Root Session)"), this);
    connect(m_helperButton, &QPushButton::clicked, this, [this]() {
        if (m_helperUnlocked) {
            lockHelper();
        } else {
            unlockHelper();
        }
    });
    statusBar()->addPermanentWidget(m_helperButton);

    m_sidebar->setCurrentItem(m_sidebar->topLevelItem(0));

    m_timer = new QTimer(this);
    connect(m_timer, &QTimer::timeout, this, &MainWindow::refreshTelemetry);
    m_timer->start(1000);

    refreshCapabilities();
    refreshOutputs();
    refreshColorStatus();
    refreshTelemetry();
}

MainWindow::~MainWindow() {
    shutdownHelper();
}

void MainWindow::buildSidebarAndStack() {
    m_sidebar = new QTreeWidget(this);
    m_sidebar->setHeaderHidden(true);
    m_sidebar->setColumnCount(1);
    m_sidebar->setFixedWidth(220);

    m_stack = new QStackedWidget(this);

    makeSidebarItem(m_sidebar, tr("GPU & Telemetry"), kPageGpu);
    makeSidebarItem(m_sidebar, tr("Power & Cooling"), kPagePower);
    makeSidebarItem(m_sidebar, tr("Clock Offsets (Safe Mode)"), kPageClock);
    makeSidebarItem(m_sidebar, tr("Display (KDE Wayland)"), kPageDisplay);
    makeSidebarItem(m_sidebar, tr("Color"), kPageColor);

    connect(m_sidebar, &QTreeWidget::itemClicked, this, &MainWindow::onSidebarClicked);

    auto* gpuPage = new QWidget(m_stack);
    m_dashboard = new DashboardWidget(gpuPage);
    auto* gpuLayout = new QVBoxLayout(gpuPage);
    gpuLayout->addWidget(m_dashboard);
    m_stack->addWidget(gpuPage);

    auto* powerPage = new QWidget(m_stack);
    buildPowerPage(powerPage);
    m_stack->addWidget(powerPage);

    auto* clockPage = new QWidget(m_stack);
    buildClockPage(clockPage);
    m_stack->addWidget(clockPage);

    auto* displayPage = new QWidget(m_stack);
    buildDisplayPage(displayPage);
    m_stack->addWidget(displayPage);

    auto* colorPage = new QWidget(m_stack);
    buildColorPage(colorPage);
    m_stack->addWidget(colorPage);
}

void MainWindow::onSidebarClicked(QTreeWidgetItem* item, int /*column*/) {
    if (item == nullptr) {
        return;
    }
    const int pageIndex = item->data(0, Qt::UserRole).toInt();
    m_stack->setCurrentIndex(pageIndex);
    if (pageIndex == kPageClock) {
        refreshOffsetSpins();
    }
}

void MainWindow::buildPowerPage(QWidget* page) {
    auto* layout = new QVBoxLayout(page);

    auto* powerGroup = new QGroupBox(tr("Power Limit"), page);
    auto* powerForm = new QFormLayout(powerGroup);
    m_powerSpin = new QDoubleSpinBox(powerGroup);
    m_powerSpin->setDecimals(0);
    m_powerSpin->setSuffix(tr(" W"));
    m_powerSpin->setRange(0.0, 0.0);
    m_powerSpin->setEnabled(false);
    powerForm->addRow(tr("Power limit:"), m_powerSpin);
    m_powerApply = new QPushButton(tr("Apply power limit"), powerGroup);
    m_powerApply->setEnabled(false);
    connect(m_powerApply, &QPushButton::clicked, this, &MainWindow::applyPowerLimit);
    powerForm->addRow(QString(), m_powerApply);
    layout->addWidget(powerGroup);

    auto* persistenceGroup = new QGroupBox(tr("Persistence"), page);
    auto* persistenceLayout = new QVBoxLayout(persistenceGroup);
    m_persistenceCheck = new QCheckBox(tr("Persistence mode"), persistenceGroup);
    connect(m_persistenceCheck, &QCheckBox::toggled, this, &MainWindow::onPersistenceToggled);
    persistenceLayout->addWidget(m_persistenceCheck);
    layout->addWidget(persistenceGroup);

    auto* fanGroup = new QGroupBox(tr("Fan Speed"), page);
    m_fanLayout = new QVBoxLayout(fanGroup);
    m_fanUnsupportedLabel = new QLabel(tr("Fan control is not supported on this GPU."), fanGroup);
    m_fanUnsupportedLabel->setVisible(false);
    m_fanLayout->addWidget(m_fanUnsupportedLabel);
    layout->addWidget(fanGroup);

    auto* curveGroup = new QGroupBox(tr("Custom Fan Curve"), page);
    auto* curveLayout = new QVBoxLayout(curveGroup);

    m_fanCurveEnable = new QCheckBox(tr("Enable Custom Fan Curve"), curveGroup);
    connect(m_fanCurveEnable, &QCheckBox::toggled, this, &MainWindow::onFanCurveEnabledToggled);
    curveLayout->addWidget(m_fanCurveEnable);

    auto* presetRow = new QHBoxLayout();
    presetRow->addWidget(new QLabel(tr("Preset:"), curveGroup));
    m_fanCurvePreset = new QComboBox(curveGroup);
    m_fanCurvePreset->addItem(tr("Custom"));
    m_fanCurvePreset->addItem(tr("Quiet"));
    m_fanCurvePreset->addItem(tr("Balanced"));
    m_fanCurvePreset->addItem(tr("Aggressive"));
    m_fanCurvePreset->setCurrentIndex(2); // Balanced, before connecting
    presetRow->addWidget(m_fanCurvePreset);
    presetRow->addStretch(1);
    curveLayout->addLayout(presetRow);
    connect(m_fanCurvePreset, qOverload<int>(&QComboBox::currentIndexChanged),
            this, &MainWindow::onFanCurvePresetChanged);

    m_fanCurveWidget = new FanCurveWidget(curveGroup);
    m_fanCurveWidget->setMinimumHeight(220);
    curveLayout->addWidget(m_fanCurveWidget);
    connect(m_fanCurveWidget, &FanCurveWidget::curveChanged, this,
            [this](const FanCurve& curve) {
                Q_UNUSED(curve);
                if (!m_applyingPreset && m_fanCurvePreset != nullptr) {
                    QSignalBlocker blocker(m_fanCurvePreset);
                    m_fanCurvePreset->setCurrentIndex(0);
                }
                rebuildFanCurveTextControls();
                saveFanCurveSettings();
            });

    m_fanCurveTextLayout = new QVBoxLayout();
    curveLayout->addLayout(m_fanCurveTextLayout);

    auto* optsRow = new QHBoxLayout();
    auto* hysteresisLabel = new QLabel(tr("Hysteresis:"), curveGroup);
    optsRow->addWidget(hysteresisLabel);
    m_fanCurveHysteresis = new QSpinBox(curveGroup);
    m_fanCurveHysteresis->setRange(0, 10);
    m_fanCurveHysteresis->setValue(2);
    m_fanCurveHysteresis->setSuffix(tr(" °C"));
    optsRow->addWidget(m_fanCurveHysteresis);
    auto* intervalLabel = new QLabel(tr("Update interval:"), curveGroup);
    optsRow->addWidget(intervalLabel);
    m_fanCurveInterval = new QSpinBox(curveGroup);
    m_fanCurveInterval->setRange(1, 10);
    m_fanCurveInterval->setValue(2);
    m_fanCurveInterval->setSuffix(tr(" s"));
    optsRow->addWidget(m_fanCurveInterval);
    optsRow->addStretch(1);
    curveLayout->addLayout(optsRow);
    connect(m_fanCurveInterval, qOverload<int>(&QSpinBox::valueChanged),
            this, &MainWindow::onFanCurveIntervalChanged);
    connect(m_fanCurveHysteresis, qOverload<int>(&QSpinBox::valueChanged), this,
            [this](int) { saveFanCurveSettings(); });

    auto* buttonRow = new QHBoxLayout();
    m_fanCurveApplyButton = new QPushButton(tr("Apply Curve"), curveGroup);
    connect(m_fanCurveApplyButton, &QPushButton::clicked, this, [this]() { applyFanCurve(true); });
    buttonRow->addWidget(m_fanCurveApplyButton);
    m_fanCurveResetButton = new QPushButton(tr("Reset to Auto"), curveGroup);
    connect(m_fanCurveResetButton, &QPushButton::clicked, this, &MainWindow::resetFanCurveToAuto);
    buttonRow->addWidget(m_fanCurveResetButton);
    m_fanCurveSaveButton = new QPushButton(tr("Save Curve"), curveGroup);
    connect(m_fanCurveSaveButton, &QPushButton::clicked, this, &MainWindow::saveFanCurveFile);
    buttonRow->addWidget(m_fanCurveSaveButton);
    m_fanCurveLoadButton = new QPushButton(tr("Load Curve"), curveGroup);
    connect(m_fanCurveLoadButton, &QPushButton::clicked, this, &MainWindow::loadFanCurveFile);
    buttonRow->addWidget(m_fanCurveLoadButton);
    buttonRow->addStretch(1);
    curveLayout->addLayout(buttonRow);

    auto* noteLabel = new QLabel(tr("Fan control requires root privileges and may use elevated execution."), curveGroup);
    noteLabel->setWordWrap(true);
    curveLayout->addWidget(noteLabel);

    layout->addWidget(curveGroup);

    m_fanCurveTimer = new QTimer(this);
    connect(m_fanCurveTimer, &QTimer::timeout, this, [this]() { applyFanCurve(false); });
    m_fanCurveTimer->setInterval(2000);

    m_fanCurveWidget->setCurve(fanCurveBalanced());
    rebuildFanCurveTextControls();
    restoreFanCurveSettings();

    layout->addStretch(1);
}

void MainWindow::buildClockPage(QWidget* page) {
    auto* layout = new QVBoxLayout(page);

    m_safeModeCheck = new QCheckBox(tr("Safe Mode (clamp offsets to hardware limits)"), page);
    connect(m_safeModeCheck, &QCheckBox::toggled, this, &MainWindow::onSafeModeToggled);
    layout->addWidget(m_safeModeCheck);

    auto* coreGroup = new QGroupBox(tr("Core Clock Offset"), page);
    auto* coreForm = new QFormLayout(coreGroup);
    m_coreOffsetSpin = new QSpinBox(coreGroup);
    m_coreOffsetSpin->setRange(0, 0);
    m_coreOffsetSpin->setSuffix(tr(" MHz"));
    m_coreOffsetSpin->setEnabled(false);
    coreForm->addRow(tr("Offset:"), m_coreOffsetSpin);
    m_coreOffsetApply = new QPushButton(tr("Apply core clock offset"), coreGroup);
    m_coreOffsetApply->setEnabled(false);
    connect(m_coreOffsetApply, &QPushButton::clicked, this, &MainWindow::applyCoreClockOffset);
    coreForm->addRow(QString(), m_coreOffsetApply);
    layout->addWidget(coreGroup);

    auto* memGroup = new QGroupBox(tr("Memory Clock Offset"), page);
    auto* memForm = new QFormLayout(memGroup);
    m_memOffsetSpin = new QSpinBox(memGroup);
    m_memOffsetSpin->setRange(0, 0);
    m_memOffsetSpin->setSuffix(tr(" MHz"));
    m_memOffsetSpin->setEnabled(false);
    memForm->addRow(tr("Offset:"), m_memOffsetSpin);
    m_memOffsetApply = new QPushButton(tr("Apply memory clock offset"), memGroup);
    m_memOffsetApply->setEnabled(false);
    connect(m_memOffsetApply, &QPushButton::clicked, this, &MainWindow::applyMemClockOffset);
    memForm->addRow(QString(), m_memOffsetApply);
    layout->addWidget(memGroup);

    m_resetOffsetsButton = new QPushButton(tr("Reset clock offsets"), page);
    m_resetOffsetsButton->setEnabled(false);
    connect(m_resetOffsetsButton, &QPushButton::clicked, this, &MainWindow::resetClockOffsets);
    layout->addWidget(m_resetOffsetsButton);

    auto* perfGroup = new QGroupBox(tr("Performance Mode"), page);
    auto* perfForm = new QFormLayout(perfGroup);
    m_perfModeCombo = new QComboBox(perfGroup);
    m_perfModeCombo->addItem(tr("Adaptive (Default)"), static_cast<int>(GpuPerfMode::Adaptive));
    m_perfModeCombo->addItem(tr("Power Saving"), static_cast<int>(GpuPerfMode::PowerSaving));
    m_perfModeCombo->addItem(tr("Prefer Maximum Performance"), static_cast<int>(GpuPerfMode::MaxPerformance));
    m_perfModeCombo->setEnabled(false);
    perfForm->addRow(tr("Mode:"), m_perfModeCombo);
    auto* perfButtons = new QHBoxLayout();
    m_perfModeApply = new QPushButton(tr("Apply Mode"), perfGroup);
    m_perfModeApply->setEnabled(false);
    connect(m_perfModeApply, &QPushButton::clicked, this, &MainWindow::applyPerfMode);
    perfButtons->addWidget(m_perfModeApply);
    m_perfModeReset = new QPushButton(tr("Reset Clocks"), perfGroup);
    m_perfModeReset->setEnabled(false);
    connect(m_perfModeReset, &QPushButton::clicked, this, &MainWindow::resetPerfMode);
    perfButtons->addWidget(m_perfModeReset);
    perfForm->addRow(QString(), perfButtons);
    auto* perfNote = new QLabel(
        tr("On Wayland, NVML clock locking is used as the PowerMizer equivalent. Changing performance mode requires root privileges."),
        perfGroup);
    perfNote->setWordWrap(true);
    perfForm->addRow(QString(), perfNote);
    layout->addWidget(perfGroup);

    layout->addStretch(1);
}

void MainWindow::buildDisplayPage(QWidget* page) {
    auto* layout = new QVBoxLayout(page);

    auto* displayGroup = new QGroupBox(tr("Display Settings"), page);
    auto* form = new QFormLayout(displayGroup);

    m_outputCombo = new QComboBox(displayGroup);
    connect(m_outputCombo, qOverload<int>(&QComboBox::currentIndexChanged), this,
            &MainWindow::onOutputChanged);
    form->addRow(tr("Display:"), m_outputCombo);

    m_resolutionCombo = new QComboBox(displayGroup);
    form->addRow(tr("Resolution:"), m_resolutionCombo);

    m_refreshCombo = new QComboBox(displayGroup);
    form->addRow(tr("Refresh rate:"), m_refreshCombo);

    m_scaleSlider = new QSlider(Qt::Horizontal, displayGroup);
    m_scaleSlider->setRange(50, 300);
    m_scaleSlider->setSingleStep(5);
    m_scaleSlider->setValue(100);
    m_scaleSpin = new QSpinBox(displayGroup);
    m_scaleSpin->setRange(50, 300);
    m_scaleSpin->setSingleStep(5);
    m_scaleSpin->setSuffix(tr(" %"));
    m_scaleSpin->setValue(100);
    syncSpinSliderPair(m_scaleSpin, m_scaleSlider);
    auto* scaleLayout = new QHBoxLayout();
    scaleLayout->addWidget(m_scaleSlider, 1);
    scaleLayout->addWidget(m_scaleSpin);
    form->addRow(tr("Scale:"), scaleLayout);

    m_rotationGroup = new QButtonGroup(displayGroup);
    m_rotationGroup->setExclusive(true);
    auto* rotationLayout = new QHBoxLayout();
    const struct {
        int bitmask;
        const char* text;
        const char* tip;
    } kRotations[] = {{1, QT_TRANSLATE_NOOP("MainWindow", "Normal"),
                       QT_TRANSLATE_NOOP("MainWindow", "Normal orientation")},
                      {2, QT_TRANSLATE_NOOP("MainWindow", "90° left"),
                       QT_TRANSLATE_NOOP("MainWindow", "Rotate 90° counter-clockwise")},
                      {4, QT_TRANSLATE_NOOP("MainWindow", "Inverted 180°"),
                       QT_TRANSLATE_NOOP("MainWindow", "Rotate 180°")},
                      {8, QT_TRANSLATE_NOOP("MainWindow", "90° right"),
                       QT_TRANSLATE_NOOP("MainWindow", "Rotate 90° clockwise")}};
    for (const auto& spec : kRotations) {
        auto* button = new QToolButton(displayGroup);
        button->setCheckable(true);
        button->setIcon(makeRotationIcon(spec.bitmask));
        button->setToolTip(tr(spec.tip));
        button->setAccessibleName(tr(spec.text));
        m_rotationGroup->addButton(button, spec.bitmask);
        m_rotationButtons.push_back(button);
        rotationLayout->addWidget(button);
    }
    rotationLayout->addStretch(1);
    form->addRow(tr("Orientation:"), rotationLayout);

    m_vrrCombo = new QComboBox(displayGroup);
    m_vrrCombo->addItem(tr("Off"), static_cast<int>(VrrPolicy::Never));
    m_vrrCombo->addItem(tr("Automatic (G-SYNC Compatible)"),
                        static_cast<int>(VrrPolicy::Automatic));
    m_vrrCombo->addItem(tr("Always On (G-SYNC Compatible)"),
                        static_cast<int>(VrrPolicy::Always));

    m_gsyncBadge = new QPushButton(QStringLiteral("G-SYNC"), displayGroup);
    m_gsyncBadge->setCheckable(true);
    m_gsyncBadge->setFixedHeight(22);
    m_gsyncBadge->setCursor(Qt::PointingHandCursor);
    connect(m_vrrCombo, &QComboBox::currentIndexChanged, this, [this]() {
        updateGSyncBadge();
    });
    connect(m_gsyncBadge, &QPushButton::toggled, this,
            &MainWindow::onToggleGSyncBadge);

    auto* vrrLayout = new QHBoxLayout();
    vrrLayout->setSpacing(8);
    vrrLayout->addWidget(m_vrrCombo);
    vrrLayout->addWidget(m_gsyncBadge);
    form->addRow(tr("Adaptive sync (VRR):"), vrrLayout);
    updateGSyncBadge();

    auto* iccLayout = new QHBoxLayout();
    m_iccLineEdit = new QLineEdit(displayGroup);
    m_iccLineEdit->setPlaceholderText(tr("/path/to/profile.icc"));
    auto* browseButton = new QPushButton(tr("Browse..."), displayGroup);
    connect(browseButton, &QPushButton::clicked, this, [this]() {
        const QString path = QFileDialog::getOpenFileName(
            this, tr("Select ICC profile"), QString(),
            tr("ICC profiles (*.icc);;All files (*)"));
        if (!path.isEmpty()) {
            m_iccLineEdit->setText(path);
        }
    });
    iccLayout->addWidget(m_iccLineEdit, 1);
    iccLayout->addWidget(browseButton);
    form->addRow(tr("Color profile:"), iccLayout);

    m_hdrCheck = new QCheckBox(tr("Enable HDR"), displayGroup);
    form->addRow(tr("High dynamic range (HDR):"), m_hdrCheck);

    m_sdrSlider = new QSlider(Qt::Horizontal, displayGroup);
    m_sdrSlider->setRange(50, 500);
    m_sdrSlider->setSingleStep(10);
    m_sdrSlider->setValue(200);
    m_sdrSpin = new QSpinBox(displayGroup);
    m_sdrSpin->setRange(50, 500);
    m_sdrSpin->setSingleStep(10);
    m_sdrSpin->setSuffix(tr(" nits"));
    m_sdrSpin->setValue(200);
    syncSpinSliderPair(m_sdrSpin, m_sdrSlider);
    auto* sdrLayout = new QHBoxLayout();
    sdrLayout->addWidget(m_sdrSlider, 1);
    sdrLayout->addWidget(m_sdrSpin);
    form->addRow(tr("SDR brightness (nits):"), sdrLayout);

    m_wcgCheck = new QCheckBox(tr("Wide Color Gamut"), displayGroup);
    form->addRow(tr("Wide Color Gamut:"), m_wcgCheck);

    layout->addWidget(displayGroup);

    auto* buttonLayout = new QHBoxLayout();
    m_resetDisplayButton = new QPushButton(tr("Reset"), page);
    connect(m_resetDisplayButton, &QPushButton::clicked, this, &MainWindow::resetDisplaySettings);
    buttonLayout->addWidget(m_resetDisplayButton);
    buttonLayout->addStretch(1);
    m_applyDisplayButton = new QPushButton(tr("Apply"), page);
    connect(m_applyDisplayButton, &QPushButton::clicked, this, &MainWindow::applyDisplaySettings);
    buttonLayout->addWidget(m_applyDisplayButton);
    layout->addLayout(buttonLayout);

    layout->addStretch(1);
}

void MainWindow::buildColorPage(QWidget* page) {
    auto* layout = new QVBoxLayout(page);

    auto* nightLightGroup = new QGroupBox(tr("Night Light"), page);
    auto* nightLightLayout = new QVBoxLayout(nightLightGroup);
    m_colorAvailabilityLabel = new QLabel(tr("Night Light availability: unknown"), nightLightGroup);
    m_colorStatusLabel = new QLabel(tr("Night Light: inactive"), nightLightGroup);
    nightLightLayout->addWidget(m_colorAvailabilityLabel);
    nightLightLayout->addWidget(m_colorStatusLabel);

    m_nightLightModeCombo = new QComboBox(nightLightGroup);
    m_nightLightModeCombo->addItem(tr("Never"), static_cast<int>(NightLightMode::Never));
    m_nightLightModeCombo->addItem(tr("Always"), static_cast<int>(NightLightMode::Always));
    m_nightLightModeCombo->addItem(tr("From sunset to sunrise"), static_cast<int>(NightLightMode::SunsetToSunrise));
    auto* modeLayout = new QHBoxLayout();
    modeLayout->addWidget(new QLabel(tr("Night Light mode:"), nightLightGroup));
    modeLayout->addWidget(m_nightLightModeCombo);
    modeLayout->addStretch(1);
    nightLightLayout->addLayout(modeLayout);

    const auto makeTemperatureRow = [this, nightLightGroup, nightLightLayout](const QString& labelText, QSlider*& sliderOut,
                                                                               QSpinBox*& spinOut, int defaultKelvin) {
        sliderOut = new QSlider(Qt::Horizontal, nightLightGroup);
        sliderOut->setRange(KdeColorService::kMinTemperatureK, KdeColorService::kMaxTemperatureK);
        sliderOut->setValue(defaultKelvin);
        nightLightLayout->addWidget(sliderOut);

        auto* tempLayout = new QHBoxLayout();
        tempLayout->addWidget(new QLabel(labelText, nightLightGroup));
        spinOut = new QSpinBox(nightLightGroup);
        spinOut->setRange(KdeColorService::kMinTemperatureK, KdeColorService::kMaxTemperatureK);
        spinOut->setSuffix(tr(" K"));
        spinOut->setValue(defaultKelvin);
        syncSpinSliderPair(spinOut, sliderOut);
        tempLayout->addWidget(spinOut);
        tempLayout->addStretch(1);
        nightLightLayout->addLayout(tempLayout);
    };
    makeTemperatureRow(tr("Daylight temperature:"), m_daySlider, m_daySpin, KdeColorService::kDefaultDayTemperatureK);
    makeTemperatureRow(tr("Night temperature:"), m_nightSlider, m_nightSpin, KdeColorService::kDefaultNightTemperatureK);

    auto* buttonLayout = new QHBoxLayout();
    m_previewButton = new QPushButton(tr("Preview temperature"), nightLightGroup);
    connect(m_previewButton, &QPushButton::clicked, this, &MainWindow::previewTemperature);
    buttonLayout->addWidget(m_previewButton);
    m_stopPreviewButton = new QPushButton(tr("Stop preview"), nightLightGroup);
    connect(m_stopPreviewButton, &QPushButton::clicked, this, &MainWindow::stopPreviewColor);
    buttonLayout->addWidget(m_stopPreviewButton);
    m_applyColorButton = new QPushButton(tr("Apply"), nightLightGroup);
    connect(m_applyColorButton, &QPushButton::clicked, this, &MainWindow::applyNightLightConfig);
    buttonLayout->addWidget(m_applyColorButton);
    nightLightLayout->addLayout(buttonLayout);

    layout->addWidget(nightLightGroup);

    auto* unsupportedGroup = new QGroupBox(tr("Unsupported Features"), page);
    auto* unsupportedLayout = new QVBoxLayout(unsupportedGroup);
    m_colorExplanationLabel = new QLabel(unsupportedGroup);
    m_colorExplanationLabel->setWordWrap(true);
    m_colorExplanationLabel->setText(KdeColorService::unsupportedFeaturesExplanation());
    unsupportedLayout->addWidget(m_colorExplanationLabel);
    layout->addWidget(unsupportedGroup);

    layout->addStretch(1);
}

void MainWindow::refreshTelemetry() {
    if (m_backend == nullptr || m_dashboard == nullptr) {
        return;
    }
    const GpuTelemetry telemetry = m_backend->readTelemetry();
    m_dashboard->pushTelemetry(telemetry);
    if (telemetry.valid) {
        m_persistenceCheck->blockSignals(true);
        m_persistenceCheck->setChecked(telemetry.persistenceMode);
        m_persistenceCheck->blockSignals(false);
        if (m_fanCurveWidget != nullptr) {
            m_fanCurveWidget->setCurrentTemperature(
                telemetry.temperatureC, static_cast<int>(telemetry.fanSpeedPercent));
        }
    }
}

void MainWindow::refreshCapabilities() {
    if (m_backend == nullptr) {
        return;
    }

    const GpuCapabilities caps = m_backend->capabilities();

    if (caps.powerLimit.supported && caps.powerLimit.maxWatts > caps.powerLimit.minWatts) {
        m_powerSpin->setRange(caps.powerLimit.minWatts, caps.powerLimit.maxWatts);
        m_powerSpin->setValue(caps.powerLimit.currentWatts);
        m_powerSpin->setEnabled(true);
        m_powerApply->setEnabled(true);
        m_dashboard->setPowerLimitWatts(caps.powerLimit.currentWatts > 0.0
                                            ? caps.powerLimit.currentWatts
                                            : caps.powerLimit.maxWatts);
    } else {
        m_powerSpin->setEnabled(false);
        m_powerApply->setEnabled(false);
    }

    refreshOffsetSpins();

    m_perfModeCombo->setEnabled(true);
    m_perfModeApply->setEnabled(true);
    m_perfModeReset->setEnabled(true);

    // Clear previously built fan rows, preserving the unsupported label
    // (it must survive refreshes; it was previously deleteLater()'d and
    // then touched again -> use-after-free segfault).
    clearLayoutContents(m_fanLayout, m_fanUnsupportedLabel);
    m_fanSpins.clear();
    m_fanApplyButtons.clear();
    m_fanResetButtons.clear();

    if (!caps.fanControlSupported || caps.fanCount == 0) {
        m_fanLayout->addWidget(m_fanUnsupportedLabel);
        m_fanUnsupportedLabel->setVisible(true);
        return;
    }
    m_fanUnsupportedLabel->setVisible(false);

    for (std::uint32_t fan = 0; fan < caps.fanCount; ++fan) {
        auto* row = new QHBoxLayout();
        row->addWidget(new QLabel(tr("Fan %1:").arg(fan)));

        auto* spin = new QSpinBox();
        spin->setRange(0, 100);
        spin->setSuffix(tr(" %"));
        row->addWidget(spin);
        m_fanSpins.push_back(spin);

        auto* apply = new QPushButton(tr("Apply"));
        apply->setProperty("fanIndex", static_cast<int>(fan));
        connect(apply, &QPushButton::clicked, this, [this, fan]() { applyFan(static_cast<int>(fan)); });
        row->addWidget(apply);
        m_fanApplyButtons.push_back(apply);

        auto* reset = new QPushButton(tr("Auto"));
        reset->setProperty("fanIndex", static_cast<int>(fan));
        connect(reset, &QPushButton::clicked, this, [this, fan]() { resetFan(static_cast<int>(fan)); });
        row->addWidget(reset);
        m_fanResetButtons.push_back(reset);

        row->addStretch(1);
        m_fanLayout->addLayout(row);
    }
}

void MainWindow::refreshOffsetSpins() {
    if (m_backend == nullptr || m_coreOffsetSpin == nullptr || m_memOffsetSpin == nullptr) {
        return;
    }
    const bool safeMode = m_safeModeCheck != nullptr && m_safeModeCheck->isChecked();
    const GpuCapabilities caps = m_backend->capabilities();

    auto applyRange = [safeMode](QSpinBox* spin, QPushButton* apply,
                                 const ClockOffsetRange& range, bool valid) {
        if (spin == nullptr || apply == nullptr) {
            return;
        }
        if (!range.supported) {
            spin->setEnabled(false);
            apply->setEnabled(false);
            return;
        }
        const QSignalBlocker blocker(spin);
        spin->setRange(range.minMHz, range.maxMHz);
        if (valid) {
            spin->setValue(qBound(range.minMHz, range.currentMHz, range.maxMHz));
        }
        // When the current value could not be read, leave the spin's value
        // untouched rather than overwriting it with a default 0.
        spin->setEnabled(safeMode);
        apply->setEnabled(safeMode);
    };

    applyRange(m_coreOffsetSpin, m_coreOffsetApply, caps.coreOffset, caps.coreOffset.currentMHzValid);
    applyRange(m_memOffsetSpin, m_memOffsetApply, caps.memoryOffset, caps.memoryOffset.currentMHzValid);

    if (m_resetOffsetsButton != nullptr) {
        m_resetOffsetsButton->setEnabled(safeMode && (caps.coreOffset.supported || caps.memoryOffset.supported));
    }
}

bool MainWindow::handleGpuResult(const GpuResult& result, const QStringList& elevatedArgs) {
    if (result.ok) {
        return true;
    }
    if (!result.needsRoot) {
        reportResult(this, result);
        return false;
    }
    if (!confirmRootElevation()) {
        if (m_inFanCurveApply) {
            disableFanCurveAfterRootCancel();
        }
        return false;
    }
    if (ensureHelper()) {
        const GpuResult helperResult = tryHelper(elevatedArgs);
        if (helperResult.ok) {
            refreshTelemetry();
            refreshCapabilities();
            return true;
        }
        if (!helperResult.needsRoot) {
            reportResult(this, helperResult);
            return false;
        }
        // Transport failure: the helper died, fall back to a one-shot
        // elevated process below.
    }
    return launchElevated(elevatedArgs);
}

bool MainWindow::ensureHelper() {
    if (m_helperProcess != nullptr && m_helperProcess->state() == QProcess::Running) {
        m_helperUnlocked = true;
        updateHelperStatus();
        return true;
    }
    if (m_helperProcess != nullptr) {
        delete m_helperProcess;
        m_helperProcess = nullptr;
    }
    const QString pkexec = QStandardPaths::findExecutable(QStringLiteral("pkexec"));
    if (pkexec.isEmpty()) {
        m_helperUnlocked = false;
        updateHelperStatus();
        return false;
    }
    m_helperProcess = new QProcess(this);
    connect(m_helperProcess, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
            this, [this](int, QProcess::ExitStatus) {
                m_helperUnlocked = false;
                updateHelperStatus();
            });
    m_helperProcess->setProgram(pkexec);
    m_helperProcess->setArguments({QCoreApplication::applicationFilePath(),
                                   QStringLiteral("--helper")});
    m_helperProcess->setProcessChannelMode(QProcess::SeparateChannels);
    m_helperProcess->start();
    if (!m_helperProcess->waitForStarted(10000)) {
        delete m_helperProcess;
        m_helperProcess = nullptr;
        m_helperUnlocked = false;
        updateHelperStatus();
        return false;
    }
    // The authentication prompt may take a while before the helper starts
    // answering, hence the long PING timeout.
    const GpuResult ping = sendHelperCommand(QStringLiteral("PING"), 120000);
    if (!ping.ok) {
        m_helperProcess->kill();
        m_helperProcess->waitForFinished(2000);
        delete m_helperProcess;
        m_helperProcess = nullptr;
        m_helperUnlocked = false;
        updateHelperStatus();
        return false;
    }
    m_helperUnlocked = true;
    updateHelperStatus();
    return true;
}

GpuResult MainWindow::sendHelperCommand(const QString& command, int timeoutMs) {
    if (m_helperProcess == nullptr || m_helperProcess->state() != QProcess::Running) {
        return GpuResult{false, "Helper process not running", true};
    }
    if (!m_helperProcess->write((command + QLatin1Char('\n')).toUtf8()) ||
        !m_helperProcess->waitForBytesWritten(timeoutMs)) {
        return GpuResult{false, "Helper process did not accept command", true};
    }
    QByteArray buffer = m_helperProcess->readAllStandardOutput();
    while (!buffer.contains('\n')) {
        if (m_helperProcess->state() != QProcess::Running) {
            break;
        }
        if (!m_helperProcess->waitForReadyRead(timeoutMs)) {
            break;
        }
        buffer += m_helperProcess->readAllStandardOutput();
    }
    if (!buffer.contains('\n')) {
        return GpuResult{false, "Helper process did not respond", true};
    }
    const QString line = QString::fromUtf8(buffer.left(buffer.indexOf('\n'))).trimmed();
    if (line == QStringLiteral("OK")) {
        return GpuResult{true, {}, false};
    }
    if (line.startsWith(QStringLiteral("ERR "))) {
        return GpuResult{false, line.mid(4).toStdString(), false};
    }
    return GpuResult{false, QStringLiteral("Unexpected helper response: %1").arg(line).toStdString(),
                     false};
}

GpuResult MainWindow::tryHelper(const QStringList& elevatedArgs) {
    QString command;
    if (elevatedArgs.size() == 2 && elevatedArgs.at(0) == QStringLiteral("power-limit")) {
        command = QStringLiteral("SET_POWER_LIMIT %1").arg(elevatedArgs.at(1));
    } else if (elevatedArgs.size() == 3 && elevatedArgs.at(0) == QStringLiteral("fan")) {
        command = QStringLiteral("SET_FAN_SPEED %1 %2")
                      .arg(elevatedArgs.at(1), elevatedArgs.at(2));
    } else if (elevatedArgs.size() == 2 && elevatedArgs.at(0) == QStringLiteral("fan-auto")) {
        command = QStringLiteral("RESET_FAN_AUTO %1").arg(elevatedArgs.at(1));
    } else if (elevatedArgs.size() == 2 && elevatedArgs.at(0) == QStringLiteral("core-offset")) {
        command = QStringLiteral("SET_CORE_OFFSET %1").arg(elevatedArgs.at(1));
    } else if (elevatedArgs.size() == 2 && elevatedArgs.at(0) == QStringLiteral("mem-offset")) {
        command = QStringLiteral("SET_MEM_OFFSET %1").arg(elevatedArgs.at(1));
    } else if (elevatedArgs.size() == 1 && elevatedArgs.at(0) == QStringLiteral("reset-offsets")) {
        command = QStringLiteral("RESET_OFFSETS");
    } else if (elevatedArgs.size() == 2 && elevatedArgs.at(0) == QStringLiteral("persistence")) {
        command = QStringLiteral("SET_PERSISTENCE %1").arg(elevatedArgs.at(1));
    } else if (elevatedArgs.size() == 2 && elevatedArgs.at(0) == QStringLiteral("perf-mode")) {
        static const QStringList kModes = {QStringLiteral("adaptive"),
                                           QStringLiteral("powersaving"),
                                           QStringLiteral("maxperformance")};
        const int index = elevatedArgs.at(1).toInt();
        if (index < 0 || index >= kModes.size()) {
            return GpuResult{false, "Unknown elevated operation", true};
        }
        command = QStringLiteral("SET_PERF_MODE %1").arg(kModes.at(index));
    } else if (elevatedArgs.size() == 1 && elevatedArgs.at(0) == QStringLiteral("reset-locked-clocks")) {
        command = QStringLiteral("RESET_LOCKED_CLOCKS");
    } else {
        return GpuResult{false, "Unknown elevated operation", true};
    }
    const GpuResult result = sendHelperCommand(command);
    if (result.ok) {
        refreshTelemetry();
        refreshCapabilities();
    }
    return result;
}

void MainWindow::shutdownHelper() {
    if (m_helperProcess != nullptr) {
        if (m_helperProcess->state() == QProcess::Running) {
            m_helperProcess->write(QByteArrayLiteral("QUIT\n"));
            if (!m_helperProcess->waitForFinished(2000)) {
                m_helperProcess->kill();
                m_helperProcess->waitForFinished(2000);
            }
        }
        delete m_helperProcess;
        m_helperProcess = nullptr;
    }
    m_helperUnlocked = false;
    updateHelperStatus();
}

void MainWindow::updateHelperStatus() {
    if (m_helperStatusLabel == nullptr || m_helperButton == nullptr) {
        return;
    }
    if (m_helperUnlocked) {
        m_helperStatusLabel->setText(tr("Root session active"));
        m_helperButton->setText(tr("Lock"));
    } else {
        m_helperStatusLabel->setText(tr("Read-only (locked)"));
        m_helperButton->setText(tr("Unlock (Root Session)"));
    }
}

void MainWindow::unlockHelper() {
    if (!confirmRootElevation()) {
        return;
    }
    ensureHelper();
}

void MainWindow::lockHelper() {
    shutdownHelper();
}

bool MainWindow::confirmRootElevation() {
    if (m_rootWarningAccepted ||
        (m_helperProcess != nullptr && m_helperProcess->state() == QProcess::Running)) {
        return true;
    }
    QMessageBox dialog(QMessageBox::Warning, QStringLiteral("NVIDIA Control"),
                       tr("This operation requires administrator (root) privileges and can potentially be harmful to the hardware or system stability (for example, excessive temperatures or invalid settings).\n\nWith great power comes great responsibility.\n\nDo you want to proceed by launching the authentication request?"),
                       QMessageBox::NoButton, this);
    QPushButton* continueButton =
        dialog.addButton(tr("Continue with root privileges"), QMessageBox::AcceptRole);
    dialog.addButton(tr("Cancel"), QMessageBox::RejectRole);
    dialog.setDefaultButton(continueButton);
    dialog.exec();
    if (dialog.clickedButton() == continueButton) {
        m_rootWarningAccepted = true;
        return true;
    }
    return false;
}

void MainWindow::disableFanCurveAfterRootCancel() {
    if (m_fanCurveTimer != nullptr) {
        m_fanCurveTimer->stop();
    }
    m_lastAppliedTempC = -1;
    m_lastAppliedFanPercent = -1;
    if (m_fanCurveEnable != nullptr && m_fanCurveEnable->isChecked()) {
        QSignalBlocker blocker(m_fanCurveEnable);
        m_fanCurveEnable->setChecked(false);
    }
    saveFanCurveSettings();
}

bool MainWindow::launchElevated(const QStringList& elevatedArgs) {
    const QString helper = QCoreApplication::applicationFilePath();
    const QString kdesu = QStandardPaths::findExecutable(QStringLiteral("kdesu"));
    const QString pkexec = QStandardPaths::findExecutable(QStringLiteral("pkexec"));

    if (kdesu.isEmpty() && pkexec.isEmpty()) {
        QMessageBox::warning(
            this, QStringLiteral("NVIDIA Control"),
            tr("Neither kdesu nor pkexec was found in PATH, so the operation cannot be retried with root privileges."));
        return false;
    }

    QProcess process;
    if (!kdesu.isEmpty()) {
        // Quote like QProcess::quote does: paths with spaces or shell
        // metacharacters must survive `kdesu -c <command>`.
        const auto shellQuote = [](const QString& text) {
            QString quoted = QStringLiteral("'");
            for (const QChar ch : text) {
                if (ch == QLatin1Char('\'')) {
                    quoted += QStringLiteral("'\"'\"'");
                } else {
                    quoted += ch;
                }
            }
            quoted += QLatin1Char('\'');
            return quoted;
        };
        QString command = shellQuote(helper) + QStringLiteral(" --apply");
        for (const QString& arg : elevatedArgs) {
            command += QStringLiteral(" ") + shellQuote(arg);
        }
        process.setProgram(kdesu);
        process.setArguments({QStringLiteral("-c"), command});
    } else {
        // pkexec runs the given program as root: the helper executable must
        // be the first argument, followed by --apply and the operation args.
        QStringList arguments{helper, QStringLiteral("--apply")};
        arguments.append(elevatedArgs);
        process.setProgram(pkexec);
        process.setArguments(arguments);
    }

    process.start();
    if (!process.waitForStarted()) {
        QMessageBox::warning(this, QStringLiteral("NVIDIA Control"),
                             tr("Failed to launch %1 for root elevation.").arg(process.program()));
        return false;
    }
    // Block until the authentication prompt resolves and the elevated
    // operation finishes (the helper process is separate from the dialog).
    process.waitForFinished(-1);

    if (process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0) {
        refreshTelemetry();
        refreshCapabilities();
        return true;
    }

    const QString stderrText = QString::fromUtf8(process.readAllStandardError()).trimmed();
    const QString lowered = stderrText.toLower();
    if (lowered.contains(QStringLiteral("cancel")) || lowered.contains(QStringLiteral("dismiss"))) {
        // User dismissed the authentication prompt: stay silent.
        return false;
    }
    if (!stderrText.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("NVIDIA Control"),
                             tr("The elevated operation failed:\n%1").arg(stderrText));
    } else {
        QMessageBox::warning(this, QStringLiteral("NVIDIA Control"),
                             tr("The elevated operation failed with exit code %1.").arg(process.exitCode()));
    }
    return false;
}

void MainWindow::applyPowerLimit() {
    if (m_backend == nullptr) {
        return;
    }
    const GpuCapabilities caps = m_backend->capabilities();
    if (!caps.powerLimit.supported) {
        return;
    }
    const double watts = qBound(caps.powerLimit.minWatts, m_powerSpin->value(), caps.powerLimit.maxWatts);
    const GpuResult result = m_backend->setPowerLimitWatts(watts);
    if (handleGpuResult(result, {QStringLiteral("power-limit"),
                                 QString::number(watts, 'f', 1)})) {
        m_dashboard->setPowerLimitWatts(watts);
    }
}

void MainWindow::onPersistenceToggled(bool enabled) {
    if (m_backend == nullptr) {
        return;
    }
    handleGpuResult(m_backend->setPersistenceMode(enabled),
                    {QStringLiteral("persistence"), enabled ? QStringLiteral("1") : QStringLiteral("0")});
}

void MainWindow::applyFan(int fan) {
    if (m_backend == nullptr || fan < 0 || fan >= static_cast<int>(m_fanSpins.size())) {
        return;
    }
    const GpuCapabilities caps = m_backend->capabilities();
    if (!caps.fanControlSupported || fan >= static_cast<int>(caps.fanCount)) {
        return;
    }
    const int percent = qBound(0, m_fanSpins[static_cast<std::size_t>(fan)]->value(), 100);
    handleGpuResult(m_backend->setFanSpeedPercent(fan, percent),
                    {QStringLiteral("fan"), QString::number(fan), QString::number(percent)});
}

void MainWindow::resetFan(int fan) {
    if (m_backend == nullptr) {
        return;
    }
    handleGpuResult(m_backend->resetFanToAuto(fan),
                    {QStringLiteral("fan-auto"), QString::number(fan)});
}

void MainWindow::rebuildFanCurveTextControls() {
    if (m_fanCurveTextLayout == nullptr || m_fanCurveWidget == nullptr) {
        return;
    }
    clearLayoutContents(m_fanCurveTextLayout);
    m_curveTempSpins.clear();
    m_curveFanSliders.clear();
    m_curveFanSpins.clear();

    QWidget* parent = m_fanCurveWidget->parentWidget();
    const FanCurve curve = m_fanCurveWidget->curve();
    m_syncingCurveText = true;
    for (std::size_t i = 0; i < curve.size(); ++i) {
        auto* row = new QHBoxLayout();
        auto* tempSpin = new QSpinBox(parent);
        tempSpin->setRange(20, 100);
        tempSpin->setSuffix(tr(" °C"));
        tempSpin->setValue(curve[i].tempC);
        auto* slider = new QSlider(Qt::Horizontal, parent);
        slider->setRange(0, 100);
        slider->setValue(curve[i].fanPercent);
        auto* fanSpin = new QSpinBox(parent);
        fanSpin->setRange(0, 100);
        fanSpin->setSuffix(tr(" %"));
        fanSpin->setValue(curve[i].fanPercent);
        syncSpinSliderPair(fanSpin, slider);

        row->addWidget(tempSpin);
        row->addWidget(slider, 1);
        row->addWidget(fanSpin);
        m_fanCurveTextLayout->addLayout(row);
        m_curveTempSpins.push_back(tempSpin);
        m_curveFanSliders.push_back(slider);
        m_curveFanSpins.push_back(fanSpin);

        connect(tempSpin, qOverload<int>(&QSpinBox::valueChanged), this,
                [this, i, tempSpin](int value) {
                    if (m_syncingCurveText || m_fanCurveWidget == nullptr) {
                        return;
                    }
                    FanCurve curve = m_fanCurveWidget->curve();
                    if (i >= curve.size()) {
                        return;
                    }
                    const int lo = (i > 0) ? curve[i - 1].tempC + 1 : 20;
                    const int hi = (i + 1 < curve.size()) ? curve[i + 1].tempC - 1 : 100;
                    const int clamped = qBound(lo, value, hi);
                    if (clamped != value) {
                        QSignalBlocker blocker(tempSpin);
                        tempSpin->setValue(clamped);
                    }
                    curve[i].tempC = clamped;
                    m_fanCurveWidget->setCurve(curve);
                    saveFanCurveSettings();
                });
        connect(fanSpin, qOverload<int>(&QSpinBox::valueChanged), this,
                [this, i](int value) {
                    if (m_syncingCurveText || m_fanCurveWidget == nullptr) {
                        return;
                    }
                    FanCurve curve = m_fanCurveWidget->curve();
                    if (i >= curve.size()) {
                        return;
                    }
                    curve[i].fanPercent = qBound(0, value, 100);
                    m_fanCurveWidget->setCurve(curve);
                    saveFanCurveSettings();
                });
    }
    m_syncingCurveText = false;
}

void MainWindow::saveFanCurveSettings() {
    if (m_fanCurveWidget == nullptr) {
        return;
    }
    static const char* kPresetNames[] = {"Custom", "Quiet", "Balanced", "Aggressive"};
    QSettings settings;
    settings.beginGroup(QStringLiteral("FanCurve"));
    settings.setValue(QStringLiteral("enabled"),
                      m_fanCurveEnable != nullptr ? m_fanCurveEnable->isChecked() : false);
    const int presetIndex = (m_fanCurvePreset != nullptr) ? m_fanCurvePreset->currentIndex() : 0;
    settings.setValue(QStringLiteral("preset"),
                      kPresetNames[qBound(0, presetIndex, 3)]);
    settings.setValue(QStringLiteral("interval"),
                      (m_fanCurveInterval != nullptr) ? m_fanCurveInterval->value() : 2);
    settings.setValue(QStringLiteral("hysteresis"),
                      (m_fanCurveHysteresis != nullptr) ? m_fanCurveHysteresis->value() : 2);
    const FanCurve curve = m_fanCurveWidget->curve();
    settings.setValue(QStringLiteral("pointCount"), static_cast<int>(curve.size()));
    for (std::size_t i = 0; i < curve.size(); ++i) {
        settings.setValue(QStringLiteral("tempC/%1").arg(static_cast<int>(i)), curve[i].tempC);
        settings.setValue(QStringLiteral("fanPercent/%1").arg(static_cast<int>(i)),
                          curve[i].fanPercent);
    }
    settings.endGroup();
    settings.sync();
}

namespace {

QString fanCurveDirectory()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)
           + QStringLiteral("/fan-curves");
}

} // namespace

void MainWindow::saveFanCurveFile() {
    if (m_fanCurveWidget == nullptr) {
        return;
    }
    const QString dir = fanCurveDirectory();
    QDir().mkpath(dir);
    static const char* kPresetNames[] = {"Custom", "Quiet", "Balanced", "Aggressive"};
    const int presetIndex = (m_fanCurvePreset != nullptr) ? m_fanCurvePreset->currentIndex() : 0;

    QJsonObject root;
    root.insert(QStringLiteral("preset"),
                QString::fromLatin1(kPresetNames[qBound(0, presetIndex, 3)]));
    root.insert(QStringLiteral("interval"),
                (m_fanCurveInterval != nullptr) ? m_fanCurveInterval->value() : 2);
    root.insert(QStringLiteral("hysteresis"),
                (m_fanCurveHysteresis != nullptr) ? m_fanCurveHysteresis->value() : 2);
    QJsonArray points;
    for (const FanCurvePoint& point : m_fanCurveWidget->curve()) {
        QJsonObject pointObject;
        pointObject.insert(QStringLiteral("tempC"), point.tempC);
        pointObject.insert(QStringLiteral("fanPercent"), point.fanPercent);
        points.append(pointObject);
    }
    root.insert(QStringLiteral("points"), points);

    const QString defaultName = QStringLiteral("fan-curve-%1.json")
                                    .arg(QString::fromLatin1(kPresetNames[qBound(0, presetIndex, 3)])
                                             .toLower());
    const QString path = QFileDialog::getSaveFileName(
        this, tr("Save Fan Curve"), QDir(dir).filePath(defaultName),
        tr("Fan curve files (*.json);;All files (*)"));
    if (path.isEmpty()) {
        return;
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        statusBar()->showMessage(tr("Failed to save fan curve to %1.").arg(path), 5000);
        return;
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    file.close();
    statusBar()->showMessage(tr("Fan curve saved to %1.").arg(path), 5000);
}

void MainWindow::loadFanCurveFile() {
    if (m_fanCurveWidget == nullptr) {
        return;
    }
    const QString dir = fanCurveDirectory();
    QDir().mkpath(dir);
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Load Fan Curve"), dir,
        tr("Fan curve files (*.json);;All files (*)"));
    if (path.isEmpty()) {
        return;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        statusBar()->showMessage(tr("Failed to open fan curve file %1.").arg(path), 5000);
        return;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    file.close();
    if (!doc.isObject()) {
        statusBar()->showMessage(tr("Invalid fan curve file: %1.").arg(path), 5000);
        return;
    }
    const QJsonObject root = doc.object();
    const QJsonArray pointsArray = root.value(QStringLiteral("points")).toArray();
    FanCurve curve;
    curve.reserve(pointsArray.size());
    for (const QJsonValue& value : pointsArray) {
        const QJsonObject pointObject = value.toObject();
        if (pointObject.isEmpty()) {
            continue;
        }
        FanCurvePoint point;
        point.tempC = pointObject.value(QStringLiteral("tempC")).toInt();
        point.fanPercent = pointObject.value(QStringLiteral("fanPercent")).toInt();
        curve.push_back(point);
    }
    if (curve.empty()) {
        statusBar()->showMessage(tr("Invalid fan curve file: no points in %1.").arg(path), 5000);
        return;
    }
    const int interval = qBound(1, root.value(QStringLiteral("interval")).toInt(2), 10);
    const int hysteresis = qBound(0, root.value(QStringLiteral("hysteresis")).toInt(2), 10);
    const QString preset = root.value(QStringLiteral("preset")).toString(QStringLiteral("Custom"));

    if (m_fanCurveInterval != nullptr) {
        QSignalBlocker blocker(m_fanCurveInterval);
        m_fanCurveInterval->setValue(interval);
    }
    if (m_fanCurveHysteresis != nullptr) {
        QSignalBlocker blocker(m_fanCurveHysteresis);
        m_fanCurveHysteresis->setValue(hysteresis);
    }
    const QStringList names = {QStringLiteral("Custom"), QStringLiteral("Quiet"),
                               QStringLiteral("Balanced"), QStringLiteral("Aggressive")};
    if (m_fanCurvePreset != nullptr) {
        QSignalBlocker blocker(m_fanCurvePreset);
        const int index = names.indexOf(preset);
        if (index >= 0) {
            m_fanCurvePreset->setCurrentIndex(index);
        } else {
            m_fanCurvePreset->setCurrentIndex(0);
        }
    }
    // Preserve an exact match to a built-in preset; otherwise load as Custom.
    if (m_fanCurvePreset != nullptr && m_fanCurvePreset->currentIndex() != 0) {
        FanCurve presetCurve;
        switch (m_fanCurvePreset->currentIndex()) {
        case 1: presetCurve = fanCurveQuiet(); break;
        case 2: presetCurve = fanCurveBalanced(); break;
        case 3: presetCurve = fanCurveAggressive(); break;
        default: presetCurve.clear(); break;
        }
        bool matches = presetCurve.size() == curve.size();
        for (std::size_t i = 0; matches && i < curve.size(); ++i) {
            matches = curve[i].tempC == presetCurve[i].tempC
                   && curve[i].fanPercent == presetCurve[i].fanPercent;
        }
        if (!matches) {
            QSignalBlocker blocker(m_fanCurvePreset);
            m_fanCurvePreset->setCurrentIndex(0);
        }
    }
    m_fanCurveWidget->setCurve(curve);
    rebuildFanCurveTextControls();
    if (m_fanCurveTimer != nullptr) {
        m_fanCurveTimer->setInterval(interval * 1000);
    }
    if (m_fanCurveEnable != nullptr && m_fanCurveEnable->isChecked()) {
        m_lastAppliedTempC = -1;
        m_lastAppliedFanPercent = -1;
        if (m_fanCurveTimer != nullptr) {
            m_fanCurveTimer->start();
        }
        applyFanCurve(true);
    }
    saveFanCurveSettings();
    statusBar()->showMessage(tr("Fan curve loaded from %1.").arg(path), 5000);
}

void MainWindow::restoreFanCurveSettings() {
    if (m_fanCurveWidget == nullptr) {
        return;
    }
    QSettings settings;
    settings.beginGroup(QStringLiteral("FanCurve"));
    if (!settings.contains(QStringLiteral("pointCount"))) {
        settings.endGroup();
        return;
    }
    const int pointCount = qBound(2, settings.value(QStringLiteral("pointCount"), 0).toInt(), 8);
    FanCurve curve;
    for (int i = 0; i < pointCount; ++i) {
        FanCurvePoint point;
        point.tempC = settings.value(QStringLiteral("tempC/%1").arg(i)).toInt();
        point.fanPercent = settings.value(QStringLiteral("fanPercent/%1").arg(i)).toInt();
        curve.push_back(point);
    }
    const int interval = qBound(1, settings.value(QStringLiteral("interval"), 2).toInt(), 10);
    const int hysteresis = qBound(0, settings.value(QStringLiteral("hysteresis"), 2).toInt(), 10);
    const QString preset = settings.value(QStringLiteral("preset"), QStringLiteral("Custom"))
                               .toString();
    const bool enabled = settings.value(QStringLiteral("enabled"), false).toBool();
    settings.endGroup();

    if (m_fanCurveInterval != nullptr) {
        QSignalBlocker blocker(m_fanCurveInterval);
        m_fanCurveInterval->setValue(interval);
    }
    if (m_fanCurveHysteresis != nullptr) {
        QSignalBlocker blocker(m_fanCurveHysteresis);
        m_fanCurveHysteresis->setValue(hysteresis);
    }
    if (m_fanCurvePreset != nullptr) {
        const QStringList names = {QStringLiteral("Custom"), QStringLiteral("Quiet"),
                                   QStringLiteral("Balanced"), QStringLiteral("Aggressive")};
        QSignalBlocker blocker(m_fanCurvePreset);
        m_fanCurvePreset->setCurrentIndex(names.indexOf(preset));
        if (m_fanCurvePreset->currentIndex() < 0) {
            m_fanCurvePreset->setCurrentIndex(0);
        }
    }
    m_fanCurveWidget->setCurve(curve);
    rebuildFanCurveTextControls();
    if (enabled && m_fanCurveEnable != nullptr && m_fanCurveTimer != nullptr) {
        QSignalBlocker blocker(m_fanCurveEnable);
        m_fanCurveEnable->setChecked(true);
        m_lastAppliedTempC = -1;
        m_lastAppliedFanPercent = -1;
        m_fanCurveTimer->setInterval(interval * 1000);
        m_fanCurveTimer->start();
        applyFanCurve(false);
    }
}

void MainWindow::applyFanCurve() {
    applyFanCurve(false);
}

void MainWindow::applyFanCurve(bool force) {
    if (m_fanCurveEnable == nullptr || !m_fanCurveEnable->isChecked() ||
        m_backend == nullptr || m_fanCurveWidget == nullptr) {
        return;
    }
    const GpuTelemetry telemetry = m_backend->readTelemetry();
    if (!telemetry.valid) {
        return;
    }
    const int temp = telemetry.temperatureC;
    const int percent = evaluateFanCurve(m_fanCurveWidget->curve(), temp);
    const int hysteresis = (m_fanCurveHysteresis != nullptr) ? m_fanCurveHysteresis->value() : 0;
    if (!force && m_lastAppliedTempC >= 0 && qAbs(temp - m_lastAppliedTempC) <= hysteresis) {
        return;
    }
    const GpuCapabilities caps = m_backend->capabilities();
    if (!caps.fanControlSupported || caps.fanCount == 0) {
        return;
    }
    m_inFanCurveApply = true;
    bool anyApplied = false;
    for (int fan = 0; fan < static_cast<int>(caps.fanCount); ++fan) {
        if (handleGpuResult(m_backend->setFanSpeedPercent(fan, percent),
                            {QStringLiteral("fan"), QString::number(fan), QString::number(percent)})) {
            anyApplied = true;
        }
        if (m_fanCurveEnable != nullptr && !m_fanCurveEnable->isChecked()) {
            break;
        }
    }
    m_inFanCurveApply = false;
    if (anyApplied) {
        m_lastAppliedTempC = temp;
        m_lastAppliedFanPercent = percent;
    }
}

void MainWindow::onFanCurveEnabledToggled(bool enabled) {
    if (m_fanCurveTimer == nullptr) {
        return;
    }
    if (enabled) {
        m_lastAppliedTempC = -1;
        m_lastAppliedFanPercent = -1;
        const int intervalSec = (m_fanCurveInterval != nullptr) ? m_fanCurveInterval->value() : 2;
        m_fanCurveTimer->setInterval(intervalSec * 1000);
        m_fanCurveTimer->start();
        applyFanCurve(false);
    } else {
        resetFanCurveToAuto();
    }
    saveFanCurveSettings();
}

void MainWindow::onFanCurvePresetChanged(int index) {
    if (m_fanCurveWidget == nullptr) {
        return;
    }
    m_applyingPreset = true;
    switch (index) {
    case 1:
        m_fanCurveWidget->setCurve(fanCurveQuiet());
        break;
    case 2:
        m_fanCurveWidget->setCurve(fanCurveBalanced());
        break;
    case 3:
        m_fanCurveWidget->setCurve(fanCurveAggressive());
        break;
    default: // 0: Custom — leave the current curve untouched.
        break;
    }
    m_applyingPreset = false;
    rebuildFanCurveTextControls();
    saveFanCurveSettings();
    if (m_fanCurveEnable != nullptr && m_fanCurveEnable->isChecked()) {
        applyFanCurve(true);
    }
}

void MainWindow::onFanCurveIntervalChanged(int seconds) {
    if (m_fanCurveTimer != nullptr) {
        m_fanCurveTimer->setInterval(seconds * 1000);
        if (m_fanCurveEnable != nullptr && m_fanCurveEnable->isChecked()) {
            m_fanCurveTimer->start();
        }
    }
    saveFanCurveSettings();
}

void MainWindow::resetFanCurveToAuto() {
    if (m_fanCurveTimer != nullptr) {
        m_fanCurveTimer->stop();
    }
    m_lastAppliedTempC = -1;
    m_lastAppliedFanPercent = -1;
    if (m_fanCurveEnable != nullptr && m_fanCurveEnable->isChecked()) {
        QSignalBlocker blocker(m_fanCurveEnable);
        m_fanCurveEnable->setChecked(false);
    }
    if (m_backend == nullptr) {
        return;
    }
    const GpuCapabilities caps = m_backend->capabilities();
    if (!caps.fanControlSupported) {
        return;
    }
    for (int fan = 0; fan < static_cast<int>(caps.fanCount); ++fan) {
        handleGpuResult(m_backend->resetFanToAuto(fan),
                        {QStringLiteral("fan-auto"), QString::number(fan)});
    }
}

void MainWindow::applyCoreClockOffset() {
    if (m_backend == nullptr) {
        return;
    }
    const GpuCapabilities caps = m_backend->capabilities();
    if (!caps.coreOffset.supported) {
        return;
    }
    const int offset = qBound(caps.coreOffset.minMHz, m_coreOffsetSpin->value(), caps.coreOffset.maxMHz);
    if (handleGpuResult(m_backend->setCoreClockOffsetMHz(offset),
                        {QStringLiteral("core-offset"), QString::number(offset)})) {
        refreshOffsetSpins();
    }
}

void MainWindow::applyMemClockOffset() {
    if (m_backend == nullptr) {
        return;
    }
    const GpuCapabilities caps = m_backend->capabilities();
    if (!caps.memoryOffset.supported) {
        return;
    }
    const int offset = qBound(caps.memoryOffset.minMHz, m_memOffsetSpin->value(), caps.memoryOffset.maxMHz);
    if (handleGpuResult(m_backend->setMemClockOffsetMHz(offset),
                        {QStringLiteral("mem-offset"), QString::number(offset)})) {
        refreshOffsetSpins();
    }
}

void MainWindow::resetClockOffsets() {
    if (m_backend == nullptr) {
        return;
    }
    if (handleGpuResult(m_backend->resetClockOffsets(), {QStringLiteral("reset-offsets")})) {
        refreshOffsetSpins();
    }
}

void MainWindow::applyPerfMode() {
    if (m_backend == nullptr) {
        return;
    }
    const auto mode = static_cast<GpuPerfMode>(m_perfModeCombo->currentData().toInt());
    handleGpuResult(m_backend->setPerfMode(mode),
                    {QStringLiteral("perf-mode"), QString::number(static_cast<int>(mode))});
}

void MainWindow::resetPerfMode() {
    if (m_backend == nullptr) {
        return;
    }
    handleGpuResult(m_backend->setPerfMode(GpuPerfMode::Adaptive),
                    {QStringLiteral("perf-mode"), QString::number(static_cast<int>(GpuPerfMode::Adaptive))});
}

void MainWindow::onSafeModeToggled(bool enabled) {
    if (m_backend == nullptr) {
        return;
    }
    // Both branches re-prefill (keeping the current values visible) and only
    // the enabled state follows the Safe Mode toggle.
    refreshOffsetSpins();
}

const DisplayOutput* MainWindow::currentDisplayOutput() const {
    if (m_outputCombo == nullptr) {
        return nullptr;
    }
    const QString name = m_outputCombo->currentData().toString();
    if (name.isEmpty()) {
        return nullptr;
    }
    for (const DisplayOutput& candidate : m_outputs) {
        if (candidate.name == name) {
            return &candidate;
        }
    }
    return nullptr;
}

void MainWindow::updateGSyncBadge() {
    if (m_gsyncBadge == nullptr || m_vrrCombo == nullptr) {
        return;
    }
    const int policy = m_vrrCombo->currentData().value<int>();
    const DisplayOutput* output = currentDisplayOutput();
    const bool supported = (output == nullptr) ? true : output->vrrSupported;
    const bool active = supported && (policy == static_cast<int>(VrrPolicy::Always)
                                      || policy == static_cast<int>(VrrPolicy::Automatic));
    const QSignalBlocker blocker(m_gsyncBadge);
    m_gsyncBadge->setChecked(active);
    m_gsyncBadge->setEnabled(supported);
    if (!supported) {
        m_gsyncBadge->setToolTip(tr("VRR not supported by this monitor"));
    } else {
        m_gsyncBadge->setToolTip(tr("G-SYNC Compatible / Adaptive Sync via KDE Wayland"));
    }
    if (active) {
        // NVIDIA green (#76B900) with black bold text.
        m_gsyncBadge->setStyleSheet(QStringLiteral(
            "QPushButton { background-color: #76B900; color: #000000; font-weight: bold;"
            " padding: 2px 10px; border: 1px solid #5a8c00; border-radius: 11px; }"
            "QPushButton:hover { background-color: #8ac000; }"
            "QPushButton:pressed { background-color: #5a8c00; }"));
    } else {
        // Gray pill with white text: VRR disabled or unsupported.
        m_gsyncBadge->setStyleSheet(QStringLiteral(
            "QPushButton { background-color: #757575; color: #ffffff; font-weight: bold;"
            " padding: 2px 10px; border: 1px solid #555555; border-radius: 11px; }"
            "QPushButton:hover { background-color: #8a8a8a; }"
            "QPushButton:disabled { background-color: #555555; color: #aaaaaa; }"
            "QPushButton:disabled:hover { background-color: #555555; }"));
    }
}

void MainWindow::onToggleGSyncBadge(bool checked) {
    if (m_vrrCombo == nullptr) {
        return;
    }
    // Click while off (Never) enables Automatic; click while active
    // (Automatic or Always) disables VRR. The combo signal then re-syncs
    // the badge state, style, and tooltip via updateGSyncBadge().
    const int target = checked ? static_cast<int>(VrrPolicy::Automatic)
                               : static_cast<int>(VrrPolicy::Never);
    const int index = m_vrrCombo->findData(target);
    if (index >= 0) {
        m_vrrCombo->setCurrentIndex(index);
    }
}

void MainWindow::populateResolutionCombo(const DisplayOutput* output) {
    if (m_resolutionCombo == nullptr || output == nullptr) {
        return;
    }
    const QSignalBlocker blocker(m_resolutionCombo);
    m_resolutionCombo->clear();

    struct Resolution {
        int width = 0;
        int height = 0;
    };
    std::vector<Resolution> resolutions;
    QSet<qint64> seen;
    for (const DisplayMode& mode : output->availableModes) {
        if (mode.width <= 0 || mode.height <= 0) {
            continue;
        }
        const qint64 key = resolutionKey(mode.width, mode.height);
        if (!seen.contains(key)) {
            seen.insert(key);
            resolutions.push_back({mode.width, mode.height});
        }
    }
    std::sort(resolutions.begin(), resolutions.end(),
              [](const Resolution& a, const Resolution& b) {
                  return resolutionKey(a.width, a.height) < resolutionKey(b.width, b.height);
              });

    int currentIndex = -1;
    for (int i = 0; i < static_cast<int>(resolutions.size()); ++i) {
        const Resolution& res = resolutions[static_cast<std::size_t>(i)];
        m_resolutionCombo->addItem(resolutionLabel(res.width, res.height),
                                   QStringLiteral("%1x%2").arg(res.width).arg(res.height));
        if (res.width == output->width && res.height == output->height) {
            currentIndex = i;
        }
    }
    if (currentIndex >= 0) {
        m_resolutionCombo->setCurrentIndex(currentIndex);
    } else if (m_resolutionCombo->count() > 0) {
        m_resolutionCombo->setCurrentIndex(0);
    }
}

void MainWindow::populateRefreshCombo(const DisplayOutput* output) {
    if (m_refreshCombo == nullptr || output == nullptr || m_resolutionCombo == nullptr) {
        return;
    }
    int wantedWidth = -1;
    int wantedHeight = -1;
    const QStringList parts = m_resolutionCombo->currentData().toString().split(QLatin1Char('x'));
    if (parts.size() == 2) {
        bool okWidth = false;
        bool okHeight = false;
        wantedWidth = parts.at(0).toInt(&okWidth);
        wantedHeight = parts.at(1).toInt(&okHeight);
        if (!okWidth || !okHeight) {
            wantedWidth = -1;
            wantedHeight = -1;
        }
    }

    const QSignalBlocker blocker(m_refreshCombo);
    m_refreshCombo->clear();
    int currentIdIndex = -1;
    int currentRateIndex = -1;
    for (const DisplayMode& mode : output->availableModes) {
        if (wantedWidth >= 0 && (mode.width != wantedWidth || mode.height != wantedHeight)) {
            continue;
        }
        const int index = m_refreshCombo->count();
        m_refreshCombo->addItem(QStringLiteral("%1 Hz").arg(QString::number(mode.refreshRateHz, 'f', 2)),
                                mode.id);
        if (mode.id == output->currentModeId) {
            currentIdIndex = index;
        } else if (currentRateIndex < 0 && qAbs(mode.refreshRateHz - output->refreshRateHz) < 0.01) {
            currentRateIndex = index;
        }
    }
    if (currentIdIndex >= 0) {
        m_refreshCombo->setCurrentIndex(currentIdIndex);
    } else if (currentRateIndex >= 0) {
        m_refreshCombo->setCurrentIndex(currentRateIndex);
    } else if (m_refreshCombo->count() > 0) {
        m_refreshCombo->setCurrentIndex(0);
    }
}

void MainWindow::refreshOutputs() {
    if (m_kde == nullptr || m_outputCombo == nullptr) {
        return;
    }
    std::vector<DisplayOutput> outputs;
    const KdeResult result = m_kde->listOutputs(outputs);
    if (!result.ok) {
        reportKdeResult(this, result);
        return;
    }

    const QString previousName = m_outputCombo->currentData().toString();

    m_outputs = outputs;
    {
        const QSignalBlocker blocker(m_outputCombo);
        m_outputCombo->clear();
        for (const DisplayOutput& output : m_outputs) {
            if (!output.connected) {
                continue;
            }
            m_outputCombo->addItem(output.name, output.name);
        }
        int selectedIndex = -1;
        if (!previousName.isEmpty()) {
            selectedIndex = m_outputCombo->findData(previousName);
        }
        if (selectedIndex < 0 && m_outputCombo->count() > 0) {
            selectedIndex = 0;
        }
        if (selectedIndex >= 0) {
            m_outputCombo->setCurrentIndex(selectedIndex);
        }
    }

    if (m_outputCombo->currentIndex() >= 0) {
        onOutputChanged(m_outputCombo->currentIndex());
    } else {
        if (m_resolutionCombo != nullptr) {
            const QSignalBlocker blocker(m_resolutionCombo);
            m_resolutionCombo->clear();
        }
        if (m_refreshCombo != nullptr) {
            const QSignalBlocker blocker(m_refreshCombo);
            m_refreshCombo->clear();
        }
    }
}

void MainWindow::onOutputChanged(int index) {
    if (index < 0 || m_outputCombo == nullptr) {
        return;
    }
    const QString name = m_outputCombo->itemData(index).toString();
    const DisplayOutput* output = nullptr;
    for (const DisplayOutput& candidate : m_outputs) {
        if (candidate.name == name) {
            output = &candidate;
            break;
        }
    }
    if (output == nullptr) {
        return;
    }

    populateResolutionCombo(output);
    populateRefreshCombo(output);

    if (m_scaleSpin != nullptr && m_scaleSlider != nullptr) {
        const QSignalBlocker spinBlocker(m_scaleSpin);
        const QSignalBlocker sliderBlocker(m_scaleSlider);
        m_scaleSpin->setValue(qRound(output->scale * 100.0));
    }

    int rotation = output->rotation;
    if (rotation != 1 && rotation != 2 && rotation != 4 && rotation != 8) {
        rotation = 1;
    }
    if (m_rotationGroup != nullptr) {
        QToolButton* target = qobject_cast<QToolButton*>(m_rotationGroup->button(rotation));
        for (QToolButton* button : m_rotationButtons) {
            const QSignalBlocker blocker(button);
            button->setChecked(button == target);
        }
    }

    if (m_hdrCheck != nullptr) {
        const QSignalBlocker blocker(m_hdrCheck);
        m_hdrCheck->setChecked(output->hdrEnabled);
    }
    if (m_wcgCheck != nullptr) {
        const QSignalBlocker blocker(m_wcgCheck);
        m_wcgCheck->setChecked(output->wideColorGamut);
    }
    if (m_iccLineEdit != nullptr) {
        const QSignalBlocker blocker(m_iccLineEdit);
        m_iccLineEdit->setText(output->iccProfilePath);
    }
    if (m_sdrSpin != nullptr && m_sdrSlider != nullptr) {
        const QSignalBlocker spinBlocker(m_sdrSpin);
        const QSignalBlocker sliderBlocker(m_sdrSlider);
        m_sdrSpin->setValue(output->sdrBrightness);
    }
    if (m_vrrCombo != nullptr) {
        const QSignalBlocker blocker(m_vrrCombo);
        const int vrrIndex = m_vrrCombo->findData(output->vrrPolicy);
        if (vrrIndex >= 0) {
            m_vrrCombo->setCurrentIndex(vrrIndex);
        }
    }
    updateGSyncBadge();
}

void MainWindow::applyDisplaySettings() {
    if (m_kde == nullptr || m_outputCombo == nullptr || m_outputCombo->count() == 0) {
        return;
    }
    const QString name = m_outputCombo->currentData().toString();
    if (name.isEmpty() || currentDisplayOutput() == nullptr) {
        refreshOutputs();
        return;
    }

    // Take a fresh snapshot so only genuinely changed parameters are sent.
    std::vector<DisplayOutput> freshOutputs;
    const KdeResult readResult = m_kde->listOutputs(freshOutputs);
    if (!readResult.ok) {
        reportKdeResult(this, readResult);
        return;
    }
    const DisplayOutput* fresh = nullptr;
    for (const DisplayOutput& candidate : freshOutputs) {
        if (candidate.name == name) {
            fresh = &candidate;
            break;
        }
    }
    if (fresh == nullptr) {
        refreshOutputs();
        return;
    }
    const DisplayOutput previousSnapshot = *fresh;

    DisplayOutput desired = previousSnapshot;
    if (m_refreshCombo != nullptr && m_refreshCombo->count() > 0) {
        const QString modeId = m_refreshCombo->currentData().toString();
        if (!modeId.isEmpty()) {
            desired.currentModeId = modeId;
        }
    }
    if (m_scaleSpin != nullptr) {
        desired.scale = m_scaleSpin->value() / 100.0;
    }
    if (m_rotationGroup != nullptr) {
        const int checkedId = m_rotationGroup->checkedId();
        if (checkedId > 0) {
            desired.rotation = checkedId;
        }
    }
    if (m_hdrCheck != nullptr) {
        desired.hdrEnabled = m_hdrCheck->isChecked();
    }
    if (m_sdrSpin != nullptr) {
        desired.sdrBrightness = m_sdrSpin->value();
    }
    if (m_wcgCheck != nullptr) {
        desired.wideColorGamut = m_wcgCheck->isChecked();
    }
    if (m_iccLineEdit != nullptr) {
        desired.iccProfilePath = m_iccLineEdit->text().trimmed();
    }
    if (m_vrrCombo != nullptr && m_vrrCombo->count() > 0) {
        desired.vrrPolicy = m_vrrCombo->currentData().toInt();
    }

    const auto differs = [](const DisplayOutput& a, const DisplayOutput& b) {
        return a.currentModeId != b.currentModeId || qAbs(a.scale - b.scale) > 1e-9 ||
               a.rotation != b.rotation || a.posX != b.posX || a.posY != b.posY ||
               a.hdrEnabled != b.hdrEnabled || a.sdrBrightness != b.sdrBrightness ||
               a.wideColorGamut != b.wideColorGamut || a.vrrPolicy != b.vrrPolicy ||
               a.iccProfilePath != b.iccProfilePath;
    };
    if (!differs(previousSnapshot, desired)) {
        refreshOutputs();
        return;
    }

    const KdeResult result = m_kde->applyChanges(previousSnapshot, desired);
    if (!result.ok) {
        reportKdeResult(this, result);
        return;
    }
    RevertConfirmDialog::confirmWithAutoRevert(
        tr("Display settings applied for %1.").arg(name),
        []() {}, // already applied via applyChanges
        [this, previousSnapshot]() { m_kde->applySnapshot(previousSnapshot); },
        this);
    // Re-read the real state so the whole UI realigns, whether kept or reverted.
    refreshOutputs();
}

void MainWindow::resetDisplaySettings() {
    if (m_kde == nullptr) {
        return;
    }
    refreshOutputs();
}

void MainWindow::refreshColorStatus() {
    if (m_color == nullptr) {
        return;
    }
    bool available = false;
    if (m_color->isNightLightAvailable(available).ok) {
        m_colorAvailabilityLabel->setText(tr("Night Light availability: %1")
                                              .arg(available ? tr("available") : tr("not available")));
    } else {
        m_colorAvailabilityLabel->setText(tr("Night Light availability: unknown"));
    }

    bool active = false;
    if (m_color->isNightLightActive(active).ok) {
        m_colorStatusLabel->setText(tr("Night Light: %1").arg(active ? tr("active") : tr("inactive")));
    } else {
        m_colorStatusLabel->setText(tr("Night Light: unknown"));
    }

    NightLightConfig config;
    if (m_color->readNightLightConfig(config).ok && m_nightLightModeCombo != nullptr
        && m_daySpin != nullptr && m_daySlider != nullptr && m_nightSpin != nullptr && m_nightSlider != nullptr) {
        const QSignalBlocker comboBlocker(m_nightLightModeCombo);
        m_nightLightModeCombo->setCurrentIndex(m_nightLightModeCombo->findData(static_cast<int>(config.mode)));
        const QSignalBlocker dayBlocker(m_daySpin);
        const QSignalBlocker daySliderBlocker(m_daySlider);
        m_daySpin->setValue(qBound(KdeColorService::kMinTemperatureK, config.dayTemperature,
                                   KdeColorService::kMaxTemperatureK));
        m_daySlider->setValue(m_daySpin->value());
        const QSignalBlocker nightBlocker(m_nightSpin);
        const QSignalBlocker nightSliderBlocker(m_nightSlider);
        m_nightSpin->setValue(qBound(KdeColorService::kMinTemperatureK, config.nightTemperature,
                                     KdeColorService::kMaxTemperatureK));
        m_nightSlider->setValue(m_nightSpin->value());
        return;
    }
    // Fall back to the live temperature for the night control only.
    int kelvin = KdeColorService::kDefaultTemperatureK;
    if (m_color->readCurrentTemperature(kelvin).ok && m_nightSpin != nullptr && m_nightSlider != nullptr) {
        const QSignalBlocker nightBlocker(m_nightSpin);
        const QSignalBlocker nightSliderBlocker(m_nightSlider);
        m_nightSpin->setValue(kelvin);
        m_nightSlider->setValue(kelvin);
    }
}

void MainWindow::previewTemperature() {
    if (m_color == nullptr || m_nightSpin == nullptr) {
        return;
    }
    const int kelvin = qBound(KdeColorService::kMinTemperatureK, m_nightSpin->value(),
                              KdeColorService::kMaxTemperatureK);
    reportColorResult(this, m_color->previewTemperature(kelvin));
}

void MainWindow::applyNightLightConfig() {
    if (m_color == nullptr || m_nightLightModeCombo == nullptr || m_daySpin == nullptr || m_nightSpin == nullptr) {
        return;
    }
    NightLightConfig previous;
    const ColorResult readResult = m_color->readNightLightConfig(previous);
    if (!readResult.ok) {
        reportColorResult(this, readResult);
        return;
    }
    NightLightConfig desired;
    desired.mode = static_cast<NightLightMode>(m_nightLightModeCombo->currentData().toInt());
    desired.dayTemperature = qBound(KdeColorService::kMinTemperatureK, m_daySpin->value(),
                                    KdeColorService::kMaxTemperatureK);
    desired.nightTemperature = qBound(KdeColorService::kMinTemperatureK, m_nightSpin->value(),
                                      KdeColorService::kMaxTemperatureK);
    if (desired == previous) {
        refreshColorStatus();
        return;
    }
    // Apply once, up front. The dialog's apply lambda is a no-op (it would
    // otherwise apply a second time); its revert lambda restores `previous`
    // through the same no-restart applyConfig path.
    const ColorResult applyResult = m_color->applyConfig(desired);
    if (!applyResult.ok) {
        reportColorResult(this, applyResult);
        return;
    }
    RevertConfirmDialog::confirmWithAutoRevert(
        tr("Night Light settings applied."),
        []() {}, // already applied via applyConfig
        [this, previous]() { m_color->applyConfig(previous); },
        this);
    // Let the service's ~250 ms preview fallback settle, then re-sync the
    // controls from the live state.
    QTimer::singleShot(300, this, [this]() { refreshColorStatus(); });
}

void MainWindow::stopPreviewColor() {
    if (m_color == nullptr) {
        return;
    }
    reportColorResult(this, m_color->stopPreview());
}

} // namespace nvwayland
