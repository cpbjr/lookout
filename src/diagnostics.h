// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QDateTime>
#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QVariantList>
#include <functional>

// Diagnostics (HQ's spec 3x-diagnostics §2 to §5): what went wrong and how the connection has done, kept so a bug
// report can carry it, with passwords, tokens and web-address details taken out first.
namespace Diagnostics {

inline constexpr auto Mask = "[redacted]";

// HQ's redactor (§5): private keys, long quoted runs, message content, credential headers and assignments, a web
// address's sign-in and query, bearer and provider keys, and long ids, each replaced with [redacted]. Idempotent.
QString redact(const QString &text);

// Milliseconds since Lookout started.
qint64 sinceStart();

struct Error {
    QString message;
    QDateTime at;
    QString run; // which launch it came from
};

// Equal messages folded into one, newest first (HQ's recentErrors, §3).
struct Folded {
    QString message;
    int count = 0;
    QDateTime last;
};
QList<Folded> fold(const QList<Error> &errors, int show = 20);
// "×5 · last 4:03 PM": either part only when it applies.
QString meta(const Folded &error);

// One row of a section, and the section: the page and Copy Diagnostics read the same rows.
struct Row {
    QString label;
    QString value;
    QString raw; // the name copied beside the label, when there is one
};
struct Section {
    QString title;
    QList<Row> rows;
    QString listTitle; // a list under the rows, such as the recent reconnects
    QList<Row> list;
    QString listEmpty;
};
// The copied text (§4): every line redacted on its own.
QString report(const QList<Section> &sections, const QList<Folded> &errors, const QList<Error> &earlier,
               const QDateTime &now);

// The errors of this launch and the launches before it of this version, kept on disk (the last 20).
class Log : public QObject {
    Q_OBJECT

public:
    static Log &instance();
    // Where the kept errors are, and this version: another version's are dropped.
    void setStore(const QString &path, const QString &build);
    void error(const QString &message);
    QList<Error> recent() const { return m_recent; } // this launch, newest first, at most 100
    QList<Error> earlier() const { return m_earlier; } // launches before this one, oldest first
    QString run() const { return m_run; }
    // For tests: forget everything, as a fresh launch with another run id.
    void reset();

signals:
    void changed();

private:
    Log();
    void save();

    QString m_path;
    QString m_build;
    QString m_run;
    QList<Error> m_recent;
    QList<Error> m_earlier;
    QList<Error> m_kept; // what the file holds, this launch's included
};

// Records a failure shown to the person, and returns it unchanged to show.
QString failed(const QString &message);

// The connection's history since launch (§2.2): tries, how each ended, and the reconnects after the first.
class Connections {
public:
    enum class State { Idle, Trying, Connected, Failed };
    void trying();
    void connected();
    void failed(const QString &why);
    void stopped();

    int attempts() const { return m_attempts; }
    int reconnects() const { return m_reconnects; }
    qint64 firstConnectedAt() const { return m_firstAt; } // since start, -1 until connected
    qint64 firstConnectMs() const { return m_firstMs; }   // how long the first try took, -1 until then
    struct Outcome {
        QString text;
        QDateTime at;
    };
    QList<Outcome> recent() const { return m_recent; } // newest first, at most 12

private:
    void note(const QString &text);

    State m_state = State::Idle;
    QElapsedTimer m_try;
    int m_attempts = 0;
    int m_reconnects = 0;
    bool m_everConnected = false;
    qint64 m_firstAt = -1;
    qint64 m_firstMs = -1;
    QList<Outcome> m_recent;
};

} // namespace Diagnostics

// The Diagnostics page under Settings (§2): its sections as QML reads them, and Copy Diagnostics.
class DiagnosticsPage : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList sections READ sections NOTIFY changed)
    Q_PROPERTY(QVariantList errors READ errors NOTIFY changed)
    Q_PROPERTY(QVariantList earlier READ earlier NOTIFY changed)
    Q_PROPERTY(int errorCount READ errorCount NOTIFY changed)
    Q_PROPERTY(bool copied READ copied NOTIFY copiedChanged)

public:
    explicit DiagnosticsPage(QObject *parent = nullptr);
    void setCollector(std::function<QList<Diagnostics::Section>()> collect) { m_collect = std::move(collect); }

    QVariantList sections() const;
    QVariantList errors() const;
    QVariantList earlier() const;
    int errorCount() const;
    bool copied() const { return m_copied; }

    Q_INVOKABLE void refresh();
    Q_INVOKABLE QString report() const;
    // On the clipboard, and "Copied" for 2 seconds; a second press starts the 2 seconds again.
    Q_INVOKABLE void copy();
    // When the window first showed.
    Q_INVOKABLE void markReady();
    qint64 readyAt() const { return m_readyAt; }

signals:
    void changed();
    void copiedChanged();

private:
    std::function<QList<Diagnostics::Section>()> m_collect;
    QList<Diagnostics::Section> m_sections;
    QList<Diagnostics::Folded> m_errors;
    QList<Diagnostics::Error> m_earlier;
    bool m_copied = false;
    QTimer m_copiedTimer;
    qint64 m_readyAt = -1;
};
