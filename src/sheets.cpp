// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "sheets.h"

#include <QRegularExpression>
#include <algorithm>

namespace Sheets {

bool isSheet(const QString &name) {
    const QString ext = name.section(QLatin1Char('.'), -1).toLower();
    return name.contains(QLatin1Char('.')) && (ext == u"csv" || ext == u"tsv");
}

QList<QStringList> parse(const QString &text, QChar separator) {
    QList<QStringList> rows;
    QStringList row;
    QString cell;
    bool quoted = false, wasQuoted = false;
    const qsizetype n = text.size();
    qsizetype i = text.startsWith(QChar(0xFEFF)) ? 1 : 0; // a byte order mark
    for (; i < n; ++i) {
        const QChar c = text.at(i);
        if (quoted) {
            if (c == u'"') {
                if (i + 1 < n && text.at(i + 1) == u'"') {
                    cell += u'"';
                    ++i;
                } else {
                    quoted = false;
                }
            } else {
                cell += c;
            }
            continue;
        }
        if (c == u'"' && cell.isEmpty() && !wasQuoted) {
            quoted = wasQuoted = true;
        } else if (c == separator) {
            row << cell;
            cell.clear();
            wasQuoted = false;
        } else if (c == u'\r' || c == u'\n') {
            if (c == u'\r' && i + 1 < n && text.at(i + 1) == u'\n')
                ++i;
            row << cell;
            rows << row;
            row.clear();
            cell.clear();
            wasQuoted = false;
        } else {
            cell += c;
        }
    }
    if (!cell.isEmpty() || !row.isEmpty() || wasQuoted) {
        row << cell;
        rows << row;
    }
    while (!rows.isEmpty() && std::all_of(rows.last().cbegin(), rows.last().cend(), [](const QString &s) { return s.trimmed().isEmpty(); }))
        rows.removeLast();
    return rows;
}

QString columnLetters(int index) {
    QString name;
    for (int n = index + 1; n > 0; n = (n - 1) / 26)
        name.prepend(QChar(u'A' + (n - 1) % 26));
    return name;
}

bool isAmount(const QString &text) {
    static const QRegularExpression amount(QStringLiteral(R"(^[-+(]*[$€£¥]?\s?[-+]?\d[\d,]*(\.\d+)?\s?%?\)?$)"));
    static const QRegularExpression padded(QStringLiteral("^0\\d"));
    const QString t = text.trimmed();
    return amount.match(t).hasMatch() && !padded.match(t).hasMatch();
}

QVariantMap view(const QString &text, const QString &name) {
    const bool tabs = name.section(QLatin1Char('.'), -1).toLower() == u"tsv";
    return table(parse(text, tabs ? QChar(u'\t') : QChar(u',')));
}

QVariantMap table(const QList<QStringList> &all) {
    if (all.isEmpty())
        return {};
    int columns = 0;
    for (const QStringList &r : all)
        columns = std::max(columns, int(r.size()));
    QStringList headers = all.first();
    while (headers.size() < columns)
        headers << QString();
    const qsizetype body = all.size() - 1;
    QVariantList rows, letters, amounts, widths;
    QList<int> filled(columns, 0), numeric(columns, 0), longest(columns, 0);
    for (int c = 0; c < columns; ++c)
        longest[c] = int(headers.at(c).size());
    for (qsizetype r = 1; r < all.size() && r <= MaxRows; ++r) {
        QStringList row = all.at(r);
        while (row.size() < columns)
            row << QString();
        if (r <= 200) // a sample, so filtering and sorting don't move the columns
            for (int c = 0; c < columns; ++c) {
                const QString &v = row.at(c);
                if (v.isEmpty())
                    continue;
                ++filled[c];
                if (isAmount(v))
                    ++numeric[c];
                longest[c] = std::max(longest[c], int(v.size()));
            }
        rows << row;
    }
    int label = -1, first = -1;
    for (int c = 0; c < columns; ++c) {
        const bool amount = numeric[c] * 2 > filled[c] && filled[c] > 0;
        letters << columnLetters(c);
        amounts << amount;
        widths << std::min(32, std::max(longest[c] ? 6 : 4, 2 + longest[c]));
        if (first < 0 && filled[c] > 0)
            first = c;
    }
    for (int c = 0; c < columns && label < 0; ++c)
        if (first >= 0 && c <= first + 1 && filled[c] > 0 && !amounts.at(c).toBool())
            label = c;
    QVariantList shownHeaders;
    for (const QString &h : std::as_const(headers))
        shownHeaders << (h.size() > 80 ? h.left(80) + u'…' : h);
    return {{"headers", shownHeaders}, {"letters", letters}, {"rows", rows}, {"amounts", amounts}, {"widths", widths},
            {"label", label < 0 ? first : label}, {"total", int(body)}, {"cut", body > MaxRows}};
}

QVariantList rowsFor(const QVariantMap &sheet, const QString &filter, int sort, bool descending) {
    const QVariantList rows = sheet.value("rows").toList();
    const QStringList words = filter.toLower().split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    QList<int> kept;
    for (int i = 0; i < rows.size(); ++i) {
        const QString joined = rows.at(i).toStringList().join(QLatin1Char(' ')).toLower();
        if (std::all_of(words.cbegin(), words.cend(), [&](const QString &w) { return joined.contains(w); }))
            kept << i;
    }
    const QVariantList amounts = sheet.value("amounts").toList();
    // A workbook's own numbers sort its dates, money and percentages as numbers.
    const QVariantList keys = sheet.value("keys").toList();
    const auto key = [&keys](int row, int column) { return keys.value(row).toList().value(column); };
    if (sort >= 0 && sort < amounts.size()) {
        const bool amount = amounts.at(sort).toBool();
        const auto number = [](QString s) {
            s.remove(QRegularExpression(QStringLiteral("[$€£¥,%\\s]")));
            const bool negative = s.startsWith(u'(') && s.endsWith(u')');
            s.remove(u'(').remove(u')');
            bool ok = false;
            const double v = s.toDouble(&ok);
            return ok ? (negative ? -v : v) : 0.0;
        };
        std::stable_sort(kept.begin(), kept.end(), [&](int a, int b) {
            const QString x = rows.at(a).toStringList().value(sort), y = rows.at(b).toStringList().value(sort);
            // Blank cells go last whichever way it sorts.
            if (x.trimmed().isEmpty() != y.trimmed().isEmpty())
                return y.trimmed().isEmpty();
            const QVariant kx = key(a, sort), ky = key(b, sort);
            if (kx.isValid() && ky.isValid()) {
                const double p = kx.toDouble(), q = ky.toDouble();
                return descending ? p > q : p < q;
            }
            const int cmp = amount ? (number(x) < number(y) ? -1 : number(x) > number(y) ? 1 : 0)
                                   : QString::localeAwareCompare(x, y);
            return descending ? cmp > 0 : cmp < 0;
        });
    }
    QVariantList out;
    for (int i : std::as_const(kept))
        out << QVariantMap{{"number", i + sheet.value("first", 1).toInt()}, {"cells", rows.at(i)}};
    return out;
}

} // namespace Sheets
