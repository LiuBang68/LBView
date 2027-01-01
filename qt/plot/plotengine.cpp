#include "plotengine.h"

#include <QFile>
#include <QTextStream>
#include <QFileInfo>
#include <QtEndian>
#include <cmath>
#include <cstring>
#include <limits>

namespace {

const char *const kPlotColors[] = {
    "#22D3EE", "#FACC15", "#F472B6", "#34D399", "#FB923C", "#A78BFA", "#F87171", "#60A5FA",
    "#2DD4BF", "#A3E635", "#E879F9", "#FBBF24", "#38BDF8", "#4ADE80", "#FCA5A5", "#C4B5FD"
};

} // namespace

PlotEngine::PlotEngine(QObject *parent)
    : QObject(parent)
{
    for (int i = 0; i < kMaxChannels; ++i)
        m_visible[i] = true;
    m_updateTimer.setSingleShot(true);
    m_updateTimer.setInterval(33);
    connect(&m_updateTimer, &QTimer::timeout, this, &PlotEngine::flushUpdate);
}

QColor PlotEngine::channelColor(int ch)
{
    return QColor(QString::fromLatin1(kPlotColors[qBound(0, ch, 15)]));
}

QString PlotEngine::channelColorName(int ch)
{
    return QString::fromLatin1(kPlotColors[qBound(0, ch, 15)]);
}

QString PlotEngine::protocolName() const
{
    switch (m_protocol) {
    case JustFloat: return QStringLiteral("JustFloat");
    case RawData: return QStringLiteral("RawData");
    default: return QStringLiteral("FireWater");
    }
}

void PlotEngine::resetData()
{
    m_textBuf.clear();
    m_binBuf.clear();
    m_head = 0;
    m_count = 0;
    m_channels = 0;
    m_total = 0;
    m_rawBytes = 0;
    for (int i = 0; i < kMaxChannels; ++i)
        m_visible[i] = true;
    m_dirty = false;
    m_updateTimer.stop();
    m_clock.invalidate();
}

void PlotEngine::setProtocol(int protocol)
{
    protocol = qBound(0, protocol, 2);
    if (m_protocol == protocol)
        return;
    m_protocol = protocol;
    resetData();
    emit configChanged();
    emit statsChanged();
    emit dataUpdated();
}

void PlotEngine::setPaused(bool paused)
{
    if (m_paused == paused)
        return;
    m_paused = paused;
    emit pausedChanged();
}

void PlotEngine::scheduleUpdate()
{
    m_dirty = true;
    if (!m_updateTimer.isActive())
        m_updateTimer.start();
}

void PlotEngine::flushUpdate()
{
    if (!m_dirty)
        return;
    m_dirty = false;
    emit statsChanged();
    emit dataUpdated();
}

void PlotEngine::addFrame(const QVector<float> &values)
{
    if (values.isEmpty())
        return;
    const int n = qMin(values.size(), kMaxChannels);
    if (m_ring.isEmpty())
        m_ring.resize(kMaxFrames);
    if (!m_clock.isValid())
        m_clock.start();
    Frame &f = m_ring[m_head];
    f.tUs = m_clock.nsecsElapsed() / 1000;
    for (int i = 0; i < kMaxChannels; ++i)
        f.v[i] = std::numeric_limits<float>::quiet_NaN();
    for (int i = 0; i < n; ++i)
        f.v[i] = values.at(i);
    m_head = (m_head + 1) % kMaxFrames;
    if (m_count < kMaxFrames)
        ++m_count;
    ++m_total;
    if (n > m_channels)
        m_channels = n;
}

double PlotEngine::xAt(int idx) const
{
    if (idx < 0 || idx >= m_count)
        return 0.0;
    return double(m_total - m_count + idx);
}

void PlotEngine::addFrameAt(const QVector<float> &values, double timeMs)
{
    addFrame(values);
    if (m_count > 0) {
        int ri = (m_head - 1 + kMaxFrames) % kMaxFrames;
        m_ring[ri].tUs = qint64(std::llround(timeMs * 1000.0));
    }
    scheduleUpdate();
}

double PlotEngine::timeMsAt(int idx) const
{
    if (idx < 0 || idx >= m_count || m_ring.isEmpty())
        return 0.0;
    int ri = m_head - m_count + idx;
    while (ri < 0)
        ri += kMaxFrames;
    ri %= kMaxFrames;
    return double(m_ring.at(ri).tUs) / 1000.0;
}

double PlotEngine::latestTimeMs() const
{
    return m_count > 0 ? timeMsAt(m_count - 1) : 0.0;
}

float PlotEngine::valueAt(int idx, int ch) const
{
    if (idx < 0 || idx >= m_count || ch < 0 || ch >= kMaxChannels || m_ring.isEmpty())
        return std::numeric_limits<float>::quiet_NaN();
    int ri = m_head - m_count + idx;
    while (ri < 0)
        ri += kMaxFrames;
    ri %= kMaxFrames;
    return m_ring.at(ri).v[ch];
}

bool PlotEngine::channelVisible(int ch) const
{
    return ch >= 0 && ch < kMaxChannels && m_visible[ch];
}

void PlotEngine::setChannelVisible(int ch, bool visible)
{
    if (ch < 0 || ch >= kMaxChannels || m_visible[ch] == visible)
        return;
    m_visible[ch] = visible;
    emit statsChanged();
    emit dataUpdated();
}

void PlotEngine::toggleChannel(int ch)
{
    if (ch < 0 || ch >= kMaxChannels)
        return;
    setChannelVisible(ch, !m_visible[ch]);
}

QVariantList PlotEngine::channels() const
{
    QVariantList out;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    for (int ch = 0; ch < m_channels; ++ch) {
        QVariantMap m;
        m.insert(QStringLiteral("index"), ch);
        m.insert(QStringLiteral("name"), QStringLiteral("CH%1").arg(ch));
        m.insert(QStringLiteral("color"), channelColorName(ch));
        m.insert(QStringLiteral("visible"), m_visible[ch]);
        float v = nan;
        if (m_count > 0)
            v = valueAt(m_count - 1, ch);
        if (std::isfinite(v)) {
            m.insert(QStringLiteral("hasValue"), true);
            m.insert(QStringLiteral("value"), double(v));
        } else {
            m.insert(QStringLiteral("hasValue"), false);
            m.insert(QStringLiteral("value"), 0.0);
        }
        out.append(m);
    }
    return out;
}

void PlotEngine::clear()
{
    resetData();
    emit statsChanged();
    emit dataUpdated();
}

bool PlotEngine::exportCsv(const QUrl &url)
{
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
        return false;
    QTextStream out(&file);
    out.setEncoding(QStringConverter::Utf8);
    out << QStringLiteral("sample");
    for (int ch = 0; ch < m_channels; ++ch)
        out << QStringLiteral(",CH%1").arg(ch);
    out << '\n';
    const double startX = double(m_total - m_count);
    for (int i = 0; i < m_count; ++i) {
        out << QString::number(startX + i, 'f', 0);
        for (int ch = 0; ch < m_channels; ++ch) {
            const float v = valueAt(i, ch);
            if (std::isfinite(v))
                out << ',' << QString::number(double(v), 'g', 7);
            else
                out << ',';
        }
        out << '\n';
    }
    file.close();
    return true;
}

void PlotEngine::feed(const QByteArray &data)
{
    if (data.isEmpty() || m_paused)
        return;
    switch (m_protocol) {
    case RawData:
        m_rawBytes += data.size();
        scheduleUpdate();
        break;
    case FireWater:
        m_textBuf += data;
        processFireWater();
        scheduleUpdate();
        break;
    case JustFloat:
        m_binBuf += data;
        processJustFloat();
        scheduleUpdate();
        break;
    default:
        break;
    }
}

void PlotEngine::processFireWater()
{
    for (;;) {
        const int nl = m_textBuf.indexOf('\n');
        if (nl < 0)
            break;
        QByteArray line = m_textBuf.left(nl);
        m_textBuf.remove(0, nl + 1);
        if (line.endsWith('\r'))
            line.chop(1);
        line = line.trimmed();
        if (line.isEmpty())
            continue;

        QByteArray dataPart = line;
        const int colon = line.lastIndexOf(':');
        if (colon >= 0) {
            const QByteArray prefix = line.left(colon).trimmed();
            if (prefix == "image")
                continue; // 图片前导帧，本工具不支持
            dataPart = line.mid(colon + 1);
        }
        const QList<QByteArray> tokens = dataPart.split(',');
        QVector<float> values;
        values.reserve(tokens.size());
        bool ok = true;
        for (QByteArray tok : tokens) {
            tok = tok.trimmed();
            if (tok.isEmpty()) {
                ok = false;
                break;
            }
            bool converted = false;
            const double d = tok.toDouble(&converted);
            if (!converted || !std::isfinite(d)) {
                ok = false;
                break;
            }
            values.append(static_cast<float>(d));
        }
        if (!ok || values.isEmpty())
            continue;
        addFrame(values);
    }
    if (m_textBuf.size() > 8192)
        m_textBuf.clear(); // 长时间无换行的异常数据，避免缓存无限增长
}

void PlotEngine::processJustFloat()
{
    for (;;) {
        const int n = m_binBuf.size();
        int tailPos = -1;
        for (int i = 0; i + 3 < n; ++i) {
            if (static_cast<quint8>(m_binBuf.at(i)) == 0x00
                    && static_cast<quint8>(m_binBuf.at(i + 1)) == 0x00
                    && static_cast<quint8>(m_binBuf.at(i + 2)) == 0x80
                    && static_cast<quint8>(m_binBuf.at(i + 3)) == 0x7F) {
                tailPos = i;
                break;
            }
        }
        if (tailPos < 0)
            break;
        const int payload = tailPos;
        if (payload > 0 && payload % 4 == 0 && payload / 4 <= kMaxChannels) {
            QVector<float> values;
            values.reserve(payload / 4);
            for (int i = 0; i < payload; i += 4) {
                const quint32 bits = qFromLittleEndian<quint32>(
                        reinterpret_cast<const uchar *>(m_binBuf.constData() + i));
                float f = 0.0f;
                std::memcpy(&f, &bits, sizeof(f));
                values.append(std::isfinite(f) ? f : std::numeric_limits<float>::quiet_NaN());
            }
            addFrame(values);
        }
        m_binBuf.remove(0, tailPos + 4);
    }
    // 没有帧尾时最多保留一个完整帧的长度，噪声不会无限累积
    const int maxKeep = kMaxChannels * 4 + 3;
    if (m_binBuf.size() > maxKeep)
        m_binBuf = m_binBuf.right(maxKeep);
}
