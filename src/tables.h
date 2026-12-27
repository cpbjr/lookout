// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QList>
#include <QString>
#include <QStringList>

// Markdown tables in a reply (HQ's spec 3x-transcript §3.4): the table sheet and Copy as Text use the
// same parsed rows.
namespace Tables {

struct Table {
    QString title;          // the words above that introduce it, else empty
    QStringList headers;
    QList<QStringList> rows;
};

// The GitHub-flavoured tables in `markdown`, skipping fenced code blocks.
QList<Table> parse(const QString &markdown);
// The table's cells as tab-separated text, one row per line, whitespace inside a cell flattened.
QString plain(const Table &table);
// Columns whose filled body cells are all numbers, for right alignment.
QList<bool> numericColumns(const Table &table);

} // namespace Tables
