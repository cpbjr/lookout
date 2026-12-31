// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "workbook.h"

#include "sheets.h"

#include <QCoreApplication>
#include <QDate>
#include <QLocale>
#include <QRegularExpression>
#include <QSet>
#include <QStringDecoder>
#include <QTime>
#include <QXmlStreamReader>
#include <QtEndian>

#include <cmath>
#include <zlib.h>

namespace {
struct Words {
    Q_DECLARE_TR_FUNCTIONS(Workbook)
};
QString damaged() { return Words::tr("This workbook is damaged, encrypted or unsupported. Open the original file to inspect it."); }
QString large() { return Words::tr("This workbook is too large to preview. Save a copy to open it in a spreadsheet app."); }

constexpr int MaxColumns = 80;
constexpr qint64 PartLimit = 16000000, Budget = 32000000;

quint32 u32(const QByteArray &b, qint64 i) { return qFromLittleEndian<quint32>(b.constData() + i); }
quint16 u16(const QByteArray &b, qint64 i) { return qFromLittleEndian<quint16>(b.constData() + i); }

bool inflateRaw(const QByteArray &in, qint64 size, QByteArray *out) {
    out->resize(size);
    z_stream z{};
    if (inflateInit2(&z, -15) != Z_OK)
        return false;
    z.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(in.constData()));
    z.avail_in = uInt(in.size());
    z.next_out = reinterpret_cast<Bytef *>(out->data());
    z.avail_out = uInt(size);
    const int r = inflate(&z, Z_FINISH);
    const bool ok = r == Z_STREAM_END && z.total_out == uLong(size);
    inflateEnd(&z);
    return ok;
}

// Excel's built-in number formats.
QString baseFormat(int id) {
    static const QHash<int, QString> base{{1, "0"}, {2, "0.00"}, {3, "#,##0"}, {4, "#,##0.00"}, {5, "$#,##0"}, {6, "$#,##0"},
                                          {7, "$#,##0.00"}, {8, "$#,##0.00"}, {9, "0%"}, {10, "0.00%"}, {14, "m/d/yy"},
                                          {15, "d-mmm-yy"}, {16, "d-mmm"}, {17, "mmm-yy"}, {18, "h:mm"}, {19, "h:mm:ss"},
                                          {20, "h:mm"}, {21, "h:mm:ss"}, {22, "m/d/yy h:mm"}};
    return base.value(id);
}

// "B12" as a zero-based column and a row from 1; column -1 when it isn't one.
std::pair<int, int> coordinate(const QString &ref) {
    static const QRegularExpression re(QStringLiteral("^([A-Za-z]{1,3})([1-9]\\d{0,6})$"));
    const auto m = re.match(ref);
    if (!m.hasMatch())
        return {-1, 0};
    int column = 0;
    for (QChar ch : m.captured(1).toUpper())
        column = column * 26 + ch.unicode() - 'A' + 1;
    if (column > 16384)
        return {-1, 0};
    return {column - 1, m.captured(2).toInt()};
}

// A cell's words: plain text and rich-text runs, not phonetic hints.
QString inlineText(QXmlStreamReader &x, const QString &end) {
    QString out;
    int depth = 0; // inside <rPh> or <phoneticPr>
    while (!x.atEnd()) {
        x.readNext();
        if (x.isStartElement()) {
            if (x.name() == u"rPh")
                ++depth;
            else if (x.name() == u"t" && depth == 0)
                out += x.readElementText(QXmlStreamReader::IncludeChildElements);
        } else if (x.isEndElement()) {
            if (x.name() == u"rPh")
                --depth;
            else if (x.name() == end)
                break;
        }
    }
    return out;
}

bool unsafeXml(const QByteArray &source) {
    static const QRegularExpression re(QStringLiteral("<!DOCTYPE|<!ENTITY|<\\?xml-stylesheet"), QRegularExpression::CaseInsensitiveOption);
    return re.match(QString::fromUtf8(source.left(4096))).hasMatch() || source.contains("<!ENTITY") || source.contains("<!DOCTYPE");
}

QString duration(double n, QChar unit, const QString &rest) {
    const qint64 seconds = qRound64(std::abs(n) * 86400);
    const qint64 minutes = seconds / 60;
    const auto pad = [](qint64 v) { return QString::number(v).rightJustified(2, u'0'); };
    QStringList parts;
    if (unit == u's')
        parts << QString::number(seconds);
    else if (unit == u'm') {
        parts << QString::number(minutes);
        if (rest.contains(u's', Qt::CaseInsensitive))
            parts << pad(seconds % 60);
    } else {
        parts << QString::number(minutes / 60);
        if (rest.contains(QRegularExpression(QStringLiteral("[ms]"), QRegularExpression::CaseInsensitiveOption)))
            parts << pad(minutes % 60);
        if (rest.contains(u's', Qt::CaseInsensitive))
            parts << pad(seconds % 60);
    }
    return (n < 0 && seconds ? QStringLiteral("-") : QString()) + parts.join(u':');
}

// The currency a format writes, and on which side: a literal, a quoted symbol or a [$€-407] token.
std::pair<QString, QString> currency(const QString &section) {
    static const QRegularExpression tokens(QStringLiteral(R"re(\[\$([^\]-]+)(?:-[^\]]*)?\]|\[[^\]]*\]|"([^"]*)"|\\(.)|[_*].|([$€¥£₹]))re"));
    static const QRegularExpression symbol(QStringLiteral("[$€¥£₹]"));
    QString label;
    qsizetype at = -1;
    for (auto it = tokens.globalMatch(section); it.hasNext();) {
        const auto m = it.next();
        if (!m.captured(1).isEmpty() || symbol.match(m.captured(2) + m.captured(3) + m.captured(4)).hasMatch()) {
            label = (m.captured(1) + m.captured(2) + m.captured(3) + m.captured(4)).trimmed();
            at = m.capturedStart();
            break;
        }
    }
    if (at < 0 || label.isEmpty())
        return {};
    QString digits = section;
    static const QRegularExpression hide(QStringLiteral(R"re(\[[^\]]*\]|"[^"]*"|\\.)re"));
    for (auto it = hide.globalMatch(section); it.hasNext();) {
        const auto m = it.next();
        digits.replace(m.capturedStart(), m.capturedLength(), QString(m.capturedLength(), u' '));
    }
    const qsizetype digit = digits.indexOf(QRegularExpression(QStringLiteral("[0#?]")));
    if (digit >= 0 && at < digit)
        return {label, {}};
    return {{}, label};
}
} // namespace

namespace Workbook {

bool isWorkbook(const QString &name) { return name.endsWith(QLatin1String(".xlsx"), Qt::CaseInsensitive); }
QString tooLarge() { return large(); }

QHash<QString, QByteArray> unzip(const QByteArray &b, QString *error) {
    QHash<QString, QByteArray> out;
    const auto refuse = [&](const QString &why) {
        if (error)
            *error = why;
        return QHash<QString, QByteArray>();
    };
    if (b.size() > MaxBytes)
        return refuse(large());
    if (b.size() < 22)
        return refuse(damaged());
    qint64 end = b.size() - 22;
    const qint64 floor = std::max<qint64>(0, b.size() - 65557);
    while (end >= floor && u32(b, end) != 0x06054b50)
        --end;
    if (end < floor || end + 22 + u16(b, end + 20) != b.size() || u16(b, end + 4) || u16(b, end + 6) || u16(b, end + 8) != u16(b, end + 10))
        return refuse(damaged());
    const int count = u16(b, end + 10);
    qint64 at = u32(b, end + 16);
    if (count > 4096 || at + u32(b, end + 12) != end)
        return refuse(damaged());
    qint64 budget = Budget;
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    for (int n = 0; n < count; ++n) {
        if (at + 46 > end || u32(b, at) != 0x02014b50 || (u16(b, at + 8) & 1))
            return refuse(damaged());
        const quint16 method = u16(b, at + 10);
        const quint32 crc = u32(b, at + 16), length = u32(b, at + 20), size = u32(b, at + 24);
        const quint16 nameLength = u16(b, at + 28);
        const qint64 local = u32(b, at + 42);
        if (at + 46 + nameLength > end)
            return refuse(damaged());
        const QByteArray rawName = b.mid(at + 46, nameLength);
        const QString name = utf8.decode(rawName);
        if (utf8.hasError() || name.isEmpty() || name.startsWith(u'/') || name.split(u'/').contains(QStringLiteral(".."))
            || name.contains(u'\\') || name.contains(QChar(0)) || out.contains(name) || local + 30 > end || u32(b, local) != 0x04034b50
            || (u16(b, local + 6) & 1) || u16(b, local + 8) != method || u16(b, local + 26) != nameLength || b.mid(local + 30, nameLength) != rawName)
            return refuse(damaged());
        const qint64 start = local + 30 + nameLength + u16(b, local + 28);
        if (start + length > qint64(u32(b, end + 16)))
            return refuse(damaged());
        at += 46 + nameLength + u16(b, at + 30) + u16(b, at + 32);
        // Only the parts a preview reads are opened.
        if (!name.startsWith(QLatin1String("xl/")) || !(name.endsWith(QLatin1String(".xml")) || name.endsWith(QLatin1String(".rels"))))
            continue;
        if (size > PartLimit || (budget -= size) < 0)
            return refuse(large());
        const QByteArray raw = b.mid(start, length);
        QByteArray plain;
        if (method == 0)
            plain = raw;
        else if (method != 8 || !inflateRaw(raw, size, &plain))
            return refuse(damaged());
        if (plain.size() != qint64(size) || crc32(0, reinterpret_cast<const Bytef *>(plain.constData()), uInt(plain.size())) != crc)
            return refuse(damaged());
        out.insert(name, plain);
    }
    if (at != end)
        return refuse(damaged());
    return out;
}

QString formatted(const QString &value, const QString &format, bool epoch1904) {
    bool ok = false;
    const double n = value.toDouble(&ok);
    if (!ok || format.isEmpty() || format.size() > 255 || format.compare(QLatin1String("General"), Qt::CaseInsensitive) == 0) {
        if (ok && std::isfinite(n))
            return QString::number(n, 'g', 10);
        return value;
    }
    const QStringList sections = format.split(u';');
    const QString section = sections.first();
    QString plain = section;
    plain.remove(QRegularExpression(QStringLiteral(R"re("[^"]*"|\\.|_.)re")));
    static const QRegularExpression elapsedRe(QStringLiteral("\\[(h+|m+|s+)\\]"), QRegularExpression::CaseInsensitiveOption);
    const auto elapsed = elapsedRe.match(plain);
    if (elapsed.hasMatch())
        return duration(n, elapsed.captured(1).at(0).toLower(), plain.mid(elapsed.capturedEnd()));
    QString shape = plain;
    shape.remove(QRegularExpression(QStringLiteral(R"re(\[[^\]]*\])re")));
    // The file's own way to show a loss or a zero, such as (1,250) or a dash.
    if (n < 0 && sections.size() > 1 && sections.at(1).contains(QRegularExpression(QStringLiteral("[0#]")))) {
        const QString below = sections.at(1);
        const QString loss = formatted(QString::number(-n, 'g', 17), below, epoch1904);
        QString bare = below;
        bare.remove(QRegularExpression(QStringLiteral("_.")));
        if (bare.contains(u'('))
            return u'(' + loss + u')';
        bare.remove(QRegularExpression(QStringLiteral(R"re(\[[^\]]*\])re")));
        return bare.contains(u'-') ? u'-' + loss : loss;
    }
    if (n == 0 && sections.size() > 2) {
        QString zero = sections.at(2);
        QString bare = zero;
        bare.remove(QRegularExpression(QStringLiteral(R"re("[^"]*"|\\.)re")));
        if (!bare.contains(QRegularExpression(QStringLiteral("[0#?]"))) && zero.contains(u'-'))
            return QStringLiteral("-");
    }
    const bool time = shape.contains(QRegularExpression(QStringLiteral("[hs]"), QRegularExpression::CaseInsensitiveOption));
    const bool date = shape.contains(QRegularExpression(QStringLiteral("[yd]"), QRegularExpression::CaseInsensitiveOption))
                      || (!time && shape.contains(u'm', Qt::CaseInsensitive));
    const QLocale locale;
    if (date || time) {
        const QDate base = epoch1904 ? QDate(1904, 1, 1) : QDate(1899, 12, n < 60 ? 31 : 30);
        const qint64 ms = qRound64(n * 86400000.0);
        const qint64 days = ms >= 0 ? ms / 86400000 : -((-ms + 86400000 - 1) / 86400000);
        const QDate day = base.addDays(days);
        const QTime clock = QTime(0, 0).addMSecs(int(ms - days * 86400000));
        if (!day.isValid() || day.year() > 9999)
            return value;
        if (date && time)
            return locale.toString(day, QLocale::ShortFormat) + u' ' + locale.toString(clock, QLocale::ShortFormat);
        if (date)
            return locale.toString(day, QLocale::ShortFormat);
        return locale.toString(clock, QLocale::ShortFormat);
    }
    if (!shape.contains(QRegularExpression(QStringLiteral("[0#]"))))
        return value;
    const auto decimalsMatch = QRegularExpression(QStringLiteral("\\.([0#]+)")).match(shape);
    const QString decimals = decimalsMatch.captured(1);
    const int least = int(QString(decimals).remove(u'#').size()), most = int(std::min<qsizetype>(15, decimals.size()));
    const bool percent = shape.contains(u'%');
    const auto [before, after] = currency(section);
    double shown = percent ? n * 100 : n;
    if (!before.isEmpty())
        shown = std::abs(shown);
    QLocale numbers = locale;
    numbers.setNumberOptions(shape.contains(u',') ? QLocale::NumberOptions() : QLocale::OmitGroupSeparator);
    QString text = numbers.toString(shown, 'f', most);
    // Trailing optional digits (#) drop, down to the required ones.
    if (most > least && text.contains(locale.decimalPoint())) {
        const qsizetype point = text.indexOf(locale.decimalPoint());
        qsizetype cut = text.size();
        while (cut > point + 1 + least && text.at(cut - 1) == u'0')
            --cut;
        if (cut == point + 1)
            --cut;
        text.truncate(cut);
    }
    if (percent)
        text += u'%';
    return (!before.isEmpty() && n < 0 ? QStringLiteral("-") : QString()) + before + text + (after.isEmpty() ? QString() : after);
}

QVariantMap read(const QByteArray &bytes) {
    QString error;
    const QHash<QString, QByteArray> parts = unzip(bytes, &error);
    if (parts.isEmpty())
        return {{"error", error.isEmpty() ? damaged() : error}};
    for (auto it = parts.cbegin(); it != parts.cend(); ++it)
        if (unsafeXml(it.value()))
            return {{"error", damaged()}};
    const auto refuse = [](const QString &why) { return QVariantMap{{"error", why}}; };

    // The workbook's sheets, in order, and whether its dates count from 1904.
    struct Def { QString name, rid; bool visible; };
    QList<Def> defs;
    bool epoch1904 = false;
    {
        QXmlStreamReader x(parts.value(QStringLiteral("xl/workbook.xml")));
        bool root = false;
        while (!x.atEnd()) {
            x.readNext();
            if (!x.isStartElement())
                continue;
            if (!root) {
                if (x.name() != u"workbook")
                    return refuse(damaged());
                root = true;
                continue;
            }
            if (x.name() == u"workbookPr") {
                const QString e = x.attributes().value(QStringLiteral("date1904")).toString();
                epoch1904 = e == u"1" || e == u"true";
            } else if (x.name() == u"sheet") {
                QString rid;
                for (const auto &a : x.attributes())
                    if (a.name() == u"id" && (a.namespaceUri().contains(u"relationships") || a.prefix() == u"r"))
                        rid = a.value().toString();
                const QString state = x.attributes().value(QStringLiteral("state")).toString();
                defs << Def{x.attributes().value(QStringLiteral("name")).toString(), rid, state.isEmpty() || state == u"visible"};
                if (defs.size() > 100)
                    return refuse(large());
            }
        }
        if (x.hasError() || !root)
            return refuse(damaged());
    }
    // Which part each sheet is: only an internal worksheet part, never a guessed sheetN.xml.
    QHash<QString, QString> links;
    {
        QXmlStreamReader x(parts.value(QStringLiteral("xl/_rels/workbook.xml.rels")));
        static const QRegularExpression target(QStringLiteral("^(?:/?xl/)?(worksheets/[^/\\\\]+\\.xml)$"));
        while (!x.atEnd()) {
            x.readNext();
            if (!x.isStartElement() || x.name() != u"Relationship")
                continue;
            const auto a = x.attributes();
            const QString id = a.value(QStringLiteral("Id")).toString();
            if (id.isEmpty() || links.contains(id))
                return refuse(damaged());
            const QString mode = a.value(QStringLiteral("TargetMode")).toString();
            const QString type = a.value(QStringLiteral("Type")).toString();
            const auto m = target.match(a.value(QStringLiteral("Target")).toString());
            links.insert(id, (mode.isEmpty() || mode == u"Internal") && (type.isEmpty() || type.endsWith(u"/worksheet")) && m.hasMatch()
                                 ? QStringLiteral("xl/") + m.captured(1) : QString());
        }
        if (x.hasError())
            return refuse(damaged());
    }
    QStringList strings;
    {
        QXmlStreamReader x(parts.value(QStringLiteral("xl/sharedStrings.xml")));
        while (!x.atEnd()) {
            x.readNext();
            if (x.isStartElement() && x.name() == u"si")
                strings << inlineText(x, QStringLiteral("si"));
        }
        if (x.hasError())
            return refuse(damaged());
    }
    QStringList styles; // a format per cell style
    {
        QHash<int, QString> formats;
        QXmlStreamReader x(parts.value(QStringLiteral("xl/styles.xml")));
        bool cellXfs = false;
        while (!x.atEnd()) {
            x.readNext();
            if (x.isStartElement() && x.name() == u"numFmt")
                formats.insert(x.attributes().value(QStringLiteral("numFmtId")).toInt(), x.attributes().value(QStringLiteral("formatCode")).toString());
            else if (x.isStartElement() && x.name() == u"cellXfs")
                cellXfs = true;
            else if (x.isEndElement() && x.name() == u"cellXfs")
                cellXfs = false;
            else if (cellXfs && x.isStartElement() && x.name() == u"xf") {
                const int id = x.attributes().value(QStringLiteral("numFmtId")).toInt();
                styles << (formats.contains(id) ? formats.value(id) : baseFormat(id));
            }
        }
        if (x.hasError())
            return refuse(damaged());
    }

    QVariantList sheets;
    qint64 characters = 16000000;
    for (int i = 0; i < defs.size(); ++i) {
        const Def &def = defs.at(i);
        const QString path = links.value(def.rid);
        if (!def.visible || path.isEmpty())
            continue;
        if (!parts.contains(path))
            return refuse(damaged());
        QXmlStreamReader x(parts.value(path));
        QList<QStringList> cells;
        QList<QList<double>> numbers;
        int width = 0, lastRow = 0;
        bool root = false, data = false, wide = false;
        int row = 0, last = -1;
        while (!x.atEnd()) {
            x.readNext();
            if (x.isStartElement()) {
                if (!root) {
                    if (x.name() != u"worksheet")
                        return refuse(damaged());
                    root = true;
                } else if (x.name() == u"sheetData")
                    data = true;
                else if (data && x.name() == u"row") {
                    const QString r = x.attributes().value(QStringLiteral("r")).toString();
                    const int at = r.isEmpty() ? lastRow + 1 : r.toInt();
                    if (at <= lastRow || at > 1048576)
                        return refuse(damaged());
                    row = lastRow = at;
                    last = -1;
                } else if (data && x.name() == u"c") {
                    const auto a = x.attributes();
                    const QString ref = a.value(QStringLiteral("r")).toString();
                    int column = last + 1;
                    if (!ref.isEmpty()) {
                        const auto [c, r] = coordinate(ref);
                        if (c < 0 || r != row)
                            return refuse(damaged());
                        column = c;
                    }
                    if (column <= last || column >= 16384)
                        return refuse(damaged());
                    last = column;
                    const QString type = a.value(QStringLiteral("t")).toString();
                    const int style = a.value(QStringLiteral("s")).toInt();
                    QString v, formula, inlineWords;
                    while (!x.atEnd()) {
                        x.readNext();
                        if (x.isStartElement() && x.name() == u"v")
                            v = x.readElementText();
                        else if (x.isStartElement() && x.name() == u"f")
                            formula = x.readElementText();
                        else if (x.isStartElement() && x.name() == u"is")
                            inlineWords = inlineText(x, QStringLiteral("is"));
                        else if (x.isEndElement() && x.name() == u"c")
                            break;
                    }
                    width = std::max(width, std::min(column + 1, MaxColumns));
                    if (column >= MaxColumns) {
                        wide = true;
                        continue;
                    }
                    if (row > 1001)
                        continue;
                    QString value = v;
                    double number = qQNaN();
                    if (type == u"inlineStr")
                        value = inlineWords;
                    else if (type == u"s") {
                        bool ok = false;
                        const int index = v.toInt(&ok);
                        value = ok && index >= 0 ? strings.value(index) : QString();
                    } else if (type == u"b")
                        value = v == u"1" || v == u"true" ? QStringLiteral("TRUE") : v == u"0" || v == u"false" ? QStringLiteral("FALSE") : QString();
                    else if ((type.isEmpty() || type == u"n") && !v.trimmed().isEmpty()) {
                        bool ok = false;
                        number = v.toDouble(&ok);
                        if (ok && std::isfinite(number))
                            value = formatted(v, styles.value(style), epoch1904);
                        else
                            number = qQNaN();
                    }
                    // A formula the file saved no value for: its text, as HQ 2 shows one it can't work out.
                    if (value.isEmpty() && !formula.isEmpty() && type != u"s")
                        value = u'=' + formula;
                    if ((characters -= value.size()) < 0)
                        return refuse(large());
                    while (cells.size() < row)
                        cells << QStringList();
                    while (numbers.size() < row)
                        numbers << QList<double>();
                    QStringList &line = cells[row - 1];
                    while (line.size() <= column)
                        line << QString();
                    line[column] = value;
                    QList<double> &keys = numbers[row - 1];
                    while (keys.size() <= column)
                        keys << qQNaN();
                    keys[column] = number;
                }
            } else if (x.isEndElement() && x.name() == u"sheetData")
                data = false;
        }
        if (x.hasError() || !root)
            return refuse(damaged());
        // The preview's rows: no more than 40,000 cells, and no sparse sheet's last row number trusted.
        const int count = width ? std::min({lastRow, 1001, 1 + 40000 / width}) : 0;
        QList<QStringList> grid;
        QList<QList<double>> keys;
        for (int r = 0; r < count; ++r) {
            QStringList line = cells.value(r);
            QList<double> k = numbers.value(r);
            while (line.size() < width)
                line << QString();
            while (k.size() < width)
                k << qQNaN();
            grid << line.mid(0, width);
            keys << k.mid(0, width);
        }
        // The headings: the first row near the top that is all words, fills most of the width and has rows under it.
        int head = 0;
        if (width >= 2)
            for (int r = 0; r < std::min<qsizetype>(12, grid.size()); ++r) {
                int filled = 0;
                bool anyNumber = false;
                for (int c = 0; c < width; ++c) {
                    filled += !grid.at(r).at(c).isEmpty();
                    anyNumber = anyNumber || !std::isnan(keys.at(r).at(c));
                }
                if (filled >= std::max(2, (width * 6 + 9) / 10) && !anyNumber) {
                    head = r + 1 < grid.size() ? r : 0;
                    break;
                }
            }
        QVariantList titles;
        for (int r = 0; r < head; ++r) {
            QStringList words = grid.at(r);
            words.removeAll(QString());
            if (!words.isEmpty())
                titles << words.join(QStringLiteral(" · "));
        }
        QVariantMap sheet = grid.isEmpty() ? QVariantMap{{"headers", QVariantList()}, {"rows", QVariantList()}} : Sheets::table(grid.mid(head));
        QVariantList keyRows;
        for (int r = head + 1; r < keys.size(); ++r) {
            QVariantList k;
            for (double d : keys.at(r))
                k << (std::isnan(d) ? QVariant() : QVariant(d));
            keyRows << QVariant(k);
        }
        sheet.insert("keys", keyRows);
        // A column of numbers lines up on the right, whatever its format writes.
        QVariantList amounts;
        for (int c = 0; c < width; ++c) {
            int filled = 0, numeric = 0;
            for (int r = head + 1; r < std::min<qsizetype>(keys.size(), head + 201); ++r) {
                filled += !grid.at(r).at(c).isEmpty();
                numeric += !std::isnan(keys.at(r).at(c));
            }
            amounts << (filled > 0 && numeric * 2 > filled);
        }
        if (!grid.isEmpty())
            sheet.insert("amounts", amounts);
        sheet.insert("name", def.name.isEmpty() ? Words::tr("Sheet %1").arg(i + 1) : def.name);
        sheet.insert("titles", titles);
        sheet.insert("first", head + 2);
        sheet.insert("total", std::max(0, lastRow - head - 1));
        sheet.insert("cut", lastRow > count || wide);
        sheet.insert("wide", wide);
        sheets << sheet;
    }
    if (sheets.isEmpty())
        return refuse(damaged());
    return {{"sheets", sheets}};
}

} // namespace Workbook
