// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#pragma once

#include <QAbstractListModel>
#include "steps.h"
#include "faces.h"
#include <functional>
#include <memory>
#include <QCache>
#include <QColor>
#include <QDateTime>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QUrl>

#include "chattabs.h"
#include "windowtabs.h"
#include "attachments.h"
#include "browser.h"
#include "browserwatch.h"
#include "grouprooms.h"
#include "jobspage.h"
#include "artifactspage.h"
#include "capabilities.h"
#include "marketplace.h"
#include "connectapps.h"
#include "diagnostics.h"
#include "statuspages.h"
#include "spawntree.h"
#include "slashmenu.h"
#include "webhooks.h"
#include "profilespage.h"
#include "hermesupdate.h"
#include "providers.h"
#include "delegation.h"
#include "passwords.h"
#include "presence.h"
#include "terminal.h"
#include "messaging.h"
#include "voicepage.h"
#include "palette.h"
#include "starmap.h"
#include "importsessions.h"
#include "workspace.h"
#include "settingspage.h"
#include "kanbanpage.h"
#include "taskspage.h"
#include "tiles.h"
#include "gatewaysync.h"
#include "screen.h"
#include "dictation.h"
#include "livewords.h"
#include "talk.h"
#include "grok.h"
#include "livetalk.h"
#include "voicerecord.h"
#include "shopping.h"
#include "travel.h"
#include "drafts.h"
#include "asks.h"
#include "briefs.h"
#include "gbrain.h"
#include "ownbots.h"
#include "coding.h"
#include "deviceaccess.h"
#include "transcript.h"
#include "promptlibrary.h"
#include <QDesktopServices>
#include "tidy.h"
#include "speech.h"
#include "memo.h"
#include "projects.h"
#include "sessions.h"
#include "threads.h"
#include "composerqueue.h"
#include "gatewayclient.h"
#include "gatewaywatch.h"
#include "prompts.h"
#include "usagelimits.h"
#include "readaloud.h"

class Notifier;
class SecretStore;
class QNetworkAccessManager;

struct GatewayConfig {
    QString name;
    QUrl url;
    QString username;
    // "password", or "nous" for Sign in with Nous, whose keyring entry holds its tokens, not a password.
    QString kind = QStringLiteral("password");
};

// The chat: what was sent, and the bot's replies as they stream in.
class MessageModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Role { KindRole = Qt::UserRole + 1, TextRole, StreamingRole, MarkdownRole, PartsRole, KeyRole, RowIdRole, ReactionsRole,
                AttachmentsRole, SideBodyRole, SideOpenRole, SideMarkdownRole, MemoRole, VoiceChatRole, QuietRole, StepsHiddenRole,
                StepsShownRole, StepsRole };
    struct Message {
        QString kind; // "user", "assistant", "notice", "error", "slash", "btw", "background" or "cron"
        QString text;
        bool streaming = false;
        QJsonArray steps = {}; // an assistant turn's tool calls and thoughts (steps.h)
        qint64 rowId = 0; // its stored row, once the gateway has said which (0 until then)
        int key = 0; // the model's own name for it, which stays put when rows come and go above it
        QJsonArray reactions = {}; // tapbacks, [{emoji, author, at}] (transcript.h)
        // Photos and files: [{kind, name, path (on the gateway), local (this computer's copy, if any)}].
        QJsonArray attachments = {};
        // A side task's answer (/btw, /bg): its words as Markdown, and whether it lands open.
        QString sideBody;
        bool sideOpen = false;
        double at = 0; // when it was said, seconds since 1970 (now, for one said here)
    };

    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_messages.size()); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return int(m_messages.size()); }

    void append(const Message &message);
    // The bot's reply in progress, if any.
    int streamingRow() const;
    void update(int row, const QString &text, bool streaming);
    void setSteps(int row, const QJsonArray &steps);
    // The gateway's display.show_reasoning: when off, thoughts aren't drawn.
    void setShowReasoning(bool show);
    // Tool Call Style and After Reply (Steps::Look): how a reply's steps are drawn, and whether the chat runs.
    void setToolLook(const QString &style, bool hide, bool steps);
    void setRunning(bool running);
    // Show Steps and Hide Steps on one reply, by its key, while the app runs.
    Q_INVOKABLE void showSteps(int key, bool shown);
    Q_INVOKABLE QVariantList stepLines(int key) const;
    Q_INVOKABLE int streamingKey() const;
    void remove(int row);
    void insert(int row, const Message &message);
    // Everything at once, as when the gateway's stored transcript replaces what was painted.
    void reset(const QList<Message> &messages);
    const Message &at(int row) const { return m_messages.at(row); }
    const QList<Message> &all() const { return m_messages; }
    // A row as a voice chat's record sees it when it folds its heard turns (VoiceRecord::foldedRows).
    static VoiceRecord::Row foldRow(const Message &message);
    Q_INVOKABLE int rowOfKey(int key) const;
    void setRowId(int row, qint64 rowId);
    void setReactions(int row, const QJsonArray &reactions);
    void setSide(int row, const QString &body, bool open);
    // Everything from `row` on goes, as a rewind removes it.
    void truncate(int row);

signals:
    void countChanged();

private:
    Message keyed(Message message);
    // What the chat's messages say about its shopping cards (spec 3x-shopping), and a mark of it that changes when they do.
    Shopping::Answers shoppingAnswers() const;
    Travel::Answers travelAnswers() const;
    QMap<QString, std::pair<Drafts::State, QString>> draftStates() const;
    QMap<QString, Asks::CardState> askStates() const;
    QString shoppingMark() const;
    bool orderEcho(int row) const;
    QString m_shoppingMark;
    QList<Message> m_messages;
    bool m_showReasoning = true;
    Steps::Look m_look;
    bool m_running = false;
    QSet<int> m_shownSteps;
    Steps::Look lookFor(int row) const;
    QJsonArray drawnSteps(const Message &message) const;
    QSet<int> m_folded; // rows a voice chat's record folds into its line
    void refold();
    int m_nextKey = 1;
};

// Commands waiting for a yes or no, numbered 1, 2, 3 for `lookout approve 2`.
class ApprovalModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Role { NumberRole = Qt::UserRole + 1, CommandRole, DescriptionRole, GatewayRole, AllowSessionRole, AllowAlwaysRole };
    struct Approval {
        int number = 0;
        QString gateway; // the saved gateway that asked
        QJsonValue serverRequestId; // empty once the socket that asked has closed
        QString requestId;
        QString sessionId;
        QString command;
        QString description;
        // HQ's card (ServerRequests.approvalScopeFlags): Allow for This Chat for a command only, and Always Allow,
        // each only when the gateway offers it; with no choices listed, only an explicit true counts.
        bool allowSession = false;
        bool allowAlways = false;
    };

    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_items.size()); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return int(m_items.size()); }

    void append(const Approval &approval);
    void removeAt(int row);
    int rowOfNumber(int number) const;
    // Request ids are a gateway's own, so each lookup names the gateway too.
    int rowOfRequest(const QString &gateway, const QString &requestId) const;
    int rowOfServerRequest(const QString &gateway, const QJsonValue &id) const;
    Approval &operator[](int row) { return m_items[row]; }
    const QList<Approval> &items() const { return m_items; }

signals:
    void countChanged();

private:
    QList<Approval> m_items;
};

// One gateway's chat and approvals, for the window, the command line and the
// notification buttons alike.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(QString gatewayName READ gatewayName NOTIFY gatewayChanged)
    // Every saved gateway by name, the one in use first.
    Q_PROPERTY(QStringList gateways READ gateways NOTIFY gatewaysChanged)
    // "host:port · username" for the gateway in use, as the offline screen's card shows it.
    Q_PROPERTY(QString gatewayAddress READ gatewayAddress NOTIFY gatewayChanged)
    // "password" or "nous", for the gateway in use.
    Q_PROPERTY(QString gatewayKind READ gatewayKind NOTIFY gatewayChanged)
    // The gateway is Bots on this computer.
    Q_PROPERTY(bool onOwnBots READ onOwnBots NOTIFY gatewayChanged)
    // Why the gateway can't be reached (see GatewayClient::reason), or "network" when this computer
    // has no network at all. Empty while connected.
    Q_PROPERTY(QString offlineReason READ offlineReason NOTIFY retryChanged)
    // When the next try is due, in milliseconds since the epoch; 0 while a try runs or none waits.
    Q_PROPERTY(qint64 retryAt READ retryAt NOTIFY retryChanged)
    // The gateway holds older messages than the chat shows, and whether a page of them is on its way.
    Q_PROPERTY(bool hasOlder READ hasOlder NOTIFY olderChanged)
    Q_PROPERTY(bool loadingOlder READ loadingOlder NOTIFY olderChanged)
    Q_PROPERTY(QString botName READ botName NOTIFY botChanged)
    // What the open chat's bot is doing outside its chat (spec 3x-presence), or empty.
    Q_PROPERTY(QString presenceText READ presenceText NOTIFY presenceChanged)
    // The bot in use, by profile.
    Q_PROPERTY(QString botProfile READ botProfile NOTIFY botChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    // Signed in, with the chat open, so a message can go.
    Q_PROPERTY(bool ready READ ready NOTIFY readyChanged)
    // A Cron Inbox run still running opens view-only until it finishes.
    Q_PROPERTY(QString chatViewOnlyReason READ chatViewOnlyReason NOTIFY chatViewOnlyChanged)
    Q_PROPERTY(QObject *messages READ messages CONSTANT)
    Q_PROPERTY(QObject *approvals READ approvals CONSTANT)
    // Questions and prompts for a password, a key, a login or a code (HQ's spec 1x-questions).
    Q_PROPERTY(QObject *prompts READ prompts CONSTANT)
    // The window's own bot is asking questions, so they take the composer's place (spec 1x, §4.3).
    Q_PROPERTY(bool asking READ asking NOTIFY askingChanged)
    // Messages waiting for the running reply to end (spec 3x-composer, §15 and §16).
    Q_PROPERTY(QObject *queue READ queue CONSTANT)
    // What a message sent while a reply runs does: "auto", "steer" or "queue" (Send While Replying).
    Q_PROPERTY(QString sendMode READ sendMode WRITE setSendMode NOTIFY sendModeChanged)
    // Words typed now can go into the running reply.
    Q_PROPERTY(bool canSteer READ canSteer NOTIFY canSteerChanged)
    // Read Aloud: which reply is being read, and whether it's heard yet.
    Q_PROPERTY(QObject *reader READ reader CONSTANT)
    // Read Replies Aloud (spec 3x-talk, §7.4): one switch for the app. Until it's switched once, it follows the
    // gateway's voice.auto_tts as last read; after that, the choice made here.
    Q_PROPERTY(bool readRepliesAloud READ readRepliesAloud WRITE setReadRepliesAloud NOTIFY readRepliesAloudChanged)
    // The gateway's Speech to Text, as last read for this bot: false only when it says it's off.
    Q_PROPERTY(bool speechToTextOn READ speechToTextOn NOTIFY voiceConfigChanged)
    // Dictate with Hermes (spec 3x-talk, §8).
    Q_PROPERTY(QObject *dictation READ dictation CONSTANT)
    // Talk with <bot> (spec 3x-talk, §4–6): the conversation bar and its cards.
    Q_PROPERTY(QObject *talk READ talk CONSTANT)
    // Live Words (spec 3x-live-words, §2.3): the words as they're said, from the gateway's live speech to text.
    // The listener writing the words of the take in progress: this computer's speech model, or the gateway.
    Q_PROPERTY(QObject *liveWords READ shownWords NOTIFY liveWordsChanged)
    // Words From (HQ's hq.voice.liveWordsSource): "computer" (the speech model, once downloaded) or "hermes".
    Q_PROPERTY(QString wordsSource READ wordsSource WRITE setWordsSource NOTIFY voiceConfigChanged)
    // The speech model on this computer (HQ's More Accurate Words): its download and state.
    Q_PROPERTY(QObject *speechModel READ speechModelObject CONSTANT)
    // Whether this computer's model hears the words now: Words From is this computer and the model is ready.
    Q_PROPERTY(bool wordsHere READ wordsHere NOTIFY voiceConfigChanged)
    // Words as You Speak: on unless turned off here; it works where the gateway offers live transcription.
    Q_PROPERTY(bool liveWordsOn READ liveWordsOn WRITE setLiveWordsOn NOTIFY voiceConfigChanged)
    // HQ 2's Settings › Tool calls: Show tool steps, Live tool calls (line, rows, bubbles, bottom, header) and Show
    // completed tool summaries (After Reply › Keep), the last two shared with HQ on every device.
    // HQ 2's face editor's choices (faces.h).
    Q_PROPERTY(QObject *faces READ faces CONSTANT)
    Q_PROPERTY(bool showToolSteps READ showToolSteps WRITE setShowToolSteps NOTIFY toolLookChanged)
    Q_PROPERTY(QString toolStyle READ toolStyle WRITE setToolStyle NOTIFY toolLookChanged)
    Q_PROPERTY(bool keepToolSteps READ keepToolSteps WRITE setKeepToolSteps NOTIFY toolLookChanged)
    // The step under way in the reply, while it runs: {emoji, text, code, words (In Header's), doing (the line under
    // the chat's, "Hermes is running npm test…")}; empty while it writes or between steps.
    Q_PROPERTY(QVariantMap liveStep READ liveStep NOTIFY liveStepChanged)
    Q_PROPERTY(bool liveWordsOffered READ liveWordsOffered NOTIFY voiceConfigChanged)
    // Word Fixes (spec 3x-live-words §5): words this computer writes in place of what was heard, newest first:
    // [{heard, meant}], at most 200. Every listening's words are tidied with them (Tidy).
    Q_PROPERTY(QVariantList wordFixes READ wordFixes NOTIFY wordFixesChanged)
    // Voice Model (specs 3x-gpt-live §2, 3x-grok-live §2): "standard", "gpt-live" or "grok-live", this computer's
    // choice, or empty to go by the gateway's voice.voice_chat_mode (shownVoiceEngine). A live voice runs only when its
    // status says it's available; liveVoice is that answer as last read: {engine, checked, available, reason}.
    Q_PROPERTY(QString voiceEngine READ voiceEngine WRITE setVoiceEngine NOTIFY voiceConfigChanged)
    Q_PROPERTY(QString shownVoiceEngine READ effectiveVoiceEngine NOTIFY voiceConfigChanged)
    Q_PROPERTY(QVariantMap liveVoice READ liveVoice NOTIFY voiceConfigChanged)
    // The model the next reply uses, its provider, reasoning and Fast, as the gateway last said, with a
    // switch made here shown at once (spec 1x-menus, §2).
    Q_PROPERTY(QString model READ model NOTIFY modelChanged)
    Q_PROPERTY(QString modelProvider READ modelProvider NOTIFY modelChanged)
    Q_PROPERTY(QString modelName READ modelName NOTIFY modelChanged)
    Q_PROPERTY(QString reasoningEffort READ reasoningEffort NOTIFY modelChanged)
    Q_PROPERTY(bool fast READ fast NOTIFY modelChanged)
    // The gateway's models (model.options), by provider: [{slug, name, models: [{id, name, fast, reasoning,
    // canDisableReasoning}]}], with whether a read is out and why the last one failed.
    Q_PROPERTY(QVariantList models READ models NOTIFY modelsChanged)
    Q_PROPERTY(bool modelsLoading READ modelsLoading NOTIFY modelsChanged)
    Q_PROPERTY(QString modelsError READ modelsError NOTIFY modelsChanged)
    // Model Prices (HQ's spec 1x-menus): the models.dev list price lookup and the page's revision.
    Q_PROPERTY(bool modelPricesFallbackBusy READ modelPricesFallbackBusy NOTIFY modelPricesChanged)
    Q_PROPERTY(bool modelPricesFallbackFailed READ modelPricesFallbackFailed NOTIFY modelPricesChanged)
    Q_PROPERTY(int modelPricesRevision READ modelPricesRevision NOTIFY modelPricesChanged)
    // ⋯ › Usage & Limits: the page's revision, its live report and the chat's plan/balance/usage state.
    Q_PROPERTY(int usageRevision READ usageRevision NOTIFY usageChanged)
    Q_PROPERTY(bool usageReportBusy READ usageReportBusy NOTIFY usageChanged)
    Q_PROPERTY(QString usageReportText READ usageReportText NOTIFY usageChanged)
    Q_PROPERTY(QString usageReportError READ usageReportError NOTIFY usageChanged)
    // Photos, files, folders and links for the next message (spec 1x-attachments, 3x-composer §4–5).
    Q_PROPERTY(QObject *tray READ tray CONSTANT)
    Q_PROPERTY(AttachmentFolders *attachmentFolders READ attachmentFolders CONSTANT)
    // The chats besides the bot's own, or what a search found (spec 02 §9, 3x-sessions).
    Q_PROPERTY(QObject *sessions READ sessions CONSTANT)
    // Every bot on the gateway, with its head; the one whose chat is open is current.
    Q_PROPERTY(QObject *bots READ bots CONSTANT)
    // ⋯ › Prompts: HQ's prompt library, kept on this computer and in HQ's library document.
    Q_PROPERTY(QObject *promptLibrary READ promptLibrary CONSTANT)
    Q_PROPERTY(GroupRooms *groups READ groups CONSTANT)
    Q_PROPERTY(JobsPage *jobs READ jobs CONSTANT)
    Q_PROPERTY(BriefsPage *briefs READ briefs CONSTANT)
    // GBrain: a bot's knowledge base, through HQ's GBrain add-on (gbrain.h).
    Q_PROPERTY(GBrainPage *gbrain READ gbrain CONSTANT)
    // Run Bots on this computer (docs/own-bots.md).
    Q_PROPERTY(OwnBots *ownBots READ ownBots CONSTANT)
    Q_PROPERTY(bool usingOwnBots READ usingOwnBots NOTIFY gatewayChanged)
    Q_PROPERTY(DeviceAccessPage *deviceAccess READ deviceAccess CONSTANT)
    // The selected project's chats by status, when any has a pull request: [{title, count}], Needs You first.
    Q_PROPERTY(QVariantList pipeline READ pipeline NOTIFY pipelineChanged)
    Q_PROPERTY(KanbanPage *kanban READ kanban CONSTANT)
    Q_PROPERTY(TasksPage *tasks READ tasks CONSTANT)
    Q_PROPERTY(TilesPage *tiles READ tiles CONSTANT)
    Q_PROPERTY(ArtifactsPage *artifacts READ artifacts CONSTANT)
    Q_PROPERTY(ProjectList *projects READ projects CONSTANT)
    Q_PROPERTY(CapabilitiesPage *capabilities READ capabilities CONSTANT)
    Q_PROPERTY(MarketplacePage *marketplace READ marketplace CONSTANT)
    Q_PROPERTY(ConnectAppsPage *connectApps READ connectApps CONSTANT)
    Q_PROPERTY(BrowserPage *browser READ browser CONSTANT)
    Q_PROPERTY(BrowserWatchPage *browserWatch READ browserWatch CONSTANT)
    Q_PROPERTY(ScreenPage *screen READ screen CONSTANT)
    Q_PROPERTY(MemoRecorder *memo READ memo CONSTANT)
    Q_PROPERTY(MemoPlayer *memoPlayer READ memoPlayer CONSTANT)
    Q_PROPERTY(TerminalPage *terminal READ terminal CONSTANT)
    Q_PROPERTY(SettingsPage *settings READ settings CONSTANT)
    // "0.22.3", from GET /api/status; empty until read.
    Q_PROPERTY(QString hermesVersion READ hermesVersion NOTIFY versionChanged)
    Q_PROPERTY(DiagnosticsPage *diagnostics READ diagnostics CONSTANT)
    Q_PROPERTY(StatusPage *gatewayStatus READ gatewayStatus CONSTANT)
    Q_PROPERTY(UsagePage *usage READ usage CONSTANT)
    Q_PROPERTY(SpawnTreePage *spawnTree READ spawnTree CONSTANT)
    Q_PROPERTY(SlashMenu *slash READ slash CONSTANT)
    Q_PROPERTY(WebhooksPage *webhooks READ webhooks CONSTANT)
    Q_PROPERTY(ProfilesPage *profiles READ profilesPage CONSTANT)
    Q_PROPERTY(UpdateSheet *updateSheet READ updateSheet CONSTANT)
    Q_PROPERTY(ProvidersPage *providers READ providersPage CONSTANT)
    Q_PROPERTY(DelegationPage *delegation READ delegationPage CONSTANT)
    Q_PROPERTY(PasswordsPage *passwords READ passwordsPage CONSTANT)
    Q_PROPERTY(MessagingPage *messaging READ messaging CONSTANT)
    // Settings › Voice (spec 3x-talk, §9).
    Q_PROPERTY(VoicePage *voiceSettings READ voiceSettings CONSTANT)
    // Ctrl+K: chats, pages, bots, settings and actions in one search.
    Q_PROPERTY(PalettePage *palette READ palette CONSTANT)
    Q_PROPERTY(StarMapPage *starMap READ starMap CONSTANT)
    Q_PROPERTY(ImportPage *importer READ importer CONSTANT)
    Q_PROPERTY(WorkspacePage *workspace READ workspace CONSTANT)
    // A bot's name or description being saved, or a new bot being made.
    Q_PROPERTY(bool botWriting READ botWriting NOTIFY botWritingChanged)
    // The open chat's bot's head, as an image:// address.
    Q_PROPERTY(QString botHead READ botHead NOTIFY chatChanged)
    // Threads (spec 3x-threads): a count that moves whenever one changes, for bindings, and the message the next
    // send starts a thread under (its words, or empty).
    Q_PROPERTY(int threadsVersion READ threadsVersion NOTIFY threadsChanged)
    Q_PROPERTY(QString threadAnchor READ threadAnchor NOTIFY threadsChanged)
    Q_PROPERTY(bool sessionsLoading READ sessionsLoading NOTIFY sessionsChanged)
    Q_PROPERTY(QString sessionsError READ sessionsError NOTIFY sessionsChanged)
    Q_PROPERTY(QString sessionQuery READ sessionQuery NOTIFY sessionsChanged)
    // Archived chats are listed too, under their own heading.
    Q_PROPERTY(bool showArchived READ showArchived WRITE setShowArchived NOTIFY sessionsChanged)
    // Every chat, grouped under its project (Home last) instead of by date.
    Q_PROPERTY(bool groupByProject READ groupByProject WRITE setGroupByProject NOTIFY sessionsChanged)
    // Sort Chats By › Manual: the chats in your own order (HQ's chatOrder), else Recent Activity.
    Q_PROPERTY(bool chatsManual READ chatsManual WRITE setChatsManual NOTIFY sessionsChanged)
    // HQ's Group By and Sort By for the Chats list: "date", "bot", "project", "status" or "flat"; "updated", "created",
    // "status" or "manual".
    Q_PROPERTY(QString chatsGroup READ chatsGroup WRITE setChatsGroup NOTIFY sessionsChanged)
    Q_PROPERTY(QString chatsSort READ chatsSort WRITE setChatsSort NOTIFY sessionsChanged)
    // The sidebar's sections folded away ("places", "bots", "groups", "chats"), kept in settings.json.
    Q_PROPERTY(QStringList sidebarFolded READ sidebarFolded NOTIFY sidebarFoldedChanged)
    // HQ's rail: the pages pinned beside Chats, in order (kept in settings.json). Kanban, Jobs and Files to start, as HQ has.
    Q_PROPERTY(QStringList railPins READ railPins NOTIFY railPinsChanged)
    // Only this bot's chats on the Chats side, or every bot's when empty.
    Q_PROPERTY(QString sessionBotFilter READ sessionBotFilter WRITE setSessionBotFilter NOTIFY sessionsChanged)
    // The chat in the window: its name, unless it's the bot's own chat.
    Q_PROPERTY(QString chatTitle READ chatTitle NOTIFY chatChanged)
    Q_PROPERTY(bool onBotChat READ onBotChat NOTIFY chatChanged)
    Q_PROPERTY(QString chatId READ chatId NOTIFY chatChanged)
    // Chat tabs over a bot's chat (HQ's SessionStrip, chattabs.h), and whether they show (Settings, on unless off).
    Q_PROPERTY(ChatTabModel *chatTabs READ chatTabs CONSTANT)
    // HQ 2's window tabs: every chat you opened, across bots, with Back and Forward.
    Q_PROPERTY(WindowTabModel *windowTabs READ windowTabs CONSTANT)
    // HQ's inspector on the right of the chat: open or not, and which tab (activity, library, tools or sessions).
    Q_PROPERTY(bool inspectorOpen READ inspectorOpen WRITE setInspectorOpen NOTIFY inspectorChanged)
    Q_PROPERTY(QString inspectorTab READ inspectorTab WRITE setInspectorTab NOTIFY inspectorChanged)
    Q_PROPERTY(bool chatTabsOn READ chatTabsOn WRITE setChatTabsOn NOTIFY chatTabsOnChanged)
    // Starred models, "provider::model", kept on this computer: they only order the list.
    Q_PROPERTY(QStringList favoriteModels READ favoriteModels NOTIFY favoriteModelsChanged)

public:
    explicit Backend(SecretStore *secrets = nullptr, Notifier *notifier = nullptr, QObject *parent = nullptr);
    ~Backend() override;

    // "no-gateway", "no-password", "signing-in", "connecting", "connected", "sign-in-failed" or "unreachable".
    QString status() const;
    QString gatewayName() const { return m_config.name; }
    QStringList gateways() const;
    QString gatewayAddress() const;
    QString gatewayKind() const { return m_config.kind; }
    bool onOwnBots() const { return OwnBots::isOwn(m_config); }
    QString offlineReason() const;
    qint64 retryAt() const;
    bool hasOlder() const { return m_hasOlder; }
    bool loadingOlder() const { return m_loadingOlder; }
    QString botName() const { return m_botName; }
    QString presenceText() const { return m_presenceText; }
    bool busy() const { return m_busy; }
    // Signed in, the chat bound, and its stored history read (or found unreadable).
    bool ready() const {
        return m_client.status() == GatewayClient::Status::Connected && !m_sessionId.isEmpty() && m_historyRead;
    }
    QString chatViewOnlyReason() const;
    MessageModel *messages() { return &m_messages; }
    ApprovalModel *approvals() { return &m_approvals; }
    PromptModel *prompts() { return &m_prompts; }
    bool asking() const;
    QueueModel *queue() { return &m_queue; }
    ReadAloud *reader() { return &m_reader; }
    AttachmentTray *tray() { return &m_tray; }
    AttachmentFolders *attachmentFolders() { return &m_attachmentFolders; }
    QString model() const { return m_model; }
    QString modelProvider() const { return m_modelProvider; }
    QString modelName() const;
    QString reasoningEffort() const { return m_reasoning; }
    bool fast() const { return m_fast; }
    QVariantList models() const { return m_catalog; }
    bool modelsLoading() const { return m_modelsLoading; }
    QString modelsError() const { return m_modelsError; }
    bool modelPricesFallbackBusy() const { return m_modelsDevBusy; }
    int usageRevision() const { return m_usageRevision; }
    bool usageReportBusy() const { return m_usageReportBusy; }
    QString usageReportText() const { return m_usageReportText; }
    QString usageReportError() const { return m_usageReportError; }
    bool modelPricesFallbackFailed() const { return m_modelsDevFailed; }
    int modelPricesRevision() const { return m_modelPricesRevision; }
    QStringList favoriteModels() const { return m_favorites; }
    QString sendMode() const { return m_sendMode; }
    void setSendMode(const QString &mode);
    bool canSteer() const;
    GatewayClient *client() { return &m_client; }

    // Looks the password up in the keyring, then signs in.
    void start(const GatewayConfig &config);
    // For tests, which bring their own password.
    void start(const GatewayConfig &config, const QString &secret);

    // Sends a message. While a reply runs, `mode` (or Send While Replying, when it's empty) decides
    // whether it goes into that reply or waits in the queue; plain words steer, a /command always waits.
    Q_INVOKABLE bool send(const QString &text, const QString &mode = QString());
    // Shopping cards (spec 3x-shopping): Pay sends its answer, then opens the payment service's page when the order
    // names one (Link or PayPal, checked again here); a product's or a store's page opens when it's public https.
    // Both go after the press is handled: the answer draws the cards again, the pressed button included.
    Q_INVOKABLE void answerCard(const QString &message);
    // A draft card's Send (with the card's text, edits included) or Don't Send.
    Q_INVOKABLE void answerDraft(const QString &callId, const QString &body, bool send);
    // An ask card's answer: a choice (index from 0), with its ready reply when send; or index -1, your own words.
    Q_INVOKABLE void answerAsk(const QString &callId, int index, const QString &words, bool send);
    Q_INVOKABLE void answerOrder(const QString &message, const QString &approveUrl);
    Q_INVOKABLE bool openShoppingLink(const QString &url);
    // Tests: what opens a web page in the person's browser.
    void setUrlOpener(std::function<void(const QUrl &)> opener) { m_openUrl = std::move(opener); }
    // Ctrl+Enter's mode: Queue, or Steer when Queue is what Enter does.
    Q_INVOKABLE QString alternateMode() const;
    // The queue card's Send now: idle, the message goes first and at once; while a reply runs, it goes
    // into that reply if it can (and otherwise isn't offered).
    Q_INVOKABLE bool sendQueuedNow(const QString &id);
    // Stops the reply and sends the message as soon as the stop has landed; the rest follow.
    Q_INVOKABLE bool stopAndSend(const QString &id);
    Q_INVOKABLE void deleteQueued(const QString &id);
    // Holds a queued message for editing and gives its words, or "" if another is being edited.
    Q_INVOKABLE QString editQueued(const QString &id);
    Q_INVOKABLE bool saveQueued(const QString &text);
    Q_INVOKABLE void cancelQueuedEdit();
    // Lets a paused queue go: now if the chat is idle, after the reply if one runs.
    Q_INVOKABLE void resumeQueue();
    // Enter in an empty field: the next queued message goes (idle), or Send now on it (replying).
    Q_INVOKABLE bool sendFromEmptyField();
    // A message's menu (HQ's spec 1x-menus, §9, and the Mac's chat actions). Each works on a message by
    // its key, and only while no reply runs.
    Q_INVOKABLE void copyText(const QString &text) const;
    // Markdown tables in a reply, as [{title, rows (header first), numeric, plain}] for the Table sheet.
    Q_INVOKABLE QVariantList markdownTables(const QString &markdown) const;
    // Your stored message, so it can be edited or rewound to.
    Q_INVOKABLE bool canRewind(int key) const;
    // A message of yours comes after it, which an edit or a rewind removes too.
    Q_INVOKABLE bool hasLaterMessages(int key) const;
    // The newest reply, if its prompt can run again; 0 if none.
    Q_INVOKABLE int regenerateKey() const;
    Q_INVOKABLE bool rewind(int key);
    // An unchanged edit sends nothing, and is still true.
    Q_INVOKABLE bool editMessage(int key, const QString &text);
    Q_INVOKABLE bool regenerate();
    // A tapback (message.react): settled messages only, and only on a gateway that takes them.
    Q_INVOKABLE bool canReact(int key) const;
    // Yours becomes `emoji`; the one you already have, or "", takes it off. Drawn at once, and put back if
    // the gateway turns it down.
    Q_INVOKABLE bool react(int key, const QString &emoji);
    // Reads a reply aloud in the gateway's voice (POST /api/audio/speak), or stops it if it's the one
    // being read. Sending a message stops it too.
    Q_INVOKABLE bool readAloud(int key);
    Q_INVOKABLE void stopReading() { m_reader.stop(); }
    bool readRepliesAloud() const { return m_readRepliesChosen ? m_readReplies : m_gatewayAutoTts; }
    void setReadRepliesAloud(bool on);
    bool speechToTextOn() const { return m_sttOn; }
    Dictation *dictation() { return &m_dictation; }
    TalkDock *talk() { return &m_talk; }
    GatewayWords *liveWords() { return &m_words; }
    LocalWords *localWords() { return &m_local; }
    SpeechModel *speechModel() { return &m_speech; }
    QObject *speechModelObject() { return &m_speech; }
    QObject *shownWords() { return m_listener; }
    QString wordsSource() const { return m_wordsSource; }
    void setWordsSource(const QString &source);
    bool wordsHere() const;
    static bool englishHere();
    bool liveWordsOn() const { return m_liveWordsOn; }
    void setLiveWordsOn(bool on);
    QObject *faces() { return &m_faces; }
    // Edit Face: a bot's face as the editor starts from it ({...head, saved}), and saving one, or its default.
    Q_INVOKABLE QVariantMap botFace(const QString &profile) const;
    Q_INVOKABLE void saveFace(const QString &profile, const QVariantMap &face, bool reset = false);
    bool showToolSteps() const { return m_showToolSteps; }
    void setShowToolSteps(bool show);
    QString toolStyle() const { return m_toolStyle; }
    void setToolStyle(const QString &style);
    bool keepToolSteps() const { return m_keepToolSteps; }
    void setKeepToolSteps(bool keep);
    QVariantMap liveStep() const { return m_liveStep; }
    QVariantList wordFixes() const;
    Q_INVOKABLE bool addWordFix(const QString &heard, const QString &meant);
    Q_INVOKABLE void removeWordFix(const QString &heard);
    Q_INVOKABLE void removeAllWordFixes();
    // Heard words made ready to show and send: fillers out, names and the person's fixes written.
    QString tidied(const QString &words) const;
    bool liveWordsOffered() const { return m_wordsOffered; }
    QString voiceEngine() const { return m_voiceEngine; }
    void setVoiceEngine(const QString &engine);
    QString effectiveVoiceEngine() const;
    QVariantMap liveVoice() const { return m_liveVoice; }
    // Asks whether the chosen live voice can run here (kept a minute).
    Q_INVOKABLE void checkLiveVoice(bool fresh = false);
    LiveTalk *liveTalk() { return &m_live; }
    // Starts a spoken conversation in this chat, with the gateway's voice settings read fresh.
    Q_INVOKABLE void startTalk();
    void setDictationEngine(Memo::Engine *engine) { m_dictation.setEngine(engine); }
    // Starts a dictation into this chat's message field, or stops the one running (its words are typed).
    Q_INVOKABLE void dictate();
    // A notice's button: "dictate" tries again.
    Q_INVOKABLE void noticeAction(const QString &action);
    // Reads the gateway's models; kept for 30 seconds unless `refresh`.
    Q_INVOKABLE void loadModels(bool refresh = false);
    // ⋯ › Model Prices: the sections {id, title, rows, footer}, narrowed by every word typed.
    Q_INVOKABLE QVariantList modelPriceSections(const QString &query = QString()) const;
    // Opens the page: reads the catalog again, then models.dev's list prices for providers the gateway can't price.
    Q_INVOKABLE void refreshModelPrices();
    Q_INVOKABLE void retryModelPricesFallback();
    // The chat's model's price, as the panel's Price fact shows it.
    Q_INVOKABLE QString modelPriceSubtitle() const;
    // For tests: a stand-in models.dev server and cache file.
    void setModelsDevUrl(const QUrl &url) { m_modelsDevUrl = url; }
    void setModelsDevCachePath(const QString &path);
    // ⋯ › Usage & Limits: bars, balances, chat usage, freshness and the model panel's Plan fact.
    Q_INVOKABLE QVariantList usageBlocks(qint64 nowMs = 0) const;
    Q_INVOKABLE QVariantMap usageHeadline(qint64 nowMs = 0) const;
    Q_INVOKABLE QVariantList usageBalanceRows(qint64 nowMs = 0) const;
    Q_INVOKABLE QVariantList usageChatRows(qint64 nowMs = 0) const;
    Q_INVOKABLE QString usageFreshness(qint64 nowMs = 0) const;
    Q_INVOKABLE QString usageSubtitle(qint64 nowMs = 0) const;
    Q_INVOKABLE QStringList usageCredits() const { return m_usageCredits; }
    Q_INVOKABLE void openUsageLimits();
    Q_INVOKABLE void retryUsageBalances();
    Q_INVOKABLE void loadUsageReport();
    // What the catalog says the model can do: {fast, reasoning, canDisableReasoning}, each true when unknown.
    Q_INVOKABLE QVariantMap modelCapabilities(const QString &id, const QString &provider) const;
    // The chat's model for its next reply (config.set key=model). `confirmed` resends one the gateway asked
    // about (an expensive model): modelNeedsConfirming says so first.
    Q_INVOKABLE bool switchModel(const QString &id, const QString &provider, bool confirmed = false);
    Q_INVOKABLE bool setReasoning(const QString &level);
    Q_INVOKABLE bool setFast(bool on);
    Q_INVOKABLE void toggleFavoriteModel(const QString &id, const QString &provider);
    // Photos and files for the next message, made ready and uploaded at once. Gives how many were added;
    // what couldn't be is said in a notice.
    Q_INVOKABLE int attach(const QList<QUrl> &files);
    // A link from the Link… dialog, or a folder picked on the gateway's computer: no upload, just a ref.
    Q_INVOKABLE QString normaliseLink(const QString &text) const { return Attachments::normaliseLink(text); }
    Q_INVOKABLE bool isLink(const QString &text) const { return Attachments::isLink(text); }
    Q_INVOKABLE QString linkDisplay(const QString &url) const { return Attachments::linkDisplay(url); }
    // A link chip opens only an http(s) address: a stored message can name any other kind, such as file://.
    Q_INVOKABLE bool isWebLink(const QString &url) const { return Attachments::isLink(url) && QUrl(url).isValid(); }
    Q_INVOKABLE bool attachLink(const QString &text);
    Q_INVOKABLE bool attachFolder(const QString &path);
    Q_INVOKABLE void openAttachmentFolderPicker();
    // A picture is on the clipboard; with `alone`, and no words with it (so Ctrl+V means the picture).
    Q_INVOKABLE bool canPasteImage(bool alone = false) const;
    Q_INVOKABLE bool pasteImage();
    Q_INVOKABLE void removeAttachment(const QString &id);
    Q_INVOKABLE void retryAttachment(const QString &id);
    // Opens a photo or a file from a message: this computer's copy if it has one, else the gateway's,
    // downloaded first, in the app that opens its kind.
    Q_INVOKABLE void openAttachment(const QString &path, const QString &local, const QString &name);

    // Sessions: read the list again, search it (and what was said), and open a chat from it.
    Q_INVOKABLE void loadSessions();
    Q_INVOKABLE void searchSessions(const QString &query);
    Q_INVOKABLE bool openChat(const QString &profile, const QString &id);
    // A chat's menu › Files or Changes ("files"/"review"): that chat's folder in the workspace, Back to the chat.
    Q_INVOKABLE bool openChatFiles(const QString &profile, const QString &id, const QString &mode);
    Q_INVOKABLE void closeChatWorkspace();
    // A bot's menu › Watch Browser…: its newest browser in the shared-browser pane.
    Q_INVOKABLE bool watchBrowser(const QString &profile);
    Q_INVOKABLE void closeBrowserWatch();
    // Bot Screen: watch and control the whole computer a bot works on.
    Q_INVOKABLE bool openScreen(const QString &profile);
    // A bot's menu › Terminal… (or Settings › Terminal): a shell on the gateway's computer.
    Q_INVOKABLE bool openTerminal(const QString &profile);
    Q_INVOKABLE bool openBotChat();
    // A bot's own chat: the one it has, or a new one made for it (hidden from Sessions, as HQ makes it).
    Q_INVOKABLE bool openBot(const QString &profile);
    // Pin a bot (a tile at the top, filed under Pinned) or hide it from the list; it keeps working either way.
    Q_INVOKABLE void setBotPinned(const QString &profile, bool pinned);
    Q_INVOKABLE void setBotHidden(const QString &profile, bool hidden);
    // Edit Bot (HQ's spec 1x-settings §6): {profile, name, title, description}.
    Q_INVOKABLE QVariantMap botDetails(const QString &profile) const;
    // Saves what changed: the title in the bot's meta, the description beside it.
    Q_INVOKABLE void editBot(const QString &profile, const QString &title, const QString &description);
    // New Bot (§8): {slug, valid, taken, name} for what's typed so far.
    Q_INVOKABLE QVariantMap newBotCheck(const QString &name, const QString &title) const;
    // Makes the bot, gives it its meta, opens its chat and has it say hello when a model is ready for it.
    Q_INVOKABLE void createBot(const QString &name, const QString &title, const QString &description);
    // Reads the gateway's Hermes version for Settings.
    Q_INVOKABLE void loadVersion();
    BotModel *bots() { return &m_botModel; }
    PromptLibrary *promptLibrary() { return &m_promptLibrary; }
    GroupRooms *groups() { return &m_groups; }
    JobsPage *jobs() { return &m_jobs; }
    BriefsPage *briefs() { return &m_briefs; }
    GBrainPage *gbrain() { return &m_gbrain; }
    OwnBots *ownBots() { return &m_ownBots; }
    bool usingOwnBots() const { return OwnBots::isOwn(m_config); }
    // Starts Bots on this computer, saves them as the gateway "This computer" and moves the chat there.
    Q_INVOKABLE void runOwnBots();
    DeviceAccessPage *deviceAccess() { return &m_deviceAccess; }
    QVariantList pipeline() const { return m_pipeline; }
    KanbanPage *kanban() { return &m_kanban; }
    TasksPage *tasks() { return &m_tasks; }
    TilesPage *tiles() { return &m_tiles; }
    GatewaySync *gatewaySync() { return &m_sync; }
    ArtifactsPage *artifacts() { return &m_artifacts; }
    ProjectList *projects() { return &m_projects; }
    CapabilitiesPage *capabilities() { return &m_capabilities; }
    MarketplacePage *marketplace() { return &m_marketplace; }
    ConnectAppsPage *connectApps() { return &m_connectApps; }
    BrowserPage *browser() { return &m_browser; }
    BrowserWatchPage *browserWatch() { return &m_browserWatch; }
    ScreenPage *screen() { return &m_screen; }
    MemoRecorder *memo() { return &m_memo; }
    MemoPlayer *memoPlayer() { return &m_memoPlayer; }
    // Tests: what records, and where memos are kept.
    void setMemoEngine(Memo::Engine *engine);
    void setMemoDirectory(const QString &dir);
    TerminalPage *terminal() { return &m_terminal; }
    SettingsPage *settings() { return &m_settings; }
    QString hermesVersion() const { return m_hermesVersion; }
    DiagnosticsPage *diagnostics() { return &m_diagnostics; }
    StatusPage *gatewayStatus() { return &m_status; }
    UsagePage *usage() { return &m_usage; }
    SpawnTreePage *spawnTree() { return &m_spawn; }
    SlashMenu *slash() { return &m_slash; }
    WebhooksPage *webhooks() { return &m_webhooks; }
    ProfilesPage *profilesPage() { return &m_profilesPage; }
    UpdateSheet *updateSheet() { return &m_updateSheet; }
    ProvidersPage *providersPage() { return &m_providersPage; }
    DelegationPage *delegationPage() { return &m_delegation; }
    PasswordsPage *passwordsPage() { return &m_passwords; }
    // Update Hermes on the gateway in use: the sheet checks first and asks before anything changes.
    Q_INVOKABLE void openUpdate() {
        m_updateSheet.setNames(m_botNames);
        m_updateSheet.openFor(m_config.name.isEmpty() ? tr("your gateway") : m_config.name);
    }
    MessagingPage *messaging() { return &m_messaging; }
    VoicePage *voiceSettings() { return &m_voicePage; }
    PalettePage *palette() { return &m_palette; }
    StarMapPage *starMap() { return &m_starMap; }
    ImportPage *importer() { return &m_import; }
    WorkspacePage *workspace() { return &m_workspace; }
    // What Ctrl+K can find right now.
    QList<Palette::Entry> paletteEntries() const;
    // The Diagnostics page's sections as they stand (HQ's spec 3x-diagnostics §2).
    QList<Diagnostics::Section> diagnosticsSections() const;
    bool botWriting() const { return m_botWriting; }
    QString botProfile() const { return m_profile; }
    // A thread under a message: its menu's Reply in thread marks the next send, which starts it; a queued
    // message can go to one at once. threadsAt lists the threads hanging under a message, for drawing:
    // [{key, name, user, reply, streaming, folded, count}].
    Q_INVOKABLE bool canThread(int key) const;
    Q_INVOKABLE bool replyInThread(int key);
    Q_INVOKABLE void cancelThread();
    Q_INVOKABLE bool sendQueuedInThread(const QString &id);
    Q_INVOKABLE QVariantList threadsAt(int key) const;
    Q_INVOKABLE bool openThread(const QString &key);
    int threadsVersion() const { return m_threadsVersion; }
    QString threadAnchor() const;
    QString botHead() const;
    // A new chat with the bot, apart from its own: it's listed once its first message goes.
    Q_INVOKABLE bool newChat();
    // A typed /command, run on the gateway (HQ's spec 1x-menus §8, 3x-composer §8): its answer is a row in the chat,
    // and a command that hands back a message (a skill) sends it as any message goes.
    void runSlash(const QString &command, bool shown = true);
    // A new chat in the project the list shows (its folder), with this bot, or the bot in use when none is named; in
    // Home, one in no project.
    Q_INVOKABLE bool newChatHere(const QString &profile = {});
    Q_INVOKABLE bool canStartHere() const;
    // A chat's row: pinned first, named, marked unread, archived or deleted, here at once and on the gateway.
    Q_INVOKABLE void setSessionPinned(const QString &profile, const QString &id, bool pinned);
    // A tab in the strip: its chat opened (empty for the bot's own), kept in the strip (Open in New Tab, from any
    // chat's menu, which opens its bot's chat view), or taken out of it when it is quiet.
    Q_INVOKABLE bool openChatTab(const QString &id);
    Q_INVOKABLE bool openInNewTab(const QString &profile, const QString &id);
    Q_INVOKABLE void removeChatTab(const QString &id);
    // Ctrl+Tab and Ctrl+Shift+Tab: the next or previous tab, the bot's own chat included, round the strip.
    Q_INVOKABLE bool nextChatTab(int step);
    // All N: every chat of this bot on the Chats side.
    Q_INVOKABLE void showBotChats();
    Q_INVOKABLE void toggleSidebarSection(const QString &section);
    Q_INVOKABLE void pinPlace(const QString &place, bool pinned);
    // Up (-1) or down (+1) among the pins.
    Q_INVOKABLE void movePin(const QString &place, int by);
    static QStringList railPlaces();
    // More › Color: a chat's swatch (HQ's 0 to 11; -1 for No Color), kept here and in HQ's sessions document.
    Q_INVOKABLE void setSessionColor(const QString &profile, const QString &id, int color);
    Q_INVOKABLE QStringList chatColorNames() const;
    // A sheet's rows as shown: filtered by every word, sorted by a column (sheets.h).
    Q_INVOKABLE QVariantList sheetRows(const QVariantMap &sheet, const QString &filter, int sort, bool descending) const;
    Q_INVOKABLE QString chatColorCss(int index) const;
    Q_INVOKABLE void setSessionUnread(const QString &profile, const QString &id, bool unread);
    Q_INVOKABLE void renameSession(const QString &profile, const QString &id, const QString &title);
    Q_INVOKABLE void setSessionArchived(const QString &profile, const QString &id, bool archived);
    Q_INVOKABLE void deleteSession(const QString &profile, const QString &id);
    // Group By Project caps each group at five chats with "Show N more"; this opens one group, and Show Less closes it.
    Q_INVOKABLE void showMoreInGroup(const QString &group);
    Q_INVOKABLE void showLessInGroup(const QString &group);
    // Branch in New Chat: a new chat holding this one up to the message, opened.
    Q_INVOKABLE bool canBranch(int key) const;
    Q_INVOKABLE bool branchFrom(int key);
    bool showArchived() const { return m_showArchived; }
    void setShowArchived(bool show);
    bool groupByProject() const { return m_chatsGroup == u"project"; }
    QString chatsGroup() const { return m_chatsGroup; }
    void setChatsGroup(const QString &group);
    QString chatsSort() const { return chatsManual() ? QStringLiteral("manual") : m_chatsSort; }
    void setChatsSort(const QString &sort);
    QStringList sidebarFolded() const { return m_sidebarFolded; }
    QStringList railPins() const { return m_railPins; }
    bool chatsManual() const;
    void setChatsManual(bool manual);
    void setGroupByProject(bool group);
    QString sessionBotFilter() const { return m_sessionBotFilter; }
    void setSessionBotFilter(const QString &profile);
    SessionModel *sessions() { return &m_sessionModel; }
    bool sessionsLoading() const { return m_sessionsLoading; }
    QString sessionsError() const { return m_sessionsError; }
    QString sessionQuery() const { return m_sessionQuery; }
    QString chatTitle() const;
    bool onBotChat() const { return m_storedId.isEmpty() || m_storedId == m_botChatId; }
    ChatTabModel *chatTabs() { return &m_chatTabs; }
    WindowTabModel *windowTabs() { return &m_windowTabModel; }
    bool inspectorOpen() const { return m_inspectorOpen; }
    void setInspectorOpen(bool open);
    QString inspectorTab() const { return m_inspectorTab; }
    void setInspectorTab(const QString &tab);
    // What the inspector shows for the chat on show: {working, activity, tools: [{title, running, failed, key}],
    // files: [{name, path, key}], links: [{url, host, key}], chats: [{id, title, when, unread, pinned}]} (this bot's other
    // chats, newest first). `key` is the message's, to scroll to it.
    Q_INVOKABLE QVariantMap chatDetails() const;
    Q_INVOKABLE bool openWindowTab(const QString &key);
    // "one", "others" (all but this and the pinned), "right" (after this, but the pinned), "inactive" (all but the
    // one on show and the pinned) or "all" (every unpinned tab).
    Q_INVOKABLE void closeWindowTab(const QString &key, const QString &mode = QStringLiteral("one"));
    Q_INVOKABLE void pinWindowTab(const QString &key, bool pinned);
    // Left (-1) or right (+1), within pinned or not, bots or chats.
    Q_INVOKABLE void moveWindowTab(const QString &key, int by);
    Q_INVOKABLE bool goBack();
    Q_INVOKABLE bool goForward();
    // How wide the strip is: past the tabs that fit, the quiet tab used longest ago goes.
    Q_INVOKABLE void setWindowTabRoom(double width);
    bool chatTabsOn() const { return m_chatTabsOn; }
    void setChatTabsOn(bool on);
    QString chatId() const { return m_storedId; }
    // A picture from the gateway (GET /api/fs/download), at most 32 MB, for the chat's images.
    void fetchMedia(const QString &path, std::function<void(const QByteArray &data, const QString &error)> done);
    // Where prepared copies are kept until sent, and downloads before they open. For tests.
    void setAttachmentDirectory(const QString &path) { m_attachDir = path; }
    // Find in the chat: every match, oldest first, as {row, piece, start, length}. `piece` is the index of
    // the reply's part it's in, or -1 for a message drawn whole; `start` is a position in its drawn text.
    Q_INVOKABLE QVariantList find(const QString &query) const;
    // Lays the find's colours over a message's document (a TextEdit's textDocument); `current` is where the
    // current match starts in it, or -1.
    Q_INVOKABLE void highlightFind(QObject *textDocument, const QString &query, int current, const QColor &match,
                                   const QColor &currentMatch) const;
    // Ends the reply in progress: sealed here now, and stopped on the gateway.
    Q_INVOKABLE bool stop();
    // For tests: how long a message sent right after Stop waits for the stopped turn to end.
    void setSettleTimeout(int milliseconds) { m_settleTimer.setInterval(milliseconds); }
    // For tests: how often a chat's background processes are read.
    void setProcessPollInterval(int milliseconds) { m_processTimer.setInterval(milliseconds); }
    Q_INVOKABLE bool approve(int number) { return answer(number, QStringLiteral("once")); }
    Q_INVOKABLE bool deny(int number) { return answer(number, QStringLiteral("deny")); }
    Q_INVOKABLE bool approveForChat(int number) { return answer(number, QStringLiteral("session")); }
    Q_INVOKABLE bool approveAlways(int number) { return answer(number, QStringLiteral("always")); }
    // The approval that has waited longest, as the keyboard answers it.
    Q_INVOKABLE bool approveOldest() { return m_approvals.count() > 0 && approve(m_approvals.items().first().number); }
    Q_INVOKABLE bool denyOldest() { return m_approvals.count() > 0 && deny(m_approvals.items().first().number); }
    // A prompt for a value (sudo, secret, vault.unlock_prompt, vault.code): what was typed, or "" to
    // decline. False, with the prompt kept, when the gateway that asked isn't connected.
    Q_INVOKABLE bool answerPrompt(int number, const QString &value);
    // vault.save_login: the login to save and sign in with.
    Q_INVOKABLE bool saveLogin(int number, const QString &identifier, const QString &password);
    // A clarify's answers, one per question in order: a string, or null for one left unanswered. Each
    // goes up with clarify.lock, and the last lock settles the question.
    Q_INVOKABLE bool answerQuestions(int number, const QVariantList &answers);
    // Skips all of a clarify's questions.
    Q_INVOKABLE bool skipQuestions(int number);
    Q_INVOKABLE void reconnect();
    // Tries an unreachable gateway now, as Try Again, a return to the window or the network coming
    // back do. At most once a second, so a flapping network can't spin it.
    Q_INVOKABLE void retryNow();
    // Reads the page of stored messages before the oldest one shown, and puts it above (spec 03, §5).
    Q_INVOKABLE void loadOlder();
    // Moves the chat to another saved gateway: the one in use is left, and the new one is remembered
    // as the one to open with. False for a name that isn't saved.
    Q_INVOKABLE bool use(const QString &name);
    // Reads the saved gateways again, as after `lookout add-gateway` or `remove-gateway`. If the one in
    // use is gone, the chat moves to the first that's left.
    void reloadGateways();
    // Where the saved gateways are, so a switch is remembered. Off until set; main.cpp sets it.
    void setGatewaysPath(const QString &path);
    // Keeps every other saved gateway connected too, for its approvals. Off until set; main.cpp sets it.
    void setWatchOthers(bool watch);
    // Whether you're looking at the window. While you aren't, a finished reply or a failed turn comes as
    // a notification too; once you are, those notifications go. On until main.cpp says otherwise.
    void setAttentive(bool attentive);
    // Where the bar widget reads what waits and what's connected, kept current while Lookout runs and
    // removed when it stops. Off until set; main.cpp sets it.
    void setBarPath(const QString &path);
    // {"running", "waiting", "gateways", "connected"}: what the bar widget shows.
    QJsonObject barState() const;

    // A request from the control socket: open, approve, deny or status.
    QJsonObject control(const QJsonObject &request);

    static QString configPath();
    static QList<GatewayConfig> readGateways(const QString &path, QString *error = nullptr);
    static bool writeGateways(const QString &path, const QList<GatewayConfig> &gateways, QString *error = nullptr);

    // Where the last transcript of each chat is kept, so it paints before the gateway answers.
    static QString cachePath();
    // For tests, which bring their own file.
    void setCachePath(const QString &path);
    // Where Lookout's own settings are (settings.json beside gateways.json). Off until set; main.cpp sets it.
    static QString settingsPath();
    void setSettingsPath(const QString &path);
    // For tests: how long /compress waits before saying the gateway didn't answer.
    void setCompressTimeout(int ms) { m_compressTimeoutMs = ms; }

signals:
    void toolLookChanged();
    void liveStepChanged();
    void chatTabsOnChanged();
    void sidebarFoldedChanged();
    void inspectorChanged();
    void railPinsChanged();
    // All N asks the window to show the Chats side.
    void botChatsAsked();
    void pipelineChanged();
    void statusChanged();
    void presenceChanged();
    void gatewayChanged();
    // A command's words for the message field, to finish and send.
    void prefill(const QString &text);
    void prefillConnectApps(const QString &text);
    void gatewaysChanged();
    void retryChanged();
    void olderChanged();
    void botChanged();
    void sessionsChanged();
    void chatChanged();
    void threadsChanged();
    void busyChanged();
    void readyChanged();
    void chatViewOnlyChanged();
    void versionChanged();
    void botWritingChanged();
    // An Edit Bot save or a New Bot landed, or didn't: the form closes on the first and stays on the second.
    void botSaved(const QString &profile);
    void botWriteFailed(const QString &title, const QString &reason);
    void openRequested();
    // An answer to a prompt couldn't be sent; its card is back, as it was.
    void promptFailed(int number);
    void askingChanged();
    void sendModeChanged();
    void canSteerChanged();
    // A word for under the composer, gone after a moment: a correction that couldn't join the reply.
    void notice(const QString &text);
    void readRepliesAloudChanged();
    void wordFixesChanged();
    void liveWordsChanged();
    // Dictated words, for the message field where the cursor is.
    void dictated(const QString &text);
    void voiceConfigChanged();
    void modelChanged();
    void modelsChanged();
    void modelPricesChanged();
    void usageChanged();
    void favoriteModelsChanged();
    // The gateway wants a yes before switching to this model, with its words for why.
    void modelNeedsConfirming(const QString &id, const QString &provider, const QString &message);
    // /resume with no words asks for the chats list.
    void chatListRequested();

private:
    bool answer(int number, const QString &choice);
    void interrupt();
    // `key`: the message's own, to take its stored row id from the answer. `extra`: more params, as a
    // rewind's truncate_before_row_id.
    void submit(const QString &text, bool queued, bool autoNote, int key = 0, const QJsonObject &extra = {});
    // A rewind, an edit or Regenerate: the user message at `row` and all after it go, and `text` runs
    // again from there, truncating the stored chat before that message's row.
    bool rewindFrom(int row, const QString &text);
    // A message going out now: its bubble, then prompt.submit, or held while a stopped turn ends.
    // `shown` is the bubble's words when they aren't the message itself, as for a skill run by its command.
    void deliver(const QString &text, bool autoNote, bool queued, const QString &shown = {});
    void sendFromCommand(const QString &message, const QString &display);
    // The queue's oldest message goes, if nothing holds the queue back.
    void drainHead();
    void drainSoon();
    // Puts words into the running reply (session.redirect), from the composer or from a queued row.
    void steer(const QString &text, const QString &queueId);
    void steerFallback(int serial);
    void steerTaken(int serial, bool nextTurn);
    void steerFailed(int serial);
    void endSteer();
    void unsealSteer();
    void readSettings();
    void writeSettings();
    // Records the chat that's open on this gateway, or forgets it for the bot's own chat.
    void rememberChat();
    void settleStopped();
    void settleInterrupted(const QString &text, const QString &status);
    void sendHeldQueued();
    // Seals the reply in progress and gives its row, or -1 if there was none or it was empty.
    int sealReply();
    void paintCache();
    void saveCache();
    void seedBrowserPreviews();
    void onReady();
    void readHistory();
    // Leaves the gateway in use: the socket, its chat, its approvals and any turn in flight.
    void leaveGateway();
    void forgetTurn();
    void onEvent(const QString &type, const QString &sessionId, const QJsonObject &payload);
    void watchProcesses();
    void pollProcesses();
    void onNotificationShow(const QJsonObject &payload);
    void onNotificationClear(const QJsonObject &payload);
    // The reply in progress, started if the turn hasn't drawn one yet: its steps go on it.
    int liveRow();
    void onStep(const QString &type, const QJsonObject &payload);
    // A thought still running ends when the reply's words or a tool call start.
    void endThought(int row);
    // The gateway's display settings that change what the chat draws (spec 1x-activity, §2.3).
    void readDisplayConfig();
    void onServerRequest(const QString &gateway, const QJsonValue &id, const QString &method, const QJsonObject &params);
    void addApproval(const QString &gateway, const QJsonValue &serverRequestId, const QJsonObject &params);
    void addPrompt(const QString &gateway, const QJsonValue &id, const QString &method, const QJsonObject &params);
    // A resume's or probe's open_requests: the gateway's word on which requests of the chat still wait.
    // Those listed are shown (again), and prompts of that chat it no longer lists were answered elsewhere.
    void applyOpenRequests(const QString &gateway, const QString &sessionId, const QJsonObject &result);
    // Asks the gateway which requests still wait, a moment after the chat moved on: another client may
    // have answered one, and no event says so (spec 1x, §3.5).
    void scheduleProbe(const QString &gateway, const QString &type, const QJsonObject &payload);
    void probe(const QString &gateway);
    void lockAnswers(int number, QList<QPair<QString, QJsonValue>> locks, bool filledRemaining);
    // Settles a prompt that is on its way: gone once sent, back on its card if it couldn't be.
    void promptSent(int number, bool sent);
    QString sessionFor(const QString &gateway) const;
    // What was answered, by gateway and request id, with the socket the answer went out on. A list the
    // gateway built before it read the answer can still name the request; on that socket it's ignored,
    // and on a later one the answer never arrived, so the request shows again (spec 1x, §2.3).
    void noteAnswered(const QString &gateway, const QJsonValue &id);
    bool answeredHere(const QString &gateway, const QJsonValue &id);
    void setBusy(bool busy);
    void syncPending(const QString &gateway);
    void onApprovalEvent(const QString &gateway, const QString &type, const QJsonObject &payload);
    void forgetServerRequests(const QString &gateway);
    GatewayClient *clientFor(const QString &gateway);
    QString profileFor(const QString &gateway) const;
    void syncWatches();

    SecretStore *m_secrets;
    Notifier *m_notifier;
    GatewayClient m_client;
    MessageModel m_messages;
    ApprovalModel m_approvals;
    PromptModel m_prompts;
    QHash<QString, QTimer *> m_probeTimers;
    QSet<QString> m_probing;
    QHash<QString, int> m_answered;
    QElapsedTimer m_thinking; // since the reasoning in progress began
    bool m_attentive = true;
    QString m_barPath;
    QTimer m_barTimer;
    void writeBar();
    GatewayConfig m_config;
    QString m_missing; // "no-gateway" or "no-password" before the client starts
    QString m_cachePath; // empty until someone asks for a transcript on disk
    QString m_gatewaysPath; // empty until someone asks for switches to be remembered
    QList<GatewayConfig> m_saved; // what m_gatewaysPath holds
    bool m_watchOthers = false;
    QList<GatewayWatch *> m_watches;
    QString m_profile = QStringLiteral("default");
    QString m_sessionId;
    QString m_storedId; // the chat's durable id, for its stored history
    bool m_historyRead = false;
    QJsonArray m_rows;          // the stored rows the chat's history came from, oldest first
    int m_historyEntries = 0;   // how many of the chat's messages, from the top, those rows make
    int m_liveRows = 0;         // rows the gateway has stored since, from turns in this window
    bool m_hasOlder = false;
    bool m_loadingOlder = false;
    QString m_botName;
    bool m_busy = false;
    // Chat tabs: each bot's strip order, the chats left while they answered (by their runtime id), and the chats
    // whose reply landed while away ("profile\nid").
    struct Away {
        QString profile, id;
        bool working = true;
    };
    ChatTabModel m_chatTabs;
    WindowTabModel m_windowTabModel;
    bool m_inspectorOpen = false;
    QString m_inspectorTab = QStringLiteral("activity");
    QList<WindowTabs::Tab> m_windowTabs;
    WindowTabs::History m_tabHistory;
    QString m_windowRoute;      // the chat on show, as a tab key
    double m_windowTabRoom = 0;
    QJsonObject m_windowTabsSaved; // by gateway
    void paintWindowTabs();
    bool openRoute(const QString &key);
    QHash<QString, ChatTabs::Order> m_tabOrders;
    QHash<QString, Away> m_away;
    QSet<QString> m_tabUnread;
    bool m_chatTabsOn = true;
    void paintChatTabs();
    QStringList chatStatusOrder() const;
    QString chatStatusWords(const Sessions::Row &row) const;
    void leaveWhileBusy();
    // A stop was asked for: this turn's frames are dropped until it ends (HQ's spec 04, §5.1).
    bool m_interrupted = false;
    // The gateway was still starting the agent, so the stop has to be asked for again.
    bool m_stopPending = false;
    // The row the stop sealed, where the stopped turn's last words go.
    int m_stoppedRow = -1;
    // A message sent while the stopped turn was still ending, waiting to go out, and its row.
    QString m_held;
    int m_heldRow = -1;
    // The held message went out queued, before the stopped turn ended.
    bool m_heldQueued = false;
    // How long a held message waits for the stopped turn to end (spec 04, §5.4: 6 seconds).
    QTimer m_settleTimer;
    // A message went out and its turn has not started yet, so a running:false is from before it.
    bool m_awaitingStart = false;
    QElapsedTimer m_armed;
    QElapsedTimer m_lastForcedDial;
    bool m_networkDown = false;
    int m_nextNumber = 1;

    QueueModel m_queue;
    ReadAloud m_reader;
    bool m_readReplies = false;       // the choice made here
    bool m_readRepliesChosen = false; // switched at least once
    bool m_gatewayAutoTts = false;    // the gateway's voice.auto_tts, as last read
    bool m_sttOn = true;
    QString m_voiceInstall;           // this computer's warm-up lease name
    QString m_readLease;              // the gateway and bot whose voice is held warm, or empty
    int m_readAfterMemo = 0;          // a reply that finished while a memo recorded
    Dictation m_dictation;
    TalkDock m_talk;
    GatewayWords m_words;
    SpeechModel m_speech;
    LocalWords m_local;
    WordsListener *m_listener = &m_words;
    QString m_wordsSource = QStringLiteral("computer");
    bool m_liveWordsOn = true;
    Faces m_faces;
    bool m_showToolSteps = true;
    QString m_toolStyle = QStringLiteral("line");
    bool m_keepToolSteps = true;
    QVariantMap m_liveStep;
    void applyToolLook();
    void updateLiveStep();
    bool m_wordsOffered = false;
    // What Live Words heard for a take, by its file: done, and the words (empty: transcribe the file).
    struct Heard {
        bool done = false;
        QString words;
        QList<std::function<void(const QString &)>> waiting;
    };
    QHash<QString, Heard> m_heard;
    std::function<void(const QString &, std::function<void(const QString &, const QString &)>)> m_transcribeDictation;
    bool canListen() const { return m_liveWordsOn && (wordsHere() || (m_wordsOffered && !m_words.refusedRecently())); }
    void listenFor(const QString &path);
    // Calls `then` with the take's heard words (empty when there are none), at once or when the stream ends.
    void whenHeard(const QString &path, std::function<void(const QString &)> then);
    bool m_talkInterrupted = false; // the next prompt follows a barge-in
    QJsonObject m_talkExtra;
    QList<Tidy::WordFix> m_wordFixes;
    // Tells the add-on, once a gateway, that this app draws shopping cards (PUT shopping/cards).
    void tellAddOnAboutCards();
    QSet<QString> m_cardsTold;
    std::function<void(const QUrl &)> m_openUrl = [](const QUrl &url) { QDesktopServices::openUrl(url); };
    void transcribeTalkTake(const QByteArray &wav, std::function<void(const QString &, const QString &, const QString &)> done);        // rides the next prompt: a spoken request's surface and voice_context
    LiveTalk m_live;
    QString m_voiceEngine;
    QString m_gatewayVoiceMode = QStringLiteral("standard");
    QVariantMap m_liveVoice;
    QElapsedTimer m_liveChecked;
    QString m_liveCheckedFor;
    QString m_grokChat; // the chat a Grok Live conversation runs in
    void startStandardTalk(const QJsonObject &config, const QString &note = {});
    void startLiveTalk(const QString &engine, const QJsonObject &config);
    QVariantMap liveStatus(const QString &engine, int status, const QByteArray &body) const;
    QString liveStatusPath(const QString &engine) const;
    QJsonArray spokenSeed() const;
    void feedTalkReply(int row, bool pending);
    Memo::Engine *m_dictationEngine = nullptr;
    void voiceLease(const QString &kind, const QString &name, bool active);
    void readReplyIfAsked(int key);
    void holdReadLease();
    QString m_settingsPath;
    bool m_readingSettings = false;
    QString m_sendMode = QStringLiteral("auto");
    // The chat that was open on each gateway, {profile, stored id}, so a restart comes back to it.
    QHash<QString, QStringList> m_rememberedChats;
    // Chats that have had Auto's whole guidance once; after that, its tag is enough.
    QStringList m_autoNoted;
    // The gateway said it can't redirect a running turn (4010, -32601), or can't steer one.
    bool m_redirectUnsupported = false;
    bool m_steerUnsupported = false;
    // A correction on its way into the running reply: its bubble, the reply it sealed, and the queued row
    // it came from, if any.
    struct Steer {
        int serial = 0;
        bool active = false;
        int row = -1;
        int sealedRow = -1;
        bool wasStreaming = false;
        QString queueId;
        QString text;
    } m_steer;
    // What the reply sealed by the last correction already showed, so its message.complete, which repeats
    // the whole turn, only adds what came after.
    QString m_steerSealedText;
    bool m_heldAuto = false;
    int m_heldKey = 0;
    // A rewind changed which rows the gateway keeps: the transcript is read again once its turn ends.
    bool m_resyncAfterTurn = false;
    // The gateway has no message.react (-32601): reactions aren't offered on it.
    bool m_reactionsMissing = false;
    // The model, and a switch of it on its way (its session.info echoes are ignored meanwhile).
    void applyInfo(const QJsonObject &info);
    void maybeUnlockInboxChat();
    void setModelState(const QString &model, const QString &provider);
    // Reads the session's revision and execution generation out of a reply that carries them.
    void adoptFences(const QJsonObject &from);
    // The open chat's live fences from the gateway's snapshot route; false when it has none (an older
    // Hermes), which leaves the ones session.resume gave.
    void readFences(const std::function<void(bool)> &then);
    // A model pick, as HQ takes it now: session.mutate, fenced and retry-idempotent (spec 03).
    void mutateModel(const QJsonObject &payload, const QString &id, const QString &provider, const QString &label,
                     const QString &beforeModel, const QString &beforeProvider, int attempt);
    void modelCall(const QString &key, const QString &value, std::function<void(const QJsonObject &, const QJsonObject &)> then,
                   bool confirmed = false);
    QString m_model;
    QString m_modelProvider;
    QString m_reasoning;
    bool m_fast = false;
    bool m_switching = false;
    // A chat opened from a running Cron Inbox item stays view-only until it finishes (Hermes v0.23.6).
    bool m_inboxRunningChat = false;
    bool m_inboxResumeIdle = false;
    QString m_inboxLockId;
    // The session's fences, as the gateway last told us: a model pick is fenced at its revision, so a
    // pick made against a stale one is refused rather than applied to the wrong state.
    int m_revision = 0;
    int m_generation = 0;
    // The one-time token an expensive model's confirmation hands back, spent on the next pick of it.
    QString m_confirmToken;
    // The pick that token answers for, so a later pick of another model never spends it.
    QString m_confirmTarget;
    QVariantList m_catalog;
    // The full model.options providers, signed-in or not, with pricing, plan and usage metadata.
    QVariantList m_catalogRaw;
    bool m_modelsLoading = false;
    QString m_modelsError;
    QElapsedTimer m_catalogRead;
    QStringList m_favorites;
    // Model Prices: the reduced models.dev catalog, where it came from, and the page's state.
    QJsonObject m_modelsDevCosts;
    QDateTime m_modelsDevAt;
    bool m_modelsDevBusy = false;
    bool m_modelsDevFailed = false;
    bool m_priceSheetOpen = false;
    bool m_pricesAskedAgain = false;
    int m_modelPricesRevision = 0;
    QUrl m_modelsDevUrl = QUrl(QStringLiteral("https://models.dev/api.json"));
    QString m_modelsDevCachePath;
    QNetworkAccessManager *m_priceNetwork = nullptr;
    void readModelsDevCache();
    void loadModelsDev();
    void storeModelsDevCache();
    void modelsDevLoaded(const QJsonObject &costs);
    void noteModelPricesChanged();
    // Usage & Limits: the chat's usage ticks, the plan reads and the balances.
    void mergeUsagePayload(const QJsonObject &payload);
    void readUsageChat();
    void readContextEstimate();
    void readUsageBalances();
    void noteUsageChanged();
    UsageLimits::SessionUsage m_chatUsage;
    UsageLimits::SessionUsage m_contextEstimate;
    bool m_hasContextEstimate = false;
    UsageLimits::BalanceRead m_reportRead;
    UsageLimits::BillingRead m_billingRead;
    QStringList m_usageCredits;
    QDateTime m_usageUpdatedAt;
    bool m_usageSheetOpen = false;
    bool m_usageAskedAgain = false;
    int m_usageRevision = 0;
    int m_reportAsked = 0;
    int m_reportHeard = 0;
    int m_billingAsked = 0;
    int m_billingHeard = 0;
    bool m_usageReportBusy = false;
    QString m_usageReportText;
    QString m_usageReportError;

    AttachmentTray m_tray;
    AttachmentFolders m_attachmentFolders;
    QString m_attachDir;

    // Sessions: the bots by profile, the list as last read, and a search's state.
    QHash<QString, QString> m_botNames;
    BotModel m_botModel;
    PromptLibrary m_promptLibrary;
    GroupRooms m_groups{&m_client, &m_botModel};
    JobsPage m_jobs{&m_client};
    BriefsPage m_briefs{&m_client};
    GBrainPage m_gbrain{&m_client};
    OwnBots m_ownBots;
    DeviceAccessPage m_deviceAccess{&m_client};
    KanbanPage m_kanban{&m_client, &m_botModel};
    TasksPage m_tasks{&m_client, &m_botModel};
    TilesPage m_tiles{&m_client, &m_botModel};
    GatewaySync m_sync{&m_client};
    ScreenPage m_screen{&m_client};
    MemoRecorder m_memo;
    MemoPlayer m_memoPlayer{&m_client};
    Memo::QtEngine *m_memoEngine = nullptr;
    QString m_memoDir;
    // Memos sent while a reply runs go once it ends, in order.
    QList<std::pair<MemoRecorder::File, QString>> m_memosWaiting;
    bool sendMemo(const MemoRecorder::File &file, const QString &chat, const QString &typed);
    void stageMemo(const MemoRecorder::File &file, const QString &typed);
    QString memoChat() const;
    ArtifactsPage m_artifacts{&m_client, &m_botModel};
    ProjectList m_projects{&m_client, &m_botModel};
    CapabilitiesPage m_capabilities{&m_client, &m_botModel};
    MarketplacePage m_marketplace;
    ConnectAppsPage m_connectApps{&m_client, &m_botModel};
    BrowserPage m_browser;
    BrowserWatchPage m_browserWatch;
    TerminalPage m_terminal;
    SettingsPage m_settings;
    QString m_hermesVersion;
    DiagnosticsPage m_diagnostics;
    StatusPage m_status;
    UsagePage m_usage;
    SpawnTreePage m_spawn;
    SlashMenu m_slash;
    WebhooksPage m_webhooks;
    ProfilesPage m_profilesPage;
    UpdateSheet m_updateSheet;
    ProvidersPage m_providersPage;
    DelegationPage m_delegation;
    PasswordsPage m_passwords;
    MessagingPage m_messaging;
    VoicePage m_voicePage;
    PalettePage m_palette;
    StarMapPage m_starMap;
    ImportPage m_import;
    WorkspacePage m_workspace;
    Diagnostics::Connections m_connections;
    bool m_botWriting = false;
    QHash<QString, QString> m_botDescriptions;
    QString m_introFor; // a new bot to say hello to once its chat is open
    QList<Threads::Thread> m_threads;
    int m_threadsVersion = 0;
    int m_threadAnchorKey = 0;
    void touchThreads();
    bool startThread(const QString &text, int anchorKey, std::function<void(bool)> done = {});
    // An event of a thread live on this connection; true when it was one.
    bool threadEvent(const QString &type, const QString &sessionId, const QJsonObject &payload);
    void showBots();
    void applyPresence();
    void updatePresenceText();
    QString presenceOwner(const QString &runtimeId) const;
    // profiles.configure with the bot's whole merged meta, as HQ writes it (no compare-and-swap for this key).
    void writeBotMeta(const QString &profile, const QJsonObject &patch, const QString &failed);
    PresencePage m_presence;
    QHash<QString, QString> m_presenceLines;
    QString m_presenceText;
    QString m_botChatId;
    QString m_chatTitle; // the open chat's, as the list or the opener named it
    QList<Sessions::Row> m_sessionRows;
    QList<Sessions::Row> m_archivedRows;
    bool m_showArchived = false;
    void loadArchived();
    // Edits a row in both lists by profile and id; false when it's in neither.
    bool editRow(const QString &profile, const QString &id, const std::function<void(Sessions::Row &)> &change);
    // HQ's fenced write (Hermes 0.22.3 and later): read the chat's revision, then PATCH or DELETE with it and a fresh
    // request id; a gateway without the fence takes the plain write, and a conflict reads again once.
    void sessionWrite(const QByteArray &method, const QString &profile, const QString &id, const QJsonObject &fields,
                      std::function<void(bool ok, const QString &error)> done, bool again = false);
    // Sets up live screen sharing on a Mac: opens the bot's chat, attaches the bundled installer and queues the prompt.
    void requestScreenSetup(const QString &profile, bool resume, std::function<void(const QString &)> done);
    SessionModel m_sessionModel;
    bool m_sessionsLoading = false;
    QString m_sessionsError;
    QString m_sessionQuery;
    QList<QList<Sessions::Row>> m_searchHits;
    int m_searchGeneration = 0;
    int m_openGeneration = 0;
    QTimer m_sessionsSoon; // a read soon after a turn, which may have named or added a chat
    // A chat's background processes, read after turns and while any are known: session key -> process id -> status.
    QTimer m_processTimer;
    QHash<QString, QHash<QString, QString>> m_processStates;
    bool m_processPolling = false;
    int m_processEmpty = 0;
    int m_processGeneration = 0;
    QSet<QString> m_creditSeen; // notification.show ids already raised
    QList<Sessions::Row> projectRows() const;
    bool startChat(const QString &profile, const QString &cwd);
    void showSessions();
    QList<BotModel::Bot> rosterFrom(const QJsonObject &list, QJsonObject *chosen);
    void refreshBots(const QString &renamedFrom = {}, const QString &renamedTo = {});
    // Sets the session list from what is already loaded: projects, sort, pins and kept chats applied.
    void paintSessions();
    // The Chats list's Group By (HQ's date, bot, project, status, and Flat list) and Sort By (updated, created, status;
    // Manual is kept with the chat order), and the sidebar sections folded away.
    QString m_chatsGroup = QStringLiteral("date");
    QString m_chatsSort = QStringLiteral("updated");
    QStringList m_sidebarFolded;
    QStringList m_railPins{"kanban", "jobs", "artifacts"};
    // Coding chats' pull requests (coding.h), by "<profile>\n<id>"; the add-on that answers them may be missing.
    QHash<QString, Coding::PR> m_pullRequests;
    bool m_prUnsupported = false;
    // The gateway's own "sessions" document as last taken, so HQ's parts of it go back as they came.
    QJsonObject m_sessionsSynced;
    // The Bots list's own orders, per gateway: {name: {pin_order, row_order}} (settings.json "bot_orders").
    QJsonObject m_botOrders;
    // Chat colours, per gateway: {name: {key: swatch}} (settings.json "chat_colors"), keyed as HQ keys them.
    QJsonObject m_chatColors;
    // Sort By › Manual, per gateway: {name: {manual, order}} (settings.json "chat_orders").
    QJsonObject m_chatOrders;
    // HQ's "settings" document: each setting HQ shares that Lookout has too, with when it was last set (ms), so the
    // newer of each wins. What Lookout doesn't have goes back as it came. Stamps per gateway (settings.json
    // "settings_stamps").
    // The "library" document is the same, for the big lists: Word Fixes (HQ's saved prompts go back as they came).
    QJsonObject m_settingsSynced[2];
    QJsonObject m_settingsStamps;          // {gateway: stamps} for settings, {gateway + "\x1Flibrary": stamps} for the library
    QJsonObject m_settingsSeen[2];         // each shared setting's value as last seen here
    bool m_adoptingSettings = false;
    QString stampsKey(bool library) const;
    QJsonObject sharedSettings(bool library) const; // {HQ key: {"b"|"n"|"s"|"d": value}}, those set away from their default
    void noteSharedSettings();             // stamps what changed and tells the sync
    QJsonObject settingsDocument(bool library) const;
    void adoptSettings(const QJsonObject &doc, bool library, int merge = 0, const QJsonObject &base = {});
    QStringList chatOrder() const;
    void keepChatOrder(bool manual, const QStringList &order);
    QJsonObject chatColors() const { return m_chatColors.value(m_config.name).toObject(); }
    void setChatColors(const QJsonObject &colors);
    bool m_adoptingBots = false;
    void applyBotOrders();
    void keepBotOrders();
    bool m_adoptingSessions = false;
    qint64 m_prAskedAt = 0;
    QVariantList m_pipeline;
    QSet<QString> m_expandedGroups;
    QString m_sessionBotFilter;
    QString currentChatFolder() const;
    void leaveChat();
    void resumeChat(const QString &stored, int generation);
    QString m_uploadRoot;
    QString m_uploadingId;
    // Side tasks started with /btw and /bg, waiting for btw.complete or background.complete.
    struct SideTask {
        QString kind;    // "btw" or "background"
        QString shown;   // the question or prompt
        QString chatKey; // the chat that asked
        int key = 0;     // its start row
    };
    QHash<QString, SideTask> m_sideTasks;
    struct SideResult {
        QString kind;
        QString title;
        QString body;
        bool open = false;
    };
    QHash<QString, QList<SideResult>> m_sideResults; // results for a chat not open now
    QString sideChatKey() const;
    MessageModel::Message messageFrom(const Transcript::Entry &entry) const;
    void askPullRequests();
    Coding::ChatState chatState(const Sessions::Row &row) const;
    void onSideComplete(const QString &type, const QJsonObject &payload);
    void appendSideResult(const SideResult &result);
    QString m_resumeWords; // /resume <words> waiting for the session list
    QString m_resumePrefix;
    void finishResume();
    void runGatewaySlash(const QString &name, const QString &arg, const QString &command, bool shown);
    void runBranchSlash(const QString &name, const QString &title, bool shown);
    void runCompressSlash(const QString &name, const QString &topic, bool shown);
    void runSideSlash(const QString &name, const QString &kind, const QString &text, bool shown);
    void runQueueSlash(const QString &name, const QString &arg, bool shown);
    QSet<QString> m_compressing;
    int m_compressTimeoutMs = 660000;
    bool m_rootRetried = false;
    QCache<QString, QByteArray> m_media{64 * 1024 * 1024};
    // A message with attachments on its way: each attached in turn, then the prompt.
    struct AttachedSend {
        QList<Attachments::Draft> drafts;
        QString text;
        int key = 0;
        bool queued = false;
        int index = 0;
        QStringList refs;
        QStringList images;
        QStringList cleanup;
    };
    void uploadNext();
    void uploadOne(const QString &id, const QString &root, bool retry);
    void deliverWithAttachments(const QString &text, const QList<Attachments::Draft> &drafts, bool queued);
    void attachStep(std::shared_ptr<AttachedSend> send);
    void attachFailed(std::shared_ptr<AttachedSend> send, const QString &reason);
    void deleteStaging(const QString &folder);
    QString attachDirectory() const;
};
