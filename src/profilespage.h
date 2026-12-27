// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantList>

class GatewayClient;

// Bot Profiles, under Settings (HQ's spec 3x-morepages §10): every profile with its model and skills, a profile's
// facts, its SOUL.md (shown as Instructions) read and edited, and Rename Bot and Delete Bot for any but the default.
namespace BotProfiles {

struct Row {
    QString name;
    QString path;
    bool isDefault = false;
    QString model;
    QString provider;
    int skills = 0;
    bool hasSkills = false;
    QString displayName;
};

// GET /api/profiles' answer: named rows, each once, the default first.
QList<Row> rows(const QJsonObject &answer);
// The name rule: lowercase letters, digits, hyphens and underscores, starting with a letter or digit, 64 at most.
bool validName(const QString &name);
// What Rename makes of a typed name: "ok", "unchanged", "invalid" (also for "default") or "taken".
QString check(const QString &typed, const QString &current, const QStringList &existing);
// "No skills", "1 skill", "3 skills".
QString skills(int count);
// The line under a profile's name: "<id> · <model> · <skills>", each part only when known.
QString line(const Row &row);
// SHA-256 of the text, in hex.
QString hash(const QString &text);
// A kept draft: the first line names the hash of the gateway's text it began from, the rest is the text as typed.
QByteArray encodeDraft(const QString &text, const QString &baseHash);
bool decodeDraft(const QByteArray &data, QString *text, QString *baseHash);
// Whether the file changed on the gateway since the edit began.
bool changedOnGateway(const QString &baseHash, bool baseExists, const QString &now, bool nowExists);
// Delete Bot's question.
QString deleteMessage(const QString &name);

// One model the gateway's catalog offers a bot: its provider and the model's id and name.
struct ModelChoice {
    QString provider;
    QString providerName;
    QString model;
    QString name;
};
// GET /api/model/options' answer: every provider's models, in the gateway's order.
QList<ModelChoice> modelChoices(const QJsonObject &answer);
// What picking a default model applies to, in HQ's words.
QString modelScope(const QString &title, bool isDefault);

} // namespace BotProfiles

class ProfilesPage : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool loaded READ loaded NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QString stale READ stale NOTIFY changed)
    // [{name, title, line, isDefault}], filtered by the query.
    Q_PROPERTY(QVariantList rows READ rows NOTIFY changed)
    Q_PROPERTY(QString count READ count NOTIFY changed)
    Q_PROPERTY(QString query READ query WRITE setQuery NOTIFY changed)
    // The profile whose page is open ("" for the list): {name, title, model, provider, skills, path, isDefault}.
    Q_PROPERTY(QVariantMap open READ openRow NOTIFY changed)
    Q_PROPERTY(bool online READ online WRITE setOnline NOTIFY changed)
    Q_PROPERTY(bool renaming READ renaming NOTIFY changed)
    Q_PROPERTY(bool deleting READ deleting NOTIFY changed)
    // Instructions (SOUL.md): "" (closed), "loading", "failed", "shown".
    Q_PROPERTY(QString soulState READ soulState NOTIFY soulChanged)
    Q_PROPERTY(QString soulText READ soulText NOTIFY soulChanged)
    Q_PROPERTY(bool soulExists READ soulExists NOTIFY soulChanged)
    Q_PROPERTY(QString soulError READ soulError NOTIFY soulChanged)
    Q_PROPERTY(bool saving READ saving NOTIFY soulChanged)
    Q_PROPERTY(QString saveError READ saveError NOTIFY soulChanged)
    // A kept draft that differs from the gateway's text, offered back when the editor opens.
    Q_PROPERTY(bool draftOffered READ draftOffered NOTIFY soulChanged)
    // The file changed on the gateway since it was read: Replace It, Use Their Version or Cancel.
    Q_PROPERTY(bool conflict READ conflict NOTIFY soulChanged)
    // A profile's own Default Model: "" (closed), "loading", "failed", "shown".
    Q_PROPERTY(QString modelState READ modelState NOTIFY modelChanged)
    Q_PROPERTY(QString modelError READ modelError NOTIFY modelChanged)
    Q_PROPERTY(QVariantList modelChoices READ modelChoicesVariant NOTIFY modelChanged)
    Q_PROPERTY(QString modelScope READ modelScopeText NOTIFY changed)
    Q_PROPERTY(bool switching READ switching NOTIFY modelChanged)
    // The gateway asks first for an expensive model: the question and its title.
    Q_PROPERTY(QString modelConfirm READ modelConfirm NOTIFY modelChanged)
    Q_PROPERTY(QString modelConfirmTitle READ modelConfirmTitle NOTIFY modelChanged)
    // A refused or failed pick, shown with Try Again.
    Q_PROPERTY(QString modelSaveError READ modelSaveError NOTIFY modelChanged)

public:
    explicit ProfilesPage(QObject *parent = nullptr);
    void setClient(GatewayClient *client) { m_client = client; }
    // Where drafts are kept ("" keeps none), and the bots' display names from the roster.
    void setStore(const QString &dir) { m_store = dir; }
    void setNames(const QHash<QString, QString> &names);

    bool loaded() const { return m_loaded; }
    QString error() const { return m_error; }
    QString stale() const { return m_stale; }
    QVariantList rows() const;
    QString count() const;
    QString query() const { return m_query; }
    void setQuery(const QString &query);
    QVariantMap openRow() const;
    bool online() const { return m_online; }
    void setOnline(bool online);
    bool renaming() const { return m_renaming; }
    bool deleting() const { return m_deleting; }
    QString soulState() const { return m_soulState; }
    QString soulText() const { return m_soulText; }
    bool soulExists() const { return m_soulExists; }
    QString soulError() const { return m_soulError; }
    bool saving() const { return m_saving; }
    QString saveError() const { return m_saveError; }
    bool draftOffered() const { return m_draftOffered; }
    bool conflict() const { return m_conflict; }
    QString modelState() const { return m_modelState; }
    QString modelError() const { return m_modelError; }
    QVariantList modelChoicesVariant() const;
    QString modelScopeText() const;
    bool switching() const { return m_switching; }
    QString modelConfirm() const { return m_modelConfirm; }
    QString modelConfirmTitle() const { return m_modelConfirmTitle; }
    QString modelSaveError() const { return m_modelSaveError; }

    Q_INVOKABLE void load();
    Q_INVOKABLE void openProfile(const QString &name);
    Q_INVOKABLE void closeProfile();
    Q_INVOKABLE QString title(const QString &name) const;
    Q_INVOKABLE void copy(const QString &text) const;

    // Rename Bot: the check as it's typed, and the write.
    Q_INVOKABLE QString renameCheck(const QString &typed) const;
    Q_INVOKABLE void rename(const QString &name, const QString &newName);
    // Delete Bot, after its question.
    Q_INVOKABLE void remove(const QString &name);
    Q_INVOKABLE QString deleteMessage(const QString &name) const { return BotProfiles::deleteMessage(title(name)); }

    // Instructions.
    Q_INVOKABLE void openSoul();
    Q_INVOKABLE void closeSoul();
    // What's typed, kept as a draft after a pause in typing.
    Q_INVOKABLE void typed(const QString &text);
    // The kept draft's text, and dropping it.
    Q_INVOKABLE QString restoreDraft();
    Q_INVOKABLE void discardDraft();
    // Save reads the file again first; a change there asks before it's replaced.
    Q_INVOKABLE void save(const QString &text);
    Q_INVOKABLE void replaceTheirs();
    Q_INVOKABLE void useTheirs();
    Q_INVOKABLE void cancelConflict();
    // Cancel or Discard Changes: nothing typed is kept.
    Q_INVOKABLE void endEditing();

    // A bot's own Default Model, from that bot's own catalog.
    Q_INVOKABLE void openModelChooser();
    Q_INVOKABLE void closeModelChooser();
    Q_INVOKABLE void chooseModel(const QString &provider, const QString &model);
    Q_INVOKABLE void confirmModel();
    Q_INVOKABLE void cancelModelConfirm();
    Q_INVOKABLE void retryModel();

signals:
    void changed();
    void soulChanged();
    void modelChanged();
    // The roster has to be read again: a bot was renamed or deleted.
    void rosterChanged();
    void renamed(const QString &from, const QString &to);
    void deleted(const QString &name);
    // Saved: the editor goes back to reading.
    void soulSaved();
    void failed(const QString &title, const QString &reason);
    void notice(const QString &text);

private:
    const BotProfiles::Row *find(const QString &name) const;
    QString draftPath(const QString &profile) const;
    void writeDraft();
    void removeDraft(const QString &profile);
    void put(const QString &text);
    void postModel(bool confirmed);
    static QString field(const QJsonObject &json, const char *key, const QString &fallback);

    QPointer<GatewayClient> m_client;
    QString m_store;
    QHash<QString, QString> m_names;
    QList<BotProfiles::Row> m_rows;
    bool m_loaded = false;
    QString m_error;
    QString m_stale;
    QString m_query;
    QString m_open;
    bool m_online = true;
    bool m_renaming = false;
    bool m_deleting = false;
    int m_soulGeneration = 0;
    QString m_soulState;
    QString m_soulText;
    bool m_soulExists = false;
    QString m_soulError;
    QString m_baseHash;
    bool m_saving = false;
    QString m_saveError;
    bool m_draftOffered = false;
    bool m_conflict = false;
    QString m_pending; // the text a Save is out for, or waiting on Replace It
    QString m_draft;
    QString m_theirs; // the gateway's text when a Save found it changed
    bool m_theirsExist = false;
    QTimer m_draftTimer;
    int m_modelGeneration = 0;
    QString m_modelState;
    QString m_modelError;
    QList<BotProfiles::ModelChoice> m_modelChoices;
    bool m_switching = false;
    QString m_modelConfirm;
    QString m_modelConfirmTitle;
    QString m_modelSaveError;
    QString m_pendingProvider;
    QString m_pendingModel;
};
