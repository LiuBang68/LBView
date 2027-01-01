#pragma once

#include <QString>
#include <QVector>

// 逻辑分析仪悬停自动测量（纯计算，不依赖界面，便于自测）：
// 给定某通道的跳变沿表与鼠标所在采样位置，计算当前电平持续时间、周期、占空比、频率、
// 脉宽倒数以及距离下一次同电平周期还有多久。
struct WaveMeasure {
    bool hasData = false;
    bool hasEdges = false;      // 整段数据里该通道是否存在跳变沿
    bool periodic = false;      // 是否能算出一个完整周期
    bool levelHigh = false;     // 光标所在位置的电平（true = 高）
    bool runClosed = false;     // 当前电平段是否在数据内被真实跳变沿结束（否则被数据末尾截断）
    quint64 runStart = 0;       // 当前电平段起点（采样点）
    quint64 runEnd = 0;         // 当前电平段终点（采样点）
    double sample = 0.0;        // 光标处的采样点位置
    double widthSamples = 0.0;  // 本电平段总长度（采样点）
    double elapsedSamples = 0.0;// 光标已处于该电平的时间（采样点）
    double remainSamples = 0.0; // 距离本电平段结束还有多久（采样点）
    double periodSamples = 0.0; // 周期（同向相邻跳变沿间隔，采样点）
    double highSamples = 0.0;   // 该周期内高电平时间（采样点）
    double nextCycleSamples = -1.0; // 光标到下一次同电平周期起点的距离（采样点，-1 = 未知）
};

WaveMeasure measureWaveAt(const QVector<quint32> &edges, bool initialBit, quint64 sampleCount,
                          double sampleRate, double atSample);

// 自动单位格式化
QString formatWaveTime(double seconds);
QString formatWaveFreq(double hz);
