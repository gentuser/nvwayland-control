#include "ui/DashboardWidget.hpp"

#include <QFormLayout>
#include <QGridLayout>
#include <QLabel>
#include <QPainter>
#include <QProgressBar>
#include <QStringList>
#include <QScrollArea>
#include <QVBoxLayout>
#include <QtMath>

#include <algorithm>
#include <tuple>
#include <utility>

#if HAS_QT_CHARTS
#include <QChartView>
#include <QGuiApplication>
#include <QLineSeries>
#include <QStyleHints>
#include <QValueAxis>
#endif

namespace nvwayland {

DashboardWidget::DashboardWidget(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);

    m_gpuNameLabel = new QLabel(tr("No GPU detected"), this);
    layout->addWidget(m_gpuNameLabel);

    auto* form = new QFormLayout();
    m_temperatureLabel = new QLabel(tr("— °C"), this);
    m_powerLabel = new QLabel(tr("— W"), this);
    m_clockLabel = new QLabel(tr("— MHz"), this);
    m_memoryLabel = new QLabel(tr("— MB"), this);
    m_fanLabel = new QLabel(tr("— %"), this);
    m_uuidLabel = new QLabel(tr("N/A"), this);
    m_cudaCoresLabel = new QLabel(tr("N/A"), this);
    m_vbiosLabel = new QLabel(tr("N/A"), this);
    m_memoryInterfaceLabel = new QLabel(tr("N/A"), this);
    m_gpuUtilizationLabel = new QLabel(tr("N/A"), this);
    m_videoEngineLabel = new QLabel(tr("N/A"), this);
    m_pciLabel = new QLabel(tr("N/A"), this);
    m_irqLabel = new QLabel(tr("N/A"), this);
    m_memoryClockLabel = new QLabel(tr("— MHz"), this);
    m_pciIdsLabel = new QLabel(tr("N/A"), this);
    m_maxPcieLabel = new QLabel(tr("N/A"), this);
    m_pcieSpeedLabel = new QLabel(tr("N/A"), this);
    m_pcieThroughputLabel = new QLabel(tr("N/A"), this);
    m_persistenceLabel = new QLabel(tr("N/A"), this);
    m_resizableBarLabel = new QLabel(tr("N/A"), this);
    form->addRow(tr("Temperature"), m_temperatureLabel);
    form->addRow(tr("Power draw"), m_powerLabel);
    form->addRow(tr("GPU clock"), m_clockLabel);
    form->addRow(tr("Memory clock"), m_memoryClockLabel);
    form->addRow(tr("Memory used"), m_memoryLabel);
    form->addRow(tr("Fan speed"), m_fanLabel);
    form->addRow(tr("GPU UUID"), m_uuidLabel);
    form->addRow(tr("CUDA cores"), m_cudaCoresLabel);
    form->addRow(tr("VBIOS version"), m_vbiosLabel);
    form->addRow(tr("Memory interface"), m_memoryInterfaceLabel);
    form->addRow(tr("GPU utilization"), m_gpuUtilizationLabel);
    form->addRow(tr("Video engine"), m_videoEngineLabel);
    form->addRow(tr("PCIe"), m_pciLabel);
    form->addRow(tr("PCI vendor/device"), m_pciIdsLabel);
    form->addRow(tr("Max PCIe"), m_maxPcieLabel);
    form->addRow(tr("PCIe speed"), m_pcieSpeedLabel);
    form->addRow(tr("PCIe throughput"), m_pcieThroughputLabel);
    form->addRow(tr("Persistence mode"), m_persistenceLabel);
    form->addRow(tr("Resizable BAR (SAM)"), m_resizableBarLabel);
    form->addRow(tr("IRQ"), m_irqLabel);
    layout->addLayout(form);

    auto* bars = new QGridLayout();
    m_temperatureBar = new QProgressBar(this);
    m_temperatureBar->setRange(0, 100);
    m_powerBar = new QProgressBar(this);
    m_powerBar->setRange(0, 100);
    m_memoryBar = new QProgressBar(this);
    m_memoryBar->setRange(0, 100);
    bars->addWidget(new QLabel(tr("Temperature"), this), 0, 0);
    bars->addWidget(m_temperatureBar, 0, 1);
    bars->addWidget(new QLabel(tr("Power"), this), 1, 0);
    bars->addWidget(m_powerBar, 1, 1);
    bars->addWidget(new QLabel(tr("Memory"), this), 2, 0);
    bars->addWidget(m_memoryBar, 2, 1);
    layout->addLayout(bars);

#if HAS_QT_CHARTS
    auto* scrollArea = new QScrollArea(this);
    scrollArea->setWidgetResizable(true);
    auto* scrollContent = new QWidget(scrollArea);
    auto* chartLayout = new QVBoxLayout(scrollContent);
    scrollArea->setWidget(scrollContent);
    layout->addWidget(scrollArea);

    const bool darkTheme =
        qApp->styleHints()->colorScheme() == Qt::ColorScheme::Dark;
    auto makeChart = [chartLayout, darkTheme](const QString& title, double yMin,
                                              double yMax) {
        auto* chart = new QChart();
        chart->setTitle(title);
        if (darkTheme) {
            chart->setTheme(QChart::ChartThemeDark);
        }
        chart->legend()->hide();
        auto* series = new QLineSeries(chart);
        chart->addSeries(series);
        auto* axisX = new QValueAxis(chart);
        auto* axisY = new QValueAxis(chart);
        chart->addAxis(axisX, Qt::AlignBottom);
        chart->addAxis(axisY, Qt::AlignLeft);
        series->attachAxis(axisX);
        series->attachAxis(axisY);
        axisX->setRange(0, kHistoryWindow - 1);
        axisY->setRange(yMin, yMax);
        auto* view = new QChartView(chart, chartLayout->parentWidget());
        view->setRenderHint(QPainter::Antialiasing);
        view->setMinimumHeight(200);
        view->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
        chartLayout->addWidget(view);
        return std::tuple(chart, series, axisX, axisY);
    };

    auto [tChart, tSeries, tAxisX, tAxisY] = makeChart(tr("Temperature history (°C)"), 0.0, 100.0);
    m_temperatureChart = tChart;
    m_temperatureSeries = tSeries;
    m_temperatureAxisX = tAxisX;
    m_temperatureAxisY = tAxisY;
    auto [pChart, pSeries, pAxisX, pAxisY] =
        makeChart(tr("Power history (W)"), 0.0, m_powerLimitWatts > 0.0 ? m_powerLimitWatts : 500.0);
    m_powerChart = pChart;
    m_powerSeries = pSeries;
    m_powerAxisX = pAxisX;
    m_powerAxisY = pAxisY;
    auto [cChart, cSeries, cAxisX, cAxisY] = makeChart(tr("Clock history (MHz)"), 0.0, 2500.0);
    m_clockChart = cChart;
    m_clockSeries = cSeries;
    m_clockAxisX = cAxisX;
    m_clockAxisY = cAxisY;
#endif
}

void DashboardWidget::pushTelemetry(const GpuTelemetry& telemetry) {
    if (!telemetry.valid) {
        m_gpuNameLabel->setText(tr("No GPU telemetry available"));
        m_temperatureLabel->setText(tr("— °C"));
        m_powerLabel->setText(tr("— W"));
        m_clockLabel->setText(tr("— MHz"));
        m_memoryLabel->setText(tr("— MB"));
        m_fanLabel->setText(tr("— %"));
        m_uuidLabel->setText(tr("N/A"));
        m_cudaCoresLabel->setText(tr("N/A"));
        m_vbiosLabel->setText(tr("N/A"));
        m_memoryInterfaceLabel->setText(tr("N/A"));
        m_gpuUtilizationLabel->setText(tr("N/A"));
        m_videoEngineLabel->setText(tr("N/A"));
        m_pciLabel->setText(tr("N/A"));
        m_irqLabel->setText(tr("N/A"));
        m_memoryClockLabel->setText(tr("— MHz"));
        m_pciIdsLabel->setText(tr("N/A"));
        m_maxPcieLabel->setText(tr("N/A"));
        m_pcieSpeedLabel->setText(tr("N/A"));
        m_pcieThroughputLabel->setText(tr("N/A"));
        m_persistenceLabel->setText(tr("N/A"));
        m_resizableBarLabel->setText(tr("N/A"));
        m_temperatureBar->setValue(0);
        m_powerBar->setValue(0);
        m_memoryBar->setValue(0);
        return;
    }

    m_gpuNameLabel->setText(QString::fromStdString(telemetry.deviceName).isEmpty()
                                 ? tr("Unknown GPU")
                                 : QString::fromStdString(telemetry.deviceName));
    m_temperatureLabel->setText(tr("%1 °C").arg(telemetry.temperatureC));
    m_powerLabel->setText(tr("%1 W").arg(telemetry.powerWatts, 0, 'f', 1));
    m_clockLabel->setText(tr("%1 MHz").arg(telemetry.coreClockMHz));
    const int memoryPercent = telemetry.memoryTotalMB > 0
                                  ? qBound(0, static_cast<int>(100 * telemetry.memoryUsedMB /
                                                               telemetry.memoryTotalMB),
                                           100)
                                  : 0;
    m_memoryLabel->setText(tr("%1 / %2 MB (%3 %)")
                               .arg(telemetry.memoryUsedMB)
                               .arg(telemetry.memoryTotalMB)
                               .arg(memoryPercent));
    if (telemetry.fanSpeedsPercent.size() > 1) {
        QStringList fanTexts;
        for (std::size_t i = 0; i < telemetry.fanSpeedsPercent.size(); ++i) {
            fanTexts << tr("Fan %1: %2%").arg(static_cast<int>(i))
                                        .arg(telemetry.fanSpeedsPercent[i]);
        }
        m_fanLabel->setText(fanTexts.join(QStringLiteral(", ")));
    } else {
        m_fanLabel->setText(tr("%1 %").arg(telemetry.fanSpeedPercent));
    }
    m_uuidLabel->setText(telemetry.uuid ? QString::fromStdString(*telemetry.uuid) : tr("N/A"));
    m_cudaCoresLabel->setText(telemetry.cudaCores ? tr("%1").arg(*telemetry.cudaCores) : tr("N/A"));
    m_vbiosLabel->setText(QString::fromStdString(telemetry.vbiosVersion).isEmpty()
                               ? tr("N/A")
                               : QString::fromStdString(telemetry.vbiosVersion));
    m_memoryInterfaceLabel->setText(
        telemetry.memoryBusWidthBits ? tr("%1-bit").arg(*telemetry.memoryBusWidthBits) : tr("N/A"));
    m_gpuUtilizationLabel->setText(
        telemetry.gpuUtilizationPercent ? tr("%1 %").arg(*telemetry.gpuUtilizationPercent) : tr("N/A"));
    if (telemetry.encoderUtilizationPercent && telemetry.decoderUtilizationPercent) {
        m_videoEngineLabel->setText(tr("Enc %1 %, Dec %2 %")
                                        .arg(*telemetry.encoderUtilizationPercent)
                                        .arg(*telemetry.decoderUtilizationPercent));
    } else if (telemetry.encoderUtilizationPercent) {
        m_videoEngineLabel->setText(tr("Enc %1 %").arg(*telemetry.encoderUtilizationPercent));
    } else if (telemetry.decoderUtilizationPercent) {
        m_videoEngineLabel->setText(tr("Dec %1 %").arg(*telemetry.decoderUtilizationPercent));
    } else {
        m_videoEngineLabel->setText(tr("N/A"));
    }
    if (telemetry.pciBusId.empty()) {
        m_pciLabel->setText(tr("N/A"));
    } else if (telemetry.pcieGen > 0 && telemetry.pcieWidth > 0) {
        m_pciLabel->setText(tr("%1 (Gen %2 x%3)").arg(QString::fromStdString(telemetry.pciBusId))
                                              .arg(telemetry.pcieGen)
                                              .arg(telemetry.pcieWidth));
    } else {
        m_pciLabel->setText(QString::fromStdString(telemetry.pciBusId));
    }
    m_irqLabel->setText(telemetry.irq ? tr("%1").arg(*telemetry.irq) : tr("N/A"));
    m_memoryClockLabel->setText(telemetry.memoryClockMHz > 0
                                    ? tr("%1 MHz").arg(telemetry.memoryClockMHz)
                                    : tr("— MHz"));
    if (telemetry.pciVendorId && telemetry.pciDeviceId) {
        m_pciIdsLabel->setText(
            tr("0x%1 / 0x%2").arg(*telemetry.pciVendorId, 4, 16, QChar('0'))
                              .arg(*telemetry.pciDeviceId, 4, 16, QChar('0')));
    } else {
        m_pciIdsLabel->setText(tr("N/A"));
    }
    if (telemetry.maxPcieGen && telemetry.maxPcieLinkWidth) {
        m_maxPcieLabel->setText(
            tr("Gen %1 x%2").arg(*telemetry.maxPcieGen).arg(*telemetry.maxPcieLinkWidth));
    } else {
        m_maxPcieLabel->setText(tr("N/A"));
    }
    m_pcieSpeedLabel->setText(telemetry.pcieLinkSpeedGTs
                                  ? tr("%1 GT/s").arg(*telemetry.pcieLinkSpeedGTs, 0, 'f', 1)
                                  : tr("N/A"));
    if (telemetry.pcieTxKBps && telemetry.pcieRxKBps) {
        m_pcieThroughputLabel->setText(
            tr("Tx %1 KB/s, Rx %2 KB/s")
                .arg(static_cast<unsigned long long>(*telemetry.pcieTxKBps))
                .arg(static_cast<unsigned long long>(*telemetry.pcieRxKBps)));
    } else {
        m_pcieThroughputLabel->setText(tr("N/A"));
    }
    m_persistenceLabel->setText(telemetry.persistenceMode ? tr("On") : tr("Off"));
    if (telemetry.resizableBarEnabled && telemetry.bar1SizeMB) {
        if (*telemetry.resizableBarEnabled && *telemetry.bar1SizeMB >= 1024) {
            m_resizableBarLabel->setText(tr("Enabled (BAR1 %1 GB)").arg(*telemetry.bar1SizeMB / 1024));
        } else if (*telemetry.resizableBarEnabled) {
            m_resizableBarLabel->setText(tr("Enabled (BAR1 %1 MB)").arg(*telemetry.bar1SizeMB));
        } else {
            m_resizableBarLabel->setText(tr("Disabled (BAR1 %1 MB)").arg(*telemetry.bar1SizeMB));
        }
    } else {
        m_resizableBarLabel->setText(tr("N/A"));
    }

    m_temperatureBar->setValue(telemetry.temperatureC);
    if (m_powerLimitWatts > 0.0) {
        const int pct = static_cast<int>(100.0 * telemetry.powerWatts / m_powerLimitWatts);
        m_powerBar->setValue(qBound(0, pct, 100));
    } else {
        m_powerBar->setValue(0);
    }
    if (telemetry.memoryTotalMB > 0) {
        const int pct = static_cast<int>(100 * telemetry.memoryUsedMB / telemetry.memoryTotalMB);
        m_memoryBar->setValue(qBound(0, pct, 100));
    } else {
        m_memoryBar->setValue(0);
    }

#if HAS_QT_CHARTS
    auto pushSeries = [this](QLineSeries* series, QValueAxis* axisX, double value) {
        series->append(m_sampleIndex, value);
        while (series->count() > kHistoryWindow) {
            series->remove(0);
        }
        if (axisX) {
            axisX->setRange(std::max(0, m_sampleIndex - kHistoryWindow + 1), m_sampleIndex);
        }
    };
    pushSeries(m_temperatureSeries, m_temperatureAxisX, telemetry.temperatureC);
    pushSeries(m_powerSeries, m_powerAxisX, telemetry.powerWatts);
    pushSeries(m_clockSeries, m_clockAxisX, telemetry.coreClockMHz);
    ++m_sampleIndex;
#endif
}

void DashboardWidget::setPowerLimitWatts(double watts) {
    m_powerLimitWatts = watts;
#if HAS_QT_CHARTS
    if (m_powerAxisY) {
        m_powerAxisY->setRange(0.0, watts > 0.0 ? watts : 500.0);
    }
#endif
}

} // namespace nvwayland
