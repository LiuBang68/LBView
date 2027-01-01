#pragma once

#include <QList>
#include <QString>
#include <QVector>

// 终端 ANSI 转义序列解析（SGR 颜色/粗体/下划线，支持 16 色、256 色与 24 位真彩色）。
// 其他 CSI / OSC 控制序列（光标移动、清屏、标题等）会被丢弃，不显示在日志中。
struct AnsiHighlight {
    QString text;
    QString color; // #RRGGBB
};

namespace AnsiText {

// 去掉全部 ANSI 控制序列后的纯文本
QString stripAnsi(const QString &input);

// 转换为 Qt 富文本（HTML）。当输入中既没有 ANSI 样式、也没有命中任何高亮规则时返回空字符串，
// 调用方可用它判断该行是否需要以 StyledText 渲染（空 = 按普通文本显示）。
QString toHtml(const QString &input, const QList<AnsiHighlight> &highlights = {});

} // namespace AnsiText
