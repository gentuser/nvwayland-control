#pragma once

#include "core/GpuTypes.hpp"

#include <QWidget>

class QLabel;
class QProgressBar;

#if HAS_QT_CHARTS
#include <QChart>
class QChartView;
class QLineSeries;
class QValueAxis;
#endif

namespace nvwayland {

class DashboardWidget : public QWidget {
    Q_OBJECT
public:
    explicit DashboardWidget(QWidget* parent = nullptr);

    // Push one telemetry sample. Invalid samples are shown as "no data".
    void pushTelemetry(const GpuTelemetry& telemetry);

    // Set the power-limit scaling for the power progress bar and power chart
    // Y-axis (0 disables the bar scaling and uses a default chart range).
    void setPowerLimitWatts(double watts);

private:
    QLabel* m_gpuNameLabel = nullptr;
    QLabel* m_temperatureLabel = nullptr;
    QLabel* m_powerLabel = nullptr;
    QLabel* m_clockLabel = nullptr;
    QLabel* m_memoryLabel = nullptr;
    QLabel* m_fanLabel = nullptr;
    QLabel* m_uuidLabel = nullptr;
    QLabel* m_cudaCoresLabel = nullptr;
    QLabel* m_vbiosLabel = nullptr;
    QLabel* m_memoryInterfaceLabel = nullptr;
    QLabel* m_gpuUtilizationLabel = nullptr;
    QLabel* m_videoEngineLabel = nullptr;
    QLabel* m_pciLabel = nullptr;
    QLabel* m_irqLabel = nullptr;
    QLabel* m_memoryClockLabel = nullptr;
    QLabel* m_pciIdsLabel = nullptr;
    QLabel* m_maxPcieLabel = nullptr;
    QLabel* m_pcieSpeedLabel = nullptr;
    QLabel* m_pcieThroughputLabel = nullptr;
    QLabel* m_persistenceLabel = nullptr;
    QLabel* m_resizableBarLabel = nullptr;

    QProgressBar* m_temperatureBar = nullptr;
    QProgressBar* m_powerBar = nullptr;
    QProgressBar* m_memoryBar = nullptr;

    double m_powerLimitWatts = 0.0; // 0 => power bar disabled / not scaled

#if HAS_QT_CHARTS
    static constexpr int kHistoryWindow = 120;
    QChart* m_temperatureChart = nullptr;
    QChart* m_powerChart = nullptr;
    QChart* m_clockChart = nullptr;
    QLineSeries* m_temperatureSeries = nullptr;
    QLineSeries* m_powerSeries = nullptr;
    QLineSeries* m_clockSeries = nullptr;
    QValueAxis* m_temperatureAxisX = nullptr;
    QValueAxis* m_powerAxisX = nullptr;
    QValueAxis* m_clockAxisX = nullptr;
    QValueAxis* m_temperatureAxisY = nullptr;
    QValueAxis* m_powerAxisY = nullptr;
    QValueAxis* m_clockAxisY = nullptr;
    int m_sampleIndex = 0;
#endif
};

} // namespace nvwayland
