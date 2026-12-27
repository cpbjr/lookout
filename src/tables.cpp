// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "tables.h"

#include <QRegularExpression>

namespace Tables {

namespace {

// A row split on unescaped pipes, with the outer pipes and each cell's padding taken off.
QStringList splitRow(QString line) {
    line = line.trimmed();
    if (line.startsWith(QLatin1Char('|')))
        line.remove(0, 1);
    if (line.endsWith(QLatin1Char('|')) && !line.endsWith(QLatin1String("\\|")))
        line.chop(1);
    QStringList cells;
    QString cell;
    bool escaped = false;
    for (const QChar c : line) {
        if (escaped) {
            if (c != QLatin1Char('|'))
                cell += QLatin1Char('\\');
            cell += c;
            escaped = false;
        } else if (c == QLatin1Char('\\')) {
            escaped = true;
        } else if (c == QLatin1Char('|')) {
            cells.append(cell.trimmed());
            cell.clear();
        } else {
            cell += c;
        }
    }
    if (escaped)
        cell += QLatin1Char('\\');
    cells.append(cell.trimmed());
    return cells;
}

bool hasPipe(const QString &line) {
    for (int i = 0; i < line.size(); ++i)
        if (line.at(i) == QLatin1Char('|') && (i == 0 || line.at(i - 1) != QLatin1Char('\\')))
            return true;
    return false;
}

bool separatorRow(const QString &line) {
    if (!hasPipe(line))
        return false;
    const QStringList cells = splitRow(line);
    if (cells.isEmpty())
        return false;
    for (QString cell : cells) {
        cell = cell.trimmed();
        if (cell.startsWith(QLatin1Char(':')))
            cell.remove(0, 1);
        if (cell.endsWith(QLatin1Char(':')))
            cell.chop(1);
        if (cell.isEmpty() || cell.count(QLatin1Char('-')) != cell.size())
            return false;
    }
    return true;
}

QString cellText(QString text) {
    static const QRegularExpression breaks(QStringLiteral("[\\t\\r\\n]+"));
    return text.replace(breaks, QStringLiteral(" ")).trimmed();
}

QString titleBefore(const QStringList &lines, int at) {
    int i = at - 1;
    while (i >= 0 && lines.at(i).trimmed().isEmpty())
        --i;
    if (i < 0)
        return {};
    QString line = lines.at(i).trimmed();
    const bool heading = line.startsWith(QLatin1Char('#'));
    if (heading) {
        while (line.startsWith(QLatin1Char('#')))
            line.remove(0, 1);
        line = line.trimmed();
    } else if (!line.endsWith(QLatin1Char(':'))) {
        return {};
    }
    while (line.endsWith(QLatin1Char(':')))
        line.chop(1);
    line = line.trimmed();
    static const QRegularExpression aside(QStringLiteral("\\s*\\([^()]*\\)\\s*$"));
    line.remove(aside).trimmed();
    static const QRegularExpression bullet(QStringLiteral("^[•◦▪–*-]\\s+"));
    line.remove(bullet);
    static const QRegularExpression ordered(QStringLiteral("^\\d{1,9}[.)]\\s+"));
    line.remove(ordered);
    line = line.trimmed();
    return line.size() >= 2 && line.size() <= 80 ? line : QString();
}

bool isNumberCell(const QString &raw) {
    static const QRegularExpression leading(QStringLiteral(
        R"(^\s*([+\-−]?)\s*[$€£¥]?\s*([+\-−]?)(\d[\d,]*(?:\.\d+)?|\.\d+)\s?(GB|MB|KB|TB|bn|pts?|pp|ms|%|x|×|k|K|M|B|s|h)?(.*)$)"));
    static const QRegularExpression note(QStringLiteral(R"(^\s*\([^()]*\)\s*$)"));
    const QRegularExpressionMatch m = leading.match(raw);
    if (!m.hasMatch())
        return false;
    const QString rest = m.captured(5).trimmed();
    return rest.isEmpty() || note.match(rest).hasMatch();
}

bool blankCell(const QString &raw) {
    static const QStringList blanks{QString(), QStringLiteral("-"), QStringLiteral("–"), QStringLiteral("—"),
                                    QStringLiteral("n/a"), QStringLiteral("N/A"), QStringLiteral("NA"), QStringLiteral("?")};
    return blanks.contains(raw.trimmed());
}

} // namespace

QList<Table> parse(const QString &markdown) {
    QList<Table> out;
    const QStringList lines = markdown.split(QLatin1Char('\n'));
    bool fence = false;
    for (int i = 0; i < lines.size(); ++i) {
        const QString line = lines.at(i);
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith(QLatin1String("```")) || trimmed.startsWith(QLatin1String("~~~"))) {
            fence = !fence;
            continue;
        }
        if (fence || i + 1 >= lines.size() || !hasPipe(line))
            continue;
        if (!separatorRow(lines.at(i + 1)))
            continue;
        Table table;
        table.title = titleBefore(lines, i);
        table.headers = splitRow(line);
        const int columns = int(table.headers.size());
        if (columns == 0)
            continue;
        int j = i + 2;
        for (; j < lines.size(); ++j) {
            const QString body = lines.at(j);
            if (body.trimmed().isEmpty() || !hasPipe(body))
                break;
            if (body.trimmed().startsWith(QLatin1String("```")) || body.trimmed().startsWith(QLatin1String("~~~")))
                break;
            QStringList cells = splitRow(body);
            while (cells.size() < columns)
                cells.append(QString());
            if (cells.size() > columns)
                cells = cells.mid(0, columns);
            table.rows.append(cells);
        }
        out.append(table);
        i = j - 1;
    }
    return out;
}

QString plain(const Table &table) {
    QStringList lines;
    auto row = [](const QStringList &cells) {
        QStringList out;
        for (const QString &cell : cells)
            out << cellText(cell);
        return out.join(QLatin1Char('\t'));
    };
    lines << row(table.headers);
    for (const QStringList &cells : table.rows)
        lines << row(cells);
    return lines.join(QLatin1Char('\n'));
}

QList<bool> numericColumns(const Table &table) {
    QList<bool> out;
    const int columns = int(table.headers.size());
    for (int c = 0; c < columns; ++c) {
        bool any = false;
        bool numeric = true;
        for (const QStringList &row : table.rows) {
            const QString cell = c < row.size() ? row.at(c).trimmed() : QString();
            if (blankCell(cell))
                continue;
            if (!isNumberCell(cell)) {
                numeric = false;
                break;
            }
            any = true;
        }
        out.append(numeric && any);
    }
    return out;
}

} // namespace Tables
