#include "logicwaveitem.h"
#include "logicmanager.h"
#include "logicmeasure.h"

#include <QHoverEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QSettings>
#include <QMap>
#include <QWheelEvent>
#include <QFontMetrics>
#include <QPolygonF>
#include <QCursor>
#include <QGuiApplication>
#include <algorithm>
#include <cmath>

namespace {

const QColor kChannelColors[8] = {
    QColor("#E07A5F"), QColor("#3D9A7E"), QColor("#D9A441"), QColor("#8E7CC3"),
    QColor("#4A90D9"), QColor("#D96C8A"), QColor("#2AA198"), QColor("#B08968")
};

QColor withAlpha(QColor c, int alpha)
{
    c.setAlpha(alpha);
    return c;
}

// 绘制用字体/度量只构造一次：paint() 里每帧重复构造 QFont/QFontMetrics 会产生可观的临时开销
const QFont &fontConsolas(int pixelSize, bool bold = false)
{
    static const QFont f10 = [] { QFont f(QStringLiteral("Consolas")); f.setPixelSize(10); return f; }();
    static const QFont f10b = [] { QFont f(QStringLiteral("Consolas")); f.setPixelSize(10); f.setBold(true); return f; }();
    static const QFont f11 = [] { QFont f(QStringLiteral("Consolas")); f.setPixelSize(11); return f; }();
    static const QFont f13b = [] { QFont f(QStringLiteral("Consolas")); f.setPixelSize(13); f.setBold(true); return f; }();
    if (pixelSize == 10)
        return bold ? f10b : f10;
    if (pixelSize == 11)
        return f11;
    return f13b;
}

const QFont &fontYahei(int pixelSize, bool bold = false)
{
    static const QFont f10 = [] { QFont f(QStringLiteral("Microsoft YaHei UI")); f.setPixelSize(10); return f; }();
    static const QFont f11b = [] { QFont f(QStringLiteral("Microsoft YaHei UI")); f.setPixelSize(11); f.setBold(true); return f; }();
    return (pixelSize == 10 && !bold) ? f10 : f11b;
}

const QFontMetrics &metricsConsolas10()
{
    static const QFontMetrics fm(fontConsolas(10));
    return fm;
}

const QFontMetrics &metricsConsolas11()
{
    static const QFontMetrics fm(fontConsolas(11));
    return fm;
}

const QFontMetrics &metricsYahei10()
{
    static const QFontMetrics fm(fontYahei(10));
    return fm;
}

// 绘制测量括号（|◄──►| 样式），x0..x1 会被裁剪到 [clipL, clipR]；labelAtRight=false 时标签居中画在上方
void drawMeasureBracket(QPainter *p, double x0, double x1, double y, double clipL, double clipR,
                        const QString &label, const QColor &lineColor, const QColor &textColor)
{
    x0 = qBound(clipL, x0, clipR);
    x1 = qBound(clipL, x1, clipR);
    if (x1 - x0 < 8.0 || x1 - x0 > 4000.0)
        return;
    p->setRenderHint(QPainter::Antialiasing, true);
    p->setPen(QPen(lineColor, 1.0));
    p->setBrush(Qt::NoBrush);
    p->drawLine(QPointF(x0, y), QPointF(x1, y));
    p->drawLine(QPointF(x0, y - 4.0), QPointF(x0, y + 4.0));
    p->drawLine(QPointF(x1, y - 4.0), QPointF(x1, y + 4.0));
    // 两端箭头
    p->setPen(Qt::NoPen);
    p->setBrush(lineColor);
    const QPolygonF leftArrow({QPointF(x0, y), QPointF(x0 + 6.0, y - 3.0), QPointF(x0 + 6.0, y + 3.0)});
    const QPolygonF rightArrow({QPointF(x1, y), QPointF(x1 - 6.0, y - 3.0), QPointF(x1 - 6.0, y + 3.0)});
    p->drawPolygon(leftArrow);
    p->drawPolygon(rightArrow);

    p->setFont(fontConsolas(10));
    const double tw = metricsConsolas10().horizontalAdvance(label);
    double tx = x1 + 6.0;
    if (tx + tw > clipR - 2.0)
        tx = qMax(clipL + 2.0, x1 - tw - 4.0);
    if (qAbs(tx - x1) < tw + 6.0 && tw + 8.0 > (x1 - x0)) {
        // 括号太短放不下标签时，把标签放到括号上方居中
        tx = qBound(clipL + 2.0, (x0 + x1) * 0.5 - tw * 0.5, clipR - tw - 2.0);
        p->setPen(textColor);
        p->drawText(QPointF(tx, y - 5.0), label);
    } else {
        p->setPen(textColor);
        p->drawText(QPointF(tx, y + 3.5), label);
    }
    p->setRenderHint(QPainter::Antialiasing, false);
}

} // namespace

LogicWaveItem::LogicWaveItem(QQuickItem *parent)
    : QQuickPaintedItem(parent)
{
    setAcceptedMouseButtons(Qt::LeftButton | Qt::MiddleButton | Qt::RightButton);
    setAcceptHoverEvents(true);
    setOpaquePainting(false);
    loadRowHeights();
}

QObject *LogicWaveItem::logic() const
{
    return m_logic;
}

void LogicWaveItem::setLogic(QObject *obj)
{
    auto *lm = qobject_cast<LogicManager *>(obj);
    if (m_logic == lm)
        return;
    if (m_logic)
        disconnect(m_logic, nullptr, this, nullptr);
    m_logic = lm;
    if (m_logic) {
        connect(m_logic, &LogicManager::dataReset, this, &LogicWaveItem::onDataReset);
        connect(m_logic, &LogicManager::dataChanged, this, &LogicWaveItem::onDataChanged);
        connect(m_logic, &LogicManager::decodedChanged, this, [this] { update(); });
        connect(m_logic, &LogicManager::configChanged, this, [this] {
            ensureChannelState();
            update();
            if (!m_markerSets.isEmpty())
                emit markersChanged();
        });
    }
    ensureChannelState();
    emit logicChanged();
    onDataReset();
}

void LogicWaveItem::setColors(const QVariantMap &colors)
{
    if (m_colors == colors)
        return;
    m_colors = colors;
    emit colorsChanged();
    update();
}

QColor LogicWaveItem::color(const char *key, const QColor &fallback) const
{
    const QVariant v = m_colors.value(QString::fromLatin1(key));
    if (v.isValid()) {
        const QColor c = v.value<QColor>();
        if (c.isValid())
            return c;
    }
    return fallback;
}

// ===================== 通道行高持久化 =====================

void LogicWaveItem::loadRowHeights()
{
    QSettings settings(QStringLiteral("LBView"), QStringLiteral("LBView"));
    for (double &h : m_chanHeights)
        h = 0.0;
    const QString raw = settings.value(QStringLiteral("logic/waveRowHeights")).toString();
    if (!raw.isEmpty()) {
        const QStringList parts = raw.split(QLatin1Char(','));
        for (int i = 0; i < parts.size() && i < 8; ++i) {
            const double v = parts.at(i).toDouble();
            m_chanHeights[i] = (v >= kMinRowHeight && v <= kMaxRowHeight) ? v : 0.0;
        }
    }
    m_fitRows = settings.value(QStringLiteral("logic/waveRowFit"), false).toBool();
}

void LogicWaveItem::saveRowHeights()
{
    QSettings settings(QStringLiteral("LBView"), QStringLiteral("LBView"));
    QStringList parts;
    parts.reserve(8);
    for (int i = 0; i < 8; ++i) {
        if (m_chanHeights[i] > 0.0)
            parts << QString::number(m_chanHeights[i], 'f', 2);
        else
            parts << QStringLiteral("0");
    }
    settings.setValue(QStringLiteral("logic/waveRowHeights"), parts.join(QLatin1Char(',')));
    settings.setValue(QStringLiteral("logic/waveRowFit"), m_fitRows);
    settings.sync();
}

double LogicWaveItem::channelStoredHeight(int ch) const
{
    if (ch < 0 || ch > 7)
        return 0.0;
    return m_chanHeights[ch] > 0.0 ? m_chanHeights[ch] : 0.0;
}

void LogicWaveItem::materializeFitHeights()
{
    if (!m_fitRows)
        return;
    for (const RowGeom &r : m_rows)
        m_chanHeights[r.ch] = r.h;
    m_fitRows = false;
}

void LogicWaveItem::fitRows()
{
    if (m_fitRows)
        return;
    m_fitRows = true;
    saveRowHeights();
    emit rowHeightChanged();
    update();
}

void LogicWaveItem::resetRowHeight()
{
    bool changed = m_fitRows;
    m_fitRows = false;
    for (int i = 0; i < 8; ++i) {
        if (m_chanHeights[i] != 0.0)
            changed = true;
        m_chanHeights[i] = 0.0;
    }
    if (changed) {
        saveRowHeights();
        emit rowHeightChanged();
    }
    update();
}

void LogicWaveItem::resetChannelHeight(int ch)
{
    if (ch < 0 || ch > 7)
        return;
    materializeFitHeights();
    if (m_chanHeights[ch] != 0.0 || m_fitRows) {
        m_chanHeights[ch] = 0.0;
        saveRowHeights();
        emit rowHeightChanged();
    }
    update();
}

void LogicWaveItem::layoutRows(const QVector<int> &chans, double availH)
{
    m_rows.clear();
    if (chans.isEmpty() || availH <= 1.0)
        return;
    const double top = rulerHeight();
    const int count = chans.size();
    // 默认行高 = 八个通道同时铺满波形区时单个通道的高度
    const double defaultH = availH / 8.0;

    QVector<double> hs;
    hs.reserve(count);
    double total = 0.0;
    for (int i = 0; i < count; ++i) {
        const int ch = chans.at(i);
        double h;
        if (m_fitRows)
            h = availH / count;
        else
            h = m_chanHeights[ch] > 0.0 ? m_chanHeights[ch] : defaultH;
        h = qMax(1.0, h);
        hs.append(h);
        total += h;
    }
    const double scale = (total > availH && total > 0.0) ? availH / total : 1.0;

    // 用整数像素边界累计排布，确保通道之间以及顶部/底部都不留空隙
    double acc = top;
    int prevY = int(std::lround(top));
    for (int i = 0; i < count; ++i) {
        acc += hs.at(i) * scale;
        int nextY;
        if (i == count - 1 && total * scale >= availH - 0.5)
            nextY = int(std::lround(height()));
        else
            nextY = int(std::lround(acc));
        if (nextY <= prevY)
            nextY = prevY + 1;
        RowGeom r;
        r.ch = chans.at(i);
        r.y = prevY;
        r.h = nextY - prevY;
        m_rows.append(r);
        prevY = nextY;
    }
    for (RowGeom &r : m_rows) {
        r.yHigh = std::round(r.y + r.h * 0.26) + 0.5;
        r.yLow = std::round(r.y + r.h * 0.72) + 0.5;
    }
}

int LogicWaveItem::rowIndexAtY(double y) const
{
    for (int i = 0; i < m_rows.size(); ++i) {
        const RowGeom &r = m_rows.at(i);
        if (y >= r.y && y < r.y + r.h)
            return i;
    }
    return -1;
}

int LogicWaveItem::channelAt(const QPointF &pos) const
{
    const int idx = rowIndexAtY(pos.y());
    if (idx < 0)
        return -1;
    if (pos.x() > width() || pos.y() > height())
        return -1;
    return m_rows.at(idx).ch;
}

const LogicWaveItem::RowGeom *LogicWaveItem::rowForChannel(int ch) const
{
    for (const RowGeom &r : m_rows) {
        if (r.ch == ch)
            return &r;
    }
    return nullptr;
}

int LogicWaveItem::markerAt(const QPointF &pos, int *setIndex) const
{
    if (setIndex)
        *setIndex = -1;
    if (!m_logic || m_markerSets.isEmpty())
        return 0;
    if (pos.x() < plotLeft() - 4.0 || m_viewEnd <= m_viewStart + 1e-9)
        return 0;
    const double span = m_viewEnd - m_viewStart;
    int bestKind = 0;
    double bestDist = 6.0 + 1e-6;
    int bestSet = -1;
    for (int si = 0; si < m_markerSets.size(); ++si) {
        const MarkerSet &ms = m_markerSets.at(si);
        const RowGeom *row = rowForChannel(ms.channel);
        if (!row)
            continue;
        if (pos.y() < row->y - 2.0 || pos.y() > row->y + row->h + 2.0)
            continue;
        const double xA = plotLeft() + (ms.a - m_viewStart) / span * plotWidth();
        const double xB = plotLeft() + (ms.b - m_viewStart) / span * plotWidth();
        const double dA = qAbs(pos.x() - xA);
        const double dB = qAbs(pos.x() - xB);
        if (dA <= 6.0 && dA < bestDist) {
            bestDist = dA;
            bestKind = 1;
            bestSet = si;
        }
        if (dB <= 6.0 && dB < bestDist) {
            bestDist = dB;
            bestKind = 2;
            bestSet = si;
        }
    }
    if (setIndex && bestSet >= 0)
        *setIndex = bestSet;
    return bestKind;
}

int LogicWaveItem::intervalAt(const QPointF &pos) const
{
    if (!m_logic || m_markerSets.isEmpty() || m_viewEnd <= m_viewStart + 1e-9)
        return -1;
    if (pos.x() < plotLeft() - 2.0 || pos.x() > plotLeft() + plotWidth() + 2.0)
        return -1;
    const double span = m_viewEnd - m_viewStart;
    for (int si = m_markerSets.size() - 1; si >= 0; --si) {
        const MarkerSet &ms = m_markerSets.at(si);
        const RowGeom *row = rowForChannel(ms.channel);
        if (!row)
            continue;
        if (pos.y() < row->y || pos.y() > row->y + row->h)
            continue;
        const double xA = plotLeft() + (ms.a - m_viewStart) / span * plotWidth();
        const double xB = plotLeft() + (ms.b - m_viewStart) / span * plotWidth();
        if (pos.x() >= qMin(xA, xB) - 1.0 && pos.x() <= qMax(xA, xB) + 1.0)
            return si;
    }
    return -1;
}

double LogicWaveItem::snapSample(int ch, double raw) const
{
    if (!m_logic || ch < 0 || ch > 7)
        return raw;
    const double n = double(m_logic->sampleCount());
    if (n <= 0.0)
        return raw;
    raw = qBound(0.0, raw, n);
    // 按住 Shift 临时关闭吸附，允许自由定位
    if (QGuiApplication::keyboardModifiers().testFlag(Qt::ShiftModifier))
        return raw;
    const auto &edges = m_logic->edges(ch);
    if (edges.isEmpty())
        return raw;
    const double span = qMax(1.0, m_viewEnd - m_viewStart);
    const double samplesPerPx = span / plotWidth();
    const double tol = qMax(1.5, 8.0 * samplesPerPx); // 约 8 像素范围内吸附到最近的跳变沿
    auto it = std::lower_bound(edges.begin(), edges.end(),
                               static_cast<quint32>(qBound(0.0, raw, double(n))));
    double best = raw;
    double bestDist = tol + 1.0;
    if (it != edges.end()) {
        const double d = qAbs(double(*it) - raw);
        if (d <= tol && d < bestDist) {
            best = double(*it);
            bestDist = d;
        }
    }
    if (it != edges.begin()) {
        --it;
        const double d = qAbs(double(*it) - raw);
        if (d <= tol && d < bestDist)
            best = double(*it);
    }
    return best;
}

void LogicWaveItem::ensureChannelState()
{
    if (!m_logic)
        return;
    bool selVisible = m_selectedChannel >= 0 && m_selectedChannel <= 7
            && m_logic->channelEnabled(m_selectedChannel);
    if (!selVisible) {
        int first = -1;
        for (int ch = 0; ch < 8; ++ch) {
            if (m_logic->channelEnabled(ch)) {
                first = ch;
                break;
            }
        }
        if (m_selectedChannel != first) {
            m_selectedChannel = first;
            emit selectedChannelChanged();
        }
    }
    bool changed = false;
    // 移除所属通道已被隐藏/关闭的标线组
    for (int i = m_markerSets.size() - 1; i >= 0; --i) {
        if (!m_logic->channelEnabled(m_markerSets.at(i).channel)) {
            m_markerSets.removeAt(i);
            changed = true;
        }
    }
    if (m_placeMode && m_placeChannel >= 0 && !m_logic->channelEnabled(m_placeChannel)) {
        m_placeMode = false;
        m_placeChannel = -1;
        m_pendingChannel = -1;
        m_pendingA = -1.0;
        if (!m_cursorInLabels)
            unsetCursor();
        changed = true;
    }
    if (changed)
        emit markersChanged();
}

void LogicWaveItem::selectChannel(int ch)
{
    ch = qBound(-1, ch, 7);
    if (ch >= 0 && m_logic && !m_logic->channelEnabled(ch))
        return;
    if (m_selectedChannel == ch)
        return;
    m_selectedChannel = ch;
    emit selectedChannelChanged();
    update();
}

double LogicWaveItem::sampleAtX(double x) const
{
    if (!m_logic)
        return 0.0;
    const double span = qMax(1.0, m_viewEnd - m_viewStart);
    return m_viewStart + (x - plotLeft()) / plotWidth() * span;
}

void LogicWaveItem::armMarkers(int channelLock)
{
    if (!m_logic || m_logic->sampleCount() == 0)
        return;
    if (m_markerSets.size() >= kMaxMarkerSets)
        return;
    // 保留已有标线，只开启新一轮放置
    m_placeMode = true;
    m_placeChannel = channelLock;
    m_pendingChannel = -1;
    m_pendingA = -1.0;
    m_draggingMarker = 0;
    m_activeSet = -1;
    setCursor(QCursor(Qt::CrossCursor));
    emit markersChanged();
    update();
}

void LogicWaveItem::addMarkers()
{
    armMarkers(-1);
}

void LogicWaveItem::addMarkersForChannel(int ch)
{
    if (ch < 0 || ch > 7)
        return;
    if (m_logic && !m_logic->channelEnabled(ch))
        return;
    armMarkers(ch);
}

void LogicWaveItem::cancelPlacement()
{
    if (!m_placeMode && m_pendingA < 0.0)
        return;
    m_placeMode = false;
    m_placeChannel = -1;
    m_pendingChannel = -1;
    m_pendingA = -1.0;
    if (!m_cursorInLabels)
        unsetCursor();
    emit markersChanged();
    update();
}

void LogicWaveItem::discardAllMarkers()
{
    m_markerSets.clear();
    m_activeSet = -1;
    m_draggingMarker = 0;
}

void LogicWaveItem::clearMarkers()
{
    const bool hadSomething = !m_markerSets.isEmpty() || m_placeMode || m_pendingA >= 0.0;
    if (!hadSomething)
        return;
    discardAllMarkers();
    m_placeMode = false;
    m_placeChannel = -1;
    m_pendingChannel = -1;
    m_pendingA = -1.0;
    if (!m_cursorInLabels)
        unsetCursor();
    emit markersChanged();
    update();
}

void LogicWaveItem::clearChannelMarkers(int ch)
{
    bool removed = false;
    for (int i = m_markerSets.size() - 1; i >= 0; --i) {
        if (m_markerSets.at(i).channel == ch) {
            m_markerSets.removeAt(i);
            removed = true;
        }
    }
    if (m_pendingChannel == ch) {
        m_pendingChannel = -1;
        m_pendingA = -1.0;
        removed = true;
    }
    if (removed) {
        m_activeSet = -1;
        m_draggingMarker = 0;
        emit markersChanged();
        update();
    }
}

bool LogicWaveItem::hasMarkersOnChannel(int ch) const
{
    for (const MarkerSet &ms : m_markerSets) {
        if (ms.channel == ch)
            return true;
    }
    return false;
}

QVariantList LogicWaveItem::measurements() const
{
    QVariantList out;
    if (!m_logic)
        return out;
    const double sr = m_logic->sampleRate();
    if (sr <= 0.0)
        return out;
    static const char *kPalette[5] = {"#EC4899", "#10B981", "#3B82F6", "#EF4444", "#8B5CF6"};
    const double span = qMax(1.0, m_viewEnd - m_viewStart);
    const double w = plotWidth();
    const double left = plotLeft();
    const double cardW = 366.0;
    const double cardH = 184.0;
    QVector<QRectF> usedCards;

    auto fmtTimeMs = [](double ms) {
        return QString::number(ms, 'f', 6) + QStringLiteral(" ms");
    };
    auto fmtFreq = [](double f) {
        if (f >= 1e9)
            return QString::number(f / 1e9, 'f', 3) + QStringLiteral(" GHz");
        if (f >= 1e6)
            return QString::number(f / 1e6, 'f', 3) + QStringLiteral(" MHz");
        if (f >= 1e3)
            return QString::number(f / 1e3, 'f', 3) + QStringLiteral(" kHz");
        return QString::number(f, 'f', 2) + QStringLiteral(" Hz");
    };
    auto fmtWidth = [](double us) {
        if (us >= 1000.0)
            return QString::number(us / 1000.0, 'f', 3) + QStringLiteral(" ms");
        return QString::number(us, 'f', 3) + QStringLiteral(" µs");
    };

    for (int si = 0; si < m_markerSets.size(); ++si) {
        const MarkerSet &ms = m_markerSets.at(si);
        const int ch = ms.channel;
        const double ma = qMin(ms.a, ms.b);
        const double mb = qMax(ms.a, ms.b);
        const double xA = left + (ms.a - m_viewStart) / span * w;
        const double xB = left + (ms.b - m_viewStart) / span * w;
        const RowGeom *row = rowForChannel(ch);
        const double rowY = row ? row->y : rulerHeight();
        const double rowH = row ? row->h : 60.0;

        // ===== 统计：上升/下降沿、频率统计、周期标准差 =====
        int nRising = 0;
        int nFalling = 0;
        QVector<double> risingEdges;
        QVector<double> fallingEdges;
        QVector<double> highWidths;
        QVector<double> lowWidths;
        double highSamples = 0.0; // [ma, mb] 内高电平总时长（采样点）
        if (ch >= 0 && ch <= 7) {
            const auto &edges = m_logic->edges(ch);
            const bool init = m_logic->initialBit(ch);
            auto itE = std::lower_bound(edges.begin(), edges.end(), static_cast<quint32>(ma));
            const size_t eIdx = static_cast<size_t>(itE - edges.begin());
            bool lvl = init ^ ((eIdx & 1u) != 0);
            double segStart = ma;
            double highPulseStart = -1.0;
            double lowPulseStart = -1.0;
            for (size_t i = eIdx; i < edges.size() && double(edges[i]) <= mb; ++i) {
                const double e = double(edges[i]);
                if (lvl)
                    highSamples += qMax(0.0, e - segStart);
                segStart = e;
                if (lvl) {
                    ++nFalling;
                    fallingEdges.append(e);
                    if (highPulseStart >= 0.0)
                        highWidths.append(e - highPulseStart);
                    highPulseStart = -1.0;
                    lowPulseStart = e;
                } else {
                    ++nRising;
                    risingEdges.append(e);
                    if (lowPulseStart >= 0.0)
                        lowWidths.append(e - lowPulseStart);
                    lowPulseStart = -1.0;
                    highPulseStart = e;
                }
                lvl = !lvl;
            }
            if (lvl)
                highSamples += qMax(0.0, mb - segStart);
        }
        QString dutyText = QStringLiteral("N/A");
        if (mb > ma)
            dutyText = QString::number(qBound(0.0, highSamples / (mb - ma), 1.0) * 100.0, 'f', 2) + QStringLiteral(" %");
        QString pwMinText = QStringLiteral("N/A");
        QString pwMaxText = QStringLiteral("N/A");
        const QVector<double> &pw = !highWidths.isEmpty() ? highWidths : lowWidths;
        if (!pw.isEmpty()) {
            double pmin = pw.first();
            double pmax = pw.first();
            for (double w : pw) {
                pmin = qMin(pmin, w);
                pmax = qMax(pmax, w);
            }
            pwMinText = fmtWidth(pmin / sr * 1e6);
            pwMaxText = fmtWidth(pmax / sr * 1e6);
        }
        const QVector<double> &useEdges = (risingEdges.size() >= 2) ? risingEdges : fallingEdges;
        QString fMaxText = QStringLiteral("N/A");
        QString fMinText = QStringLiteral("N/A");
        QString fMeanText = QStringLiteral("N/A");
        QString tStdText = QStringLiteral("N/A");
        if (useEdges.size() >= 2) {
            QVector<double> freqs;
            QVector<double> periods;
            freqs.reserve(useEdges.size() - 1);
            periods.reserve(useEdges.size() - 1);
            double fsum = 0.0;
            double pm = 0.0;
            double fmin = 1e300;
            double fmax = -1.0;
            for (int i = 1; i < useEdges.size(); ++i) {
                const double p = useEdges.at(i) - useEdges.at(i - 1); // samples
                if (p <= 0.0)
                    continue;
                const double f = sr / p;
                freqs.append(f);
                periods.append(p);
                fsum += f;
                pm += p;
                fmin = qMin(fmin, f);
                fmax = qMax(fmax, f);
            }
            if (!periods.isEmpty()) {
                fMeanText = fmtFreq(fsum / periods.size());
                fMaxText = fmtFreq(fmax);
                fMinText = fmtFreq(fmin);
                const double pmean = pm / periods.size();
                double var = 0.0;
                for (double p : periods)
                    var += (p - pmean) * (p - pmean);
                var /= periods.size();
                const double stdSamples = std::sqrt(qMax(0.0, var));
                tStdText = fmtTimeMs(stdSamples / sr * 1000.0);
            }
        }
        const double dtSamples = mb - ma;
        const double dtMs = dtSamples / sr * 1000.0;

        QVariantMap map;
        map.insert(QStringLiteral("index"), si);
        map.insert(QStringLiteral("channel"), ch);
        map.insert(QStringLiteral("expanded"), ms.expanded);
        map.insert(QStringLiteral("comment"), ms.comment);
        map.insert(QStringLiteral("colorIndex"), qBound(0, ms.colorIndex, 4));
        map.insert(QStringLiteral("color"), QString::fromLatin1(kPalette[qBound(0, ms.colorIndex, 4)]));
        map.insert(QStringLiteral("xA"), xA);
        map.insert(QStringLiteral("xB"), xB);
        map.insert(QStringLiteral("rowY"), rowY);
        map.insert(QStringLiteral("rowH"), rowH);
        map.insert(QStringLiteral("dtText"), fmtTimeMs(dtMs));
        map.insert(QStringLiteral("nRising"), nRising);
        map.insert(QStringLiteral("nFalling"), nFalling);
        map.insert(QStringLiteral("fMax"), fMaxText);
        map.insert(QStringLiteral("fMin"), fMinText);
        map.insert(QStringLiteral("fMean"), fMeanText);
        map.insert(QStringLiteral("tStd"), tStdText);
        map.insert(QStringLiteral("dutyText"), dutyText);
        map.insert(QStringLiteral("pwMinText"), pwMinText);
        map.insert(QStringLiteral("pwMaxText"), pwMaxText);

        // 信息卡位置：贴近区间下方（放不下则上方），避让其它已展开卡片
        const double midX = (xA + xB) * 0.5;
        double cardX = qBound(left + 8.0, midX - cardW * 0.5, left + w - cardW - 8.0);
        double cardY = rowY + rowH + 6.0;
        if (cardY + cardH > height() - 4.0)
            cardY = rowY - cardH - 6.0;
        if (cardY < rulerHeight() + 4.0)
            cardY = rulerHeight() + 4.0;
        if (ms.expanded) {
            for (int guard = 0; guard < 8; ++guard) {
                bool hit = false;
                for (const QRectF &u : usedCards) {
                    if (QRectF(cardX, cardY, cardW, cardH).intersects(u)) {
                        cardY = u.bottom() + 5.0;
                        hit = true;
                        break;
                    }
                }
                if (!hit)
                    break;
                if (cardY + cardH > height() - 4.0) {
                    cardY = rulerHeight() + 4.0;
                    cardX = qMin(left + w - cardW - 8.0, cardX + 40.0);
                }
            }
            usedCards.append(QRectF(cardX, cardY, cardW, cardH));
        }
        map.insert(QStringLiteral("cardX"), cardX);
        map.insert(QStringLiteral("cardY"), cardY);
        map.insert(QStringLiteral("cardW"), cardW);
        map.insert(QStringLiteral("cardH"), cardH);
        out.append(map);
    }
    return out;
}

void LogicWaveItem::setMarkerComment(int idx, const QString &text)
{
    if (idx < 0 || idx >= m_markerSets.size())
        return;
    if (m_markerSets[idx].comment == text)
        return;
    m_markerSets[idx].comment = text;
    emit markersChanged();
}

void LogicWaveItem::setMarkerColor(int idx, int colorIndex)
{
    if (idx < 0 || idx >= m_markerSets.size())
        return;
    colorIndex = qBound(0, colorIndex, 4);
    if (m_markerSets[idx].colorIndex == colorIndex)
        return;
    m_markerSets[idx].colorIndex = colorIndex;
    emit markersChanged();
    update();
}

void LogicWaveItem::removeMarkerSet(int idx)
{
    if (idx < 0 || idx >= m_markerSets.size())
        return;
    m_markerSets.removeAt(idx);
    m_activeSet = -1;
    m_draggingMarker = 0;
    emit markersChanged();
    update();
}

void LogicWaveItem::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry)
{
    QQuickPaintedItem::geometryChange(newGeometry, oldGeometry);
    if (!m_markerSets.isEmpty())
        emit markersChanged();
}

void LogicWaveItem::onDataReset()
{
    m_lastCount = 0;
    if (!m_markerSets.isEmpty() || m_placeMode || m_pendingA >= 0.0) {
        discardAllMarkers();
        m_placeMode = false;
        m_placeChannel = -1;
        m_pendingChannel = -1;
        m_pendingA = -1.0;
        if (!m_cursorInLabels)
            unsetCursor();
        emit markersChanged();
    }
    zoomFit();
}

void LogicWaveItem::onDataChanged()
{
    if (!m_logic)
        return;
    const quint64 n = m_logic->sampleCount();
    if (n == 0) {
        m_viewStart = 0.0;
        m_viewEnd = 0.0;
        m_lastCount = 0;
        if (!m_markerSets.isEmpty() || m_placeMode || m_pendingA >= 0.0) {
            discardAllMarkers();
            m_placeMode = false;
            m_placeChannel = -1;
            m_pendingChannel = -1;
            m_pendingA = -1.0;
            if (!m_cursorInLabels)
                unsetCursor();
            emit markersChanged();
        }
        emit viewChanged();
        update();
        return;
    }
    if (m_lastCount == 0) {
        m_viewStart = 0.0;
        m_viewEnd = double(n);
    } else if (m_viewEnd >= double(m_lastCount) - 0.5) {
        // 视图原本停在末尾（连续采样），保持窗口宽度跟随最新数据
        const double span = qMax(1.0, m_viewEnd - m_viewStart);
        m_viewStart = qMax(0.0, double(n) - span);
        m_viewEnd = double(n);
    } else if (m_viewEnd > double(n)) {
        m_viewEnd = double(n);
        m_viewStart = qMin(m_viewStart, qMax(0.0, m_viewEnd - 1.0));
    }
    m_lastCount = n;
    emit viewChanged();
    if (!m_markerSets.isEmpty())
        emit markersChanged();
    update();
}

void LogicWaveItem::setView(double start, double end)
{
    const double n = m_logic ? double(m_logic->sampleCount()) : 0.0;
    if (n <= 0.0) {
        m_viewStart = 0.0;
        m_viewEnd = 0.0;
    } else {
        double span = end - start;
        const double minSpan = qMin(n, 32.0);
        span = qBound(minSpan, span, n);
        if (start < 0.0)
            start = 0.0;
        if (start + span > n)
            start = n - span;
        if (start < 0.0)
            start = 0.0;
        m_viewStart = start;
        m_viewEnd = start + span;
    }
    emit viewChanged();
    if (!m_markerSets.isEmpty())
        emit markersChanged();
    update();
}

void LogicWaveItem::zoomFit()
{
    const double n = m_logic ? double(m_logic->sampleCount()) : 0.0;
    m_viewStart = 0.0;
    m_viewEnd = n;
    if (m_logic)
        m_lastCount = m_logic->sampleCount();
    emit viewChanged();
    if (!m_markerSets.isEmpty())
        emit markersChanged();
    update();
}

void LogicWaveItem::zoomAt(double factor, double centerFraction)
{
    if (!m_logic)
        return;
    const double n = double(m_logic->sampleCount());
    if (n <= 0.0)
        return;
    const double span = qMax(1.0, m_viewEnd - m_viewStart);
    const double frac = qBound(0.0, centerFraction, 1.0);
    const double center = m_viewStart + span * frac;
    const double minSpan = qMin(n, 32.0);
    const double newSpan = qBound(minSpan, span * factor, n);
    const double start = center - newSpan * frac;
    setView(start, start + newSpan);
}

void LogicWaveItem::zoomIn() { zoomAt(0.5, 0.5); }
void LogicWaveItem::zoomOut() { zoomAt(2.0, 0.5); }

void LogicWaveItem::ensureSampleVisible(quint64 sample)
{
    if (!m_logic)
        return;
    const double n = double(m_logic->sampleCount());
    if (n <= 0.0)
        return;
    const double span = qMax(1.0, m_viewEnd - m_viewStart);
    if (span >= n)
        return;
    const double s = double(sample);
    if (s >= m_viewStart && s <= m_viewEnd)
        return;
    setView(s - span * 0.35, s + span * 0.65);
}

void LogicWaveItem::wheelEvent(QWheelEvent *event)
{
    const double x = event->position().x();
    const double frac = qBound(0.0, (x - plotLeft()) / plotWidth(), 1.0);
    const double delta = event->angleDelta().y();
    if (delta != 0.0)
        zoomAt(delta > 0 ? 0.8 : 1.25, frac);
    event->accept();
}

// ===================== 鼠标交互 =====================

void LogicWaveItem::mousePressEvent(QMouseEvent *event)
{
    const QPointF pos = event->position();
    if (event->button() == Qt::RightButton) {
        if (m_placeMode)
            cancelPlacement();
        const int ch = channelAt(pos);
        if (ch >= 0)
            selectChannel(ch);
        emit channelMenuRequested(ch, pos.x(), pos.y());
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton && m_placeMode && m_logic) {
        // 点击放置标线：第一下定 A（并确定通道），同通道第二下定 B，新增一组标线（不清除已有组）
        const double nSamples = double(m_logic->sampleCount());
        const int idx = rowIndexAtY(pos.y());
        if (nSamples > 0.0 && pos.x() >= plotLeft() - 2.0 && idx >= 0) {
            const int ch = m_rows.at(idx).ch;
            if (m_placeChannel < 0 || ch == m_placeChannel) {
                double s = sampleAtX(pos.x());
                s = snapSample(ch, s);
                s = qBound(0.0, std::round(s), nSamples);
                if (m_pendingChannel < 0) {
                    // 第一次点击：记录 A 点，等待同通道第二下
                    m_pendingChannel = ch;
                    m_pendingA = s;
                    emit markersChanged();
                } else if (m_pendingChannel == ch) {
                    // 同一通道第二次点击：生成新的标线组
                    double a = m_pendingA;
                    double b = s;
                    if (qAbs(b - a) < 0.5) {
                        if (b >= a)
                            b = qMin(nSamples, a + 1.0);
                        else
                            b = qMax(0.0, a - 1.0);
                    }
                    if (qAbs(b - a) < 0.5) {
                        if (a > 0.0)
                            a -= 1.0;
                        else
                            b = qMin(nSamples, a + 1.0);
                    }
                    if (a > b)
                        std::swap(a, b);
                    if (m_markerSets.size() < kMaxMarkerSets) {
                        // 新标线出现时自动收起之前展开的信息卡，只展开最新一组
                        for (MarkerSet &old : m_markerSets)
                            old.expanded = false;
                        MarkerSet ms;
                        ms.channel = ch;
                        ms.a = a;
                        ms.b = b;
                        ms.expanded = true;
                        ms.colorIndex = m_markerSets.size() % 5;
                        m_markerSets.append(ms);
                    }
                    m_placeMode = false;
                    m_placeChannel = -1;
                    m_pendingChannel = -1;
                    m_pendingA = -1.0;
                    if (!m_cursorInLabels)
                        unsetCursor();
                    emit markersChanged();
                }
                update();
            }
        }
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton) {
        int setIdx = -1;
        const int mk = markerAt(pos, &setIdx);
        if (mk != 0 && setIdx >= 0) {
            m_draggingMarker = mk;
            m_activeSet = setIdx;
            setCursor(QCursor(Qt::SplitHCursor));
            event->accept();
            return;
        }
        // 单击区间色块：展开/收起该组信息卡（可手动同时展开多组）
        const int intIdx = intervalAt(pos);
        if (intIdx >= 0 && intIdx < m_markerSets.size()) {
            m_markerSets[intIdx].expanded = !m_markerSets[intIdx].expanded;
            emit markersChanged();
            update();
            event->accept();
            return;
        }
    }
    if (event->button() == Qt::LeftButton && pos.x() < plotLeft()) {
        const int idx = rowIndexAtY(pos.y());
        if (idx >= 0) {
            // 按下通道标签：单击选中该通道，上下拖动则调整该通道行高
            m_resizingRows = true;
            m_labelMoved = false;
            m_resizeChan = m_rows.at(idx).ch;
            m_pressY = pos.y();
            m_startRowH = m_rows.at(idx).h;
            double otherH = 0.0;
            for (int i = 0; i < m_rows.size(); ++i) {
                if (i != idx)
                    otherH += m_rows.at(i).h;
            }
            m_resizeOtherH = otherH;
            setCursor(QCursor(Qt::SplitVCursor));
            event->accept();
            return;
        }
    }
    if (event->button() == Qt::LeftButton || event->button() == Qt::MiddleButton) {
        m_dragging = true;
        m_pressX = pos.x();
        m_pressStart = m_viewStart;
        m_pressEnd = m_viewEnd;
        event->accept();
        return;
    }
    QQuickPaintedItem::mousePressEvent(event);
}

void LogicWaveItem::mouseMoveEvent(QMouseEvent *event)
{
    const QPointF pos = event->position();
    if (m_draggingMarker != 0 && m_logic && m_activeSet >= 0 && m_activeSet < m_markerSets.size()) {
        const double n = double(m_logic->sampleCount());
        MarkerSet &ms = m_markerSets[m_activeSet];
        double s = sampleAtX(pos.x());
        if (m_draggingMarker == 1)
            s = qBound(0.0, s, ms.b - 1.0);
        else
            s = qBound(ms.a + 1.0, s, n);
        s = snapSample(ms.channel, s);
        if (m_draggingMarker == 1)
            s = qBound(0.0, s, ms.b - 1.0);
        else
            s = qBound(ms.a + 1.0, s, n);
        s = std::round(s);
        bool changed = false;
        if (m_draggingMarker == 1 && qAbs(s - ms.a) > 0.5) {
            ms.a = s;
            changed = true;
        } else if (m_draggingMarker == 2 && qAbs(s - ms.b) > 0.5) {
            ms.b = s;
            changed = true;
        }
        if (changed) {
            emit markersChanged();
            update();
        }
        event->accept();
        return;
    }
    if (m_resizingRows) {
        if (!m_labelMoved && qAbs(pos.y() - m_pressY) > 2.0) {
            // 真正开始拖动时才固化自适应高度（单击只是选中通道）
            materializeFitHeights();
            m_labelMoved = true;
        }
        if (m_labelMoved) {
            const double availH = plotHeight();
            const double maxH = qMax(kMinRowHeight, availH - m_resizeOtherH);
            const double nh = qBound(kMinRowHeight, m_startRowH + (pos.y() - m_pressY), maxH);
            if (m_resizeChan >= 0 && m_resizeChan <= 7 && qAbs(nh - m_chanHeights[m_resizeChan]) > 0.2) {
                m_chanHeights[m_resizeChan] = nh;
                update();
            }
        }
        event->accept();
        return;
    }
    if (m_dragging) {
        const double dx = pos.x() - m_pressX;
        const double span = m_pressEnd - m_pressStart;
        if (span > 0.0) {
            const double newStart = m_pressStart - dx * span / plotWidth();
            setView(newStart, newStart + span);
        }
        event->accept();
        return;
    }
    QQuickPaintedItem::mouseMoveEvent(event);
}

void LogicWaveItem::mouseReleaseEvent(QMouseEvent *event)
{
    if (m_draggingMarker != 0) {
        m_draggingMarker = 0;
        m_activeSet = -1;
        emit markersChanged();
        update();
        event->accept();
        return;
    }
    if (m_resizingRows) {
        m_resizingRows = false;
        const int ch = m_resizeChan;
        const bool moved = m_labelMoved;
        m_resizeChan = -1;
        m_labelMoved = false;
        if (moved) {
            saveRowHeights();
            emit rowHeightChanged();
            if (!m_markerSets.isEmpty())
                emit markersChanged();
        } else if (ch >= 0) {
            selectChannel(ch);
        }
        update();
        event->accept();
        return;
    }
    m_dragging = false;
    event->accept();
}

void LogicWaveItem::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->position().x() < plotLeft()) {
        const int idx = rowIndexAtY(event->position().y());
        if (idx >= 0) {
            // 双击某个通道的标签区：只恢复该通道默认行高；自适应状态下恢复所有通道
            if (m_fitRows)
                resetRowHeight();
            else
                resetChannelHeight(m_rows.at(idx).ch);
            event->accept();
            return;
        }
    }
    zoomFit();
    event->accept();
}

void LogicWaveItem::hoverMoveEvent(QHoverEvent *event)
{
    m_hoverX = event->position().x();
    m_hoverY = event->position().y();
    const QPointF pos(event->position().x(), event->position().y());
    const bool inLabels = pos.x() < plotLeft() && rowIndexAtY(pos.y()) >= 0;
    m_cursorInLabels = inLabels;
    if (m_placeMode)
        setCursor(QCursor(Qt::CrossCursor));
    else if (intervalAt(pos) >= 0)
        setCursor(QCursor(Qt::PointingHandCursor));
    else if (markerAt(pos) != 0)
        setCursor(QCursor(Qt::SplitHCursor));
    else if (inLabels)
        setCursor(QCursor(Qt::SplitVCursor));
    else
        unsetCursor();
    update();
}

void LogicWaveItem::hoverLeaveEvent(QHoverEvent *event)
{
    Q_UNUSED(event);
    m_hoverX = -1.0;
    m_hoverY = -1.0;
    m_cursorInLabels = false;
    if (m_placeMode)
        setCursor(QCursor(Qt::CrossCursor));
    else
        unsetCursor();
    update();
}

// ===================== 绘制 =====================

void LogicWaveItem::paint(QPainter *p)
{
    if (!m_logic)
        return;
    const double w = width();
    const double h = height();
    const double left = plotLeft();
    const double plotW = plotWidth();
    const double rulerH = rulerHeight();
    const double plotH = plotHeight();

    // 当前显示的通道（只跟随“显示通道”选择，未采集时也立即显示通道行）
    QVector<int> chans;
    for (int ch = 0; ch < 8; ++ch) {
        if (m_logic->channelEnabled(ch))
            chans.append(ch);
    }
    layoutRows(chans, plotH);
    if (w < 80.0 || h < 40.0 || plotW < 20.0 || plotH < 20.0 || m_rows.isEmpty()) {
        m_rows.clear();
        return;
    }

    const int n = int(m_logic->sampleCount());
    const bool hasData = n > 0 && m_viewEnd > m_viewStart + 1e-9;
    const double sr = m_logic->sampleRate();
    // 未采集时也显示时间轴：按采样率与当前采集时间画出 0 .. 采集时长 的标尺
    const double virtualEnd = qMax(1.0, sr * m_logic->captureTimeMs() / 1000.0);
    const double vStart = hasData ? m_viewStart : 0.0;
    const double vEnd = hasData ? m_viewEnd : virtualEnd;
    const double span = qMax(1.0, vEnd - vStart);
    auto sampleToX = [&](double s) { return left + (s - vStart) / span * plotW; };

    const QColor cBorder = color("borderSoft", QColor("#1A2940"));
    const QColor cBorderMain = color("borderMain", withAlpha(cBorder, 220));
    const QColor cBgCard = color("bgCard", QColor("#111D33"));
    const QColor cRowBand = color("bgBar2", color("bgCard2", withAlpha(cBgCard, 160)));
    const QColor cTextMain = color("textMain", QColor("#E8F0FB"));
    const QColor cTextSub = color("textSub", QColor("#93A7C4"));
    const QColor cTextMuted = color("textMuted", QColor("#5E7392"));
    const QColor cAccent = color("accent", QColor("#22D3EE"));
    const QColor cAccentSoft = color("accentSoft", QColor("#11243A"));
    const QColor cAccentBorder = color("accentBorder", QColor("#1E3A57"));
    const QColor cAccentText = color("accentText", QColor("#7DD3FC"));
    const QColor cAmber = color("amber", QColor("#FBBF24"));
    const QColor cGreenSoftBg = color("greenSoftBg", QColor("#0E2B26"));
    const QColor cGreenSoftBorder = color("greenSoftBorder", QColor("#1D4B40"));
    const QColor cGreenSoftText = color("greenSoftText", QColor("#6EE7B7"));
    const QColor cPurpleSoftBg = color("purpleSoftBg", QColor("#251F3F"));
    const QColor cPurpleText = color("purpleText", QColor("#C4B5FD"));

    // 通道标签栏背景与分隔
    p->fillRect(QRectF(0, 0, left, h), cBgCard);
    p->setPen(QPen(cBorder, 1));
    p->drawLine(QPointF(left, 0), QPointF(left, h));
    p->drawLine(QPointF(0, rulerH), QPointF(w, rulerH));

    // ===== 行底纹（奇偶交替）与每行边界线（行高可各不相同） =====
    for (int idx = 0; idx < m_rows.size(); ++idx) {
        if (idx % 2 == 1) {
            const RowGeom &r = m_rows.at(idx);
            p->fillRect(QRectF(0, r.y, w, r.h), cRowBand);
        }
    }
    p->setPen(QPen(withAlpha(cBorderMain, 190), 1));
    for (const RowGeom &r : m_rows) {
        double yb = r.y + r.h - 0.5;
        if (yb > h - 0.5)
            yb = h - 0.5;
        p->drawLine(QPointF(0, yb), QPointF(w, yb));
    }

    // ===== 通道标签（色条 + Dn + 协议徽标 + 触发标记） =====
    const QStringList badges = m_logic->channelBadges();
    const bool triggerActive = m_logic->sampleMode() == 2;
    const int triggerCh = triggerActive ? m_logic->triggerChannel() : -1;
    const int triggerEdge = m_logic->triggerEdge();
    for (const RowGeom &r : m_rows) {
        // 选中通道高亮（工具栏“添加标线”作用的通道）
        if (r.ch == m_selectedChannel) {
            p->fillRect(QRectF(0, r.y, w, r.h), withAlpha(cAccent, 14));
            p->fillRect(QRectF(0, r.y, left, r.h), withAlpha(cAccent, 28));
        }
        // 左侧通道色条
        p->fillRect(QRectF(0.0, r.y + 1.0, 4.0, qMax(2.0, r.h - 2.0)), kChannelColors[r.ch]);

        p->setFont(fontConsolas(13, true));
        p->setPen(cTextMain);
        p->drawText(QRectF(14.0, r.y, 30.0, r.h), Qt::AlignVCenter | Qt::AlignLeft, QStringLiteral("D%1").arg(r.ch));

        const QString badge = badges.value(r.ch);
        if (!badge.isEmpty()) {
            p->setFont(fontYahei(10));
            p->setPen(cAccentText);
            const QString elided = metricsYahei10().elidedText(badge, Qt::ElideRight, int(left - 50.0));
            p->drawText(QRectF(46.0, r.y, left - 50.0, r.h), Qt::AlignVCenter | Qt::AlignLeft, elided);
        }

        if (triggerCh == r.ch) {
            p->setFont(fontYahei(11, true));
            p->setPen(cAmber);
            p->drawText(QRectF(left - 24.0, r.y, 18.0, r.h), Qt::AlignVCenter | Qt::AlignHCenter,
                        triggerEdge == 0 ? QStringLiteral("↑") : QStringLiteral("↓"));
        }
    }

    // ===== 时间标尺与纵向网格（始终显示，未采集时按当前采样率/采集时间预览） ====
    p->setFont(fontConsolas(10));

    const double targetTicks = qMax(2.0, plotW / 110.0);
    const double rawStep = span / targetTicks;
    const double mag = std::pow(10.0, std::floor(std::log10(qMax(1.0, rawStep))));
    const double norm = rawStep / mag;
    double step;
    if (norm <= 1.0) step = 1.0 * mag;
    else if (norm <= 2.0) step = 2.0 * mag;
    else if (norm <= 5.0) step = 5.0 * mag;
    else step = 10.0 * mag;
    step = qMax(1.0, step);

    const double firstTick = std::ceil(vStart / step) * step;
    for (double t = firstTick; t <= vEnd + 1e-6; t += step) {
        const double x = sampleToX(t);
        if (x < left - 0.5 || x > w - 4.0)
            continue;
        p->setPen(QPen(cBorder, 1));
        p->drawLine(QPointF(x, rulerH - 5.0), QPointF(x, rulerH));
        p->setPen(QPen(withAlpha(cBorder, 90), 1));
        p->drawLine(QPointF(x, rulerH), QPointF(x, h));

        QString label;
        const double stepSec = step / sr;
        if (stepSec < 1e-4)
            label = QString::number(t / sr * 1e6, 'f', 1) + QStringLiteral(" µs");
        else if (stepSec < 1e-2)
            label = QString::number(t / sr * 1000.0, 'f', 2) + QStringLiteral(" ms");
        else
            label = QString::number(t / sr * 1000.0, 'f', 1) + QStringLiteral(" ms");
        p->setPen(cTextMuted);
        const double tw = metricsConsolas10().horizontalAdvance(label);
        if (x + tw + 8.0 > w - 4.0)
            p->drawText(QPointF(x - tw - 4.0, rulerH - 8.0), label);
        else
            p->drawText(QPointF(x + 4.0, rulerH - 8.0), label);
    }

    // 未采集时只画通道行与时间轴标尺，不画波形
    if (!hasData)
        return;

    // ===== 波形与解码色块 =====
    const int plotPixels = int(std::ceil(plotW));
    const double samplesPerPx = span / plotW;
    const auto &items = m_logic->items();

    // 解码条目按通道分桶（只扫一次可见范围）：避免每个可见通道行都重扫全部条目，
    // 连续采集条目很多时省掉 (行数-1) 倍的扫描量
    QVector<const LogicManager::DecodedItem *> itemsByCh[8];
    if (!items.isEmpty()) {
        auto it = std::lower_bound(items.begin(), items.end(), vStart,
                                   [](const LogicManager::DecodedItem &a, double v) {
                                       return double(a.endSample) < v;
                                   });
        for (; it != items.end() && double(it->startSample) <= vEnd; ++it) {
            if (it->channel >= 0 && it->channel < 8)
                itemsByCh[it->channel].append(&(*it));
        }
    }

    // 各通道绘线缓冲复用：避免每帧每通道重复分配
    QVector<QLineF> lines;
    lines.reserve(plotPixels * 2 + 16);

    for (const RowGeom &r : m_rows) {
        const int ch = r.ch;
        const double yHigh = r.yHigh;
        const double yLow = r.yLow;

        const auto &edges = m_logic->edges(ch);
        const bool init = m_logic->initialBit(ch);
        const quint32 startSample = static_cast<quint32>(qMax(0.0, std::floor(vStart)));
        size_t ei = static_cast<size_t>(std::lower_bound(edges.begin(), edges.end(), startSample) - edges.begin());
        bool state = init ^ ((ei & 1u) != 0);

        lines.clear();
        for (int px = 0; px < plotPixels; ++px) {
            const double s0 = vStart + px * samplesPerPx;
            const double s1 = s0 + samplesPerPx;
            const double x0 = left + px;
            const double x1 = x0 + 1.0;
            const bool startState = state;
            bool toggled = false;
            if (ei < edges.size() && double(edges[ei]) < s1) {
                // 当前像素内有边沿：二分一次跨过本像素内所有边沿。
                // 放大时每像素通常只有 0~1 个边沿，几乎无额外开销；缩到全局时即使有数百万个边沿，
                // 每个像素也只做一次 log(N) 查找，不再逐边沿扫描。
                const auto first = edges.begin() + static_cast<qsizetype>(ei);
                const auto last = std::lower_bound(first, edges.end(), s1,
                                                   [](quint32 e, double v) { return double(e) < v; });
                const size_t count = static_cast<size_t>(last - first);
                // 该像素范围内最后一个边沿落在 [s0, s1) 即说明本像素内发生过跳变
                //（首个像素可能包含 vStart 之前的边沿，只有落在 s0 之后的才算本像素跳变）
                toggled = double(edges[ei + count - 1]) >= s0 - 1e-9;
                if (count & 1u)
                    state = !state;
                ei += count;
            }
            if (toggled) {
                lines.append(QLineF(x0, yHigh, x1, yHigh));
                lines.append(QLineF(x0, yLow, x1, yLow));
                lines.append(QLineF(x0 + 0.5, yHigh, x0 + 0.5, yLow));
            } else {
                const double y = startState ? yHigh : yLow;
                lines.append(QLineF(x0, y, x1, y));
            }
        }
        p->setRenderHint(QPainter::Antialiasing, false);
        p->setPen(QPen(kChannelColors[ch], 1.6));
        p->drawLines(lines);

        // ===== 协议解码色块 =====
        const QVector<const LogicManager::DecodedItem *> &chItems = itemsByCh[ch];
        if (!chItems.isEmpty()) {
            const double boxH = qMin(13.0, qMax(7.0, r.h * 0.28));
            const double boxY = r.y + r.h - boxH - 2.0;
            for (const LogicManager::DecodedItem *ip : chItems) {
                const LogicManager::DecodedItem &item = *ip;
                const double xa = sampleToX(double(item.startSample));
                const double xb = sampleToX(double(item.endSample));
                const double bw = xb - xa;
                if (bw < 1.5)
                    continue;

                QColor fill = cAccentSoft;
                QColor border = cAccentBorder;
                QColor fg = cAccentText;
                if (item.protocol == QLatin1String("I2C")) {
                    fill = cGreenSoftBg;
                    border = cGreenSoftBorder;
                    fg = cGreenSoftText;
                } else if (item.protocol == QLatin1String("SPI")) {
                    fill = cPurpleSoftBg;
                    border = withAlpha(cPurpleText, 130);
                    fg = cPurpleText;
                }

                const QRectF box(xa + 0.5, boxY, qMax(1.5, bw - 1.0), boxH);
                p->setRenderHint(QPainter::Antialiasing, true);
                p->setPen(QPen(border, 1));
                p->setBrush(fill);
                p->drawRoundedRect(box, 3, 3);
                p->setRenderHint(QPainter::Antialiasing, false);

                if (bw >= 9.0) {
                    p->setFont(fontConsolas(10));
                    p->setPen(fg);
                    QString label = item.text;
                    if (bw < 16.0 && label.size() > 1)
                        label = label.left(1);
                    p->drawText(box, Qt::AlignCenter, label);
                }
            }
        }
    }

    // ===== 多组单通道测量标线：Logic 风格区间色块（详情卡片由 QML 绘制） =====
    if (!m_markerSets.isEmpty()) {
        static const QColor kSetColors[5] = {
            QColor("#EC4899"), QColor("#10B981"), QColor("#3B82F6"), QColor("#EF4444"), QColor("#8B5CF6")
        };
        const double plotRight = left + plotW;
        for (int si = 0; si < m_markerSets.size(); ++si) {
            const MarkerSet &ms = m_markerSets.at(si);
            const RowGeom *row = rowForChannel(ms.channel);
            if (!row)
                continue;
            const QColor c = kSetColors[qBound(0, ms.colorIndex, 4)];
            const double xA = sampleToX(ms.a);
            const double xB = sampleToX(ms.b);
            const double x0 = qMax(left, qMin(xA, xB));
            const double x1 = qMin(plotRight, qMax(xA, xB));
            if (x1 <= x0 + 0.5)
                continue;
            const double boxY = row->y + 1.0;
            const double boxH = qMax(4.0, row->h - 2.0);
            const bool exp = ms.expanded;
            p->setRenderHint(QPainter::Antialiasing, true);
            p->setBrush(withAlpha(c, exp ? 82 : 58));
            p->setPen(QPen(exp ? withAlpha(cTextMain, 235) : withAlpha(c, 190), exp ? 1.6 : 1.0));
            p->drawRoundedRect(QRectF(x0, boxY, x1 - x0, boxH), 2, 2);
            p->setRenderHint(QPainter::Antialiasing, false);
        }
    }

    // ===== 标线放置模式：鼠标处的竖线 / 第一点 A 后的区间预览（保留已完成的标线） =====
    if (m_placeMode && hasData) {
        const int idx = rowIndexAtY(m_hoverY);
        if (idx >= 0 && m_hoverX >= left && m_hoverX <= left + plotW) {
            const RowGeom &row = m_rows.at(idx);
            const int ch = row.ch;
            if (m_placeChannel < 0 || ch == m_placeChannel) {
                const double raw = sampleAtX(m_hoverX);
                const double snapS = qBound(0.0, std::round(snapSample(ch, raw)), double(n));
                const double snapX = sampleToX(snapS);
                const QColor colA(QStringLiteral("#0EA5E9"));
                const QColor colB(QStringLiteral("#D946EF"));
                const bool pendingA = (m_pendingChannel == ch && m_pendingA >= 0.0);
                if (pendingA) {
                    const double xA = sampleToX(m_pendingA);
                    const double x0 = qMin(xA, snapX);
                    const double x1 = qMax(xA, snapX);
                    const double sx0 = qBound(left, x0, left + plotW);
                    const double sx1 = qBound(left, x1, left + plotW);
                    if (sx1 > sx0)
                        p->fillRect(QRectF(sx0, row.y, sx1 - sx0, row.h), withAlpha(colA, 28));
                    p->setPen(QPen(withAlpha(colA, 240), 1));
                    p->drawLine(QPointF(xA, row.y), QPointF(xA, row.y + row.h));
                    p->setPen(QPen(withAlpha(colB, 240), 1, Qt::DashLine));
                    p->drawLine(QPointF(snapX, row.y), QPointF(snapX, row.y + row.h));
                    const QRectF tagA(xA - 9.0, row.y + 3.0, 18.0, 15.0);
                    p->setRenderHint(QPainter::Antialiasing, true);
                    p->setPen(Qt::NoPen);
                    p->setBrush(withAlpha(colA, 240));
                    p->drawRoundedRect(tagA, 4, 4);
                    p->setFont(fontConsolas(10, true));
                    p->setPen(QColor("#0A1120"));
                    p->drawText(tagA, Qt::AlignCenter, QStringLiteral("A"));
                } else {
                    p->setPen(QPen(withAlpha(colA, 220), 1, Qt::DashLine));
                    p->drawLine(QPointF(snapX, row.y), QPointF(snapX, row.y + row.h));
                }
                // 跟随鼠标的时间提示（显示吸附后的时间）
                const QString timeTxt = QString::number(snapS / sr * 1000.0, 'f', 3) + QStringLiteral(" ms");
                p->setFont(fontConsolas(10));
                const double tw = metricsConsolas10().horizontalAdvance(timeTxt) + 12.0;
                double tx = snapX + 6.0;
                if (tx + tw > left + plotW - 2.0)
                    tx = snapX - tw - 6.0;
                tx = qBound(left + 2.0, tx, left + plotW - tw - 2.0);
                const QRectF tip(tx, row.y + 4.0, tw, 17.0);
                p->setRenderHint(QPainter::Antialiasing, true);
                p->setPen(QPen(withAlpha(pendingA ? colB : colA, 200), 1));
                p->setBrush(withAlpha(cBgCard, 240));
                p->drawRoundedRect(tip, 4, 4);
                p->setPen(cTextMain);
                p->drawText(tip, Qt::AlignCenter, timeTxt);
                p->setRenderHint(QPainter::Antialiasing, false);
            }
        }
    }

    // ===== 悬停时间线 =====
    if (!m_placeMode && m_hoverX >= left && m_hoverX <= left + plotW) {
        const double s = vStart + (m_hoverX - left) / plotW * span;
        p->setPen(QPen(cAccent, 1, Qt::DashLine));
        p->drawLine(QPointF(m_hoverX, rulerH), QPointF(m_hoverX, h));

        const QString txt = QStringLiteral("%1 ms · #%2")
                                .arg(s / sr * 1000.0, 0, 'f', 3)
                                .arg(qRound64(s));
        p->setFont(fontConsolas(10));
        const double tw = metricsConsolas10().horizontalAdvance(txt) + 12.0;
        double tx = m_hoverX + 8.0;
        if (tx + tw > w - 4.0)
            tx = m_hoverX - tw - 8.0;
        const QRectF tag(tx, rulerH + 4.0, tw, 18.0);
        p->setRenderHint(QPainter::Antialiasing, true);
        p->setPen(QPen(cAccentBorder, 1));
        p->setBrush(cBgCard);
        p->drawRoundedRect(tag, 4, 4);
        p->setPen(cTextMain);
        p->drawText(tag, Qt::AlignCenter, txt);
        p->setRenderHint(QPainter::Antialiasing, false);
    }

    // ===== 悬停自动测量（Logic 风格）：当前电平 / 脉宽 / 周期 / 占空比 / 频率 =====
    const bool hoverInPlot = !m_placeMode && !m_resizingRows && !m_dragging && m_draggingMarker == 0
                             && m_hoverX >= left && m_hoverX <= left + plotW
                             && m_hoverY >= rulerH && m_hoverY <= h;
    if (hoverInPlot && sr > 0.0) {
        const int hIdx = rowIndexAtY(m_hoverY);
        if (hIdx >= 0) {
            const RowGeom &row = m_rows.at(hIdx);
            const int ch = row.ch;
            const double hoverS = qBound(0.0, sampleAtX(m_hoverX), double(n));
            const WaveMeasure wm = measureWaveAt(m_logic->edges(ch), m_logic->initialBit(ch),
                                                 quint64(n), sr, hoverS);
            if (wm.hasData) {
                const QColor chCol = kChannelColors[ch];
                const QString levelText = wm.levelHigh ? QStringLiteral("高") : QStringLiteral("低");

                // 当前电平段起点 / 终点的细虚线
                p->setPen(QPen(withAlpha(chCol, 150), 1, Qt::DashLine));
                const double rx0 = sampleToX(double(wm.runStart));
                const double rx1 = sampleToX(double(wm.runEnd));
                if (rx0 > left + 1 && rx0 < left + plotW - 1)
                    p->drawLine(QPointF(rx0, row.y + 2), QPointF(rx0, row.y + row.h - 2));
                if (rx1 > left + 1 && rx1 < left + plotW - 1)
                    p->drawLine(QPointF(rx1, row.y + 2), QPointF(rx1, row.y + row.h - 2));

                // 波形括号：本电平脉宽（行顶）+ 周期（行底）
                if (wm.hasEdges && row.h >= 42.0) {
                    const double wpx0 = sampleToX(double(wm.runStart));
                    const double wpx1 = sampleToX(double(wm.runEnd));
                    if (wpx1 - wpx0 >= 10.0) {
                        drawMeasureBracket(p, wpx0, wpx1, row.y + 10.0, left + 1.0, left + plotW - 1.0,
                                           formatWaveTime(wm.widthSamples / sr), withAlpha(chCol, 230), cTextMain);
                    }
                    if (wm.periodic) {
                        const double ppx0 = sampleToX(double(wm.runStart));
                        const double ppx1 = sampleToX(double(wm.runStart) + wm.periodSamples);
                        if (ppx1 - ppx0 >= 10.0) {
                            drawMeasureBracket(p, ppx0, ppx1, row.y + row.h - 10.0, left + 1.0, left + plotW - 1.0,
                                               formatWaveTime(wm.periodSamples / sr), withAlpha(chCol, 230), cTextMain);
                        }
                    }
                }

                // 右侧信息卡：Duty / Freq / width⁻¹ + 电平与时间
                QStringList lines;
                if (!wm.hasEdges) {
                    lines << QStringLiteral("电平: 恒定%1（无跳变）").arg(levelText);
                    lines << QStringLiteral("Duty: N/A");
                    lines << QStringLiteral("Freq: N/A");
                    lines << QStringLiteral("width⁻¹: N/A");
                } else {
                    QString dutyText = QStringLiteral("N/A");
                    if (wm.periodic && wm.periodSamples > 0.0) {
                        const double dutyVal = qBound(0.0, wm.highSamples / wm.periodSamples, 1.0) * 100.0;
                        const double r = std::round(dutyVal * 10.0) / 10.0;
                        dutyText = (std::fabs(r - std::round(r)) < 1e-9)
                                       ? QString::number(int(std::round(r)))
                                       : QString::number(r, 'f', 1);
                        dutyText += QStringLiteral(" %");
                    }
                    const QString freqText = wm.periodic ? formatWaveFreq(sr / wm.periodSamples)
                                                         : QStringLiteral("N/A");
                    const QString invText = wm.widthSamples > 0.0 ? formatWaveFreq(sr / wm.widthSamples)
                                                                  : QStringLiteral("N/A");
                    lines << QStringLiteral("Duty: %1").arg(dutyText);
                    lines << QStringLiteral("Freq: %1").arg(freqText);
                    lines << QStringLiteral("width⁻¹: %1").arg(invText);
                    lines << QStringLiteral("电平 %1 · 已持续 %2").arg(levelText, formatWaveTime(wm.elapsedSamples / sr));
                    lines << QStringLiteral("本电平持续: %1").arg(formatWaveTime(wm.widthSamples / sr));
                    lines << QStringLiteral("到下一周期: %1").arg(
                        wm.nextCycleSamples >= 0.0 ? formatWaveTime(wm.nextCycleSamples / sr) : QStringLiteral("N/A"));
                }

                p->setFont(fontConsolas(11));
                const QFontMetrics &cfm = metricsConsolas11();
                double textW = 0.0;
                for (const QString &ln : lines)
                    textW = qMax(textW, double(cfm.horizontalAdvance(ln)));
                const double cardW = textW + 22.0;
                const double lineH = 17.0;
                const double cardH = lines.size() * lineH + 12.0;
                const double cardX = left + plotW - cardW - 8.0;
                const double cardY = qBound(rulerH + 4.0, row.y + (row.h - cardH) * 0.5,
                                            qMax(rulerH + 4.0, h - cardH - 4.0));
                p->setRenderHint(QPainter::Antialiasing, true);
                p->setPen(QPen(withAlpha(chCol, 170), 1));
                p->setBrush(withAlpha(cBgCard, 244));
                p->drawRoundedRect(QRectF(cardX, cardY, cardW, cardH), 6, 6);
                p->fillRect(QRectF(cardX + 1.0, cardY + 6.0, 3.0, cardH - 12.0), withAlpha(chCol, 230));
                for (int i = 0; i < lines.size(); ++i) {
                    p->setPen(i < 3 ? cTextMain : cTextSub);
                    p->drawText(QRectF(cardX + 12.0, cardY + 6.0 + i * lineH, textW + 6.0, lineH),
                                Qt::AlignVCenter | Qt::AlignLeft, lines.at(i));
                }
                p->setRenderHint(QPainter::Antialiasing, false);
            }
        }
    }
}
