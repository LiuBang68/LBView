#include "ansi.h"

namespace {

struct AnsiState {
    QString fg;
    QString bg;
    bool bold = false;
    bool underline = false;
};

struct AnsiSegment {
    QString text;
    QString fg;
    QString bg;
    bool bold = false;
    bool underline = false;
    bool sameStyle(const AnsiSegment &o) const
    {
        return fg == o.fg && bg == o.bg && bold == o.bold && underline == o.underline;
    }
};

const char *const kPalette16[16] = {
    "#6B7280", "#F87171", "#4ADE80", "#FBBF24", "#60A5FA", "#C084FC", "#22D3EE", "#E5E7EB",
    "#9CA3AF", "#FCA5A5", "#86EFAC", "#FDE68A", "#93C5FD", "#D8B4FE", "#67E8F9", "#FFFFFF"
};

QString hexColor(int r, int g, int b)
{
    return QStringLiteral("#%1%2%3")
        .arg(qBound(0, r, 255), 2, 16, QLatin1Char('0'))
        .arg(qBound(0, g, 255), 2, 16, QLatin1Char('0'))
        .arg(qBound(0, b, 255), 2, 16, QLatin1Char('0'))
        .toUpper();
}

QString color256(int index)
{
    index = qBound(0, index, 255);
    if (index < 16)
        return QString::fromLatin1(kPalette16[index]);
    if (index < 232) {
        static const int levels[6] = {0, 95, 135, 175, 215, 255};
        const int n = index - 16;
        return hexColor(levels[(n / 36) % 6], levels[(n / 6) % 6], levels[n % 6]);
    }
    const int v = 8 + (index - 232) * 10;
    return hexColor(v, v, v);
}

void applySgr(const QVector<int> &params, AnsiState &st)
{
    for (int i = 0; i < params.size(); ++i) {
        const int c = params.at(i);
        if (c == 0) {
            st = AnsiState();
        } else if (c == 1) {
            st.bold = true;
        } else if (c == 4) {
            st.underline = true;
        } else if (c == 22) {
            st.bold = false;
        } else if (c == 24) {
            st.underline = false;
        } else if (c == 39) {
            st.fg.clear();
        } else if (c == 49) {
            st.bg.clear();
        } else if (c >= 30 && c <= 37) {
            st.fg = QString::fromLatin1(kPalette16[c - 30]);
        } else if (c >= 90 && c <= 97) {
            st.fg = QString::fromLatin1(kPalette16[c - 90 + 8]);
        } else if (c >= 40 && c <= 47) {
            st.bg = QString::fromLatin1(kPalette16[c - 40]);
        } else if (c >= 100 && c <= 107) {
            st.bg = QString::fromLatin1(kPalette16[c - 100 + 8]);
        } else if (c == 38 || c == 48) {
            const bool isBg = (c == 48);
            if (i + 1 < params.size() && params.at(i + 1) == 5 && i + 2 < params.size()) {
                const QString col = color256(params.at(i + 2));
                if (isBg) st.bg = col; else st.fg = col;
                i += 2;
            } else if (i + 1 < params.size() && params.at(i + 1) == 2 && i + 4 < params.size()) {
                const QString col = hexColor(params.at(i + 2), params.at(i + 3), params.at(i + 4));
                if (isBg) st.bg = col; else st.fg = col;
                i += 4;
            } else {
                i = params.size();
            }
        }
        // 其它 SGR（斜体、闪烁、反显等）忽略
    }
}

QVector<int> parseParams(const QString &s)
{
    QVector<int> out;
    if (s.isEmpty()) {
        out.append(0);
        return out;
    }
    const QStringList parts = s.split(QLatin1Char(';'));
    for (const QString &p : parts) {
        bool ok = false;
        const int v = p.toInt(&ok);
        out.append(ok ? v : 0);
    }
    return out;
}

QVector<AnsiSegment> parseSegments(const QString &input)
{
    QVector<AnsiSegment> segs;
    AnsiState st;
    QString cur;
    auto flush = [&]() {
        if (cur.isEmpty())
            return;
        AnsiSegment seg;
        seg.text = cur;
        seg.fg = st.fg;
        seg.bg = st.bg;
        seg.bold = st.bold;
        seg.underline = st.underline;
        if (!segs.isEmpty() && segs.last().sameStyle(seg))
            segs.last().text += cur;
        else
            segs.append(seg);
        cur.clear();
    };

    const int len = input.size();
    int i = 0;
    while (i < len) {
        const QChar c = input.at(i);
        if (c.unicode() != 0x1B) {
            cur.append(c);
            ++i;
            continue;
        }
        // ESC 序列
        if (i + 1 >= len)
            break;
        const QChar next = input.at(i + 1);
        if (next == QLatin1Char('[')) {
            int j = i + 2;
            while (j < len && input.at(j).unicode() < 0x40)
                ++j;
            if (j >= len)
                break;
            const QChar finalCh = input.at(j);
            if (finalCh == QLatin1Char('m')) {
                flush();
                applySgr(parseParams(input.mid(i + 2, j - (i + 2))), st);
            }
            i = j + 1;
        } else if (next == QLatin1Char(']')) {
            // OSC：直到 BEL 或 ST（ESC \）
            int j = i + 2;
            while (j < len) {
                if (input.at(j) == QChar(0x07)) {
                    ++j;
                    break;
                }
                if (input.at(j).unicode() == 0x1B && j + 1 < len && input.at(j + 1) == QLatin1Char('\\')) {
                    j += 2;
                    break;
                }
                ++j;
            }
            i = j;
        } else {
            // 两字节/带参数 ESC 序列（如 ESC ( B）
            int j = i + 1;
            if (next == QLatin1Char('(') || next == QLatin1Char(')') || next == QLatin1Char('#'))
                j = i + 3;
            else
                j = i + 2;
            i = qMin(j, len);
        }
    }
    flush();
    return segs;
}

QString escapeHtml(const QString &text)
{
    return text.toHtmlEscaped();
}

// 在纯文本片段中按高亮规则插入 <span>，返回 HTML，并记录是否命中
QString applyHighlightsToText(const QString &text, const QList<AnsiHighlight> &rules, bool &matched)
{
    if (rules.isEmpty() || text.isEmpty())
        return escapeHtml(text);
    QString out;
    int pos = 0;
    while (pos < text.size()) {
        int bestPos = -1;
        int bestLen = 0;
        QString bestColor;
        for (const AnsiHighlight &r : rules) {
            if (r.text.isEmpty())
                continue;
            const int idx = text.indexOf(r.text, pos, Qt::CaseInsensitive);
            if (idx < 0)
                continue;
            if (bestPos < 0 || idx < bestPos || (idx == bestPos && r.text.size() > bestLen)) {
                bestPos = idx;
                bestLen = r.text.size();
                bestColor = r.color.isEmpty() ? QStringLiteral("#FBBF24") : r.color;
            }
        }
        if (bestPos < 0) {
            out += escapeHtml(text.mid(pos));
            break;
        }
        if (bestPos > pos)
            out += escapeHtml(text.mid(pos, bestPos - pos));
        out += QStringLiteral("<span style=\"color:%1;font-weight:700;\">%2</span>")
                   .arg(bestColor, escapeHtml(text.mid(bestPos, bestLen)));
        matched = true;
        pos = bestPos + bestLen;
    }
    return out;
}

QString spanHtml(const AnsiSegment &seg, const QString &inner)
{
    QString style;
    if (!seg.fg.isEmpty())
        style += QStringLiteral("color:%1;").arg(seg.fg);
    if (!seg.bg.isEmpty())
        style += QStringLiteral("background-color:%1;").arg(seg.bg);
    if (seg.bold)
        style += QStringLiteral("font-weight:700;");
    if (seg.underline)
        style += QStringLiteral("text-decoration:underline;");
    if (style.isEmpty())
        return inner;
    return QStringLiteral("<span style=\"%1\">%2</span>").arg(style, inner);
}

} // namespace

namespace AnsiText {

QString stripAnsi(const QString &input)
{
    if (!input.contains(QChar(0x1B)))
        return input;
    const QVector<AnsiSegment> segs = parseSegments(input);
    QString out;
    out.reserve(input.size());
    for (const AnsiSegment &s : segs)
        out += s.text;
    return out;
}

QString toHtml(const QString &input, const QList<AnsiHighlight> &highlights)
{
    const bool hasAnsi = input.contains(QChar(0x1B));
    if (!hasAnsi) {
        // 绝大多数日志行没有 ANSI 转义：跳过分段解析，仅在有高亮规则时才处理
        if (highlights.isEmpty())
            return QString();
        bool matched = false;
        const QString inner = applyHighlightsToText(input, highlights, matched);
        return matched ? inner : QString();
    }
    bool matched = false;
    const QVector<AnsiSegment> segs = parseSegments(input);
    QString out;
    out.reserve(input.size() + 32);
    for (const AnsiSegment &s : segs) {
        const QString inner = applyHighlightsToText(s.text, highlights, matched);
        out += spanHtml(s, inner);
    }
    return out;
}

} // namespace AnsiText
