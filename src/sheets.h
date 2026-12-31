// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <QVariantMap>

// CSV and TSV files as a grid (HQ 2's TablePreview and sheetLayout): lettered columns, numbered rows, amounts on
// the right, each column as wide as what it holds (within limits), and the cell you pick shown whole above.
namespace Sheets {

constexpr int MaxRows = 5000;

// Whether a file of this name opens as a sheet: .csv or .tsv (any case).
bool isSheet(const QString &name);
// RFC 4180 rows: quoted cells keep commas, quotes ("") and line breaks; a tab for .tsv. Blank trailing rows dropped.
QList<QStringList> parse(const QString &text, QChar separator);
// "A", "B", … "Z", "AA", as a spreadsheet names columns.
QString columnLetters(int index);
// A cell that reads as an amount: 12, -3.5, 1,200, $4.99, 15%, (20); not 007.
bool isAmount(const QString &text);
// What QML draws: {headers, letters, rows (lists of strings), amounts (bool per column), widths (characters per
// column), label (the first filled text column), total (rows in the file), cut (whether more rows than MaxRows)}.
QVariantMap view(const QString &text, const QString &name);
// The same from rows already read: the first row is the headings.
QVariantMap table(const QList<QStringList> &rows);
// The rows matching every word typed (any column), in file order; `sort` a column index (or -1), `descending`.
QVariantList rowsFor(const QVariantMap &sheet, const QString &filter, int sort, bool descending);

} // namespace Sheets
