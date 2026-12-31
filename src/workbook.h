// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

// Excel workbooks (.xlsx) in the same grid as CSV files (HQ 2's workbook.ts): each visible sheet, its words and
// numbers as the file formats them (dates, times, percentages, currency, decimals and thousands), a formula as the
// value the file saved, and the title rows above the headings kept apart. A preview only: the file is read in memory,
// never written, and a damaged, encrypted or unusually large workbook is refused with words that say so.
namespace Workbook {

constexpr qint64 MaxBytes = 24 * 1024 * 1024;

bool isWorkbook(const QString &name);
QString tooLarge();
// The ZIP's entries by name, decompressed and checked (CRC, sizes, no paths that climb out, no encryption).
// Empty with *error set when the archive is refused.
QHash<QString, QByteArray> unzip(const QByteArray &bytes, QString *error);
// A number as a cell's format shows it, as HQ 2 shows it.
QString formatted(const QString &value, const QString &format, bool epoch1904);
// {sheets: [sheet, …]}, each sheet a grid as Sheets::view makes one, with name, titles (the lines above the
// headings), first (the file's row number of the first row) and keys (numbers to sort by, per row and column);
// or {error}.
QVariantMap read(const QByteArray &bytes);

} // namespace Workbook
