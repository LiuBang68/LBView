#ifndef LOGICWAVEITEM_H
#define LOGICWAVEITEM_H

#include <QQuickPaintedItem>
#include <QVariantMap>
#include <QColor>
#include <QVector>

class LogicManager;

// 逻辑分析仪波形绘制控件：自绘通道标签、时间标尺、波形与协议解码色块，
// 支持滚轮缩放、拖拽平移、悬停时间读数。
// 通道行默认铺满整个波形区（默认行高 = 八通道铺满时的单通道高度）；
// 在某通道标签区上下拖动只调整该通道行高，双击恢复默认；fitRows() 让当前显示的通道平分铺满。
// 测量标线：每个通道可各自拥有多组 A/B 标线（单通道测量），点击两下放置、可拖动并自动吸附信号跳变沿。
class LogicWaveItem : public QQuickPaintedItem
{
    Q_OBJECT
    Q_PROPERTY(QObject *logic READ logic WRITE setLogic NOTIFY logicChanged)
    Q_PROPERTY(QVariantMap colors READ colors WRITE setColors NOTIFY colorsChanged)
    Q_PROPERTY(double viewStart READ viewStart NOTIFY viewChanged)
    Q_PROPERTY(double viewEnd READ viewEnd NOTIFY viewChanged)
    Q_PROPERTY(bool rowsFit READ rowsFit NOTIFY rowHeightChanged)
    Q_PROPERTY(bool markersVisible READ markersVisible NOTIFY markersChanged)
    Q_PROPERTY(bool placingMarkers READ placingMarkers NOTIFY markersChanged)
    Q_PROPERTY(int selectedChannel READ selectedChannel NOTIFY selectedChannelChanged)
    Q_PROPERTY(QVariantList measurements READ measurements NOTIFY markersChanged)

public:
    explicit LogicWaveItem(QQuickItem *parent = nullptr);

    QObject *logic() const;
    void setLogic(QObject *logic);
    QVariantMap colors() const { return m_colors; }
    void setColors(const QVariantMap &colors);
    double viewStart() const { return m_viewStart; }
    double viewEnd() const { return m_viewEnd; }
    bool rowsFit() const { return m_fitRows; }
    bool markersVisible() const { return !m_markerSets.isEmpty(); }
    bool placingMarkers() const { return m_placeMode; }
    int selectedChannel() const { return m_selectedChannel; }
    // 供 QML 绘制 Logic 风格测量卡片：通道、区间坐标、卡片位置与统计值
    QVariantList measurements() const;

    void paint(QPainter *painter) override;

    Q_INVOKABLE void zoomIn();
    Q_INVOKABLE void zoomOut();
    Q_INVOKABLE void zoomFit();
    Q_INVOKABLE void zoomAt(double factor, double centerFraction);
    Q_INVOKABLE void ensureSampleVisible(quint64 sample);
    // 自适应：所有显示中的通道平分波形区高度（铺满整个波形区）
    Q_INVOKABLE void fitRows();
    // 恢复所有通道为默认行高（并退出自适应）
    Q_INVOKABLE void resetRowHeight();
    // 仅恢复某一个通道的默认行高
    Q_INVOKABLE void resetChannelHeight(int ch);
    // 进入标线放置模式：鼠标出现竖线，点第一下定 A、同通道再点一下定 B；不会清除已有标线
    Q_INVOKABLE void addMarkers();
    // 同上，但只允许在该通道行内放置
    Q_INVOKABLE void addMarkersForChannel(int ch);
    // 取消正在进行的放置（保留已有标线）
    Q_INVOKABLE void cancelPlacement();
    // 清除全部标线（并退出放置模式）
    Q_INVOKABLE void clearMarkers();
    // 清除某一通道上的全部标线
    Q_INVOKABLE void clearChannelMarkers(int ch);
    Q_INVOKABLE bool hasMarkersOnChannel(int ch) const;
    Q_INVOKABLE void selectChannel(int ch);
    // 测量卡片操作：修改注释 / 切换颜色 / 删除整组
    Q_INVOKABLE void setMarkerComment(int idx, const QString &text);
    Q_INVOKABLE void setMarkerColor(int idx, int colorIndex);
    Q_INVOKABLE void removeMarkerSet(int idx);

signals:
    void logicChanged();
    void colorsChanged();
    void viewChanged();
    void rowHeightChanged();
    void markersChanged();
    void selectedChannelChanged();
    // 右键点击通道（channel >= 0）或背景（channel == -1）；x/y 为控件内坐标
    void channelMenuRequested(int channel, double x, double y);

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
    struct RowGeom {
        int ch = 0;
        double y = 0.0; // 相对控件顶部的 y
        double h = 0.0;
        double yHigh = 0.0;
        double yLow = 0.0;
    };

    // 一组 A/B 标线（仅作用于一个通道行）；expanded 表示信息卡是否展开
    struct MarkerSet {
        int channel = -1;
        double a = -1.0; // 采样点位置，保证 a <= b
        double b = -1.0;
        bool expanded = false;
        int colorIndex = 0;
        QString comment;
    };

    void onDataReset();
    void onDataChanged();
    void setView(double start, double end);
    double plotLeft() const { return 132.0; }
    double plotWidth() const { return qMax(1.0, width() - plotLeft() - 8.0); }
    double rulerHeight() const { return 26.0; }
    double plotHeight() const { return qMax(0.0, height() - rulerHeight()); }
    double sampleAtX(double x) const;
    QColor color(const char *key, const QColor &fallback) const;
    int rowIndexAtY(double y) const;
    const RowGeom *rowForChannel(int ch) const;
    int channelAt(const QPointF &pos) const;
    // 命中测试：返回 1=A, 2=B；setIndex 输出所属标线组下标
    int markerAt(const QPointF &pos, int *setIndex = nullptr) const;
    // 命中某组标线的区间色块（不含 A/B 边缘），返回组下标，未命中 -1
    int intervalAt(const QPointF &pos) const;
    double snapSample(int ch, double raw) const;
    void ensureChannelState();
    void armMarkers(int channelLock);
    void discardAllMarkers();
    void layoutRows(const QVector<int> &chans, double availH);
    void materializeFitHeights();
    void loadRowHeights();
    void saveRowHeights();
    double channelStoredHeight(int ch) const;

    LogicManager *m_logic = nullptr;
    QVariantMap m_colors;
    double m_viewStart = 0.0;
    double m_viewEnd = 0.0;
    bool m_dragging = false;
    double m_pressX = 0.0;
    double m_pressStart = 0.0;
    double m_pressEnd = 0.0;
    double m_hoverX = -1.0;
    double m_hoverY = -1.0;
    quint64 m_lastCount = 0;

    static constexpr double kMinRowHeight = 16.0;
    static constexpr double kMaxRowHeight = 2000.0;
    static constexpr int kMaxMarkerSets = 32;

    // 每个通道的单独行高（0 表示使用默认行高）
    double m_chanHeights[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    bool m_fitRows = false; // 自适应铺满
    QVector<RowGeom> m_rows; // paint 时更新，供命中测试与绘制共用

    // 多组测量标线（每组只属于一个通道）
    QVector<MarkerSet> m_markerSets;
    int m_activeSet = -1;     // 正在拖动的标线组下标
    int m_draggingMarker = 0; // 1 = A, 2 = B

    // 放置模式：“点两下”创建新的一组标线，不清除已有组
    bool m_placeMode = false;
    int m_placeChannel = -1;    // 锁定的通道（-1 = 任意通道，第一下点击决定）
    int m_pendingChannel = -1;  // 已点第一下、等待第二下的通道
    double m_pendingA = -1.0;

    int m_selectedChannel = -1; // 当前选中的通道（点击通道标签选中）
    bool m_labelMoved = false;  // 标签区按下后是否发生了拖动（用于区分单击选中与拖动行高）

    bool m_resizingRows = false;
    int m_resizeChan = -1;
    double m_pressY = 0.0;
    double m_startRowH = 0.0;
    double m_resizeOtherH = 0.0;
    bool m_cursorInLabels = false;
};

#endif // LOGICWAVEITEM_H
