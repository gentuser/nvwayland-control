#include "ui/FanCurveWidget.hpp"

#include <QFont>
#include <QMouseEvent>
#include <QPainter>
#include <QPointF>
#include <QToolTip>

#include <algorithm>

namespace nvwayland {

namespace {

constexpr int kLeftInset = 36;
constexpr int kRightInset = 12;
constexpr int kTopInset = 12;
constexpr int kBottomInset = 28;

} // namespace

FanCurveWidget::FanCurveWidget(QWidget* parent)
    : QWidget(parent)
{
    setMinimumSize(300, 220);
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setFocusPolicy(Qt::NoFocus);
}

void FanCurveWidget::setCurve(const FanCurve& curve)
{
    FanCurve cleaned;
    cleaned.reserve(curve.size());
    for (const FanCurvePoint& p : curve) {
        FanCurvePoint c;
        c.tempC = std::clamp(p.tempC, kMinTempC, kMaxTempC);
        c.fanPercent = std::clamp(p.fanPercent, kMinFanPercent, kMaxFanPercent);
        if (!cleaned.empty() && cleaned.back().tempC >= c.tempC) {
            continue; // keep strictly increasing tempC
        }
        cleaned.push_back(c);
    }
    m_curve = std::move(cleaned);
    if (m_curve.empty()) {
        m_curve = fanCurveBalanced();
    }
    update();
    // Intentionally no curveChanged emission: callers (presets, textual
    // rebuild) set the curve themselves and handle downstream updates.
}

void FanCurveWidget::setCurrentTemperature(int tempC, int fanPercent)
{
    m_hasLive = true;
    m_liveTempC = std::clamp(tempC, kMinTempC, kMaxTempC);
    m_liveFanPercent = std::clamp(fanPercent, kMinFanPercent, kMaxFanPercent);
    update();
}

QRect FanCurveWidget::plotRect() const
{
    const int w = width() - kLeftInset - kRightInset;
    const int h = height() - kTopInset - kBottomInset;
    if (w <= 0 || h <= 0) {
        return QRect(0, 0, 0, 0);
    }
    return QRect(kLeftInset, kTopInset, w, h);
}

QPointF FanCurveWidget::pointToPixel(const FanCurvePoint& p) const
{
    const QRect rect = plotRect();
    if (rect.width() <= 0 || rect.height() <= 0) {
        return QPointF();
    }
    const double xFrac = static_cast<double>(p.tempC - kMinTempC)
        / static_cast<double>(kMaxTempC - kMinTempC);
    const double yFrac = static_cast<double>(p.fanPercent - kMinFanPercent)
        / static_cast<double>(kMaxFanPercent - kMinFanPercent);
    return QPointF(rect.x() + xFrac * rect.width(),
                   rect.y() + rect.height() * (1.0 - yFrac));
}

FanCurvePoint FanCurveWidget::pixelToPoint(const QPointF& pos) const
{
    const QRect rect = plotRect();
    if (rect.width() <= 0 || rect.height() <= 0) {
        return FanCurvePoint{};
    }
    const double xFrac = std::clamp((pos.x() - rect.x()) / rect.width(), 0.0, 1.0);
    const double yFrac = std::clamp((pos.y() - rect.y()) / rect.height(), 0.0, 1.0);
    FanCurvePoint p;
    p.tempC = kMinTempC + static_cast<int>(xFrac * (kMaxTempC - kMinTempC) + 0.5);
    p.fanPercent = kMinFanPercent
        + static_cast<int>((1.0 - yFrac) * (kMaxFanPercent - kMinFanPercent) + 0.5);
    return p;
}

int FanCurveWidget::pointAt(const QPointF& pos) const
{
    int best = -1;
    double bestDist2 = static_cast<double>(kPointHitRadius * kPointHitRadius);
    for (std::size_t i = 0; i < m_curve.size(); ++i) {
        const double d = (pointToPixel(m_curve[i]) - pos).manhattanLength();
        const double d2 = d * d;
        if (d2 <= bestDist2) {
            bestDist2 = d2;
            best = static_cast<int>(i);
        }
    }
    return best;
}

void FanCurveWidget::emitCurveChanged()
{
    emit curveChanged(m_curve);
}

void FanCurveWidget::updateDragTooltip(const FanCurvePoint& p)
{
    const QString text = QStringLiteral("%1°C -> %2%").arg(p.tempC).arg(p.fanPercent);
    const QRect rect = plotRect();
    QPointF anchor = pointToPixel(p);
    if (anchor.isNull()) {
        anchor = mapToGlobal(QPoint(0, 0));
    } else {
        anchor = mapToGlobal(QPoint(static_cast<int>(anchor.x()), static_cast<int>(anchor.y())));
    }
    QToolTip::showText(anchor.toPoint(), text, this);
    (void)rect;
}

void FanCurveWidget::paintEvent(QPaintEvent* /*event*/)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const QPalette& pal = palette();
    const QRect rect = plotRect();

    painter.fillRect(rect, pal.color(QPalette::Base));

    // Axis ticks and labels.
    QFont axisFont = painter.font();
    axisFont.setPointSize(9);
    painter.setFont(axisFont);
    painter.setPen(pal.color(QPalette::Text));

    QColor gridColor = pal.color(QPalette::Mid);
    QPen gridPen(gridColor);
    gridPen.setStyle(Qt::SolidLine);
    gridPen.setWidth(1);
    gridColor.setAlpha(80);
    gridPen.setColor(gridColor);
    painter.setPen(gridPen);

    for (int temp = kMinTempC; temp <= kMaxTempC; temp += 10) {
        const double x = rect.x()
            + static_cast<double>(temp - kMinTempC)
                / static_cast<double>(kMaxTempC - kMinTempC) * rect.width();
        painter.drawLine(QPointF(x, rect.y()), QPointF(x, rect.y() + rect.height()));
        painter.setPen(pal.color(QPalette::Text));
        painter.drawText(QRectF(x - 20, rect.y() + rect.height() + 4, 40, 14),
                         Qt::AlignCenter, QString::number(temp) + QStringLiteral("°C"));
        painter.setPen(gridPen);
    }
    for (int fan = kMinFanPercent; fan <= kMaxFanPercent; fan += 20) {
        const double y = rect.y() + rect.height() * (1.0 - fan / 100.0);
        painter.drawLine(QPointF(rect.x(), y), QPointF(rect.x() + rect.width(), y));
        painter.setPen(pal.color(QPalette::Text));
        painter.drawText(QRectF(rect.x() - 34, y - 7, 30, 14),
                         Qt::AlignRight | Qt::AlignVCenter, QString::number(fan) + QStringLiteral("%"));
        painter.setPen(gridPen);
    }

    // Border around plot.
    painter.setPen(pal.color(QPalette::Mid));
    painter.drawRect(rect);

    if (m_curve.empty()) {
        return;
    }

    // Curve polyline.
    painter.setPen(QPen(pal.color(QPalette::Highlight), 2));
    painter.setBrush(Qt::NoBrush);
    for (std::size_t i = 1; i < m_curve.size(); ++i) {
        painter.drawLine(pointToPixel(m_curve[i - 1]), pointToPixel(m_curve[i]));
    }
    // Points.
    painter.setBrush(pal.color(QPalette::Highlight));
    painter.setPen(pal.color(QPalette::Text));
    for (const FanCurvePoint& p : m_curve) {
        painter.drawEllipse(pointToPixel(p), 4, 4);
    }

    // Live indicator: vertical line at current temp and dot on curve.
    if (m_hasLive && rect.width() > 0) {
        const double x = rect.x()
            + static_cast<double>(m_liveTempC - kMinTempC)
                / static_cast<double>(kMaxTempC - kMinTempC) * rect.width();
        QPen livePen(pal.color(QPalette::Text));
        livePen.setStyle(Qt::DashLine);
        painter.setPen(livePen);
        painter.drawLine(QPointF(x, rect.y()), QPointF(x, rect.y() + rect.height()));
        const int liveFan = m_curve.empty() ? m_liveFanPercent
                                            : evaluateFanCurve(m_curve, m_liveTempC);
        painter.setPen(pal.color(QPalette::Text));
        painter.setBrush(pal.color(QPalette::Highlight));
        painter.drawEllipse(QPointF(x, rect.y() + rect.height() * (1.0 - liveFan / 100.0)), 5, 5);
    }
}

void FanCurveWidget::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::RightButton) {
        const int idx = pointAt(event->position());
        if (idx >= 0 && m_curve.size() > static_cast<std::size_t>(kMinPoints)) {
            m_curve.erase(m_curve.begin() + idx);
            emitCurveChanged();
            update();
        }
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton) {
        const int idx = pointAt(event->position());
        if (idx >= 0) {
            m_dragIndex = idx;
            m_dragOffset = event->position() - pointToPixel(m_curve[static_cast<std::size_t>(idx)]);
            setCursor(Qt::ClosedHandCursor);
            updateDragTooltip(m_curve[static_cast<std::size_t>(idx)]);
            update();
        }
    }
}

void FanCurveWidget::mouseMoveEvent(QMouseEvent* event)
{
    if (m_dragIndex >= 0 && m_dragIndex < static_cast<int>(m_curve.size())) {
        FanCurvePoint next = pixelToPoint(event->position() - m_dragOffset);
        const std::size_t i = static_cast<std::size_t>(m_dragIndex);
        const int loTemp = (i == 0) ? kMinTempC : m_curve[i - 1].tempC + 1;
        const int hiTemp = (i + 1 == m_curve.size()) ? kMaxTempC : m_curve[i + 1].tempC - 1;
        if (loTemp <= hiTemp) {
            next.tempC = std::clamp(next.tempC, loTemp, hiTemp);
        } else {
            next.tempC = m_curve[i].tempC; // neighbours adjacent: fan only
        }
        m_curve[i] = next;
        updateDragTooltip(next);
        update();
        return;
    }
    if (pointAt(event->position()) >= 0) {
        setCursor(Qt::PointingHandCursor);
    } else {
        setCursor(Qt::ArrowCursor);
    }
}

void FanCurveWidget::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton && m_dragIndex >= 0) {
        m_dragIndex = -1;
        setCursor(Qt::ArrowCursor);
        QToolTip::hideText();
        emitCurveChanged();
        update();
    }
}

void FanCurveWidget::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton) {
        return;
    }
    const QRect rect = plotRect();
    if (rect.isEmpty() || !rect.contains(event->position().toPoint())) {
        return;
    }
    if (pointAt(event->position()) >= 0) {
        return;
    }
    if (m_curve.size() >= static_cast<std::size_t>(kMaxPoints)) {
        return;
    }
    FanCurvePoint p = pixelToPoint(event->position());
    // Avoid duplicate temp.
    for (const FanCurvePoint& existing : m_curve) {
        if (existing.tempC == p.tempC) {
            return;
        }
    }
    const auto it = std::lower_bound(m_curve.begin(), m_curve.end(), p.tempC,
        [](const FanCurvePoint& a, int temp) { return a.tempC < temp; });
    const std::size_t idx = static_cast<std::size_t>(it - m_curve.begin());
    if (idx > 0 && m_curve[idx - 1].tempC >= p.tempC) {
        return;
    }
    if (idx < m_curve.size() && m_curve[idx].tempC <= p.tempC) {
        return;
    }
    m_curve.insert(it, p);
    emitCurveChanged();
    update();
}

} // namespace nvwayland
