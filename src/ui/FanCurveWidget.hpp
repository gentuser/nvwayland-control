#pragma once

#include "core/GpuTypes.hpp"

#include <QWidget>

class QMouseEvent;
class QPaintEvent;

namespace nvwayland {

class FanCurveWidget : public QWidget {
    Q_OBJECT
public:
    explicit FanCurveWidget(QWidget* parent = nullptr);

    FanCurve curve() const { return m_curve; }
    void setCurve(const FanCurve& curve);
    void setCurrentTemperature(int tempC, int fanPercent);

signals:
    void curveChanged(const FanCurve& curve);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;

private:
    static constexpr int kMinTempC = 20;
    static constexpr int kMaxTempC = 100;
    static constexpr int kMinFanPercent = 0;
    static constexpr int kMaxFanPercent = 100;
    static constexpr int kMinPoints = 2;
    static constexpr int kMaxPoints = 8;
    static constexpr int kPointHitRadius = 8; // px

    QRect plotRect() const;
    QPointF pointToPixel(const FanCurvePoint& p) const;
    FanCurvePoint pixelToPoint(const QPointF& pos) const;
    int pointAt(const QPointF& pos) const;
    void emitCurveChanged();
    void updateDragTooltip(const FanCurvePoint& p);

    FanCurve m_curve;
    bool m_hasLive = false;
    int m_liveTempC = 0;
    int m_liveFanPercent = 0;
    int m_dragIndex = -1;
    QPointF m_dragOffset;
};

} // namespace nvwayland
