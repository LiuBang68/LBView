#include "logicmeasure.h"

#include <algorithm>
#include <cmath>

WaveMeasure measureWaveAt(const QVector<quint32> &edges, bool initialBit, quint64 sampleCount,
                          double sampleRate, double atSample)
{
    WaveMeasure m;
    if (sampleCount == 0 || sampleRate <= 0.0)
        return m;
    m.hasData = true;
    m.sample = qBound(0.0, atSample, double(sampleCount));
    const quint64 s = static_cast<quint64>(std::floor(qMin(m.sample, double(sampleCount - 1))));

    // 光标之前的跳变沿数量（<= s 的沿）
    const size_t idx = static_cast<size_t>(
        std::upper_bound(edges.begin(), edges.end(), static_cast<quint32>(s)) - edges.begin());
    m.hasEdges = !edges.isEmpty();
    m.levelHigh = initialBit ^ ((idx & 1u) != 0);
    m.runStart = idx > 0 ? edges.at(int(idx) - 1) : 0;
    m.runClosed = idx < static_cast<size_t>(edges.size());
    m.runEnd = m.runClosed ? edges.at(int(idx)) : sampleCount;
    m.elapsedSamples = qMax(0.0, m.sample - double(m.runStart));
    m.remainSamples = qMax(0.0, double(m.runEnd) - m.sample);
    m.widthSamples = double(m.runEnd - m.runStart);

    const int nEdges = edges.size();
    if (idx >= 1 && int(idx) + 1 < nEdges) {
        // 当前电平段由 edges[idx-1] 开始，下一个同向沿为 edges[idx+1]
        const int k = int(idx) - 1;
        const double e0 = double(edges.at(k));
        const double e1 = double(edges.at(k + 1));
        const double e2 = double(edges.at(k + 2));
        m.periodSamples = e2 - e0;
        m.highSamples = m.levelHigh ? (e1 - e0) : (e2 - e1);
        m.periodic = m.periodSamples > 0.0;
        m.nextCycleSamples = qMax(0.0, e2 - m.sample);
    } else if (idx == 0 && nEdges >= 3) {
        // 光标位于第一个跳变沿之前：当前电平段从 0 开始（电平等于初始电平），
        // 用从第一个沿开始的一个完整周期估计频率/占空比
        const bool levelAfterFirst = !initialBit;
        const double e0 = double(edges.at(0));
        const double e1 = double(edges.at(1));
        const double e2 = double(edges.at(2));
        m.periodSamples = e2 - e0;
        m.highSamples = levelAfterFirst ? (e1 - e0) : (e2 - e1);
        m.periodic = m.periodSamples > 0.0;
        m.nextCycleSamples = qMax(0.0, e1 - m.sample);
    }
    return m;
}

namespace {

QString trimNum(double v, int maxDecimals)
{
    QString s = QString::number(v, 'f', maxDecimals);
    if (s.contains(QLatin1Char('.'))) {
        while (s.endsWith(QLatin1Char('0')))
            s.chop(1);
        if (s.endsWith(QLatin1Char('.')))
            s.chop(1);
    }
    return s;
}

} // namespace

QString formatWaveTime(double seconds)
{
    const double a = std::fabs(seconds);
    if (a < 1e-6)
        return trimNum(seconds * 1e9, 1) + QStringLiteral(" ns");
    if (a < 1e-3)
        return trimNum(seconds * 1e6, 2) + QStringLiteral(" µs");
    if (a < 1.0)
        return trimNum(seconds * 1e3, 2) + QStringLiteral(" ms");
    return trimNum(seconds, 3) + QStringLiteral(" s");
}

QString formatWaveFreq(double hz)
{
    const double a = std::fabs(hz);
    if (a >= 1e9)
        return trimNum(hz / 1e9, 3) + QStringLiteral(" GHz");
    if (a >= 1e6)
        return trimNum(hz / 1e6, 3) + QStringLiteral(" MHz");
    if (a >= 1e3)
        return trimNum(hz / 1e3, 3) + QStringLiteral(" kHz");
    return trimNum(hz, 2) + QStringLiteral(" Hz");
}
