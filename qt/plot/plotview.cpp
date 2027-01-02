#include "plotview.h"
#include "plotengine.h"

#include <QPainter>
#include <QPolygonF>
#include <QCursor>
#include <QFontMetrics>
#include <QWheelEvent>
#include <QMouseEvent>
#include <QHoverEvent>
#include <cmath>
#include <limits>

PlotView::PlotView(QQuickItem *parent)
    : QQuickPaintedItem(parent)
{
    setAcceptHoverEvents(true);
    setAcceptedMouseButtons(Qt::LeftButton);
    setCursor(QCursor(Qt::CrossCursor));
}

QObject *PlotView::engine() const
{
    return m_engine;
}

void PlotView::setEngine(QObject *engineObj)
{
    PlotEngine *e = qobject_cast<PlotEngine *>(engineObj);
    if (m_engine == e)
        return;
    if (m_engine)
        disconnect(m_engine, nullptr, this, nullptr);
    m_engine = e;
    if (m_engine) {
        connect(m_engine, &PlotEngine::dataUpdated, this, [this]() { update(); });
        connect(m_engine, &PlotEngine::configChanged, this, [this]() { update(); });
    }
    resetView();
    emit engineChanged();
    update();
}

void PlotView::setColors(const QVariantMap &colors)
{
    if (m_colors == colors)
        return;
    m_colors = colors;
    emit colorsChanged();
    update();
}

QColor PlotView::color(const char *key, const QColor &fallback) const
{
    const QVariant v = m_colors.value(QString::fromLatin1(key));
    if (v.isValid()) {
        const QColor c = v.value<QColor>();
        if (c.isValid())
            return c;
        const QColor s(v.toString());
        if (s.isValid())
            return s;
    }
    return fallback;
}

double PlotView::viewEndMs() const
{
    if (!m_engine)
        return m_spanMs;
    if (m_follow)
        return m_engine->latestTimeMs();
    return m_endMs;
}

double PlotView::niceStep(double span, int maxTicks)
{
    if (!(span > 0.0))
        return 1.0;
    double mag = 1.0; // 始终为 >= 1 的整数步长，保证刻度标签都是整数
    for (int k = 0; k < 12; ++k) {
        for (double mul : {1.0, 2.0, 5.0}) {
            const double s = mul * mag;
            if (span / s <= double(maxTicks))
                return s;
        }
        mag *= 10.0;
    }
    return mag;
}

int PlotView::lowerBoundTime(double tMs) const
{
    const int count = m_engine ? m_engine->frameCount() : 0;
    int lo = 0, hi = count;
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        if (m_engine->timeMsAt(mid) < tMs)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

int PlotView::upperBoundTime(double tMs) const
{
    const int count = m_engine ? m_engine->frameCount() : 0;
    int lo = 0, hi = count;
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        if (m_engine->timeMsAt(mid) <= tMs)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

int PlotView::nearestIndex(double tMs) const
{
    const int count = m_engine ? m_engine->frameCount() : 0;
    if (count <= 0)
        return -1;
    int lo = 0, hi = count - 1;
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        if (m_engine->timeMsAt(mid) < tMs)
            lo = mid + 1;
        else
            hi = mid;
    }
    int best = lo;
    if (lo > 0
            && std::abs(m_engine->timeMsAt(lo - 1) - tMs) <= std::abs(m_engine->timeMsAt(lo) - tMs))
        best = lo - 1;
    return best;
}

void PlotView::resetView()
{
    m_follow = true;
    if (m_engine && m_engine->frameCount() > 0) {
        const double first = m_engine->timeMsAt(0);
        const double latest = m_engine->latestTimeMs();
        const double dur = qMax(0.0, latest - first);
        if (dur < 500.0)
            m_spanMs = 1000.0;
        else
            m_spanMs = qBound(500.0, dur * 1.05 + 50.0, kMaxSpanMs);
        m_endMs = latest;
    } else {
        m_spanMs = 2000.0;
        m_endMs = m_spanMs;
    }
    emit viewChanged();
    update();
}

void PlotView::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry)
{
    QQuickPaintedItem::geometryChange(newGeometry, oldGeometry);
    update();
}

void PlotView::paint(QPainter *p)
{
    if (!p || width() < 10 || height() < 10)
        return;

    const QColor cGrid = color("borderSoft", QColor("#1D2C45"));
    const QColor cText = color("textMuted", QColor("#93A7C4"));
    const QColor cFaint = color("textFaint", QColor("#5B6B85"));
    const QColor cMain = color("textMain", QColor("#E8F0FB"));
    const QColor cCard = color("bgCard", QColor("#111D33"));
    const QColor cAccent = color("accent", QColor("#22D3EE"));

    const double L = leftMargin();
    const double T = topMargin();
    const double PW = plotW();
    const double PH = plotH();
    const double R = L + PW;
    const double B = T + PH;
    const double span = m_spanMs;

    int total = 0, count = 0, channels = 0;
    if (m_engine) {
        total = m_engine->totalFrames();
        count = m_engine->frameCount();
        channels = m_engine->channelCount();
    }
    const double viewEnd = viewEndMs();
    const double viewStart = viewEnd - span;

    int iStart = 0;
    int iEnd = -1;
    if (m_engine && count > 0) {
        const int lb = lowerBoundTime(viewStart);
        iStart = qMax(0, lb - 1);
        const int ub = upperBoundTime(viewEnd);
        iEnd = qMin(count - 1, ub);
    }

    // ===== 自动 Y 范围（吸附到整数刻度，避免标签抖动） =====
    double yMin = 0.0, yMax = 0.0;
    bool hasY = false;
    if (m_engine && iEnd >= iStart) {
        const int visCount = iEnd - iStart + 1;
        const int yStep = qMax(1, visCount / 2000);
        for (int ch = 0; ch < channels && ch < PlotEngine::kMaxChannels; ++ch) {
            if (!m_engine->channelVisible(ch))
                continue;
            for (int i = iStart; i <= iEnd; i += yStep) {
                const float v = m_engine->valueAt(i, ch);
                if (!std::isfinite(v))
                    continue;
                if (!hasY) {
                    yMin = yMax = double(v);
                    hasY = true;
                } else {
                    yMin = qMin(yMin, double(v));
                    yMax = qMax(yMax, double(v));
                }
            }
        }
        if (hasY) {
            if (yMax - yMin < 1e-9 * qMax(1.0, qAbs(yMax))) {
                const double pad = qMax(0.5, qAbs(yMin) * 0.1);
                yMin -= pad;
                yMax += pad;
            } else {
                const double pad = (yMax - yMin) * 0.08;
                yMin -= pad;
                yMax += pad;
            }
        }
    }
    if (!hasY) {
        yMin = -1.0;
        yMax = 1.0;
    } else if (yMax - yMin < 1e-9 * qMax(1.0, qAbs(yMax))) {
        const double pad = qMax(1.0, qAbs(yMin) * 0.1);
        yMin -= pad;
        yMax += pad;
    }
    const double yStep = niceStep(yMax - yMin, 6);
    yMin = std::floor(yMin / yStep) * yStep;
    yMax = std::ceil(yMax / yStep) * yStep;
    if (yMax - yMin < yStep * 0.5)
        yMax = yMin + yStep;
    const double yRange = qMax(1e-12, yMax - yMin);

    // 坐标轴字体/度量只构造一次（paint 每帧调用）
    static const QFont axisFont = [] {
        QFont f(QStringLiteral("Consolas"));
        f.setPixelSize(10);
        return f;
    }();
    static const QFontMetrics fm(axisFont);
    p->setFont(axisFont);

    // ===== 网格与刻度 =====
    p->setRenderHint(QPainter::Antialiasing, false);
    const int yTicks = int(std::llround((yMax - yMin) / yStep));
    for (int k = 0; k <= yTicks; ++k) {
        const double yv = yMin + yStep * k;
        const double y = B - (yv - yMin) / yRange * PH;
        p->setPen(QPen(cGrid, 1, Qt::DotLine));
        p->drawLine(QPointF(L, y), QPointF(R, y));
        p->setPen(cFaint);
        p->drawText(QRectF(2, y - 8, L - 8, 16), Qt::AlignRight | Qt::AlignVCenter,
                    QString::number(qint64(std::llround(yv))));
    }
    // 时间轴：最右侧 0 ms，向左为负毫秒
    const double xStep = niceStep(span, 6);
    const int xTicks = int(std::floor(span / xStep + 1e-9));
    for (int k = 0; k <= xTicks; ++k) {
        const double rel = -double(k) * xStep;
        const double x = R + rel / span * PW;
        p->setPen(QPen(cGrid, 1, Qt::DotLine));
        p->drawLine(QPointF(x, T), QPointF(x, B));
        p->setPen(cFaint);
        const QString xl = (k == 0) ? QStringLiteral("0 ms")
                                    : QString::number(qint64(std::llround(rel)));
        int align = Qt::AlignHCenter;
        if (k == 0)
            align = Qt::AlignRight;
        else if (x <= L + 6)
            align = Qt::AlignLeft;
        p->drawText(QRectF(x - 45, B + 5, 90, 16), align | Qt::AlignVCenter, xl);
    }
    p->setPen(QPen(cGrid, 1));
    p->drawRect(QRectF(L, T, PW, PH));

    // ===== 波形曲线（裁剪到绘图区） =====
    p->save();
    p->setClipRect(QRectF(L, T, PW, PH));
    if (m_engine && iEnd >= iStart) {
        const int visCount = iEnd - iStart + 1;
        const int drawStep = qMax(1, visCount / qMax(1, int(PW * 2)));
        p->setRenderHint(QPainter::Antialiasing, true);
        for (int ch = 0; ch < channels && ch < PlotEngine::kMaxChannels; ++ch) {
            if (!m_engine->channelVisible(ch))
                continue;
            p->setPen(QPen(PlotEngine::channelColor(ch), 1.6));
            QPolygonF poly;
            poly.reserve(visCount / drawStep + 4);
            auto flushPoly = [&]() {
                if (poly.size() >= 2)
                    p->drawPolyline(poly);
                else if (poly.size() == 1)
                    p->drawEllipse(poly.first(), 1.6, 1.6);
                poly.clear();
            };
            for (int i = iStart; i <= iEnd; i += drawStep) {
                const float v = m_engine->valueAt(i, ch);
                if (!std::isfinite(v)) {
                    flushPoly();
                    continue;
                }
                const double t = m_engine->timeMsAt(i);
                const double px = L + (t - viewStart) / span * PW;
                const double py = B - (double(v) - yMin) / yRange * PH;
                poly.append(QPointF(px, py));
            }
            flushPoly();
        }
    }
    p->restore();

    // ===== 悬停十字与读数 =====
    if (m_engine && count > 0 && m_hoverX >= L && m_hoverX <= R
            && m_hoverY >= T && m_hoverY <= B) {
        const double tv = viewStart + (m_hoverX - L) / PW * span;
        const int idx = nearestIndex(tv);
        if (idx >= 0) {
            const double frameT = m_engine->timeMsAt(idx);
            const double px = L + (frameT - viewStart) / span * PW;

            QColor dash = cAccent;
            dash.setAlpha(150);
            p->setRenderHint(QPainter::Antialiasing, false);
            p->setPen(QPen(dash, 1, Qt::DashLine));
            p->drawLine(QPointF(px, T), QPointF(px, B));

            QStringList lines;
            lines << QStringLiteral("t=%1 ms  N=%2")
                         .arg(qint64(std::llround(frameT - viewEnd)))
                         .arg(idx + (total - count));
            QVector<QColor> lineColors;
            lineColors << cText;
            for (int ch = 0; ch < channels && ch < PlotEngine::kMaxChannels; ++ch) {
                if (!m_engine->channelVisible(ch))
                    continue;
                const float v = m_engine->valueAt(idx, ch);
                if (lines.size() >= 11)
                    break;
                if (std::isfinite(v)) {
                    lines << QStringLiteral("CH%1  %2").arg(ch).arg(double(v), 0, 'g', 5);
                    lineColors << PlotEngine::channelColor(ch);
                    const double py = B - (double(v) - yMin) / yRange * PH;
                    p->setRenderHint(QPainter::Antialiasing, true);
                    p->setPen(Qt::NoPen);
                    p->setBrush(PlotEngine::channelColor(ch));
                    p->drawEllipse(QPointF(px, py), 2.6, 2.6);
                } else {
                    lines << QStringLiteral("CH%1  —").arg(ch);
                    lineColors << cFaint;
                }
            }
            int boxW = 0;
            for (const QString &s : lines)
                boxW = qMax(boxW, fm.horizontalAdvance(s));
            boxW += 18;
            const int boxH = lines.size() * 14 + 10;
            double tx = px + 10;
            if (tx + boxW > R - 4)
                tx = px - boxW - 10;
            tx = qMax(L + 4, tx);
            double ty = m_hoverY - boxH * 0.5;
            ty = qBound(T + 4, ty, B - boxH - 4);
            p->setPen(QPen(cGrid, 1));
            QColor bg = cCard;
            bg.setAlpha(235);
            p->setBrush(bg);
            p->drawRoundedRect(QRectF(tx, ty, boxW, boxH), 6, 6);
            for (int i = 0; i < lines.size(); ++i) {
                p->setPen(lineColors.value(i, cMain));
                p->drawText(QPointF(tx + 9, ty + 15 + i * 14), lines.at(i));
            }
        }
    }
}

void PlotView::wheelEvent(QWheelEvent *event)
{
    if (!m_engine) {
        event->ignore();
        return;
    }
    const double dy = event->angleDelta().y();
    if (dy == 0.0) {
        event->ignore();
        return;
    }
    const double factor = dy > 0 ? 0.8 : 1.25;
    const double newSpan = qBound(kMinSpanMs, m_spanMs * factor, kMaxSpanMs);
    if (qFuzzyCompare(newSpan, m_spanMs)) {
        event->accept();
        return;
    }
    const double frac = qBound(0.0, (event->position().x() - leftMargin()) / plotW(), 1.0);
    if (m_follow) {
        m_spanMs = newSpan;
    } else {
        const double first = m_engine->frameCount() > 0 ? m_engine->timeMsAt(0) : 0.0;
        const double latest = m_engine->latestTimeMs();
        const double anchor = (m_endMs - m_spanMs) + frac * m_spanMs;
        m_spanMs = newSpan;
        const double maxEnd = qMax(latest, first + newSpan);
        m_endMs = qBound(first + newSpan, anchor - frac * newSpan + newSpan, maxEnd);
    }
    emit viewChanged();
    update();
    event->accept();
}

void PlotView::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && m_engine && m_hoverX >= leftMargin()
            && m_hoverX <= leftMargin() + plotW() && m_hoverY >= topMargin()
            && m_hoverY <= topMargin() + plotH()) {
        m_dragging = true;
        m_dragMoved = false;
        m_pressX = event->position().x();
        m_pressEndMs = viewEndMs();
        setCursor(QCursor(Qt::ClosedHandCursor));
        event->accept();
        return;
    }
    QQuickPaintedItem::mousePressEvent(event);
}

void PlotView::mouseMoveEvent(QMouseEvent *event)
{
    if (m_dragging && m_engine) {
        const double dx = event->position().x() - m_pressX;
        if (std::abs(dx) > 3.0) {
            m_dragMoved = true;
            m_follow = false;
            const double first = m_engine->frameCount() > 0 ? m_engine->timeMsAt(0) : 0.0;
            const double latest = m_engine->latestTimeMs();
            const double maxEnd = qMax(latest, first + m_spanMs);
            m_endMs = qBound(first + m_spanMs, m_pressEndMs - dx / plotW() * m_spanMs, maxEnd);
            m_hoverX = -1.0;
            emit viewChanged();
            update();
        }
        event->accept();
        return;
    }
    QQuickPaintedItem::mouseMoveEvent(event);
}

void PlotView::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && m_dragging) {
        m_dragging = false;
        m_dragMoved = false;
        setCursor(QCursor(Qt::CrossCursor));
        event->accept();
        return;
    }
    QQuickPaintedItem::mouseReleaseEvent(event);
}

void PlotView::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        resetView();
        event->accept();
        return;
    }
    QQuickPaintedItem::mouseDoubleClickEvent(event);
}

void PlotView::hoverMoveEvent(QHoverEvent *event)
{
    if (!m_engine) {
        QQuickPaintedItem::hoverMoveEvent(event);
        return;
    }
    m_hoverX = event->position().x();
    m_hoverY = event->position().y();
    if (!m_dragging && m_engine->frameCount() > 0)
        update();
    QQuickPaintedItem::hoverMoveEvent(event);
}

void PlotView::hoverLeaveEvent(QHoverEvent *event)
{
    m_hoverX = -1.0;
    m_hoverY = -1.0;
    update();
    QQuickPaintedItem::hoverLeaveEvent(event);
}
