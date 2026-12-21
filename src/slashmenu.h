// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <functional>

class GatewayClient;

// The slash menu (HQ's spec 3x-composer §9): typing "/" in the composer lists the gateway's commands and skills,
// narrowed as you type, then a command's options once it has a space after it.
namespace Slash {

struct Command {
    QString name;        // "/compress"
    QString description; // without its "(usage: …)"
    QString usage;       // "[focus topic]", when the catalog gives one
    QString category;    // "Session", or "Skills"
    bool skill = false;
    bool takesArgument = false;
};

// The catalog from commands.catalog: its commands by category, then its skills under Skills, without the ones the
// desktop shows elsewhere.
QList<Command> fromCatalog(const QJsonObject &catalog);
// The ones that start with `query`, then the ones that hold it, case ignored.
QList<Command> matching(const QList<Command> &commands, const QString &query);
// "/compress focus" → {"compress", "focus"}; "/" → {"", ""}.
QPair<QString, QString> parse(const QString &text);

} // namespace Slash

class SlashMenu : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool open READ open NOTIFY changed)
    // [{kind: "header" | "command" | "option" | "loading" | "empty", title, detail, index}]
    Q_PROPERTY(QVariantList rows READ rows NOTIFY changed)
    Q_PROPERTY(int pickable READ pickable NOTIFY changed)

public:
    explicit SlashMenu(QObject *parent = nullptr);
    void setClient(GatewayClient *client) { m_client = client; }
    // Where completions are read for: the chat's session, else its bot.
    void setScope(std::function<QJsonObject()> scope) { m_scope = std::move(scope); }
    // Tests shorten the wait after a keystroke.
    void setDebounce(int ms) { m_debounce.setInterval(ms); }

    bool open() const { return m_open; }
    QVariantList rows() const { return m_rows; }
    int pickable() const { return m_items.size(); }
    const QList<Slash::Command> &catalog() const { return m_catalog; }
    // Whether the catalog lists this command, and whether it takes something after it.
    bool knows(const QString &name) const;

    // The composer's text, as it changes.
    Q_INVOKABLE void setText(const QString &text);
    Q_INVOKABLE void close();
    // The row `index` of the pickable ones: {action: "send" | "insert", text}. A command with nothing after it sends;
    // one that takes something, or an option, goes into the field.
    Q_INVOKABLE QVariantMap pick(int index) const;
    // Forget the catalog, as on a switch of gateway or bot.
    void reset();

signals:
    void changed();

private:
    void loadCatalog();
    void rebuild();
    void complete();

    struct Item {
        QString kind; // "command" or "option"
        QString title;
        QString detail;
        QString insert;
        bool sends = false;
    };

    QPointer<GatewayClient> m_client;
    std::function<QJsonObject()> m_scope;
    QList<Slash::Command> m_catalog;
    bool m_catalogLoaded = false;
    bool m_catalogLoading = false;
    bool m_catalogFailed = false;
    QString m_text;
    bool m_open = false;
    QVariantList m_rows;
    QList<Item> m_items;
    // What complete.slash answered for the text as it was then.
    QString m_completedFor;
    QList<QJsonObject> m_completions;
    int m_replaceFrom = -1;
    bool m_completeUnsupported = false;
    int m_generation = 0;         // a reset drops what was asked before it
    int m_completeGeneration = 0; // a newer keystroke drops an older completion
    QTimer m_debounce;
};
