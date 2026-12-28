// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QAbstractListModel>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QTimer>
#include <QTcpServer>
#include <functional>
#include <QUrl>

class BotModel;
class GatewayClient;
class SecretStore;

// What a bot can do (HQ's spec 3x-capabilities and 1x-settings §9.1): its skills, its tools, the servers it connects
// to (MCP connectors) and its plugins, each on or off per bot. The words and the order are HQ's. Pure.
namespace Capabilities {

struct Item {
    QString key;         // what a write names: the skill, toolset or server name, or the plugin's key
    QString title;       // what the row shows
    QString description;
    QString meta;        // the small line under it
    QString warn;        // a line in the warning colour: "Needs keys", "Couldn’t connect", "Update available"
    bool on = false;
    bool canToggle = true;
    QString why;         // when it can't be switched here, why
    QString status;      // a connector's status, kept so a switch can reword its line without a reload
    int tools = 0;       // a connector's tool count, for the same
    QString provenance;  // a skill's origin: "hub" can be uninstalled here
    // A plugin's page: where it comes from, what an update moves it to, and whether it can be removed here.
    QString version;
    QString source;
    bool updateAvailable = false;
    QString updateTo;
    bool canUninstall = false;
    QJsonArray settingsSchema;
    // A connector's failure detail, the plugin that provides it (which can't be removed here), and sign-in facts.
    QString detail;
    QString plugin;
    bool fromPlugin = false;
    QString auth;
    bool hasHeaders = false;
    bool isUrl = false;
    // A toolset's tool names and how many calls they had in the last year.
    QStringList toolNames;
    qint64 calls = 0;
};

// Installed skills, most used first, then by name: "<category> · used 12×".
QList<Item> skills(const QJsonArray &rows);
// Official skills not yet installed, A–Z: key is the hub identifier.
QList<Item> officialSkills(const QJsonArray &rows, const QSet<QString> &installed);
// A failed hub install's security-scan gate: what the log says was flagged and whether it came from
// an unverified source; blocked is false when the log isn't a scan block at all.
struct ScanBlock {
    bool blocked = false;
    int findings = 0;
    bool unverified = false;
};
ScanBlock scanBlock(const QStringList &lines);
// The words a blocked install shows.
QString scanBlockWords(const ScanBlock &block);
// How many times each tool was called in /api/analytics/usage's tools list.
QHash<QString, qint64> toolUsage(const QJsonArray &rows);
// Toolsets as the desktop shows them: a few the desktop hides left out, leading emoji taken off the label,
// "1.2K uses" when their tools have calls, sorted by the chosen sort ("most" or "az").
QList<Item> toolsets(const QJsonArray &rows, const QHash<QString, qint64> &usage = {},
                     const QString &sort = QStringLiteral("az"));
// A tool provider's status in words: Ready, Needs keys, Setup required, Needs sign-in.
QString toolProviderStatus(const QString &status);
// Connectors from mcp.servers.list and mcp.servers.status, with the status in words.
QList<Item> servers(const QJsonArray &list, const QJsonArray &status);
// Plugins from plugins.manage list, with each server that isn't connected in words.
QList<Item> plugins(const QJsonArray &rows);
// A plugin's source in words: bundled, catalog, git or user.
QString pluginSourceWords(const QString &source);
// A plugin's settings_schema as form fields (key, type, label, description, required, initial, choices, env, hasValue, disabled).
QVariantList pluginSettings(const QJsonArray &schema);
// What a settings form draft changes: non-secret values for plugins.manage settings, secrets for /api/env, or the first error.
struct SettingsSave {
    QJsonObject values;
    QList<QPair<QString, QString>> secrets; // env name, value
    QString error;                          // "<label>: expected a number" or "<label>: not valid JSON"
    bool changed = false;
};
SettingsSave pluginSettingsSave(const QJsonArray &schema, const QVariantMap &draft);
// A plugin's repository field: whether it can be installed, whether it warns of an insecure or local scheme, and why.
struct RepoCheck {
    bool valid = false;
    bool insecure = false;
    QString error;
};
RepoCheck pluginRepoCheck(const QString &repository);
// A plugin install's pinned commit: empty when fine, else the reason it isn't a full 40-character sha.
QString pluginRefCheck(const QString &ref);
// Add a Connector: name rules (1-64 of letters, digits, ., - or _, not already in the list), and a web address.
QString connectorNameCheck(const QString &name, const QStringList &taken);
bool connectorUrlValid(const QString &url);
// A header or env key whose value is a credential (the mask's secret-key rule).
bool mcpSecretKey(const QString &key);
// Hide credentials in a connector's configuration entry and in log lines (the phone mask's rules).
QJsonObject maskMcpEntry(const QJsonObject &entry);
QString maskMcpText(const QString &text);
// The lines of one stdio MCP server's section: after its last start marker, up to the next server's.
QStringList mcpLogSection(const QStringList &lines, const QString &server);
// A connector entry's tool rules: include (a whitelist when present, even empty) and exclude.
struct ToolFilter {
    bool hasInclude = false;
    QStringList include;
    QStringList exclude;
};
ToolFilter toolFilter(const QJsonObject &entry);
bool toolEnabled(const QString &name, const ToolFilter &filter);
// The entry with its tool rules changed for the tools discovered now: an include whitelist stays one, a stored
// rule for a tool not discovered this time is kept, and an empty exclude or tools map is taken out.
QJsonObject setDisabledTools(const QJsonObject &entry, const QSet<QString> &disabled, const QStringList &discovered);
// True when the entry looks redacted (bullet or *** in any string), so writing it back would destroy credentials.
bool entryLooksRedacted(const QJsonObject &entry);
// "1.2K", "12K", "1.5M".
QString compact(qint64 n);
// A toolset's label without the emoji in front of it.
QString stripLabel(const QString &label);
// A connector's status in words: ok, probing, off, needs-auth, error, unknown.
QString statusWords(const QString &status, int tools);
// Whether the rows hold every word of `query` in their title, description or meta.
bool matches(const Item &item, const QString &query);
// A SKILL.md body without its leading YAML front matter.
QString stripFrontMatter(const QString &text);

} // namespace Capabilities

class CapabilityModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Role { KeyRole = Qt::UserRole + 1, TitleRole, DescriptionRole, MetaRole, WarnRole, OnRole, CanToggleRole, WhyRole,
                BusyRole };
    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_rows.size()); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return int(m_rows.size()); }
    void set(const QList<Capabilities::Item> &rows, const QSet<QString> &busy);
    const QList<Capabilities::Item> &rows() const { return m_rows; }

signals:
    void countChanged();

private:
    QList<Capabilities::Item> m_rows;
    QSet<QString> m_busy;
};

// The Capabilities page: one bot at a time, and one kind at a time.
class CapabilitiesPage : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool shown READ shown NOTIFY shownChanged)
    // The bot whose capabilities show, by profile.
    Q_PROPERTY(QString bot READ bot NOTIFY changed)
    Q_PROPERTY(QString botName READ botName NOTIFY changed)
    // "skills", "tools", "connectors" or "plugins".
    Q_PROPERTY(QString tab READ tab NOTIFY changed)
    Q_PROPERTY(QString search READ search WRITE setSearch NOTIFY changed)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QString emptyText READ emptyText NOTIFY changed)
    Q_PROPERTY(QString footer READ footer NOTIFY changed)
    Q_PROPERTY(CapabilityModel *items READ items CONSTANT)
    // Official skills not installed, under Available from Hermes.
    Q_PROPERTY(CapabilityModel *availableSkills READ availableSkills CONSTANT)
    // An official skill being installed, and the last install's success row.
    Q_PROPERTY(bool installing READ installing NOTIFY changed)
    Q_PROPERTY(QString installingSkill READ installingSkill NOTIFY changed)
    Q_PROPERTY(QString installNoticeTitle READ installNoticeTitle NOTIFY changed)
    Q_PROPERTY(QString installNoticeText READ installNoticeText NOTIFY changed)
    // A skill's page: its SKILL.md body, its switch, and Uninstall for a hub skill.
    Q_PROPERTY(bool skillOpen READ skillOpen NOTIFY changed)
    Q_PROPERTY(QString skillName READ skillName NOTIFY changed)
    // "" (closed), "loading", "failed", "shown".
    Q_PROPERTY(QString skillState READ skillState NOTIFY changed)
    Q_PROPERTY(QString skillContent READ skillContent NOTIFY changed)
    Q_PROPERTY(QString skillError READ skillError NOTIFY changed)
    Q_PROPERTY(bool skillOn READ skillOn NOTIFY changed)
    Q_PROPERTY(bool skillCanUninstall READ skillCanUninstall NOTIFY changed)
    Q_PROPERTY(bool skillUninstalling READ skillUninstalling NOTIFY changed)
    Q_PROPERTY(QString skillUninstallError READ skillUninstallError NOTIFY changed)
    // A plugin's page: its facts, its switch, Update (with consent) and Uninstall for git or hand-installed plugins.
    Q_PROPERTY(bool pluginOpen READ pluginOpen NOTIFY changed)
    Q_PROPERTY(QString pluginKey READ pluginKey NOTIFY changed)
    Q_PROPERTY(QString pluginName READ pluginName NOTIFY changed)
    Q_PROPERTY(QString pluginDescription READ pluginDescription NOTIFY changed)
    Q_PROPERTY(QString pluginVersion READ pluginVersion NOTIFY changed)
    Q_PROPERTY(QString pluginSource READ pluginSource NOTIFY changed)
    Q_PROPERTY(bool pluginOn READ pluginOn NOTIFY changed)
    Q_PROPERTY(bool pluginCanToggle READ pluginCanToggle NOTIFY changed)
    Q_PROPERTY(QString pluginWhy READ pluginWhy NOTIFY changed)
    Q_PROPERTY(bool pluginUpdateAvailable READ pluginUpdateAvailable NOTIFY changed)
    Q_PROPERTY(QString pluginUpdateTo READ pluginUpdateTo NOTIFY changed)
    Q_PROPERTY(bool pluginCanUninstall READ pluginCanUninstall NOTIFY changed)
    Q_PROPERTY(bool pluginUpdating READ pluginUpdating NOTIFY changed)
    Q_PROPERTY(bool pluginRemoving READ pluginRemoving NOTIFY changed)
    Q_PROPERTY(QString pluginUpdateConfirm READ pluginUpdateConfirm NOTIFY changed)
    Q_PROPERTY(QString pluginUpdateConfirmTitle READ pluginUpdateConfirmTitle NOTIFY changed)
    // A plugin's settings form, from its settings_schema; Version tells the form when to reseed its draft.
    Q_PROPERTY(QVariantList pluginSettings READ pluginSettings NOTIFY changed)
    Q_PROPERTY(bool pluginSavingSettings READ pluginSavingSettings NOTIFY changed)
    Q_PROPERTY(int pluginSettingsVersion READ pluginSettingsVersion NOTIFY changed)
    // Install from Git: its form, its validation, and the notice row on the Plugins tab.
    Q_PROPERTY(bool pluginInstallOpen READ pluginInstallOpen NOTIFY changed)
    Q_PROPERTY(QString pluginInstallRepo READ pluginInstallRepo WRITE setPluginInstallRepo NOTIFY changed)
    Q_PROPERTY(bool pluginInstallEnable READ pluginInstallEnable WRITE setPluginInstallEnable NOTIFY changed)
    Q_PROPERTY(bool pluginInstallForce READ pluginInstallForce WRITE setPluginInstallForce NOTIFY changed)
    Q_PROPERTY(QString pluginInstallRef READ pluginInstallRef WRITE setPluginInstallRef NOTIFY changed)
    Q_PROPERTY(QString pluginInstallRepoError READ pluginInstallRepoError NOTIFY changed)
    Q_PROPERTY(QString pluginInstallWarning READ pluginInstallWarning NOTIFY changed)
    Q_PROPERTY(QString pluginInstallPinError READ pluginInstallPinError NOTIFY changed)
    Q_PROPERTY(QString pluginInstallAlready READ pluginInstallAlready NOTIFY changed)
    Q_PROPERTY(bool pluginInstallCanGo READ pluginInstallCanGo NOTIFY changed)
    Q_PROPERTY(bool pluginInstallBusy READ pluginInstallBusy NOTIFY changed)
    Q_PROPERTY(QString pluginNoticeTitle READ pluginNoticeTitle NOTIFY changed)
    Q_PROPERTY(QString pluginNoticeText READ pluginNoticeText NOTIFY changed)
    Q_PROPERTY(QString pluginNoticeSetupKey READ pluginNoticeSetupKey NOTIFY changed)
    // A connector's page: its status in words and why, its switch, Try Again/Check Now and Remove.
    Q_PROPERTY(bool connectorOpen READ connectorOpen NOTIFY changed)
    Q_PROPERTY(QString connectorKey READ connectorKey NOTIFY changed)
    Q_PROPERTY(QString connectorName READ connectorName NOTIFY changed)
    Q_PROPERTY(QString connectorDescription READ connectorDescription NOTIFY changed)
    Q_PROPERTY(QString connectorState READ connectorState NOTIFY changed)
    Q_PROPERTY(QString connectorStatusWords READ connectorStatusWords NOTIFY changed)
    Q_PROPERTY(QString connectorStatusDetail READ connectorStatusDetail NOTIFY changed)
    Q_PROPERTY(bool connectorOn READ connectorOn NOTIFY changed)
    Q_PROPERTY(bool connectorChecking READ connectorChecking NOTIFY changed)
    Q_PROPERTY(bool connectorRemoving READ connectorRemoving NOTIFY changed)
    Q_PROPERTY(bool connectorCanRemove READ connectorCanRemove NOTIFY changed)
    Q_PROPERTY(QString connectorPlugin READ connectorPlugin NOTIFY changed)
    Q_PROPERTY(bool connectorSigningIn READ connectorSigningIn NOTIFY changed)
    Q_PROPERTY(bool connectorCanSignIn READ connectorCanSignIn NOTIFY changed)
    // A connector's Advanced page: read-only configuration with credentials hidden, and masked logs.
    Q_PROPERTY(bool connectorAdvancedOpen READ connectorAdvancedOpen NOTIFY changed)
    Q_PROPERTY(QString connectorConfigState READ connectorConfigState NOTIFY changed)
    Q_PROPERTY(QString connectorConfigText READ connectorConfigText NOTIFY changed)
    Q_PROPERTY(QString connectorConfigMissing READ connectorConfigMissing NOTIFY changed)
    Q_PROPERTY(bool connectorLogsOpen READ connectorLogsOpen NOTIFY changed)
    Q_PROPERTY(QStringList connectorLogsLines READ connectorLogsLines NOTIFY changed)
    Q_PROPERTY(QString connectorLogsState READ connectorLogsState NOTIFY changed)
    Q_PROPERTY(bool connectorLogsStale READ connectorLogsStale NOTIFY changed)
    // Add a Connector: the form, its draft and validation, and the Connectors-tab notice row after a save.
    Q_PROPERTY(bool connectorAddOpen READ connectorAddOpen NOTIFY changed)
    Q_PROPERTY(QString connectorAddName READ connectorAddName WRITE setConnectorAddName NOTIFY changed)
    Q_PROPERTY(QString connectorAddNameError READ connectorAddNameError NOTIFY changed)
    Q_PROPERTY(QString connectorAddType READ connectorAddType WRITE setConnectorAddType NOTIFY changed)
    Q_PROPERTY(QString connectorAddUrl READ connectorAddUrl WRITE setConnectorAddUrl NOTIFY changed)
    Q_PROPERTY(QString connectorAddAuth READ connectorAddAuth WRITE setConnectorAddAuth NOTIFY changed)
    Q_PROPERTY(QString connectorAddToken READ connectorAddToken WRITE setConnectorAddToken NOTIFY changed)
    Q_PROPERTY(QString connectorAddCommand READ connectorAddCommand WRITE setConnectorAddCommand NOTIFY changed)
    Q_PROPERTY(QString connectorAddCwd READ connectorAddCwd WRITE setConnectorAddCwd NOTIFY changed)
    Q_PROPERTY(bool connectorAddCanGo READ connectorAddCanGo NOTIFY changed)
    Q_PROPERTY(bool connectorAddBusy READ connectorAddBusy NOTIFY changed)
    Q_PROPERTY(bool connectorAddDirty READ connectorAddDirty NOTIFY changed)
    Q_PROPERTY(QString connectorNoticeText READ connectorNoticeText NOTIFY changed)
    // Tools: sort, All Tools, and a toolset's page with its tools and setup.
    Q_PROPERTY(QString toolsSort READ toolsSort NOTIFY changed)
    Q_PROPERTY(bool toolsUsageAvailable READ toolsUsageAvailable NOTIFY changed)
    Q_PROPERTY(bool toolsAllOn READ toolsAllOn NOTIFY changed)
    Q_PROPERTY(bool allToolsConfirmOpen READ allToolsConfirmOpen NOTIFY changed)
    Q_PROPERTY(bool toolOpen READ toolOpen NOTIFY changed)
    Q_PROPERTY(QString toolKey READ toolKey NOTIFY changed)
    Q_PROPERTY(QString toolTitle READ toolTitle NOTIFY changed)
    Q_PROPERTY(QString toolDescription READ toolDescription NOTIFY changed)
    Q_PROPERTY(bool toolOn READ toolOn NOTIFY changed)
    Q_PROPERTY(bool toolNeedsKeys READ toolNeedsKeys NOTIFY changed)
    Q_PROPERTY(QVariantList toolToolRows READ toolToolRows NOTIFY changed)
    Q_PROPERTY(bool toolShowAll READ toolShowAll NOTIFY changed)
    Q_PROPERTY(int toolHiddenCount READ toolHiddenCount NOTIFY changed)
    Q_PROPERTY(QString toolSetupState READ toolSetupState NOTIFY changed)
    Q_PROPERTY(bool toolHasCategory READ toolHasCategory NOTIFY changed)
    Q_PROPERTY(QVariantList toolProviders READ toolProviders NOTIFY changed)
    Q_PROPERTY(QString toolExpandedProvider READ toolExpandedProvider NOTIFY changed)
    Q_PROPERTY(QString toolActiveProvider READ toolActiveProvider NOTIFY changed)
    Q_PROPERTY(QString toolSelectingProvider READ toolSelectingProvider NOTIFY changed)
    Q_PROPERTY(QString toolNoProviderNote READ toolNoProviderNote NOTIFY changed)
    Q_PROPERTY(QString toolSearchFooter READ toolSearchFooter NOTIFY changed)
    Q_PROPERTY(bool toolNousNotice READ toolNousNotice NOTIFY changed)
    Q_PROPERTY(QString toolNousNoticeText READ toolNousNoticeText NOTIFY changed)
    Q_PROPERTY(QVariantList toolKeys READ toolKeys NOTIFY changed)
    Q_PROPERTY(bool toolKeyEditorOpen READ toolKeyEditorOpen NOTIFY changed)
    Q_PROPERTY(QString toolKeyEditKey READ toolKeyEditKey NOTIFY changed)
    Q_PROPERTY(QString toolKeyEditPrompt READ toolKeyEditPrompt NOTIFY changed)
    Q_PROPERTY(QString toolKeyEditValue READ toolKeyEditValue NOTIFY changed)
    Q_PROPERTY(bool toolKeyEditIsSet READ toolKeyEditIsSet NOTIFY changed)
    Q_PROPERTY(QString toolKeyEditPlaceholder READ toolKeyEditPlaceholder NOTIFY changed)
    Q_PROPERTY(bool toolKeyBusy READ toolKeyBusy NOTIFY changed)
    Q_PROPERTY(QString toolKeyError READ toolKeyError NOTIFY changed)
    Q_PROPERTY(QString toolPostSetupKey READ toolPostSetupKey NOTIFY changed)
    Q_PROPERTY(bool toolPostSetupReady READ toolPostSetupReady NOTIFY changed)
    Q_PROPERTY(bool toolPostSetupRunning READ toolPostSetupRunning NOTIFY changed)
    Q_PROPERTY(QString toolPostSetupLastLine READ toolPostSetupLastLine NOTIFY changed)
    Q_PROPERTY(QString toolSetupNoticeTitle READ toolSetupNoticeTitle NOTIFY changed)
    Q_PROPERTY(QString toolSetupNoticeText READ toolSetupNoticeText NOTIFY changed)
    Q_PROPERTY(bool toolSetupNoticeFailed READ toolSetupNoticeFailed NOTIFY changed)
    Q_PROPERTY(QVariantList toolModels READ toolModels NOTIFY changed)
    Q_PROPERTY(QString toolModelsProvider READ toolModelsProvider NOTIFY changed)
    Q_PROPERTY(bool toolModelsActive READ toolModelsActive NOTIFY changed)
    Q_PROPERTY(QString toolModelsFooter READ toolModelsFooter NOTIFY changed)
    Q_PROPERTY(QString toolSelectingModel READ toolSelectingModel NOTIFY changed)
    Q_PROPERTY(QVariantList terminalBackends READ terminalBackends NOTIFY changed)
    Q_PROPERTY(QString terminalState READ terminalState NOTIFY changed)
    Q_PROPERTY(QString terminalSelecting READ terminalSelecting NOTIFY changed)
    Q_PROPERTY(bool terminalConfirmOpen READ terminalConfirmOpen NOTIFY changed)
    Q_PROPERTY(QString terminalConfirmName READ terminalConfirmName NOTIFY changed)
    Q_PROPERTY(QString terminalConfirmLabel READ terminalConfirmLabel NOTIFY changed)
    Q_PROPERTY(QString terminalConfirmMessage READ terminalConfirmMessage NOTIFY changed)
    Q_PROPERTY(bool terminalBroken READ terminalBroken NOTIFY changed)
    // A connector's tool list editor: the discovered tools, a draft of which are on, and Save/Discard.
    Q_PROPERTY(QString connectorToolsState READ connectorToolsState NOTIFY changed)
    Q_PROPERTY(QVariantList connectorTools READ connectorTools NOTIFY changed)
    Q_PROPERTY(int connectorToolCount READ connectorToolCount NOTIFY changed)
    Q_PROPERTY(QString connectorToolsSearch READ connectorToolsSearch WRITE setConnectorToolsSearch NOTIFY changed)
    Q_PROPERTY(QString connectorToolsFooter READ connectorToolsFooter NOTIFY changed)
    Q_PROPERTY(bool connectorToolsDirty READ connectorToolsDirty NOTIFY changed)
    Q_PROPERTY(bool connectorToolsReadOnly READ connectorToolsReadOnly NOTIFY changed)
    Q_PROPERTY(bool connectorToolsSaving READ connectorToolsSaving NOTIFY changed)
    Q_PROPERTY(bool connectorToolsDiscardOpen READ connectorToolsDiscardOpen NOTIFY changed)
    Q_PROPERTY(QString connectorToolsError READ connectorToolsError NOTIFY changed)
    Q_PROPERTY(bool connectorAllToolsOn READ connectorAllToolsOn NOTIFY changed)

public:
    CapabilitiesPage(GatewayClient *client, BotModel *bots, QObject *parent = nullptr);

    bool shown() const { return m_shown; }
    QString bot() const { return m_bot; }
    QString botName() const;
    QString tab() const { return m_tab; }
    QString search() const { return m_search; }
    void setSearch(const QString &search);
    bool loading() const { return m_loading.contains(m_bot + QLatin1Char('/') + m_tab); }
    QString error() const { return m_errors.value(m_bot + QLatin1Char('/') + m_tab); }
    QString emptyText() const;
    QString footer() const;
    CapabilityModel *items() { return &m_items; }
    CapabilityModel *availableSkills() { return &m_available; }
    bool installing() const { return m_installing; }
    QString installingSkill() const { return m_installingSkill; }
    QString installNoticeTitle() const { return m_installNoticeTitle; }
    QString installNoticeText() const { return m_installNoticeText; }
    bool skillOpen() const { return m_skillOpen; }
    QString skillName() const { return m_skillName; }
    QString skillState() const { return m_skillState; }
    QString skillContent() const { return m_skillContent; }
    QString skillError() const { return m_skillError; }
    bool skillOn() const { return m_skillOn; }
    bool skillCanUninstall() const { return m_skillCanUninstall; }
    bool skillUninstalling() const { return m_skillUninstalling; }
    QString skillUninstallError() const { return m_skillUninstallError; }
    bool pluginOpen() const { return m_pluginOpen; }
    QString pluginKey() const { return m_pluginKey; }
    QString pluginName() const { return m_pluginName; }
    QString pluginDescription() const { return m_pluginDescription; }
    QString pluginVersion() const { return m_pluginVersion; }
    QString pluginSource() const { return m_pluginSource; }
    bool pluginOn() const { return m_pluginOn; }
    bool pluginCanToggle() const { return m_pluginCanToggle; }
    QString pluginWhy() const { return m_pluginWhy; }
    bool pluginUpdateAvailable() const { return m_pluginUpdateAvailable; }
    QString pluginUpdateTo() const { return m_pluginUpdateTo; }
    bool pluginCanUninstall() const { return m_pluginCanUninstall; }
    bool pluginUpdating() const { return m_pluginUpdating; }
    bool pluginRemoving() const { return m_pluginRemoving; }
    QString pluginUpdateConfirm() const { return m_pluginUpdateConfirm; }
    QString pluginUpdateConfirmTitle() const { return m_pluginUpdateConfirmTitle; }
    QVariantList pluginSettings() const { return m_pluginSettings; }
    bool pluginSavingSettings() const { return m_pluginSavingSettings; }
    int pluginSettingsVersion() const { return m_pluginSettingsVersion; }
    bool pluginInstallOpen() const { return m_pluginInstallOpen; }
    QString pluginInstallRepo() const { return m_pluginInstallRepo; }
    void setPluginInstallRepo(const QString &repo);
    bool pluginInstallEnable() const { return m_pluginInstallEnable; }
    void setPluginInstallEnable(bool enable);
    bool pluginInstallForce() const { return m_pluginInstallForce; }
    void setPluginInstallForce(bool force);
    QString pluginInstallRef() const { return m_pluginInstallRef; }
    void setPluginInstallRef(const QString &ref);
    QString pluginInstallRepoError() const { return m_pluginInstallRepoError; }
    QString pluginInstallWarning() const { return m_pluginInstallWarning; }
    QString pluginInstallPinError() const { return m_pluginInstallPinError; }
    QString pluginInstallAlready() const { return m_pluginInstallAlready; }
    bool pluginInstallCanGo() const;
    bool pluginInstallBusy() const { return m_pluginInstallBusy; }
    QString pluginNoticeTitle() const { return m_pluginNoticeTitle; }
    QString pluginNoticeText() const { return m_pluginNoticeText; }
    QString pluginNoticeSetupKey() const { return m_pluginNoticeSetupKey; }
    bool connectorOpen() const { return m_connectorOpen; }
    QString connectorKey() const { return m_connectorKey; }
    QString connectorName() const { return m_connectorName; }
    QString connectorDescription() const { return m_connectorDescription; }
    QString connectorState() const;
    QString connectorStatusWords() const;
    QString connectorStatusDetail() const;
    bool connectorOn() const { return m_connectorOn; }
    bool connectorChecking() const { return m_connectorChecking; }
    bool connectorRemoving() const { return m_connectorRemoving; }
    bool connectorCanRemove() const { return m_connectorOpen && !m_connectorFromPlugin && !m_connectorRemoving && !m_connectorChecking && !m_connectorSigningIn; }
    QString connectorPlugin() const { return m_connectorPlugin; }
    bool connectorSigningIn() const { return m_connectorSigningIn; }
    bool connectorCanSignIn() const;
    bool connectorAdvancedOpen() const { return m_connectorAdvancedOpen; }
    QString connectorConfigState() const { return m_connectorConfigState; }
    QString connectorConfigText() const { return m_connectorConfigText; }
    QString connectorConfigMissing() const;
    bool connectorLogsOpen() const { return m_connectorLogsOpen; }
    QStringList connectorLogsLines() const { return m_connectorLogsLines; }
    QString connectorLogsState() const { return m_connectorLogsState; }
    bool connectorLogsStale() const { return m_connectorLogsStale; }
    bool connectorAddOpen() const { return m_connectorAddOpen; }
    QString connectorAddName() const { return m_connectorAddName; }
    void setConnectorAddName(const QString &name);
    QString connectorAddNameError() const;
    QString connectorAddType() const { return m_connectorAddType; }
    void setConnectorAddType(const QString &type);
    QString connectorAddUrl() const { return m_connectorAddUrl; }
    void setConnectorAddUrl(const QString &url);
    QString connectorAddAuth() const { return m_connectorAddAuth; }
    void setConnectorAddAuth(const QString &auth);
    QString connectorAddToken() const { return m_connectorAddToken; }
    void setConnectorAddToken(const QString &token);
    QVariantList connectorAddHeaders() const;
    Q_INVOKABLE void setConnectorAddHeaders(const QVariantList &rows);
    QString connectorAddCommand() const { return m_connectorAddCommand; }
    void setConnectorAddCommand(const QString &command);
    QStringList connectorAddArgs() const { return m_connectorAddArgs; }
    Q_INVOKABLE void setConnectorAddArgs(const QStringList &args);
    QVariantList connectorAddEnv() const;
    Q_INVOKABLE void setConnectorAddEnv(const QVariantList &rows);
    QString connectorAddCwd() const { return m_connectorAddCwd; }
    void setConnectorAddCwd(const QString &cwd);
    bool connectorAddCanGo() const;
    bool connectorAddBusy() const { return m_connectorAddBusy; }
    bool connectorAddDirty() const;
    QString connectorNoticeText() const { return m_connectorNoticeText; }
    QString toolsSort() const;
    bool toolsUsageAvailable() const;
    bool toolsAllOn() const;
    bool allToolsConfirmOpen() const { return m_allToolsConfirmOpen; }
    bool toolOpen() const { return m_toolOpen; }
    QString toolKey() const { return m_toolKey; }
    QString toolTitle() const;
    QString toolDescription() const;
    bool toolOn() const;
    bool toolNeedsKeys() const;
    QVariantList toolToolRows() const;
    bool toolShowAll() const { return m_toolShowAll; }
    int toolHiddenCount() const;
    QString toolSetupState() const { return m_toolSetupState; }
    bool toolHasCategory() const { return m_toolHasCategory; }
    QVariantList toolProviders() const;
    QString toolExpandedProvider() const { return m_toolExpandedProvider; }
    QString toolActiveProvider() const { return m_toolActiveProvider; }
    QString toolSelectingProvider() const { return m_toolSelectingProvider; }
    QString toolNoProviderNote() const;
    QString toolSearchFooter() const;
    bool toolNousNotice() const { return m_toolNousNotice; }
    QString toolNousNoticeText() const { return m_toolNousNoticeText; }
    QVariantList toolKeys() const;
    bool toolKeyEditorOpen() const { return m_toolKeyEditorOpen; }
    QString toolKeyEditKey() const { return m_toolKeyEditKey; }
    QString toolKeyEditPrompt() const { return m_toolKeyEditPrompt; }
    QString toolKeyEditValue() const { return m_toolKeyEditValue; }
    bool toolKeyEditIsSet() const { return m_toolKeyEditIsSet; }
    QString toolKeyEditPlaceholder() const;
    bool toolKeyBusy() const { return m_toolKeyBusy; }
    QString toolKeyError() const { return m_toolKeyError; }
    QString toolPostSetupKey() const { return m_toolPostSetupKey; }
    bool toolPostSetupReady() const;
    bool toolPostSetupRunning() const { return m_toolPostSetupRunning; }
    QString toolPostSetupLastLine() const { return m_toolPostSetupLastLine; }
    QString toolSetupNoticeTitle() const { return m_toolSetupNoticeTitle; }
    QString toolSetupNoticeText() const { return m_toolSetupNoticeText; }
    bool toolSetupNoticeFailed() const { return m_toolSetupNoticeFailed; }
    QVariantList toolModels() const { return m_toolModels; }
    QString toolModelsProvider() const { return m_toolModelsProvider; }
    bool toolModelsActive() const;
    QString toolModelsFooter() const;
    QString toolSelectingModel() const { return m_toolSelectingModel; }
    QVariantList terminalBackends() const { return m_terminalBackends; }
    QString terminalState() const { return m_terminalState; }
    QString terminalSelecting() const { return m_terminalSelecting; }
    bool terminalConfirmOpen() const { return m_terminalConfirmOpen; }
    QString terminalConfirmName() const { return m_terminalConfirmName; }
    QString terminalConfirmLabel() const { return m_terminalConfirmLabel; }
    QString terminalConfirmMessage() const { return m_terminalConfirmMessage; }
    bool terminalBroken() const;
    QString connectorToolsState() const { return m_connectorToolsState; }
    QVariantList connectorTools() const;
    int connectorToolCount() const { return int(m_connectorDiscovered.size()); }
    QString connectorToolsSearch() const { return m_connectorToolsSearch; }
    void setConnectorToolsSearch(const QString &search);
    QString connectorToolsFooter() const;
    bool connectorToolsDirty() const;
    bool connectorToolsReadOnly() const { return m_connectorToolsReadOnly; }
    bool connectorToolsSaving() const { return m_connectorToolsSaving; }
    bool connectorToolsDiscardOpen() const { return m_connectorToolsDiscardOpen; }
    QString connectorToolsError() const { return m_connectorToolsError; }
    bool connectorAllToolsOn() const;
    // Tools' sort, kept on this computer (capabilities.tools.sort).
    void setSavedSettings(const QJsonObject &saved);
    QJsonObject savedSettings() const;
    // Tests shorten the wait between action status reads.
    void setActionPollInterval(int ms) { m_actionPoll.setInterval(ms); m_installPoll.setInterval(ms); m_toolPostSetupPoll.setInterval(ms); }
    // Tests shorten the wait for an install answer and the pause before trying again.
    void setPluginInstallTimers(int timeoutMs, int cooldownMs) {
        m_pluginInstallTimeout.setInterval(timeoutMs);
        m_pluginInstallCooldown.setInterval(cooldownMs);
    }
    void setConnectorTestTimeout(int ms) { m_connectorTestTimeout.setInterval(ms); }
    void setOAuthPollInterval(int ms) { m_mcpOAuthPoll.setInterval(ms); }
    void setOAuthTimeout(int ms) { m_mcpOAuthTimeout.setInterval(ms); }
    void setConnectorLogsIntervals(int normalMs, int slowMs) {
        m_connectorLogsNormalMs = normalMs;
        m_connectorLogsSlowMs = slowMs;
        m_connectorLogsPoll.setInterval(normalMs);
    }
    // Tests capture the sign-in page instead of opening a browser; false means the browser failed to open.
    void setBrowserOpener(std::function<bool(const QUrl &)> opener) { m_browserOpener = std::move(opener); }

    // Shows the page for this bot (the one in use, when the page first opens).
    Q_INVOKABLE void show(const QString &bot = {});
    Q_INVOKABLE void hide();
    Q_INVOKABLE void pickBot(const QString &bot);
    Q_INVOKABLE void pickTab(const QString &tab);
    Q_INVOKABLE void refresh();
    // On or off for the bot shown: drawn at once, written one at a time per bot, put back if refused.
    Q_INVOKABLE void toggle(const QString &key, bool on);
    // A skill's page: read its SKILL.md, switch it, or uninstall a hub skill.
    Q_INVOKABLE void openSkill(const QString &key);
    Q_INVOKABLE void closeSkill();
    Q_INVOKABLE void retrySkill();
    Q_INVOKABLE void uninstallSkill();
    // An official skill, after the confirm: poll its action, then move it to Installed.
    Q_INVOKABLE void installSkill(const QString &identifier, const QString &name);
    Q_INVOKABLE void dismissInstallNotice();
    // A plugin's page: update with consent, and remove a git or hand-installed plugin.
    Q_INVOKABLE void openPlugin(const QString &key);
    Q_INVOKABLE void closePlugin();
    Q_INVOKABLE void updatePlugin();
    Q_INVOKABLE void confirmPluginUpdate();
    Q_INVOKABLE void cancelPluginUpdate();
    Q_INVOKABLE void uninstallPlugin();
    // Validates the form draft; returns "" and starts saving, or the first field's error.
    Q_INVOKABLE QString savePluginSettings(const QVariantMap &draft);
    // Install from Git: open the form, send after the confirm, and dismiss the Plugins-tab notice.
    Q_INVOKABLE void openPluginInstall();
    Q_INVOKABLE void closePluginInstall();
    Q_INVOKABLE void startPluginInstall();
    Q_INVOKABLE void dismissPluginNotice();
    // A connector's page.
    Q_INVOKABLE void openConnector(const QString &key);
    Q_INVOKABLE void closeConnector();
    Q_INVOKABLE void testConnector();
    Q_INVOKABLE void removeConnector();
    Q_INVOKABLE void signInConnector();
    // A connector's Advanced page: configuration, then logs.
    Q_INVOKABLE void openConnectorAdvanced();
    Q_INVOKABLE void closeConnectorAdvanced();
    Q_INVOKABLE void retryConnectorConfig();
    Q_INVOKABLE void copyConnectorConfig();
    Q_INVOKABLE void openConnectorLogs();
    Q_INVOKABLE void closeConnectorLogs();
    Q_INVOKABLE void retryConnectorLogs();
    Q_INVOKABLE void copyConnectorLogs();
    // Add a Connector: open the form, send it, and dismiss the Connectors-tab notice.
    Q_INVOKABLE void openConnectorAdd();
    Q_INVOKABLE void closeConnectorAdd();
    Q_INVOKABLE void submitConnectorAdd();
    Q_INVOKABLE void dismissConnectorNotice();
    Q_INVOKABLE bool mcpSecretKeyFor(const QString &key) const { return Capabilities::mcpSecretKey(key); }
    // Tools: sort, All Tools, and a toolset's page with its setup.
    Q_INVOKABLE void setToolsSort(const QString &sort);
    Q_INVOKABLE void toggleAllTools(bool on);
    Q_INVOKABLE void confirmAllToolsOff();
    Q_INVOKABLE void cancelAllToolsOff();
    Q_INVOKABLE void openTool(const QString &key);
    Q_INVOKABLE void closeTool();
    Q_INVOKABLE void retryToolSetup();
    Q_INVOKABLE void showAllToolTools();
    Q_INVOKABLE void selectToolProvider(const QString &name);
    Q_INVOKABLE void selectToolCapability(const QString &name, const QString &capability);
    Q_INVOKABLE void expandToolProvider(const QString &name);
    Q_INVOKABLE void openToolKeyEditor(const QString &key);
    Q_INVOKABLE void closeToolKeyEditor();
    Q_INVOKABLE void setToolKeyValue(const QString &value);
    Q_INVOKABLE void saveToolKey();
    Q_INVOKABLE void removeToolKey();
    Q_INVOKABLE void runToolPostSetup();
    Q_INVOKABLE void selectToolModel(const QString &id);
    Q_INVOKABLE void selectTerminalBackend(const QString &name);
    Q_INVOKABLE void confirmTerminalBackend();
    Q_INVOKABLE void cancelTerminalBackend();
    Q_INVOKABLE void retryTerminalBackends();
    Q_INVOKABLE void useLocalTerminal();
    // A connector's tool list editor.
    Q_INVOKABLE void retryConnectorTools();
    Q_INVOKABLE void refreshConnectorTools();
    Q_INVOKABLE void setConnectorToolEnabled(const QString &name, bool on);
    Q_INVOKABLE void setAllConnectorTools(bool on);
    Q_INVOKABLE void discardConnectorTools();
    Q_INVOKABLE void saveConnectorTools();
    Q_INVOKABLE void confirmDiscardConnectorTools();
    Q_INVOKABLE void cancelDiscardConnectorTools();

    // A connector's tool rules are saved by remove-then-add; the keyring keeps the old entry until it is back.
    void setRecoveryStore(SecretStore *secrets, const QString &account);

    void reset();

signals:
    void shownChanged();
    void changed();
    void notice(const QString &text);
    void settingsChanged();

private:
    struct Write {
        QString bot;
        QString tab;
        QString key;
        bool on = false;
        bool bulk = false;
    };
    struct ToolProviderState {
        QString name;
        QString badge;
        QString tag;
        QString status;
        QString postSetup;
        QString webBackend;
        bool isActive = false;
        bool requiresNousAuth = false;
        QStringList capabilities;
        QVariantList envVars;
    };
    QString slot() const { return m_bot + QLatin1Char('/') + m_tab; }
    void load(const QString &bot, const QString &tab);
    void loadOfficial(const QString &bot);
    void show_();
    void next();
    void written(const Write &write, bool ok, const QString &reason, bool restart);
    void pollUninstall();
    void finishUninstall(bool ok, const QString &reason);
    void pollInstall();
    void finishInstall(bool ok, const QString &reason);
    void runPluginUpdate(bool accept);
    void syncPluginPage();
    void writePluginSecret();
    void writePluginSettings();
    void failPluginSave(const QString &why);
    void finishPluginSave();
    void refreshPluginInstallCheck();
    void finishPluginInstallFail(const QString &why);
    void timeoutPluginInstall();
    void syncConnectorPage();
    void timeoutConnectorTest();
    void cancelConnectorSignIn(bool tellGateway);
    void mcpOAuthListen();
    void onMcpOAuthConnection();
    void mcpOAuthRelayCallback(const QString &code, const QString &error, const QString &state, const QString &iss);
    void mcpOAuthPoll();
    void failConnectorSignIn(const QString &why);
    void finishConnectorSignIn();
    void loadConnectorConfig();
    void loadConnectorLogs();
    void loadConnectorLogsFrom(const QString &file, bool agent);
    void applyConnectorLogs(int status, const QByteArray &body, bool agent);
    void stopConnectorLogs();
    void resetConnectorAdd();
    void finishConnectorAddFail(const QString &name, int code, const QString &message);
    // Tools
    void rebuildToolsList(const QString &bot);
    void loadToolUsage(const QString &bot);
    void loadToolSetup();
    void loadToolModels(const QString &provider);
    void readToolSetup(const QJsonObject &answer);
    void syncToolPage();
    void toolSetupDone(const QString &title, const QString &text, bool failed);
    void sendToolProvider(const QString &name, const QString &capability);
    void loadTerminalBackends();
    void sendTerminalBackend(const QString &name, const QString &label);
    void pollToolPostSetup();
    // Connector tool editor
    void resetConnectorTools(const QString &state = {});
    void resetConnectorToolDraft();
    void loadConnectorTools();
    void applyConnectorToolsConfig(const QJsonObject &servers);
    void readConnectorToolsTest(const QJsonValue &result, const QJsonObject &error);
    void closeConnectorNow();
    void connectorSaveFailed(const QString &detail);
    void finishConnectorToolSave();
    QString toolRuleRecoveryKey(const QString &bot) const;
    QJsonObject toolRuleRecoveryServers(const QString &bot) const;
    void storeToolRuleRecovery(const QString &bot, const QJsonObject &servers);
    void markToolRuleRecovery(const QString &bot, const QString &name, const QJsonObject &entry);
    void clearToolRuleRecovery(const QString &bot, const QString &name);
    void checkToolRuleRecovery(const QString &bot, const QJsonArray &servers, std::function<void(bool)> done);

    GatewayClient *m_client;
    BotModel *m_bots;
    CapabilityModel m_items;
    bool m_shown = false;
    QString m_bot;
    QString m_tab = QStringLiteral("skills");
    QString m_search;
    QHash<QString, QList<Capabilities::Item>> m_lists; // by "<bot>/<tab>"
    QSet<QString> m_loading;
    QHash<QString, QString> m_errors;
    QList<Write> m_queue;
    bool m_writing = false;
    QSet<QString> m_busy; // "<bot>/<tab>/<key>" being written
    int m_generation = 0;
    CapabilityModel m_available;
    QHash<QString, QJsonArray> m_official; // by bot, as the gateway listed the official catalog
    bool m_installing = false;
    QString m_installingSkill;
    QString m_installIdentifier;
    QString m_installName;
    QString m_installBot;
    QString m_installAction;
    QString m_installNoticeTitle;
    QString m_installNoticeText;
    int m_installGeneration = 0;
    int m_noticeGeneration = 0;
    QTimer m_installPoll;
    bool m_skillOpen = false;
    QString m_skillName;
    QString m_skillState;
    QString m_skillContent;
    QString m_skillError;
    bool m_skillOn = false;
    bool m_skillCanUninstall = false;
    bool m_skillUninstalling = false;
    QString m_skillUninstallError;
    int m_skillGeneration = 0;
    QTimer m_actionPoll;
    int m_actionGeneration = 0;
    QString m_actionName;
    QString m_actionBot;
    QString m_actionKey;
    QString m_actionTitle;
    bool m_pluginOpen = false;
    QString m_pluginKey;
    QString m_pluginName;
    QString m_pluginDescription;
    QString m_pluginVersion;
    QString m_pluginSource;
    bool m_pluginOn = false;
    bool m_pluginCanToggle = true;
    QString m_pluginWhy;
    bool m_pluginUpdateAvailable = false;
    QString m_pluginUpdateTo;
    bool m_pluginCanUninstall = false;
    bool m_pluginUpdating = false;
    bool m_pluginRemoving = false;
    QString m_pluginUpdateConfirm;
    QString m_pluginUpdateConfirmTitle;
    QJsonArray m_pluginSchema;
    QVariantList m_pluginSettings;
    bool m_pluginSavingSettings = false;
    int m_pluginSettingsVersion = 0;
    QList<QPair<QString, QString>> m_pluginSecrets;
    QJsonObject m_pluginValues;
    int m_pluginSecretIndex = 0;
    QString m_pluginSaveBot;
    QString m_pluginSaveKey;
    QString m_pluginSaveName;
    int m_pluginSaveGeneration = 0;
    bool m_pluginInstallOpen = false;
    QString m_pluginInstallRepo;
    bool m_pluginInstallEnable = true;
    bool m_pluginInstallForce = false;
    QString m_pluginInstallRef;
    QString m_pluginInstallRepoError;
    QString m_pluginInstallWarning;
    QString m_pluginInstallPinError;
    QString m_pluginInstallAlready;
    bool m_pluginInstallBusy = false;
    bool m_pluginInstallCooling = false;
    int m_pluginInstallGeneration = 0;
    QTimer m_pluginInstallTimeout;
    QTimer m_pluginInstallCooldown;
    QString m_pluginNoticeTitle;
    QString m_pluginNoticeText;
    QString m_pluginNoticeSetupKey;
    bool m_connectorOpen = false;
    QString m_connectorKey;
    QString m_connectorName;
    QString m_connectorDescription;
    QString m_connectorLiveStatus;
    int m_connectorTools = 0;
    QString m_connectorDetail;
    bool m_connectorOn = false;
    bool m_connectorFromPlugin = false;
    QString m_connectorPlugin;
    QString m_connectorAuth;
    bool m_connectorHasHeaders = false;
    bool m_connectorIsUrl = false;
    bool m_connectorChecking = false;
    bool m_connectorRemoving = false;
    int m_connectorGeneration = 0;
    QTimer m_connectorTestTimeout;
    bool m_connectorSigningIn = false;
    QString m_mcpOAuthSession;
    QString m_mcpOAuthRedirect;
    QString m_mcpOAuthBot;
    QString m_mcpOAuthKey;
    QString m_mcpOAuthName;
    QString m_mcpOAuthAuthUrl;
    bool m_mcpOAuthCallbackSent = false;
    int m_mcpOAuthPollsFailed = 0;
    int m_mcpOAuthConnections = 0;
    int m_mcpOAuthGeneration = 0;
    QTcpServer m_mcpOAuthServer;
    QTimer m_mcpOAuthPoll;
    QTimer m_mcpOAuthTimeout;
    std::function<bool(const QUrl &)> m_browserOpener;
    bool m_connectorAdvancedOpen = false;
    QString m_connectorConfigState;
    QString m_connectorConfigText;
    int m_connectorConfigGeneration = 0;
    bool m_connectorLogsOpen = false;
    QStringList m_connectorLogsLines;
    QString m_connectorLogsState;
    bool m_connectorLogsStale = false;
    bool m_connectorLogsInFlight = false;
    bool m_connectorLogsIsStdio = false;
    int m_connectorLogsFailures = 0;
    int m_connectorLogsGeneration = 0;
    int m_connectorLogsNormalMs = 2000;
    int m_connectorLogsSlowMs = 10000;
    QString m_connectorLogsBot;
    QString m_connectorLogsName;
    QTimer m_connectorLogsPoll;
    bool m_connectorAddOpen = false;
    QString m_connectorAddName;
    QString m_connectorAddType = QStringLiteral("web");
    QString m_connectorAddUrl;
    QString m_connectorAddAuth = QStringLiteral("none");
    QString m_connectorAddToken;
    QList<QPair<QString, QString>> m_connectorAddHeaders;
    QString m_connectorAddCommand;
    QStringList m_connectorAddArgs;
    QList<QPair<QString, QString>> m_connectorAddEnv;
    QString m_connectorAddCwd;
    bool m_connectorAddBusy = false;
    bool m_connectorAddTaken = false;
    int m_connectorAddGeneration = 0;
    QString m_pendingConnectorName;
    QString m_connectorNoticeText;
    int m_pluginGeneration = 0;
    // Tools: the raw lists and yearly call counts per bot, and the sort kept on this computer.
    QHash<QString, QJsonArray> m_toolRaw;
    QHash<QString, QHash<QString, qint64>> m_toolUsage;
    QHash<QString, bool> m_toolUsageAvailable;
    QHash<QString, qint64> m_toolUsageAt;
    QString m_toolsSortSaved = QStringLiteral("most");
    bool m_allToolsConfirmOpen = false;
    bool m_toolOpen = false;
    QString m_toolKey;
    bool m_toolShowAll = false;
    int m_toolGeneration = 0;
    // Setup on the tool page.
    int m_toolSetupGeneration = 0;
    QString m_toolSetupState;
    bool m_toolHasCategory = false;
    QList<ToolProviderState> m_toolProviders;
    QString m_toolActiveProvider;
    QString m_toolExpandedProvider;
    QString m_toolSelectingProvider;
    QString m_toolActiveSearch;
    QString m_toolActiveExtract;
    bool m_toolNousNotice = false;
    QString m_toolNousNoticeText;
    bool m_toolKeyEditorOpen = false;
    QString m_toolKeyEditKey;
    QString m_toolKeyEditPrompt;
    QString m_toolKeyEditUrl;
    QString m_toolKeyEditDefault;
    QString m_toolKeyEditValue;
    QString m_toolKeyEditEnv;
    bool m_toolKeyEditIsSet = false;
    bool m_toolKeyBusy = false;
    QString m_toolKeyError;
    int m_toolKeyGeneration = 0;
    QTimer m_toolPostSetupPoll;
    bool m_toolPostSetupRunning = false;
    QString m_toolPostSetupKey;
    QString m_toolPostSetupBot;
    QString m_toolPostSetupLastLine;
    int m_toolPostSetupGeneration = 0;
    int m_toolPostSetupPollsFailed = 0;
    QString m_toolSetupNoticeTitle;
    QString m_toolSetupNoticeText;
    bool m_toolSetupNoticeFailed = false;
    int m_toolModelsGeneration = 0;
    QVariantList m_toolModels;
    QString m_toolModelsProvider;
    QString m_toolModelsCurrent;
    QString m_toolSelectingModel;
    int m_terminalGeneration = 0;
    QVariantList m_terminalBackends;
    QString m_terminalState;
    QString m_terminalSelecting;
    bool m_terminalConfirmOpen = false;
    QString m_terminalConfirmName;
    QString m_terminalConfirmLabel;
    QString m_terminalConfirmMessage;
    // Connector tool editor: only what the page shows; the raw entry is not kept.
    QString m_connectorToolsState;
    QList<QPair<QString, QString>> m_connectorDiscovered; // name, description
    bool m_connectorToolsHasInclude = false;
    QStringList m_connectorSavedInclude;
    QStringList m_connectorSavedExclude;
    QSet<QString> m_connectorToolSavedEnabled;
    QSet<QString> m_connectorToolDraftEnabled;
    QSet<QString> m_connectorToolDirtyBaseline; // discovered tools enabled when the page loaded
    bool m_connectorToolsReadOnly = false;
    bool m_connectorToolsSaving = false;
    bool m_connectorToolsDiscardOpen = false;
    QString m_connectorToolsDiscardPending;
    QString m_connectorToolsError;
    QString m_connectorToolsSearch;
    int m_connectorToolsGeneration = 0;
    SecretStore *m_secrets = nullptr;
    QString m_recoveryAccount;
    QJsonObject m_connectorRecoveryEntry; // masked in Advanced after a failed re-add, until the page is left
};
