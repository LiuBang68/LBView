#pragma once

#include <QQuickPaintedItem>
#include <QVariantMap>
#include <QPointF>

class PlotEngine;

// 实时波形绘制控件（VOFA+ 风格）：多通道折线、整数刻度网格、自动 Y、悬停读数，
// 时间轴最右侧为 0 ms、向左为负毫秒；滚轮缩放（以鼠标位置为锚点）、左键拖动平移
// （自动关闭跟随）、双击自适应显示全部；支持 Y 辅助线（参考线）与最新采样点标注。
class PlotView : public QQuickPaintedItem
{
    Q_OBJECT
    Q_PROPERTY(QObject *engine READ engine WRITE setEngine NOTIFY engineChanged)
    Q_PROPERTY(QVariantMap colors READ colors WRITE setColors NOTIFY colorsChanged)
    Q_PROPERTY(bool follow READ follow NOTIFY viewChanged)
    Q_PROPERTY(double span READ span NOTIFY viewChanged)

public:
    explicit PlotView(QQuickItem *parent = nullptr);

    QObject *engine() const;
    void setEngine(QObject *engine);
    QVariantMap colors() const { return m_colors; }
    void setColors(const QVariantMap &colors);
    bool follow() const { return m_follow; }
    double span() const { return m_spanMs; }

    void paint(QPainter *painter) override;
    Q_INVOKABLE void resetView();

signals:
    void engineChanged();
    void colorsChanged();
    void viewChanged();

protected:
    void wheelEvent(QWheelEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void hoverMoveEvent(QHoverEvent *event) override;
    void hoverLeaveEvent(QHoverEvent *event) override;
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;

private:
    static constexpr double kMinSpanMs = 100.0;
    static constexpr double kMaxSpanMs = 600000.0;

    double leftMargin() const { return 64.0; }
    double rightMargin() const { return 12.0; }
    double topMargin() const { return 12.0; }
    double bottomMargin() const { return 26.0; }
    double plotW() const { return qMax(1.0, width() - leftMargin() - rightMargin()); }
    double plotH() const { return qMax(1.0, height() - topMargin() - bottomMargin()); }
    double viewEndMs() const;
    QColor color(const char *key, const QColor &fallback) const;
    static double niceStep(double span, int maxTicks);
    int lowerBoundTime(double tMs) const;
    int upperBoundTime(double tMs) const;
    int nearestIndex(double tMs) const;

    PlotEngine *m_engine = nullptr;
    QVariantMap m_colors;
    double m_spanMs = 2000.0;
    bool m_follow = true;
    double m_endMs = 2000.0;
    bool m_dragging = false;
    bool m_dragMoved = false;
    double m_pressX = 0.0;
    double m_pressEndMs = 0.0;
    double m_hoverX = -1.0;
    double m_hoverY = -1.0;
};
