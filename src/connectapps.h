// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <functional>
#include <optional>

#include "sessions.h"
class GatewayClient;
class SecretStore;
class QTcpServer;
class QTcpSocket;

// Connect Apps (HQ's spec 3x-capabilities §10): the Composio side of Lookout, keyed by the owner's own Composio
// account. Setup and connecting never write to the gateway; only the Bots page does, giving a bot the `composio`
// server and the key in its env. Pure words and decoding live here so they can be tested without the network.
namespace ConnectApps {

inline const QString KeyName = QStringLiteral("composio.api-key");
inline const QString KeyEnv = QStringLiteral("COMPOSIO_API_KEY");
inline const QString ServerName = QStringLiteral("composio");
inline const QString RecordKey = QStringLiteral("dispatch-composio");

struct Error {
    QString kind; // badKey, notFound, rateLimited, server, rejected, noKey, network
    QString message;
    bool isEmpty() const { return kind.isEmpty(); }
    static Error problem() { return {QStringLiteral("server"), QStringLiteral("Composio had a problem. Try again.")}; }
};

struct Session {
    QString id;
    QString mcpUrl;
    QString userId;
    std::optional<bool> multiAccount;
    bool valid() const { return !id.isEmpty(); }
};

struct Account {
    QString id;
    QString status;
    QString reason;
    QString createdAt;
    QString alias;
    QString wordId;
    bool isActive() const { return status == QLatin1String("ACTIVE"); }
    bool wasConnected() const { return status == QLatin1String("ACTIVE") || status == QLatin1String("EXPIRED")
                                         || status == QLatin1String("INACTIVE"); }
    bool needsSignIn() const { return status == QLatin1String("EXPIRED") || status == QLatin1String("INACTIVE"); }
};

struct Toolkit {
    QString slug;
    QString name;
    QString logo;
    QString description;
    bool noAuth = false;
    std::optional<Account> account;
    QStringList managedSchemes;
    bool connected() const { return account && account->wasConnected(); }
    bool needsSignIn() const { return account && account->needsSignIn(); }
};

struct Tool {
    QString slug;
    QString name;
    QString description;
};

struct Record {
    QString userId;
    QString sessionId;
    bool allBots = false;
    bool valid() const { return !userId.isEmpty(); }
};

struct Identity {
    QString email;
    QString name;
};

struct Category {
    QString id;
    QString title;
    QString glyph;
    QString color;
    QStringList slugs;
};

bool plausibleKey(const QString &key);
QString normalizedAlias(const QString &typed);
QString shownAlias(const QString &alias);
QString aliasSuggestion(const QString &email, const QStringList &taken = {});
QString newUserId();
QString sessionIdFromMcpUrl(const QString &url);
bool isMultiAccount(const Session &session, const QSet<QString> &known);
Session readSession(const QJsonValue &value);
Account readAccount(const QJsonValue &value);
Toolkit readToolkit(const QJsonValue &value);
Tool readTool(const QJsonValue &value);
Record readRecord(const QJsonValue &value);
QJsonObject recordJson(const Record &record);
QJsonObject entry(const QString &mcpUrl);
Error errorFor(int status, const QJsonValue &body, const QString &key = {});
QString maskedMessage(const QJsonValue &body, const QString &key);
QUrl safeConnectLink(const QString &raw, const QUrl &base = QUrl(QStringLiteral("https://backend.composio.dev")));
QString nameList(const QStringList &names);
QString connectedDate(const QString &iso, bool shortForm = false);
QStringList popularSlugs();
QStringList heroSlugs();
QList<Category> categories();
QStringList tryItPrompts(const QString &slug, const QString &name);
bool needsOwnApp(const QJsonObject &row);
bool hidden(const Toolkit &toolkit, const QSet<QString> &needsOwnApp, const QSet<QString> &configured);
bool isOwnAppRefusal(const Error &error);
QString ownAppMessage(const QString &name);
QString dashboardUrl();
bool looksLikeEmail(const QString &text);
bool whoAmITable(const QString &slug);
Identity readIdentity(const QJsonValue &answer, const QString &slug);
QString accountTitle(const Account &account, int number, const Identity &identity);
QString accountEmailLine(const Account &account, const Identity &identity);

} // namespace ConnectApps

class ComposioClient;

class ConnectAppsPage : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString phase READ phase NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QString view READ view NOTIFY changed)
    Q_PROPERTY(QString pageTitle READ pageTitle NOTIFY changed)
    Q_PROPERTY(bool keySaved READ keySaved NOTIFY changed)
    Q_PROPERTY(QString keyHint READ keyHint NOTIFY changed)
    Q_PROPERTY(bool settingUp READ settingUp NOTIFY changed)
    Q_PROPERTY(QString setupNoticeTitle READ setupNoticeTitle NOTIFY changed)
    Q_PROPERTY(QString setupNoticeText READ setupNoticeText NOTIFY changed)
    Q_PROPERTY(bool setupNoticeError READ setupNoticeError NOTIFY changed)
    Q_PROPERTY(bool gatewayKeyAvailable READ gatewayKeyAvailable NOTIFY changed)
    // Home
    Q_PROPERTY(QString query READ query WRITE setQuery NOTIFY changed)
    Q_PROPERTY(QVariantList connectedApps READ connectedApps NOTIFY changed)
    Q_PROPERTY(bool connectedLoaded READ connectedLoaded NOTIFY changed)
    Q_PROPERTY(QString connectedError READ connectedError NOTIFY changed)
    Q_PROPERTY(QVariantList popularApps READ popularApps NOTIFY changed)
    Q_PROPERTY(bool popularLoaded READ popularLoaded NOTIFY changed)
    Q_PROPERTY(QVariantList searchResults READ searchResults NOTIFY changed)
    Q_PROPERTY(bool resultsLoaded READ resultsLoaded NOTIFY changed)
    Q_PROPERTY(QString searchError READ searchError NOTIFY changed)
    Q_PROPERTY(QVariantList categories READ categories NOTIFY changed)
    Q_PROPERTY(QVariantList heroApps READ heroApps NOTIFY changed)
    // Bots
    Q_PROPERTY(QString botsRowTitle READ botsRowTitle NOTIFY changed)
    Q_PROPERTY(QString botsRowSubtitle READ botsRowSubtitle NOTIFY changed)
    Q_PROPERTY(bool botsRowChoose READ botsRowChoose NOTIFY changed)
    Q_PROPERTY(QVariantList onBots READ onBots NOTIFY changed)
    Q_PROPERTY(QVariantList botRows READ botRows NOTIFY changed)
    Q_PROPERTY(bool botsLoaded READ botsLoaded NOTIFY changed)
    Q_PROPERTY(bool allBots READ allBots NOTIFY changed)
    Q_PROPERTY(bool applyingAll READ applyingAll NOTIFY changed)
    Q_PROPERTY(QString botsNoticeTitle READ botsNoticeTitle NOTIFY changed)
    Q_PROPERTY(QString botsNoticeText READ botsNoticeText NOTIFY changed)
    Q_PROPERTY(bool botsNoticeError READ botsNoticeError NOTIFY changed)
    // Category / All Apps
    Q_PROPERTY(QString categoryId READ categoryId NOTIFY changed)
    Q_PROPERTY(QString categoryTitle READ categoryTitle NOTIFY changed)
    Q_PROPERTY(QVariantList categoryApps READ categoryApps NOTIFY changed)
    Q_PROPERTY(bool categoryLoaded READ categoryLoaded NOTIFY changed)
    Q_PROPERTY(QString categoryError READ categoryError NOTIFY changed)
    Q_PROPERTY(QString categoryFilter READ categoryFilter WRITE setCategoryFilter NOTIFY changed)
    Q_PROPERTY(QVariantList allApps READ allApps NOTIFY changed)
    Q_PROPERTY(bool allAppsLoaded READ allAppsLoaded NOTIFY changed)
    Q_PROPERTY(bool allAppsLoadingMore READ allAppsLoadingMore NOTIFY changed)
    Q_PROPERTY(bool allAppsHasMore READ allAppsHasMore NOTIFY changed)
    Q_PROPERTY(QString allAppsError READ allAppsError NOTIFY changed)
    Q_PROPERTY(QString allQuery READ allQuery WRITE setAllQuery NOTIFY changed)
    // App page
    Q_PROPERTY(QVariantMap app READ app NOTIFY changed)
    Q_PROPERTY(QVariantList appAccounts READ appAccounts NOTIFY changed)
    Q_PROPERTY(QString appError READ appError NOTIFY changed)
    Q_PROPERTY(QVariantList appTools READ appTools NOTIFY changed)
    Q_PROPERTY(bool appToolsLoaded READ appToolsLoaded NOTIFY changed)
    Q_PROPERTY(QVariantList tryItPrompts READ tryItPrompts NOTIFY changed)
    Q_PROPERTY(QString connectPhase READ connectPhase NOTIFY changed)
    Q_PROPERTY(QString connectLabel READ connectLabel NOTIFY changed)
    Q_PROPERTY(QString connectOutcomeKind READ connectOutcomeKind NOTIFY changed)
    Q_PROPERTY(QString connectOutcome READ connectOutcome NOTIFY changed)
    Q_PROPERTY(QVariantList actionRows READ actionRows NOTIFY changed)
    Q_PROPERTY(QString actionFilter READ actionFilter WRITE setActionFilter NOTIFY changed)
    // Account page
    Q_PROPERTY(QVariantMap currentAccount READ currentAccount NOTIFY changed)
    Q_PROPERTY(QString accountNotice READ accountNotice NOTIFY changed)
    Q_PROPERTY(bool disconnecting READ disconnecting NOTIFY changed)
    Q_PROPERTY(bool addingAccount READ addingAccount NOTIFY changed)
    Q_PROPERTY(bool accountBusy READ accountBusy NOTIFY changed)
    Q_PROPERTY(QString busyAccountId READ busyAccountId NOTIFY changed)
    // Remove Composio
    Q_PROPERTY(bool removing READ removing NOTIFY changed)
    Q_PROPERTY(QString removingLabel READ removingLabel NOTIFY changed)

public:
    ConnectAppsPage(GatewayClient *client, BotModel *bots, QObject *parent = nullptr);
    void setSecrets(SecretStore *secrets);
    void setScope(const QString &account);
    void setSaved(const QJsonObject &saved);
    QJsonObject saved() const { return m_saved; }
    // Tests: the Composio stand-in on a loopback port, and the "browser" that opens a Connect Link.
    void setBaseUrl(const QUrl &base);
    void setBrowserOpener(std::function<bool(const QUrl &)> opener) { m_browserOpener = std::move(opener); }
    void setConnectPollInterval(int ms) { m_pollMs = ms; }
    void setConnectCallbackWait(int ms) { m_callbackWaitMs = ms; }
    void setConnectCancelWait(int ms) { m_cancelWaitMs = ms; }
    void setReconcileDebounce(int ms) { m_reconcileDebounceMs = ms; }
    void setReconcilePollInterval(int ms) { m_reconcilePollMs = ms; if (m_reconcilePoll.isActive()) m_reconcilePoll.setInterval(qMax(10, ms)); }
    void setSearchDebounce(int ms) { m_searchDebounceMs = ms; }
    void setLogoBase(const QUrl &base) { m_logoBase = base; }

    QString phase() const { return m_phase; }
    QString error() const { return m_error; }
    QString view() const { return m_view; }
    QString pageTitle() const;
    bool keySaved() const { return m_keySaved; }
    QString keyHint() const { return m_keyHint; }
    bool settingUp() const { return m_settingUp; }
    QString setupNoticeTitle() const { return m_setupNoticeTitle; }
    QString setupNoticeText() const { return m_setupNoticeText; }
    bool setupNoticeError() const { return m_setupNoticeError; }
    bool gatewayKeyAvailable() const { return !m_gatewayKeyProfile.isEmpty(); }
    QString query() const { return m_query; }
    void setQuery(const QString &query);
    QVariantList connectedApps() const;
    bool connectedLoaded() const { return m_connectedLoaded; }
    QString connectedError() const { return m_connectedError; }
    QVariantList popularApps() const;
    bool popularLoaded() const { return m_popularLoaded; }
    QVariantList searchResults() const;
    bool resultsLoaded() const { return m_resultsLoaded; }
    QString searchError() const { return m_searchError; }
    QVariantList categories() const;
    QVariantList heroApps() const;
    QString botsRowTitle() const;
    QString botsRowSubtitle() const;
    bool botsRowChoose() const;
    QVariantList onBots() const;
    int onBotCount() const;
    QVariantList botRows() const;
    bool botsLoaded() const { return m_botsLoaded; }
    bool allBots() const { return m_record.allBots; }
    bool applyingAll() const { return m_applyingAll; }
    QString botsNoticeTitle() const { return m_botsNoticeTitle; }
    QString botsNoticeText() const { return m_botsNoticeText; }
    bool botsNoticeError() const { return m_botsNoticeError; }
    QString categoryId() const { return m_categoryId; }
    QString categoryTitle() const { return m_categoryTitle; }
    QVariantList categoryApps() const;
    bool categoryLoaded() const { return m_categoryLoaded; }
    QString categoryError() const { return m_categoryError; }
    QString categoryFilter() const { return m_categoryFilter; }
    void setCategoryFilter(const QString &filter);
    QVariantList allApps() const;
    bool allAppsLoaded() const { return m_allAppsLoaded; }
    bool allAppsLoadingMore() const { return m_allAppsLoadingMore; }
    bool allAppsHasMore() const { return !m_allAppsNext.isEmpty(); }
    QString allAppsError() const { return m_allAppsError; }
    QString allQuery() const { return m_allQuery; }
    void setAllQuery(const QString &query);
    QVariantMap app() const;
    QVariantList appAccounts() const;
    QString appError() const { return m_appError; }
    QVariantList appTools() const;
    bool appToolsLoaded() const { return m_appToolsLoaded; }
    QVariantList tryItPrompts() const;
    QString connectPhase() const { return m_connectPhase; }
    QString connectLabel() const;
    QString connectOutcomeKind() const { return m_connectOutcomeKind; }
    QString connectOutcome() const { return m_connectOutcome; }
    QVariantList actionRows() const;
    QString actionFilter() const { return m_actionFilter; }
    void setActionFilter(const QString &filter);
    QVariantMap currentAccount() const;
    QString accountNotice() const { return m_accountNotice; }
    bool disconnecting() const { return m_disconnecting; }
    bool addingAccount() const { return m_connectAdding; }
    bool accountBusy() const { return m_accountBusy; }
    QString busyAccountId() const { return m_busyAccountId; }
    bool removing() const { return m_removing; }
    QString removingLabel() const { return m_removingLabel; }

    Q_INVOKABLE void start();
    Q_INVOKABLE void retry();
    Q_INVOKABLE void leave();
    Q_INVOKABLE void setUp(const QString &typed);
    Q_INVOKABLE void useGatewayKey();
    Q_INVOKABLE void showPasteNotice(const QString &kind);
    Q_INVOKABLE void refreshHome();
    Q_INVOKABLE void openCategory(const QString &id);
    Q_INVOKABLE void retryCategory();
    Q_INVOKABLE void openAllApps();
    Q_INVOKABLE void retryAllApps();
    Q_INVOKABLE void showMoreApps();
    Q_INVOKABLE void openBots();
    Q_INVOKABLE void openApp(const QString &slug);
    Q_INVOKABLE void openActions();
    Q_INVOKABLE void openAccount(const QString &id);
    Q_INVOKABLE void back();
    Q_INVOKABLE void setBot(const QString &profile, bool on);
    Q_INVOKABLE void retryBot(const QString &profile);
    Q_INVOKABLE void setAllBots(bool on);
    Q_INVOKABLE void connectApp();
    Q_INVOKABLE void cancelConnect();
    Q_INVOKABLE void disconnectAccount(const QString &accountId);
    Q_INVOKABLE void addAnotherAccount(const QString &typed);
    Q_INVOKABLE void renameAccount(const QString &accountId, const QString &typed);
    Q_INVOKABLE QString aliasSuggestionFor(const QString &accountId) const;
    Q_INVOKABLE void tryIt(const QString &prompt);
    Q_INVOKABLE void removeComposio();
    Q_INVOKABLE void dismissBotsNotice();
    Q_INVOKABLE void openComposio();
    Q_INVOKABLE QString logoUrl(const QString &slug, const QString &logo) const;

signals:
    void changed();
    void settingsChanged();
    void notice(const QString &text);
    void openChatRequested(const QString &profile, const QString &prompt);
    void rosterRefreshRequested();

private:
    struct BotState {
        bool loaded = false;
        bool on = false;
        bool failed = false;
        bool failedOn = false;
        QString reason;
    };
    struct ConnectRun {
        int generation = 0;
        QString slug;
        QString appName;
        QString alias;
        bool adding = false;
        bool cancelled = false;
        bool callbackSeen = false;
        QString accountId;
        QString declinedStatus;
        int pollFailures = 0;
        QUrl linkUrl;
    };

    void emitChanged();
    void resetTransient();
    void refreshKeyStatus();
    void findGatewayKey();
    void finishSetupWithKey(const QString &key);
    void setupFailed(const QString &title, const QString &text);
    void loadSavedCache();
    QString scopeKey() const;
    void saveSection(const QString &section, const QJsonValue &value);
    void saveScoped(const QString &section, const QJsonValue &value);
    void cacheSession(const QString &userId, const QString &sessionId);
    QString cachedUserId() const;
    QString cachedSessionId() const;
    QJsonValue savedSection(const QString &section) const;
    QSet<QString> knownMultiAccount() const;
    void noteMultiAccount(const ConnectApps::Session &session);
    bool verified(const QString &profile) const;
    void markVerified(const QString &profile);
    void clearVerified();
    void writeVerified(const QSet<QString> &ids);
    void readIdentities();
    void saveIdentities();
    void fetchRecord(std::function<void(bool ok, const ConnectApps::Record &record)> done);
    void writeRecord(const ConnectApps::Record &record, std::function<void(const QString &error)> done);
    void clearRecord(std::function<void(const QString &error)> done);
    void sessionFor(const QString &user, const QString &known, std::function<void(const ConnectApps::Error &, const ConnectApps::Session &)> done);
    void createdSession(const QString &user, std::function<void(const ConnectApps::Error &, const ConnectApps::Session &)> done);
    void startFailed(const ConnectApps::Error &error);
    void loadHome();
    void loadSignInRules();
    void loadConnected();
    void loadPopular();
    void runSearch();
    void openToolkit(const ConnectApps::Toolkit &toolkit);
    void loadCategory();
    void loadAllPage(bool reset);
    void loadBots();
    QList<BotModel::Bot> visibleBots() const;
    void applyBot(const QString &profile, bool on, std::function<void()> done = {});
    void turnOn(const QString &profile, const QString &key, const QString &mcpUrl, std::function<void(const QString &error)> done);
    void turnOff(const QString &profile, std::function<void(const QString &error)> done);
    void setEnv(const QString &key, const QString &value, const QString &profile, std::function<void(const QString &error)> done);
    void deleteEnv(const QString &key, const QString &profile, std::function<void(const QString &error)> done);
    void mcpRemove(const QString &profile, std::function<void(const QString &error)> done);
    void mcpAdd(const QString &profile, const QJsonObject &config, std::function<void(const QString &error)> done);
    void reloadMcp();
    void scheduleReconcile();
    void evaluateReconcile();
    void reconcile();
    void updateReconcilePoll();
    bool reconcileActive() const;
    void loadAppAccounts();
    void refreshApp();
    void loadIdentities(const QString &slug, const QList<ConnectApps::Account> &accounts, bool again = false);
    void setAccountNotice(const QString &notice);
    void connectRunFailed(const QString &message);
    void finishConnectRun();
    void closeCallbackServer();
    void beginAuthCallback();
    void onAuthConnection();
    void onCallbackQuery(const QUrl &target);
    void pollConnectAccount();
    void ensureMultiAccountSession(std::function<void(const QString &error, const ConnectApps::Session &session)> done);
    void setAccounts(const QString &slug, const QList<ConnectApps::Account> &list);
    void setConnectingPhase(const QString &phase);
    void moveToView(const QString &view);
    void clearAppState();
    ConnectApps::Toolkit *findToolkit(const QString &slug);
    ConnectApps::Toolkit *currentToolkit();
    const ConnectApps::Toolkit *currentToolkit() const;
    QString userId() const;
    QVariantMap toolkitRow(const ConnectApps::Toolkit &toolkit) const;
    QVariantMap accountRow(const ConnectApps::Account &account, int number) const;
    bool shownToolkit(const ConnectApps::Toolkit &toolkit) const;

    GatewayClient *m_client;
    BotModel *m_bots;
    SecretStore *m_secrets = nullptr;
    ComposioClient *m_composio = nullptr;
    QString m_scope;
    QJsonObject m_saved;
    QUrl m_base{QStringLiteral("https://backend.composio.dev")};
    QUrl m_logoBase;
    std::function<bool(const QUrl &)> m_browserOpener;
    QTimer m_searchTimer;
    QTimer m_allSearchTimer;
    QTimer m_connectPoll;
    QTimer m_connectTimer;
    QTimer m_reconcileTimer;
    QTimer m_reconcilePoll;
    QTcpServer *m_callbackServer = nullptr;
    int m_generation = 0;
    int m_homeGeneration = 0;
    int m_botsGeneration = 0;
    int m_searchGeneration = 0;
    int m_allGeneration = 0;
    int m_categoryGeneration = 0;
    int m_appGeneration = 0;
    int m_identityGeneration = 0;
    int m_connectGeneration = 0;
    int m_reconcileTry = 0;
    int m_pollMs = 1000;
    int m_callbackWaitMs = 20000;
    int m_cancelWaitMs = 4000;
    int m_reconcileDebounceMs = 2000;
    int m_reconcilePollMs = 2000;
    int m_searchDebounceMs = 300;

    QString m_phase;
    QString m_error;
    QString m_view = QStringLiteral("home");
    QString m_appOrigin = QStringLiteral("home");
    bool m_keySaved = false;
    QString m_keyHint;
    bool m_settingUp = false;
    QString m_setupNoticeTitle;
    QString m_setupNoticeText;
    bool m_setupNoticeError = false;
    QString m_gatewayKeyProfile;
    bool m_findingGatewayKey = false;

    // Home
    QString m_query;
    QList<ConnectApps::Toolkit> m_connected;
    bool m_connectedLoaded = false;
    QString m_connectedError;
    QList<ConnectApps::Toolkit> m_popular;
    bool m_popularLoaded = false;
    QList<ConnectApps::Toolkit> m_results;
    bool m_resultsLoaded = false;
    QString m_searchError;
    QSet<QString> m_needsOwnApp;
    QSet<QString> m_ownAuthConfigs;
    bool m_signInRulesLoaded = false;
    qint64 m_signInRulesAt = 0;
    QList<ConnectApps::Toolkit> m_categoryAppsAll;
    QString m_categoryId;
    QString m_categoryTitle;
    bool m_categoryLoaded = false;
    bool m_categoryLoading = false;
    QString m_categoryError;
    QString m_categoryFilter;
    QList<ConnectApps::Toolkit> m_allApps;
    QString m_allAppsNext;
    bool m_allAppsLoaded = false;
    bool m_allAppsLoadingMore = false;
    QString m_allAppsError;
    QString m_allQuery;

    // Bots and record
    ConnectApps::Record m_record;
    bool m_recordLoaded = false;
    QHash<QString, BotState> m_botStates;
    bool m_botsLoaded = false;
    bool m_applyingAll = false;
    QString m_botsNoticeTitle;
    QString m_botsNoticeText;
    bool m_botsNoticeError = false;
    QSet<QString> m_botBusy;

    // App page
    ConnectApps::Toolkit m_appToolkit;
    bool m_appOpen = false;
    QString m_appError;
    QList<ConnectApps::Account> m_appAccounts;
    QHash<QString, ConnectApps::Identity> m_identities;
    QSet<QString> m_identityAsked;
    bool m_identitiesRead = false;
    QList<ConnectApps::Tool> m_appTools;
    bool m_appToolsLoaded = false;
    QString m_actionFilter;
    QString m_accountId;
    QString m_accountNotice;
    bool m_disconnecting = false;
    bool m_accountBusy = false;
    QString m_busyAccountId;

    // Connect flow
    QString m_connectPhase;
    QString m_connectOutcomeKind;
    QString m_connectOutcome;
    bool m_connectAdding = false;
    bool m_moving = false;
    bool m_reconciling = false;
    ConnectRun m_run;

    // Remove
    bool m_removing = false;
    QString m_removingLabel;

    // Session cache
    QString m_cachedUserId;
    QString m_cachedSessionId;
    ConnectApps::Session m_session;
};
