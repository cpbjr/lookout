// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "diagnostics.h"
#include "backend.h"
#include "gbrain.h"
#include "ownbots.h"
#include "sheets.h"
#include "voicerecord.h"
#include "gptlive.h"
#include "tables.h"

#include "botnames.h"

#include <algorithm>

#include <QClipboard>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QHttpMultiPart>
#include <QMimeData>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLocale>
#include <QQuickTextDocument>
#include <QTextDocument>
#include <QNetworkInformation>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QUrlQuery>
#include <QUuid>
#include <QStandardPaths>

#include "find.h"
#include "modelnames.h"
#include "modelprices.h"
#include "usagelimits.h"
#include "notifier.h"
#include "secretstore.h"
#include "steps.h"
#include "transcript.h"
#include "cron.h"

namespace {
// The newest messages kept for a chat: enough to fill a window in HQ's sizing (spec 03, §7.2.1).
constexpr int CacheMessages = 40;

// A gateway's name, safe to put in a file name.
QString cacheFile(const QString &directory, const QString &gateway, const QString &chat = {}) {
    QString name;
    // The bot's own chat keeps the gateway's name; any other has its id after it.
    for (const QChar character : chat.isEmpty() ? gateway : gateway + QLatin1Char('~') + chat)
        name += character.isLetterOrNumber() || character == QLatin1Char('-') || character == QLatin1Char('_')
                        || character == QLatin1Char('~')
                    ? character : QLatin1Char('-');
    if (name.isEmpty())
        name = QStringLiteral("gateway");
    return directory + QLatin1Char('/') + name + QStringLiteral(".json");
}
} // namespace

// MessageModel

QVariant MessageModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_messages.size())
        return {};
    const Message &message = m_messages.at(index.row());
    switch (role) {
    case KindRole: return message.kind;
    case TextRole: return message.text;
    case StreamingRole: return message.streaming;
    case KeyRole: return message.key;
    case RowIdRole: return message.rowId;
    case ReactionsRole: return Transcript::reactionChips(message.reactions);
    case AttachmentsRole: {
        // Each with where to draw it from: this computer's copy, or the gateway's through the image provider.
        QVariantList out;
        for (const QJsonValue &value : message.attachments) {
            QVariantMap item = value.toObject().toVariantMap();
            const QString local = item.value("local").toString();
            const QString path = item.value("path").toString();
            QString url;
            if (!local.isEmpty() && QFileInfo::exists(local))
                url = QUrl::fromLocalFile(local).toString();
            else if (item.value("kind").toString() == QLatin1String("image") && !path.isEmpty())
                url = QStringLiteral("image://gateway/") + QString::fromLatin1(QUrl::toPercentEncoding(path));
            item.insert("url", url);
            out.append(item);
        }
        return out;
    }
    case MemoRole: {
        // A voice memo you sent: its path, transcript and what was typed with it (spec 1x-voice §4.1).
        if (message.kind != QLatin1String("user"))
            return QVariantMap();
        const auto memo = Memo::parse(message.text);
        if (!memo)
            return QVariantMap();
        return QVariantMap{{"path", memo->path}, {"transcript", memo->transcript}, {"state", memo->state}, {"rest", memo->rest},
                           {"title", memo->recorded ? QObject::tr("Voice Memo") : QFileInfo(memo->path).fileName()}};
    }
    case VoiceChatRole: {
        // A live voice chat's transcript (VoiceRecord): one line that opens on the words.
        if (message.kind != QLatin1String("user"))
            return QVariantMap();
        const auto record = VoiceRecord::parse(message.text);
        if (!record)
            return QVariantMap();
        return QVariantMap{{"title", record->title()}, {"words", record->words}};
    }
    case QuietRole: {
        // A heard turn of a voice chat draws in its record's line, and the bot's NO_REPLY to the record draws nothing.
        if (m_folded.contains(index.row()) || orderEcho(index.row()))
            return true;
        if (message.kind != QLatin1String("assistant") || message.streaming || !VoiceRecord::isSilence(message.text))
            return false;
        for (int i = index.row() - 1; i >= 0; --i) {
            const Message &before = m_messages.at(i);
            if (before.kind == QLatin1String("user"))
                return before.text.startsWith(VoiceRecord::MarkLead);
        }
        return false;
    }
    case SideBodyRole: return message.sideBody;
    case SideOpenRole: return message.sideOpen;
    case SideMarkdownRole: return Transcript::prepareMarkdown(message.sideBody);
    case MarkdownRole:
        if (message.kind == QLatin1String("user") && message.text.startsWith(QLatin1String("[Hermes HQ "))) {
            // A card's answer shows as its few words; the card above says the rest.
            if (const QString words = Shopping::bubbleWords(message.text); !words.isEmpty())
                return words;
            if (const QString words = Travel::bubbleWords(message.text); !words.isEmpty())
                return words;
            if (const QString words = Drafts::bubbleWords(message.text); !words.isEmpty())
                return words;
            if (const QString words = Asks::bubbleWords(message.text); !words.isEmpty())
                return words;
        }
        return message.kind == QLatin1String("assistant") ? Transcript::prepareMarkdown(message.text) : message.text;
    case StepsHiddenRole:
    case StepsShownRole: {
        // Show Steps on a reply whose steps After Reply › Hide cleared, or In Header keeps out; Hide Steps once shown.
        if (message.kind != QLatin1String("assistant") || message.steps.isEmpty())
            return false;
        if (role == StepsShownRole)
            return m_look.style != u"header" && m_shownSteps.contains(message.key);
        bool hidden = false;
        Steps::parts(message.text, drawnSteps(message), message.streaming, lookFor(index.row()), &hidden);
        return hidden;
    }
    case StepsRole: return stepLines(message.key);
    case PartsRole: {
        if (message.steps.isEmpty())
            return QVariantList();
        QVariantList parts = Steps::parts(message.text, drawnSteps(message), message.streaming, lookFor(index.row()));
        std::optional<Shopping::Answers> answers;
        std::optional<Travel::Answers> trips;
        std::optional<QMap<QString, std::pair<Drafts::State, QString>>> drafts;
        std::optional<QMap<QString, Asks::CardState>> asks;
        for (QVariant &part : parts) {
            QVariantMap map = part.toMap();
            if (map.value("kind").toString() != QLatin1String("shopping"))
                continue;
            const QJsonObject args = QJsonObject::fromVariantMap(map.value("args").toMap());
            const QString callId = map.value("callId").toString();
            const QString tool = map.value("tool").toString();
            QVariantMap card;
            if (tool == Asks::Tool) {
                if (!asks)
                    asks = askStates();
                if (const auto a = Asks::parse(args))
                    card = Asks::view(*a, callId, asks->value(callId));
                map.insert("card", card);
                part = map;
                continue;
            }
            if (tool == Drafts::Tool) {
                if (!drafts)
                    drafts = draftStates();
                if (const auto d = Drafts::draft(args)) {
                    const auto state = drafts->value(callId, {Drafts::State::Waiting, {}});
                    card = Drafts::view(*d, callId, state.first, state.second);
                }
                map.insert("card", card);
                part = map;
                continue;
            }
            if (Travel::isTool(tool)) {
                if (!trips)
                    trips = travelAnswers();
                const bool live = !message.streaming && trips->lastUserRow < index.row();
                if (tool == Travel::FlightsTool) {
                    if (const auto shown = Travel::flights(args))
                        card = Travel::flightsView(*shown, callId, *trips, live);
                } else if (const auto shown = Travel::hotels(args)) {
                    card = Travel::hotelsView(*shown, callId, *trips, live);
                }
                map.insert("card", card);
                part = map;
                continue;
            }
            if (!answers)
                answers = shoppingAnswers();
            if (tool == Shopping::ProductsTool) {
                if (const auto shown = Shopping::products(args))
                    card = Shopping::productsView(*shown, callId, *answers, !message.streaming && answers->lastUserRow < index.row());
            } else if (const auto o = Shopping::order(args)) {
                card = Shopping::orderView(*o, callId, *answers);
            }
            map.insert("card", card);
            part = map;
        }
        return parts;
    }
    default: return {};
    }
}

QHash<int, QByteArray> MessageModel::roleNames() const {
    return {{KindRole, "kind"}, {TextRole, "text"}, {StreamingRole, "streaming"}, {MarkdownRole, "markdown"},
            {PartsRole, "parts"}, {KeyRole, "key"}, {RowIdRole, "rowId"}, {ReactionsRole, "reactions"},
            {AttachmentsRole, "attachments"}, {SideBodyRole, "sideBody"}, {SideOpenRole, "sideOpen"},
            {SideMarkdownRole, "sideMarkdown"}, {MemoRole, "memo"},
            {VoiceChatRole, "voiceChat"}, {QuietRole, "quiet"}, {StepsHiddenRole, "stepsHidden"}, {StepsShownRole, "stepsShown"},
            {StepsRole, "stepLines"}};
}

MessageModel::Message MessageModel::keyed(Message message) {
    if (message.key == 0)
        message.key = m_nextKey++;
    return message;
}

VoiceRecord::Row MessageModel::foldRow(const Message &message) {
    VoiceRecord::Row row;
    row.settled = !message.streaming && message.reactions.isEmpty();
    if (message.kind == QLatin1String("user")) {
        row.record = message.text.startsWith(VoiceRecord::MarkLead);
        row.user = !row.record && !Memo::parse(message.text);
        row.text = message.text;
    } else if (message.kind == QLatin1String("assistant")) {
        row.assistant = true;
        // The reply's final words: what came after its last tool, as HQ tags it.
        qsizetype from = 0;
        for (const QJsonValue &step : message.steps)
            if (step.toObject().value("type").toString() == QLatin1String("tool"))
                from = std::max<qsizetype>(from, step.toObject().value("at").toInteger());
        QString text = message.text.mid(from).trimmed();
        if (text.isEmpty())
            text = message.text.trimmed();
        row.text = VoiceRecord::isSilence(text) ? QString() : text;
    }
    return row;
}

QString MessageModel::shoppingMark() const {
    // The answers and the order cards, in order: when this changes, every card is drawn again.
    QString mark;
    for (const Message &m : m_messages) {
        if (m.kind == QLatin1String("user")) {
            mark += m.text.startsWith(QLatin1String("[Hermes HQ ")) ? m.text.section(QLatin1Char('\n'), 0, 0) : QStringLiteral("u");
            continue;
        }
        for (const QJsonValue &step : m.steps)
            if (const QString name = step.toObject().value("name").toString(); Shopping::isTool(name) || Travel::isTool(name) || name == Drafts::Tool || name == Asks::Tool)
                mark += step.toObject().value("id").toString() + QLatin1Char(m.streaming ? '~' : '.');
    }
    return mark;
}

Shopping::Answers MessageModel::shoppingAnswers() const {
    QList<Shopping::Row> rows;
    rows.reserve(m_messages.size());
    for (const Message &m : m_messages) {
        Shopping::Row row;
        row.user = m.kind == QLatin1String("user");
        row.streaming = m.streaming;
        row.text = m.text;
        row.at = m.at;
        if (m.kind == QLatin1String("assistant"))
            for (const QJsonValue &value : m.steps) {
                const QJsonObject step = value.toObject();
                if (Shopping::isTool(step.value("name").toString()) && step.value("status").toString() != QLatin1String("failed"))
                    row.calls << Shopping::Row::Call{step.value("id").toString(), step.value("name").toString(), step.value("args").toObject()};
            }
        rows << row;
    }
    return Shopping::answers(rows);
}

Travel::Answers MessageModel::travelAnswers() const {
    QList<Travel::Row> rows;
    rows.reserve(m_messages.size());
    for (const Message &m : m_messages) {
        Travel::Row row;
        row.user = m.kind == QLatin1String("user");
        row.text = m.text;
        if (m.kind == QLatin1String("assistant"))
            for (const QJsonValue &value : m.steps) {
                const QJsonObject step = value.toObject();
                if (Travel::isTool(step.value("name").toString()) && step.value("status").toString() != QLatin1String("failed"))
                    row.calls << Travel::Row::Call{step.value("id").toString(), step.value("name").toString(), step.value("args").toObject()};
            }
        rows << row;
    }
    return Travel::answers(rows);
}

QMap<QString, std::pair<Drafts::State, QString>> MessageModel::draftStates() const {
    QList<Drafts::Row> rows;
    rows.reserve(m_messages.size());
    for (const Message &m : m_messages) {
        Drafts::Row row;
        row.user = m.kind == QLatin1String("user");
        row.text = m.text;
        row.answerOrCard = row.user && m.text.startsWith(QLatin1String("[Hermes HQ "));
        if (m.kind == QLatin1String("assistant"))
            for (const QJsonValue &value : m.steps) {
                const QJsonObject step = value.toObject();
                if (step.value("name").toString() == Drafts::Tool && step.value("status").toString() != QLatin1String("failed"))
                    row.calls << Drafts::Row::Call{step.value("id").toString(), step.value("args").toObject()};
            }
        if (m.kind == QLatin1String("user") || m.kind == QLatin1String("assistant"))
            rows << row;
    }
    return Drafts::states(rows);
}

QMap<QString, Asks::CardState> MessageModel::askStates() const {
    QList<Asks::Row> rows;
    rows.reserve(m_messages.size());
    for (const Message &m : m_messages) {
        if (m.kind != QLatin1String("user") && m.kind != QLatin1String("assistant"))
            continue;
        Asks::Row row;
        row.user = m.kind == QLatin1String("user");
        row.text = m.text;
        row.normalTurn = row.user && !m.text.startsWith(QLatin1String("[Hermes HQ "));
        if (!row.user)
            for (const QJsonValue &value : m.steps) {
                const QJsonObject step = value.toObject();
                if (step.value("name").toString() == Asks::Tool && step.value("status").toString() != QLatin1String("failed"))
                    row.calls << Asks::Row::Call{step.value("id").toString(), step.value("args").toObject()};
            }
        rows << row;
    }
    return Asks::states(rows);
}

bool MessageModel::orderEcho(int row) const {
    // Pay or Cancel right under its order card, or a draft's answer under its draft: the card's foot is the
    // receipt, so no bubble is drawn.
    if (row <= 0 || row >= m_messages.size() || m_messages.at(row).kind != QLatin1String("user"))
        return false;
    if (const auto answered = Asks::answer(m_messages.at(row).text)) {
        if (m_messages.at(row - 1).kind != QLatin1String("assistant"))
            return false;
        for (const QJsonValue &value : m_messages.at(row - 1).steps) {
            const QJsonObject step = value.toObject();
            if (step.value("name").toString() == Asks::Tool)
                if (const auto a = Asks::parse(step.value("args").toObject()); a && a->id == answered->id)
                    return true;
        }
        return false;
    }
    if (const auto answered = Drafts::answer(m_messages.at(row).text)) {
        if (m_messages.at(row - 1).kind != QLatin1String("assistant"))
            return false;
        for (const QJsonValue &value : m_messages.at(row - 1).steps) {
            const QJsonObject step = value.toObject();
            if (step.value("name").toString() == Drafts::Tool)
                if (const auto d = Drafts::draft(step.value("args").toObject()); d && d->id == answered->id)
                    return true;
        }
        return false;
    }
    const auto answer = Shopping::orderAnswer(m_messages.at(row).text);
    if (!answer || m_messages.at(row - 1).kind != QLatin1String("assistant"))
        return false;
    for (const QJsonValue &value : m_messages.at(row - 1).steps) {
        const QJsonObject step = value.toObject();
        if (step.value("name").toString() == Shopping::OrderTool)
            if (const auto o = Shopping::order(step.value("args").toObject()); o && o->id == answer->id)
                return true;
    }
    return false;
}

void MessageModel::refold() {
    if (const QString mark = shoppingMark(); mark != m_shoppingMark) {
        m_shoppingMark = mark;
        if (!m_messages.isEmpty())
            emit dataChanged(index(0), index(int(m_messages.size()) - 1), {PartsRole, QuietRole});
    }
    QSet<int> folded;
    bool records = false;
    for (const Message &m : std::as_const(m_messages))
        if (m.kind == QLatin1String("user") && m.text.startsWith(VoiceRecord::MarkLead)) {
            records = true;
            break;
        }
    if (records) {
        QList<VoiceRecord::Row> rows;
        rows.reserve(m_messages.size());
        for (const Message &m : std::as_const(m_messages))
            rows << foldRow(m);
        folded = VoiceRecord::foldedRows(rows);
    }
    if (folded == m_folded)
        return;
    const QSet<int> changed = (folded - m_folded) + (m_folded - folded);
    m_folded = folded;
    for (int row : changed)
        if (row < m_messages.size())
            emit dataChanged(index(row), index(row), {QuietRole});
}

void MessageModel::reset(const QList<Message> &messages) {
    beginResetModel();
    m_messages.clear();
    for (const Message &message : messages)
        m_messages.append(keyed(message));
    m_folded.clear();
    endResetModel();
    emit countChanged();
    refold();
}

void MessageModel::append(const Message &message) {
    beginInsertRows({}, int(m_messages.size()), int(m_messages.size()));
    Message stamped = message;
    if (stamped.at <= 0)
        stamped.at = double(QDateTime::currentSecsSinceEpoch()); // said here, now
    m_messages.append(keyed(stamped));
    endInsertRows();
    emit countChanged();
    if (message.kind == QLatin1String("user"))
        refold(); // a voice chat's record folds turns; a card's answer, or any message of yours, changes the cards
}

int MessageModel::rowOfKey(int key) const {
    for (int row = int(m_messages.size()) - 1; row >= 0; --row)
        if (m_messages.at(row).key == key)
            return row;
    return -1;
}

void MessageModel::setRowId(int row, qint64 rowId) {
    if (row < 0 || row >= m_messages.size() || m_messages.at(row).rowId == rowId)
        return;
    m_messages[row].rowId = rowId;
    emit dataChanged(index(row), index(row), {RowIdRole});
}

void MessageModel::setReactions(int row, const QJsonArray &reactions) {
    if (row < 0 || row >= m_messages.size() || m_messages.at(row).reactions == reactions)
        return;
    m_messages[row].reactions = reactions;
    emit dataChanged(index(row), index(row), {ReactionsRole});
    refold();
}

void MessageModel::setSide(int row, const QString &body, bool open) {
    if (row < 0 || row >= m_messages.size() || (m_messages.at(row).sideBody == body && m_messages.at(row).sideOpen == open))
        return;
    m_messages[row].sideBody = body;
    m_messages[row].sideOpen = open;
    emit dataChanged(index(row), index(row), {SideBodyRole, SideOpenRole, SideMarkdownRole});
}

void MessageModel::truncate(int row) {
    if (row < 0 || row >= m_messages.size())
        return;
    beginRemoveRows({}, row, int(m_messages.size()) - 1);
    m_messages.resize(row);
    m_folded.clear();
    endRemoveRows();
    emit countChanged();
    refold();
}

int MessageModel::streamingRow() const {
    for (int row = int(m_messages.size()) - 1; row >= 0; --row)
        if (m_messages.at(row).streaming)
            return row;
    return -1;
}

void MessageModel::update(int row, const QString &text, bool streaming) {
    if (row < 0 || row >= m_messages.size())
        return;
    const bool settled = m_messages.at(row).streaming && !streaming;
    m_messages[row].text = text;
    m_messages[row].streaming = streaming;
    emit dataChanged(index(row), index(row), {TextRole, StreamingRole, MarkdownRole, PartsRole, MemoRole, VoiceChatRole, QuietRole,
                                              StepsHiddenRole, StepsRole});
    if (settled || text.startsWith(VoiceRecord::MarkLead))
        refold();
}

void MessageModel::setSteps(int row, const QJsonArray &steps) {
    if (row < 0 || row >= m_messages.size())
        return;
    m_messages[row].steps = steps;
    emit dataChanged(index(row), index(row), {PartsRole, StepsHiddenRole, StepsRole});
    for (const QJsonValue &step : steps)
        if (const QString name = step.toObject().value("name").toString(); Shopping::isTool(name) || Travel::isTool(name) || name == Drafts::Tool || name == Asks::Tool) {
            refold(); // a new order card replaces an older one
            break;
        }
}

QVariantList MessageModel::stepLines(int key) const {
    // A reply's calls as lines, in order, for the Steps sheet: each with its step for its own sheet.
    const int row = rowOfKey(key);
    if (row < 0)
        return {};
    const Message &message = m_messages.at(row);
    QVariantList lines;
    for (const QVariant &value : Steps::parts(message.text, message.steps, message.streaming)) {
        const QVariantMap part = value.toMap();
        const QVariantList calls = part.value("calls").toList(), views = part.value("steps").toList();
        for (int i = 0; i < calls.size(); ++i) {
            const QVariantMap call = calls.at(i).toMap();
            const Steps::ToolLine line = Steps::toolLine(call.value("name").toString(), QJsonValue::fromVariant(call.value("args")));
            lines.append(QVariantMap{{"emoji", line.emoji}, {"text", call.value("running").toBool() ? line.text : Steps::doneWords(line.text)},
                                     {"code", line.code}, {"copy", line.copyText()}, {"running", call.value("running")},
                                     {"failed", call.value("failed")}, {"step", views.value(i)}});
        }
    }
    return lines;
}

int MessageModel::streamingKey() const {
    const int row = streamingRow();
    return row >= 0 ? m_messages.at(row).key : 0;
}

QJsonArray MessageModel::drawnSteps(const Message &message) const {
    QJsonArray steps;
    for (const QJsonValue &step : message.steps)
        if (m_showReasoning || step.toObject().value("type").toString() != QLatin1String("thought"))
            steps.append(step);
    return steps;
}

Steps::Look MessageModel::lookFor(int row) const {
    Steps::Look look = m_look;
    const Message &message = m_messages.at(row);
    look.shown = m_shownSteps.contains(message.key);
    // A reply is still working while it streams, or while the chat runs and it is the newest since you wrote.
    look.working = message.streaming;
    if (!look.working && m_running) {
        for (int i = int(m_messages.size()) - 1; i >= 0; --i) {
            if (m_messages.at(i).kind == QLatin1String("user"))
                break;
            if (m_messages.at(i).kind == QLatin1String("assistant")) {
                look.working = i == row;
                break;
            }
        }
    }
    return look;
}

void MessageModel::setToolLook(const QString &style, bool hide, bool steps) {
    if (style == m_look.style && hide == m_look.hide && steps == m_look.steps)
        return;
    m_look.style = style;
    m_look.hide = hide;
    m_look.steps = steps;
    if (!m_messages.isEmpty())
        emit dataChanged(index(0), index(int(m_messages.size()) - 1), {PartsRole, StepsHiddenRole, StepsShownRole});
}

void MessageModel::setRunning(bool running) {
    if (running == m_running)
        return;
    m_running = running;
    for (int i = int(m_messages.size()) - 1; i >= 0; --i) {
        if (m_messages.at(i).kind == QLatin1String("user"))
            break;
        if (m_messages.at(i).kind == QLatin1String("assistant")) {
            emit dataChanged(index(i), index(i), {PartsRole, StepsHiddenRole, StepsShownRole});
            break;
        }
    }
}

void MessageModel::showSteps(int key, bool shown) {
    if (shown == m_shownSteps.contains(key))
        return;
    if (shown)
        m_shownSteps.insert(key);
    else
        m_shownSteps.remove(key);
    const int row = rowOfKey(key);
    if (row >= 0)
        emit dataChanged(index(row), index(row), {PartsRole, StepsHiddenRole, StepsShownRole});
}

void MessageModel::setShowReasoning(bool show) {
    if (show == m_showReasoning)
        return;
    m_showReasoning = show;
    if (!m_messages.isEmpty())
        emit dataChanged(index(0), index(int(m_messages.size()) - 1), {PartsRole});
}

void MessageModel::remove(int row) {
    if (row < 0 || row >= m_messages.size())
        return;
    beginRemoveRows({}, row, row);
    m_messages.removeAt(row);
    m_folded.clear();
    endRemoveRows();
    emit countChanged();
    refold();
}

void MessageModel::insert(int row, const Message &message) {
    row = qBound(0, row, int(m_messages.size()));
    beginInsertRows({}, row, row);
    m_messages.insert(row, keyed(message));
    m_folded.clear();
    endInsertRows();
    emit countChanged();
    refold();
}

// ApprovalModel

QVariant ApprovalModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_items.size())
        return {};
    const Approval &item = m_items.at(index.row());
    switch (role) {
    case NumberRole: return item.number;
    case CommandRole: return item.command;
    case DescriptionRole: return item.description;
    case GatewayRole: return item.gateway;
    case AllowSessionRole: return item.allowSession;
    case AllowAlwaysRole: return item.allowAlways;
    default: return {};
    }
}

QHash<int, QByteArray> ApprovalModel::roleNames() const {
    return {{NumberRole, "number"}, {CommandRole, "command"}, {DescriptionRole, "description"}, {GatewayRole, "gateway"},
            {AllowSessionRole, "allowSession"}, {AllowAlwaysRole, "allowAlways"}};
}

void ApprovalModel::append(const Approval &approval) {
    beginInsertRows({}, int(m_items.size()), int(m_items.size()));
    m_items.append(approval);
    endInsertRows();
    emit countChanged();
}

void ApprovalModel::removeAt(int row) {
    if (row < 0 || row >= m_items.size())
        return;
    beginRemoveRows({}, row, row);
    m_items.removeAt(row);
    endRemoveRows();
    emit countChanged();
}

int ApprovalModel::rowOfNumber(int number) const {
    for (int row = 0; row < m_items.size(); ++row)
        if (m_items.at(row).number == number)
            return row;
    return -1;
}

int ApprovalModel::rowOfRequest(const QString &gateway, const QString &requestId) const {
    for (int row = 0; row < m_items.size(); ++row)
        if (!requestId.isEmpty() && m_items.at(row).gateway == gateway && m_items.at(row).requestId == requestId)
            return row;
    return -1;
}

int ApprovalModel::rowOfServerRequest(const QString &gateway, const QJsonValue &id) const {
    for (int row = 0; row < m_items.size(); ++row)
        if (!id.isUndefined() && !id.isNull() && m_items.at(row).gateway == gateway && m_items.at(row).serverRequestId == id)
            return row;
    return -1;
}

// Backend

namespace {
// A reason as a whole sentence, to sit inside another.
QString sentence(QString why) {
    why = why.trimmed();
    if (!why.isEmpty())
        why[0] = why.at(0).toUpper();
    if (!why.isEmpty() && !why.endsWith(QLatin1Char('.')) && !why.endsWith(QLatin1Char('!')) && !why.endsWith(QLatin1Char('?')))
        why += QLatin1Char('.');
    return why;
}
} // namespace


Backend::Backend(SecretStore *secrets, Notifier *notifier, QObject *parent)
    : QObject(parent), m_secrets(secrets), m_notifier(notifier), m_messages(this), m_approvals(this),
      m_missing(QStringLiteral("no-gateway")) {
    m_client.setServerRequestMethods({QStringLiteral("approval"), QStringLiteral("clarify"), QStringLiteral("sudo"),
                                      QStringLiteral("secret"), QStringLiteral("vault.unlock_prompt"),
                                      QStringLiteral("vault.save_login"), QStringLiteral("vault.code")});
    m_settleTimer.setSingleShot(true);
    m_settleTimer.setInterval(6000);
    m_sessionsSoon.setSingleShot(true);
    m_sessionsSoon.setInterval(1200);
    connect(&m_sessionsSoon, &QTimer::timeout, this, &Backend::loadSessions);
    m_processTimer.setInterval(5000);
    connect(&m_processTimer, &QTimer::timeout, this, &Backend::pollProcesses);
    connect(&m_groups, &GroupRooms::failed, this, &Backend::notice);
    // A group chat, Jobs, Kanban and Artifacts each take the place of the chat; one shows at a time.
    connect(&m_groups, &GroupRooms::openChanged, this, [this] {
        if (!m_groups.openKey().isEmpty()) {
            m_jobs.hide();
            m_briefs.hide();
            m_gbrain.hide();
            m_kanban.hide();
            m_tasks.hide();
            m_tiles.hide();
            m_artifacts.hide();
            m_capabilities.hide();
            m_settings.hide();
        }
    });
    connect(&m_jobs, &JobsPage::shownChanged, this, [this] {
        if (m_jobs.shown()) {
            m_browserWatch.close();
            m_screen.close();
            m_groups.close();
            m_kanban.hide();
            m_tasks.hide();
            m_tiles.hide();
            m_artifacts.hide();
            m_capabilities.hide();
            m_settings.hide();
        }
    });
    connect(&m_kanban, &KanbanPage::shownChanged, this, [this] {
        if (m_kanban.shown()) {
            m_tasks.hide();
            m_tiles.hide();
            m_browserWatch.close();
            m_screen.close();
            m_groups.close();
            m_jobs.hide();
            m_briefs.hide();
            m_gbrain.hide();
            m_artifacts.hide();
            m_capabilities.hide();
            m_settings.hide();
        }
    });
    connect(&m_tiles, &TilesPage::shownChanged, this, [this] {
        if (m_tiles.shown()) {
            m_browserWatch.close();
            m_screen.close();
            m_groups.close();
            m_jobs.hide();
            m_briefs.hide();
            m_gbrain.hide();
            m_kanban.hide();
            m_tasks.hide();
            m_artifacts.hide();
            m_capabilities.hide();
            m_settings.hide();
        }
    });
    connect(&m_tiles, &TilesPage::notice, this, &Backend::notice);
    connect(&m_tiles, &TilesPage::openChat, this, [this](const QString &profile, const QString &id) { openChat(profile, id); });
    // Voice memos: recorded here, sent into the chat they began in.
    m_memoEngine = new Memo::QtEngine(this);
    m_memo.setEngine(m_memoEngine);
    m_memo.setSender([this](const MemoRecorder::File &file, const QString &chat, const QString &typed) {
        return sendMemo(file, chat, typed);
    });
    connect(&m_memo, &MemoRecorder::recordingStarts, &m_memoPlayer, &MemoPlayer::stop);
    // Dictation: its own microphone take, never sent to the bot; the words land in the field of the chat it began in.
    m_dictationEngine = new Memo::QtEngine(this);
    m_dictation.setEngine(m_dictationEngine);
    connect(&m_dictation, &Dictation::recordingStarts, &m_reader, &ReadAloud::stop);
    connect(&m_dictation, &Dictation::recordingStarts, &m_memoPlayer, &MemoPlayer::stop);
    connect(&m_dictation, &Dictation::lease, this, [this](bool active) {
        voiceLease(QStringLiteral("stt"), QStringLiteral("voice-input"), active);
    });
    connect(&m_dictation, &Dictation::problem, this, [this](const QString &tone, const QString &title, const QString &message, const QString &detail) {
        m_memo.showNotice(tone, title, message, detail, QStringLiteral("dictate"));
    });
    connect(&m_dictation, &Dictation::heard, this, [this](const QString &chat, const QString &text) {
        if (chat == memoChat()) {
            const QString words = tidied(text);
            if (!words.trimmed().isEmpty())
                emit dictated(words);
        }
    });
    m_dictation.setTranscriber([this](const QString &path, std::function<void(const QString &, const QString &)> done) {
        if (m_heard.contains(path)) {
            whenHeard(path, [this, path, done](const QString &words) {
                m_heard.remove(path);
                if (!words.isEmpty()) {
                    done(words, {}); // the gateway already wrote them: the recording isn't sent twice
                    return;
                }
                m_transcribeDictation(path, done);
            });
            return;
        }
        m_transcribeDictation(path, done);
    });
    m_transcribeDictation = [this](const QString &path, std::function<void(const QString &, const QString &)> done) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) {
            done({}, tr("Lookout can't read the recording."));
            return;
        }
        const QByteArray bytes = f.readAll();
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("profile"), m_profile);
        m_client.post(QStringLiteral("/api/audio/transcribe"), query,
                      QJsonObject{{"data_url", QStringLiteral("data:audio/x-m4a;base64,") + QString::fromLatin1(bytes.toBase64())},
                                  {"mime_type", QStringLiteral("audio/x-m4a")}},
                      [done](int status, const QByteArray &body) {
            const QJsonObject answer = QJsonDocument::fromJson(body).object();
            if (status == 0) {
                done({}, tr("The computer running Hermes isn't reachable right now. Try again when it reconnects."));
                return;
            }
            if (status != 200 || answer.value("ok") == QJsonValue(false)) {
                const QString why = answer.value("detail").toString();
                done({}, why.isEmpty() ? tr("HTTP %1").arg(status) : why);
                return;
            }
            done(answer.value("transcript").toString(), {});
        });
    };
    // Live Words: the gateway writes a memo's or a dictation's words as they're said.
    m_words.setClient(&m_client);
    m_words.setTidy([this](const QString &words) { return tidied(words); });
    // This computer's speech model, when it's downloaded and Words From is this computer.
    m_local.setModel(&m_speech);
    m_local.setMicFactory([](QObject *parent) -> LiveWordsMic * { return new QtLiveWordsMic(parent); });
    m_local.setTidy([this](const QString &words) { return tidied(words); });
    connect(&m_speech, &SpeechModel::changed, this, [this] { emit voiceConfigChanged(); });
    m_speech.prepare();
    connect(&m_memo, &MemoRecorder::takeBegins, this, [this](const QString &path) { listenFor(path); });
    connect(&m_memo, &MemoRecorder::takeEnds, this, [this](const QString &path, bool cancelled) {
        if (m_listener->key() != path)
            return;
        if (cancelled) {
            m_listener->cancel();
            m_heard.remove(path);
        } else {
            m_listener->stop();
        }
    });
    connect(&m_dictation, &Dictation::changed, this, [this] {
        const QString key = m_listener->key();
        if (key.isEmpty() || !key.contains(QLatin1String("dictation-")))
            return;
        if (m_dictation.phase() == QLatin1String("transcribing"))
            m_listener->stop();
        else if (m_dictation.phase() == QLatin1String("idle") && m_heard.contains(key) && m_heard.value(key).waiting.isEmpty()) {
            m_listener->cancel(); // thrown away
            m_heard.remove(key);
        }
    });
    connect(&m_local, &WordsListener::done, this, [this](const QString &key, const QString &words) {
        if (!m_heard.contains(key))
            return;
        Heard &heard = m_heard[key];
        heard.done = true;
        heard.words = words;
        const auto waiting = std::exchange(heard.waiting, {});
        for (const auto &then : waiting)
            then(words);
    });
    connect(&m_words, &GatewayWords::done, this, [this](const QString &key, const QString &words) {
        if (!m_heard.contains(key))
            return;
        Heard &heard = m_heard[key];
        heard.done = true;
        heard.words = words;
        const auto waiting = std::exchange(heard.waiting, {});
        for (const auto &then : waiting)
            then(words);
    });
    // Talk: a conversation in the chat on screen, through the gateway's speech to text and its voice.
    m_talk.setCaptureFactory([](QObject *parent) -> Talk::Capture * {
        return new Talk::QtCapture(QStandardPaths::writableLocation(QStandardPaths::TempLocation) + QStringLiteral("/lookout-talk"), parent);
    });
    m_talk.setHooks({
        [this](const QString &path, std::function<void(const QString &, const QString &, const QString &)> done) {
            QFile f(path);
            if (!f.open(QIODevice::ReadOnly)) {
                done({}, tr("Lookout can't read the recording."), {});
                return;
            }
            // This computer's model hears the take when Words From is this computer; if it fails, the gateway does.
            if (m_liveWordsOn && wordsHere()) {
                const QByteArray wav = f.readAll();
                const QVector<float> samples = Speech::wavSamples(wav);
                if (!samples.isEmpty()) {
                    m_speech.hear(samples, this, [this, wav, done](const QString &words, bool ok) {
                        if (ok) {
                            done(tidied(words), {}, {});
                            return;
                        }
                        transcribeTalkTake(wav, done);
                    });
                    return;
                }
                f.seek(0);
            }
            transcribeTalkTake(f.readAll(), done);
        },
        [this](const QString &text, bool interrupted) {
            m_talkInterrupted = interrupted;
            const bool ok = send(text);
            if (!ok)
                m_talkInterrupted = false;
            return ok;
        },
        [this] { stop(); },
        [this](int key) { readAloud(key); },
        [this] { m_reader.stop(); },
        [this] { return m_reader.state() == QLatin1String("speaking"); },
    });
    connect(&m_reader, &ReadAloud::changed, this, [this] {
        const auto *session = m_talk.session();
        if (!m_talk.active() || !session)
            return;
        const Talk::State &state = session->state();
        if (state.speech == Talk::State::Speech::Open && m_reader.readingKey() == state.speechKey && m_reader.state() == QLatin1String("speaking"))
            m_talk.feed({Talk::Input::Kind::SpeechStarted});
        else if ((state.speech == Talk::State::Speech::Open || state.speech == Talk::State::Speech::Speaking) && m_reader.readingKey() == 0)
            m_talk.feed({Talk::Input::Kind::SpeechFinished});
    });
    connect(this, &Backend::busyChanged, this, [this] {
        Talk::Input in{Talk::Input::Kind::TurnRunning};
        in.flag = m_busy;
        m_talk.feed(in);
        m_live.turnRunning(m_busy);
    });
    connect(this, &Backend::statusChanged, this, [this] {
        Talk::Input in{Talk::Input::Kind::Connection};
        in.flag = m_client.status() == GatewayClient::Status::Connected;
        m_talk.feed(in);
    });
    for (QAbstractItemModel *model : {static_cast<QAbstractItemModel *>(&m_approvals), static_cast<QAbstractItemModel *>(&m_prompts)}) {
        const auto waiting = [this] {
            Talk::Input in{Talk::Input::Kind::QuestionWaiting};
            in.flag = m_approvals.rowCount() + m_prompts.rowCount() > 0;
            m_talk.feed(in);
        };
        connect(model, &QAbstractItemModel::rowsInserted, this, waiting);
        connect(model, &QAbstractItemModel::rowsRemoved, this, waiting);
    }
    connect(&m_talk, &TalkDock::startAsked, this, &Backend::startTalk);
    applyToolLook(); // One Line until the settings say otherwise
    m_talk.setLive(&m_live);
    m_live.setVoiceFactory([](const QString &engine, QObject *parent) -> LiveVoice * {
        if (engine == QLatin1String("gpt-live"))
            return new GptVoice(parent);
        return new GrokVoice(parent);
    });
    m_live.setHooks({
        [this](const QString &text, const QString &context) {
            // A spoken request (spec 3x-grok-live, §3.3): its words are the bubble, the exchange rides as voice_context.
            m_talkExtra = QJsonObject{{"surface", "voice-live"}, {"voice_context", context}};
            const bool ok = send(text);
            if (!ok)
                m_talkExtra = {};
            return ok;
        },
        [this] { stop(); },
        [this](const QList<std::pair<QString, int>> &heard) {
            // Each heard turn's tags, from the chat's own rows: its prompt and the replies under it.
            QStringList tokens;
            for (const auto &[asked, key] : heard) {
                const int replyRow = m_messages.rowOfKey(key);
                if (replyRow < 0 || VoiceRecord::hasDeliverable(m_messages.at(replyRow).text))
                    continue;
                int userRow = replyRow - 1;
                while (userRow >= 0 && m_messages.at(userRow).kind != QLatin1String("user"))
                    --userRow;
                if (userRow < 0)
                    continue;
                VoiceRecord::FoldedTurn turn;
                if (const QString tag = VoiceRecord::foldTag(true, m_messages.at(userRow).text); !tag.isEmpty())
                    turn.users << tag;
                bool keep = !turn.users.isEmpty();
                for (int r = userRow + 1; r < m_messages.count() && m_messages.at(r).kind != QLatin1String("user"); ++r) {
                    if (m_messages.at(r).kind != QLatin1String("assistant"))
                        continue;
                    keep = keep && !VoiceRecord::hasDeliverable(m_messages.at(r).text);
                    if (const QString tag = VoiceRecord::foldTag(false, MessageModel::foldRow(m_messages.at(r)).text); !tag.isEmpty())
                        turn.assistants << tag;
                }
                Q_UNUSED(asked);
                if (keep)
                    tokens << turn.token();
            }
            return tokens;
        },
    });
    connect(&m_live, &LiveTalk::recorded, this, [this](const QString &message) {
        // Kept with the chat it was said in, queued behind whatever runs there; a chat that went away keeps nothing.
        if (memoChat() == m_grokChat)
            send(message, QStringLiteral("queue"));
    });
    connect(&m_live, &LiveTalk::fellBack, this, [this](const QString &reason) {
        const QString liveTitle = m_live.engine() == QLatin1String("gpt-live") ? QStringLiteral("GPT-Live") : QStringLiteral("Grok Live");
        // The same conversation carries on with the standard voice (spec 3x-grok-live, §4).
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("profile"), m_profile);
        const QString chat = memoChat();
        m_client.get(QStringLiteral("/api/config"), query, [this, chat, reason, liveTitle](int status, const QByteArray &body) {
            if (chat != memoChat())
                return;
            startStandardTalk(status == 200 ? QJsonDocument::fromJson(body).object() : QJsonObject(),
                              tr("%1 stopped: %2 Using the standard voice.").arg(liveTitle, sentence(reason)));
        });
    });
    connect(&m_talk, &TalkDock::changed, this, [this] {
        if (m_talk.active() && m_dictation.active())
            m_dictation.cancel(); // one microphone
    });
    // One sound at a time: a memo that records or plays stops a reading, and a reading stops a memo playing.
    connect(&m_memo, &MemoRecorder::recordingStarts, &m_reader, &ReadAloud::stop);
    connect(&m_memoPlayer, &MemoPlayer::changed, this, [this] {
        if (!m_memoPlayer.playing())
            return;
        // Other audio during a conversation mutes it, and it stays muted until Mute is pressed (spec 3x-talk, T13).
        Talk::Input in{Talk::Input::Kind::OtherAudio};
        in.flag = true;
        m_talk.feed(in);
        m_reader.stop();
    });
    connect(&m_reader, &ReadAloud::changed, this, [this] {
        if (m_reader.readingKey() != 0)
            m_memoPlayer.stop();
    });
    // A reply that finished while a memo recorded is read once the memo is done, if nothing newer came.
    connect(&m_memo, &MemoRecorder::changed, this, [this] {
        if (m_readAfterMemo == 0 || m_memo.phase() != QLatin1String("idle"))
            return;
        const int key = std::exchange(m_readAfterMemo, 0);
        readReplyIfAsked(key);
    });
    connect(&m_memo, &MemoRecorder::settingsChanged, this, [this] {
        if (!m_readingSettings)
            writeSettings();
    });
    connect(&m_memoPlayer, &MemoPlayer::speedChanged, this, [this] {
        if (!m_readingSettings)
            writeSettings();
    });
    connect(this, &Backend::chatChanged, this, [this] {
        holdReadLease();
        m_talk.setChat(memoChat(), m_botName); // leaving the chat ends a conversation in it
        m_dictation.leave(memoChat()); // leaving the chat throws a take away
        m_memo.setChat(memoChat());
        m_memo.setBotName(m_botName);
        m_memoPlayer.setProfile(m_profile);
    });
    connect(this, &Backend::botChanged, this, [this] {
        m_memo.setBotName(m_botName);
        m_talk.setChat(memoChat(), m_botName);
    });
    // The chat open on a bot is that bot's own: its screenshots show on its Screen as they're taken.
    m_screen.setSessionOwner([this](const QString &sessionId, const QString &profile) {
        return !sessionId.isEmpty() && sessionId == m_sessionId && profile == m_profile;
    });
    m_screen.setSetupRequester([this](const QString &profile, bool resume, std::function<void(const QString &)> done) {
        requestScreenSetup(profile, resume, std::move(done));
    });
    connect(&m_screen, &ScreenPage::settingsChanged, this, [this] {
        if (!m_readingSettings)
            writeSettings();
    });
    connect(&m_tiles, &TilesPage::settingsChanged, this, [this] {
        if (!m_readingSettings) {
            writeSettings();
            m_sync.changed(QStringLiteral("pins"));
        }
    });
    // Pins, provider names and what was removed from Artifacts follow you between devices, in HQ's own documents.
    m_sync.add({QStringLiteral("pins"), [this] { return QJsonValue(m_tiles.document()); },
                [this](const QJsonValue &data, GatewaySync::Merge merge, const QJsonValue &base) {
                    m_tiles.adoptSynced(data.toObject(), int(merge), base.toObject());
                },
                // No pins and only the Main page: nothing to share yet.
                [](const QJsonValue &v) {
                    const QJsonArray pages = v.toObject().value("pages").toArray();
                    return v.toObject().value("pins").toArray().isEmpty()
                        && (pages.isEmpty() || (pages.size() == 1 && pages.first().toObject().value("id").toString() == u"main"));
                }});
    m_sync.add({QStringLiteral("providers"), [this] { return QJsonValue(m_providersPage.syncDocument()); },
                [this](const QJsonValue &data, GatewaySync::Merge merge, const QJsonValue &base) {
                    m_providersPage.adoptSynced(data.toObject(), int(merge), base.toObject());
                }});
    // The projects' choices, in HQ's "sessions" document: what HQ keeps there besides goes back as it came.
    // HQ's Group By: Lookout draws By Date and By Project; HQ's By Bot and By Status read here as By Date and are
    // left as they were in the document until you choose By Project.
    m_sync.add({QStringLiteral("sessions"), [this] {
                    QJsonObject doc = m_projects.syncDocument(m_sessionsSynced);
                    const QString remote = m_sessionsSynced.value("groupBy").toString();
                    // Flat List is this computer's own, as HQ keeps it; the document keeps its grouping then.
                    if (m_chatsGroup != u"flat")
                        doc.insert("groupBy", m_chatsGroup);
                    else if (remote.isEmpty())
                        doc.insert("groupBy", QStringLiteral("date"));
                    doc.insert("colors", chatColors());
                    if (const QStringList order = chatOrder(); !order.isEmpty() || doc.contains("chatOrder"))
                        doc.insert("chatOrder", QJsonArray::fromStringList(order));
                    // HQ's Sort By: Manual is HQ's "manual"; HQ's other sorts read here as Recent Activity.
                    const QString sort = m_sessionsSynced.value("sortBy").toString();
                    const QString mine = chatsSort();
                    if (mine != u"updated" || sort.isEmpty() || sort == u"manual" || sort == u"created" || sort == u"status")
                        doc.insert("sortBy", mine);
                    return QJsonValue(doc);
                },
                [this](const QJsonValue &data, GatewaySync::Merge merge, const QJsonValue &) {
                    m_sessionsSynced = data.toObject();
                    m_adoptingSessions = true;
                    m_projects.adoptSynced(m_sessionsSynced, int(merge));
                    if (merge != GatewaySync::Merge::Rebase && m_sessionsSynced.value("groupBy").isString()) {
                        const QString group = m_sessionsSynced.value("groupBy").toString();
                        if (m_chatsGroup != u"flat" || group != u"date")
                            setChatsGroup(group);
                    }
                    if (merge != GatewaySync::Merge::Rebase) {
                        const QString sort = m_sessionsSynced.value("sortBy").toString();
                        if (sort == u"updated" || sort == u"created" || sort == u"status")
                            m_chatsSort = sort;
                    }
                    // Colours as HQ merges them: a rebase takes only those set elsewhere meanwhile; a first contact
                    // adds the gateway's to this computer's; a replace takes the gateway's.
                    QJsonObject colors = merge == GatewaySync::Merge::Replace ? QJsonObject() : chatColors();
                    const QJsonObject remoteColors = m_sessionsSynced.value("colors").toObject();
                    for (auto it = remoteColors.begin(); it != remoteColors.end(); ++it) {
                        const int index = it.value().toInt(-1);
                        if (index < 0 || index >= Sessions::ChatColors::Count)
                            continue;
                        if (merge != GatewaySync::Merge::Rebase || !colors.contains(it.key()))
                            colors.insert(it.key(), index);
                    }
                    if (merge != GatewaySync::Merge::Rebase || !remoteColors.isEmpty())
                        setChatColors(colors);
                    if (merge != GatewaySync::Merge::Rebase) {
                        // The gateway's order first, then this computer's chats it doesn't name.
                        QStringList order;
                        for (const QJsonValue &v : m_sessionsSynced.value("chatOrder").toArray())
                            if (v.isString() && !order.contains(v.toString()))
                                order << v.toString();
                        for (const QString &key : chatOrder())
                            if (!order.contains(key))
                                order << key;
                        const QString sort = m_sessionsSynced.value("sortBy").toString();
                        keepChatOrder(sort.isEmpty() ? chatsManual() : sort == u"manual", order);
                    }
                    m_adoptingSessions = false;
                },
                [this](const QJsonValue &) {
                    return !m_projects.hasSyncedChoices() && m_chatsGroup == u"date" && m_chatsSort == u"updated" && chatColors().isEmpty() && !chatsManual()
                        && chatOrder().isEmpty()
                        && m_sessionsSynced.isEmpty();
                }});
    connect(&m_projects, &ProjectList::settingsChanged, this, [this] {
        if (!m_adoptingSessions)
            m_sync.changed(QStringLiteral("sessions"));
    });
    // HQ's "settings" document: Send While Replying, Read Replies Aloud, Live Words and the memo speed.
    for (const bool library : {false, true})
        m_sync.add({library ? QStringLiteral("library") : QStringLiteral("settings"),
                    [this, library] { return QJsonValue(settingsDocument(library)); },
                    [this, library](const QJsonValue &data, GatewaySync::Merge merge, const QJsonValue &base) {
                        adoptSettings(data.toObject(), library, int(merge), base.toObject());
                    },
                    [](const QJsonValue &v) {
                        // Nothing changed here since settings synced: the gateway's copy sets the starting point.
                        // A setting made before sync (stamped 1) still has something to share.
                        for (const QJsonValue &entry : v.toObject()) {
                            const QJsonObject row = entry.toObject();
                            if (row.value("at").toDouble() > 1)
                                return false;
                            if (row.value("at").toDouble() == 1 && !row.value("v").isNull())
                                return false;
                        }
                        return true;
                    }});
    // The Bots list's tile order and Sort By › Manual's rows, in HQ's "bots" document.
    m_sync.add({QStringLiteral("bots"), [this] { return QJsonValue(m_botModel.syncDocument()); },
                [this](const QJsonValue &data, GatewaySync::Merge merge, const QJsonValue &) {
                    m_adoptingBots = true;
                    m_botModel.adoptSynced(data.toObject(), int(merge));
                    keepBotOrders();
                    m_adoptingBots = false;
                },
                [](const QJsonValue &v) {
                    return v.toObject().value("pinOrder").toArray().isEmpty() && !v.toObject().value("rowOrder").isArray();
                }});
    connect(&m_promptLibrary, &PromptLibrary::changed, this, [this] {
        if (!m_readingSettings)
            writeSettings();
    });
    connect(&m_sessionModel, &SessionModel::chatOrderMoved, this, [this](const QStringList &order) { keepChatOrder(true, order); });
    connect(&m_botModel, &BotModel::ordersChanged, this, [this] {
        keepBotOrders();
        if (!m_adoptingBots)
            m_sync.changed(QStringLiteral("bots"));
    });
    m_sync.add({QStringLiteral("hidden"), [this] { return QJsonValue(m_artifacts.hiddenDocument()); },
                [this](const QJsonValue &data, GatewaySync::Merge, const QJsonValue &) { m_artifacts.adoptHidden(data.toArray()); }});
    connect(&m_artifacts, &ArtifactsPage::hiddenChanged, this, [this] { m_sync.changed(QStringLiteral("hidden")); });
    connect(&m_sync, &GatewaySync::settingsChanged, this, [this] {
        if (!m_readingSettings)
            writeSettings();
    });
    connect(&m_tasks, &TasksPage::shownChanged, this, [this] {
        if (m_tasks.shown()) {
            m_tiles.hide();
            m_browserWatch.close();
            m_screen.close();
            m_groups.close();
            m_jobs.hide();
            m_briefs.hide();
            m_gbrain.hide();
            m_kanban.hide();
            m_artifacts.hide();
            m_capabilities.hide();
            m_settings.hide();
        }
    });
    connect(&m_tasks, &TasksPage::notice, this, &Backend::notice);
    connect(&m_tasks, &TasksPage::failed, this, [this](const QString &title, const QString &reason) {
        emit notice(Diagnostics::failed(reason.isEmpty() ? title : title + QStringLiteral(": ") + reason));
    });
    connect(&m_artifacts, &ArtifactsPage::shownChanged, this, [this] {
        if (m_artifacts.shown()) {
            m_browserWatch.close();
            m_screen.close();
            m_groups.close();
            m_jobs.hide();
            m_briefs.hide();
            m_gbrain.hide();
            m_kanban.hide();
            m_tasks.hide();
            m_tiles.hide();
            m_capabilities.hide();
            m_settings.hide();
        }
    });
    connect(&m_capabilities, &CapabilitiesPage::shownChanged, this, [this] {
        if (m_capabilities.shown()) {
            m_browserWatch.close();
            m_screen.close();
            m_groups.close();
            m_jobs.hide();
            m_briefs.hide();
            m_gbrain.hide();
            m_kanban.hide();
            m_tasks.hide();
            m_tiles.hide();
            m_artifacts.hide();
            m_settings.hide();
        } else {
            m_connectApps.leave();
        }
    });
    connect(&m_capabilities, &CapabilitiesPage::notice, this, &Backend::notice);
    m_connectApps.setSecrets(m_secrets);
    connect(&m_connectApps, &ConnectAppsPage::notice, this, &Backend::notice);
    connect(&m_connectApps, &ConnectAppsPage::settingsChanged, this, [this] {
        if (!m_readingSettings)
            writeSettings();
    });
    connect(&m_browser, &BrowserPage::notice, this, &Backend::notice);
    connect(&m_browser, &BrowserPage::settingsChanged, this, [this] {
        if (!m_readingSettings)
            writeSettings();
    });
    m_browserWatch.setClient(&m_client);
    m_terminal.setClient(&m_client);
    m_terminal.setSavedCallback([this] {
        if (!m_readingSettings)
            writeSettings();
    });
    m_presence.setClient(&m_client);
    connect(&m_presence, &PresencePage::changed, this, &Backend::applyPresence);
    connect(&m_botModel, &QAbstractItemModel::modelReset, this, &Backend::applyPresence);
    connect(this, &Backend::chatChanged, this, &Backend::updatePresenceText);
    connect(&m_connectApps, &ConnectAppsPage::rosterRefreshRequested, this, [this] { refreshBots(); });
    connect(&m_connectApps, &ConnectAppsPage::openChatRequested, this, [this](const QString &profile, const QString &prompt) {
        const BotModel::Bot *bot = m_botModel.find(profile);
        const QString name = bot ? bot->name : profile;
        bool opened = false;
        if (bot) {
            if (!bot->chatId.isEmpty())
                opened = openChat(profile, bot->chatId);
            else
                opened = openBot(profile);
        }
        if (!opened) {
            emit notice(Diagnostics::failed(tr("Couldn’t Open %1: Couldn’t open %1’s chat.").arg(name)));
            return;
        }
        emit prefillConnectApps(prompt);
    });
    connect(&m_settings, &SettingsPage::shownChanged, this, [this] {
        if (m_settings.shown()) {
            m_browserWatch.close();
            m_screen.close();
            m_groups.close();
            m_jobs.hide();
            m_briefs.hide();
            m_gbrain.hide();
            m_kanban.hide();
            m_tasks.hide();
            m_tiles.hide();
            m_artifacts.hide();
            m_capabilities.hide();
            loadVersion();
        }
    });
    m_status.setClient(&m_client);
    m_usage.setClient(&m_client);
    m_spawn.setClient(&m_client);
    m_webhooks.setClient(&m_client);
    m_profilesPage.setClient(&m_client);
    m_providersPage.setClient(&m_client);
    connect(&m_providersPage, &ProvidersPage::notice, this, &Backend::notice);
    connect(&m_providersPage, &ProvidersPage::failed, this, [this](const QString &title, const QString &reason) {
        emit notice(Diagnostics::failed(reason.isEmpty() ? title : tr("%1: %2").arg(title, reason)));
    });
    connect(&m_providersPage, &ProvidersPage::settingsChanged, this, [this] {
        if (!m_readingSettings) {
            writeSettings();
            m_sync.changed(QStringLiteral("providers"));
        }
    });
    connect(&m_capabilities, &CapabilitiesPage::settingsChanged, this, [this] {
        if (!m_readingSettings)
            writeSettings();
    });
    // A provider turned off, renamed, added or removed: the model menus read again.
    connect(&m_providersPage, &ProvidersPage::catalogChanged, this, [this] { loadModels(true); });
    // Settings › Subagents: the open bot's delegation routing, with the catalog's names in each route.
    m_delegation.setClient(&m_client);
    connect(&m_delegation, &DelegationPage::notice, this, &Backend::notice);
    connect(&m_delegation, &DelegationPage::failed, this, [this](const QString &title, const QString &reason) {
        emit notice(Diagnostics::failed(reason.isEmpty() ? title : tr("%1: %2").arg(title, reason)));
    });
    connect(this, &Backend::modelsChanged, this, [this] { m_delegation.setCatalog(m_catalog); });
    connect(this, &Backend::modelsChanged, this, [this] { noteModelPricesChanged(); });
    connect(this, &Backend::modelChanged, this, [this] { noteModelPricesChanged(); });
    connect(this, &Backend::modelsChanged, this, [this] { noteUsageChanged(); });
    connect(this, &Backend::modelChanged, this, [this] { noteUsageChanged(); });
    // Settings › Passwords: the open bot's vault and password managers.
    m_passwords.setClient(&m_client);
    connect(&m_passwords, &PasswordsPage::notice, this, &Backend::notice);
    connect(this, &Backend::botChanged, this, [this] {
        m_delegation.setProfile(m_profile, botName());
        if (m_settings.section() == QLatin1String("subagents"))
            m_delegation.load();
        m_passwords.setProfile(m_profile);
        if (m_settings.section() == QLatin1String("passwords"))
            m_passwords.load();
    });
    m_updateSheet.setClient(&m_client);
    // An update that ended: the status page and the version read again.
    connect(&m_updateSheet, &UpdateSheet::finished, this, [this] {
        m_status.refresh();
        loadVersion();
    });
    connect(&m_profilesPage, &ProfilesPage::notice, this, &Backend::notice);
    connect(&m_profilesPage, &ProfilesPage::failed, this, [this](const QString &title, const QString &reason) {
        emit notice(Diagnostics::failed(reason.isEmpty() ? title : tr("%1: %2").arg(title, reason)));
    });
    connect(&m_profilesPage, &ProfilesPage::renamed, this, [this](const QString &from, const QString &to) { refreshBots(from, to); });
    connect(&m_profilesPage, &ProfilesPage::deleted, this, [this](const QString &) { refreshBots(); });
    connect(&m_webhooks, &WebhooksPage::notice, this, &Backend::notice);
    m_messaging.setClient(&m_client);
    m_voicePage.setClient(&m_client);
    // A voice setting saved here is what the chat goes by next: Speech to Text, the dictation limit, voice.auto_tts.
    connect(&m_voicePage, &VoicePage::saved, this, [this] {
        m_words.forgetRefusal(); // the gateway's settings changed: ask its live speech to text again
        if (m_voicePage.profile() == m_profile)
            readDisplayConfig();
    });
    m_palette.setSource([this] { return paletteEntries(); });
    m_starMap.setClient(&m_client);
    m_starMap.setModeSaved([this] {
        if (!m_readingSettings)
            writeSettings();
    });
    m_import.setClient(&m_client);
    m_workspace.setClient(&m_client);
    m_attachmentFolders.setClient(&m_client);
    connect(&m_workspace, &WorkspacePage::notice, this, &Backend::notice);
    connect(&m_import, &ImportPage::notice, this, &Backend::notice);
    // An imported conversation opens as a chat, as a notification opens one.
    connect(&m_import, &ImportPage::imported, this, [this](const QString &profile, const QString &sessionId) {
        loadSessions();
        openChat(profile, sessionId);
    });
    StarMap::registerTypes();
    Terminal::registerTypes();
    Screen::registerTypes();
    connect(&m_messaging, &MessagingPage::notice, this, &Backend::notice);
    // The slash menu reads commands for the chat's session, or its bot before the chat has one.
    m_slash.setClient(&m_client);
    m_slash.setScope([this] {
        if (!m_sessionId.isEmpty())
            return QJsonObject{{"session_id", m_sessionId}};
        return QJsonObject{{"profile", m_profile}};
    });
    connect(this, &Backend::botChanged, &m_slash, &SlashMenu::reset);
    // Whether the bot has GBrain, so Ask GBrain and Save to GBrain show (HQ 2 asks the add-on's status route a
    // moment after it connects, and again for another bot).
    const auto checkBrain = [this] {
        if (m_client.status() == GatewayClient::Status::Connected && !m_gbrain.shown() && !m_profile.isEmpty())
            QTimer::singleShot(300, this, [this] {
                if (m_client.status() == GatewayClient::Status::Connected && !m_gbrain.shown())
                    m_gbrain.prepare(m_profile);
            });
    };
    connect(this, &Backend::botChanged, this, checkBrain);
    connect(this, &Backend::readyChanged, this, checkBrain);
    connect(this, &Backend::gatewayChanged, &m_slash, &SlashMenu::reset);
    m_spawn.setSources(
        [this] {
            QStringList bots{QStringLiteral("default")};
            for (const BotModel::Bot &bot : m_botModel.bots())
                if (!bots.contains(bot.profile))
                    bots.append(bot.profile);
            return bots;
        },
        [this] {
            QHash<QString, SpawnTree::Session> known;
            for (const Sessions::Row &row : std::as_const(m_sessionRows))
                known.insert(row.id, {row.profile.isEmpty() ? QStringLiteral("default") : row.profile, Sessions::titleOf(row)});
            // The bot's own chat, by both of its ids.
            for (const QString &id : {m_sessionId, m_storedId})
                if (!id.isEmpty() && !known.contains(id))
                    known.insert(id, {m_profile.isEmpty() ? QStringLiteral("default") : m_profile, m_botName});
            return known;
        });
    connect(&m_settings, &SettingsPage::shownChanged, this, [this] {
        if (!m_settings.shown()) {
            m_spawn.stop();
            m_terminal.closePage();
        } else if (m_settings.section() == QLatin1String("terminal")) {
            m_terminal.openPage();
        }
    });
    connect(&m_settings, &SettingsPage::sectionChanged, this, [this] {
        if (m_settings.section() == QLatin1String("spawn"))
            m_spawn.start();
        else
            m_spawn.stop();
        if (m_settings.diagnosticsShown())
            m_diagnostics.refresh();
        if (m_settings.section() == QLatin1String("status")) {
            m_status.setProfile(m_profile);
            m_status.refresh();
            m_status.loadLogs(m_status.logLevel());
        }
        if (m_settings.section() == QLatin1String("usage"))
            m_usage.load(m_usage.days());
        if (m_settings.section() == QLatin1String("webhooks"))
            m_webhooks.load();
        if (m_settings.section() == QLatin1String("providers"))
            m_providersPage.load();
        if (m_settings.section() == QLatin1String("subagents")) {
            m_delegation.setProfile(m_profile, botName());
            m_delegation.load();
        }
        if (m_settings.section() == QLatin1String("passwords")) {
            m_passwords.setProfile(m_profile);
            m_passwords.load();
        }
        if (m_settings.section() == QLatin1String("profiles")) {
            m_profilesPage.closeProfile();
            m_profilesPage.setNames(m_botNames);
            m_profilesPage.load();
        }
        if (m_settings.section() == QLatin1String("voice"))
            m_voicePage.load(m_profile);
        if (m_settings.section() == QLatin1String("messaging")) {
            m_messaging.back();
            m_messaging.load(m_profile);
        }
        if ((m_settings.section() == QLatin1String("files") || m_settings.section() == QLatin1String("review"))
            && !m_settings.fromChat()) {
            // The chat on screen, for "the folder of your chat".
            QString cwd, title;
            for (const Sessions::Row &row : m_sessionRows)
                if (row.id == m_storedId) {
                    cwd = row.cwd;
                    title = Sessions::titleOf(row);
                }
            const QString session = !m_sessionId.isEmpty() ? m_sessionId : m_storedId;
            m_workspace.setChat(m_profile, cwd, title, session);
            m_workspace.open(m_settings.section(), m_profile);
        }
        if (m_settings.section() == QLatin1String("import")) {
            m_import.closePreview();
            m_import.load(m_profile);
        }
        if (m_settings.section() == QLatin1String("starmap")) {
            m_starMap.closeNode();
            m_starMap.load(m_profile);
        }
        if (m_settings.section() == QLatin1String("terminal"))
            m_terminal.openPage();
        else
            m_terminal.closePage();
    });
    connect(this, &Backend::versionChanged, this, [this] {
        if (m_settings.diagnosticsShown())
            m_diagnostics.refresh();
    });
    connect(this, &Backend::botWriteFailed, this, [](const QString &title, const QString &reason) {
        Diagnostics::Log::instance().error(reason.isEmpty() ? title : title + QStringLiteral(": ") + reason);
    });
    m_diagnostics.setCollector([this] { return diagnosticsSections(); });
    // A new bot says hello once its own chat is open (HQ's spec 1x-settings §8.2, step 7).
    connect(this, &Backend::readyChanged, this, [this] {
        if (m_introFor.isEmpty() || m_profile != m_introFor || !ready())
            return;
        const QString profile = m_introFor;
        m_introFor.clear();
        QTimer::singleShot(400, this, [this, profile] {
            if (m_profile == profile && onBotChat())
                send(QStringLiteral("Hey, tell me about yourself!"));
        });
    });
    connect(&m_artifacts, &ArtifactsPage::notice, this, &Backend::notice);
    connect(&m_projects, &ProjectList::notice, this, &Backend::notice);
    connect(&m_projects, &ProjectList::selectedChanged, this, [this] {
        showSessions();
        emit sessionsChanged();
    });
    connect(&m_projects, &ProjectList::changed, this, [this] {
        if (m_sessionQuery.isEmpty() && (!m_projects.selected().isEmpty() || groupByProject() || m_projects.anyKeepChats()))
            paintSessions();
    });
    connect(&m_projects, &ProjectList::settingsChanged, this, [this] {
        if (m_readingSettings)
            return;
        writeSettings();
        showSessions();
        emit sessionsChanged();
    });
    connect(this, &Backend::gatewayChanged, this, [this] {
        applyBotOrders();
        m_projects.setScope(m_config.name);
        m_providersPage.setScope(m_config.name);
        m_tiles.setScope(m_config.name);
        m_sync.setScope(m_config.name);
        m_screen.setScope(m_config.name);
        if (m_memoDir.isEmpty() && !m_config.name.isEmpty()) {
            // Each gateway's memos apart, under Lookout's own data folder.
            const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/memos/")
                                + QString::fromLatin1(QCryptographicHash::hash(m_config.name.toUtf8(), QCryptographicHash::Sha256).toHex().left(16));
            m_memo.setDirectory(dir + QStringLiteral("/takes"));
            m_memoPlayer.setDirectory(dir);
        }
    });
    connect(&m_projects, &ProjectList::moved, this, [this](const QString &profile, const QString &id, const QString &cwd) {
        for (QList<Sessions::Row> *list : {&m_sessionRows, &m_archivedRows})
            for (Sessions::Row &row : *list)
                if (row.profile == profile && row.id == id)
                    row.cwd = cwd;
        showSessions();
    });
    connect(&m_artifacts, &ArtifactsPage::openChat, this, [this](const QString &profile, const QString &id) { openChat(profile, id); });
    connect(&m_kanban, &KanbanPage::notice, this, &Backend::notice);
    connect(&m_kanban, &KanbanPage::failed, this, [this](const QString &title, const QString &reason) {
        emit notice(Diagnostics::failed(title + QStringLiteral(": ") + reason));
    });
    connect(&m_jobs, &JobsPage::notice, this, &Backend::notice);
    connect(&m_jobs, &JobsPage::failed, this, [this](const QString &title, const QString &reason) {
        emit notice(Diagnostics::failed(title + QStringLiteral(": ") + reason));
    });
    connect(&m_jobs, &JobsPage::openChat, this, [this](const QString &profile, const QString &id) { openChat(profile, id); });
    // Device Access rings its alarms and tells of a bot's draft as notifications; a draft opens in the mail app.
    m_deviceAccess.setRinger([this](const QString &title, const QString &body) {
        if (m_notifier)
            m_notifier->device(title, title, body);
    });
    m_deviceAccess.setOpener([](const QString &url) { QDesktopServices::openUrl(QUrl(url)); });
    connect(&m_briefs, &BriefsPage::openChat, this, [this](const QString &profile, const QString &id) { openChat(profile, id); });
    // A save from a message's menu says how it went, where you are.
    connect(&m_gbrain, &GBrainPage::saved, this, [this](bool, const QString &words) { emit notice(words); });
    // The Marketplace installs through Capabilities, for the bot it shows: a skill as any official one, a plugin in
    // Install from Git with the commit Nous reviewed.
    m_marketplace.setInstallers(
        [this](const QString &identifier, const QString &name) {
            m_capabilities.pickTab(QStringLiteral("skills"));
            m_capabilities.installSkill(identifier, name);
        },
        [this](const QString &repo, const QString &sha) {
            m_capabilities.pickTab(QStringLiteral("plugins"));
            m_capabilities.openPluginInstall();
            m_capabilities.setPluginInstallRepo(repo);
            if (!sha.isEmpty())
                m_capabilities.setPluginInstallRef(sha);
        });
    // GBrain takes the chat's place as Briefs does.
    connect(&m_gbrain, &GBrainPage::shownChanged, this, [this] {
        if (m_gbrain.shown()) {
            m_browserWatch.close();
            m_screen.close();
            m_groups.close();
            m_jobs.hide();
            m_briefs.hide();
            m_kanban.hide();
            m_tasks.hide();
            m_tiles.hide();
            m_artifacts.hide();
            m_capabilities.hide();
            m_settings.hide();
        }
    });
    // Briefs takes the chat's place as Jobs does.
    connect(&m_briefs, &BriefsPage::shownChanged, this, [this] {
        if (m_briefs.shown()) {
            m_gbrain.hide();
            m_browserWatch.close();
            m_screen.close();
            m_groups.close();
            m_jobs.hide();
            m_kanban.hide();
            m_tasks.hide();
            m_tiles.hide();
            m_artifacts.hide();
            m_capabilities.hide();
            m_settings.hide();
        }
    });
    connect(&m_jobs, &JobsPage::openInboxChat, this, [this](const QString &profile, const QString &id, const QString &title, bool running) {
        if (openChat(profile, id)) {
            m_inboxLockId = id;
            m_inboxRunningChat = running;
            m_inboxResumeIdle = !running;
            if (m_chatTitle.isEmpty() && !title.isEmpty()) {
                m_chatTitle = title;
                emit chatChanged();
            }
            emit chatViewOnlyChanged();
        }
    });
    connect(&m_groups, &GroupRooms::replied, this, [this](const QString &room, const QString &speaker, const QString &text) {
        if (m_notifier && !m_attentive)
            m_notifier->reply(m_config.name, tr("%1 in %2").arg(speaker, room), text);
    });
    connect(&m_settleTimer, &QTimer::timeout, this, &Backend::sendHeldQueued);
    connect(&m_client, &GatewayClient::statusChanged, this, [this](GatewayClient::Status status) {
        m_profilesPage.setOnline(status == GatewayClient::Status::Connected);
        // The connection's history for Diagnostics (HQ's spec 3x-diagnostics §2.2).
        switch (status) {
        case GatewayClient::Status::SigningIn:
        case GatewayClient::Status::Connecting:
            m_connections.trying();
            break;
        case GatewayClient::Status::Connected:
            m_connections.connected();
            break;
        case GatewayClient::Status::SignInFailed:
        case GatewayClient::Status::Unreachable: {
            const QString why = m_client.reason().isEmpty() ? m_client.lastError() : m_client.reason();
            m_connections.failed(why.isEmpty() ? QStringLiteral("unreachable") : why);
            Diagnostics::Log::instance().error(QStringLiteral("%1: %2").arg(m_config.name,
                m_client.lastError().isEmpty() ? why : m_client.lastError()));
            break;
        }
        case GatewayClient::Status::Disconnected:
            m_connections.stopped();
            break;
        }
        if (m_settings.diagnosticsShown())
            m_diagnostics.refresh();
        if (status != GatewayClient::Status::Connected) {
            m_presence.connectionClosed();
            m_browserWatch.connectionClosed();
            m_screen.connectionClosed();
            m_terminal.connectionClosed();
            // Whatever turn was running or ending went with the socket, and so did a held message.
            forgetTurn();
            m_historyRead = false; // read again once back, since the chat may have moved on meanwhile
            forgetServerRequests(m_config.name);
        }
        emit statusChanged();
        emit readyChanged();
        emit retryChanged();
    });
    connect(&m_client, &GatewayClient::ready, this, &Backend::onReady);
    connect(&m_client, &GatewayClient::retryChanged, this, &Backend::retryChanged);
    // A rotated Nous pair goes to the keyring at once: the refresh token it replaced is spent.
    connect(&m_client, &GatewayClient::nousTokensChanged, this, [this](const NousTokens &tokens) {
        if (m_secrets)
            m_secrets->store(m_config.name, QString::fromUtf8(tokens.toJson()));
    });
    // The network coming back is a reason to try at once, rather than wait out the countdown.
    if (QNetworkInformation::loadDefaultBackend()) {
        QNetworkInformation *network = QNetworkInformation::instance();
        m_networkDown = network->reachability() == QNetworkInformation::Reachability::Disconnected;
        connect(network, &QNetworkInformation::reachabilityChanged, this, [this](QNetworkInformation::Reachability now) {
            const bool down = now == QNetworkInformation::Reachability::Disconnected;
            if (down == m_networkDown)
                return;
            m_networkDown = down;
            emit retryChanged();
            if (!down)
                retryNow();
        });
    }
    connect(&m_client, &GatewayClient::event, this, &Backend::onEvent);
    connect(&m_prompts, &PromptModel::countChanged, this, &Backend::askingChanged);
    connect(this, &Backend::askingChanged, this, &Backend::canSteerChanged);
    // Uploads wait for the connection, and go as soon as the chat is open again.
    connect(this, &Backend::readyChanged, this, [this] {
        if (ready())
            uploadNext();
        holdReadLease();
    });
    connect(&m_reader, &ReadAloud::failed, this, [this](const QString &reason) {
        if (m_talk.active()) {
            Talk::Input in{Talk::Input::Kind::SpeechFailed};
            in.text = reason;
            m_talk.feed(in);
            return;
        }
        emit notice(Diagnostics::failed(tr("Couldn't read aloud. %1").arg(reason)));
    });
    // The bar is told a moment after things settle, not on every change.
    m_barTimer.setSingleShot(true);
    m_barTimer.setInterval(150);
    connect(&m_barTimer, &QTimer::timeout, this, &Backend::writeBar);
    for (QAbstractItemModel *model : {static_cast<QAbstractItemModel *>(&m_approvals), static_cast<QAbstractItemModel *>(&m_prompts)}) {
        connect(model, &QAbstractItemModel::rowsInserted, &m_barTimer, qOverload<>(&QTimer::start));
        connect(model, &QAbstractItemModel::rowsRemoved, &m_barTimer, qOverload<>(&QTimer::start));
    }
    connect(this, &Backend::statusChanged, &m_barTimer, qOverload<>(&QTimer::start));
    connect(this, &Backend::gatewaysChanged, &m_barTimer, qOverload<>(&QTimer::start));
    // Whatever takes an approval or a prompt away, an answer here or elsewhere or a withdrawal, takes its
    // notification too.
    // The strip follows the chat on show, a reply starting or ending, and what waits on you.
    connect(this, &Backend::chatChanged, this, &Backend::paintChatTabs);
    // By Status moves a chat when it starts working, waits on you or finishes.
    const auto repaint = [this] {
        if (m_chatsGroup == u"status" || m_chatsSort == u"status")
            paintSessions();
        else
            paintChatTabs();
    };
    connect(this, &Backend::busyChanged, this, repaint);
    connect(&m_approvals, &ApprovalModel::countChanged, this, [this, repaint] { QMetaObject::invokeMethod(this, repaint, Qt::QueuedConnection); });
    connect(&m_approvals, &QAbstractItemModel::rowsAboutToBeRemoved, this, [this](const QModelIndex &, int first, int last) {
        for (int row = first; m_notifier && row <= last; ++row)
            m_notifier->clear(QStringLiteral("approval:%1").arg(m_approvals[row].number));
    });
    connect(&m_prompts, &QAbstractItemModel::rowsAboutToBeRemoved, this, [this](const QModelIndex &, int first, int last) {
        for (int row = first; m_notifier && row <= last; ++row)
            m_notifier->clear(QStringLiteral("prompt:%1").arg(m_prompts[row].number));
    });
    connect(this, &Backend::gatewayChanged, this, &Backend::askingChanged);
    connect(&m_client, &GatewayClient::serverRequest, this,
            [this](const QJsonValue &id, const QString &method, const QJsonObject &params) {
                onServerRequest(m_config.name, id, method, params);
            });
}

Backend::~Backend() {
    if (!m_barPath.isEmpty())
        QFile::remove(m_barPath);
    // The clients' pending calls finish as they stop, and they reach into the models.
    m_client.stop();
    qDeleteAll(std::exchange(m_watches, {}));
}

QString Backend::status() const {
    if (!m_missing.isEmpty())
        return m_missing;
    switch (m_client.status()) {
    case GatewayClient::Status::Disconnected: return QStringLiteral("unreachable");
    case GatewayClient::Status::SigningIn: return QStringLiteral("signing-in");
    case GatewayClient::Status::Connecting: return QStringLiteral("connecting");
    case GatewayClient::Status::Connected: return QStringLiteral("connected");
    case GatewayClient::Status::SignInFailed: return QStringLiteral("sign-in-failed");
    case GatewayClient::Status::Unreachable: return QStringLiteral("unreachable");
    }
    return QStringLiteral("unreachable");
}

void Backend::start(const GatewayConfig &config) {
    // Bots on this computer: their program is started first if it isn't running, and its own password is the one.
    if (OwnBots::isOwn(config)) {
        m_ownBots.ensureRunning([this, config](const QString &password) {
            if (!password.isEmpty())
                start(config, password);
        });
        return;
    }
    std::optional<QString> password;
    if (m_secrets)
        password = m_secrets->lookup(config.name);
    if (!password) {
        m_config = config;
        m_capabilities.setRecoveryStore(m_secrets, config.name);
        m_connectApps.setScope(config.name);
        m_terminal.setComputerName(config.name);
        m_terminal.setGateway(config.name);
        m_missing = QStringLiteral("no-password");
        // Even without a password, the chat that was here last time is worth showing.
        paintCache();
        syncWatches();
        emit gatewayChanged();
        emit statusChanged();
        return;
    }
    start(config, *password);
}

void Backend::start(const GatewayConfig &config, const QString &secret) {
    m_client.stop();
    m_presence.reset();
    m_browserWatch.reset();
    m_screen.reset();
    m_processTimer.stop();
    m_processPolling = false;
    m_processEmpty = 0;
    ++m_processGeneration;
    m_processStates.clear();
    m_creditSeen.clear();
    m_config = config;
    // This gateway's tabs, as you left them; the history starts afresh.
    m_windowTabs = WindowTabs::read(m_windowTabsSaved.value(config.name).toArray());
    m_tabHistory = {};
    m_windowRoute.clear();
    m_capabilities.setRecoveryStore(m_secrets, config.name);
    m_connectApps.setScope(config.name);
    m_terminal.setComputerName(config.name);
    m_terminal.setGateway(config.name);
    m_missing.clear();
    // Before the socket: the last transcript is what the window has to show if this takes a while.
    paintCache();
    if (config.kind == QLatin1String("nous")) {
        const std::optional<NousTokens> tokens = NousTokens::fromJson(secret.toUtf8());
        if (!tokens) {
            m_missing = QStringLiteral("no-password");
            syncWatches();
            emit gatewayChanged();
            emit statusChanged();
            return;
        }
        m_client.setNousEndpoint(config.url, *tokens);
    } else {
        m_client.setEndpoint(config.url, config.username, secret);
    }
    syncWatches(); // the gateway in use is the window's, not a watch's
    emit gatewayChanged();
    m_client.start();
    emit statusChanged();
}

QString Backend::gatewayAddress() const {
    const QUrl &url = m_config.url;
    QString host = url.host();
    if (url.port() > 0)
        host += QLatin1Char(':') + QString::number(url.port());
    QStringList parts;
    for (const QString &part : {host, m_config.username})
        if (!part.isEmpty())
            parts.append(part);
    return parts.join(QStringLiteral(" · "));
}

QString Backend::offlineReason() const {
    if (m_client.status() == GatewayClient::Status::Connected)
        return {};
    if (m_networkDown)
        return QStringLiteral("network");
    return m_client.reason();
}

qint64 Backend::retryAt() const {
    const QDateTime next = m_client.nextRetry();
    return next.isValid() ? next.toMSecsSinceEpoch() : 0;
}

void Backend::retryNow() {
    if (m_lastForcedDial.isValid() && m_lastForcedDial.elapsed() < 1000)
        return;
    if (m_client.retryNow())
        m_lastForcedDial.start();
}

void Backend::reconnect() {
    if (!m_missing.isEmpty()) {
        if (!m_config.name.isEmpty())
            start(m_config);
        return;
    }
    // A gateway that is being tried again is dialled now; one that refused the sign-in starts over.
    if (m_client.status() == GatewayClient::Status::Unreachable) {
        retryNow();
        return;
    }
    m_client.stop();
    m_client.start();
}

QString Backend::chatViewOnlyReason() const {
    if (!m_inboxRunningChat || m_inboxLockId != m_storedId)
        return {};
    return CronInbox::viewOnlyReason(CronInbox::sessionSource(), true);
}

void Backend::maybeUnlockInboxChat() {
    if (!m_inboxRunningChat || m_inboxLockId != m_storedId)
        return;
    if (!m_inboxResumeIdle || m_busy || !m_historyRead || m_messages.count() == 0)
        return;
    m_inboxRunningChat = false;
    m_inboxResumeIdle = false;
    emit chatViewOnlyChanged();
}

void Backend::setBusy(bool busy) {
    if (m_busy == busy)
        return;
    m_busy = busy;
    m_messages.setRunning(busy);
    updateLiveStep();
    if (!busy)
        m_steerSealedText.clear();
    if (!busy && m_resyncAfterTurn) {
        m_resyncAfterTurn = false;
        readHistory();
    }
    emit busyChanged();
    emit canSteerChanged();
    showBots();
    // The reply ended: a memo sent meanwhile goes first, then the queue's oldest message, unless something holds it back.
    if (!busy && !m_memosWaiting.isEmpty()) {
        const auto next = m_memosWaiting.takeFirst();
        stageMemo(next.first, next.second);
        return;
    }
    if (!busy) {
        if (m_inboxRunningChat && m_inboxLockId == m_storedId) {
            m_inboxResumeIdle = true;
            maybeUnlockInboxChat();
        }
        drainSoon();
        // A turn can name a chat or list a new one, and start background processes.
        m_sessionsSoon.start();
        watchProcesses();
    }
}

// The bots profiles.list names, with their names and descriptions kept; `chosen` is the active one.
QList<BotModel::Bot> Backend::rosterFrom(const QJsonObject &list, QJsonObject *chosen) {
    const QString active = list.value("active").toString();
    m_botNames.clear();
    m_botDescriptions.clear();
    QList<BotModel::Bot> bots;
    for (const QJsonValue &value : list.value("profiles").toArray()) {
        const QJsonObject profile = value.toObject();
        const QString name = profile.value("name").toString();
        if (name.isEmpty())
            continue;
        const QJsonObject uiMeta = profile.value("ui_meta").toObject();
        const QJsonObject meta = uiMeta.value("hermes-bots").toObject();
        m_botDescriptions.insert(name, profile.value("description").toString());
        // HQ's name rule (spec 02 §6.1): its title, its display name, "Hermes" for the default, else the name in
        // words.
        QString shown = meta.value("title").toString().trimmed();
        if (shown.isEmpty())
            shown = meta.value("display_name").toString(profile.value("display_name").toString()).trimmed();
        if (shown.isEmpty() && name == QLatin1String("default"))
            shown = QStringLiteral("Hermes");
        if (shown.isEmpty()) {
            QStringList words = QString(name).replace(QLatin1Char('_'), QLatin1Char('-')).split(QLatin1Char('-'), Qt::SkipEmptyParts);
            for (QString &word : words)
                word[0] = word[0].toUpper();
            shown = words.join(QLatin1Char(' '));
        }
        m_botNames.insert(name, shown);
        // Its row says what its own chat said last, else what it's for (spec 02 §6.2-§6.4).
        const QJsonObject canonical = profile.value("canonical_session").toObject();
        const QString preview = canonical.value("preview").toString().trimmed();
        QString line = preview.isEmpty() ? QString() : Sessions::cleanSnippet(preview, 80).remove(QLatin1String(">>>")).remove(QLatin1String("<<<"));
        if (line.isEmpty())
            line = meta.value("description").toString(profile.value("description").toString()).trimmed();
        if (line.isEmpty())
            line = tr("No messages yet");
        BotModel::Bot entry{name, shown, canonical.value("id").toString(), line, Heads::forProfile(name, uiMeta), meta};
        entry.headRevision = profile.value("ui_meta_revisions").toObject().value("dispatch-head").toInt();
        entry.metaRevision = profile.value("ui_meta_revisions").toObject().value("hermes-bots").toInt();
        entry.savedHead = bool(Heads::parse(uiMeta.value("dispatch-head").toObject()));
        const bool said = canonical.value("message_count").isDouble() ? canonical.value("message_count").toInt() > 0 : !preview.isEmpty();
        entry.lastActive = said ? canonical.value("last_active").toDouble() : 0;
        if (entry.lastActive <= 0)
            entry.lastActive = meta.value("created").toDouble() / 1000;
        bots.append(entry);
        if (chosen->isEmpty() || name == active || profile.value("is_active").toBool())
            *chosen = profile;
    }
    return bots;
}

// The roster read again (a bot renamed or deleted on Bot Profiles); the chat in the window follows its bot.
void Backend::refreshBots(const QString &renamedFrom, const QString &renamedTo) {
    if (m_client.status() != GatewayClient::Status::Connected)
        return;
    m_client.call(QStringLiteral("profiles.list"), {}, [this, renamedFrom, renamedTo](const QJsonValue &result, const QJsonObject &error) {
        if (!error.isEmpty())
            return;
        QJsonObject chosen;
        const QList<BotModel::Bot> bots = rosterFrom(result.toObject(), &chosen);
        m_sync.pulled(result.toObject());
        m_botModel.set(bots);
        m_profilesPage.setNames(m_botNames);
        if (!renamedFrom.isEmpty() && m_profile == renamedFrom && m_botModel.find(renamedTo))
            m_profile = renamedTo;
        if (!m_botModel.find(m_profile)) {
            // The bot in the window is gone: its default takes its place.
            const QString fallback = m_botModel.find(QStringLiteral("default")) ? QStringLiteral("default") : chosen.value("name").toString();
            if (!fallback.isEmpty()) {
                m_storedId.clear();
                m_profile = fallback;
                m_botChatId = m_botModel.find(fallback) ? m_botModel.find(fallback)->chatId : QString();
                m_botName = m_botNames.value(fallback, fallback);
                emit botChanged();
                resumeChat(m_botChatId, ++m_openGeneration);
                emit chatChanged();
            }
        } else {
            m_botName = m_botNames.value(m_profile, m_profile);
            emit botChanged();
        }
        showBots();
        loadSessions();
    });
}

void Backend::onReady() {
    m_presence.connectionReady();
    m_browserWatch.connectionReady();
    m_terminal.connectionReady();
    m_screen.connectionReady();
    m_client.call(QStringLiteral("profiles.list"), {}, [this](const QJsonValue &result, const QJsonObject &error) {
        if (!error.isEmpty())
            return;
        QJsonObject chosen;
        const QList<BotModel::Bot> bots = rosterFrom(result.toObject(), &chosen);
        m_botModel.set(bots);
        m_groups.connectionReady();
        m_jobs.connectionReady();
        m_kanban.connectionReady();
        m_tasks.connectionReady();
        m_tiles.connectionReady();
        // What Artifacts found, kept per gateway beside the transcripts (none when nothing is cached, as in tests).
        m_artifacts.setStore(m_cachePath.isEmpty() || m_config.name.isEmpty() ? QString()
                             : QDir(m_cachePath + QStringLiteral("/../pages/")).absoluteFilePath(QString::fromLatin1(
                                   QCryptographicHash::hash(m_config.name.toUtf8(), QCryptographicHash::Sha1).toHex().left(16))));
        m_artifacts.connectionReady();
        // Instructions drafts that were never saved, kept the same way.
        m_profilesPage.setStore(m_cachePath.isEmpty() || m_config.name.isEmpty() ? QString()
                                : QDir(m_cachePath + QStringLiteral("/../pages/")).absoluteFilePath(QString::fromLatin1(
                                      QCryptographicHash::hash(m_config.name.toUtf8(), QCryptographicHash::Sha1).toHex().left(16))));
        // The folders chosen in Files and Review, kept the same way.
        m_workspace.setStore(m_cachePath.isEmpty() || m_config.name.isEmpty() ? QString()
                             : QDir(m_cachePath + QStringLiteral("/../pages/")).absoluteFilePath(QString::fromLatin1(
                                   QCryptographicHash::hash(m_config.name.toUtf8(), QCryptographicHash::Sha1).toHex().left(16))));
        // Another device's pins, provider names and removals come in; what waits here goes.
        m_sync.pulled(result.toObject());
        if (chosen.isEmpty())
            return;
        const QString bot = chosen.value("name").toString(QStringLiteral("default"));
        // The chat you left comes back first; a gateway that no longer has it falls back to the bot's
        // own chat in resumeChat's failure path.
        if (m_storedId.isEmpty() && !m_config.name.isEmpty()) {
            const QStringList remembered = m_rememberedChats.value(m_config.name);
            if (remembered.size() == 2 && m_botModel.find(remembered.at(0))) {
                m_profile = remembered.at(0);
                m_storedId = remembered.at(1);
            }
        }
        // Back after a drop, the chat that was open stays open, with its bot; otherwise the active bot's own.
        const bool keep = !m_storedId.isEmpty() && m_botModel.find(m_profile);
        const QString owner = keep ? m_profile : bot;
        m_botChatId = m_botModel.find(owner) ? m_botModel.find(owner)->chatId : QString();
        m_botName = m_botNames.value(owner, owner);
        emit botChanged();
        if (!keep) {
            m_profile = bot;
            // Until the chat's own info comes, the bot's model is the best guess.
            if (m_model.isEmpty() && !chosen.value("model").toString().isEmpty())
                setModelState(chosen.value("model").toString(), m_modelProvider);
        }
        resumeChat(keep ? m_storedId : m_botChatId, ++m_openGeneration);
        emit chatChanged();
        showBots();
        loadSessions();
    });
}

// HQ's one resume (spec 03, §3.1.1): the call only binds the live session, and the transcript is read over
// REST, which is the authority on what the chat holds. A chat that can't be opened gives way to the bot's own.
void Backend::resumeChat(const QString &stored, int generation) {
    QJsonObject params{{"profile", m_profile}, {"cols", 96}, {"source", "desktop"},
                       {"defer_history", true}, {"omit_messages", true}};
    if (!stored.isEmpty())
        params.insert("session_id", stored);
    m_client.call(QStringLiteral("session.resume"), params,
                  [this, stored, generation](const QJsonValue &resumed, const QJsonObject &failed) {
        if (generation != m_openGeneration)
            return; // another chat was opened meanwhile
        if (!failed.isEmpty() && !stored.isEmpty() && stored != m_botChatId) {
            emit notice(Diagnostics::failed(tr("Couldn't open that chat. %1").arg(failed.value("message").toString())));
            openBotChat();
            return;
        }
        if (failed.isEmpty()) {
            const QJsonObject result = resumed.toObject();
            adoptFences(result);
            m_sessionId = result.value("session_id").toString();
            m_storedId = stored;
            for (const char *key : {"stored_session_id", "resumed"})
                if (m_storedId.isEmpty())
                    m_storedId = result.value(QLatin1String(key)).toString();
            if (m_botChatId.isEmpty() && stored.isEmpty())
                m_botChatId = m_storedId;
            applyOpenRequests(m_config.name, m_sessionId, result);
            applyInfo(result.value("info").toObject());
            if (m_inboxRunningChat && m_inboxLockId == m_storedId) {
                m_inboxResumeIdle = !result.value("info").toObject().value("running").toBool(false);
                emit chatViewOnlyChanged();
            }
            m_browser.setChat(m_config.name, m_profile, m_storedId.isEmpty() ? m_sessionId : m_storedId);
            emit chatChanged();
            watchProcesses();
        }
        readHistory();
        readDisplayConfig();
        tellAddOnAboutCards();
        syncPending(m_config.name);
    });
}

// The newest page of the chat's stored rows replaces what was painted from the cache (spec 03, §0).
// The composer opens once it has, so a message sent now can't be painted over.
void Backend::readHistory() {
    const auto done = [this] {
        m_historyRead = true;
        emit readyChanged();
        maybeUnlockInboxChat();
    };
    if (m_storedId.isEmpty() || m_sessionId.isEmpty()) {
        done();
        return;
    }
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), m_profile);
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("24"));
    query.addQueryItem(QStringLiteral("order"), QStringLiteral("latest"));
    query.addQueryItem(QStringLiteral("include_compacted"), QStringLiteral("true"));
    const QString path = QStringLiteral("/api/sessions/%1/messages").arg(QString::fromUtf8(QUrl::toPercentEncoding(m_storedId)));
    m_client.get(path, query, [this, done](int status, const QByteArray &body) {
        const QJsonObject page = QJsonDocument::fromJson(body).object();
        // A page is the newest rows only if the gateway says so; an older one that ignores order sends
        // the oldest, and those would paint the wrong end of the chat.
        const bool latest = page.value("pagination").toObject().value("order").toString() == QLatin1String("latest");
        if (status == 200 && latest && !m_busy && m_messages.streamingRow() < 0) {
            m_rows = page.value("messages").toArray();
            QList<MessageModel::Message> messages;
            for (const Transcript::Entry &entry : Transcript::fromRows(m_rows))
                messages.append(messageFrom(entry));
            m_messages.reset(messages);
            m_historyEntries = int(messages.size());
            m_liveRows = 0;
            seedBrowserPreviews();
            if (m_sideResults.contains(sideChatKey())) {
                const QList<SideResult> pending = m_sideResults.take(sideChatKey());
                for (const SideResult &result : pending)
                    appendSideResult(result);
            }
            // A full page means the gateway may hold more before it.
            m_hasOlder = page.value("pagination").toObject().value("returned").toInt(int(m_rows.size())) >= 24;
            emit olderChanged();
            saveCache();
        }
        done();
    });
}

void Backend::loadOlder() {
    if (!m_hasOlder || m_loadingOlder || !ready() || m_rows.isEmpty())
        return;
    m_loadingOlder = true;
    emit olderChanged();
    // Offsets count back from the newest stored row, and turns here have stored rows since the first
    // page, so the page reaches a little either side, and the oldest row shown is where it joins.
    constexpr int Page = 120, Slack = 10;
    const int offset = qMax(0, int(m_rows.size()) + m_liveRows - Slack);
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), m_profile);
    query.addQueryItem(QStringLiteral("limit"), QString::number(Page + 2 * Slack));
    query.addQueryItem(QStringLiteral("offset"), QString::number(offset));
    query.addQueryItem(QStringLiteral("order"), QStringLiteral("latest"));
    query.addQueryItem(QStringLiteral("include_compacted"), QStringLiteral("true"));
    const QString path = QStringLiteral("/api/sessions/%1/messages").arg(QString::fromUtf8(QUrl::toPercentEncoding(m_storedId)));
    const QString gateway = m_config.name;
    m_client.get(path, query, [this, gateway](int status, const QByteArray &body) {
        m_loadingOlder = false;
        const QJsonObject page = QJsonDocument::fromJson(body).object();
        const QJsonArray rows = page.value("messages").toArray();
        if (status != 200 || gateway != m_config.name || m_rows.isEmpty()) {
            emit olderChanged();
            return;
        }
        // Keep only the rows before the oldest one shown; with no such row in the page there's a gap
        // that can't be placed, so no more is read.
        const QJsonValue join = m_rows.first().toObject().value("id");
        int at = -1;
        for (int i = 0; i < rows.size(); ++i)
            if (rows.at(i).toObject().value("id") == join)
                at = i;
        if (at < 0) {
            m_hasOlder = false;
            emit olderChanged();
            return;
        }
        QJsonArray all;
        for (int i = 0; i < at; ++i)
            all.append(rows.at(i));
        for (const QJsonValue &row : std::as_const(m_rows))
            all.append(row);
        m_hasOlder = at > 0 && rows.size() >= page.value("pagination").toObject().value("limit").toInt(int(rows.size()));
        if (at == 0) {
            emit olderChanged();
            return;
        }
        // The rows fold again as one, since a turn can run across the seam: what's new goes on top,
        // and the message at the seam takes its whole text.
        const QList<Transcript::Entry> entries = Transcript::fromRows(all);
        const int added = int(entries.size()) - m_historyEntries;
        if (added >= 0 && m_historyEntries <= m_messages.count()) {
            if (added < int(entries.size()) && m_historyEntries > 0) {
                const Transcript::Entry &seam = entries.at(added);
                if (m_messages.at(0).text != seam.text)
                    m_messages.update(0, seam.text, false);
                if (m_messages.at(0).steps != seam.steps)
                    m_messages.setSteps(0, seam.steps);
            }
            for (int i = added - 1; i >= 0; --i)
                m_messages.insert(0, messageFrom(entries.at(i)));
            m_historyEntries = int(entries.size());
            m_rows = all;
        }
        emit olderChanged();
    });
}

void Backend::syncPending(const QString &gateway) {
    GatewayClient *client = clientFor(gateway);
    if (!client)
        return;
    const QString session = sessionFor(gateway);
    if (session.isEmpty())
        return;
    const QJsonObject params{{"session_id", session}, {"profile", profileFor(gateway)}};
    client->call(QStringLiteral("approval.pending"), params, [this, gateway](const QJsonValue &result, const QJsonObject &error) {
        if (!error.isEmpty())
            return;
        QSet<QString> live;
        for (const QJsonValue &value : result.toObject().value("approvals").toArray()) {
            const QJsonObject params = value.toObject();
            live.insert(params.value("request_id").toString());
            if (m_approvals.rowOfRequest(gateway, params.value("request_id").toString()) < 0
                && !answeredHere(gateway, params.value("request_id")))
                addApproval(gateway, QJsonValue(), params);
        }
        // Answered elsewhere, or withdrawn, while we were away.
        for (int row = m_approvals.count() - 1; row >= 0; --row) {
            const QJsonValue asked = m_approvals[row].serverRequestId;
            if (m_approvals[row].gateway == gateway && (asked.isUndefined() || asked.isNull())
                && !live.contains(m_approvals[row].requestId))
                m_approvals.removeAt(row);
        }
    });
}

namespace {
// Auto's guidance, ahead of the words only the model sees (prompt.submit's api_text). The chat shows what
// was typed. The whole note goes once per chat; after that its first line, the tag, is enough.
const char AutoNote[] =
    "[Lookout Auto]\n"
    "[This tag marks a request sent from Lookout in Auto mode. Apply this guidance only to tagged requests, "
    "this one included, and follow the user's instructions and this agent's rules first. Answer quick questions "
    "directly. For longer work that can run on its own, if delegate_task can deliver in the background, hand it "
    "off with the goal and the constraints, say so briefly, and end the turn without polling. Keep approvals in "
    "this chat. Answer other questions while that work runs. For a correction or a stop, find the helper it is "
    "about and steer or stop it. Ask when something is unclear. Report a change only once a tool confirms it.]";

QString normalMode(const QString &mode) {
    return mode == QLatin1String("steer") || mode == QLatin1String("queue") ? mode : QStringLiteral("auto");
}

bool unsupported(const QJsonObject &error) {
    const int code = error.value("code").toInt();
    return code == 4010 || code == -32601;
}

// A refusal's reason code, as a sentence: the code names stay out of the notice where plain words do.
QString modelRefusal(const QString &reason) {
    if (reason == QLatin1String("model_resolution_failed"))
        return Backend::tr("That model isn't available from that provider.");
    if (reason == QLatin1String("revision_conflict") || reason == QLatin1String("stale_generation"))
        return Backend::tr("The chat changed at the same time. Try again.");
    return reason;
}
} // namespace

bool Backend::send(const QString &text, const QString &mode) {
    if (!chatViewOnlyReason().isEmpty())
        return false;
    const QString trimmed = text.trimmed();
    const bool withFiles = m_tray.count() > 0;
    if ((trimmed.isEmpty() && !withFiles) || !ready())
        return false;
    if (m_threadAnchorKey != 0 && !trimmed.isEmpty() && !withFiles) {
        // Reply in thread marked this send: it starts the thread, and the main reply goes on.
        const int anchor = m_threadAnchorKey;
        m_threadAnchorKey = 0;
        touchThreads();
        return startThread(trimmed, anchor);
    }
    // A typed /command runs on the gateway at once, not as a message to the bot, whatever mode is chosen:
    // nothing joins the queue as words (HQ's spec 3x-composer, §8.4).
    if (!withFiles && QueueModel::isSlashCommand(trimmed)) {
        runSlash(trimmed);
        return true;
    }
    if (withFiles) {
        // Only once every photo and file is on the gateway; then they go with the words, never into a
        // running reply (spec 1x-attachments, §6.4).
        if (!m_tray.ready())
            return false;
        const QList<Attachments::Draft> drafts = m_tray.take();
        if (m_busy || m_interrupted || !m_queue.isEmpty() || m_steer.active) {
            QJsonArray queued;
            for (const Attachments::Draft &draft : drafts)
                queued.append(draft.toJson());
            m_queue.add(trimmed, false, queued);
            m_queue.setPaused(false);
            saveCache();
            drainHead();
            return true;
        }
        deliverWithAttachments(trimmed, drafts, false);
        return true;
    }
    const QString chosen = normalMode(mode.isEmpty() ? m_sendMode : mode);
    if (m_busy) {
        // Plain words go into the running reply, unless Queue is chosen or the reply can't take them now.
        if (chosen != QLatin1String("queue") && canSteer() && QueueModel::steerable(trimmed)) {
            steer(trimmed, {});
            return true;
        }
        m_queue.add(trimmed);
        m_queue.setPaused(false); // a new message is new intent: a pause left by Stop doesn't hold it back
        saveCache();
        return true;
    }
    if (!m_queue.isEmpty() || m_steer.active) {
        // Older messages still wait: this one goes after them.
        m_queue.add(trimmed);
        m_queue.setPaused(false);
        saveCache();
        drainHead();
        return true;
    }
    deliver(trimmed, chosen == QLatin1String("auto") && !QueueModel::isSlashCommand(trimmed), false);
    return true;
}

QString Backend::alternateMode() const {
    return m_sendMode == QLatin1String("queue") ? QStringLiteral("steer") : QStringLiteral("queue");
}

void Backend::runSlash(const QString &command, bool shown) {
    const auto [name, arg] = Slash::parse(command);
    if (name.isEmpty()) {
        m_messages.append({QStringLiteral("error"), tr("Type a command after the slash."), false});
        return;
    }
    const auto say = [this, shown](const QString &name, const QString &text) {
        if (text.isEmpty())
            return;
        m_messages.append(MessageModel::Message{QStringLiteral("slash"), shown ? QStringLiteral("/") + name + u'\n' + text : text, false});
        saveCache();
    };
    // /new is the app's own: a fresh chat with this bot.
    if (name == QLatin1String("new") || name == QLatin1String("reset") || name == QLatin1String("clear")) {
        if (!newChat())
            m_messages.append({QStringLiteral("error"), tr("Couldn’t start a new chat with this bot."), false});
        else if (!arg.isEmpty())
            emit prefill(arg);
        return;
    }
    if (name == QLatin1String("profile")) {
        if (arg.isEmpty())
            say(name, tr("This chat is with %1.").arg(botName().trimmed().isEmpty() ? QStringLiteral("Hermes") : botName().trimmed()));
        else
            say(name, tr("To talk to another bot, pick it from Bots."));
        return;
    }
    if (name == QLatin1String("skin")) {
        say(name, tr("Lookout follows your Omarchy theme."));
        return;
    }
    if (name == QLatin1String("wake")) {
        say(name, tr("The wake word isn’t available in Lookout yet."));
        return;
    }
    if (name == QLatin1String("voice")) {
        say(name, tr("Voice conversations aren’t available in Lookout yet."));
        return;
    }
    if (name == QLatin1String("browser")) {
        say(name, tr("/browser manages a Chromium-family browser on the gateway host — only available when connected to a local gateway."));
        return;
    }
    static const QSet<QString> unavailable{QStringLiteral("journey"), QStringLiteral("learning"), QStringLiteral("memory-graph"),
                                            QStringLiteral("pet"), QStringLiteral("hatch"), QStringLiteral("generate-pet"),
                                            QStringLiteral("battery"), QStringLiteral("palette")};
    if (unavailable.contains(name)) {
        say(name, tr("/%1 isn’t available in Lookout yet.").arg(name));
        return;
    }
    if (name == QLatin1String("resume") || name == QLatin1String("sessions") || name == QLatin1String("switch")) {
        if (arg.isEmpty()) {
            emit chatListRequested();
            return;
        }
        m_resumeWords = arg;
        m_resumePrefix = shown ? QStringLiteral("/") + name + u'\n' : QString();
        if (m_sessionRows.isEmpty() && !m_sessionsLoading)
            loadSessions();
        else if (!m_sessionsLoading)
            finishResume();
        return;
    }
    if (name == QLatin1String("branch") || name == QLatin1String("fork")) {
        runBranchSlash(name, arg, shown);
        return;
    }
    if (name == QLatin1String("compress") || name == QLatin1String("compact")) {
        runCompressSlash(name, arg, shown);
        return;
    }
    if (name == QLatin1String("btw")) {
        runSideSlash(name, QStringLiteral("btw"), arg, shown);
        return;
    }
    if (name == QLatin1String("bg") || name == QLatin1String("background")) {
        runSideSlash(name, QStringLiteral("background"), arg, shown);
        return;
    }
    if (name == QLatin1String("queue") || name == QLatin1String("q")) {
        runQueueSlash(name, arg, shown);
        return;
    }
    runGatewaySlash(name, arg, command, shown);
}

void Backend::runGatewaySlash(const QString &name, const QString &arg, const QString &command, bool shown) {
    const QString title = QStringLiteral("/") + name;
    m_messages.append({QStringLiteral("slash"), shown ? title + QStringLiteral("\n") + tr("Running…") : tr("Running…"), false});
    const int key = m_messages.at(m_messages.count() - 1).key;
    const auto finish = [this, key, title, shown](const QString &output) {
        const int row = m_messages.rowOfKey(key);
        if (row < 0)
            return;
        if (output.isEmpty()) {
            m_messages.remove(row);
            return;
        }
        m_messages.update(row, shown ? title + QStringLiteral("\n") + output : output, false);
        saveCache();
    };
    const auto directive = [this, name, arg, finish](const QJsonObject &d) {
        const QString type = d.value("type").toString();
        if (type == QLatin1String("exec") || type == QLatin1String("plugin")) {
            finish(d.value("output").toString(tr("(no output)")));
            return;
        }
        if (type == QLatin1String("alias")) {
            finish({});
            const QString target = d.value("target").toString(name);
            runSlash(QStringLiteral("/") + target + (arg.isEmpty() ? QString() : u' ' + arg), false);
            return;
        }
        const QString notice = d.value("notice").toString().trimmed();
        const QString message = d.value("message").toString().trimmed();
        if (type == QLatin1String("prefill")) {
            finish(notice);
            if (!message.isEmpty())
                emit prefill(d.value("message").toString()); // as given: a space at its end is where you type on
            return;
        }
        if (message.isEmpty()) {
            finish(QStringLiteral("/%1: %2").arg(name, type == QLatin1String("skill") ? tr("the skill sent nothing") : tr("nothing to send")));
            return;
        }
        // A skill's message goes to the bot as any message does; the bubble shows the command, not its body.
        const QString display = d.value("display").toString().trimmed();
        finish(notice);
        sendFromCommand(message, display.isEmpty() ? QStringLiteral("/") + name + (arg.isEmpty() ? QString() : u' ' + arg) : display);
    };
    const QString line = command.trimmed().mid(1);
    m_client.call(QStringLiteral("slash.exec"),
                  QJsonObject{{"session_id", m_sessionId}, {"command", line}, {"profile", m_profile},
                              {"ask_owner", QStringLiteral("slash:") + QUuid::createUuid().toString(QUuid::WithoutBraces)}},
                  [this, name, arg, finish, directive](const QJsonValue &result, const QJsonObject &error) {
        if (error.isEmpty()) {
            const QJsonObject answer = result.toObject();
            if (answer.value("type").isString() && !answer.value("type").toString().isEmpty()) {
                directive(answer);
                return;
            }
            QString output = answer.value("output").toString();
            if (output.isEmpty())
                output = QStringLiteral("/%1: %2").arg(name, tr("no output"));
            const QString warning = answer.value("warning").toString();
            finish(warning.isEmpty() ? output : tr("Warning: %1").arg(warning) + u'\n' + output);
            return;
        }
        // Skills, sends and aliases can need command.dispatch; slash.exec's error is kept for the answer.
        const QString execError = error.value("message").toString();
        const bool execMissing = error.value("code").toInt() == -32601;
        m_client.call(QStringLiteral("command.dispatch"),
                      QJsonObject{{"name", name}, {"arg", arg}, {"session_id", m_sessionId}, {"profile", m_profile}},
                      [name, execError, execMissing, finish, directive](const QJsonValue &result, const QJsonObject &error) {
            if (error.isEmpty() && result.toObject().value("type").isString()) {
                directive(result.toObject());
                return;
            }
            if (name == QLatin1String("handoff")
                && (execMissing || error.value("code").toInt() == -32601
                    || execError.contains(QLatin1String("unknown command"), Qt::CaseInsensitive)
                    || error.value("message").toString().contains(QLatin1String("not a command"), Qt::CaseInsensitive))) {
                finish(Diagnostics::failed(tr("/handoff isn’t available on this gateway.")));
                return;
            }
            const QString reason = error.isEmpty() ? tr("the gateway’s answer couldn’t be read") : execError.isEmpty() ? error.value("message").toString() : execError;
            finish(Diagnostics::failed(tr("Couldn’t run /%1: %2").arg(name, reason)));
        });
    });
}

void Backend::runQueueSlash(const QString &name, const QString &arg, bool shown) {
    const auto say = [this, name, shown](const QString &text) {
        if (text.isEmpty())
            return;
        m_messages.append(MessageModel::Message{QStringLiteral("slash"), shown ? QStringLiteral("/") + name + u'\n' + text : text, false});
        saveCache();
    };
    const auto preview = [](const QString &text) {
        const QString flat = text.simplified();
        return flat.size() > 80 ? flat.left(80) + QStringLiteral("...") : flat;
    };
    const auto list = [this, &say, &preview] {
        if (m_queue.isEmpty()) {
            say(tr("The queue is empty."));
            return;
        }
        QStringList lines;
        int number = 1;
        for (const QueueModel::Item &item : m_queue.items())
            lines << QStringLiteral("%1. %2").arg(number++).arg(preview(item.text));
        say(lines.join(u'\n'));
    };
    const auto enqueue = [this, &say, &preview](const QString &prompt) {
        const QString text = prompt.trimmed();
        if (text.isEmpty()) {
            say(tr("Use /queue add <prompt>."));
            return;
        }
        say(tr("Queued: %1").arg(preview(text)));
        send(text, QStringLiteral("queue"));
    };
    const auto usage = [&say] {
        say(tr("Type a prompt after /queue, or use list, edit N <prompt>, rm N, move A B or clear."));
    };
    const auto index = [](const QString &token, bool *ok) {
        const QString t = token.trimmed();
        bool number = !t.isEmpty();
        for (const QChar c : t)
            number = number && c.isDigit();
        const int value = number ? t.toInt(ok) : 0;
        if (!number)
            *ok = false;
        return value;
    };

    const QString payload = arg.trimmed();
    if (payload.isEmpty()) {
        list();
        return;
    }
    const int space = payload.indexOf(QRegularExpression(QStringLiteral("\\s")));
    const QString verb = (space < 0 ? payload : payload.left(space)).toLower();
    const QString rest = space < 0 ? QString() : payload.mid(space + 1).trimmed();
    if (verb == QLatin1String("add")) {
        if (rest.isEmpty())
            say(tr("Use /queue add <prompt>."));
        else
            enqueue(rest);
        return;
    }
    const bool listVerb = verb == QLatin1String("list") || verb == QLatin1String("ls") || verb == QLatin1String("show");
    const bool clearVerb = verb == QLatin1String("clear");
    const bool editVerb = verb == QLatin1String("edit") || verb == QLatin1String("set");
    const bool removeVerb = verb == QLatin1String("rm") || verb == QLatin1String("remove") || verb == QLatin1String("delete")
                            || verb == QLatin1String("del") || verb == QLatin1String("pop");
    const bool moveVerb = verb == QLatin1String("move");
    // Like Hermes: a verb stands alone (or an index follows it) to manage the queue; anything else is a prompt.
    bool management = false;
    if (listVerb || clearVerb)
        management = rest.isEmpty();
    else if (editVerb || removeVerb || moveVerb) {
        const int gap = rest.indexOf(QRegularExpression(QStringLiteral("\\s")));
        const QString first = gap < 0 ? rest : rest.left(gap);
        bool digits = !first.isEmpty();
        for (const QChar c : first)
            digits = digits && c.isDigit();
        management = rest.isEmpty() || digits;
    }
    if (!management) {
        enqueue(payload);
        return;
    }
    if (listVerb) {
        list();
        return;
    }
    if (clearVerb) {
        const int cleared = m_queue.count();
        m_queue.clear();
        saveCache();
        say(tr("Cleared the queue (%1).").arg(cleared));
        return;
    }
    if (editVerb) {
        const int gap = rest.indexOf(QRegularExpression(QStringLiteral("\\s")));
        bool valid = false;
        const int number = gap < 0 ? 0 : index(rest.left(gap), &valid);
        const QString text = gap < 0 ? QString() : rest.mid(gap + 1).trimmed();
        if (!valid || number < 1 || text.isEmpty()) {
            say(tr("Use /queue edit N <prompt>."));
            return;
        }
        if (number > m_queue.count()) {
            say(tr("There is no queued message %1.").arg(number));
            return;
        }
        const QueueModel::Item item = m_queue.items().at(number - 1);
        if (item.id == m_queue.sendingId()) {
            say(tr("Message %1 has already started.").arg(number));
            return;
        }
        m_queue.setText(item.id, text);
        saveCache();
        say(tr("Updated %1: %2").arg(number).arg(preview(text)));
        drainSoon();
        return;
    }
    if (removeVerb) {
        const QStringList bits = rest.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
        bool valid = false;
        const int number = bits.size() == 1 ? index(bits.first(), &valid) : 0;
        if (!valid) {
            say(tr("Use /queue rm N."));
            return;
        }
        if (number < 1 || number > m_queue.count()) {
            say(tr("There is no queued message %1.").arg(number));
            return;
        }
        const QueueModel::Item item = m_queue.items().at(number - 1);
        if (item.id == m_queue.sendingId()) {
            say(tr("Message %1 has already started.").arg(number));
            return;
        }
        m_queue.remove(item.id);
        saveCache();
        say(tr("Removed %1: %2").arg(number).arg(preview(item.text)));
        drainSoon();
        return;
    }
    if (moveVerb) {
        const QStringList bits = rest.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
        bool validFrom = false, validTo = false;
        const int from = bits.size() == 2 ? index(bits.at(0), &validFrom) : 0;
        const int to = bits.size() == 2 ? index(bits.at(1), &validTo) : 0;
        if (!validFrom || !validTo) {
            say(tr("Use /queue move A B."));
            return;
        }
        if (from < 1 || from > m_queue.count() || to < 1 || to > m_queue.count()) {
            say(tr("Can’t move message %1 to %2.").arg(from).arg(to));
            return;
        }
        m_queue.move(from - 1, to - 1);
        saveCache();
        say(tr("Moved %1 to %2.").arg(from).arg(to));
        drainSoon();
        return;
    }
}

void Backend::runBranchSlash(const QString &name, const QString &title, bool shown) {
    const QString profile = m_profile;
    const QString session = m_sessionId;
    const auto start = [this, name, title, shown, profile, session](int count) {
        if (count <= 0) {
            m_messages.append(MessageModel::Message{QStringLiteral("slash"),
                                                    shown ? QStringLiteral("/") + name + u'\n'
                                                           + Diagnostics::failed(tr("Couldn't branch the chat. %1").arg(tr("This chat has no messages yet.")))
                                                          : Diagnostics::failed(tr("Couldn't branch the chat. %1").arg(tr("This chat has no messages yet."))),
                                                    false});
            saveCache();
            return;
        }
        m_messages.append(MessageModel::Message{QStringLiteral("slash"),
                                                shown ? QStringLiteral("/") + name + u'\n' + tr("Running…") : tr("Running…"), false});
        const int key = m_messages.at(m_messages.count() - 1).key;
        saveCache();
        QJsonObject params{{"session_id", session}, {"count", count}, {"profile", profile}};
        if (!title.trimmed().isEmpty())
            params.insert("title", title.trimmed());
        m_client.call(QStringLiteral("session.branch"), params,
                      [this, key, name, shown, profile](const QJsonValue &result, const QJsonObject &error) {
            const int row = m_messages.rowOfKey(key);
            const QJsonObject made = result.toObject();
            const QString stored = made.value("stored_session_id").toString(made.value("session_id").toString());
            if (!error.isEmpty() || stored.isEmpty()) {
                const int code = error.value("code").toInt();
                const QString reason = code == -32601 ? tr("Your gateway can't branch chats.") : error.value("message").toString();
                const QString text = Diagnostics::failed(tr("Couldn't branch the chat. %1").arg(reason));
                if (row >= 0) {
                    m_messages.update(row, shown ? QStringLiteral("/") + name + u'\n' + text : text, false);
                    saveCache();
                }
                return;
            }
            const QString done = tr("Branched to a new chat.");
            if (row >= 0) {
                m_messages.update(row, shown ? QStringLiteral("/") + name + u'\n' + done : done, false);
                saveCache();
            }
            openChat(profile, stored);
            loadSessions();
        });
    };
    if (!m_hasOlder) {
        int count = 0;
        for (const MessageModel::Message &message : m_messages.all())
            if ((message.kind == QLatin1String("user") || message.kind == QLatin1String("assistant")) && !message.text.trimmed().isEmpty())
                ++count;
        start(count);
        return;
    }
    // Older messages aren't on screen, so count the stored chat's words.
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), profile);
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("500"));
    query.addQueryItem(QStringLiteral("offset"), QStringLiteral("0"));
    query.addQueryItem(QStringLiteral("include_compacted"), QStringLiteral("true"));
    const QString path = QStringLiteral("/api/sessions/%1/messages").arg(QString::fromUtf8(QUrl::toPercentEncoding(m_storedId)));
    m_client.get(path, query, [this, start, name, shown](int status, const QByteArray &body) {
        if (status != 200) {
            const QString text = Diagnostics::failed(tr("Couldn't branch the chat. %1").arg(tr("The chat's messages couldn't be read.")));
            m_messages.append(MessageModel::Message{QStringLiteral("slash"),
                                                    shown ? QStringLiteral("/") + name + u'\n' + text : text, false});
            saveCache();
            return;
        }
        int count = 0;
        for (const Transcript::Entry &entry : Transcript::fromRows(QJsonDocument::fromJson(body).object().value("messages").toArray()))
            if ((entry.kind == QLatin1String("user") || entry.kind == QLatin1String("assistant")) && !entry.text.trimmed().isEmpty())
                ++count;
        start(count);
    });
}

void Backend::runCompressSlash(const QString &name, const QString &topic, bool shown) {
    if (m_busy) {
        const QString wait = tr("Wait for this reply to finish, then compress.");
        m_messages.append(MessageModel::Message{QStringLiteral("slash"), shown ? QStringLiteral("/") + name + u'\n' + wait : wait, false});
        saveCache();
        return;
    }
    if (m_compressing.contains(m_sessionId))
        return;
    m_compressing.insert(m_sessionId);
    const QString running = topic.isEmpty() ? tr("Compressing context…") : tr("Compressing context for: %1…").arg(topic);
    m_messages.append(MessageModel::Message{QStringLiteral("slash"), shown ? QStringLiteral("/") + name + u'\n' + running : running, false});
    const int key = m_messages.at(m_messages.count() - 1).key;
    saveCache();
    QJsonObject params{{"session_id", m_sessionId}, {"profile", m_profile}};
    if (!topic.isEmpty())
        params.insert("focus_topic", topic);
    const QString session = m_sessionId;
    m_client.call(QStringLiteral("session.compress"), params,
                  [this, key, name, topic, shown, session](const QJsonValue &result, const QJsonObject &error) {
        m_compressing.remove(session);
        const int row = m_messages.rowOfKey(key);
        const auto finish = [&](const QString &output) {
            if (row < 0)
                return;
            if (output.isEmpty()) {
                m_messages.remove(row);
                return;
            }
            m_messages.update(row, shown ? QStringLiteral("/") + name + u'\n' + output : output, false);
            saveCache();
        };
        if (!error.isEmpty()) {
            const int code = error.value("code").toInt();
            if (code == -32601) {
                if (row >= 0)
                    m_messages.remove(row);
                runGatewaySlash(name, topic, QStringLiteral("/") + name + (topic.isEmpty() ? QString() : u' ' + topic), shown);
                return;
            }
            if (code == 4009) {
                finish(tr("Wait for this reply to finish, then compress."));
                return;
            }
            if (code == -2) {
                finish(Diagnostics::failed(tr("Couldn’t compress: your gateway didn’t answer in time.")));
                return;
            }
            QString message = error.value("message").toString().simplified();
            if (message.size() > 160)
                message = message.left(159) + QChar(0x2026);
            finish(Diagnostics::failed(tr("Couldn’t compress: %1").arg(message)));
            return;
        }
        const QJsonObject answer = result.toObject();
        const QString status = answer.value("status").toString();
        if (status == QLatin1String("pending")) {
            finish(tr("Compression is still running in the background."));
            return;
        }
        if (status == QLatin1String("preview")) {
            QStringList lines;
            for (const QJsonValue &value : answer.value("lines").toArray())
                if (value.isString())
                    lines << value.toString();
            finish(lines.join(QLatin1Char('\n')));
            return;
        }
        if (answer.value("lock_held").toBool()) {
            const QString stated = answer.value("message").toString().trimmed();
            finish(stated.isEmpty() ? tr("Another compression is already running for this chat.") : stated);
            return;
        }
        const QJsonObject summary = answer.value("summary").toObject();
        const QString headline = summary.value("headline").toString().trimmed();
        if (status == QLatin1String("aborted") || summary.value("aborted").toBool()) {
            finish(headline.isEmpty() ? tr("Compression was stopped.") : headline);
            return;
        }
        const int removed = answer.value("removed").toInt();
        if (summary.value("noop").toBool() || (headline.isEmpty() && removed == 0)) {
            finish(headline.isEmpty() ? tr("Nothing to compress.") : headline);
            return;
        }
        if (!headline.isEmpty()) {
            QStringList lines{headline};
            const QString tokens = summary.value("token_line").toString().trimmed();
            const QString note = summary.value("note").toString().trimmed();
            if (!tokens.isEmpty())
                lines << tokens;
            if (!note.isEmpty())
                lines << note;
            finish(lines.join(QLatin1Char('\n')));
            return;
        }
        const QString hostOutput = answer.value("host_ack").toObject().value("output").toString().trimmed();
        if (!hostOutput.isEmpty()) {
            finish(hostOutput);
            return;
        }
        if (removed > 0) {
            finish(removed == 1 ? tr("Compressed 1 message.") : tr("Compressed %1 messages.").arg(removed));
            return;
        }
        finish(tr("Nothing to compress."));
    }, m_compressTimeoutMs);
}

void Backend::runSideSlash(const QString &name, const QString &kind, const QString &text, bool shown) {
    if (text.trimmed().isEmpty()) {
        const QString usage = kind == QLatin1String("btw")
            ? tr("Type a question after /btw. It's answered from this chat so far, without interrupting it.")
            : tr("Type a task after /bg. It runs in a separate session, and the result shows here when it's done.");
        m_messages.append(MessageModel::Message{QStringLiteral("slash"), shown ? QStringLiteral("/") + name + u'\n' + usage : usage, false});
        saveCache();
        return;
    }
    const QString start = kind == QLatin1String("btw") ? tr("Asking on the side… the answer will show here.")
                                                       : tr("Started in the background. Keep chatting; the result will show here when it's done.");
    m_messages.append(MessageModel::Message{QStringLiteral("slash"), shown ? QStringLiteral("/") + name + u'\n' + start : start, false});
    const int key = m_messages.at(m_messages.count() - 1).key;
    saveCache();
    const QString chat = sideChatKey();
    m_client.call(kind == QLatin1String("btw") ? QStringLiteral("prompt.btw") : QStringLiteral("prompt.background"),
                  QJsonObject{{"session_id", m_sessionId}, {"text", text}, {"profile", m_profile}},
                  [this, key, name, kind, text, shown, chat](const QJsonValue &result, const QJsonObject &error) {
        const int row = m_messages.rowOfKey(key);
        const auto finish = [&](const QString &output) {
            if (row < 0)
                return;
            if (output.isEmpty()) {
                m_messages.remove(row);
                return;
            }
            m_messages.update(row, shown ? QStringLiteral("/") + name + u'\n' + output : output, false);
            saveCache();
        };
        if (!error.isEmpty()) {
            if (error.value("code").toInt() == -32601) {
                if (row >= 0)
                    m_messages.remove(row);
                runGatewaySlash(name, text, QStringLiteral("/") + name + u' ' + text, shown);
                return;
            }
            const QString message = error.value("message").toString();
            finish(Diagnostics::failed(kind == QLatin1String("btw") ? tr("Couldn’t ask: %1").arg(message)
                                                                   : tr("Couldn't start the background task: %1").arg(message)));
            return;
        }
        const QString taskId = result.toObject().value("task_id").toString();
        if (taskId.isEmpty()) {
            finish(Diagnostics::failed(kind == QLatin1String("btw") ? tr("Couldn’t ask: the gateway sent no task id.")
                                                                   : tr("Couldn't start the background task: the gateway sent no task id.")));
            return;
        }
        m_sideTasks.insert(taskId, SideTask{kind, text, chat, key});
    });
}

QString Backend::sideChatKey() const {
    return m_profile + u'\n' + (m_storedId.isEmpty() ? m_sessionId : m_storedId);
}

MessageModel::Message Backend::messageFrom(const Transcript::Entry &entry) const {
    if (entry.kind != QLatin1String("cron"))
    {
        MessageModel::Message message{entry.kind, entry.text, false, entry.steps, entry.rowId, 0, entry.reactions, entry.attachments};
        message.at = entry.at;
        return message;
    }
    // A scheduled job's run: its bot is the one the job is named after, else this chat's.
    QString bot = Cron::botFor(entry.job, m_botNames);
    if (bot.isEmpty())
        bot = m_botName;
    MessageModel::Message message{QStringLiteral("cron"), Cron::title(entry.job, bot, entry.text), false, {}, entry.rowId};
    message.sideBody = entry.text;
    return message;
}

void Backend::appendSideResult(const SideResult &result) {
    MessageModel::Message message{result.kind, result.title, false};
    message.sideBody = result.body;
    message.sideOpen = result.open;
    m_messages.append(message);
}

void Backend::onSideComplete(const QString &type, const QJsonObject &payload) {
    Q_UNUSED(type);
    const QString taskId = payload.value("task_id").toString();
    auto found = m_sideTasks.find(taskId);
    if (found == m_sideTasks.end())
        return;
    const SideTask task = *found;
    m_sideTasks.erase(found);
    const QString raw = payload.value("text").toString();
    const bool failed = raw.startsWith(QLatin1String("error:"));
    const QString text = failed ? raw.mid(6).trimmed() : raw.trimmed();
    const QString question = payload.value("question").toString().trimmed();
    const QString shown = question.isEmpty() ? task.shown : question;
    SideResult result;
    result.kind = task.kind;
    result.open = task.kind == QLatin1String("btw");
    if (task.kind == QLatin1String("btw"))
        result.title = failed ? tr("Couldn’t answer: %1").arg(shown) : tr("By the way: %1").arg(shown);
    else
        result.title = failed ? tr("Background task failed: %1").arg(shown) : tr("Background task finished: %1").arg(shown);
    result.body = failed ? text : (text.isEmpty() ? tr("No answer came back.") : raw.trimmed());
    if (task.chatKey == sideChatKey()) {
        const int row = m_messages.rowOfKey(task.key);
        if (row >= 0)
            m_messages.remove(row);
        appendSideResult(result);
        saveCache();
    } else {
        m_sideResults[task.chatKey].append(result);
    }
}

void Backend::finishResume() {
    if (m_resumeWords.isEmpty())
        return;
    const QString words = m_resumeWords;
    const QString prefix = m_resumePrefix;
    m_resumeWords.clear();
    m_resumePrefix.clear();
    const QString needle = words.toLower();
    const QString profile = m_profile.isEmpty() ? QStringLiteral("default") : m_profile;
    QList<const Sessions::Row *> rows;
    for (const Sessions::Row &row : std::as_const(m_sessionRows)) {
        const QString owner = row.profile.isEmpty() ? QStringLiteral("default") : row.profile;
        if (owner == profile)
            rows << &row;
    }
    const Sessions::Row *hit = nullptr;
    for (const Sessions::Row *row : std::as_const(rows))
        if (row->id.compare(needle, Qt::CaseInsensitive) == 0) {
            hit = row;
            break;
        }
    if (!hit)
        for (const Sessions::Row *row : std::as_const(rows))
            if (row->title.contains(words, Qt::CaseInsensitive)) {
                hit = row;
                break;
            }
    if (!hit)
        for (const Sessions::Row *row : std::as_const(rows))
            if (row->preview.contains(words, Qt::CaseInsensitive)) {
                hit = row;
                break;
            }
    if (hit) {
        openChat(hit->profile.isEmpty() ? profile : hit->profile, hit->id);
        return;
    }
    m_messages.append(MessageModel::Message{QStringLiteral("slash"), prefix + tr("No chat matches “%1”.").arg(words), false});
    saveCache();
}

void Backend::sendFromCommand(const QString &message, const QString &display) {
    if (m_busy || m_interrupted || !m_queue.isEmpty() || m_steer.active) {
        // It waits behind the running reply; it is never steered into it.
        m_queue.add(message);
        m_queue.setPaused(false);
        saveCache();
        drainHead();
        return;
    }
    deliver(message, false, false, display);
}

void Backend::deliver(const QString &text, bool autoNote, bool queued, const QString &shown) {
    m_reader.stop(); // a new message stops a reply being read
    m_messages.append({QStringLiteral("user"), shown.isEmpty() ? text : shown, false});
    const int key = m_messages.at(m_messages.count() - 1).key;
    saveCache();
    setBusy(true);
    if (m_interrupted) {
        // The stopped turn is still ending on the gateway. Sent now, the message would become a
        // correction of that turn and its last frames would land under this one, so it waits for the
        // turn's end, or for the settle timer (HQ's spec 04, §5.4).
        m_held = text;
        m_heldAuto = autoNote;
        m_heldKey = key;
        m_heldRow = m_messages.count() - 1;
        return;
    }
    submit(text, queued, autoNote, key);
}

void Backend::submit(const QString &text, bool queued, bool autoNote, int key, const QJsonObject &extra) {
    // Every admission names itself: a prompt.submit without a submission id is refused outright, and a
    // retried send with the same one is answered by its receipt instead of running a second turn.
    QJsonObject params{{"session_id", m_sessionId}, {"text", text}, {"profile", m_profile},
                       {"submission_id", QUuid::createUuid().toString(QUuid::WithoutBraces)}};
    for (auto it = extra.begin(); it != extra.end(); ++it)
        params.insert(it.key(), it.value());
    if (queued)
        params.insert("queued", true); // Held for the next turn, never a correction of this one.
    if (std::exchange(m_talkInterrupted, false))
        params.insert("interrupted", true); // spoken words that cut the reply off (spec 3x-talk, §3.6)
    const QJsonObject spoken = std::exchange(m_talkExtra, {});
    for (auto it = spoken.begin(); it != spoken.end(); ++it)
        params.insert(it.key(), it.value());
    const QString chat = m_storedId.isEmpty() ? m_sessionId : m_storedId;
    const bool noted = m_autoNoted.contains(chat);
    if (autoNote) {
        const QString note = QString::fromUtf8(AutoNote);
        params.insert("api_text", (noted ? note.section('\n', 0, 0) : note) + QStringLiteral("\n\n") + text);
    }
    m_awaitingStart = true;
    m_armed.start();
    ++m_liveRows; // the gateway stores the message as a row
    m_client.call(QStringLiteral("prompt.submit"), params, [this, autoNote, noted, chat, key](const QJsonValue &result, const QJsonObject &error) {
        if (error.isEmpty() && result.toObject().value("status").toString() == QLatin1String("cancelled")) {
            // Hermes withdrew it before it ran (newer gateways say so), so no turn is coming for it.
            --m_liveRows;
            m_awaitingStart = false;
            m_heldQueued = false;
            m_queue.setPaused(true);
            setBusy(false);
            m_messages.append({QStringLiteral("error"), tr("Hermes cancelled this message before it ran."), false});
            return;
        }
        if (error.isEmpty()) {
            // The row the gateway stored the message as, so it can be edited or rewound to.
            const qint64 row = result.toObject().value("user_row_id").toInteger();
            if (key && row > 0)
                m_messages.setRowId(m_messages.rowOfKey(key), row);
            if (autoNote && !noted && !m_autoNoted.contains(chat)) {
                m_autoNoted.append(chat);
                while (m_autoNoted.size() > 32)
                    m_autoNoted.removeFirst();
                writeSettings();
            }
            return;
        }
        m_awaitingStart = false;
        m_heldQueued = false;
        // A refused send never lets the rest of the queue run on after it.
        m_queue.setPaused(true);
        setBusy(false);
        m_messages.append({QStringLiteral("error"), error.value("message").toString(), false});
    });
}

// The stopped turn has ended on the gateway: stop dropping its frames, and send what was held for it.
void Backend::settleStopped() {
    m_settleTimer.stop();
    m_interrupted = false;
    m_stopPending = false;
    m_heldQueued = false;
    m_stoppedRow = -1;
    m_heldRow = -1;
    if (!m_held.isEmpty()) {
        const QString text = m_held;
        m_held.clear();
        submit(text, false, m_heldAuto, m_heldKey);
    }
    drainSoon();
}

// The settle timer ran out with the stopped turn still ending: send the held message queued, so the
// gateway runs it as the next turn. The stopped turn's last frames are still dropped when they come.
void Backend::sendHeldQueued() {
    if (!m_interrupted || m_held.isEmpty())
        return;
    const QString text = m_held;
    m_held.clear();
    m_heldRow = -1;
    m_heldQueued = true;
    submit(text, true, m_heldAuto, m_heldKey);
}

bool Backend::stop() {
    if (!m_busy || m_sessionId.isEmpty())
        return false;
    if (!m_held.isEmpty()) {
        // Stop on a message still waiting for the stopped turn to end: it never went out, so it goes.
        m_messages.remove(m_heldRow);
        m_held.clear();
        m_heldRow = -1;
        setBusy(false);
        saveCache();
        return true;
    }
    // Stop holds the queue too, until Resume, Send now or a new message (spec 3x, §16).
    m_queue.setPaused(true);
    // Sealed here first, as HQ does: the gateway takes a moment to end the turn, and the composer
    // should come back the moment someone presses Stop.
    m_stoppedRow = sealReply();
    m_interrupted = true;
    m_heldQueued = false;
    m_awaitingStart = false;
    setBusy(false);
    m_settleTimer.start();
    interrupt();
    return true;
}

void Backend::interrupt() {
    m_client.call(QStringLiteral("session.interrupt"),
                  QJsonObject{{"session_id", m_sessionId}, {"profile", m_profile}},
                  [this](const QJsonValue &, const QJsonObject &error) {
                      // 5032: the agent was still starting, so nothing was cancelled. Ask again when
                      // the turn starts, and keep dropping its frames until then.
                      if (error.value("code").toInt() == 5032)
                          m_stopPending = true;
                  });
}

int Backend::sealReply() {
    const int row = m_messages.streamingRow();
    if (row < 0)
        return -1;
    const QJsonArray &steps = m_messages.at(row).steps;
    const bool stepsShown = std::any_of(steps.cbegin(), steps.cend(), [](const QJsonValue &s) { return !Steps::hidden(s.toObject()); });
    if (m_messages.at(row).text.isEmpty() && !stepsShown) {
        m_messages.remove(row); // A bubble with nothing in it is not worth keeping.
        return -1;
    }
    m_messages.update(row, m_messages.at(row).text, false);
    return row;
}

void Backend::onEvent(const QString &type, const QString &sessionId, const QJsonObject &payload) {
    if (type == QLatin1String("notification.show")) {
        onNotificationShow(payload);
        return;
    }
    if (type == QLatin1String("notification.clear")) {
        onNotificationClear(payload);
        return;
    }
    if (type == QLatin1String("cron.changed")) {
        m_jobs.changed(); // the scheduler wrote jobs.json
        return;
    }
    if (type == QLatin1String("groups.changed")) {
        m_groups.changed(payload); // a group chat moved
        return;
    }
    if (type == QLatin1String("btw.complete") || type == QLatin1String("background.complete")) {
        onSideComplete(type, payload);
        return;
    }
    if (type == QLatin1String("tool.start") || type == QLatin1String("message.complete")) {
        const QString owner = presenceOwner(sessionId);
        if (!owner.isEmpty()) {
            if (type == QLatin1String("tool.start"))
                m_presence.toolStarted(owner, payload.value("name").toString());
            else
                m_presence.replyFinished(owner);
        }
    }
    // A chat left while it answered goes on answering: its tab shows it working, then unread.
    if (!sessionId.isEmpty() && sessionId != m_sessionId && m_away.contains(sessionId)) {
        Away &away = m_away[sessionId];
        const bool was = away.working;
        if (type == QLatin1String("message.complete") || type == QLatin1String("error")
            || (type == QLatin1String("session.info") && !payload.value("running").toBool(true)))
            away.working = false;
        else if (type == QLatin1String("message.start") || type == QLatin1String("tool.start")
                 || (type == QLatin1String("session.info") && payload.value("running").toBool(false)))
            away.working = true;
        if (was && !away.working)
            m_tabUnread.insert(away.profile + u'\n' + away.id);
        if (was != away.working) {
            if (m_chatsGroup == u"status" || m_chatsSort == u"status")
                paintSessions();
            else
                paintChatTabs();
        }
    }
    if (!sessionId.isEmpty() && sessionId != m_sessionId && threadEvent(type, sessionId, payload))
        return; // a thread's reply, running beside this chat
    if (!sessionId.isEmpty() && !m_sessionId.isEmpty() && sessionId != m_sessionId)
        return;
    if (m_inboxRunningChat && m_inboxLockId == m_storedId
        && ((type == QLatin1String("session.info") && !payload.value("running").toBool(true))
            || type == QLatin1String("message.complete"))) {
        m_inboxResumeIdle = true;
        maybeUnlockInboxChat();
    }
    if (type == QLatin1String("message.complete") || type == QLatin1String("session.info"))
        mergeUsagePayload(payload);
    // The main chat says more: its threads fold to one line once they're done.
    if (type == QLatin1String("message.complete"))
        for (Threads::Thread &thread : m_threads)
            if (thread.parentChat == m_storedId && !thread.streaming && !thread.movedOn) {
                thread.movedOn = true;
                touchThreads();
            }
    scheduleProbe(m_config.name, type, payload);
    if (type == QLatin1String("sessions.changed")) {
        m_sessionsSoon.start();
        return;
    }
    if (type == QLatin1String("message.start")) {
        if (m_stopPending) {
            // The agent is ready now, so the stop the gateway refused will land this time.
            m_stopPending = false;
            interrupt();
        }
        if (m_interrupted && m_heldQueued) {
            // The gateway ran the queued message as the next turn, so the stopped one is over.
            settleStopped();
        } else if (m_interrupted) {
            return;
        }
        m_awaitingStart = false;
        setBusy(true);
        if (m_messages.streamingRow() < 0)
            m_messages.append({QStringLiteral("assistant"), QString(), true});
    } else if (type == QLatin1String("tool.start") || type == QLatin1String("tool.complete")
               || type == QLatin1String("reasoning.delta") || type == QLatin1String("reasoning.available")) {
        if (m_interrupted)
            return;
        m_awaitingStart = false;
        setBusy(true);
        onStep(type, payload);
        if (type == QLatin1String("tool.start") && m_live.running())
            m_live.tool(Steps::summarize({Steps::started(payload, 0)}, true));
    } else if (type == QLatin1String("message.delta")) {
        if (m_interrupted)
            return;
        m_awaitingStart = false;
        endThought(m_messages.streamingRow());
        int row = m_messages.streamingRow();
        if (row < 0) {
            m_messages.append({QStringLiteral("assistant"), QString(), true});
            row = m_messages.count() - 1;
        }
        m_messages.update(row, m_messages.at(row).text + payload.value("text").toString(), true);
        if (!m_liveStep.isEmpty())
            updateLiveStep();
        if (m_live.running())
            m_live.partial(m_messages.at(row).key, ReadAloud::speechText(m_messages.at(row).text));
    } else if (type == QLatin1String("message.complete")) {
        // A stopped turn ends with the part it had already sent, and that part belongs in the bubble
        // the stop sealed. A completed reply is never dropped, even when a stop did not reach it.
        QString text = payload.value("text").toString();
        if (m_interrupted) {
            settleInterrupted(text, payload.value("status").toString());
            return;
        }
        if (!m_steerSealedText.isEmpty()) {
            // A correction sealed the reply partway: the turn's whole text repeats what that bubble shows,
            // and only what came after belongs in the one below the correction.
            const qsizetype at = text.lastIndexOf(m_steerSealedText);
            if (at >= 0)
                text = text.mid(at + m_steerSealedText.size()).trimmed();
        }
        m_awaitingStart = false;
        const int row = m_messages.streamingRow();
        endThought(row);
        if (row >= 0)
            m_messages.update(row, text.isEmpty() ? m_messages.at(row).text : text, false);
        else if (!text.isEmpty())
            m_messages.append({QStringLiteral("assistant"), text, false});
        const QString replyText = !text.isEmpty() ? text : (row >= 0 ? m_messages.at(row).text : QString());
        if (!replyText.isEmpty())
            m_browser.addFromReply(replyText);
        if (!text.isEmpty())
            ++m_liveRows; // and the reply as another
        m_stopPending = false;
        const int finished = row >= 0 ? row : (!text.isEmpty() ? m_messages.count() - 1 : -1);
        feedTalkReply(finished, false); // before the turn's end, so a conversation speaks it before it listens again
        setBusy(false);
        saveCache();
        if (finished >= 0 && finished < m_messages.count())
            readReplyIfAsked(m_messages.at(finished).key);
        if (m_notifier && !m_attentive && !text.isEmpty())
            m_notifier->reply(m_config.name, m_botName, text);
    } else if (type == QLatin1String("session.info")) {
        applyInfo(payload);
        if (!payload.value("running").toBool(true)) {
            if (m_interrupted) {
                // The stopped turn ended without a message.complete of its own: settle where it stands.
                settleStopped();
            } else if (m_awaitingStart && m_armed.elapsed() < 15000) {
                // A heartbeat from before this message's turn started, not its end (spec 04, §4.6).
            } else {
                m_stopPending = false;
                m_awaitingStart = false;
                const int sealed = sealReply();
                if (sealed >= 0 && !m_messages.at(sealed).text.isEmpty())
                    m_browser.addFromReply(m_messages.at(sealed).text);
                setBusy(false);
            }
            saveCache();
        }
    } else if (type == QLatin1String("error")) {
        // Stopping a turn before the agent was ready ends here, and it is a stop, not a failure.
        static const QRegularExpression cancelled(
            QStringLiteral("^(Turn cancelled|Session no longer running) before the agent was ready"),
            QRegularExpression::CaseInsensitiveOption);
        const QString message = payload.value("message").toString();
        if (!cancelled.match(message).hasMatch() && m_busy && !m_interrupted && !message.isEmpty()) {
            // The turn failed: what it said so far stays, and why follows it.
            sealReply();
            m_messages.append({QStringLiteral("error"), message, false});
            m_stopPending = false;
            m_awaitingStart = false;
            setBusy(false);
            saveCache();
            if (m_notifier && !m_attentive)
                m_notifier->failed(m_config.name, m_botName, message);
        } else if (cancelled.match(message).hasMatch()) {
            if (m_interrupted) {
                settleStopped();
            } else {
                // Stopped from another device: settle like a stop, with no error.
                m_stopPending = false;
                m_awaitingStart = false;
                const int sealed = sealReply();
                if (sealed >= 0 && !m_messages.at(sealed).text.isEmpty())
                    m_browser.addFromReply(m_messages.at(sealed).text);
                setBusy(false);
            }
            saveCache();
        }
    } else {
        onApprovalEvent(m_config.name, type, payload);
    }
}

void Backend::onNotificationShow(const QJsonObject &payload) {
    const QString key = payload.value("key").toString();
    const QString text = payload.value("text").toString().trimmed();
    const bool credits = key == QLatin1String("credits.depleted") || key == QLatin1String("credits.restored");
    if (!credits) {
        if (m_attentive && !text.isEmpty())
            emit notice(text);
        return;
    }
    const QString id = payload.value("id").toString().isEmpty() ? QString::number(qHash(text))
                                                                 : payload.value("id").toString();
    const QString seen = key + QLatin1Char(':') + id;
    if (m_creditSeen.contains(seen))
        return;
    m_creditSeen.insert(seen);
    const QString words = text.isEmpty() ? tr("Your credit balance changed") : text;
    if (m_attentive) {
        emit notice(words);
    } else if (m_notifier) {
        const QString level = payload.value("level").toString();
        m_notifier->credits(m_config.name, words, level == QLatin1String("warn") || level == QLatin1String("error"));
    }
}

void Backend::onNotificationClear(const QJsonObject &payload) {
    const QString key = payload.value("key").toString();
    if ((key == QLatin1String("credits.depleted") || key == QLatin1String("credits.restored")) && m_notifier)
        m_notifier->clear(QStringLiteral("credits:") + m_config.name);
}

void Backend::watchProcesses() {
    if (m_client.status() != GatewayClient::Status::Connected || m_sessionId.isEmpty())
        return;
    m_processEmpty = 0;
    if (!m_processTimer.isActive())
        m_processTimer.start();
    pollProcesses();
}

void Backend::pollProcesses() {
    if (m_processPolling)
        return;
    if (m_client.status() != GatewayClient::Status::Connected || m_sessionId.isEmpty()) {
        m_processTimer.stop();
        return;
    }
    const QString gateway = m_config.name;
    const QString session = m_sessionId;
    const QString profile = m_profile;
    const QString key = profile + QLatin1Char('\n') + (m_storedId.isEmpty() ? session : m_storedId);
    const int generation = m_processGeneration;
    m_processPolling = true;
    m_client.call(QStringLiteral("process.list"), QJsonObject{{"session_id", session}, {"profile", profile}},
                  [this, gateway, session, profile, key, generation](const QJsonValue &result, const QJsonObject &error) {
        if (generation != m_processGeneration)
            return;
        m_processPolling = false;
        if (gateway != m_config.name || session != m_sessionId || profile != m_profile)
            return;
        if (!error.isEmpty()) {
            // An older gateway has no process.list: stop quietly for the rest of this launch.
            m_processTimer.stop();
            return;
        }
        const QJsonArray processes = result.toObject().value("processes").toArray();
        auto &known = m_processStates[key];
        if (processes.isEmpty()) {
            if (++m_processEmpty >= 2) {
                m_processTimer.stop();
                m_processStates.remove(key);
            }
            return;
        }
        m_processEmpty = 0;
        for (const QJsonValue &value : processes) {
            const QJsonObject process = value.toObject();
            const QString id = process.value("session_id").toString();
            if (id.isEmpty())
                continue;
            const QString status = process.value("status").toString(QStringLiteral("running"));
            const auto previous = known.find(id);
            if (previous != known.end() && previous.value() != QLatin1String("exited") && status == QLatin1String("exited")
                && m_notifier && !m_attentive) {
                const QJsonValue exit = process.value("exit_code");
                const bool hasExit = exit.isDouble();
                m_notifier->backgroundFinished(gateway, process.value("command").toString(), hasExit,
                                               hasExit ? exit.toInt() : 0, process.value("output_tail").toString());
            }
            known.insert(id, status);
        }
    });
}

// The stopped turn's own end: its last words extend the bubble the stop sealed, and never shrink it.
// A reply that finished anyway is shown whole, above anything sent since (spec 04, §4.5 and §5.6).
void Backend::settleInterrupted(const QString &text, const QString &status) {
    if (!text.isEmpty()) {
        if (m_stoppedRow >= 0) {
            const QString shown = m_messages.at(m_stoppedRow).text;
            if (status != QLatin1String("interrupted") || (text.startsWith(shown) && text.size() > shown.size()))
                m_messages.update(m_stoppedRow, text, false);
        } else if (m_heldRow >= 0) {
            m_messages.insert(m_heldRow, {QStringLiteral("assistant"), text, false});
            ++m_heldRow;
        } else {
            m_messages.append({QStringLiteral("assistant"), text, false});
        }
        if (!text.isEmpty())
            m_browser.addFromReply(text);
    }
    settleStopped();
    saveCache();
}

int Backend::liveRow() {
    int row = m_messages.streamingRow();
    if (row < 0) {
        m_messages.append({QStringLiteral("assistant"), QString(), true});
        row = m_messages.count() - 1;
    }
    return row;
}

void Backend::onStep(const QString &type, const QJsonObject &payload) {
    const int row = liveRow();
    QJsonArray steps = m_messages.at(row).steps;
    const int at = int(m_messages.at(row).text.size());
    if (type.startsWith(QLatin1String("reasoning."))) {
        const QString text = payload.value("text").toString();
        QJsonObject last = steps.isEmpty() ? QJsonObject() : steps.last().toObject();
        const bool going = last.value("type").toString() == QLatin1String("thought") && last.value("live").toBool();
        if (type == QLatin1String("reasoning.delta")) {
            if (going) {
                last.insert("text", last.value("text").toString() + text);
                steps.replace(steps.size() - 1, last);
            } else {
                steps.append(Steps::thought(text, at, true));
                m_thinking.start();
            }
        } else if (going) {
            // A finished block of reasoning, as a provider that doesn't stream it sends.
            last.insert("text", text);
            steps.replace(steps.size() - 1, last);
        } else {
            steps.append(Steps::thought(text, at, false));
        }
        m_messages.setSteps(row, steps);
        return;
    }
    endThought(row);
    steps = m_messages.at(row).steps;
    const QString id = payload.value("tool_id").toString();
    int match = -1;
    for (int i = int(steps.size()) - 1; i >= 0 && match < 0; --i) {
        const QJsonObject step = steps.at(i).toObject();
        if (step.value("type").toString() == QLatin1String("tool") && !id.isEmpty() && step.value("id").toString() == id
            && step.value("status").toString() == QLatin1String("running"))
            match = i;
    }
    if (type == QLatin1String("tool.start")) {
        if (match < 0)
            steps.append(Steps::started(payload, at));
    } else {
        QJsonObject step = match >= 0 ? steps.at(match).toObject() : Steps::started(payload, at);
        Steps::completed(step, payload);
        if (match >= 0)
            steps.replace(match, step);
        else
            steps.append(step);
    }
    m_messages.setSteps(row, steps);
    updateLiveStep();
}

void Backend::endThought(int row) {
    if (row < 0 || row >= m_messages.count() || m_messages.at(row).steps.isEmpty())
        return;
    QJsonArray steps = m_messages.at(row).steps;
    QJsonObject last = steps.last().toObject();
    if (last.value("type").toString() != QLatin1String("thought") || !last.value("live").toBool())
        return;
    last.insert("live", false);
    if (m_thinking.isValid())
        last.insert("seconds", m_thinking.elapsed() / 1000.0);
    steps.replace(steps.size() - 1, last);
    m_messages.setSteps(row, steps);
}

void Backend::readDisplayConfig() {
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), m_profile);
    const QString gateway = m_config.name;
    m_client.get(QStringLiteral("/api/config"), query, [this, gateway](int status, const QByteArray &body) {
        if (status != 200 || gateway != m_config.name)
            return;
        // Absent means on; false, "false" or 0 means off.
        const QJsonValue show = QJsonDocument::fromJson(body).object().value("display").toObject().value("show_reasoning");
        const bool off = show == QJsonValue(false) || show == QJsonValue(0) || show.toString().compare(QLatin1String("false"), Qt::CaseInsensitive) == 0;
        m_messages.setShowReasoning(!off);
        // The voice settings a chat needs: Read Replies Aloud follows voice.auto_tts until it's switched here, and
        // Speech to Text off is known before a dictation is started.
        const QJsonObject config = QJsonDocument::fromJson(body).object();
        const QJsonValue autoTts = config.value("voice").toObject().value("auto_tts");
        const bool speak = autoTts.toBool(false) || autoTts.toString().compare(QLatin1String("true"), Qt::CaseInsensitive) == 0;
        m_dictation.setLimit(config.value("voice").toObject().value("max_recording_seconds"));
        m_gatewayVoiceMode = Gpt::mode(config.value("voice").toObject().value("voice_chat_mode").toString());
        const bool offered = LiveWords::offered(config);
        if (offered != m_wordsOffered) {
            m_wordsOffered = offered;
            emit voiceConfigChanged();
        }
        const QJsonValue stt = config.value("stt").toObject().value("enabled");
        const bool sttOn = !(stt == QJsonValue(false) || stt.toString().compare(QLatin1String("false"), Qt::CaseInsensitive) == 0);
        if (sttOn != m_sttOn) {
            m_sttOn = sttOn;
            emit voiceConfigChanged();
        }
        if (speak != m_gatewayAutoTts) {
            const bool was = readRepliesAloud();
            m_gatewayAutoTts = speak;
            if (!m_readingSettings)
                writeSettings();
            if (was != readRepliesAloud()) {
                emit readRepliesAloudChanged();
                holdReadLease();
            }
        }
    });
}

void Backend::onServerRequest(const QString &gateway, const QJsonValue &id, const QString &method, const QJsonObject &params) {
    if (answeredHere(gateway, id))
        return;
    if (PromptModel::shown(method)) {
        addPrompt(gateway, id, method, params);
        return;
    }
    if (method != QLatin1String("approval") || answeredHere(gateway, params.value("request_id")))
        return;
    const int row = m_approvals.rowOfRequest(gateway, params.value("request_id").toString());
    if (row >= 0)
        m_approvals[row].serverRequestId = id;
    else
        addApproval(gateway, id, params);
}

void Backend::onApprovalEvent(const QString &gateway, const QString &type, const QJsonObject &payload) {
    if (gateway != m_config.name)
        scheduleProbe(gateway, type, payload);
    if (type == QLatin1String("request.cancel")) {
        m_approvals.removeAt(m_approvals.rowOfServerRequest(gateway, payload.value("id")));
        m_prompts.removeAt(m_prompts.rowOfId(gateway, payload.value("id")));
    }
    else if (type == QLatin1String("approval.cancelled"))
        m_approvals.removeAt(m_approvals.rowOfRequest(gateway, payload.value("request_id").toString()));
}

// The socket that asked is gone; the gateway still holds the approval, and approval.respond answers
// it once we're back.
void Backend::forgetServerRequests(const QString &gateway) {
    for (int row = 0; row < m_approvals.count(); ++row)
        if (m_approvals[row].gateway == gateway)
            m_approvals[row].serverRequestId = QJsonValue();
}

void Backend::addPrompt(const QString &gateway, const QJsonValue &id, const QString &method, const QJsonObject &params) {
    const int row = m_prompts.rowOfId(gateway, id);
    QJsonArray questions;
    if (method == QLatin1String("clarify")) {
        questions = PromptModel::normalisedQuestions(params);
        if (questions.isEmpty()) {
            // Nothing that can be asked: skipped at once, as HQ does (spec 1x, §2.3).
            if (GatewayClient *client = clientFor(gateway))
                client->respond(id, QJsonObject{});
            m_prompts.removeAt(row);
            return;
        }
    }
    if (row >= 0) {
        // Delivered again (a reconnect's replay): the card keeps what was typed and takes the new params.
        PromptModel::Prompt &prompt = m_prompts[row];
        prompt.params = params;
        if (method == QLatin1String("clarify"))
            prompt.questions = questions;
        m_prompts.touch(row);
        return;
    }
    PromptModel::Prompt prompt;
    prompt.number = m_nextNumber++;
    prompt.gateway = gateway;
    prompt.id = id;
    prompt.method = method;
    prompt.sessionId = params.value("session_id").toString();
    prompt.params = params;
    prompt.questions = questions;
    m_prompts.append(prompt);
    if (m_notifier)
        m_notifier->prompt(prompt.number, gateway, method);
}

void Backend::applyOpenRequests(const QString &gateway, const QString &sessionId, const QJsonObject &result) {
    QSet<QString> listed;
    for (const QJsonValue &value : result.value("open_requests").toArray()) {
        const QJsonObject request = value.toObject();
        const QJsonValue id = request.value("id");
        if (!id.isString())
            continue;
        listed.insert(id.toString());
        onServerRequest(gateway, id, request.value("method").toString(), request.value("params").toObject());
    }
    // A missing key means none is open. Everything shown came in before this answer did, so one it
    // doesn't list was settled somewhere else. One whose answer is on its way settles itself.
    for (int row = m_prompts.count() - 1; row >= 0; --row) {
        const PromptModel::Prompt &prompt = m_prompts[row];
        if (prompt.gateway != gateway || prompt.sending || listed.contains(prompt.id.toString()))
            continue;
        if (sessionId.isEmpty() || prompt.sessionId.isEmpty() || prompt.sessionId == sessionId)
            m_prompts.removeAt(row);
    }
}

void Backend::scheduleProbe(const QString &gateway, const QString &type, const QJsonObject &payload) {
    static const QSet<QString> movedOn{QStringLiteral("message.start"), QStringLiteral("message.complete"),
                                       QStringLiteral("tool.complete")};
    const bool ended = type == QLatin1String("session.info") && !payload.value("running").toBool(true);
    if (!movedOn.contains(type) && !ended)
        return;
    if (!std::any_of(m_prompts.items().cbegin(), m_prompts.items().cend(),
                     [&](const PromptModel::Prompt &p) { return p.gateway == gateway; }))
        return;
    QTimer *&timer = m_probeTimers[gateway];
    if (!timer) {
        timer = new QTimer(this);
        timer->setSingleShot(true);
        timer->setInterval(750);
        connect(timer, &QTimer::timeout, this, [this, gateway] { probe(gateway); });
    }
    timer->start();
}

void Backend::probe(const QString &gateway) {
    GatewayClient *client = clientFor(gateway);
    const QString session = sessionFor(gateway);
    if (!client || session.isEmpty() || m_probing.contains(gateway) || client->status() != GatewayClient::Status::Connected)
        return;
    m_probing.insert(gateway);
    // Past every event, so the answer holds none, only the requests still open (spec 1x, §2.4).
    const QJsonObject params{{"session_id", session}, {"last_seen", 2147483647}, {"profile", profileFor(gateway)}};
    client->call(QStringLiteral("session.events.since"), params,
                 [this, gateway, session](const QJsonValue &result, const QJsonObject &error) {
        m_probing.remove(gateway);
        if (error.isEmpty() && result.toObject().contains("open_requests") && sessionFor(gateway) == session)
            applyOpenRequests(gateway, session, result.toObject());
    });
}

bool Backend::asking() const {
    return std::any_of(m_prompts.items().cbegin(), m_prompts.items().cend(), [this](const PromptModel::Prompt &p) {
        return p.method == QLatin1String("clarify") && p.gateway == m_config.name;
    });
}

void Backend::noteAnswered(const QString &gateway, const QJsonValue &id) {
    GatewayClient *client = clientFor(gateway);
    if (!client || !id.isString() || id.toString().isEmpty())
        return;
    if (m_answered.size() > 256)
        m_answered.clear();
    m_answered.insert(gateway + QLatin1Char('\n') + id.toString(), client->epoch());
}

bool Backend::answeredHere(const QString &gateway, const QJsonValue &id) {
    if (!id.isString())
        return false;
    const QString key = gateway + QLatin1Char('\n') + id.toString();
    const auto found = m_answered.constFind(key);
    if (found == m_answered.cend())
        return false;
    GatewayClient *client = clientFor(gateway);
    if (client && client->epoch() == found.value())
        return true;
    m_answered.remove(key);
    return false;
}

QString Backend::sessionFor(const QString &gateway) const {
    if (gateway == m_config.name)
        return m_sessionId;
    for (GatewayWatch *watch : m_watches)
        if (watch->name() == gateway)
            return watch->sessionId();
    return {};
}

void Backend::promptSent(int number, bool sent) {
    const int row = m_prompts.rowOfNumber(number);
    if (row < 0)
        return;
    if (sent) {
        noteAnswered(m_prompts[row].gateway, m_prompts[row].id);
        m_prompts.removeAt(row);
        return;
    }
    m_prompts[row].sending = false;
    m_prompts.touch(row);
    emit promptFailed(number);
}

bool Backend::answerPrompt(int number, const QString &value) {
    const int row = m_prompts.rowOfNumber(number);
    if (row < 0 || m_prompts[row].sending || m_prompts[row].method == QLatin1String("clarify")
        || m_prompts[row].method == QLatin1String("vault.save_login"))
        return false;
    GatewayClient *client = clientFor(m_prompts[row].gateway);
    QString answer = value;
    if (m_prompts[row].method == QLatin1String("vault.code"))
        answer.remove(QRegularExpression(QStringLiteral("[\\s-]")));
    if (!client || !client->respond(m_prompts[row].id, QJsonObject{{"value", answer}}))
        return false;
    noteAnswered(m_prompts[row].gateway, m_prompts[row].id);
    m_prompts.removeAt(row);
    return true;
}

bool Backend::saveLogin(int number, const QString &identifier, const QString &password) {
    const int row = m_prompts.rowOfNumber(number);
    if (row < 0 || m_prompts[row].sending || m_prompts[row].method != QLatin1String("vault.save_login"))
        return false;
    GatewayClient *client = clientFor(m_prompts[row].gateway);
    // Saving nothing declines; otherwise the login goes as a JSON string, as the gateway reads it.
    QString value;
    if (!identifier.trimmed().isEmpty() && !password.isEmpty())
        value = QString::fromUtf8(QJsonDocument(QJsonObject{{"identifier", identifier.trimmed()}, {"password", password}})
                                      .toJson(QJsonDocument::Compact));
    if (!client || !client->respond(m_prompts[row].id, QJsonObject{{"value", value}}))
        return false;
    noteAnswered(m_prompts[row].gateway, m_prompts[row].id);
    m_prompts.removeAt(row);
    return true;
}

bool Backend::skipQuestions(int number) {
    const int row = m_prompts.rowOfNumber(number);
    if (row < 0 || m_prompts[row].sending || m_prompts[row].method != QLatin1String("clarify"))
        return false;
    GatewayClient *client = clientFor(m_prompts[row].gateway);
    if (!client || !client->respond(m_prompts[row].id, QJsonObject{}))
        return false;
    noteAnswered(m_prompts[row].gateway, m_prompts[row].id);
    m_prompts.removeAt(row);
    return true;
}

bool Backend::answerQuestions(int number, const QVariantList &answers) {
    const int row = m_prompts.rowOfNumber(number);
    if (row < 0 || m_prompts[row].sending || m_prompts[row].method != QLatin1String("clarify"))
        return false;
    GatewayClient *client = clientFor(m_prompts[row].gateway);
    if (!client || client->status() != GatewayClient::Status::Connected)
        return false;
    const QJsonArray questions = m_prompts[row].questions;
    QList<QPair<QString, QJsonValue>> locks;
    for (int i = 0; i < questions.size(); ++i) {
        const QVariant answer = i < answers.size() ? answers.at(i) : QVariant();
        const QString text = answer.toString();
        locks.append({questions.at(i).toObject().value("qid").toString(),
                      answer.isNull() || !answer.isValid() || text.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(text)});
    }
    m_prompts[row].sending = true;
    m_prompts.touch(row);
    lockAnswers(number, locks, false);
    return true;
}

// One lock at a time, in order: the one that empties `remaining` settles the question, so every one
// before it has to be in already (spec 1x, §3.4). Questions the card left out go up as unanswered.
void Backend::lockAnswers(int number, QList<QPair<QString, QJsonValue>> locks, bool filledRemaining) {
    const int row = m_prompts.rowOfNumber(number);
    if (row < 0)
        return; // withdrawn meanwhile
    if (locks.isEmpty()) {
        promptSent(number, true);
        return;
    }
    GatewayClient *client = clientFor(m_prompts[row].gateway);
    if (!client) {
        promptSent(number, false);
        return;
    }
    const QPair<QString, QJsonValue> lock = locks.takeFirst();
    const QJsonObject params{{"request_id", m_prompts[row].id}, {"question_id", lock.first},
                             {"answer", lock.second}, {"profile", profileFor(m_prompts[row].gateway)}};
    client->call(QStringLiteral("clarify.lock"), params,
                 [this, number, locks, filledRemaining](const QJsonValue &result, const QJsonObject &error) mutable {
        if (!error.isEmpty()) {
            promptSent(number, false);
            return;
        }
        const QJsonObject answer = result.toObject();
        // "expired": the wait ended already, so there's nothing left to answer.
        if (answer.value("status").toString() == QLatin1String("expired")) {
            promptSent(number, true);
            return;
        }
        const QJsonArray remaining = answer.value("remaining").toArray();
        if (answer.contains("remaining") && remaining.isEmpty()) {
            promptSent(number, true);
            return;
        }
        if (locks.isEmpty() && !filledRemaining) {
            for (const QJsonValue &qid : remaining)
                locks.append({qid.toString(), QJsonValue(QJsonValue::Null)});
            filledRemaining = true;
        }
        lockAnswers(number, locks, filledRemaining);
    });
}

void Backend::addApproval(const QString &gateway, const QJsonValue &serverRequestId, const QJsonObject &params) {
    ApprovalModel::Approval approval;
    approval.number = m_nextNumber++;
    approval.gateway = gateway;
    approval.serverRequestId = serverRequestId;
    approval.requestId = params.value("request_id").toString();
    approval.sessionId = params.value("session_id").toString();
    approval.command = params.value("command").toString();
    approval.description = params.value("description").toString();
    const QJsonValue listed = params.value("choices");
    QStringList choices;
    for (const QJsonValue &c : listed.toArray())
        choices << c.toString();
    const QString kind = params.value("kind").toString().trimmed();
    const bool command = kind.isEmpty() || kind == u"command";
    approval.allowSession = command && (listed.isArray() ? choices.contains("session") : params.value("allow_session").toBool(false));
    approval.allowAlways = listed.isArray() ? choices.contains("always") : params.value("allow_permanent").toBool(false);
    m_approvals.append(approval);
    if (m_notifier)
        m_notifier->approval(approval.number, gateway, approval.command);
}

GatewayClient *Backend::clientFor(const QString &gateway) {
    if (gateway == m_config.name)
        return &m_client;
    for (GatewayWatch *watch : std::as_const(m_watches))
        if (watch->name() == gateway)
            return &watch->client();
    return nullptr;
}

QString Backend::profileFor(const QString &gateway) const {
    if (gateway == m_config.name)
        return m_profile;
    for (GatewayWatch *watch : m_watches)
        if (watch->name() == gateway)
            return watch->profile();
    return QStringLiteral("default");
}

void Backend::setAttentive(bool attentive) {
    m_attentive = attentive;
    if (attentive && m_notifier) {
        m_notifier->clearAll(QStringLiteral("reply:"));
        m_notifier->clearAll(QStringLiteral("failed:"));
        m_notifier->clearAll(QStringLiteral("background:"));
        m_notifier->clearAll(QStringLiteral("credits:"));
    }
}

void Backend::setBarPath(const QString &path) {
    m_barPath = path;
    writeBar();
}

QJsonObject Backend::barState() const {
    int gateways = 0, connected = 0;
    if (!m_config.name.isEmpty()) {
        ++gateways;
        connected += m_missing.isEmpty() && m_client.status() == GatewayClient::Status::Connected;
    }
    for (GatewayWatch *watch : m_watches) {
        ++gateways;
        connected += watch->client().status() == GatewayClient::Status::Connected;
    }
    QJsonArray present;
    for (const BotModel::Bot &bot : m_botModel.bots()) {
        const QString line = m_presenceLines.value(bot.profile);
        if (!line.isEmpty())
            present.append(QJsonObject{{"profile", bot.profile}, {"name", bot.name}, {"line", line}});
    }
    return {{"running", true}, {"waiting", m_approvals.count() + m_prompts.count()}, {"gateways", gateways},
            {"connected", connected}, {"present", present}};
}

void Backend::writeBar() {
    if (m_barPath.isEmpty())
        return;
    QDir().mkpath(QFileInfo(m_barPath).absolutePath());
    QSaveFile file(m_barPath);
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    file.write(QJsonDocument(barState()).toJson(QJsonDocument::Compact));
    file.commit();
}

void Backend::setWatchOthers(bool watch) {
    m_watchOthers = watch;
    syncWatches();
    m_barTimer.start();
}

// Every saved gateway but the one in the window is watched, when its password is in the keyring, so
// its approvals still reach you. Approvals of a gateway no longer watched or in use go with it.
void Backend::syncWatches() {
    QSet<QString> wanted;
    if (m_watchOthers && m_secrets)
        for (const GatewayConfig &config : std::as_const(m_saved))
            if (config.name != m_config.name)
                wanted.insert(config.name);
    for (int i = m_watches.size() - 1; i >= 0; --i) {
        const auto found = std::find_if(m_saved.cbegin(), m_saved.cend(),
                                        [&](const GatewayConfig &c) { return c.name == m_watches[i]->name(); });
        if (!wanted.contains(m_watches[i]->name()) || found == m_saved.cend()) {
            delete m_watches.takeAt(i);
        }
    }
    for (const GatewayConfig &config : std::as_const(m_saved)) {
        if (!wanted.contains(config.name))
            continue;
        if (std::any_of(m_watches.cbegin(), m_watches.cend(), [&](GatewayWatch *w) { return w->name() == config.name; }))
            continue;
        const std::optional<QString> password = m_secrets->lookup(config.name);
        if (!password)
            continue;
        auto *watch = new GatewayWatch(config, *password, this);
        const QString name = config.name;
        connect(watch, &GatewayWatch::attached, this, [this, name] { syncPending(name); });
        connect(watch, &GatewayWatch::resumed, this, [this, name, watch](const QJsonObject &result) {
            applyOpenRequests(name, watch->sessionId(), result);
        });
        connect(&watch->client(), &GatewayClient::serverRequest, this,
                [this, name](const QJsonValue &id, const QString &method, const QJsonObject &params) {
                    onServerRequest(name, id, method, params);
                });
        connect(&watch->client(), &GatewayClient::event, this,
                [this, name](const QString &type, const QString &, const QJsonObject &payload) {
                    onApprovalEvent(name, type, payload);
                });
        connect(&watch->client(), &GatewayClient::statusChanged, this, [this, name](GatewayClient::Status status) {
            if (status != GatewayClient::Status::Connected)
                forgetServerRequests(name);
            m_barTimer.start();
        });
        connect(&watch->client(), &GatewayClient::nousTokensChanged, this, [this, name](const NousTokens &tokens) {
            if (m_secrets)
                m_secrets->store(name, QString::fromUtf8(tokens.toJson()));
        });
        m_watches.append(watch);
    }
    for (int row = m_approvals.count() - 1; row >= 0; --row) {
        const QString gateway = m_approvals[row].gateway;
        if (gateway != m_config.name && !clientFor(gateway))
            m_approvals.removeAt(row);
    }
    for (int row = m_prompts.count() - 1; row >= 0; --row) {
        const QString gateway = m_prompts[row].gateway;
        if (gateway != m_config.name && !clientFor(gateway))
            m_prompts.removeAt(row);
    }
    for (auto it = m_probeTimers.begin(); it != m_probeTimers.end();) {
        if (it.key() != m_config.name && !clientFor(it.key())) {
            delete it.value();
            it = m_probeTimers.erase(it);
        } else {
            ++it;
        }
    }
}

bool Backend::answer(int number, const QString &choice) {
    const int row = m_approvals.rowOfNumber(number);
    if (row < 0)
        return false;
    const ApprovalModel::Approval approval = m_approvals[row];
    GatewayClient *client = clientFor(approval.gateway);
    if (!client || client->status() != GatewayClient::Status::Connected)
        return false;
    if (!approval.serverRequestId.isUndefined() && !approval.serverRequestId.isNull())
        client->respond(approval.serverRequestId, QJsonObject{{"choice", choice}});
    else
        client->call(QStringLiteral("approval.respond"),
                     QJsonObject{{"session_id", approval.sessionId}, {"profile", profileFor(approval.gateway)},
                                 {"choice", choice}, {"all", false}, {"request_id", approval.requestId}});
    noteAnswered(approval.gateway, approval.requestId);
    noteAnswered(approval.gateway, approval.serverRequestId);
    m_approvals.removeAt(row);
    return true;
}

QJsonObject Backend::control(const QJsonObject &request) {
    const QString command = request.value("command").toString();
    if (command == QLatin1String("open")) {
        // Answer the control socket first: opening the window loads QML, which can take longer than
        // `lookout` waits for the answer, and a timed-out launch must not start a second Lookout.
        QMetaObject::invokeMethod(this, [this] { emit openRequested(); }, Qt::QueuedConnection);
        return {{"ok", true}};
    }
    if (command == QLatin1String("approve") || command == QLatin1String("deny")) {
        const int number = request.value("number").toInt();
        if (m_approvals.rowOfNumber(number) < 0)
            return {{"ok", false}, {"error", QStringLiteral("no approval %1 is waiting").arg(number)}};
        const bool done = command == QLatin1String("approve") ? approve(number) : deny(number);
        if (!done)
            return {{"ok", false}, {"error", QStringLiteral("not connected to the gateway, so nothing was sent")}};
        return {{"ok", true}};
    }
    if (command == QLatin1String("use")) {
        const QString name = request.value("name").toString();
        if (!use(name))
            return {{"ok", false}, {"error", QStringLiteral("no gateway is saved as %1").arg(name)}};
        return {{"ok", true}, {"gateway", m_config.name}};
    }
    if (command == QLatin1String("restart")) {
        // A gateway signed in again (`lookout sign-in`): its new password or tokens are in the keyring.
        const QString name = request.value("name").toString();
        if (!m_gatewaysPath.isEmpty())
            m_saved = readGateways(m_gatewaysPath);
        if (name == m_config.name) {
            const auto found = std::find_if(m_saved.cbegin(), m_saved.cend(), [&](const GatewayConfig &c) { return c.name == name; });
            if (found != m_saved.cend())
                start(*found);
        } else {
            for (int i = m_watches.size() - 1; i >= 0; --i)
                if (m_watches[i]->name() == name)
                    delete m_watches.takeAt(i);
            syncWatches();
        }
        return {{"ok", true}};
    }
    if (command == QLatin1String("reload")) {
        reloadGateways();
        return {{"ok", true}, {"gateway", m_config.name}};
    }
    if (command == QLatin1String("status")) {
        QJsonArray waiting;
        for (const ApprovalModel::Approval &approval : m_approvals.items())
            waiting.append(QJsonObject{{"number", approval.number}, {"command", approval.command}, {"gateway", approval.gateway}});
        // What a prompt asks stays in the window: the status names its kind only.
        QJsonArray prompts;
        for (const PromptModel::Prompt &prompt : m_prompts.items())
            prompts.append(QJsonObject{{"number", prompt.number}, {"kind", prompt.method}, {"gateway", prompt.gateway}});
        return {{"ok", true}, {"status", status()}, {"gateway", m_config.name}, {"approvals", waiting},
                {"prompts", prompts}, {"error", m_client.lastError()}};
    }
    if (command == QLatin1String("doctor")) {
        // `lookout doctor`: the running app's own Diagnostics report, redacted and with the live gateway state.
        const Diagnostics::Stability &stability = Diagnostics::Stability::instance();
        return {{"ok", true}, {"report", m_diagnostics.report()}, {"status", status()}, {"gateway", m_config.name},
                {"error", m_client.lastError()},
                {"caughtCrashes", stability.count(QStringLiteral("caughtCrashes"))},
                {"mainHangs", stability.count(QStringLiteral("mainHangs"))},
                {"longestSeconds", stability.longestSeconds()}};
    }
    return {{"ok", false}, {"error", QStringLiteral("unknown command")}};
}

QStringList Backend::gateways() const {
    QStringList names;
    for (const GatewayConfig &config : m_saved)
        names.append(config.name);
    return names;
}

void Backend::setGatewaysPath(const QString &path) {
    m_gatewaysPath = path;
    m_saved = readGateways(path);
    emit gatewaysChanged();
    syncWatches();
}

void Backend::reloadGateways() {
    if (m_gatewaysPath.isEmpty())
        return;
    m_saved = readGateways(m_gatewaysPath);
    emit gatewaysChanged();
    const bool kept = std::any_of(m_saved.cbegin(), m_saved.cend(),
                                  [this](const GatewayConfig &config) { return config.name == m_config.name; });
    if (kept) {
        syncWatches(); // a gateway just added is watched from now on
        return;
    }
    leaveGateway();
    if (m_saved.isEmpty()) {
        m_config = {};
        syncWatches();
        m_missing = QStringLiteral("no-gateway");
        emit gatewayChanged();
        emit statusChanged();
        emit readyChanged();
    } else {
        start(m_saved.first());
    }
}

void Backend::runOwnBots() {
    m_ownBots.ensureRunning([this](const QString &password) {
        if (password.isEmpty())
            return; // ownBots.error says why
        const GatewayConfig own{OwnBots::Name, m_ownBots.url(), OwnBots::Username};
        if (m_secrets)
            m_secrets->store(own.name, password);
        if (!m_gatewaysPath.isEmpty())
            m_saved = readGateways(m_gatewaysPath);
        m_saved.erase(std::remove_if(m_saved.begin(), m_saved.end(), [&](const GatewayConfig &c) { return c.name == own.name; }), m_saved.end());
        m_saved.prepend(own);
        if (!m_gatewaysPath.isEmpty())
            writeGateways(m_gatewaysPath, m_saved);
        emit gatewaysChanged();
        leaveGateway();
        start(own, password);
        m_ownBots.loadBot();
    });
}

bool Backend::use(const QString &name) {
    if (!m_gatewaysPath.isEmpty())
        m_saved = readGateways(m_gatewaysPath);
    const auto found = std::find_if(m_saved.begin(), m_saved.end(),
                                    [&](const GatewayConfig &config) { return config.name == name; });
    if (found == m_saved.end())
        return false;
    const GatewayConfig config = *found;
    // The first saved gateway is the one Lookout opens with, so a switch moves it to the front.
    m_saved.erase(found);
    m_saved.prepend(config);
    if (!m_gatewaysPath.isEmpty())
        writeGateways(m_gatewaysPath, m_saved);
    emit gatewaysChanged();
    if (config.name == m_config.name && config.url == m_config.url && config.username == m_config.username)
        return true;
    leaveGateway();
    start(config);
    return true;
}

void Backend::forgetTurn() {
    m_settleTimer.stop();
    m_interrupted = false;
    m_stopPending = false;
    m_heldQueued = false;
    m_awaitingStart = false;
    m_held.clear();
    m_heldRow = -1;
    m_stoppedRow = -1;
    m_steerSealedText.clear();
    setBusy(false);
}

void Backend::leaveGateway() {
    m_client.stop();
    m_presence.reset();
    m_browserWatch.reset();
    m_screen.reset();
    m_terminal.reset();
    m_botModel.setPresence({}, {});
    m_groups.reset();
    m_jobs.reset();
    m_briefs.reset();
    m_gbrain.reset();
    m_deviceAccess.reset();
    m_kanban.reset();
    m_tasks.reset();
    m_artifacts.reset();
    m_projects.reset();
    m_capabilities.reset();
    m_connectApps.leave();
    m_browser.clearChat();
    forgetTurn();
    m_sessionId.clear();
    m_storedId.clear();
    m_historyRead = false;
    m_rows = {};
    m_historyEntries = 0;
    m_liveRows = 0;
    m_hasOlder = false;
    m_loadingOlder = false;
    emit olderChanged();
    m_botName.clear();
    m_profile = QStringLiteral("default");
    m_messages.reset({});
    // The queue is the chat's, kept with its transcript, and back when the chat is.
    m_queue.clear();
    m_reader.stop();
    m_uploadRoot.clear();
    m_media.clear();
    m_botNames.clear();
    m_botModel.set({});
    m_threads.clear();
    m_threadAnchorKey = 0;
    touchThreads();
    m_botChatId.clear();
    m_chatTitle.clear();
    m_sessionRows.clear();
    m_archivedRows.clear();
    m_sessionsError.clear();
    m_sessionQuery.clear();
    m_searchHits.clear();
    ++m_searchGeneration;
    ++m_openGeneration;
    m_sessionModel.set({}, {}, {});
    emit sessionsChanged();
    emit chatChanged();
    m_redirectUnsupported = false;
    m_steerUnsupported = false;
    m_reactionsMissing = false;
    m_model.clear();
    m_modelProvider.clear();
    m_reasoning.clear();
    m_fast = false;
    m_switching = false;
    m_revision = 0;
    m_generation = 0;
    m_catalog.clear();
    m_catalogRaw.clear();
    m_modelsError.clear();
    m_catalogRead.invalidate();
    m_inboxRunningChat = false;
    m_inboxResumeIdle = false;
    m_inboxLockId.clear();
    emit chatViewOnlyChanged();
    m_chatUsage = {};
    m_contextEstimate = {};
    m_hasContextEstimate = false;
    m_reportRead = {};
    m_billingRead = {};
    m_usageCredits.clear();
    m_usageUpdatedAt = {};
    m_usageReportBusy = false;
    m_usageReportText.clear();
    m_usageReportError.clear();
    emit modelChanged();
    emit modelsChanged();
    noteModelPricesChanged();
    noteUsageChanged();
    // Its approvals stay: the gateway is watched from now on, and they can still be answered.
    forgetServerRequests(m_config.name);
    emit botChanged();
    emit readyChanged();
}

QString Backend::configPath() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/lookout/gateways.json");
}

QString Backend::cachePath() {
    // One chat per gateway today, so its transcript is one file named for the gateway. HQ's several
    // chats per bot (spec 03) will want a file per session under this directory.
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/lookout/transcripts");
}

// The last transcript paints first: the gateway may be slow, away or gone, and a chat that shows
// what was already said is still worth something.
void Backend::paintCache() {
    if (m_cachePath.isEmpty() || m_config.name.isEmpty() || m_messages.count() > 0)
        return;
    QFile file(cacheFile(m_cachePath, m_config.name, onBotChat() ? QString() : m_storedId));
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject cached = QJsonDocument::fromJson(file.readAll()).object();
    for (const QJsonValue &value : cached.value("messages").toArray()) {
        const QJsonObject entry = value.toObject();
        const QString kind = entry.value("kind").toString();
        const QString text = entry.value("text").toString();
        const QJsonArray steps = entry.value("steps").toArray();
        const QJsonArray attachments = entry.value("attachments").toArray();
        if (!kind.isEmpty() && (!text.isEmpty() || !steps.isEmpty() || !attachments.isEmpty())) {
            MessageModel::Message message{kind, text, false, steps, entry.value("row").toInteger(), 0,
                                          Transcript::reactions(entry), attachments};
            message.sideBody = entry.value("sideBody").toString();
            message.sideOpen = entry.value("sideOpen").toBool();
            message.at = entry.value("at").toDouble();
            m_messages.append(message);
        }
    }
    // Messages that were waiting come back paused: nothing goes out that nobody just asked for.
    if (m_queue.isEmpty())
        m_queue.fromJson(cached.value("queue").toArray());
    // Threads started here before, as they last were; a live one keeps what it has.
    for (const QJsonValue &value : cached.value("threads").toArray()) {
        Threads::Thread thread = Threads::Thread::fromJson(value.toObject());
        if (thread.key.isEmpty() || thread.storedId.isEmpty())
            continue;
        if (std::none_of(m_threads.cbegin(), m_threads.cend(), [&](const Threads::Thread &t) { return t.key == thread.key; }))
            m_threads.append(thread);
    }
    touchThreads();
    seedBrowserPreviews();
}

void Backend::seedBrowserPreviews() {
    QStringList texts;
    for (const MessageModel::Message &message : m_messages.all())
        if (message.kind == QLatin1String("assistant") && !message.text.isEmpty())
            texts.append(message.text);
    m_browser.seedFromHistory(texts);
}

// Written once a turn has something worth keeping, never for every delta.
void Backend::saveCache() {
    if (m_cachePath.isEmpty() || m_config.name.isEmpty())
        return;
    QJsonArray messages;
    for (int row = qMax(0, m_messages.count() - CacheMessages); row < m_messages.count(); ++row) {
        QJsonObject entry{{"kind", m_messages.at(row).kind}, {"text", m_messages.at(row).text}};
        if (m_messages.at(row).rowId > 0)
            entry.insert("row", m_messages.at(row).rowId);
        if (!m_messages.at(row).reactions.isEmpty())
            entry.insert("reactions", m_messages.at(row).reactions);
        // A photo or file is kept by its place on the gateway; this computer's copy may be gone by next time.
        QJsonArray attachments;
        for (const QJsonValue &value : m_messages.at(row).attachments) {
            QJsonObject item = value.toObject();
            item.remove("local");
            if (!item.value("path").toString().isEmpty())
                attachments.append(item);
        }
        if (!attachments.isEmpty())
            entry.insert("attachments", attachments);
        if (m_messages.at(row).at > 0)
            entry.insert("at", qint64(m_messages.at(row).at));
        if (!m_messages.at(row).sideBody.isEmpty()) {
            entry.insert("sideBody", m_messages.at(row).sideBody);
            entry.insert("sideOpen", m_messages.at(row).sideOpen);
        }
        // A turn's steps are kept without their outputs, which the gateway still has.
        QJsonArray steps;
        for (const QJsonValue &step : m_messages.at(row).steps)
            steps.append(Steps::withoutOutput(step.toObject()));
        if (!steps.isEmpty())
            entry.insert("steps", steps);
        messages.append(entry);
    }
    QDir().mkpath(m_cachePath);
    QSaveFile file(cacheFile(m_cachePath, m_config.name, onBotChat() ? QString() : m_storedId));
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    QJsonObject cache{{"gateway", m_config.name}, {"messages", messages}};
    if (!m_queue.isEmpty())
        cache.insert("queue", m_queue.toJson());
    QJsonArray threads;
    for (Threads::Thread &thread : m_threads) {
        if (thread.parentChat != m_storedId || m_storedId.isEmpty())
            continue;
        // A thread under a message that had no stored row yet hangs by that row from now on.
        if (thread.anchorRowId <= 0 && thread.anchorKey != 0) {
            const int row = m_messages.rowOfKey(thread.anchorKey);
            if (row >= 0)
                thread.anchorRowId = m_messages.at(row).rowId;
        }
        threads.append(thread.toJson());
    }
    if (!threads.isEmpty())
        cache.insert("threads", threads);
    file.write(QJsonDocument(cache).toJson());
    file.commit();
}

QList<GatewayConfig> Backend::readGateways(const QString &path, QString *error) {
    QList<GatewayConfig> gateways;
    QFile file(path);
    if (!file.exists())
        return gateways;
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = file.errorString();
        return gateways;
    }
    QJsonParseError parse{};
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parse);
    if (parse.error != QJsonParseError::NoError) {
        if (error)
            *error = QStringLiteral("%1 isn't valid JSON: %2").arg(path, parse.errorString());
        return gateways;
    }
    for (const QJsonValue &value : document.object().value("gateways").toArray()) {
        const QJsonObject entry = value.toObject();
        GatewayConfig config{entry.value("name").toString(), QUrl(entry.value("url").toString()),
                             entry.value("username").toString(), entry.value("kind").toString("password")};
        if (!config.name.isEmpty() && config.url.isValid())
            gateways.append(config);
    }
    return gateways;
}

bool Backend::writeGateways(const QString &path, const QList<GatewayConfig> &gateways, QString *error) {
    QJsonArray list;
    for (const GatewayConfig &config : gateways) {
        QJsonObject entry{{"name", config.name}, {"url", config.url.toString()}, {"username", config.username}};
        if (config.kind != QLatin1String("password"))
            entry.insert("kind", config.kind); // a password gateway, the usual kind, says nothing
        list.append(entry);
    }
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error)
            *error = file.errorString();
        return false;
    }
    file.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    file.write(QJsonDocument(QJsonObject{{"gateways", list}}).toJson());
    if (!file.commit()) {
        if (error)
            *error = file.errorString();
        return false;
    }
    return true;
}

// ---- The queue, and corrections that go into a running reply (HQ's spec 3x-composer, §1, §15, §16)

bool Backend::canSteer() const {
    return m_busy && ready() && !m_interrupted && !m_stopPending && m_held.isEmpty() && !m_redirectUnsupported
           && !m_steer.active && !asking();
}

void Backend::drainSoon() {
    QTimer::singleShot(0, this, &Backend::drainHead);
}

void Backend::drainHead() {
    if (m_queue.isEmpty() || m_queue.paused() || m_busy || !ready() || m_steer.active
        || m_queue.first().id == m_queue.editingId())
        return;
    if (!m_queue.first().attachments.isEmpty()) {
        if (m_interrupted)
            return; // its photos are attached once the stopped turn has ended
        const QueueModel::Item item = m_queue.takeFirst();
        QList<Attachments::Draft> drafts;
        for (const QJsonValue &draft : item.attachments)
            drafts.append(Attachments::Draft::fromJson(draft.toObject()));
        deliverWithAttachments(item.text, drafts, true);
        return;
    }
    const QueueModel::Item item = m_queue.takeFirst();
    // A command left in the queue by an older Lookout runs as a command, not as words to the bot.
    if (item.attachments.isEmpty() && QueueModel::isSlashCommand(item.text)) {
        runSlash(item.text);
        return;
    }
    // queued: it waits for any turn still ending on the gateway rather than correcting it.
    deliver(item.text, false, true);
}

bool Backend::sendQueuedNow(const QString &id) {
    const QueueModel::Item *item = m_queue.item(id);
    if (!item || !m_queue.editingId().isEmpty() || m_steer.active || !ready())
        return false;
    const QString text = item->text;
    if (m_busy) {
        if (!canSteer() || !item->attachments.isEmpty() || !QueueModel::steerable(text))
            return false;
        steer(text, id);
        return true;
    }
    m_queue.moveToFront(id);
    m_queue.setPaused(false);
    drainHead();
    return true;
}

bool Backend::stopAndSend(const QString &id) {
    if (m_queue.indexOf(id) < 0 || !m_queue.editingId().isEmpty() || m_steer.active || !ready())
        return false;
    if (!m_busy)
        return sendQueuedNow(id);
    m_queue.moveToFront(id);
    stop(); // pauses the queue, so it's let go again here: this one goes once the stop lands
    m_queue.setPaused(false);
    saveCache();
    drainSoon();
    return true;
}

void Backend::deleteQueued(const QString &id) {
    if (id == m_queue.sendingId())
        return;
    m_queue.remove(id);
    saveCache();
    drainSoon();
}

QString Backend::editQueued(const QString &id) {
    if (!m_queue.editingId().isEmpty() || id == m_queue.sendingId())
        return {};
    const QString text = m_queue.textOf(id);
    if (!text.isEmpty())
        m_queue.setEditingId(id);
    return text;
}

bool Backend::saveQueued(const QString &text) {
    const QString id = m_queue.editingId();
    if (id.isEmpty() || text.trimmed().isEmpty())
        return false;
    m_queue.setText(id, text.trimmed());
    m_queue.setEditingId({});
    saveCache();
    drainSoon();
    return true;
}

void Backend::cancelQueuedEdit() {
    m_queue.setEditingId({});
    drainSoon();
}

void Backend::resumeQueue() {
    m_queue.setPaused(false);
    drainSoon();
}

bool Backend::sendFromEmptyField() {
    if (m_queue.isEmpty() || m_queue.paused() || !m_queue.editingId().isEmpty() || !ready())
        return false;
    if (m_busy)
        return sendQueuedNow(m_queue.first().id);
    drainHead();
    return true;
}

// The reply is sealed where it stands and the correction's bubble goes under it, so whatever the bot says
// after it lands below (HQ's appendMidTurnUserMessage). Then session.redirect hands it to the turn.
void Backend::steer(const QString &text, const QString &queueId) {
    m_reader.stop();
    const int serial = m_steer.serial + 1;
    m_steer = Steer();
    m_steer.serial = serial;
    m_steer.active = true;
    m_steer.queueId = queueId;
    m_steer.text = text;
    m_steer.wasStreaming = m_messages.streamingRow() >= 0;
    m_steer.sealedRow = sealReply();
    if (m_steer.sealedRow >= 0)
        m_steerSealedText = m_messages.at(m_steer.sealedRow).text;
    m_messages.append({QStringLiteral("user"), text, false});
    m_steer.row = m_messages.count() - 1;
    if (!queueId.isEmpty())
        m_queue.setSendingId(queueId);
    emit canSteerChanged();
    m_client.call(QStringLiteral("session.redirect"),
                  QJsonObject{{"session_id", m_sessionId}, {"text", text}, {"profile", m_profile}},
                  [this, serial](const QJsonValue &result, const QJsonObject &error) {
        if (serial != m_steer.serial || !m_steer.active)
            return;
        if (!error.isEmpty()) {
            if (unsupported(error))
                m_redirectUnsupported = true; // so Send now isn't offered while a reply runs from now on
            steerFailed(serial);
            return;
        }
        const QJsonObject answer = result.toObject();
        const QString status = answer.value("status").toString();
        if (status == QLatin1String("redirected"))
            steerTaken(serial, false);
        else if (status == QLatin1String("queued"))
            steerTaken(serial, true); // the gateway runs it as the next turn
        else if (status == QLatin1String("rejected") && answer.value("delivered").toBool(true))
            steerFallback(serial); // a live agent that is summarizing can still take it at its next step
        else if (status == QLatin1String("rejected"))
            steerFailed(serial);
        else
            steerTaken(serial, false); // the gateway may have it: never send it a second time
    });
}

// session.steer feeds the running reply after its next tool batch, where redirect couldn't (spec 3x, §15.4).
void Backend::steerFallback(int serial) {
    if (m_steerUnsupported || !m_busy || m_interrupted) {
        steerFailed(serial);
        return;
    }
    m_client.call(QStringLiteral("session.steer"),
                  QJsonObject{{"session_id", m_sessionId}, {"text", m_steer.text}, {"profile", m_profile}},
                  [this, serial](const QJsonValue &result, const QJsonObject &error) {
        if (serial != m_steer.serial || !m_steer.active)
            return;
        if (!error.isEmpty()) {
            if (unsupported(error))
                m_steerUnsupported = true;
            steerFailed(serial);
            return;
        }
        const QJsonObject answer = result.toObject();
        const QString status = answer.value("status").toString();
        if (status == QLatin1String("queued") || status == QLatin1String("redirected")) {
            steerTaken(serial, false);
            emit notice(tr("%1 is summarizing. This joins the reply at its next step.").arg(m_botName));
        } else if (answer.value("delivered").toBool(true) && status != QLatin1String("rejected")) {
            steerTaken(serial, false);
        } else {
            steerFailed(serial);
        }
    });
}

void Backend::steerTaken(int serial, bool nextTurn) {
    if (serial != m_steer.serial)
        return;
    if (nextTurn) {
        // The reply carries on in its own bubble, and the correction moves to the newest end.
        unsealSteer();
        if (m_steer.row >= 0 && m_steer.row < m_messages.count() && m_steer.row != m_messages.count() - 1) {
            const MessageModel::Message moved = m_messages.at(m_steer.row);
            m_messages.remove(m_steer.row);
            m_messages.append(moved);
        }
    }
    ++m_liveRows; // the gateway stores the correction as a row
    if (!m_steer.queueId.isEmpty())
        m_queue.remove(m_steer.queueId);
    endSteer();
    saveCache();
}

// Not taken: the bubble goes, the reply carries on where it was, and the words wait for the next turn.
void Backend::steerFailed(int serial) {
    if (serial != m_steer.serial)
        return;
    unsealSteer();
    if (m_steer.row >= 0 && m_steer.row < m_messages.count() && m_messages.at(m_steer.row).kind == QLatin1String("user")
        && m_messages.at(m_steer.row).text == m_steer.text)
        m_messages.remove(m_steer.row);
    if (m_steer.queueId.isEmpty())
        m_queue.add(m_steer.text);
    m_queue.setSendingId({});
    if (m_busy)
        emit notice(Diagnostics::failed(tr("Couldn't add this to the running reply. It'll send after this reply.")));
    endSteer();
    saveCache();
    drainSoon();
}

void Backend::endSteer() {
    m_steer.active = false;
    m_steer.row = -1;
    m_steer.sealedRow = -1;
    m_steer.queueId.clear();
    m_steer.text.clear();
    emit canSteerChanged();
}

// Only while the turn runs and nothing opened since: the sealed bubble streams on.
void Backend::unsealSteer() {
    const int sealed = m_steer.sealedRow;
    if (m_busy && sealed >= 0 && m_steer.row == sealed + 1 && m_steer.row == m_messages.count() - 1
        && m_messages.streamingRow() < 0)
        m_messages.update(sealed, m_messages.at(sealed).text, m_steer.wasStreaming);
    m_steerSealedText.clear();
}

// ---- Lookout's own settings

QString Backend::settingsPath() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/lookout/settings.json");
}

void Backend::setSettingsPath(const QString &path) {
    m_settingsPath = path;
    readSettings();
}

void Backend::setSendMode(const QString &mode) {
    const QString chosen = normalMode(mode);
    if (chosen == m_sendMode)
        return;
    m_sendMode = chosen;
    writeSettings();
    emit sendModeChanged();
}

void Backend::readSettings() {
    QFile file(m_settingsPath);
    if (m_settingsPath.isEmpty() || !file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject settings = QJsonDocument::fromJson(file.readAll()).object();
    const QString mode = normalMode(settings.value("send_while_replying").toString());
    m_chatTabsOn = settings.value("chat_tabs").toBool(true);
    {
        const QJsonObject inspector = settings.value("inspector").toObject();
        const bool open = inspector.value("open").toBool();
        QString tab = inspector.value("tab").toString();
        if (!QStringList{"activity", "library", "tools", "sessions"}.contains(tab))
            tab = QStringLiteral("activity");
        if (open != m_inspectorOpen || tab != m_inspectorTab) {
            m_inspectorOpen = open;
            m_inspectorTab = tab;
            emit inspectorChanged();
        }
    }
    m_autoNoted.clear();
    for (const QJsonValue &chat : settings.value("auto_noted").toArray())
        m_autoNoted.append(chat.toString());
    QStringList favorites;
    for (const QJsonValue &key : settings.value("favorite_models").toArray())
        if (!key.toString().isEmpty() && !favorites.contains(key.toString()))
            favorites.append(key.toString());
    if (favorites != m_favorites) {
        m_favorites = favorites;
        emit favoriteModelsChanged();
    }
    if (mode != m_sendMode) {
        m_sendMode = mode;
        emit sendModeChanged();
    }
    QString group = settings.value("chats_group").toString();
    if (!QStringList{"date", "bot", "project", "status", "flat"}.contains(group))
        group = settings.value("group_by_project").toBool() ? QStringLiteral("project") : QStringLiteral("date");
    const bool groupingMoved = group != m_chatsGroup;
    m_chatsGroup = group;
    const QString sort = settings.value("chats_sort").toString();
    m_chatsSort = sort == u"created" || sort == u"status" ? sort : QStringLiteral("updated");
    QStringList folded;
    for (const QJsonValue &v : settings.value("sidebar_folded").toArray())
        if (QStringList{"bots", "groups", "chats"}.contains(v.toString()) && !folded.contains(v.toString()))
            folded << v.toString();
    if (folded != m_sidebarFolded) {
        m_sidebarFolded = folded;
        emit sidebarFoldedChanged();
    }
    if (settings.contains("rail_pins")) {
        QStringList pins;
        for (const QJsonValue &v : settings.value("rail_pins").toArray())
            if (railPlaces().contains(v.toString()) && !pins.contains(v.toString()))
                pins << v.toString();
        if (pins != m_railPins) {
            m_railPins = pins;
            emit railPinsChanged();
        }
    }
    m_readingSettings = true;
    m_projects.setSaved(settings.value("projects").toObject());
    m_botOrders = settings.value("bot_orders").toObject();
    m_windowTabsSaved = settings.value("window_tabs").toObject();
    m_chatColors = settings.value("chat_colors").toObject();
    m_chatOrders = settings.value("chat_orders").toObject();
    if (settings.contains("prompt_library"))
        m_promptLibrary.fromData(QJsonDocument(settings.value("prompt_library").toArray()).toJson(QJsonDocument::Compact));
    m_settingsStamps = settings.value("settings_stamps").toObject();
    applyBotOrders();
    m_providersPage.setSaved(settings.value("providers").toObject());
    m_tiles.setSaved(settings.value("tiles").toObject());
    m_sync.setSaved(settings.value("sync").toObject());
    m_screen.setSaved(settings.value("screen").toObject());
    m_memo.setSaved(settings.value("memos").toObject());
    {
        const QJsonObject voice = settings.value("voice").toObject();
        const bool was = readRepliesAloud();
        m_readRepliesChosen = voice.contains("read_replies");
        m_readReplies = voice.value("read_replies").toBool();
        m_gatewayAutoTts = voice.value("gateway_auto_tts").toBool();
        m_voiceInstall = voice.value("install").toString();
        m_liveWordsOn = voice.value("live_words").toBool(true);
        m_wordsSource = voice.value("words_from").toString() == QLatin1String("hermes") ? QStringLiteral("hermes") : QStringLiteral("computer");
        m_wordFixes.clear();
        for (const QJsonValue &fix : voice.value("word_fixes").toArray()) {
            const QString heard = fix.toObject().value("heard").toString(), meant = fix.toObject().value("meant").toString();
            if (!heard.isEmpty() && !meant.isEmpty() && m_wordFixes.size() < 200)
                m_wordFixes.append({heard, meant});
        }
        emit wordFixesChanged();
        const QString engine = voice.value("engine").toString();
        m_voiceEngine = engine == QLatin1String("grok-live") || engine == QLatin1String("gpt-live") || engine == QLatin1String("standard") ? engine : QString();
        if (was != readRepliesAloud())
            emit readRepliesAloudChanged();
    }
    {
        const QJsonObject tools = settings.value("tool_calls").toObject();
        m_showToolSteps = tools.value("show").toBool(true);
        static const QStringList styles{"line", "rows", "bubbles", "bottom", "header"};
        m_toolStyle = styles.contains(tools.value("style").toString()) ? tools.value("style").toString() : QStringLiteral("line");
        m_keepToolSteps = tools.value("after_reply").toString() != QLatin1String("hide");
        applyToolLook();
        emit toolLookChanged();
    }
    m_memoPlayer.setSpeed(settings.value("memos").toObject().value("speed").toDouble(1));
    m_capabilities.setSavedSettings(settings.value("capabilities").toObject());
    m_connectApps.setSaved(settings.value("connect_apps").toObject());
    m_browser.setSaved(settings.value("browser_previews").toObject());
    m_terminal.setSaved(settings.value("terminal").toObject());
    const QString starMode = settings.value("starmap_mode").toString();
    if (starMode == QLatin1String("map") || starMode == QLatin1String("list"))
        m_starMap.setMode(starMode);
    m_readingSettings = false;
    if (groupingMoved) {
        emit sessionsChanged();
        if (m_client.status() == GatewayClient::Status::Connected)
            showSessions();
    }
    const QJsonObject remembered = settings.value("open_chats").toObject();
    m_rememberedChats.clear();
    for (auto it = remembered.begin(); it != remembered.end(); ++it) {
        const QJsonArray pair = it.value().toArray();
        if (pair.size() == 2 && !pair.at(1).toString().isEmpty())
            m_rememberedChats.insert(it.key(), {pair.at(0).toString(), pair.at(1).toString()});
    }
    m_settingsSeen[0] = sharedSettings(false);
    m_settingsSeen[1] = sharedSettings(true);
}

// A restart should come back to the chat you left, not to the bot's own chat. Real HQ keeps that on the
// gateway; Lookout keeps it here, one per gateway, beside its other settings.
void Backend::rememberChat() {
    if (m_config.name.isEmpty())
        return;
    const QString chat = onBotChat() ? QString() : m_storedId;
    if (chat.isEmpty()) {
        if (m_rememberedChats.remove(m_config.name) == 0)
            return;
    } else if (m_rememberedChats.value(m_config.name) == QStringList{m_profile, chat}) {
        return;
    } else {
        m_rememberedChats.insert(m_config.name, {m_profile, chat});
    }
    writeSettings();
}

namespace {
const QString FavoritesKey = QStringLiteral("hermes.desktop.favorite-models|{account}");
const QStringList SettingKeys{QStringLiteral("hqn.sendWhileBusy"), QStringLiteral("hq.voice.readRepliesAloud"),
                              QStringLiteral("hq.voice.liveWords"), QStringLiteral("hq.voice.memoSpeed"), QStringLiteral("hq.chat.toolCallStyle"),
                              QStringLiteral("hq.chat.toolCallsAfterReply"), FavoritesKey};

// A string list kept as HQ keeps it: the JSON of the list, as data.
QJsonObject dataList(const QStringList &list) {
    return {{"d", QString::fromLatin1(QJsonDocument(QJsonArray::fromStringList(list)).toJson(QJsonDocument::Compact).toBase64())}};
}
QStringList listOf(const QJsonValue &encoded) {
    QStringList out;
    for (const QJsonValue &v : QJsonDocument::fromJson(QByteArray::fromBase64(encoded.toObject().value("d").toString().toLatin1())).array())
        if (v.isString() && !v.toString().isEmpty() && !out.contains(v.toString()))
            out << v.toString();
    return out;
}
// HQ's UiPreferencesMerge.rebaseList: removals on either side stick, additions on both survive.
QStringList rebaseList(const QStringList &base, const QStringList &theirs, const QStringList &mine) {
    const auto reordered = [&](const QStringList &list) {
        QStringList projected, baseProjected;
        for (const QString &x : list)
            if (base.contains(x))
                projected << x;
        for (const QString &x : base)
            if (list.contains(x))
                baseProjected << x;
        return projected != baseProjected;
    };
    const bool theirsFirst = reordered(theirs) && !reordered(mine);
    const QStringList &first = theirsFirst ? theirs : mine, &second = theirsFirst ? mine : theirs;
    QStringList out;
    for (const QString &x : first)
        if (!(base.contains(x) && (!theirs.contains(x) || !mine.contains(x))) && !out.contains(x))
            out << x;
    for (const QString &x : second)
        if (!out.contains(x) && !base.contains(x))
            out << x;
    return out;
}
const QStringList LibraryKeys{QStringLiteral("hq.voice.wordFixes"), QStringLiteral("hq.prompts.library")};
} // namespace

QString Backend::stampsKey(bool library) const {
    return library ? m_config.name + QChar(0x1F) + QStringLiteral("library") : m_config.name;
}

QJsonObject Backend::sharedSettings(bool library) const {
    // HQ's keys (SyncedSettingKeys) for what Lookout has, each only when set away from HQ's default.
    QJsonObject out;
    if (library) {
        if (!m_wordFixes.isEmpty()) {
            // As HQ keeps them: the JSON of [{heard, meant}], as data.
            QJsonArray fixes;
            for (const Tidy::WordFix &fix : m_wordFixes)
                fixes.append(QJsonObject{{"heard", fix.heard}, {"meant", fix.meant}});
            out.insert("hq.voice.wordFixes",
                       QJsonObject{{"d", QString::fromLatin1(QJsonDocument(fixes).toJson(QJsonDocument::Compact).toBase64())}});
        }
        if (m_promptLibrary.count() > 0)
            out.insert("hq.prompts.library", QJsonObject{{"d", QString::fromLatin1(m_promptLibrary.toData().toBase64())}});
        return out;
    }
    if (m_sendMode != QLatin1String("auto"))
        out.insert("hqn.sendWhileBusy", QJsonObject{{"s", m_sendMode}});
    if (m_readReplies)
        out.insert("hq.voice.readRepliesAloud", QJsonObject{{"b", true}});
    if (!m_liveWordsOn)
        out.insert("hq.voice.liveWords", QJsonObject{{"b", false}});
    if (m_memoPlayer.speed() != 1.0)
        out.insert("hq.voice.memoSpeed", QJsonObject{{"n", m_memoPlayer.speed()}});
    if (m_toolStyle != QLatin1String("line"))
        out.insert("hq.chat.toolCallStyle", QJsonObject{{"s", m_toolStyle}});
    if (!m_keepToolSteps)
        out.insert("hq.chat.toolCallsAfterReply", QJsonObject{{"s", "hide"}});
    if (!m_favorites.isEmpty())
        out.insert(FavoritesKey, dataList(m_favorites)); // per gateway account, as HQ keeps it
    return out;
}

void Backend::noteSharedSettings() {
    if (m_config.name.isEmpty() || m_adoptingSettings)
        return;
    for (const bool library : {false, true}) {
        const QJsonObject now = sharedSettings(library);
        QJsonObject stamps = m_settingsStamps.value(stampsKey(library)).toObject();
        bool changed = false;
        const double clock = double(QDateTime::currentMSecsSinceEpoch());
        QStringList keys = now.keys() + m_settingsSeen[library].keys();
        keys.removeDuplicates();
        for (const QString &key : std::as_const(keys))
            if (now.value(key) != m_settingsSeen[library].value(key)) {
                stamps.insert(key, std::max(clock, stamps.value(key).toDouble() + 1));
                changed = true;
            }
        m_settingsSeen[library] = now;
        if (!changed)
            continue;
        m_settingsStamps.insert(stampsKey(library), stamps);
        m_sync.changed(library ? QStringLiteral("library") : QStringLiteral("settings"));
    }
}

QJsonObject Backend::settingsDocument(bool library) const {
    QJsonObject doc = m_settingsSynced[library];
    const QJsonObject stamps = m_settingsStamps.value(stampsKey(library)).toObject();
    const QJsonObject now = sharedSettings(library);
    for (const QString &key : library ? LibraryKeys : SettingKeys) {
        // A setting never changed here and still at its default is HQ's to say.
        double at = stamps.value(key).toDouble();
        if (at <= 0 && !now.contains(key))
            continue;
        if (at <= 0)
            at = 1; // set before settings synced: the oldest time there is, so the gateway's copy wins a tie
        doc.insert(key, QJsonObject{{"at", at}, {"v", now.contains(key) ? now.value(key) : QJsonValue(QJsonValue::Null)}});
    }
    return doc;
}

void Backend::adoptSettings(const QJsonObject &doc, bool library, int merge, const QJsonObject &base) {
    m_settingsSynced[library] = doc;
    QJsonObject stamps = m_settingsStamps.value(stampsKey(library)).toObject();
    const QJsonObject here = sharedSettings(library);
    bool goesUp = false;
    m_adoptingSettings = true;
    for (auto it = doc.begin(); it != doc.end(); ++it) {
        const QJsonObject entry = it.value().toObject();
        const double at = entry.value("at").toDouble();
        double mine = stamps.value(it.key()).toDouble();
        if (mine <= 0 && here.contains(it.key()))
            mine = 1;
        if (!library && it.key() == FavoritesKey) {
            // A list, merged as HQ merges it (Replace 0, FirstContact 1, Rebase 2): on a first contact both
            // devices' stars are kept; on a rebase a star taken off on either side stays off.
            const QStringList local = m_favorites, remote = listOf(entry.value("v"));
            const QStringList was = listOf(base.value(it.key()).toObject().value("v"));
            QStringList chosen = local;
            if (merge == 1) {
                chosen = local.isEmpty() ? remote : remote.isEmpty() ? local : local;
                for (const QString &x : remote)
                    if (!chosen.contains(x))
                        chosen << x;
            } else if (merge == 2) {
                const bool localChanged = local != was, remoteChanged = remote != was;
                chosen = !localChanged && remoteChanged ? remote : localChanged && remoteChanged ? rebaseList(was, remote, local) : local;
            } else if (at > mine || (mine <= 1 && at >= mine)) {
                chosen = remote;
            }
            if (chosen != local) {
                m_favorites = chosen;
                emit favoriteModelsChanged();
            }
            stamps.insert(it.key(), chosen == remote ? std::max(at, mine) : std::max({double(QDateTime::currentMSecsSinceEpoch()), at + 1, mine + 1}));
            goesUp = goesUp || chosen != remote;
            continue;
        }
        if (at <= mine)
            continue; // this computer's copy is as new
        const QJsonObject v = entry.value("v").toObject();
        const QString &key = it.key();
        if (library && key == u"hq.voice.wordFixes") {
            QList<Tidy::WordFix> fixes;
            const QJsonArray list = QJsonDocument::fromJson(QByteArray::fromBase64(v.value("d").toString().toLatin1())).array();
            for (const QJsonValue &fix : list) {
                const QString heard = fix.toObject().value("heard").toString().trimmed();
                const QString meant = fix.toObject().value("meant").toString().trimmed();
                if (!heard.isEmpty() && !meant.isEmpty() && fixes.size() < 200)
                    fixes.append({heard, meant});
            }
            m_wordFixes = fixes;
            emit wordFixesChanged();
        } else if (library && key == u"hq.prompts.library") {
            if (v.isEmpty())
                m_promptLibrary.setPrompts({});
            else if (!m_promptLibrary.fromData(QByteArray::fromBase64(v.value("d").toString().toLatin1())))
                continue;
        } else if (library) {
            continue;
        } else if (key == u"hqn.sendWhileBusy")
            setSendMode(v.value("s").toString(QStringLiteral("auto")));
        else if (key == u"hq.voice.readRepliesAloud")
            setReadRepliesAloud(v.value("b").toBool(false));
        else if (key == u"hq.voice.liveWords")
            setLiveWordsOn(v.value("b").toBool(true));
        else if (key == u"hq.chat.toolCallStyle")
            setToolStyle(v.value("s").toString(QStringLiteral("line")));
        else if (key == u"hq.chat.toolCallsAfterReply")
            setKeepToolSteps(v.value("s").toString() != QLatin1String("hide"));
        else if (key == u"hq.voice.memoSpeed") {
            const double speed = v.value("n").toDouble(1);
            m_memoPlayer.setSpeed(speed == 1.5 || speed == 2 ? speed : 1);
        } else
            continue;
        stamps.insert(key, at);
    }
    m_adoptingSettings = false;
    m_settingsSeen[library] = sharedSettings(library);
    if (!m_config.name.isEmpty())
        m_settingsStamps.insert(stampsKey(library), stamps);
    writeSettings();
    if (goesUp)
        m_sync.changed(QStringLiteral("settings")); // a merged list goes back up
}

bool Backend::chatsManual() const { return m_chatOrders.value(m_config.name).toObject().value("manual").toBool(); }

QStringList Backend::chatOrder() const {
    QStringList out;
    for (const QJsonValue &v : m_chatOrders.value(m_config.name).toObject().value("order").toArray())
        out << v.toString();
    return out;
}

void Backend::keepChatOrder(bool manual, const QStringList &order) {
    if (m_config.name.isEmpty())
        return;
    QJsonObject saved;
    if (manual)
        saved.insert("manual", true);
    if (!order.isEmpty())
        saved.insert("order", QJsonArray::fromStringList(order.mid(qMax<qsizetype>(0, order.size() - 1000))));
    if (saved == m_chatOrders.value(m_config.name).toObject())
        return;
    if (saved.isEmpty())
        m_chatOrders.remove(m_config.name);
    else
        m_chatOrders.insert(m_config.name, saved);
    if (!m_readingSettings)
        writeSettings();
    showSessions();
    emit sessionsChanged();
    if (!m_adoptingSessions)
        m_sync.changed(QStringLiteral("sessions"));
}

void Backend::setChatsManual(bool manual) {
    if (manual == chatsManual())
        return;
    // Manual keeps every chat where it is now; Recent Activity keeps your order for when you come back to it.
    keepChatOrder(manual, manual ? m_sessionModel.drawnOrder() : chatOrder());
}

void Backend::setChatColors(const QJsonObject &colors) {
    if (m_config.name.isEmpty() || colors == chatColors())
        return;
    if (colors.isEmpty())
        m_chatColors.remove(m_config.name);
    else
        m_chatColors.insert(m_config.name, colors);
    if (!m_readingSettings)
        writeSettings();
    showSessions();
}

void Backend::setSessionColor(const QString &profile, const QString &id, int color) {
    QString key = id;
    for (const QList<Sessions::Row> *list : {&m_sessionRows, &m_archivedRows})
        for (const Sessions::Row &row : *list)
            if (row.id == id && (row.profile == profile || profile.isEmpty()))
                key = Sessions::ChatColors::key(row);
    QJsonObject colors = chatColors();
    if (color >= 0 && color < Sessions::ChatColors::Count)
        colors.insert(key, color);
    else
        colors.remove(key);
    setChatColors(colors);
    m_sync.changed(QStringLiteral("sessions"));
}

QVariantList Backend::sheetRows(const QVariantMap &sheet, const QString &filter, int sort, bool descending) const {
    return Sheets::rowsFor(sheet, filter, sort, descending);
}

QStringList Backend::chatColorNames() const { return Sessions::ChatColors::names(); }
QString Backend::chatColorCss(int index) const { return Sessions::ChatColors::css(index); }

void Backend::applyBotOrders() {
    const QJsonObject saved = m_botOrders.value(m_config.name).toObject();
    QStringList pins;
    for (const QJsonValue &v : saved.value("pin_order").toArray())
        pins << v.toString();
    std::optional<QStringList> rows;
    if (saved.value("row_order").isArray()) {
        QStringList list;
        for (const QJsonValue &v : saved.value("row_order").toArray())
            list << v.toString();
        rows = list;
    }
    m_botModel.setOrders(pins, rows);
}

void Backend::keepBotOrders() {
    if (m_config.name.isEmpty())
        return;
    QJsonObject saved;
    if (!m_botModel.pinOrder().isEmpty())
        saved.insert("pin_order", QJsonArray::fromStringList(m_botModel.pinOrder()));
    if (const auto rows = m_botModel.rowOrder())
        saved.insert("row_order", QJsonArray::fromStringList(*rows));
    if (saved.isEmpty())
        m_botOrders.remove(m_config.name);
    else
        m_botOrders.insert(m_config.name, saved);
    if (!m_readingSettings)
        writeSettings();
}

void Backend::writeSettings() {
    if (!m_readingSettings)
        noteSharedSettings(); // a shared setting changed: stamped, and on its way to the gateway
    if (m_settingsPath.isEmpty())
        return;
    QJsonObject settings;
    QFile current(m_settingsPath);
    if (current.open(QIODevice::ReadOnly))
        settings = QJsonDocument::fromJson(current.readAll()).object(); // what this version doesn't know stays
    current.close();
    settings.insert("send_while_replying", m_sendMode);
    {
        QJsonObject tools;
        if (!m_showToolSteps)
            tools.insert("show", false);
        if (m_toolStyle != QLatin1String("line"))
            tools.insert("style", m_toolStyle);
        if (!m_keepToolSteps)
            tools.insert("after_reply", QStringLiteral("hide"));
        if (tools.isEmpty())
            settings.remove("tool_calls");
        else
            settings.insert("tool_calls", tools);
    }
    if (m_chatTabsOn)
        settings.remove("chat_tabs");
    else
        settings.insert("chat_tabs", false);
    settings.insert("auto_noted", QJsonArray::fromStringList(m_autoNoted));
    if (m_favorites.isEmpty())
        settings.remove("favorite_models");
    else
        settings.insert("favorite_models", QJsonArray::fromStringList(m_favorites));
    if (m_rememberedChats.isEmpty()) {
        settings.remove("open_chats");
    } else {
        QJsonObject chats;
        for (auto it = m_rememberedChats.cbegin(); it != m_rememberedChats.cend(); ++it)
            chats.insert(it.key(), QJsonArray{it.value().value(0), it.value().value(1)});
        settings.insert("open_chats", chats);
    }
    const QJsonObject providers = m_providersPage.saved();
    if (providers.isEmpty())
        settings.remove("providers");
    else
        settings.insert("providers", providers);
    QJsonObject memos = m_memo.saved();
    if (m_memoPlayer.speed() != 1)
        memos.insert("speed", m_memoPlayer.speed());
    else
        memos.remove("speed");
    if (memos.isEmpty())
        settings.remove("memos");
    else
        settings.insert("memos", memos);
    QJsonObject voice;
    if (m_readRepliesChosen)
        voice.insert("read_replies", m_readReplies);
    if (m_gatewayAutoTts)
        voice.insert("gateway_auto_tts", true);
    if (!m_voiceInstall.isEmpty())
        voice.insert("install", m_voiceInstall);
    if (!m_liveWordsOn)
        voice.insert("live_words", false);
    if (m_wordsSource == QLatin1String("hermes"))
        voice.insert("words_from", QStringLiteral("hermes"));
    if (!m_wordFixes.isEmpty()) {
        QJsonArray fixes;
        for (const Tidy::WordFix &fix : std::as_const(m_wordFixes))
            fixes.append(QJsonObject{{"heard", fix.heard}, {"meant", fix.meant}});
        voice.insert("word_fixes", fixes);
    }
    if (!m_voiceEngine.isEmpty())
        voice.insert("engine", m_voiceEngine);
    if (voice.isEmpty())
        settings.remove("voice");
    else
        settings.insert("voice", voice);
    if (m_screen.saved().isEmpty())
        settings.remove("screen");
    else
        settings.insert("screen", m_screen.saved());
    const QJsonObject sync = m_sync.saved();
    if (sync.isEmpty())
        settings.remove("sync");
    else
        settings.insert("sync", sync);
    const QJsonObject tiles = m_tiles.saved();
    if (tiles.isEmpty())
        settings.remove("tiles");
    else
        settings.insert("tiles", tiles);
    if (m_settingsStamps.isEmpty())
        settings.remove("settings_stamps");
    else
        settings.insert("settings_stamps", m_settingsStamps);
    if (m_promptLibrary.count() == 0)
        settings.remove("prompt_library");
    else
        settings.insert("prompt_library", QJsonDocument::fromJson(m_promptLibrary.toData()).array());
    if (m_chatOrders.isEmpty())
        settings.remove("chat_orders");
    else
        settings.insert("chat_orders", m_chatOrders);
    if (m_chatColors.isEmpty())
        settings.remove("chat_colors");
    else
        settings.insert("chat_colors", m_chatColors);
    if (m_windowTabsSaved.isEmpty())
        settings.remove("window_tabs");
    else
        settings.insert("window_tabs", m_windowTabsSaved);
    if (m_botOrders.isEmpty())
        settings.remove("bot_orders");
    else
        settings.insert("bot_orders", m_botOrders);
    const QJsonObject projects = m_projects.saved();
    if (projects.isEmpty())
        settings.remove("projects");
    else
        settings.insert("projects", projects);
    settings.insert("capabilities", m_capabilities.savedSettings());
    const QJsonObject connectApps = m_connectApps.saved();
    if (connectApps.isEmpty())
        settings.remove("connect_apps");
    else
        settings.insert("connect_apps", connectApps);
    const QJsonObject browserPreviews = m_browser.saved();
    if (browserPreviews.isEmpty())
        settings.remove("browser_previews");
    else
        settings.insert("browser_previews", browserPreviews);
    const QJsonObject terminal = m_terminal.saved();
    if (terminal.isEmpty())
        settings.remove("terminal");
    else
        settings.insert("terminal", terminal);
    settings.insert("group_by_project", groupByProject());
    settings.insert("chats_group", m_chatsGroup);
    settings.insert("chats_sort", m_chatsSort);
    if (m_sidebarFolded.isEmpty())
        settings.remove("sidebar_folded");
    else
        settings.insert("sidebar_folded", QJsonArray::fromStringList(m_sidebarFolded));
    settings.insert("rail_pins", QJsonArray::fromStringList(m_railPins));
    settings.insert("inspector", QJsonObject{{"open", m_inspectorOpen}, {"tab", m_inspectorTab}});
    settings.insert("starmap_mode", m_starMap.mode());
    QDir().mkpath(QFileInfo(m_settingsPath).absolutePath());
    QSaveFile file(m_settingsPath);
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    file.write(QJsonDocument(settings).toJson());
    file.commit();
}

// ---- A message's actions: copy, edit, rewind to here, regenerate (the Mac's chat actions)

void Backend::copyText(const QString &text) const {
    if (QClipboard *clipboard = QGuiApplication::clipboard())
        clipboard->setText(text);
}

QVariantList Backend::markdownTables(const QString &markdown) const {
    QVariantList out;
    for (const Tables::Table &table : Tables::parse(markdown)) {
        QVariantList rows;
        rows.append(table.headers);
        for (const QStringList &row : table.rows)
            rows.append(row);
        QVariantList numeric;
        for (const bool number : Tables::numericColumns(table))
            numeric.append(number);
        out.append(QVariantMap{{"title", table.title}, {"rows", rows}, {"numeric", numeric}, {"plain", Tables::plain(table)}});
    }
    return out;
}

bool Backend::canRewind(int key) const {
    const int row = m_messages.rowOfKey(key);
    if (row < 0 || m_busy || !ready())
        return false;
    const MessageModel::Message &message = m_messages.at(row);
    return message.kind == QLatin1String("user") && message.rowId > 0 && !message.text.trimmed().isEmpty();
}

bool Backend::hasLaterMessages(int key) const {
    const int row = m_messages.rowOfKey(key);
    if (row < 0)
        return false;
    for (int later = row + 1; later < m_messages.count(); ++later)
        if (m_messages.at(later).kind == QLatin1String("user"))
            return true;
    return false;
}

int Backend::regenerateKey() const {
    if (m_busy || !ready())
        return 0;
    int reply = -1;
    for (int row = m_messages.count() - 1; row >= 0 && reply < 0; --row)
        if (m_messages.at(row).kind == QLatin1String("assistant"))
            reply = row;
    for (int row = reply - 1; row >= 0; --row) {
        if (m_messages.at(row).kind == QLatin1String("user"))
            return canRewind(m_messages.at(row).key) ? m_messages.at(reply).key : 0;
    }
    return 0;
}

bool Backend::rewind(int key) {
    if (!canRewind(key))
        return false;
    const int row = m_messages.rowOfKey(key);
    return rewindFrom(row, m_messages.at(row).text);
}

bool Backend::editMessage(int key, const QString &text) {
    if (!canRewind(key) || text.trimmed().isEmpty())
        return false;
    const int row = m_messages.rowOfKey(key);
    if (text.trimmed() == m_messages.at(row).text.trimmed())
        return true; // nothing changed, so nothing goes
    return rewindFrom(row, text.trimmed());
}

bool Backend::regenerate() {
    const int reply = m_messages.rowOfKey(regenerateKey());
    if (reply < 0)
        return false;
    for (int row = reply - 1; row >= 0; --row)
        if (m_messages.at(row).kind == QLatin1String("user"))
            return rewindFrom(row, m_messages.at(row).text);
    return false;
}

bool Backend::rewindFrom(int row, const QString &text) {
    const qint64 before = m_messages.at(row).rowId;
    if (before <= 0 || m_busy)
        return false;
    // Every loaded row, so the gateway can say what the ones it keeps are called now.
    QJsonArray survivors;
    for (const MessageModel::Message &message : m_messages.all())
        if (message.rowId > 0 && !survivors.contains(message.rowId))
            survivors.append(message.rowId);
    const QList<MessageModel::Message> snapshot = m_messages.all();
    m_messages.truncate(row);
    m_messages.append({QStringLiteral("user"), text, false});
    const int key = m_messages.at(m_messages.count() - 1).key;
    setBusy(true);
    m_awaitingStart = true;
    m_armed.start();
    const QJsonObject params{{"session_id", m_sessionId},         {"text", text},
                             {"profile", m_profile},              {"truncate_before_row_id", before},
                             {"confirm_truncate", true},          {"confirm_empty_truncate", true},
                             {"rebind_survivor_row_ids", survivors},
                             {"submission_id", QUuid::createUuid().toString(QUuid::WithoutBraces)}};
    m_client.call(QStringLiteral("prompt.submit"), params, [this, key, snapshot](const QJsonValue &result, const QJsonObject &error) {
        if (!error.isEmpty()) {
            // Refused: the chat as it was before, and why.
            m_awaitingStart = false;
            m_messages.reset(snapshot);
            setBusy(false);
            const QString reason = error.value("message").toString().trimmed();
            emit notice(reason.isEmpty() ? tr("Hermes didn't accept the change.") : reason);
            return;
        }
        const QJsonObject answer = result.toObject();
        const qint64 sent = answer.value("user_row_id").toInteger();
        if (sent > 0)
            m_messages.setRowId(m_messages.rowOfKey(key), sent);
        // The rows kept before the rewind may have new ids now, and a row mapped to nothing is gone.
        const QJsonObject map = answer.value("survivor_row_id_map").toObject();
        for (int at = 0; at < m_messages.count(); ++at) {
            const QString old = QString::number(m_messages.at(at).rowId);
            if (m_messages.at(at).key != key && map.contains(old))
                m_messages.setRowId(at, map.value(old).toInteger());
        }
        m_resyncAfterTurn = true;
        saveCache();
    });
    saveCache();
    return true;
}

// ---- Find in the chat (HQ's ChatFind)

QVariantList Backend::find(const QString &query) const {
    QVariantList found;
    if (query.trimmed().isEmpty())
        return found;
    const auto add = [&](int row, int piece, const QTextDocument &document) {
        for (const Find::Range &range : Find::ranges(query, document))
            found.append(QVariantMap{{"row", row}, {"piece", piece}, {"start", range.start}, {"length", range.length}});
    };
    for (int row = 0; row < m_messages.count(); ++row) {
        const MessageModel::Message &message = m_messages.at(row);
        if (message.kind == QLatin1String("user")) {
            QTextDocument document;
            document.setPlainText(message.text);
            add(row, -1, document);
        } else if (message.kind == QLatin1String("assistant")) {
            // The words as the chat draws them: its Markdown rendered, the steps between them left out.
            const QVariantList parts = m_messages.data(m_messages.index(row), MessageModel::PartsRole).toList();
            if (parts.isEmpty()) {
                QTextDocument document;
                document.setMarkdown(Transcript::prepareMarkdown(message.text));
                add(row, -1, document);
            }
            for (int piece = 0; piece < parts.size(); ++piece) {
                const QVariantMap part = parts.at(piece).toMap();
                if (part.value("kind").toString() != QLatin1String("text"))
                    continue;
                QTextDocument document;
                document.setMarkdown(part.value("markdown").toString());
                add(row, piece, document);
            }
        }
    }
    return found;
}

void Backend::highlightFind(QObject *textDocument, const QString &query, int current, const QColor &match,
                            const QColor &currentMatch) const {
    auto *quick = qobject_cast<QQuickTextDocument *>(textDocument);
    if (!quick || !quick->textDocument())
        return;
    QTextDocument *document = quick->textDocument();
    auto *highlighter = document->findChild<Find::Highlighter *>();
    if (!highlighter) {
        if (query.trimmed().isEmpty())
            return;
        highlighter = new Find::Highlighter(document);
    }
    highlighter->set(query, current, match, currentMatch);
}

// ---- Tapbacks (message.react, as HQ's Message Reactions)

bool Backend::canReact(int key) const {
    const int row = m_messages.rowOfKey(key);
    if (row < 0 || m_reactionsMissing || !ready())
        return false;
    const MessageModel::Message &message = m_messages.at(row);
    if ((message.kind != QLatin1String("user") && message.kind != QLatin1String("assistant")) || message.streaming)
        return false;
    if (message.rowId > 0)
        return true;
    // Not stored yet as far as the chat knows: the gateway can still find the newest of its kind.
    for (int later = row + 1; later < m_messages.count(); ++later)
        if (m_messages.at(later).kind == message.kind)
            return false;
    return true;
}

bool Backend::react(int key, const QString &emoji) {
    if (!canReact(key))
        return false;
    const int row = m_messages.rowOfKey(key);
    const MessageModel::Message &message = m_messages.at(row);
    const QJsonArray before = message.reactions;
    QString mine;
    for (const QJsonValue &value : before)
        if (value.toObject().value("author").toString() == QLatin1String("user"))
            mine = value.toObject().value("emoji").toString();
    const QString sent = emoji == mine ? QString() : emoji;
    m_messages.setReactions(row, Transcript::withMine(before, sent));
    QJsonObject params{{"session_id", m_sessionId}, {"profile", m_profile}, {"author", "user"},
                       {"emoji", sent.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(sent)}};
    if (message.rowId > 0)
        params.insert("row_id", message.rowId);
    else
        params.insert("newest_role", message.kind);
    m_client.call(QStringLiteral("message.react"), params, [this, key, before](const QJsonValue &result, const QJsonObject &error) {
        const int at = m_messages.rowOfKey(key);
        if (!error.isEmpty()) {
            if (error.value("code").toInt() == -32601)
                m_reactionsMissing = true;
            m_messages.setReactions(at, before);
            emit notice(Diagnostics::failed(tr("Couldn't add the reaction: %1").arg(error.value("message").toString())));
            return;
        }
        const QJsonObject answer = result.toObject();
        if (answer.value("row_id").toInteger() > 0 && at >= 0 && m_messages.at(at).rowId <= 0)
            m_messages.setRowId(at, answer.value("row_id").toInteger());
        if (answer.value("reactions").isArray())
            m_messages.setReactions(at, Transcript::reactions(answer));
        saveCache();
    });
    return true;
}

// ---- Read Aloud (HQ's spec 3x-talk, §7)

void Backend::setReadRepliesAloud(bool on) {
    const bool was = readRepliesAloud();
    m_readReplies = on;
    m_readRepliesChosen = true;
    writeSettings();
    if (was != readRepliesAloud())
        emit readRepliesAloudChanged();
    if (!on)
        m_reader.stop();
    holdReadLease();
}

void Backend::dictate() {
    if (m_dictation.active()) {
        m_dictation.done();
        return;
    }
    if (!ready() || !chatViewOnlyReason().isEmpty() || m_memo.phase() != QLatin1String("idle") || m_talk.active())
        return;
    if (!m_sttOn) {
        m_memo.showNotice(QStringLiteral("warning"), tr("Voice Unavailable"),
                          tr("Speech to Text is off on your gateway. Turn it on in its voice settings, then try again."));
        return;
    }
    m_dictation.setDirectory(m_memoDir.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::TempLocation)
                                                 : m_memoDir + QStringLiteral("/takes"));
    m_memo.closeNotice();
    m_dictation.start(memoChat());
    if (m_dictation.active())
        listenFor(m_dictation.path());
}

QString Backend::tidied(const QString &words) const {
    if (words.trimmed().isEmpty())
        return words;
    Tidy::Pass pass;
    pass.fixes = m_wordFixes;
    pass.names = Tidy::builtInNames();
    for (const QString &name : m_botNames)
        if (!name.isEmpty() && !pass.names.contains(name))
            pass.names << name;
    return pass.apply(words);
}

QVariantList Backend::wordFixes() const {
    QVariantList out;
    for (const Tidy::WordFix &fix : m_wordFixes)
        out << QVariantMap{{"heard", fix.heard}, {"meant", fix.meant}};
    return out;
}

bool Backend::addWordFix(const QString &heard, const QString &meant) {
    const QString h = heard.simplified(), m = meant.simplified();
    if (h.isEmpty() || m.isEmpty() || h == m)
        return false;
    // One for the same heard words is replaced; the newest is first, and 200 are kept.
    m_wordFixes.erase(std::remove_if(m_wordFixes.begin(), m_wordFixes.end(),
                                     [&](const Tidy::WordFix &f) { return f.heard.compare(h, Qt::CaseInsensitive) == 0; }),
                      m_wordFixes.end());
    m_wordFixes.prepend({h, m});
    while (m_wordFixes.size() > 200)
        m_wordFixes.removeLast();
    writeSettings();
    emit wordFixesChanged();
    return true;
}

void Backend::removeWordFix(const QString &heard) {
    const auto before = m_wordFixes.size();
    m_wordFixes.erase(std::remove_if(m_wordFixes.begin(), m_wordFixes.end(), [&](const Tidy::WordFix &f) { return f.heard == heard; }),
                      m_wordFixes.end());
    if (m_wordFixes.size() == before)
        return;
    writeSettings();
    emit wordFixesChanged();
}

void Backend::removeAllWordFixes() {
    if (m_wordFixes.isEmpty())
        return;
    m_wordFixes.clear();
    writeSettings();
    emit wordFixesChanged();
}

void Backend::applyToolLook() {
    m_messages.setToolLook(m_toolStyle, !m_keepToolSteps, m_showToolSteps);
}

void Backend::setShowToolSteps(bool show) {
    if (show == m_showToolSteps)
        return;
    m_showToolSteps = show;
    applyToolLook();
    writeSettings();
    emit toolLookChanged();
    updateLiveStep();
}

void Backend::setToolStyle(const QString &style) {
    static const QStringList styles{"line", "rows", "bubbles", "bottom", "header"};
    if (!styles.contains(style) || style == m_toolStyle)
        return;
    m_toolStyle = style;
    applyToolLook();
    writeSettings();
    emit toolLookChanged();
    noteSharedSettings();
    updateLiveStep();
}

void Backend::setKeepToolSteps(bool keep) {
    if (keep == m_keepToolSteps)
        return;
    m_keepToolSteps = keep;
    applyToolLook();
    writeSettings();
    emit toolLookChanged();
    noteSharedSettings();
}

void Backend::updateLiveStep() {
    QVariantMap step;
    const int row = m_messages.streamingRow();
    if (m_busy && m_showToolSteps && row >= 0) {
        const MessageModel::Message &message = m_messages.at(row);
        if (const auto line = Steps::liveLine(message.text, message.steps)) {
            // At the Bottom's line under the chat: the step as its own row words it, in the present.
            QString doing;
            const QVariantList parts = Steps::parts(message.text, message.steps, true);
            for (qsizetype i = parts.size() - 1; i >= 0 && doing.isEmpty(); --i) {
                const QVariantList steps = parts.at(i).toMap().value("steps").toList();
                for (qsizetype j = steps.size() - 1; j >= 0 && doing.isEmpty(); --j)
                    if (steps.at(j).toMap().value("running").toBool())
                        doing = steps.at(j).toMap().value("title").toString();
            }
            if (doing.isEmpty())
                doing = line->text;
            step = {{"emoji", line->emoji}, {"text", line->text}, {"code", line->code}, {"words", line->statusWords()},
                    {"doing", tr("%1 is %2…").arg(m_botName, doing.left(1).toLower() + doing.mid(1))}};
        }
    }
    if (step == m_liveStep)
        return;
    m_liveStep = step;
    emit liveStepChanged();
}

void Backend::setLiveWordsOn(bool on) {
    if (on == m_liveWordsOn)
        return;
    m_liveWordsOn = on;
    if (!on) {
        m_words.cancel();
        m_local.cancel();
    }
    writeSettings();
    emit voiceConfigChanged();
}

void Backend::listenFor(const QString &path) {
    if (!canListen() || path.isEmpty() || m_client.status() != GatewayClient::Status::Connected)
        return;
    WordsListener *listener = wordsHere() ? static_cast<WordsListener *>(&m_local) : &m_words;
    if (listener != m_listener) {
        m_listener->cancel();
        m_listener = listener;
        emit liveWordsChanged();
    }
    m_heard.insert(path, Heard{});
    m_listener->start(m_profile, path);
}

void Backend::tellAddOnAboutCards() {
    const QString gateway = m_config.name;
    m_client.get(QStringLiteral("/api/plugins/hermes-hq-push/status"), {}, [this, gateway](int status, const QByteArray &body) {
        if (status != 200 || gateway != m_config.name)
            return;
        const QJsonObject addOn = QJsonDocument::fromJson(body).object();
        m_deviceAccess.setAddOn(addOn);
        if (m_cardsTold.contains(gateway))
            return;
        // Each kind of card the add-on keeps from its bots until an app that draws it says so.
        m_cardsTold.insert(gateway);
        for (const auto &[untold, path] : {std::pair{Shopping::cardsUntold(addOn), Shopping::CardsPath},
                                           std::pair{Travel::cardsUntold(addOn), Travel::CardsPath},
                                           std::pair{Drafts::cardsUntold(addOn), Drafts::CardsPath},
                                           std::pair{Asks::cardsUntold(addOn), Asks::CardsPath}})
            if (untold)
                m_client.send("PUT", path, {}, {}, [this, gateway](int status, const QByteArray &) {
                    if (status != 200)
                        m_cardsTold.remove(gateway); // asked again next time
                });
    });
}

void Backend::answerAsk(const QString &callId, int index, const QString &words, bool send) {
    for (int row = m_messages.count() - 1; row >= 0; --row)
        for (const QJsonValue &value : m_messages.at(row).steps) {
            const QJsonObject step = value.toObject();
            if (step.value("id").toString() != callId || step.value("name").toString() != Asks::Tool)
                continue;
            if (const auto a = Asks::parse(step.value("args").toObject())) {
                const QString message = index < 0 ? (words.trimmed().isEmpty() ? QString() : Asks::otherMessage(*a, words))
                                      : send      ? (words.trimmed().isEmpty() ? QString() : Asks::sendMessage(*a, index, words))
                                                  : Asks::choiceMessage(*a, index);
                if (!message.isEmpty())
                    answerCard(message);
            }
            return;
        }
}

void Backend::answerDraft(const QString &callId, const QString &body, bool send) {
    for (int row = m_messages.count() - 1; row >= 0; --row)
        for (const QJsonValue &value : m_messages.at(row).steps) {
            const QJsonObject step = value.toObject();
            if (step.value("id").toString() != callId || step.value("name").toString() != Drafts::Tool)
                continue;
            if (const auto d = Drafts::draft(step.value("args").toObject())) {
                if (send && body.trimmed().isEmpty())
                    return;
                answerCard(send ? Drafts::sendMessage(*d, body) : Drafts::skipMessage(*d));
            }
            return;
        }
}

void Backend::answerCard(const QString &message) {
    QTimer::singleShot(0, this, [this, message] { send(message); });
}

void Backend::answerOrder(const QString &message, const QString &approveUrl) {
    QTimer::singleShot(0, this, [this, message, approveUrl] {
        if (!send(message))
            return;
        const QUrl page(approveUrl, QUrl::StrictMode);
        if (!approveUrl.isEmpty() && Shopping::publicHttps(page) && !Shopping::approvalService(page).isEmpty())
            m_openUrl(page);
    });
}

bool Backend::openShoppingLink(const QString &url) {
    const QUrl page(url, QUrl::StrictMode);
    if (!Shopping::publicHttps(page))
        return false;
    m_openUrl(page);
    return true;
}

bool Backend::wordsHere() const {
    // HQ: with Hermes chosen, the words never come from this device. Parakeet v2 hears English only.
    return m_wordsSource != QLatin1String("hermes") && m_speech.ready() && englishHere();
}

bool Backend::englishHere() {
    const QLocale::Language language = QLocale::system().language();
    return language == QLocale::English || language == QLocale::C;
}

void Backend::transcribeTalkTake(const QByteArray &wav, std::function<void(const QString &, const QString &, const QString &)> done) {
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), m_profile);
    m_client.post(QStringLiteral("/api/audio/transcribe"), query,
                  QJsonObject{{"data_url", QStringLiteral("data:audio/wav;base64,") + QString::fromLatin1(wav.toBase64())},
                              {"mime_type", QStringLiteral("audio/wav")}},
                  [this, done](int status, const QByteArray &body) {
        const QJsonObject answer = QJsonDocument::fromJson(body).object();
        if (status == 0) {
            done({}, tr("The computer running Hermes isn't reachable right now."), {});
            return;
        }
        if (status != 200 || answer.value("ok") == QJsonValue(false)) {
            const QString why = answer.value("detail").toString();
            done({}, why.isEmpty() ? tr("HTTP %1").arg(status) : why, tr("HTTP %1").arg(status));
            return;
        }
        done(tidied(answer.value("transcript").toString()), {}, {});
    });
}

void Backend::setWordsSource(const QString &source) {
    const QString s = source == QLatin1String("hermes") ? source : QStringLiteral("computer");
    if (s == m_wordsSource)
        return;
    m_wordsSource = s;
    writeSettings();
    emit voiceConfigChanged();
}

void Backend::whenHeard(const QString &path, std::function<void(const QString &)> then) {
    auto it = m_heard.find(path);
    if (it == m_heard.end()) {
        then({});
        return;
    }
    if (it->done) {
        const QString words = it->words; // a copy: `then` may forget the take
        then(words);
        return;
    }
    it->waiting.append(std::move(then));
}

void Backend::startTalk() {
    if (!ready() || !chatViewOnlyReason().isEmpty())
        return;
    m_memo.closeNotice();
    m_dictation.cancel();
    m_memo.leave();
    m_talk.setChat(memoChat(), m_botName);
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), m_profile);
    const QString chat = memoChat();
    m_client.get(QStringLiteral("/api/config"), query, [this, chat](int status, const QByteArray &body) {
        if (chat != memoChat())
            return; // the chat changed while the settings came
        // A read that fails doesn't block Talk: the defaults are used, and the first transcription says what's wrong.
        const QJsonObject config = status == 200 ? QJsonDocument::fromJson(body).object() : QJsonObject();
        const QJsonValue stt = config.value("stt").toObject().value("enabled");
        if (stt == QJsonValue(false) || stt.toString().compare(QLatin1String("false"), Qt::CaseInsensitive) == 0) {
            m_sttOn = false;
            emit voiceConfigChanged();
            m_talk.refuse({{"kind", "stopped"}, {"title", tr("Voice Unavailable")},
                           {"message", tr("Speech to Text is off on your gateway. Turn it on in its voice settings, then try again.")},
                           {"detail", QString()}, {"action", "tryAgain"}});
            return;
        }
        m_gatewayVoiceMode = Gpt::mode(config.value("voice").toObject().value("voice_chat_mode").toString());
        const QString engine = effectiveVoiceEngine();
        if (engine == QLatin1String("standard"))
            startStandardTalk(config);
        else
            startLiveTalk(engine, config);
    });
}

void Backend::startStandardTalk(const QJsonObject &config, const QString &note) {
    m_reader.stop();
    m_memoPlayer.stop();
    m_talk.begin(Talk::Config::from(config), m_talk.speaksReplies());
    Talk::Input running{Talk::Input::Kind::TurnRunning};
    running.flag = m_busy;
    m_talk.feed(running);
    if (!note.isEmpty())
        m_talk.showNote(note);
}

// The live voices' status: GPT-Live's from the gateway, Grok Live's from the bot's push add-on.
QVariantMap Backend::liveStatus(const QString &engine, int status, const QByteArray &body) const {
    const QJsonObject json = QJsonDocument::fromJson(body).object();
    if (engine == QLatin1String("gpt-live")) {
        const auto answer = status == 200 ? Gpt::Status::from(json) : std::nullopt;
        return {{"engine", engine}, {"checked", true}, {"available", answer && answer->available},
                {"reason", answer ? answer->reason
                                  : status == 404 ? tr("This gateway’s Hermes has no GPT-Live.") : tr("The gateway didn’t answer.")}};
    }
    const auto answer = status == 200 ? Grok::Status::from(json) : std::nullopt;
    return {{"engine", engine}, {"checked", true}, {"available", answer && answer->available},
            {"reason", answer ? answer->reason
                              : status == 404 ? tr("The bot’s HQ add-on is older than 0.9.26.") : tr("The bot’s HQ add-on didn’t answer.")}};
}

QString Backend::liveStatusPath(const QString &engine) const {
    return engine == QLatin1String("gpt-live") ? Gpt::StatusPath : Grok::Route + QStringLiteral("/status");
}

QJsonArray Backend::spokenSeed() const {
    // The chat's latest text turns seed the voice.
    QList<std::pair<bool, QString>> turns;
    for (int i = 0; i < m_messages.count(); ++i) {
        const auto &m = m_messages.at(i);
        if ((m.kind == QLatin1String("user") || m.kind == QLatin1String("assistant")) && !m.text.startsWith(VoiceRecord::MarkLead)
            && !VoiceRecord::isSilence(m.text))
            turns.append({m.kind == QLatin1String("assistant"), ReadAloud::speechText(m.text)});
    }
    return Grok::history(turns);
}

// A live voice (specs 3x-gpt-live, 3x-grok-live): its status, then its session. Anything short of a session that's
// set up carries on with the standard voice, with a line saying why.
void Backend::startLiveTalk(const QString &engine, const QJsonObject &config) {
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), m_profile);
    const QString chat = memoChat();
    const QString title = engine == QLatin1String("gpt-live") ? QStringLiteral("GPT-Live") : QStringLiteral("Grok Live");
    const auto standard = [this, config, chat, title](const QString &why) {
        if (chat == memoChat())
            startStandardTalk(config, tr("%1 isn’t available: %2 Using the standard voice.").arg(title, sentence(why)));
    };
    const auto begin = [this, engine, config](std::function<void(LiveVoice *)> open) {
        m_reader.stop();
        m_memoPlayer.stop();
        m_talk.beginLive();
        m_grokChat = memoChat();
        m_live.begin(engine, open, Talk::Config::from(config), m_busy);
    };
    m_client.get(liveStatusPath(engine), query, [this, engine, chat, query, standard, begin](int status, const QByteArray &body) {
        if (chat != memoChat())
            return;
        m_liveVoice = liveStatus(engine, status, body);
        m_liveChecked.start();
        m_liveCheckedFor = m_profile + QLatin1Char('/') + engine;
        emit voiceConfigChanged();
        if (!m_liveVoice.value("available").toBool()) {
            standard(m_liveVoice.value("reason").toString());
            return;
        }
        const QJsonArray seed = spokenSeed();
        if (engine == QLatin1String("gpt-live")) {
            // The gateway trades this computer's offer for OpenAI's answer.
            QPointer<Backend> self(this);
            begin([self, query, seed](LiveVoice *voice) {
                auto *gpt = qobject_cast<GptVoice *>(voice);
                if (!gpt)
                    return;
                gpt->open([self, query, seed](const QString &offer, std::function<void(const QString &, const QString &)> done) {
                    if (!self)
                        return;
                    self->m_client.post(Gpt::SessionPath, query, Gpt::sessionBody(offer, seed), [done](int status, const QByteArray &body) {
                        const QJsonObject json = QJsonDocument::fromJson(body).object();
                        const QString sdp = status == 200 ? Gpt::answerSdp(json) : QString();
                        QString why = json.value("detail").toString();
                        if (status == 0)
                            why = tr("The computer running Hermes isn't reachable right now.");
                        done(sdp, sdp.isEmpty() ? (why.isEmpty() ? tr("HTTP %1").arg(status) : why) : QString());
                    });
                }, !seed.isEmpty());
            });
            return;
        }
        m_client.post(Grok::Route + QStringLiteral("/session"), query, QJsonObject(),
                      [this, chat, standard, begin, seed](int status, const QByteArray &body) {
            if (chat != memoChat())
                return;
            const QJsonObject json = QJsonDocument::fromJson(body).object();
            const auto session = status == 200 ? Grok::Session::from(json) : std::nullopt;
            if (!session) {
                QString why = json.value("detail").toString();
                if (why == QLatin1String("no_credentials"))
                    why = tr("There’s no xAI login or key on the computer running Hermes.");
                standard(why.isEmpty() ? tr("HTTP %1").arg(status) : why);
                return;
            }
            const Grok::Session opened = *session;
            begin([opened, seed](LiveVoice *voice) {
                if (auto *grok = qobject_cast<GrokVoice *>(voice))
                    grok->open(opened, seed);
            });
        });
    });
}

QString Backend::effectiveVoiceEngine() const {
    // Until a Voice Model is chosen here, the gateway's voice.voice_chat_mode decides (Standard or GPT-Live).
    return m_voiceEngine.isEmpty() ? m_gatewayVoiceMode : m_voiceEngine;
}

void Backend::setVoiceEngine(const QString &engine) {
    const QString chosen = engine == QLatin1String("grok-live") || engine == QLatin1String("gpt-live") ? engine : QStringLiteral("standard");
    if (chosen == m_voiceEngine)
        return;
    m_voiceEngine = chosen;
    writeSettings();
    emit voiceConfigChanged();
    checkLiveVoice(true);
}

void Backend::checkLiveVoice(bool fresh) {
    const QString engine = effectiveVoiceEngine();
    if (!ready() || engine == QLatin1String("standard"))
        return;
    const QString key = m_profile + QLatin1Char('/') + engine;
    if (!fresh && m_liveCheckedFor == key && m_liveChecked.isValid() && m_liveChecked.elapsed() < 60000)
        return;
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), m_profile);
    m_client.get(liveStatusPath(engine), query, [this, key, engine](int status, const QByteArray &body) {
        if (key != m_profile + QLatin1Char('/') + effectiveVoiceEngine())
            return;
        m_liveVoice = liveStatus(engine, status, body);
        m_liveChecked.start();
        m_liveCheckedFor = key;
        emit voiceConfigChanged();
    });
}

void Backend::feedTalkReply(int row, bool pending) {
    if (m_live.running() && !pending && row >= 0 && row < m_messages.count() && m_messages.at(row).kind == QLatin1String("assistant")) {
        m_live.reply(m_messages.at(row).key, ReadAloud::speechText(m_messages.at(row).text));
        return;
    }
    if (!m_talk.active() || row < 0 || row >= m_messages.count() || m_messages.at(row).kind != QLatin1String("assistant"))
        return;
    Talk::Input in{Talk::Input::Kind::Reply};
    in.key = m_messages.at(row).key;
    in.text = ReadAloud::speechText(m_messages.at(row).text);
    in.flag = pending;
    m_talk.feed(in);
}

void Backend::noticeAction(const QString &action) {
    m_memo.closeNotice();
    if (action == QLatin1String("dictate"))
        dictate();
}

// A warm-up lease on the bot's gateway (spec 3x-talk, §3.5): fired and forgotten.
void Backend::voiceLease(const QString &kind, const QString &name, bool active) {
    if (m_client.status() != GatewayClient::Status::Connected)
        return;
    if (m_voiceInstall.isEmpty()) {
        m_voiceInstall = QUuid::createUuid().toString(QUuid::WithoutBraces);
        writeSettings();
    }
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), m_profile);
    m_client.post(QStringLiteral("/api/audio/") + kind + QStringLiteral("-lease"), query,
                  QJsonObject{{"active", active}, {"lease", QStringLiteral("lookout:") + name + QLatin1Char(':') + m_voiceInstall}},
                  [](int, const QByteArray &) {});
}

// A reply that has just finished in the chat on screen is read once, if Read Replies Aloud is on. Replies the
// chat opened with, or that were there when the switch went on, never are: only a finish brings one here.
void Backend::readReplyIfAsked(int key) {
    if (!readRepliesAloud() || key == 0 || m_talk.active())
        return; // a conversation speaks its own replies
    const int row = m_messages.rowOfKey(key);
    if (row < 0 || m_messages.at(row).kind != QLatin1String("assistant") || m_messages.at(row).streaming)
        return;
    // Only the newest reply is read: one that something newer followed is heard as read.
    for (int r = row + 1; r < m_messages.count(); ++r)
        if (m_messages.at(r).kind == QLatin1String("assistant"))
            return;
    if (m_memo.phase() != QLatin1String("idle")) {
        m_readAfterMemo = key; // not over a memo being recorded; it's read when the memo is done
        return;
    }
    if (ReadAloud::chunks(m_messages.at(row).text).isEmpty())
        return; // a reply with nothing to say is passed over quietly
    if (m_reader.readingKey() != key)
        readAloud(key);
}

// While Read Replies Aloud is on and a chat is open, the bot's voice is kept warm on its gateway (spec 3x-talk,
// §3.5). Best effort: a failure is never shown.
void Backend::holdReadLease() {
    const QString want = readRepliesAloud() && ready() ? m_config.name + QChar(0x1f) + m_profile : QString();
    if (want == m_readLease)
        return;
    const auto send = [this](const QString &profile, bool active) {
        if (m_voiceInstall.isEmpty()) {
            m_voiceInstall = QUuid::createUuid().toString(QUuid::WithoutBraces);
            writeSettings();
        }
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("profile"), profile);
        m_client.post(QStringLiteral("/api/audio/tts-lease"), query,
                      QJsonObject{{"active", active}, {"lease", QStringLiteral("lookout:read-aloud:") + m_voiceInstall}},
                      [](int, const QByteArray &) {});
    };
    const QString held = std::exchange(m_readLease, want);
    if (!held.isEmpty() && held.section(QChar(0x1f), 0, 0) == m_config.name && m_client.status() == GatewayClient::Status::Connected)
        send(held.section(QChar(0x1f), 1), false);
    if (!want.isEmpty())
        send(m_profile, true);
}

bool Backend::readAloud(int key) {
    if (m_reader.readingKey() == key && key != 0) {
        m_reader.stop();
        return true;
    }
    const int row = m_messages.rowOfKey(key);
    if (row < 0 || m_messages.at(row).kind != QLatin1String("assistant") || m_messages.at(row).streaming)
        return false;
    const QString profile = m_profile;
    m_reader.start(key, ReadAloud::chunks(m_messages.at(row).text), [this, profile](const QString &text, ReadAloud::Clip done) {
        if (m_client.status() != GatewayClient::Status::Connected) {
            done({}, tr("The computer running Hermes isn't reachable right now. Try again when it reconnects."));
            return;
        }
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("profile"), profile);
        m_client.post(QStringLiteral("/api/audio/speak"), query, QJsonObject{{"text", text}},
                      [this, done](int status, const QByteArray &body) {
            if (status == 0) {
                done({}, tr("The computer running Hermes isn't reachable right now. Try again when it reconnects."));
                return;
            }
            const QJsonObject answer = QJsonDocument::fromJson(body).object();
            if (status >= 400 || answer.value("ok").toBool(true) == false) {
                QString why = answer.value("detail").toString();
                if (why.isEmpty())
                    why = answer.value("error").toString();
                done({}, why.isEmpty() ? tr("The gateway could not make speech.") : why);
                return;
            }
            // data:<mime>;base64,<the clip>
            const QString url = answer.value("data_url").toString();
            const qsizetype comma = url.indexOf(QLatin1Char(','));
            if (!url.startsWith(QLatin1String("data:")) || comma < 0 || !url.left(comma).endsWith(QLatin1String(";base64"))) {
                done({}, tr("Your gateway sent no audio."));
                return;
            }
            done(QByteArray::fromBase64(url.mid(comma + 1).toLatin1()), {});
        });
    });
    return true;
}

// ---- The model (HQ's spec 1x-menus, §2 to §6)

QString Backend::modelName() const {
    return m_model.isEmpty() ? QString() : ModelNames::displayName(m_model);
}

void Backend::setModelState(const QString &model, const QString &provider) {
    if (model == m_model && provider == m_modelProvider)
        return;
    m_model = model;
    m_modelProvider = provider;
    emit modelChanged();
}

// SessionLiveInfo: each field only when it's there. While a switch made here is on its way, the gateway's
// word on the model is from before it, so it waits (spec 1x, §2.1, rule 3).
void Backend::applyInfo(const QJsonObject &info) {
    bool changed = false;
    if (!m_switching) {
        if (info.value("model").isString() && info.value("model").toString() != m_model) {
            m_model = info.value("model").toString();
            changed = true;
        }
        if (info.value("provider").isString() && info.value("provider").toString() != m_modelProvider) {
            m_modelProvider = info.value("provider").toString();
            changed = true;
        }
    }
    if (info.value("reasoning_effort").isString() && info.value("reasoning_effort").toString() != m_reasoning) {
        m_reasoning = info.value("reasoning_effort").toString();
        changed = true;
    }
    if (info.value("fast").isBool() && info.value("fast").toBool() != m_fast) {
        m_fast = info.value("fast").toBool();
        changed = true;
    }
    if (changed)
        emit modelChanged();
}

void Backend::loadModels(bool refresh) {
    if (!ready()) {
        if (m_catalog.isEmpty()) {
            m_modelsError = tr("You're offline.");
            emit modelsChanged();
        }
        return;
    }
    if (m_modelsLoading || (!refresh && m_catalogRead.isValid() && m_catalogRead.elapsed() < 30000 && !m_catalog.isEmpty()))
        return;
    m_modelsLoading = true;
    m_modelsError.clear();
    emit modelsChanged();
    QJsonObject params{{"explicit_only", true}, {"profile", m_profile}};
    if (!m_sessionId.isEmpty())
        params.insert("session_id", m_sessionId);
    if (refresh)
        params.insert("refresh", true);
    m_client.call(QStringLiteral("model.options"), params, [this](const QJsonValue &result, const QJsonObject &error) {
        m_modelsLoading = false;
        if (!error.isEmpty()) {
            const QString reason = error.value("message").toString();
            m_modelsError = reason.isEmpty() ? tr("Hermes didn't send its list of models.") : reason;
            emit modelsChanged();
            return;
        }
        const QJsonObject answer = result.toObject();
        QVariantList providers;
        QVariantList rawProviders;
        for (const QJsonValue &value : answer.value("providers").toArray()) {
            const QJsonObject provider = value.toObject();
            const QString slug = provider.value("slug").toString();
            const QString own = m_providersPage.nameOf(slug);
            const QString title = own.isEmpty() ? ModelNames::plainProviderName(provider.value("name").toString(slug)) : own;
            QStringList aliases;
            for (const QJsonValue &alias : provider.value("aliases").toArray())
                aliases << alias.toString();
            QStringList rawModels;
            for (const QJsonValue &id : provider.value("models").toArray()) {
                const QString model = id.toString();
                if (!model.isEmpty())
                    rawModels << model;
            }
            // Every provider stays in the raw catalog for Usage & Limits and Model Prices, even when its
            // switch is off in Settings › Providers (where off only takes it out of the model menus).
            QVariantMap raw{{"slug", slug}, {"name", title}, {"aliases", aliases}, {"models", rawModels},
                            {"authenticated", provider.value("authenticated").toBool(true)},
                            {"pricingPending", provider.value("pricing_pending").toBool(false)},
                            {"hasPlan", provider.value("plan_usage").isObject()}};
            QVariantMap pricing;
            const QJsonObject priceTable = provider.value("pricing").toObject();
            for (auto it = priceTable.begin(); it != priceTable.end(); ++it) {
                const QJsonObject p = it.value().toObject();
                pricing.insert(it.key(), QVariantMap{{"input", p.value("input").toString()},
                                                     {"output", p.value("output").toString()},
                                                     {"cache", p.value("cache").toString()},
                                                     {"free", p.value("free").toBool(false)}});
            }
            raw.insert("pricing", pricing);
            if (provider.value("usage").isObject())
                raw.insert("usage", provider.value("usage").toObject().toVariantMap());
            if (provider.value("plan_usage").isObject())
                raw.insert("planUsage", provider.value("plan_usage").toObject().toVariantMap());
            if (provider.value("limit").isObject())
                raw.insert("limit", provider.value("limit").toObject().toVariantMap());
            rawProviders.append(raw);
            // Turned off in Settings › Providers: in no model menu.
            if (m_providersPage.isOff(slug))
                continue;
            const QJsonObject capabilities = provider.value("capabilities").toObject();
            QVariantList models;
            QSet<QString> seen; // a second row with the same id or name is a twin
            for (const QJsonValue &id : provider.value("models").toArray()) {
                const QString model = id.toString();
                const QString name = ModelNames::displayName(model);
                if (model.isEmpty() || seen.contains(model) || seen.contains(name.toLower()))
                    continue;
                seen << model << name.toLower();
                const QJsonObject can = capabilities.value(model).toObject();
                models.append(QVariantMap{{"id", model}, {"name", name}, {"provider", slug},
                                          {"fast", can.value("fast").toBool(false)},
                                          {"reasoning", can.value("reasoning").toBool(true)},
                                          {"canDisableReasoning", can.value("can_disable_reasoning").toBool(true)}});
            }
            providers.append(QVariantMap{{"slug", slug}, {"name", title}, {"aliases", aliases}, {"models", models}});
        }
        m_catalog = providers;
        m_catalogRaw = rawProviders;
        m_catalogRead.start();
        if (m_model.isEmpty() && !answer.value("model").toString().isEmpty())
            setModelState(answer.value("model").toString(), answer.value("provider").toString());
        emit modelsChanged();
        m_usageUpdatedAt = QDateTime::currentDateTimeUtc();
        noteUsageChanged();
        if (m_priceSheetOpen) {
            if (ModelPrices::needsFallback(m_catalogRaw))
                loadModelsDev();
            if (!m_pricesAskedAgain && ModelPrices::worthAskingAgain(m_catalogRaw)) {
                m_pricesAskedAgain = true;
                // The gateway warms its prices in the background after a read: once, a moment later, what it found.
                QTimer::singleShot(3000, this, [this] {
                    if (m_priceSheetOpen)
                        loadModels(true);
                });
            }
        }
        if (m_usageSheetOpen && !m_usageAskedAgain && UsageLimits::worthAskingAgain(m_catalogRaw)) {
            m_usageAskedAgain = true;
            // The gateway refreshes plan usage in the background after each catalog read.
            QTimer::singleShot(4000, this, [this] {
                if (m_usageSheetOpen)
                    loadModels(true);
            });
        }
    });
}

void Backend::noteModelPricesChanged() {
    ++m_modelPricesRevision;
    emit modelPricesChanged();
}

void Backend::setModelsDevCachePath(const QString &path) {
    m_modelsDevCachePath = path;
    m_modelsDevCosts = {};
    m_modelsDevAt = {};
    m_modelsDevFailed = false;
    m_modelsDevBusy = false;
    noteModelPricesChanged();
}

// The reduced models.dev catalog kept on disk: read without the network when the page opens.
void Backend::readModelsDevCache() {
    if (m_modelsDevCachePath.isEmpty() || !m_modelsDevCosts.isEmpty())
        return;
    QFile file(m_modelsDevCachePath);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject costs = QJsonDocument::fromJson(file.readAll()).object();
    if (costs.isEmpty())
        return;
    m_modelsDevCosts = costs;
    m_modelsDevAt = file.fileTime(QFileDevice::FileModificationTime).toUTC();
}

void Backend::storeModelsDevCache() {
    if (m_modelsDevCachePath.isEmpty())
        return;
    QDir().mkpath(QFileInfo(m_modelsDevCachePath).absolutePath());
    QSaveFile file(m_modelsDevCachePath);
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(m_modelsDevCosts).toJson(QJsonDocument::Compact));
    file.commit();
}

void Backend::modelsDevLoaded(const QJsonObject &costs) {
    m_modelsDevCosts = costs;
    m_modelsDevAt = QDateTime::currentDateTimeUtc();
    m_modelsDevFailed = false;
    storeModelsDevCache();
    noteModelPricesChanged();
}

void Backend::loadModelsDev() {
    if (m_modelsDevBusy)
        return;
    if (m_modelsDevCachePath.isEmpty())
        m_modelsDevCachePath = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation)
                               + QStringLiteral("/lookout/models-dev-prices.json");
    readModelsDevCache();
    if (!m_modelsDevCosts.isEmpty() && m_modelsDevAt.isValid()
        && m_modelsDevAt.secsTo(QDateTime::currentDateTimeUtc()) < 24 * 3600) {
        m_modelsDevFailed = false;
        noteModelPricesChanged();
        return;
    }
    m_modelsDevBusy = true;
    m_modelsDevFailed = false;
    noteModelPricesChanged();
    if (!m_priceNetwork)
        m_priceNetwork = new QNetworkAccessManager(this);
    QNetworkRequest request(m_modelsDevUrl);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(30000);
    QNetworkReply *reply = m_priceNetwork->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        m_modelsDevBusy = false;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        bool ok = false;
        const QJsonObject costs = reply->error() == QNetworkReply::NoError && status == 200
                                      ? ModelPrices::parseModelsDev(reply->readAll(), &ok)
                                      : QJsonObject();
        if (ok && !costs.isEmpty()) {
            modelsDevLoaded(costs);
        } else {
            // An old copy answers when a fetch fails; only no copy at all says so.
            m_modelsDevFailed = m_modelsDevCosts.isEmpty();
            noteModelPricesChanged();
        }
    });
}

void Backend::refreshModelPrices() {
    m_priceSheetOpen = true;
    m_pricesAskedAgain = false;
    readModelsDevCache();
    if (ModelPrices::needsFallback(m_catalogRaw))
        loadModelsDev();
    loadModels(true);
    noteModelPricesChanged();
}

void Backend::retryModelPricesFallback() {
    m_modelsDevAt = QDateTime(); // ask models.dev again even if the stored copy is still fresh
    loadModelsDev();
}

QVariantList Backend::modelPriceSections(const QString &query) const {
    return ModelPrices::sections(m_catalogRaw, m_model, m_modelProvider, m_modelsDevCosts, m_modelsDevFailed, query);
}

QString Backend::modelPriceSubtitle() const {
    return ModelPrices::menuSubtitle(m_catalogRaw, m_model, m_modelProvider, m_modelsDevCosts);
}

// ---- ⋯ › Usage & Limits (HQ's spec 1x-menus, §2.1, §4.8)

void Backend::noteUsageChanged() {
    ++m_usageRevision;
    emit usageChanged();
}

QVariantList Backend::usageBlocks(qint64 nowMs) const {
    const qint64 now = nowMs > 0 ? nowMs : QDateTime::currentMSecsSinceEpoch();
    QVariantList out = UsageLimits::blocks(m_catalogRaw, m_modelProvider, now);
    if (m_reportRead.state == UsageLimits::ReadState::Done) {
        for (QVariant &value : out) {
            QVariantMap block = value.toMap();
            const QString provider = block.value("provider").toString();
            if (!block.value("current").toBool() || !block.value("account").toString().isEmpty()
                || !UsageLimits::balanceInItsOwnChat(provider) || !m_reportRead.figures.contains(provider))
                continue;
            const QVariantMap figure = m_reportRead.figures.value(provider).toMap();
            const QString kind = figure.value("kind").toString();
            const QString shown = kind == QLatin1String("amount") ? figure.value("amount").toString()
                                  : kind == QLatin1String("unlimited") ? tr("Unlimited") : QString();
            if (shown.isEmpty())
                continue;
            block.insert("creditBalance", shown);
            value = block;
        }
    }
    return out;
}

QVariantMap Backend::usageHeadline(qint64 nowMs) const {
    const qint64 now = nowMs > 0 ? nowMs : QDateTime::currentMSecsSinceEpoch();
    return UsageLimits::headline(m_catalogRaw, m_modelProvider, now);
}

QVariantList Backend::usageBalanceRows(qint64 nowMs) const {
    const qint64 now = nowMs > 0 ? nowMs : QDateTime::currentMSecsSinceEpoch();
    const QVariantList blocks = UsageLimits::blocks(m_catalogRaw, m_modelProvider, now);
    const bool offline = m_client.status() != GatewayClient::Status::Connected;
    return UsageLimits::balanceRows(m_catalogRaw, blocks, m_modelProvider, m_reportRead, m_billingRead, offline);
}

QVariantList Backend::usageChatRows(qint64 nowMs) const {
    const qint64 now = nowMs > 0 ? nowMs : QDateTime::currentMSecsSinceEpoch();
    UsageLimits::SessionUsage shown = m_chatUsage;
    if (m_hasContextEstimate && (!shown.contextMax || *shown.contextMax <= 0)) {
        shown.contextMax = m_contextEstimate.contextMax;
        shown.contextUsed = m_contextEstimate.contextUsed;
        shown.contextPercent = m_contextEstimate.contextPercent;
        shown.contextEstimated = m_contextEstimate.contextEstimated.value_or(true);
    }
    return UsageLimits::chatRows(shown, modelPriceSubtitle(), now);
}

QString Backend::usageFreshness(qint64 nowMs) const {
    const qint64 now = nowMs > 0 ? nowMs : QDateTime::currentMSecsSinceEpoch();
    return UsageLimits::freshness(m_usageUpdatedAt, m_client.status() != GatewayClient::Status::Connected, now);
}

QString Backend::usageSubtitle(qint64 nowMs) const {
    const qint64 now = nowMs > 0 ? nowMs : QDateTime::currentMSecsSinceEpoch();
    return UsageLimits::menuSubtitle(m_catalogRaw, m_modelProvider, now);
}

void Backend::mergeUsagePayload(const QJsonObject &payload) {
    const UsageLimits::SessionUsage next = UsageLimits::parseUsage(payload);
    if (!next.hasAny())
        return;
    const UsageLimits::SessionUsage merged = UsageLimits::mergeUsage(m_chatUsage, next);
    if (merged.same(m_chatUsage))
        return;
    m_chatUsage = merged;
    noteUsageChanged();
}

void Backend::readUsageChat() {
    if (!ready()) {
        noteUsageChanged();
        return;
    }
    QJsonObject params{{"session_id", m_sessionId}, {"profile", m_profile}};
    m_client.call(QStringLiteral("session.usage"), params, [this](const QJsonValue &result, const QJsonObject &error) {
        if (!error.isEmpty()) {
            // An older Hermes without session.usage keeps whatever the chat already had.
            return;
        }
        const QJsonObject answer = result.toObject();
        const UsageLimits::SessionUsage next = UsageLimits::parseUsage(answer);
        m_chatUsage = UsageLimits::mergeUsage(m_chatUsage, next);
        m_usageCredits = UsageLimits::creditLines(answer);
        if (!m_chatUsage.contextMax || *m_chatUsage.contextMax <= 0)
            readContextEstimate();
        noteUsageChanged();
    }, 5000);
}

void Backend::readContextEstimate() {
    if (!ready())
        return;
    QJsonObject params{{"session_id", m_sessionId}, {"profile", m_profile}};
    m_client.call(QStringLiteral("session.context_breakdown"), params,
                  [this](const QJsonValue &result, const QJsonObject &error) {
        if (!error.isEmpty())
            return;
        UsageLimits::SessionUsage estimate;
        if (UsageLimits::contextEstimate(result.toObject(), &estimate)) {
            m_contextEstimate = estimate;
            m_hasContextEstimate = true;
            noteUsageChanged();
        }
    }, 5000);
}

void Backend::readUsageBalances() {
    if (m_client.status() != GatewayClient::Status::Connected) {
        noteUsageChanged();
        return;
    }
    if (!m_sessionId.isEmpty()) {
        if (m_reportRead.state != UsageLimits::ReadState::Done)
            m_reportRead.state = UsageLimits::ReadState::Pending;
        const int asked = ++m_reportAsked;
        noteUsageChanged();
        QJsonObject params{{"session_id", m_sessionId}, {"command", QStringLiteral("usage")}, {"profile", m_profile}};
        m_client.call(QStringLiteral("slash.exec"), params, [this, asked](const QJsonValue &result, const QJsonObject &error) {
            if (!error.isEmpty()) {
                if (asked == m_reportAsked && m_reportRead.state != UsageLimits::ReadState::Done) {
                    m_reportRead.state = UsageLimits::ReadState::Failed;
                    m_reportRead.error = error.value("message").toString();
                }
                noteUsageChanged();
                return;
            }
            const QVariantMap figures = UsageLimits::reportedBalances(result.toObject().value("output").toString());
            const bool newer = asked > m_reportHeard;
            for (auto it = figures.cbegin(); it != figures.cend(); ++it) {
                if (newer || !m_reportRead.figures.contains(it.key()))
                    m_reportRead.figures.insert(it.key(), it.value());
            }
            m_reportHeard = qMax(m_reportHeard, asked);
            m_reportRead.state = UsageLimits::ReadState::Done;
            m_reportRead.error.clear();
            noteUsageChanged();
        }, 45000);
    } else if (m_reportRead.state != UsageLimits::ReadState::Done) {
        m_reportRead.state = UsageLimits::ReadState::NotAsked;
    }

    const bool main = m_profile.isEmpty() || m_profile == QLatin1String("default");
    bool nousPossible = m_catalogRaw.isEmpty();
    for (const QVariant &value : m_catalogRaw) {
        const QVariantMap row = value.toMap();
        if (row.value("slug").toString() == QLatin1String("nous")) {
            nousPossible = row.value("authenticated", true).toBool();
            break;
        }
    }
    if (main && nousPossible) {
        if (m_billingRead.state != UsageLimits::ReadState::Done)
            m_billingRead.state = UsageLimits::ReadState::Pending;
        const int asked = ++m_billingAsked;
        noteUsageChanged();
        QJsonObject params{{"profile", m_profile.isEmpty() ? QStringLiteral("default") : m_profile}};
        m_client.call(QStringLiteral("billing.state"), params, [this, asked](const QJsonValue &result, const QJsonObject &error) {
            if (!error.isEmpty()) {
                if (asked == m_billingAsked && m_billingHeard == 0) {
                    m_billingRead.state = UsageLimits::ReadState::Failed;
                    m_billingRead.error = error.value("message").toString();
                }
                noteUsageChanged();
                return;
            }
            if (asked > m_billingHeard || m_billingRead.state != UsageLimits::ReadState::Done) {
                m_billingRead.state = UsageLimits::ReadState::Done;
                m_billingRead.error.clear();
                m_billingRead.balance = UsageLimits::nousBalance(result.toObject());
                m_billingHeard = qMax(m_billingHeard, asked);
            }
            noteUsageChanged();
        }, 20000);
    }
}

void Backend::openUsageLimits() {
    m_usageSheetOpen = true;
    m_usageAskedAgain = false;
    readUsageChat();
    readUsageBalances();
    if (ready())
        loadModels(true);
    else if (m_catalogRaw.isEmpty()) {
        m_modelsError = tr("You're offline.");
        emit modelsChanged();
    }
    noteUsageChanged();
}

void Backend::retryUsageBalances() {
    readUsageBalances();
}

void Backend::loadUsageReport() {
    if (m_usageReportBusy)
        return;
    if (!ready() || m_sessionId.isEmpty()) {
        m_usageReportError = tr("You're offline.");
        noteUsageChanged();
        return;
    }
    m_usageReportBusy = true;
    m_usageReportError.clear();
    noteUsageChanged();
    QJsonObject params{{"session_id", m_sessionId}, {"command", QStringLiteral("usage")}, {"profile", m_profile}};
    m_client.call(QStringLiteral("slash.exec"), params, [this](const QJsonValue &result, const QJsonObject &error) {
        m_usageReportBusy = false;
        if (!error.isEmpty()) {
            const QString reason = error.value("message").toString();
            m_usageReportError = reason.isEmpty() ? tr("The gateway didn’t answer.") : reason;
            emit notice(Diagnostics::failed(tr("Couldn’t get the report. %1").arg(m_usageReportError)));
            noteUsageChanged();
            return;
        }
        const QJsonObject answer = result.toObject();
        const QString text = answer.value("output").toString();
        m_usageReportText = text.isEmpty() ? tr("No report.") : text;
        const QVariantMap figures = UsageLimits::reportedBalances(text);
        for (auto it = figures.cbegin(); it != figures.cend(); ++it)
            if (!m_reportRead.figures.contains(it.key()))
                m_reportRead.figures.insert(it.key(), it.value());
        m_reportRead.state = UsageLimits::ReadState::Done;
        m_reportRead.error.clear();
        noteUsageChanged();
    }, 60000);
}

QVariantMap Backend::modelCapabilities(const QString &id, const QString &provider) const {
    for (const QVariant &value : m_catalog) {
        const QVariantMap row = value.toMap();
        if (!provider.isEmpty() && row.value("slug").toString() != provider && row.value("name").toString() != provider
            && !row.value("aliases").toStringList().contains(provider))
            continue;
        for (const QVariant &model : row.value("models").toList())
            if (model.toMap().value("id").toString() == id)
                return model.toMap();
    }
    return {{"fast", m_fast}, {"reasoning", true}, {"canDisableReasoning", true}};
}

void Backend::modelCall(const QString &key, const QString &value,
                        std::function<void(const QJsonObject &, const QJsonObject &)> then, bool confirmed) {
    QJsonObject params{{"key", key}, {"value", value}, {"session_id", m_sessionId}, {"profile", m_profile}};
    if (confirmed)
        params.insert("confirm_expensive_model", true);
    m_client.call(QStringLiteral("config.set"), params, [then](const QJsonValue &result, const QJsonObject &error) {
        then(result.toObject(), error);
    });
}

bool Backend::switchModel(const QString &id, const QString &provider, bool confirmed) {
    if (!ready() || m_sessionId.isEmpty() || m_switching || id.isEmpty())
        return false;
    const QString beforeModel = m_model;
    const QString beforeProvider = m_modelProvider;
    const QString label = ModelNames::pillLabel(id);
    m_switching = true;
    setModelState(id, provider); // shown at once, and put back if it doesn't happen
    emit notice(tr("Switching to %1…").arg(label));
    // HQ's model pick is a session mutation now, fenced at the session's revision: config.set with
    // key=model is refused outright ("use_session_mutation_model"), which is what a pick meant.
    QJsonObject payload{{"model", id}};
    if (!provider.isEmpty())
        payload.insert(QStringLiteral("provider"), provider);
    if (confirmed && !m_confirmToken.isEmpty() && m_confirmTarget == id + QLatin1Char('\n') + provider)
        payload.insert(QStringLiteral("confirm"), m_confirmToken);
    else if (!confirmed)
        m_confirmToken.clear(); // an unconfirmed pick is never answered by an older yes
    mutateModel(payload, id, provider, label, beforeModel, beforeProvider, 0);
    return true;
}

void Backend::adoptFences(const QJsonObject &from) {
    if (from.value("revision").isDouble())
        m_revision = from.value("revision").toInt();
    if (from.value("execution_generation").isDouble())
        m_generation = from.value("execution_generation").toInt();
}

void Backend::readFences(const std::function<void(bool)> &then) {
    if (m_storedId.isEmpty()) {
        then(false);
        return;
    }
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), m_profile);
    const QString path = QStringLiteral("/api/sessions/%1/mutation-snapshot")
                             .arg(QString::fromUtf8(QUrl::toPercentEncoding(m_storedId)));
    m_client.get(path, query, [this, then](int status, const QByteArray &body) {
        const QJsonObject snapshot = QJsonDocument::fromJson(body).object();
        if (status != 200 || !snapshot.value("runtime_revision").isDouble()) {
            then(false); // an older Hermes, without the fence
            return;
        }
        m_revision = snapshot.value("runtime_revision").toInt();
        if (snapshot.value("runtime_generation").isDouble())
            m_generation = snapshot.value("runtime_generation").toInt();
        then(true);
    });
}

// One pick, fenced and carrying its own request id, so an answer lost on the way never picks twice.
// Fences are read fresh first (another sign-in moves this chat's too), a turn in flight defers it to the
// next turn, and a fence that moved while the pick was in the air is retried once at the fresh one.
void Backend::mutateModel(const QJsonObject &payload, const QString &id, const QString &provider, const QString &label,
                          const QString &beforeModel, const QString &beforeProvider, int attempt) {
    const QString chat = m_sessionId;
    readFences([this, chat, payload, id, provider, label, beforeModel, beforeProvider, attempt](bool) {
        if (chat != m_sessionId || m_sessionId.isEmpty()) {
            m_switching = false;
            m_confirmToken.clear();
            setModelState(beforeModel, beforeProvider);
            emit modelChanged();
            return; // another chat was opened meanwhile
        }
        const auto failed = [this, beforeModel, beforeProvider](const QString &reason) {
            m_switching = false;
            m_confirmToken.clear();
            setModelState(beforeModel, beforeProvider);
            emit modelChanged();
            emit notice(Diagnostics::failed(tr("Couldn't change the model. %1").arg(modelRefusal(reason))));
        };
        QJsonObject params{{"session_id", m_sessionId},
                           {"request_id", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                           {"expected_revision", m_revision},
                           {"operation", QStringLiteral("model")},
                           {"payload", payload}};
        // Hermes requires expected_generation for a model pick, even when the new chat's is 0.
        params.insert(QStringLiteral("expected_generation"), m_generation);
        m_client.call(QStringLiteral("session.mutate"), params,
                      [this, payload, id, provider, label, beforeModel, beforeProvider, attempt, failed](
                          const QJsonValue &value, const QJsonObject &error) {
            const QJsonObject answer = value.toObject();
            if (!error.isEmpty()) {
                const QJsonObject data = error.value("data").toObject();
                const QString reason = data.value("reason").toString(error.value("message").toString());
                // Something moved the fences under the pick: read them again and try once more.
                if ((reason == QLatin1String("revision_conflict") || reason == QLatin1String("stale_generation"))
                        && attempt < 1) {
                    mutateModel(payload, id, provider, label, beforeModel, beforeProvider, attempt + 1);
                    return;
                }
                failed(reason);
                return;
            }
            adoptFences(answer);
            const QString status = answer.value("status").toString();
            if (status == QLatin1String("confirmation_required")) {
                // Nothing changed: the gateway wants a yes first, and hands back the token that says it.
                m_switching = false;
                m_confirmToken = answer.value("confirm").toString();
                m_confirmTarget = id + QLatin1Char('\n') + provider;
                setModelState(beforeModel, beforeProvider);
                emit modelChanged();
                emit modelNeedsConfirming(id, provider, answer.value("confirm_message").toString());
                return;
            }
            m_switching = false;
            m_confirmToken.clear();
            if (status == QLatin1String("refused")) {
                failed(answer.value("reason").toString());
                return;
            }
            setModelState(id, provider);
            emit modelChanged();
            if (status == QLatin1String("deferred"))
                emit notice(tr("%1 will be used for your next message.").arg(label));
            else
                emit notice(tr("Model changed to %1.").arg(label));
            m_catalogRead.invalidate();
        });
    });
}

bool Backend::setReasoning(const QString &level) {
    if (!ready() || m_sessionId.isEmpty() || level.isEmpty())
        return false;
    const QString before = m_reasoning;
    m_reasoning = level;
    emit modelChanged();
    modelCall(QStringLiteral("reasoning"), level, [this, before](const QJsonObject &, const QJsonObject &error) {
        if (error.isEmpty())
            return;
        m_reasoning = before;
        emit modelChanged();
        emit notice(Diagnostics::failed(tr("Couldn't change the model. %1").arg(error.value("message").toString())));
    });
    return true;
}

bool Backend::setFast(bool on) {
    if (!ready() || m_sessionId.isEmpty())
        return false;
    const bool before = m_fast;
    m_fast = on;
    emit modelChanged();
    modelCall(QStringLiteral("fast"), on ? QStringLiteral("fast") : QStringLiteral("normal"),
              [this, before](const QJsonObject &, const QJsonObject &error) {
        if (error.isEmpty())
            return;
        m_fast = before;
        emit modelChanged();
        emit notice(Diagnostics::failed(tr("Couldn't change the model. %1").arg(error.value("message").toString())));
    });
    return true;
}

void Backend::toggleFavoriteModel(const QString &id, const QString &provider) {
    const QString key = provider + QStringLiteral("::") + id;
    if (m_favorites.contains(key))
        m_favorites.removeAll(key);
    else
        m_favorites.append(key);
    writeSettings();
    emit favoriteModelsChanged();
}

// ---- Attachments (HQ's spec 1x-attachments)

QString Backend::attachDirectory() const {
    return m_attachDir.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/lookout/attachments")
                                 : m_attachDir;
}

int Backend::attach(const QList<QUrl> &files) {
    int added = 0;
    QStringList problems;
    for (const QUrl &url : files) {
        if (m_tray.count() >= Attachments::MaxPerMessage) {
            problems << tr("A message can take %1 attachments at most.").arg(Attachments::MaxPerMessage);
            break;
        }
        Attachments::Draft draft;
        QString error;
        if (!Attachments::prepare(url.isLocalFile() ? url.toLocalFile() : url.toString(), attachDirectory(), &draft, &error)) {
            problems << error;
            continue;
        }
        m_tray.append(draft);
        ++added;
    }
    if (!problems.isEmpty())
        emit notice(Diagnostics::failed(tr("Couldn't attach. %1").arg(problems.join(QLatin1Char(' ')))));
    uploadNext();
    return added;
}

QString Backend::currentChatFolder() const {
    if (m_storedId.isEmpty())
        return {};
    const QString profile = m_profile.isEmpty() ? QStringLiteral("default") : m_profile;
    for (const QList<Sessions::Row> *rows : {&m_sessionRows, &m_archivedRows})
        for (const Sessions::Row &row : *rows)
            if (row.id == m_storedId && (row.profile.isEmpty() ? QStringLiteral("default") : row.profile) == profile)
                return Workspace::folder(row.cwd);
    return {};
}

bool Backend::attachLink(const QString &text) {
    const QString url = Attachments::normaliseLink(text);
    if (!Attachments::isLink(url))
        return false;
    if (m_tray.count() >= Attachments::MaxPerMessage) {
        emit notice(Diagnostics::failed(tr("Couldn't attach. %1").arg(tr("A message can take %1 attachments at most.").arg(Attachments::MaxPerMessage))));
        return false;
    }
    const QString ref = Attachments::urlRef(url);
    for (const Attachments::Draft &draft : m_tray.items())
        if (draft.kind == QLatin1String("link") && draft.refText == ref)
            return true; // the same URL twice is one chip
    Attachments::Draft draft;
    draft.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    draft.kind = QStringLiteral("link");
    draft.name = url;
    draft.remotePath = url;
    draft.refText = ref;
    draft.state = QStringLiteral("uploaded");
    m_tray.append(draft);
    return true;
}

bool Backend::attachFolder(const QString &path) {
    const QString folder = Workspace::folder(path);
    if (folder.isEmpty())
        return false;
    if (m_tray.count() >= Attachments::MaxPerMessage) {
        emit notice(Diagnostics::failed(tr("Couldn't attach. %1").arg(tr("A message can take %1 attachments at most.").arg(Attachments::MaxPerMessage))));
        return false;
    }
    const QString ref = Attachments::folderRef(folder, currentChatFolder());
    for (const Attachments::Draft &draft : m_tray.items())
        if (draft.kind == QLatin1String("folder") && draft.refText == ref)
            return true; // the same folder twice is one chip
    Attachments::Draft draft;
    draft.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    draft.kind = QStringLiteral("folder");
    draft.name = Workspace::name(folder);
    draft.remotePath = folder;
    draft.refText = ref;
    draft.state = QStringLiteral("uploaded");
    m_tray.append(draft);
    return true;
}

void Backend::openAttachmentFolderPicker() {
    m_attachmentFolders.start(m_profile, currentChatFolder());
}

bool Backend::canPasteImage(bool alone) const {
    const QClipboard *clipboard = QGuiApplication::clipboard();
    const QMimeData *data = clipboard ? clipboard->mimeData() : nullptr;
    return data && data->hasImage() && !(alone && data->hasText() && !data->text().trimmed().isEmpty());
}

bool Backend::pasteImage() {
    if (!canPasteImage() || m_tray.count() >= Attachments::MaxPerMessage)
        return false;
    Attachments::Draft draft;
    QString error;
    if (!Attachments::prepareImage(QGuiApplication::clipboard()->image(), attachDirectory(), &draft, &error)) {
        emit notice(Diagnostics::failed(tr("Couldn't attach. %1").arg(error)));
        return false;
    }
    m_tray.append(draft);
    uploadNext();
    return true;
}

void Backend::removeAttachment(const QString &id) {
    Attachments::Draft *draft = m_tray.find(id);
    if (!draft)
        return;
    // Uploaded and never sent: its staging folder on the gateway goes too.
    if (draft->state == QLatin1String("uploaded"))
        deleteStaging(draft->folder);
    QFile::remove(draft->localPath);
    m_tray.remove(id);
}

void Backend::retryAttachment(const QString &id) {
    Attachments::Draft *draft = m_tray.find(id);
    if (!draft || draft->state != QLatin1String("failed"))
        return;
    draft->state = QStringLiteral("uploading");
    draft->error.clear();
    m_tray.update(*draft);
    uploadNext();
}

void Backend::uploadNext() {
    if (!m_uploadingId.isEmpty())
        return;
    for (const Attachments::Draft &draft : m_tray.items()) {
        if (draft.state != QLatin1String("uploading") && draft.state != QLatin1String("waiting"))
            continue;
        if (!ready()) {
            // No connection: it waits, and starts by itself once the chat is open again.
            Attachments::Draft waiting = draft;
            waiting.state = QStringLiteral("waiting");
            m_tray.update(waiting);
            continue;
        }
        m_uploadingId = draft.id;
        if (!m_uploadRoot.isEmpty()) {
            uploadOne(draft.id, m_uploadRoot, false);
            return;
        }
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("profile"), m_profile);
        m_client.get(QStringLiteral("/api/files"), query, [this, id = draft.id](int status, const QByteArray &body) {
            const QString root = QJsonDocument::fromJson(body).object().value("path").toString();
            if (status != 200 || root.isEmpty()) {
                m_uploadingId.clear();
                if (Attachments::Draft *failed = m_tray.find(id)) {
                    failed->state = QStringLiteral("failed");
                    failed->error = tr("Your gateway has no folder for uploads.");
                    m_tray.update(*failed);
                }
                uploadNext();
                return;
            }
            m_uploadRoot = root;
            uploadOne(id, root, false);
        });
        return;
    }
}

// One multipart upload to <root>/.dispatch-attachments/<folder>/<name>, as HQ sends it (spec §3.3).
void Backend::uploadOne(const QString &id, const QString &root, bool retry) {
    Attachments::Draft *draft = m_tray.find(id);
    if (!draft) {
        m_uploadingId.clear();
        uploadNext();
        return;
    }
    const QString name = draft->name;
    const QString target = root + QStringLiteral("/.dispatch-attachments/") + draft->folder + QLatin1Char('/') + name;
    auto *multi = new QHttpMultiPart(QHttpMultiPart::FormDataType);
    const auto field = [multi](const QByteArray &key, const QByteArray &value) {
        QHttpPart part;
        part.setHeader(QNetworkRequest::ContentDispositionHeader, QByteArray("form-data; name=\"") + key + "\"");
        part.setBody(value);
        multi->append(part);
    };
    field("path", target.toUtf8());
    field("overwrite", "false");
    auto *file = new QFile(draft->localPath, multi);
    if (!file->open(QIODevice::ReadOnly)) {
        delete multi;
        draft->state = QStringLiteral("failed");
        draft->error = tr("Lookout can't read “%1”.").arg(name);
        m_tray.update(*draft);
        m_uploadingId.clear();
        uploadNext();
        return;
    }
    QHttpPart content;
    content.setHeader(QNetworkRequest::ContentDispositionHeader,
                      QByteArray("form-data; name=\"file\"; filename=\"") + name.toUtf8() + "\"");
    content.setHeader(QNetworkRequest::ContentTypeHeader, QByteArray("application/octet-stream"));
    content.setBodyDevice(file);
    multi->append(content);
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), m_profile);
    m_client.upload(QStringLiteral("/api/files/upload-stream"), query, multi,
                    [this, id, root, retry, name](int status, const QByteArray &body) {
        Attachments::Draft *draft = m_tray.find(id);
        const QString stored = QJsonDocument::fromJson(body).object().value("path").toString();
        if (!draft) {
            // Taken out of the tray while it went up: it goes from the gateway too.
            m_uploadingId.clear();
            if (status == 200 && !stored.isEmpty())
                deleteStaging(QFileInfo(stored).dir().dirName());
            uploadNext();
            return;
        }
        if (status == 403 && !retry) {
            // The root may have moved: read it again, once.
            m_uploadRoot.clear();
            QUrlQuery again;
            again.addQueryItem(QStringLiteral("profile"), m_profile);
            m_client.get(QStringLiteral("/api/files"), again, [this, id](int, const QByteArray &answer) {
                const QString fresh = QJsonDocument::fromJson(answer).object().value("path").toString();
                if (!fresh.isEmpty())
                    m_uploadRoot = fresh;
                uploadOne(id, fresh.isEmpty() ? QStringLiteral("/") : fresh, true);
            });
            return;
        }
        if ((status == 0 || status >= 500) && !retry) {
            QTimer::singleShot(2000, this, [this, id, root] { uploadOne(id, root, true); });
            return;
        }
        m_uploadingId.clear();
        if (status == 200 && !stored.isEmpty()) {
            draft->state = QStringLiteral("uploaded");
            draft->remotePath = stored;
        } else {
            draft->state = QStringLiteral("failed");
            draft->error = status == 200 ? tr("Your gateway didn't store “%1”.").arg(name)
                         : status == 400 ? tr("Your gateway refused this file's name.")
                         : status == 403 ? tr("Your gateway has no folder for uploads.")
                         : status == 413 ? tr("“%1” is too big for your gateway.").arg(name)
                                         : tr("Couldn't upload “%1”. Try again.").arg(name);
        }
        m_tray.update(*draft);
        uploadNext();
    });
}

void Backend::deleteStaging(const QString &folder) {
    if (folder.isEmpty() || m_uploadRoot.isEmpty())
        return;
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), m_profile);
    m_client.send("DELETE", QStringLiteral("/api/files"), query,
                  QJsonObject{{"path", m_uploadRoot + QStringLiteral("/.dispatch-attachments/") + folder}, {"recursive", true}},
                  {}); // best effort: a folder left behind is only clutter
}

void Backend::deliverWithAttachments(const QString &text, const QList<Attachments::Draft> &drafts, bool queued) {
    m_reader.stop();
    QJsonArray shown;
    for (const Attachments::Draft &draft : drafts)
        shown.append(QJsonObject{{"kind", draft.kind}, {"name", draft.name}, {"path", draft.remotePath}, {"local", draft.localPath}});
    m_messages.append(MessageModel::Message{QStringLiteral("user"), text, false, {}, 0, 0, {}, shown});
    auto send = std::make_shared<AttachedSend>();
    send->drafts = drafts;
    send->text = text;
    send->key = m_messages.at(m_messages.count() - 1).key;
    send->queued = queued;
    setBusy(true);
    saveCache();
    attachStep(send);
}

// image.attach for a photo and file.attach for a file, in the tray's order, then the prompt (spec §3.4 to §3.7).
void Backend::attachStep(std::shared_ptr<AttachedSend> send) {
    if (send->index >= send->drafts.size()) {
        submit(Attachments::promptText(send->text, send->refs, !send->images.isEmpty()), send->queued, false, send->key);
        for (const QString &folder : std::as_const(send->cleanup))
            deleteStaging(folder);
        return;
    }
    const Attachments::Draft draft = send->drafts.at(send->index);
    if (draft.kind == QLatin1String("link") || draft.kind == QLatin1String("folder")) {
        // A link or a folder is only its @url: or @folder: ref, sent before the words; nothing goes up.
        if (!draft.refText.isEmpty())
            send->refs << draft.refText;
        ++send->index;
        attachStep(send);
        return;
    }
    const bool photo = draft.kind == QLatin1String("image");
    QJsonObject params{{"session_id", m_sessionId}, {"path", draft.remotePath}, {"profile", m_profile}};
    if (!photo)
        params.insert("name", draft.name);
    m_client.call(photo ? QStringLiteral("image.attach") : QStringLiteral("file.attach"), params,
                  [this, send, draft, photo](const QJsonValue &result, const QJsonObject &error) {
        const QJsonObject answer = result.toObject();
        if (!error.isEmpty()) {
            attachFailed(send, error.value("message").toString());
            return;
        }
        if (photo) {
            if (!answer.value("attached").toBool()) {
                const QString why = answer.value("message").toString();
                attachFailed(send, why.isEmpty() ? tr("Your gateway didn't accept “%1”.").arg(draft.name) : why);
                return;
            }
            send->images << draft.remotePath;
        } else {
            const QString ref = answer.value("ref_text").toString();
            if (!answer.value("attached").toBool(true) || ref.isEmpty()) {
                attachFailed(send, tr("Your gateway didn't accept “%1”.").arg(draft.name));
                return;
            }
            send->refs << ref;
            // The gateway kept its own copy elsewhere, so the staged one can go (a photo's never does: its row
            // names that path).
            const QString kept = answer.value("path").toString();
            const QString staging = QStringLiteral("/.dispatch-attachments/") + draft.folder;
            if (answer.value("uploaded").toBool() && !kept.contains(staging))
                send->cleanup << draft.folder;
        }
        ++send->index;
        attachStep(send);
    });
}

// Not sent: the photos queued for it are taken back, its bubble goes, and the tray has them again.
void Backend::attachFailed(std::shared_ptr<AttachedSend> send, const QString &reason) {
    for (const QString &image : std::as_const(send->images))
        m_client.call(QStringLiteral("image.detach"), QJsonObject{{"session_id", m_sessionId}, {"path", image}, {"profile", m_profile}});
    m_messages.remove(m_messages.rowOfKey(send->key));
    m_tray.restore(send->drafts);
    m_queue.setPaused(true);
    setBusy(false);
    saveCache();
    emit notice(Diagnostics::failed(tr("Couldn't send the attachments. %1").arg(reason)));
}

void Backend::openAttachment(const QString &path, const QString &local, const QString &name) {
    if (!local.isEmpty() && QFileInfo::exists(local)) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(local));
        return;
    }
    if (path.isEmpty())
        return;
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("path"), path);
    query.addQueryItem(QStringLiteral("profile"), m_profile);
    if (!path.startsWith(QLatin1Char('/')) && !path.startsWith(QLatin1Char('~')))
        query.addQueryItem(QStringLiteral("session_id"), m_storedId);
    const QString shown = name.isEmpty() ? QFileInfo(path).fileName() : name;
    m_client.download(QStringLiteral("/api/fs/download"), query, 512LL * 1024 * 1024,
                      [this, path, shown](int status, const QByteArray &body) {
        if (status != 200) {
            const QString detail = QJsonDocument::fromJson(body).object().value("detail").toString();
            emit notice(Diagnostics::failed(tr("Couldn't open “%1”. %2").arg(shown, status == 413 ? tr("It's over 512 MB.")
                                                         : detail.isEmpty() ? tr("The gateway didn't send it.") : detail)));
            return;
        }
        // Under a folder of its own, named for where it came from, so two files of one name don't meet.
        const QString folder = attachDirectory() + QStringLiteral("/opened/")
                               + QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha1).toHex());
        QDir().mkpath(folder);
        const QString file = folder + QLatin1Char('/') + Attachments::safeName(shown);
        QSaveFile out(file);
        if (!out.open(QIODevice::WriteOnly) || out.write(body) != body.size() || !out.commit()) {
            emit notice(Diagnostics::failed(tr("Couldn't open “%1”. %2").arg(shown, out.errorString())));
            return;
        }
        QFile::setPermissions(file, QFile::ReadOwner | QFile::WriteOwner);
        QDesktopServices::openUrl(QUrl::fromLocalFile(file));
    });
}

void Backend::fetchMedia(const QString &path, std::function<void(const QByteArray &, const QString &)> done) {
    if (const QByteArray *cached = m_media.object(path)) {
        done(*cached, {});
        return;
    }
    if (m_client.status() != GatewayClient::Status::Connected) {
        done({}, tr("Offline"));
        return;
    }
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("path"), path);
    query.addQueryItem(QStringLiteral("profile"), m_profile);
    if (!path.startsWith(QLatin1Char('/')) && !path.startsWith(QLatin1Char('~')))
        query.addQueryItem(QStringLiteral("session_id"), m_storedId);
    m_client.download(QStringLiteral("/api/fs/download"), query, Attachments::MaxBytes,
                      [this, path, done](int status, const QByteArray &body) {
        if (status != 200) {
            done({}, status == 413 ? tr("Photo too large to load") : tr("Photo not available"));
            return;
        }
        m_media.insert(path, new QByteArray(body), int(qMin<qsizetype>(body.size(), 64 * 1024 * 1024)));
        done(body, {});
    });
}

// ---- Sessions (HQ's spec 02 §9 and 3x-sessions)

namespace {
// The sources HQ leaves out of the dated list (spec 02 §9.1): scheduled and background runs, other apps' chats.
const char *RecentsExclude = "acp,cron,kanban,oneshot,subagent,telegram,discord,slack,mattermost,matrix,signal,whatsapp,"
                             "bluebubbles,photon,homeassistant,email,sms,webhook,api_server,weixin,wecom,qqbot,yuanbao,"
                             "dingtalk,feishu";
const char *MessagingExclude = "cron,acp,cli,codex,desktop,gateway,kanban,local,tui";
} // namespace

QString Backend::chatTitle() const {
    if (onBotChat())
        return {};
    return m_chatTitle.isEmpty() ? tr("New chat") : m_chatTitle;
}

void Backend::loadSessions() {
    if (m_client.status() != GatewayClient::Status::Connected || m_sessionsLoading)
        return;
    m_sessionsLoading = true;
    emit sessionsChanged();
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("recents_profile"), QStringLiteral("all"));
    query.addQueryItem(QStringLiteral("recents_limit"), QStringLiteral("50"));
    query.addQueryItem(QStringLiteral("cron_limit"), QStringLiteral("50"));
    query.addQueryItem(QStringLiteral("messaging_limit"), QStringLiteral("100"));
    query.addQueryItem(QStringLiteral("recents_exclude"), QString::fromLatin1(RecentsExclude));
    query.addQueryItem(QStringLiteral("messaging_exclude"), QString::fromLatin1(MessagingExclude));
    query.addQueryItem(QStringLiteral("profile"), m_profile);
    const QString gateway = m_config.name;
    const auto apply = [this, gateway](int status, const QByteArray &body) {
        m_sessionsLoading = false;
        if (gateway != m_config.name) {
            emit sessionsChanged();
            return;
        }
        const QJsonObject answer = QJsonDocument::fromJson(body).object();
        const QJsonValue recents = answer.value("recents");
        // A failed scan answers a slice without its sessions: "couldn't list", not "no chats".
        if (status != 200 || (recents.isObject() && !recents.toObject().contains("sessions"))) {
            m_sessionsError = status == 0 ? tr("Your gateway didn't answer.") : tr("Your gateway couldn't list your chats.");
        } else {
            m_sessionsError.clear();
            m_sessionRows = Sessions::fromList(answer);
            for (const Sessions::Row &row : std::as_const(m_sessionRows))
                if (row.id == m_storedId && !row.title.trimmed().isEmpty() && row.title != m_chatTitle) {
                    m_chatTitle = Sessions::titleOf(row);
                    emit chatChanged();
                }
        }
        showSessions();
        emit sessionsChanged();
        if (!m_resumeWords.isEmpty())
            finishResume();
        if (m_showArchived)
            loadArchived();
    };
    m_client.get(QStringLiteral("/api/profiles/sessions/sidebar"), query, [this, apply](int status, const QByteArray &body) {
        if (status != 404) {
            apply(status, body);
            return;
        }
        // An older gateway has no sidebar route: the plain list, every bot's.
        QUrlQuery older;
        older.addQueryItem(QStringLiteral("limit"), QStringLiteral("50"));
        older.addQueryItem(QStringLiteral("offset"), QStringLiteral("0"));
        older.addQueryItem(QStringLiteral("min_messages"), QStringLiteral("1"));
        older.addQueryItem(QStringLiteral("archived"), QStringLiteral("exclude"));
        older.addQueryItem(QStringLiteral("order"), QStringLiteral("recent"));
        older.addQueryItem(QStringLiteral("profile"), QStringLiteral("all"));
        older.addQueryItem(QStringLiteral("exclude_sources"), QString::fromLatin1(RecentsExclude));
        m_client.get(QStringLiteral("/api/profiles/sessions"), older, apply);
    });
}

// The listed chats, only the open project's when one is open.
QList<Sessions::Row> Backend::projectRows() const {
    const QList<Sessions::Row> listed = m_showArchived ? m_sessionRows + m_archivedRows : m_sessionRows;
    const QString project = m_projects.selected();
    if (project.isEmpty())
        return listed;
    QList<Sessions::Row> kept;
    for (const Sessions::Row &row : listed)
        if (m_projects.keyOf(row) == project)
            kept << row;
    return kept;
}

void Backend::showSessions() {
    // Each listed chat's bot is asked for its projects (at most once a minute), and each project counts its chats.
    {
        QStringList profiles = m_botNames.keys();
        for (const Sessions::Row &row : std::as_const(m_sessionRows))
            if (!profiles.contains(row.profile))
                profiles << row.profile;
        m_projects.setRows(m_sessionRows + m_archivedRows);
        m_projects.load(profiles);
    }
    askPullRequests();
    paintSessions();
}

Coding::ChatState Backend::chatState(const Sessions::Row &row) const {
    Coding::ChatState chat;
    chat.unread = row.unread;
    chat.archived = row.archived;
    chat.working = m_busy && row.id == m_storedId && row.profile == m_profile;
    return chat;
}

void Backend::askPullRequests() {
    // A chat that works in a folder may have code changes; the add-on says where they stand, at most once a minute.
    if (m_prUnsupported || status() != QLatin1String("connected"))
        return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (m_prAskedAt > 0 && now - m_prAskedAt < 60000)
        return;
    QJsonArray sessions;
    for (const Sessions::Row &row : std::as_const(m_sessionRows))
        if (!row.cwd.trimmed().isEmpty() && sessions.size() < Coding::MaxBatch)
            sessions.append(QJsonObject{{"profile", row.profile.isEmpty() ? QStringLiteral("default") : row.profile}, {"id", row.id}});
    if (sessions.isEmpty())
        return;
    m_prAskedAt = now;
    m_client.post(Coding::StatusPath, {}, QJsonObject{{"sessions", sessions}},
                  [this](int status, const QByteArray &body) {
        if (status == 404 || status == 501) {
            m_prUnsupported = true;
            return;
        }
        if (status != 200)
            return;
        bool changed = false;
        for (const QJsonValue &value : QJsonDocument::fromJson(body).object().value("sessions").toArray()) {
            const QJsonObject o = value.toObject();
            const auto pr = Coding::fromJson(o);
            const QString key = o.value("profile").toString() + u'\n' + o.value("id").toString();
            if (!pr)
                continue;
            const auto old = m_pullRequests.constFind(key);
            if (old == m_pullRequests.cend() || Coding::mark(*old) != Coding::mark(*pr) || Coding::words(*old) != Coding::words(*pr)) {
                m_pullRequests.insert(key, *pr);
                changed = true;
            }
        }
        if (changed)
            paintSessions();
    });
}

void Backend::paintSessions() {
    const QString current = onBotChat() ? QString() : m_storedId;
    const QString selected = m_projects.selected();
    QList<Sessions::Row> listed = projectRows();
    if (selected.isEmpty() && !m_sessionBotFilter.isEmpty())
        listed.erase(std::remove_if(listed.begin(), listed.end(), [this](const Sessions::Row &row) {
            return row.profile != m_sessionBotFilter;
        }), listed.end());
    // A project's own pins show on its page only.
    if (!selected.isEmpty())
        for (Sessions::Row &row : listed)
            if (m_projects.isProjectPinned(selected, row.profile, row.id))
                row.pinned = true;
    // Each coding chat's pull request and colour, and a project's chats by status.
    const QJsonObject colors = chatColors();
    QHash<QString, Coding::Bucket> buckets;
    bool anyPr = false;
    for (Sessions::Row &row : listed) {
        const QString key = (row.profile.isEmpty() ? QStringLiteral("default") : row.profile) + u'\n' + row.id;
        std::optional<Coding::PR> pr;
        if (const auto found = m_pullRequests.constFind(key); found != m_pullRequests.cend()) {
            pr = *found;
            row.pr = Coding::mark(*found);
            row.prWords = Coding::words(*found);
            anyPr = anyPr || !row.pr.isEmpty();
        }
        row.color = colors.value(Sessions::ChatColors::key(row)).toInt(-1);
        if (!selected.isEmpty() && !row.hit && !row.more)
            buckets.insert(row.profile + u'\n' + row.id, Coding::bucket(chatState(row), pr));
    }
    QVariantList pipeline;
    if (!selected.isEmpty() && selected != Projects::HomeKey && anyPr) {
        for (const Coding::Bucket b : {Coding::Bucket::NeedsYou, Coding::Bucket::Ready, Coding::Bucket::Active, Coding::Bucket::Done}) {
            int count = 0;
            for (const Coding::Bucket at : std::as_const(buckets))
                count += at == b ? 1 : 0;
            pipeline << QVariantMap{{"title", Coding::title(b)}, {"count", count}};
        }
    }
    if (pipeline != m_pipeline) {
        m_pipeline = pipeline;
        emit pipelineChanged();
    }
    if (m_sessionQuery.isEmpty()) {
        QHash<QString, QString> groupOf;
        QStringList groupOrder;
        bool flat = false;
        if (selected.isEmpty()) {
            // Chats a project keeps stay off the Chats side; its own page and search still show them.
            listed.erase(std::remove_if(listed.begin(), listed.end(), [this](const Sessions::Row &row) {
                return m_projects.keepChatOf(row.profile, row.id);
            }), listed.end());
            if (groupByProject()) {
                const QString home = tr("Home");
                // One group per project folder. Where two would read the same (two folders of one name, or a
                // project called Home), each such project's heading adds its folder.
                QHash<QString, QString> keyOfChat;
                QHash<QString, QSet<QString>> keysByLabel;
                for (const Sessions::Row &row : std::as_const(listed)) {
                    if (row.archived || row.hit)
                        continue;
                    const QString key = m_projects.keyOf(row);
                    keyOfChat.insert(row.profile + '\n' + row.id, key);
                    keysByLabel[key == Projects::HomeKey ? home : m_projects.labelOf(key)].insert(key);
                }
                QHash<QString, QString> headingOf;
                for (auto it = keysByLabel.cbegin(); it != keysByLabel.cend(); ++it)
                    for (const QString &key : it.value()) {
                        QString heading = it.key();
                        if (key != Projects::HomeKey && (it.value().size() > 1 || it.key() == home)) {
                            const Projects::Project *project = m_projects.find(key);
                            const QString folder = project && !project->root.isEmpty() ? project->root : key;
                            heading = tr("%1 · %2").arg(it.key(), folder);
                        }
                        headingOf.insert(key, heading);
                    }
                QHash<QString, double> newestAt;
                for (const Sessions::Row &row : std::as_const(listed)) {
                    const QString chat = row.profile + '\n' + row.id;
                    if (!keyOfChat.contains(chat))
                        continue;
                    const QString label = headingOf.value(keyOfChat.value(chat));
                    groupOf.insert(chat, label);
                    newestAt[label] = qMax(newestAt.value(label, 0), row.lastActive);
                }
                groupOrder = newestAt.keys();
                std::sort(groupOrder.begin(), groupOrder.end(), [&](const QString &a, const QString &b) {
                    if ((a == home) != (b == home))
                        return b == home;
                    if (newestAt.value(a) != newestAt.value(b))
                        return newestAt.value(a) > newestAt.value(b);
                    return Projects::lessByLabel(a, b);
                });
            }
            // Date headings follow the last activity, so another order draws the chats in one run, as HQ's Recent.
            if (m_chatsGroup == u"flat" || (m_chatsGroup == u"date" && m_chatsSort != u"updated" && !chatsManual())) {
                flat = true;
            } else if (m_chatsGroup == u"bot") {
                // By Bot: each bot's chats under its name, in the Bots list's order.
                for (const Sessions::Row &row : std::as_const(listed))
                    if (!row.archived && !row.hit)
                        groupOf.insert(row.profile + '\n' + row.id, m_botNames.value(row.profile, row.profile));
                for (const BotModel::Bot &bot : m_botModel.bots())
                    if (!groupOrder.contains(bot.name))
                        groupOrder << bot.name;
            } else if (m_chatsGroup == u"status") {
                // By Status: Needs You, Working, Unread, then the rest, as HQ's list groups them.
                for (const Sessions::Row &row : std::as_const(listed))
                    if (!row.archived && !row.hit)
                        groupOf.insert(row.profile + '\n' + row.id, chatStatusWords(row));
                groupOrder = chatStatusOrder();
            }
        } else if (selected != Projects::HomeKey && m_projects.sort(selected) == QLatin1String("newest")) {
            flat = true;
        } else if (selected != Projects::HomeKey && m_projects.sort(selected) == QLatin1String("status")) {
            // By Status: Needs You, Ready for Review, Active and Done, as HQ's project page sorts them.
            for (auto it = buckets.cbegin(); it != buckets.cend(); ++it)
                groupOf.insert(it.key(), Coding::title(it.value()));
            groupOrder = {Coding::title(Coding::Bucket::NeedsYou), Coding::title(Coding::Bucket::Ready),
                          Coding::title(Coding::Bucket::Active), Coding::title(Coding::Bucket::Done)};
        }
        m_sessionModel.setChatOrder(chatsManual() ? std::optional<QStringList>(chatOrder()) : std::nullopt);
        {
            // Sort By › Created or Status; Updated is the model's own.
            QHash<QString, int> rank;
            if (m_chatsSort == u"status")
                for (const Sessions::Row &row : std::as_const(listed))
                    rank.insert(row.profile + u'\n' + row.id, int(chatStatusOrder().indexOf(chatStatusWords(row))));
            m_sessionModel.setSort(m_chatsSort == u"created" ? SessionModel::Sort::Created
                                   : m_chatsSort == u"status" ? SessionModel::Sort::Status : SessionModel::Sort::Updated, rank);
        }
        m_sessionModel.set(listed, m_botNames, current, QDateTime::currentDateTime(), groupOf, groupOrder, flat,
                           m_expandedGroups, groupByProject() && selected.isEmpty() ? 5 : 0);
        paintChatTabs();
        return;
    }
    // What's listed first, as you type; then what was said, from the gateway.
    QList<Sessions::Row> rows = Sessions::matching(listed, m_sessionQuery, m_botNames);
    QSet<QString> shown;
    for (const Sessions::Row &row : std::as_const(rows))
        shown.insert(row.profile + '\n' + row.id);
    for (Sessions::Row hit : Sessions::merge(m_searchHits)) {
        const BotModel::Bot *owner = m_botModel.find(hit.profile);
        if (Sessions::isHiddenHit(hit) || (owner && owner->chatId == hit.id) || shown.contains(hit.profile + '\n' + hit.id))
            continue;
        hit.hit = true;
        rows.append(hit);
    }
    m_sessionModel.set(rows, m_botNames, current);
    paintChatTabs();
}

void Backend::searchSessions(const QString &query) {
    const QString trimmed = query.simplified();
    if (trimmed == m_sessionQuery)
        return;
    m_sessionQuery = trimmed;
    const int generation = ++m_searchGeneration;
    QStringList profiles = m_botNames.keys();
    profiles.sort();
    if (profiles.isEmpty())
        profiles << m_profile;
    m_searchHits = QList<QList<Sessions::Row>>(profiles.size());
    showSessions();
    emit sessionsChanged();
    // One letter matches nearly everything said: the gateway is asked from two.
    if (trimmed.size() < 2 || m_client.status() != GatewayClient::Status::Connected)
        return;
    for (int slot = 0; slot < profiles.size(); ++slot) {
        QUrlQuery params;
        params.addQueryItem(QStringLiteral("q"), trimmed);
        params.addQueryItem(QStringLiteral("profile"), profiles.at(slot));
        m_client.get(QStringLiteral("/api/sessions/search"), params,
                     [this, generation, slot, profile = profiles.at(slot)](int status, const QByteArray &body) {
            if (generation != m_searchGeneration || status != 200)
                return; // a newer search, or none from this bot
            QList<Sessions::Row> hits;
            for (const QJsonValue &value : QJsonDocument::fromJson(body).object().value("results").toArray()) {
                Sessions::Row hit = Sessions::fromJson(value.toObject(), profile);
                if (!hit.id.isEmpty())
                    hits.append(hit);
            }
            m_searchHits[slot] = hits;
            showSessions();
        });
    }
}

void Backend::leaveChat() {
    leaveWhileBusy();
    // The queue is saved with the transcript, so it goes before the turn is let go, and doesn't drain.
    m_queue.clear();
    m_resyncAfterTurn = false;
    forgetTurn();
    const int serial = m_steer.serial + 1;
    m_steer = {};
    m_steer.serial = serial;
    m_reader.stop();
    m_processTimer.stop();
    m_processPolling = false;
    m_processEmpty = 0;
    ++m_processGeneration;
    m_sessionId.clear();
    m_storedId.clear();
    m_chatTitle.clear();
    m_threadAnchorKey = 0;
    touchThreads();
    m_historyRead = false;
    m_rows = {};
    m_historyEntries = 0;
    m_liveRows = 0;
    m_hasOlder = false;
    m_loadingOlder = false;
    emit olderChanged();
    m_messages.reset({});
    m_browser.clearChat();
    m_model.clear();
    m_modelProvider.clear();
    m_reasoning.clear();
    m_fast = false;
    m_switching = false;
    if (m_inboxRunningChat || !m_inboxLockId.isEmpty()) {
        m_inboxRunningChat = false;
        m_inboxResumeIdle = false;
        m_inboxLockId.clear();
        emit chatViewOnlyChanged();
    }
    emit modelChanged();
    emit readyChanged();
}

bool Backend::openChat(const QString &profile, const QString &id) {
    if (m_client.status() != GatewayClient::Status::Connected || id.trimmed().isEmpty())
        return false;
    m_browserWatch.close();
    m_screen.close();
    m_groups.close();
    m_jobs.hide();
    m_briefs.hide();
    m_gbrain.hide();
    m_kanban.hide();
    m_tasks.hide();
    m_tiles.hide();
    m_artifacts.hide();
    m_capabilities.hide();
    m_settings.hide();
    if (id == m_storedId)
        return true;
    const auto listed = std::find_if(m_sessionRows.begin(), m_sessionRows.end(),
                                     [&](const Sessions::Row &row) { return row.id == id && row.profile == profile; });
    const Sessions::Row *hit = nullptr;
    for (const Sessions::Row &row : m_sessionModel.rows())
        if (row.id == id && row.profile == profile)
            hit = &row;
    const QString title = listed != m_sessionRows.end() ? Sessions::titleOf(*listed) : hit ? Sessions::titleOf(*hit) : QString();
    saveCache();
    leaveChat();
    m_profile = profile.isEmpty() ? QStringLiteral("default") : profile;
    // Another bot's chat brings its name and head with it.
    if (const BotModel::Bot *owner = m_botModel.find(m_profile)) {
        m_botChatId = owner->chatId;
        if (m_botName != owner->name) {
            m_botName = owner->name;
            emit botChanged();
        }
    }
    m_storedId = id;
    m_tabUnread.remove(m_profile + u'\n' + id);
    for (auto it = m_away.begin(); it != m_away.end();)
        it = it.value().profile == m_profile && it.value().id == id ? m_away.erase(it) : std::next(it);
    m_browser.setChat(m_config.name, m_profile, id);
    m_chatTitle = id == m_botChatId ? QString() : title;
    m_sessionModel.setCurrent(id == m_botChatId ? QString() : id);
    rememberChat();
    emit chatChanged();
    showBots();
    paintCache();
    resumeChat(id, ++m_openGeneration);
    // Read here, so read everywhere: only when the gateway had it unread (spec 02 §9.3).
    if (listed != m_sessionRows.end() && listed->unread) {
        listed->unread = false;
        m_sessionModel.markRead(listed->profile, id);
        const QString owner = m_profile;
        // Back on if the gateway says no; a later read sets it right either way.
        sessionWrite("PATCH", owner, id, {{"unread", false}}, [this, owner, id](bool ok, const QString &) {
            if (!ok && editRow(owner, id, [](Sessions::Row &row) { row.unread = true; }))
                showSessions();
        });
    }
    return true;
}

bool Backend::openChatFiles(const QString &profile, const QString &id, const QString &mode) {
    if (m_client.status() != GatewayClient::Status::Connected || id.trimmed().isEmpty())
        return false;
    m_browserWatch.close();
    m_screen.close();
    const QString wantedProfile = profile.isEmpty() ? QStringLiteral("default") : profile;
    const Sessions::Row *hit = nullptr;
    const auto findIn = [&](const QList<Sessions::Row> &rows) {
        for (const Sessions::Row &row : rows) {
            const QString rowProfile = row.profile.isEmpty() ? QStringLiteral("default") : row.profile;
            if (row.id == id && rowProfile == wantedProfile) {
                hit = &row;
                return true;
            }
        }
        return false;
    };
    if (!findIn(m_sessionRows) && !findIn(m_archivedRows))
        for (const QList<Sessions::Row> &hits : std::as_const(m_searchHits))
            if (findIn(hits))
                break;
    QString cwd;
    QString title;
    if (hit) {
        cwd = hit->cwd;
        title = Sessions::titleOf(*hit);
    } else if (id == m_storedId || id == m_sessionId) {
        cwd = currentChatFolder();
        title = m_chatTitle.isEmpty() ? m_botName : m_chatTitle;
    }
    const bool openNow = (id == m_storedId || id == m_sessionId) && !m_sessionId.isEmpty();
    const QString session = openNow ? m_sessionId : id;
    const QString section = mode == QLatin1String("review") ? QStringLiteral("review") : QStringLiteral("files");
    m_settings.openFromChat(section);
    m_workspace.openForChat(section, wantedProfile, cwd, title, session);
    return true;
}

void Backend::closeChatWorkspace() {
    if (m_settings.fromChat())
        m_settings.hide();
    else
        m_settings.back();
}

bool Backend::watchBrowser(const QString &profile) {
    if (m_client.status() != GatewayClient::Status::Connected)
        return false;
    m_screen.close();
    const QString wanted = profile.isEmpty() ? m_profile : profile;
    const BotModel::Bot *bot = m_botModel.find(wanted);
    const QString name = bot ? bot->name : wanted;
    m_groups.close();
    m_jobs.hide();
    m_briefs.hide();
    m_gbrain.hide();
    m_kanban.hide();
    m_tasks.hide();
    m_tiles.hide();
    m_artifacts.hide();
    m_capabilities.hide();
    m_settings.hide();
    const Presence::BrowserRow *newest = nullptr;
    const QList<Presence::BrowserRow> rows = m_presence.rows();
    for (const Presence::BrowserRow &row : rows)
        if (row.profile == wanted && (!newest || row.agentAt > newest->agentAt))
            newest = &row;
    return m_browserWatch.watchFor(wanted, name, newest ? newest->id : QString());
}

bool Backend::openScreen(const QString &profile) {
    if (m_client.status() != GatewayClient::Status::Connected)
        return false;
    const QString wanted = profile.isEmpty() ? m_profile : profile;
    const BotModel::Bot *bot = m_botModel.find(wanted);
    m_groups.close();
    m_jobs.hide();
    m_briefs.hide();
    m_gbrain.hide();
    m_kanban.hide();
    m_tasks.hide();
    m_tiles.hide();
    m_artifacts.hide();
    m_capabilities.hide();
    m_settings.hide();
    m_browserWatch.close();
    return m_screen.openFor(wanted, bot ? bot->name : wanted);
}

void Backend::closeBrowserWatch() {
    m_browserWatch.close();
    m_screen.close();
}

void Backend::requestScreenSetup(const QString &profile, bool resume, std::function<void(const QString &)> done) {
    Q_UNUSED(resume);
    if (m_client.status() != GatewayClient::Status::Connected) {
        done(tr("This bot’s gateway is no longer connected."));
        return;
    }
    const QString wanted = profile.isEmpty() ? m_profile : profile;
    m_screen.close();
    std::function<void(const QString &)> finish = [this, done](const QString &error) {
        if (!error.isEmpty() && !m_screen.open())
            emit notice(Diagnostics::failed(tr("Couldn’t Start Screen Setup: %1").arg(error)));
        done(error);
    };
    if (!openBot(wanted)) {
        finish(tr("Hermes could not open this bot’s chat. Try again."));
        return;
    }
    auto attempts = std::make_shared<int>(0);
    auto step = std::make_shared<std::function<void()>>();
    *step = [this, wanted, finish, attempts, step]() {
        if (m_client.status() != GatewayClient::Status::Connected) {
            finish(tr("This bot’s gateway is no longer connected."));
            return;
        }
        if (m_profile != wanted || m_sessionId.isEmpty() || !onBotChat()) {
            if (++*attempts > 80) {
                finish(tr("Hermes could not open this bot’s chat. Try again."));
                return;
            }
            QTimer::singleShot(50, this, [step] { (*step)(); });
            return;
        }
        QFile promptFile(QStringLiteral(":/screen/setup-prompt.txt"));
        QFile bundleFile(QStringLiteral(":/screen/HermesHQScreenSetup.zip"));
        if (!promptFile.open(QIODevice::ReadOnly) || !bundleFile.open(QIODevice::ReadOnly)) {
            finish(tr("Hermes could not receive the Mac screen installer. Try again."));
            return;
        }
        const QString promptBase = QString::fromUtf8(promptFile.readAll());
        const QByteArray bundle = bundleFile.readAll();
        const QString digest = QString::fromLatin1(QCryptographicHash::hash(bundle, QCryptographicHash::Sha256).toHex());
        if (bundle.size() != 550200 || digest != QLatin1String("71ff241d0a3e803b8a457a9df5f91c14df48c1f227893d785974837af0c8de09")) {
            finish(tr("Hermes could not receive the Mac screen installer. Try again."));
            return;
        }
        const QString dataUrl = QStringLiteral("data:application/zip;base64,") + QString::fromLatin1(bundle.toBase64());
        const QString sessionId = m_sessionId;
        const QString sessionProfile = m_profile;
        QJsonObject params{{QStringLiteral("session_id"), sessionId}, {QStringLiteral("profile"), sessionProfile},
                           {QStringLiteral("name"), QStringLiteral("hermes-hq-screen-setup.zip")},
                           {QStringLiteral("data_url"), dataUrl}};
        m_client.call(QStringLiteral("file.attach"), params,
                      [this, sessionId, sessionProfile, promptBase, digest, finish](const QJsonValue &result, const QJsonObject &error) {
                          if (m_client.status() != GatewayClient::Status::Connected) {
                              finish(tr("This bot’s gateway is no longer connected."));
                              return;
                          }
                          if (!error.isEmpty()) {
                              const QString why = Screen::plain(error.value(QStringLiteral("message")).toString());
                              finish(why.isEmpty() ? tr("Hermes could not receive the Mac screen installer. Try again.") : why);
                              return;
                          }
                          const QJsonObject answer = result.toObject();
                          const QString ref = answer.value(QStringLiteral("ref_text")).toString();
                          if (!answer.value(QStringLiteral("attached")).toBool() || ref.trimmed().isEmpty()) {
                              const QString why = Screen::plain(answer.value(QStringLiteral("message")).toString());
                              finish(why.isEmpty() ? tr("Hermes could not receive the Mac screen installer. Try again.") : why);
                              return;
                          }
                          if (m_profile != sessionProfile || m_sessionId != sessionId || !onBotChat()) {
                              finish(tr("The chat connection changed before setup could start. Try again."));
                              return;
                          }
                          if (!ready()) {
                              finish(tr("Hermes could not queue the setup request in this chat. Try again."));
                              return;
                          }
                          const QString message = promptBase + QStringLiteral("\n\nInstaller source: ") + ref
                              + QStringLiteral("\nSHA-256: ") + digest
                              + QStringLiteral("\nSigned helper inside the bundle: hermes-hq-screen-setup/Hermes HQ Screen.app");
                          const bool busyNow = m_busy || m_interrupted || !m_queue.isEmpty() || m_steer.active;
                          deliver(message, false, busyNow, tr("Set up live screen sharing on my Mac and verify it."));
                          finish(QString());
                      }, 120000);
    };
    (*step)();
}

bool Backend::openTerminal(const QString &) {
    if (m_client.status() != GatewayClient::Status::Connected)
        return false;
    m_groups.close();
    m_jobs.hide();
    m_briefs.hide();
    m_gbrain.hide();
    m_kanban.hide();
    m_artifacts.hide();
    m_capabilities.hide();
    m_browserWatch.close();
    m_screen.close();
    m_settings.open(QStringLiteral("terminal"));
    return true;
}

bool Backend::openBotChat() {
    if (m_client.status() != GatewayClient::Status::Connected)
        return false;
    if (onBotChat() && !m_sessionId.isEmpty())
        return true;
    const QString bot = m_botNames.contains(m_profile) ? m_profile : QStringLiteral("default");
    if (m_botModel.find(bot))
        return openBot(bot);
    if (m_botChatId.isEmpty()) {
        saveCache();
        leaveChat();
        m_sessionModel.setCurrent({});
        emit chatChanged();
        resumeChat({}, ++m_openGeneration);
        return true;
    }
    return openChat(bot, m_botChatId);
}

bool Backend::canStartHere() const {
    const QString key = m_projects.selected();
    if (key == Projects::HomeKey)
        return true;
    const Projects::Project *project = m_projects.find(key);
    return project && !project->root.isEmpty();
}

bool Backend::newChatHere(const QString &profile) {
    const QString key = m_projects.selected();
    QString bot = profile;
    // The project's Default Bot starts it when a bot isn't named; several bots with none chosen keep the caller's.
    if (bot.isEmpty()) {
        const QString preferred = m_projects.resolvedDefaultBot(key);
        bot = preferred.isEmpty() ? m_profile : preferred;
    }
    if (key == Projects::HomeKey)
        return startChat(bot, {});
    const Projects::Project *project = m_projects.find(key);
    if (!project || project->root.isEmpty())
        return false;
    return startChat(bot, project->root);
}

bool Backend::newChat() { return startChat(m_sessionBotFilter.isEmpty() ? m_profile : m_sessionBotFilter, {}); }

bool Backend::startChat(const QString &bot, const QString &cwd) {
    if (m_client.status() != GatewayClient::Status::Connected)
        return false;
    m_browserWatch.close();
    m_screen.close();
    m_groups.close();
    m_jobs.hide();
    m_briefs.hide();
    m_gbrain.hide();
    m_kanban.hide();
    m_tasks.hide();
    m_tiles.hide();
    m_artifacts.hide();
    m_capabilities.hide();
    m_settings.hide();
    const QString profile = bot.isEmpty() ? m_profile : bot;
    saveCache();
    leaveChat();
    // Another bot's chat: that bot is the one in use now.
    if (profile != m_profile) {
        m_profile = profile;
        const BotModel::Bot *owner = m_botModel.find(profile);
        m_botChatId = owner ? owner->chatId : QString();
        m_botName = m_botNames.value(profile, profile);
        emit botChanged();
        showBots();
    }
    m_profile = profile;
    m_sessionModel.setCurrent({});
    const int generation = ++m_openGeneration;
    QJsonObject params{{"profile", profile}, {"source", "desktop"}};
    if (!cwd.isEmpty()) {
        params.insert("cwd", cwd);
        params.insert("cwd_explicit", true);
    }
    m_client.call(QStringLiteral("session.create"), params, [this, generation](const QJsonValue &result, const QJsonObject &error) {
        if (generation != m_openGeneration)
            return;
        const QJsonObject made = result.toObject();
        const QString runtime = made.value("session_id").toString();
        if (!error.isEmpty() || runtime.isEmpty()) {
            emit notice(Diagnostics::failed(tr("Couldn't start a new chat. %1").arg(error.value("message").toString())));
            m_storedId = m_botChatId;
            resumeChat(m_botChatId, ++m_openGeneration);
            return;
        }
        m_sessionId = runtime;
        m_storedId = made.value("stored_session_id").toString(runtime);
        m_sessionModel.setCurrent(m_storedId);
        rememberChat();
        applyInfo(made.value("info").toObject());
        // Nothing has been said yet, so there's no history to read.
        m_historyRead = true;
        emit chatChanged();
        emit readyChanged();
    });
    emit chatChanged();
    return true;
}

void Backend::setShowArchived(bool show) {
    if (show == m_showArchived)
        return;
    m_showArchived = show;
    showSessions();
    emit sessionsChanged();
    if (show)
        loadArchived();
}

void Backend::setGroupByProject(bool group) {
    if (group == groupByProject())
        return;
    setChatsGroup(group ? QStringLiteral("project") : QStringLiteral("date"));
}

void Backend::setChatsGroup(const QString &group) {
    if (group == m_chatsGroup || !QStringList{"date", "bot", "project", "status", "flat"}.contains(group))
        return;
    m_chatsGroup = group;
    if (group != u"project")
        m_expandedGroups.clear();
    if (!m_adoptingSessions)
        m_sync.changed(QStringLiteral("sessions"));
    writeSettings();
    showSessions();
    emit sessionsChanged();
}

void Backend::setSessionBotFilter(const QString &profile) {
    if (profile == m_sessionBotFilter)
        return;
    if (!profile.isEmpty()) {
        const BotModel::Bot *bot = m_botModel.find(profile);
        if (!bot || bot->hidden())
            return;
    }
    m_sessionBotFilter = profile;
    paintSessions();
    emit sessionsChanged();
}

void Backend::showMoreInGroup(const QString &group) {
    if (group.isEmpty() || !groupByProject() || !m_projects.selected().isEmpty() || !m_sessionQuery.isEmpty())
        return;
    if (m_expandedGroups.contains(group))
        return;
    m_expandedGroups.insert(group);
    paintSessions();
}

void Backend::showLessInGroup(const QString &group) {
    if (m_expandedGroups.remove(group))
        paintSessions();
}

void Backend::loadArchived() {
    if (m_client.status() != GatewayClient::Status::Connected)
        return;
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("200"));
    query.addQueryItem(QStringLiteral("offset"), QStringLiteral("0"));
    query.addQueryItem(QStringLiteral("min_messages"), QStringLiteral("0"));
    query.addQueryItem(QStringLiteral("archived"), QStringLiteral("only"));
    query.addQueryItem(QStringLiteral("order"), QStringLiteral("recent"));
    query.addQueryItem(QStringLiteral("profile"), QStringLiteral("all"));
    const QString gateway = m_config.name;
    m_client.get(QStringLiteral("/api/profiles/sessions"), query, [this, gateway](int status, const QByteArray &body) {
        if (gateway != m_config.name || status != 200)
            return;
        m_archivedRows.clear();
        for (const QJsonValue &value : QJsonDocument::fromJson(body).object().value("sessions").toArray()) {
            Sessions::Row row = Sessions::fromJson(value.toObject());
            if (row.id.isEmpty() || row.hidden || Sessions::isHiddenHit(row))
                continue;
            row.archived = true;
            m_archivedRows.append(row);
        }
        showSessions();
    });
}

bool Backend::editRow(const QString &profile, const QString &id, const std::function<void(Sessions::Row &)> &change) {
    bool found = false;
    for (QList<Sessions::Row> *list : {&m_sessionRows, &m_archivedRows})
        for (Sessions::Row &row : *list)
            if (row.id == id && row.profile == profile) {
                change(row);
                found = true;
            }
    return found;
}

void Backend::sessionWrite(const QByteArray &method, const QString &profile, const QString &id, const QJsonObject &fields,
                           std::function<void(bool, const QString &)> done, bool again) {
    const QString path = QStringLiteral("/api/sessions/%1").arg(QString::fromUtf8(QUrl::toPercentEncoding(id)));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), profile);
    const auto send = [this, method, profile, id, fields, done, again, path, query](const QJsonObject &identity) {
        QUrlQuery sent = query;
        QJsonObject body = fields;
        if (method == "PATCH") {
            body.insert("profile", profile);
            for (auto it = identity.begin(); it != identity.end(); ++it)
                body.insert(it.key(), it.value());
        } else {
            for (auto it = identity.begin(); it != identity.end(); ++it)
                sent.addQueryItem(it.key(), it.value().isString() ? it.value().toString() : QString::number(it.value().toInteger()));
            body = {};
        }
        m_client.send(method, path, sent, body, [this, method, profile, id, fields, done, again](int status, const QByteArray &answer) {
            const QString detail = QJsonDocument::fromJson(answer).object().value("detail").toString();
            if (status == 200 || (method == "DELETE" && status == 404)) {
                done(true, {});
                return;
            }
            if (status == 409 && !again && (detail == QLatin1String("revision_conflict") || detail == QLatin1String("stale_generation"))) {
                sessionWrite(method, profile, id, fields, done, true); // someone changed it meanwhile: read again
                return;
            }
            done(false, detail == QLatin1String("permission_denied") ? tr("Another sign-in made this chat, so only it can change it.")
                      : !detail.isEmpty() ? detail
                      : status == 0 ? tr("Your gateway didn't answer.") : tr("The gateway answered %1.").arg(status));
        });
    };
    m_client.get(path + QStringLiteral("/mutation-snapshot"), query,
                 [this, method, profile, id, fields, done, again, send](int status, const QByteArray &body) {
        const QJsonObject snapshot = QJsonDocument::fromJson(body).object();
        // No fence here (an older Hermes), or a page that isn't one: the write goes as it always did.
        if (status != 200 || !snapshot.value("exists").isBool() || !snapshot.value("runtime_revision").isDouble()) {
            send({});
            return;
        }
        if (!snapshot.value("exists").toBool()) {
            if (method == "DELETE")
                done(true, {});
            else
                done(false, tr("Your gateway no longer has this chat."));
            return;
        }
        QJsonObject identity{{"request_id", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                             {"expected_revision", snapshot.value("runtime_revision").toInteger()}};
        if (snapshot.value("runtime_generation").isDouble())
            identity.insert("expected_generation", snapshot.value("runtime_generation").toInteger());
        send(identity);
    });
}

void Backend::setSessionPinned(const QString &profile, const QString &id, bool pinned) {
    const QString key = m_projects.selected();
    // Pins Stay in Project: pinning on this page pins it here only, with no write to the gateway.
    if (pinned && !key.isEmpty() && m_projects.pinsLocal(key)) {
        m_projects.setProjectPinned(key, profile, id, true);
        return;
    }
    // Unpinning on a project's page takes off its project pin, and a pin everywhere too when it has one.
    bool projectPinned = false;
    if (!pinned && !key.isEmpty()) {
        projectPinned = m_projects.isProjectPinned(key, profile, id);
        if (projectPinned)
            m_projects.setProjectPinned(key, profile, id, false);
    }
    bool hasGlobal = false;
    for (const Sessions::Row &row : std::as_const(m_sessionRows) + m_archivedRows)
        if (row.profile == profile && row.id == id)
            hasGlobal = row.pinned;
    if (hasGlobal != pinned) {
        if (!editRow(profile, id, [pinned](Sessions::Row &row) { row.pinned = pinned; }))
            return;
        showSessions();
        sessionWrite("PATCH", profile, id, {{"pinned", pinned}},
                     [this, profile, id, pinned, key, projectPinned](bool ok, const QString &error) {
            if (ok)
                return;
            editRow(profile, id, [pinned](Sessions::Row &row) { row.pinned = !pinned; });
            if (projectPinned)
                m_projects.setProjectPinned(key, profile, id, true);
            showSessions();
            emit notice((pinned ? tr("Couldn't pin the chat. %1") : tr("Couldn't unpin the chat. %1")).arg(error));
        });
    } else if (projectPinned) {
        showSessions();
    }
}

void Backend::setSessionUnread(const QString &profile, const QString &id, bool unread) {
    if (!editRow(profile, id, [unread](Sessions::Row &row) { row.unread = unread; }))
        return;
    showSessions();
    sessionWrite("PATCH", profile, id, {{"unread", unread}}, [this, profile, id, unread](bool ok, const QString &error) {
        if (ok)
            return;
        editRow(profile, id, [unread](Sessions::Row &row) { row.unread = !unread; });
        showSessions();
        emit notice(Diagnostics::failed(tr("Couldn't mark the chat. %1").arg(error)));
    });
}

void Backend::renameSession(const QString &profile, const QString &id, const QString &title) {
    const QString name = title.simplified();
    QString before;
    if (!editRow(profile, id, [&before, name](Sessions::Row &row) {
            before = row.title;
            row.title = name;
        }))
        return;
    if (name == before.simplified())
        return;
    showSessions();
    const auto named = [this, profile, id](const QString &shown) {
        if (id != m_storedId)
            return;
        for (const Sessions::Row &row : std::as_const(m_sessionRows) + m_archivedRows)
            if (row.id == id && row.profile == profile)
                m_chatTitle = Sessions::titleOf(row);
        if (m_chatTitle.isEmpty())
            m_chatTitle = shown;
        emit chatChanged();
    };
    named(name);
    sessionWrite("PATCH", profile, id, {{"title", name}}, [this, profile, id, before, named](bool ok, const QString &error) {
        if (ok)
            return;
        editRow(profile, id, [before](Sessions::Row &row) { row.title = before; });
        showSessions();
        named(before);
        emit notice(Diagnostics::failed(tr("Couldn't rename the chat. %1").arg(error)));
    });
}

void Backend::setSessionArchived(const QString &profile, const QString &id, bool archived) {
    // Moved between the lists at once; back where it was if the gateway says no.
    QList<Sessions::Row> &from = archived ? m_sessionRows : m_archivedRows;
    QList<Sessions::Row> &to = archived ? m_archivedRows : m_sessionRows;
    const auto at = std::find_if(from.begin(), from.end(), [&](const Sessions::Row &row) { return row.id == id && row.profile == profile; });
    if (at == from.end())
        return;
    Sessions::Row row = *at;
    from.erase(at);
    row.archived = archived;
    to.append(row);
    showSessions();
    sessionWrite("PATCH", profile, id, {{"archived", archived}}, [this, profile, id, archived](bool ok, const QString &error) {
        if (ok) {
            if (archived && m_showArchived)
                loadArchived();
            return;
        }
        QList<Sessions::Row> &back = archived ? m_archivedRows : m_sessionRows;
        QList<Sessions::Row> &home = archived ? m_sessionRows : m_archivedRows;
        const auto moved = std::find_if(back.begin(), back.end(), [&](const Sessions::Row &r) { return r.id == id && r.profile == profile; });
        if (moved != back.end()) {
            Sessions::Row restored = *moved;
            back.erase(moved);
            restored.archived = !archived;
            home.append(restored);
        }
        showSessions();
        emit notice((archived ? tr("Couldn't archive the chat. %1") : tr("Couldn't unarchive the chat. %1")).arg(error));
    });
}

void Backend::deleteSession(const QString &profile, const QString &id) {
    if (id.isEmpty() || id == m_botChatId)
        return;
    QList<Sessions::Row> removed;
    for (QList<Sessions::Row> *list : {&m_sessionRows, &m_archivedRows})
        for (auto it = list->begin(); it != list->end();) {
            if (it->id == id && it->profile == profile) {
                removed.append(*it);
                it = list->erase(it);
            } else {
                ++it;
            }
        }
    showSessions();
    if (id == m_storedId)
        openBotChat();
    sessionWrite("DELETE", profile, id, {}, [this, id, removed](bool ok, const QString &error) {
        if (ok) {
            if (!m_cachePath.isEmpty())
                QFile::remove(cacheFile(m_cachePath, m_config.name, id));
            return;
        }
        for (const Sessions::Row &row : removed)
            (row.archived ? m_archivedRows : m_sessionRows).append(row);
        showSessions();
        emit notice(Diagnostics::failed(tr("Couldn't delete the chat. %1").arg(error)));
    });
}

bool Backend::canBranch(int key) const {
    const int row = m_messages.rowOfKey(key);
    if (row < 0 || m_busy || !ready())
        return false;
    const MessageModel::Message &message = m_messages.at(row);
    return (message.kind == QLatin1String("user") || message.kind == QLatin1String("assistant")) && !message.text.trimmed().isEmpty();
}

bool Backend::branchFrom(int key) {
    if (!canBranch(key))
        return false;
    const auto words = [](const QString &kind, const QString &text) {
        return (kind == QLatin1String("user") || kind == QLatin1String("assistant")) && !text.trimmed().isEmpty();
    };
    const QString profile = m_profile;
    const QString parentTitle = chatTitle();
    const QString session = m_sessionId;
    // The gateway counts the chat's words, yours and the bot's, from the start through this one.
    const auto branch = [this, profile, parentTitle, session](int count) {
        m_client.call(QStringLiteral("session.branch"), QJsonObject{{"session_id", session}, {"count", count}, {"profile", profile}},
                      [this, profile, parentTitle](const QJsonValue &result, const QJsonObject &error) {
            const QJsonObject made = result.toObject();
            const QString stored = made.value("stored_session_id").toString(made.value("session_id").toString());
            if (!error.isEmpty() || stored.isEmpty()) {
                const int code = error.value("code").toInt();
                emit notice(Diagnostics::failed(tr("Couldn't branch the chat. %1").arg(code == -32601 ? tr("Your gateway can't branch chats.")
                                                                                   : error.value("message").toString())));
                return;
            }
            openChat(profile, stored);
            if (m_chatTitle.isEmpty()) {
                m_chatTitle = parentTitle.isEmpty() ? tr("Branch") : tr("%1 (branch)").arg(parentTitle);
                emit chatChanged();
            }
            loadSessions();
        });
    };
    const int row = m_messages.rowOfKey(key);
    if (!m_hasOlder) {
        int count = 0;
        for (int at = 0; at <= row; ++at)
            if (words(m_messages.at(at).kind, m_messages.at(at).text))
                ++count;
        branch(count);
        return true;
    }
    // Older messages aren't on screen, so they're counted from the whole stored chat, up to this one's row.
    const qint64 rowId = m_messages.at(row).rowId;
    if (rowId <= 0) {
        emit notice(Diagnostics::failed(tr("Couldn't branch the chat. %1").arg(tr("This message isn't saved yet."))));
        return false;
    }
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("profile"), profile);
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("500"));
    query.addQueryItem(QStringLiteral("offset"), QStringLiteral("0"));
    query.addQueryItem(QStringLiteral("include_compacted"), QStringLiteral("true"));
    m_client.get(QStringLiteral("/api/sessions/%1/messages").arg(QString::fromUtf8(QUrl::toPercentEncoding(m_storedId))), query,
                 [this, rowId, branch, words](int status, const QByteArray &body) {
        int count = 0;
        bool found = false;
        if (status == 200)
            for (const Transcript::Entry &entry : Transcript::fromRows(QJsonDocument::fromJson(body).object().value("messages").toArray())) {
                if (words(entry.kind, entry.text))
                    ++count;
                if (entry.rowId == rowId) {
                    found = true;
                    break;
                }
            }
        if (!found) {
            emit notice(Diagnostics::failed(tr("Couldn't branch the chat. %1").arg(tr("This message isn't saved yet."))));
            return;
        }
        branch(count);
    });
    return true;
}

// ---- Bots (HQ's spec 02 §6 to §8)

void Backend::showBots() {
    if (!m_sessionBotFilter.isEmpty()) {
        const BotModel::Bot *picked = m_botModel.find(m_sessionBotFilter);
        if (!picked || picked->hidden()) {
            m_sessionBotFilter.clear();
            paintSessions();
            emit sessionsChanged();
        }
    }
    m_botModel.setCurrent(onBotChat() ? m_profile : QString(), m_busy);
    updatePresenceText();
}

QString Backend::presenceOwner(const QString &runtimeId) const {
    if (runtimeId.isEmpty())
        return {};
    if (!m_sessionId.isEmpty() && runtimeId == m_sessionId && !m_profile.isEmpty())
        return m_profile;
    for (const Threads::Thread &thread : m_threads)
        if (!thread.runtimeId.isEmpty() && thread.runtimeId == runtimeId && !thread.profile.isEmpty())
            return thread.profile;
    return {};
}

void Backend::applyPresence() {
    QHash<QString, QString> lines;
    QSet<QString> browsers;
    for (const BotModel::Bot &bot : m_botModel.bots()) {
        const QString browser = m_presence.browserLine(bot.profile);
        if (!browser.isEmpty()) {
            lines.insert(bot.profile, browser);
            browsers.insert(bot.profile);
        } else if (m_presence.usingComputer(bot.profile)) {
            lines.insert(bot.profile, tr("Using its computer"));
        }
    }
    m_presenceLines = lines;
    m_botModel.setPresence(lines, browsers);
    updatePresenceText();
    m_barTimer.start();
}

void Backend::updatePresenceText() {
    const QString text = m_presenceLines.value(m_profile);
    if (text == m_presenceText)
        return;
    m_presenceText = text;
    emit presenceChanged();
}

QString Backend::botHead() const {
    const BotModel::Bot *bot = const_cast<BotModel &>(m_botModel).find(m_profile);
    return Heads::source(bot ? bot->head : Heads::defaultHead(m_profile), m_busy ? QStringLiteral("thinking") : QStringLiteral("idle"));
}

bool Backend::openBot(const QString &profile) {
    const BotModel::Bot *bot = m_botModel.find(profile);
    if (!bot || m_client.status() != GatewayClient::Status::Connected)
        return false;
    m_browserWatch.close();
    m_screen.close();
    m_groups.close();
    m_jobs.hide();
    m_briefs.hide();
    m_gbrain.hide();
    m_kanban.hide();
    m_tasks.hide();
    m_tiles.hide();
    m_artifacts.hide();
    m_capabilities.hide();
    m_settings.hide();
    if (!bot->chatId.isEmpty())
        return openChat(profile, bot->chatId);
    // No chat of its own yet: HQ makes one, hidden from Sessions and named "Bot Chat" (spec 02 §8.2).
    saveCache();
    leaveChat();
    m_profile = profile;
    m_botChatId.clear();
    m_botName = bot->name;
    emit botChanged();
    m_sessionModel.setCurrent({});
    const int generation = ++m_openGeneration;
    m_client.call(QStringLiteral("session.create"),
                  QJsonObject{{"profile", profile}, {"title", "Bot Chat"}, {"hidden", true}, {"follow_profile_config", true},
                              {"source", "desktop"}},
                  [this, generation, profile](const QJsonValue &result, const QJsonObject &error) {
        if (generation != m_openGeneration)
            return;
        const QJsonObject made = result.toObject();
        if (!error.isEmpty() || made.value("session_id").toString().isEmpty()) {
            emit notice(Diagnostics::failed(tr("Couldn't open %1's chat. %2").arg(m_botNames.value(profile, profile), error.value("message").toString())));
            return;
        }
        m_sessionId = made.value("session_id").toString();
        m_storedId = made.value("stored_session_id").toString(m_sessionId);
        m_botChatId = m_storedId;
        // Kept, so the next open finds it without asking.
        QList<BotModel::Bot> bots = m_botModel.bots();
        for (BotModel::Bot &each : bots)
            if (each.profile == profile)
                each.chatId = m_storedId;
        m_botModel.set(bots);
        applyInfo(made.value("info").toObject());
        m_historyRead = true;
        emit chatChanged();
        emit readyChanged();
        showBots();
    });
    emit chatChanged();
    return true;
}

void Backend::writeBotMeta(const QString &profile, const QJsonObject &patch, const QString &failed) {
    const BotModel::Bot *bot = m_botModel.find(profile);
    if (!bot || m_client.status() != GatewayClient::Status::Connected)
        return;
    const QJsonObject before = bot->meta;
    QJsonObject merged = before;
    for (auto it = patch.begin(); it != patch.end(); ++it)
        merged.insert(it.key(), it.value());
    merged.remove("image"); // a photo travels as an asset, never in the meta
    merged.remove("chat");  // a dead pointer HQ drops
    const auto apply = [this, profile](const QJsonObject &meta) {
        QList<BotModel::Bot> bots = m_botModel.bots();
        for (BotModel::Bot &each : bots)
            if (each.profile == profile)
                each.meta = meta;
        m_botModel.set(bots);
        showBots();
    };
    apply(merged);
    m_client.call(QStringLiteral("profiles.configure"),
                  QJsonObject{{"name", profile}, {"ui_meta", QJsonObject{{"hermes-bots", merged}}}},
                  [this, apply, before, failed](const QJsonValue &, const QJsonObject &error) {
        if (error.isEmpty())
            return;
        apply(before);
        emit notice(QStringLiteral("%1 %2").arg(failed, error.value("message").toString()).trimmed());
    });
}

void Backend::saveFace(const QString &profile, const QVariantMap &face, bool reset) {
    // HQ 2's Edit Face (v2/electron/profiles.ts editParams): the head as HQ stores it, the bot's colour from it,
    // drawn as a shape, with the face's revision as it was read, so a face changed meanwhile elsewhere isn't written
    // over. The bot's other details go whole, as every other write of them does.
    const BotModel::Bot *bot = m_botModel.find(profile);
    if (!bot || m_client.status() != GatewayClient::Status::Connected)
        return;
    const Heads::Head head = reset ? Heads::defaultHead(profile) : Faces::fromMap(face);
    QJsonObject meta = bot->meta;
    meta.insert("custom", true);
    meta.insert("color", Heads::headInk(head));
    meta.insert("imageKind", QStringLiteral("shape"));
    if (reset)
        meta.remove("shape");
    meta.remove("image");
    meta.remove("chat");
    const QJsonObject uiMeta{{"hermes-bots", meta}, {"dispatch-head", reset ? QJsonValue() : QJsonValue(Heads::storedHead(head))}};
    const QJsonObject params{{"name", profile}, {"ui_meta", uiMeta},
                             {"ui_meta_expected_revisions", QJsonObject{{"dispatch-head", bot->headRevision}}}};
    const BotModel::Bot before = *bot;
    const auto apply = [this, profile](const BotModel::Bot &value) {
        QList<BotModel::Bot> bots = m_botModel.bots();
        for (BotModel::Bot &each : bots)
            if (each.profile == profile) {
                each.head = value.head;
                each.meta = value.meta;
                each.savedHead = value.savedHead;
            }
        m_botModel.set(bots);
        showBots();
        emit botChanged();
    };
    BotModel::Bot after = before;
    after.head = head;
    after.meta = meta;
    after.savedHead = !reset;
    apply(after);
    m_botWriting = true;
    emit botWritingChanged();
    m_client.call(QStringLiteral("profiles.configure"), params, [this, apply, before, profile](const QJsonValue &result, const QJsonObject &error) {
        m_botWriting = false;
        emit botWritingChanged();
        const QJsonObject applied = result.toObject().value("applied").toObject();
        if (error.isEmpty() && !(applied.value("ui_meta").isBool() && !applied.value("ui_meta").toBool())) {
            emit botSaved(profile);
            refreshBots(); // read again for the revision the gateway gave it
            return;
        }
        apply(before);
        refreshBots(); // the face another device saved, at its revision
        emit botWriteFailed(tr("Couldn’t Save the Face"),
                            error.isEmpty() ? tr("Hermes didn’t keep the new face.") : error.value("message").toString());
    });
}

QVariantMap Backend::botFace(const QString &profile) const {
    const BotModel::Bot *bot = m_botModel.find(profile);
    QVariantMap out = Faces::toMap(bot ? bot->head : Heads::defaultHead(profile));
    out.insert("saved", bot && bot->savedHead);
    return out;
}

QVariantMap Backend::botDetails(const QString &profile) const {
    const BotModel::Bot *bot = m_botModel.find(profile);
    if (!bot)
        return {};
    return {{"profile", profile}, {"name", bot->name}, {"title", bot->meta.value("title").toString()},
            {"description", m_botDescriptions.value(profile)}};
}

void Backend::setCachePath(const QString &path) {
    m_cachePath = path;
    // The errors and stability counts kept across launches sit beside the transcripts (HQ's spec 3x-diagnostics §3).
    if (!path.isEmpty()) {
        Diagnostics::Log::instance().setStore(QDir::cleanPath(path + QStringLiteral("/../diagnostics/errors.json")),
                                              QCoreApplication::applicationVersion());
        Diagnostics::Stability::instance().setStore(QDir::cleanPath(path + QStringLiteral("/../diagnostics/stability.json")),
                                                    QCoreApplication::applicationVersion());
    }
}

QList<Diagnostics::Section> Backend::diagnosticsSections() const {
    using Diagnostics::Row;
    QList<Diagnostics::Section> sections;
    const QString unknown = tr("Unknown");
    const QString desktop = qEnvironmentVariable("XDG_CURRENT_DESKTOP");
    const QString version = QCoreApplication::applicationVersion();
    sections.append({tr("App"),
                     {Row{tr("Version"), version.isEmpty() ? unknown : version, {}},
                      Row{QStringLiteral("Qt"), QString::fromLatin1(qVersion()), {}},
                      Row{tr("Display"), QGuiApplication::platformName(), QStringLiteral("platform")},
                      Row{tr("Desktop"), desktop.isEmpty() ? unknown : desktop, {}}},
                     {}, {}, {}});

    QString host = m_config.url.host();
    if (m_config.url.port() > 0)
        host += QLatin1Char(':') + QString::number(m_config.url.port());
    QString state;
    switch (m_client.status()) {
    case GatewayClient::Status::Connected: state = tr("Connected"); break;
    case GatewayClient::Status::Connecting: state = tr("Connecting…"); break;
    case GatewayClient::Status::SigningIn: state = tr("Signing in…"); break;
    case GatewayClient::Status::SignInFailed: state = tr("Sign-in failed"); break;
    default: state = m_client.reason().isEmpty() ? tr("Offline") : tr("Offline (%1)").arg(m_client.reason()); break;
    }
    Diagnostics::Section gateway{tr("Gateway"),
                                 {Row{tr("Name"), m_config.name.isEmpty() ? unknown : m_config.name, {}},
                                  Row{tr("Address"), host.isEmpty() ? unknown : host, {}},
                                  Row{QStringLiteral("Hermes"), m_hermesVersion.isEmpty() ? unknown : m_hermesVersion, QStringLiteral("version")},
                                  Row{tr("State"), state, {}},
                                  Row{tr("Connection attempts"), QString::number(m_connections.attempts()), QStringLiteral("attempts")},
                                  Row{tr("Reconnects since launch"), QString::number(m_connections.reconnects()), QStringLiteral("reconnects")},
                                  Row{tr("Saved gateways"), QString::number(m_saved.size()), QStringLiteral("gateways")}},
                                 tr("Recent reconnects"), {}, tr("None since launch.")};
    for (const auto &outcome : m_connections.recent())
        gateway.list.append(Row{QLocale().toString(outcome.at.time(), QLocale::LongFormat), outcome.text,
                                outcome.at.toUTC().toString(Qt::ISODateWithMs)});
    sections.append(gateway);

    Diagnostics::Section startup{tr("Startup"), {}, {}, {}, {}};
    const auto ms = [](qint64 value) { return tr("%1 ms").arg(value); };
    if (m_diagnostics.readyAt() >= 0)
        startup.rows.append(Row{tr("Window ready"), ms(m_diagnostics.readyAt()), QStringLiteral("app.ready")});
    if (m_connections.firstConnectedAt() >= 0)
        startup.rows.append(Row{tr("First connection"), ms(m_connections.firstConnectedAt()), QStringLiteral("gateway.connected")});
    if (m_connections.firstConnectMs() >= 0)
        startup.rows.append(Row{tr("Sign-in and connection"), ms(m_connections.firstConnectMs()), QStringLiteral("gateway.connect")});
    if (startup.rows.isEmpty())
        startup.rows.append(Row{tr("Startup"), tr("Not recorded"), {}});
    sections.append(startup);

    // Stability, this build (HQ's spec 3x-diagnostics §2.4): what Lookout caught itself.
    const Diagnostics::Stability &stabilityCounts = Diagnostics::Stability::instance();
    const auto counted = [&](const QString &name, const QDateTime &last) {
        const int n = stabilityCounts.count(name);
        QString value = QString::number(n);
        if (n > 0 && last.isValid())
            value += QStringLiteral(" · ") + tr("last %1").arg(QLocale().toString(last.toLocalTime(), QLocale::ShortFormat));
        return value;
    };
    Diagnostics::Section stability{tr("Stability, this build"), {}, {}, {}, {}};
    stability.rows.append(Row{tr("Crashes caught by Lookout"),
                              counted(QStringLiteral("caughtCrashes"), stabilityCounts.lastAt(QStringLiteral("caughtCrashes"))),
                              QStringLiteral("caughtCrashes")});
    if (stabilityCounts.count(QStringLiteral("mainHangs")) > 0)
        stability.rows.append(Row{tr("Lookout stopped responding"),
                                  counted(QStringLiteral("mainHangs"), stabilityCounts.lastAt(QStringLiteral("mainHangs"))),
                                  QStringLiteral("mainHangs")});
    if (stabilityCounts.longestSeconds() > 0)
        stability.rows.append(Row{tr("Longest unresponsive stretch"),
                                  tr("%1 s").arg(QString::number(stabilityCounts.longestSeconds(), 'f', 1)),
                                  QStringLiteral("mainHangLongestSeconds")});
    sections.append(stability);
    return sections;
}

void Backend::loadVersion() {
    if (m_client.status() != GatewayClient::Status::Connected)
        return;
    m_client.get(QStringLiteral("/api/status"), {}, [this](int status, const QByteArray &body) {
        if (status != 200)
            return;
        QString version = QJsonDocument::fromJson(body).object().value("version").toString().trimmed();
        if (version.startsWith(QLatin1Char('v')))
            version.remove(0, 1);
        const qsizetype cut = version.indexOf(QRegularExpression(QStringLiteral("[+-]")));
        if (cut > 0)
            version.truncate(cut);
        if (version != m_hermesVersion) {
            m_hermesVersion = version;
            emit versionChanged();
        }
    });
}

void Backend::editBot(const QString &profile, const QString &title, const QString &description) {
    const BotModel::Bot *bot = m_botModel.find(profile);
    if (!bot || m_botWriting || m_client.status() != GatewayClient::Status::Connected)
        return;
    const QString newTitle = title.trimmed();
    const QString newDescription = description.trimmed();
    const bool titleChanged = newTitle != bot->meta.value("title").toString().trimmed();
    const bool descriptionChanged = newDescription != m_botDescriptions.value(profile).trimmed();
    if (!titleChanged && !descriptionChanged) {
        emit botSaved(profile);
        return;
    }
    // One profiles.configure with what changed (spec 1x-settings §6.3): the whole merged meta when the title did.
    QJsonObject params{{"name", profile}};
    QJsonObject merged = bot->meta;
    if (titleChanged) {
        if (newTitle.isEmpty())
            merged.remove("title");
        else
            merged.insert("title", newTitle);
        merged.remove("image");
        merged.remove("chat");
        params.insert("ui_meta", QJsonObject{{"hermes-bots", merged}});
    }
    if (descriptionChanged)
        params.insert("description", newDescription);
    m_botWriting = true;
    emit botWritingChanged();
    m_client.call(QStringLiteral("profiles.configure"), params,
                  [this, profile, merged, titleChanged, descriptionChanged, newDescription](const QJsonValue &result, const QJsonObject &error) {
        m_botWriting = false;
        emit botWritingChanged();
        const QJsonObject applied = result.toObject().value("applied").toObject();
        if (!error.isEmpty()) {
            emit botWriteFailed(tr("Couldn’t Save Changes"), error.value("message").toString());
            return;
        }
        QString failed;
        // Hermes says true for each part it wrote; only an explicit false is a part it didn't.
        const auto refused = [&applied](const char *part) { return applied.value(part).isBool() && !applied.value(part).toBool(); };
        if (titleChanged && refused("ui_meta"))
            failed = tr("Couldn’t Save Changes");
        if (descriptionChanged && refused("description"))
            failed = failed.isEmpty() ? tr("Couldn’t Save the Description") : failed;
        if (titleChanged && !refused("ui_meta")) {
            QList<BotModel::Bot> bots = m_botModel.bots();
            for (BotModel::Bot &each : bots)
                if (each.profile == profile) {
                    each.meta = merged;
                    const QString shown = merged.value("title").toString().trimmed();
                    if (!shown.isEmpty())
                        each.name = shown;
                    m_botNames.insert(profile, each.name);
                    if (profile == m_profile) {
                        m_botName = each.name;
                        emit botChanged();
                    }
                }
            m_botModel.set(bots);
            showBots();
        }
        if (descriptionChanged && !refused("description"))
            m_botDescriptions.insert(profile, newDescription);
        if (!failed.isEmpty()) {
            emit botWriteFailed(failed, QString());
            return;
        }
        emit botSaved(profile);
    });
}

QVariantMap Backend::newBotCheck(const QString &name, const QString &title) const {
    const QString slug = BotNames::slug(name);
    const QString kept = BotNames::title(name, title);
    return {{"slug", slug}, {"valid", BotNames::valid(slug)}, {"taken", m_botModel.find(slug) != nullptr},
            {"name", BotNames::displayName(slug, kept)}};
}

void Backend::createBot(const QString &name, const QString &title, const QString &description) {
    const QString slug = BotNames::slug(name);
    if (!BotNames::valid(slug) || m_botModel.find(slug) || m_botWriting || m_client.status() != GatewayClient::Status::Connected)
        return;
    const QString kept = BotNames::title(name, title);
    const QString about = description.trimmed();
    const QString shown = BotNames::displayName(slug, kept);
    m_botWriting = true;
    emit botWritingChanged();
    // Spec 1x-settings §8.2: the profile, cloned from the default with its sign-ins and skills, and its SOUL.md.
    QStringList described;
    if (!kept.isEmpty())
        described << kept;
    if (!about.isEmpty())
        described << about;
    m_client.call(QStringLiteral("profiles.create"),
                  QJsonObject{{"name", slug}, {"description", described.join(QStringLiteral(" — "))}, {"clone_from", "default"},
                              {"no_skills", false}, {"share_auth", true}, {"soul", BotNames::soul(slug, kept, about)}},
                  [this, slug, kept, shown, about](const QJsonValue &, const QJsonObject &error) {
        if (!error.isEmpty()) {
            m_botWriting = false;
            emit botWritingChanged();
            emit botWriteFailed(tr("Couldn’t Create %1").arg(shown), error.value("message").toString());
            return;
        }
        QJsonObject meta{{"shape", "blobatar"}, {"imageKind", "shape"}, {"created", QDateTime::currentMSecsSinceEpoch()}};
        if (!kept.isEmpty())
            meta.insert("title", kept);
        // Its meta is best-effort: a failure here doesn't undo the bot.
        m_client.call(QStringLiteral("profiles.configure"), QJsonObject{{"name", slug}, {"ui_meta", QJsonObject{{"hermes-bots", meta}}}});
        // In the list at once; the next roster read replaces the row.
        BotModel::Bot bot;
        bot.profile = slug;
        bot.name = shown;
        bot.meta = meta;
        QList<BotModel::Bot> bots = m_botModel.bots();
        bots.append(bot);
        m_botModel.set(bots);
        m_botNames.insert(slug, shown);
        m_botDescriptions.insert(slug, about);
        showBots();
        // It says hello only when a model is ready for it.
        m_client.call(QStringLiteral("setup.runtime_check"), QJsonObject{{"profile", slug}},
                      [this, slug, shown](const QJsonValue &result, const QJsonObject &) {
            m_botWriting = false;
            emit botWritingChanged();
            const bool noModel = result.toObject().contains("ok") && !result.toObject().value("ok").toBool();
            m_settings.hide();
            if (!noModel)
                m_introFor = slug;
            openBot(slug);
            if (noModel)
                emit notice(tr("%1 is made. No model provider is ready for it yet, so it skipped its introduction. Pick a "
                               "provider and model for it in Hermes on your computer.").arg(shown));
            emit botSaved(slug);
        });
    });
}

void Backend::setBotPinned(const QString &profile, bool pinned) {
    const BotModel::Bot *bot = m_botModel.find(profile);
    if (!bot || bot->pinned() == pinned)
        return;
    const QString name = bot->name;
    QJsonObject patch{{"pinned", pinned}};
    if (pinned) {
        // Filed under Pinned, remembering where it came from (HQ's pinPatch, spec 02 §7.4).
        patch.insert("sectionId", BotModel::PinnedSection);
        patch.insert("sectionName", QStringLiteral("Pinned"));
        const bool filed = !bot->sectionId().isEmpty() && bot->sectionId() != BotModel::PinnedSection;
        patch.insert("pinnedFrom", filed ? QJsonValue(QJsonObject{{"id", bot->sectionId()}, {"name", bot->sectionName()}}) : QJsonValue());
    } else {
        // Back home.
        const QJsonObject home = bot->meta.value("pinnedFrom").toObject();
        patch.insert("sectionId", home.isEmpty() ? QJsonValue() : home.value("id"));
        patch.insert("sectionName", home.isEmpty() ? QJsonValue() : home.value("name"));
        patch.insert("pinnedFrom", false);
    }
    writeBotMeta(profile, patch, (pinned ? tr("Couldn't pin %1.") : tr("Couldn't unpin %1.")).arg(name));
}

void Backend::setBotHidden(const QString &profile, bool hidden) {
    const BotModel::Bot *bot = m_botModel.find(profile);
    if (!bot || bot->hidden() == hidden)
        return;
    writeBotMeta(profile, {{"hidden", hidden}}, (hidden ? tr("Couldn't hide %1.") : tr("Couldn't show %1.")).arg(bot->name));
}

// ---- Threads (HQ's spec 3x-threads)

void Backend::touchThreads() {
    ++m_threadsVersion;
    emit threadsChanged();
}

QString Backend::threadAnchor() const {
    const int row = m_messages.rowOfKey(m_threadAnchorKey);
    return row < 0 ? QString() : m_messages.at(row).text.simplified().left(120);
}

bool Backend::canThread(int key) const {
    const int row = m_messages.rowOfKey(key);
    if (row < 0 || !ready() || m_storedId.isEmpty())
        return false;
    // Never a thread inside a thread.
    if (std::any_of(m_threads.cbegin(), m_threads.cend(), [this](const Threads::Thread &t) { return t.storedId == m_storedId; }))
        return false;
    const MessageModel::Message &message = m_messages.at(row);
    return (message.kind == QLatin1String("user") || message.kind == QLatin1String("assistant")) && !message.streaming
           && !message.text.trimmed().isEmpty();
}

bool Backend::replyInThread(int key) {
    if (!canThread(key))
        return false;
    m_threadAnchorKey = key;
    touchThreads();
    return true;
}

void Backend::cancelThread() {
    if (m_threadAnchorKey == 0)
        return;
    m_threadAnchorKey = 0;
    touchThreads();
}

bool Backend::startThread(const QString &text, int anchorKey, std::function<void(bool)> done) {
    const int anchorRow = m_messages.rowOfKey(anchorKey);
    if (anchorRow < 0 || m_storedId.isEmpty() || m_client.status() != GatewayClient::Status::Connected) {
        if (done)
            done(false);
        return false;
    }
    QList<Threads::Row> chat;
    for (int row = 0; row <= anchorRow; ++row) {
        const MessageModel::Message &message = m_messages.at(row);
        if (!message.streaming)
            chat.append({message.kind, message.text});
    }
    Threads::Thread thread;
    thread.key = QUuid::createUuid().toString(QUuid::WithoutBraces);
    thread.profile = m_profile;
    thread.parentChat = m_storedId;
    thread.anchorKey = anchorKey;
    thread.anchorRowId = m_messages.at(anchorRow).rowId;
    thread.lastUser = text;
    thread.streaming = true;
    thread.count = 1;
    m_threads.append(thread);
    touchThreads();
    const QString key = thread.key;
    const auto failed = [this, key, done](const QString &why) {
        m_threads.erase(std::remove_if(m_threads.begin(), m_threads.end(), [&](const Threads::Thread &t) { return t.key == key; }),
                        m_threads.end());
        touchThreads();
        emit notice(Diagnostics::failed(tr("Couldn't start the thread. %1").arg(why)));
        if (done)
            done(false);
    };
    m_client.call(QStringLiteral("session.create"),
                  QJsonObject{{"profile", m_profile}, {"messages", Threads::seed(chat, m_busy, thread.anchorRowId)},
                              {"follow_profile_config", true}, {"source", "desktop"},
                              {"idempotency_key", key}},
                  [this, key, text, failed, done](const QJsonValue &result, const QJsonObject &error) {
        const QJsonObject made = result.toObject();
        const QString runtime = made.value("session_id").toString();
        if (!error.isEmpty() || runtime.isEmpty()) {
            failed(error.value("message").toString());
            return;
        }
        QString profile;
        for (Threads::Thread &each : m_threads)
            if (each.key == key) {
                each.runtimeId = runtime;
                each.storedId = made.value("stored_session_id").toString(runtime);
                profile = each.profile;
            }
        m_client.call(QStringLiteral("prompt.submit"),
                      QJsonObject{{"session_id", runtime}, {"text", text}, {"profile", profile},
                                  {"submission_id", QUuid::createUuid().toString(QUuid::WithoutBraces)}},
                      [this, failed, done](const QJsonValue &, const QJsonObject &refused) {
            if (!refused.isEmpty()) {
                failed(refused.value("message").toString());
                return;
            }
            saveCache();
            if (done)
                done(true);
        });
    });
    return true;
}

bool Backend::sendQueuedInThread(const QString &id) {
    const QueueModel::Item *item = m_queue.item(id);
    if (!item || !item->attachments.isEmpty() || !QueueModel::steerable(item->text) || !m_queue.editingId().isEmpty())
        return false;
    // Under your newest message, as HQ's composer anchor does.
    int anchor = 0;
    for (int row = m_messages.count() - 1; row >= 0 && anchor == 0; --row)
        if (m_messages.at(row).kind == QLatin1String("user") && !m_messages.at(row).text.trimmed().isEmpty())
            anchor = m_messages.at(row).key;
    if (anchor == 0)
        for (int row = m_messages.count() - 1; row >= 0 && anchor == 0; --row)
            if (!m_messages.at(row).streaming && !m_messages.at(row).text.trimmed().isEmpty())
                anchor = m_messages.at(row).key;
    const QString text = item->text;
    m_queue.setSendingId(id);
    // It stays queued until the thread's first message is taken; a failure leaves it there, paused.
    return startThread(text, anchor, [this, id](bool ok) {
        m_queue.setSendingId({});
        if (ok)
            m_queue.remove(id);
        else
            m_queue.setPaused(true);
        saveCache();
    });
}

QVariantList Backend::threadsAt(int key) const {
    const int row = m_messages.rowOfKey(key);
    if (row < 0)
        return {};
    const qint64 rowId = m_messages.at(row).rowId;
    QVariantList out;
    for (const Threads::Thread &thread : m_threads) {
        if (thread.parentChat != m_storedId || (thread.anchorKey != key && (rowId <= 0 || thread.anchorRowId != rowId)))
            continue;
        out.append(QVariantMap{{"key", thread.key}, {"name", Threads::name(thread)}, {"user", thread.lastUser}, {"reply", thread.reply},
                               {"streaming", thread.streaming}, {"folded", thread.movedOn && !thread.streaming},
                               {"count", thread.count}});
    }
    return out;
}

bool Backend::openThread(const QString &key) {
    for (const Threads::Thread &thread : std::as_const(m_threads))
        if (thread.key == key && !thread.storedId.isEmpty()) {
            const QString title = Threads::name(thread);
            const bool opened = openChat(thread.profile, thread.storedId);
            if (opened && m_chatTitle.isEmpty()) {
                m_chatTitle = title;
                emit chatChanged();
            }
            return opened;
        }
    return false;
}

bool Backend::threadEvent(const QString &type, const QString &sessionId, const QJsonObject &payload) {
    const auto it = std::find_if(m_threads.begin(), m_threads.end(), [&](const Threads::Thread &t) { return t.runtimeId == sessionId; });
    if (it == m_threads.end())
        return false;
    if (type == QLatin1String("message.start")) {
        it->streaming = true;
        it->reply.clear();
    } else if (type == QLatin1String("message.delta")) {
        it->reply += payload.value("text").toString();
    } else if (type == QLatin1String("message.complete")) {
        const QString text = payload.value("text").toString();
        if (!text.isEmpty())
            it->reply = text;
        it->streaming = false;
        ++it->count;
        saveCache();
    } else if (type == QLatin1String("error")) {
        it->streaming = false;
        it->reply = payload.value("message").toString();
    } else if (type == QLatin1String("session.info")) {
        const QString title = payload.value("title").toString();
        if (!title.isEmpty())
            it->title = title;
    } else {
        return true;
    }
    touchThreads();
    return true;
}

QList<Palette::Entry> Backend::paletteEntries() const {
    using Palette::Entry;
    QList<Entry> out;
    const bool connected = status() == QLatin1String("connected");
    // Go To: the places in the sidebar and the pages under Settings, with the web's words for them.
    out.append({"goto", "page", "jobs", {}, tr("Jobs"), {}, QStringLiteral("🕑"), {"cron", "schedule", "scheduled", "tasks"}});
    out.append({"goto", "page", "briefs", {}, tr("Briefs"), {}, QStringLiteral("📰"), {"cron", "digest", "scheduled", "updates"}});
    out.append({"goto", "page", "gbrain", {}, tr("GBrain"), {}, QStringLiteral("🧠"), {"brain", "knowledge", "facts", "memory", "notes"}});
    out.append({"goto", "page", "tiles", {}, tr("Tiles"), {}, QStringLiteral("▣"), {"pins", "pinned", "dashboard", "widgets"}});
    if (m_tasks.available())
        out.append({"goto", "page", "tasks", {}, tr("Tasks"), {}, QStringLiteral("✓"), {"todo", "to-do", "goals", "today", "reminders"}});
    if (m_kanban.available())
        out.append({"goto", "page", "kanban", {}, tr("Kanban"), {}, QStringLiteral("▦"), {"board", "tasks", "todo"}});
    out.append({"goto", "page", "artifacts", {}, tr("Artifacts"), {}, QStringLiteral("🗂"), {"files", "images", "links", "made"}});
    out.append({"goto", "page", "capabilities", {}, tr("Capabilities"), {}, QStringLiteral("🧩"), {"skills", "tools", "connectors", "plugins", "mcp"}});
    out.append({"goto", "page", "settings", {}, tr("Settings"), {}, QStringLiteral("⚙"), {"preferences", "gateway"}});
    const QString underSettings = tr("Settings");
    out.append({"goto", "settings", "status", {}, tr("Status & Maintenance"), underSettings, QStringLiteral("🩺"),
                {"command center", "system", "status", "maintenance", "logs", "doctor", "backup", "audit"}});
    out.append({"goto", "settings", "usage", {}, tr("Usage"), underSettings, QStringLiteral("📊"), {"tokens", "cost", "analytics"}});
    out.append({"goto", "settings", "spawn", {}, tr("Spawn Tree"), underSettings, QStringLiteral("🌳"), {"subagents", "delegation", "children"}});
    out.append({"goto", "settings", "profiles", {}, tr("Bot Profiles"), underSettings, QStringLiteral("👤"), {"soul", "instructions", "rename", "delete bot"}});
    out.append({"goto", "settings", "passwords", {}, tr("Passwords"), underSettings, QStringLiteral("🔒"), {"vault", "logins", "cards", "addresses", "password manager", "bitwarden"}});
    out.append({"goto", "settings", "subagents", {}, tr("Subagents"), underSettings, QStringLiteral("🧭"), {"delegation", "routes", "model routes", "profile routes"}});
    out.append({"goto", "settings", "providers", {}, tr("Providers"), underSettings, QStringLiteral("🔑"), {"api key", "models", "sign in", "openrouter", "anthropic"}});
    out.append({"goto", "settings", "webhooks", {}, tr("Webhooks"), underSettings, QStringLiteral("🪝"), {"hooks", "triggers"}});
    out.append({"goto", "settings", "messaging", {}, tr("Messaging"), underSettings, QStringLiteral("💬"),
                {"telegram", "slack", "discord", "whatsapp", "pairing", "platforms"}});
    out.append({"goto", "settings", "diagnostics", {}, tr("Diagnostics"), underSettings, QStringLiteral("🧾"), {"errors", "report", "debug"}});
    out.append({"goto", "settings", "device", {}, tr("Device Access"), underSettings, QStringLiteral("🖥"),
                {"music", "alarms", "timers", "photos", "drafts", "share"}});
    out.append({"goto", "settings", "files", {}, tr("Files"), underSettings, QStringLiteral("📁"),
                {"files", "browse", "folder", "documents"}});
    out.append({"goto", "settings", "review", {}, tr("Review"), underSettings, QStringLiteral("±"),
                {"review", "changes", "diff", "git"}});
    out.append({"goto", "settings", "import", {}, tr("Import Sessions"), underSettings, QStringLiteral("📥"),
                {"import", "claude", "codex", "conversation", "sessions"}});
    out.append({"goto", "settings", "starmap", {}, tr("Star Map"), underSettings, QStringLiteral("✨"),
                {"memory", "graph", "learned", "skills", "memories"}});

    // Bots: by name or profile; a press opens the bot's own chat.
    for (const BotModel::Bot &bot : m_botModel.bots())
        out.append({"bots", "bot", bot.profile, bot.profile, bot.name, tr("Bot"), QStringLiteral("🤖"), {bot.profile, bot.line}});

    // Chats: those loaded in the sidebar, newest first, by title or what they said last.
    const QDateTime now = QDateTime::currentDateTime();
    for (const Sessions::Row &row : m_sessionRows) {
        const QString bot = m_botNames.value(row.profile, row.profile);
        const QString when = Sessions::timeLabel(row.lastActive, now);
        out.append({"sessions", "session", row.id, row.profile, Sessions::titleOf(row),
                    when.isEmpty() ? bot : bot + QStringLiteral(" · ") + when, QStringLiteral("💭"), {row.preview}});
    }

    // Settings: the rows on the Settings page itself.
    out.append({"settings", "settings", "", {}, tr("Gateways"), underSettings, QStringLiteral("⚙"), {"server", "address", "switch"}});
    out.append({"settings", "settings", "", {}, tr("Bot Names and Roles"), underSettings, QStringLiteral("⚙"), {"bots", "title", "description", "edit"}});
    out.append({"settings", "settings", "about", {}, tr("About Lookout"), underSettings, QStringLiteral("⚙"), {"version", "license", "gpl"}});

    // Actions: only where they can be done now. Restart and Update open Status & Maintenance, which asks first.
    if (connected) {
        out.append({"actions", "action", "new-chat", {}, tr("New Chat"), m_botNames.value(m_profile, m_profile), QStringLiteral("✎"), {"start", "conversation"}});
        out.append({"actions", "action", "new-bot", {}, tr("New Bot"), {}, QStringLiteral("＋"), {"agent", "profile", "create"}});
        if (m_kanban.available())
            out.append({"actions", "action", "new-task", {}, tr("New Task"), tr("Kanban"), QStringLiteral("＋"), {"kanban", "todo", "create"}});
        // "Hermes 1.2.3", as Status & Maintenance says it, once read.
        const QString version = m_status.version().startsWith(QLatin1String("Hermes")) ? m_status.version() : QString();
        out.append({"actions", "settings", "status", {}, tr("Restart Gateway"), version, QStringLiteral("↻"), {"reboot", "reload"}});
        out.append({"actions", "action", "update-hermes", {}, tr("Update Hermes"), version, QStringLiteral("⬆"), {"upgrade", "version", "channel"}});
    }
    out.append({"actions", "action", "prompts", {}, tr("Prompts"),
                m_promptLibrary.count() > 0 ? tr("%n saved", "", m_promptLibrary.count()) : QString(), QStringLiteral("📖"),
                {"library", "saved", "snippets", "templates"}});
    if (gateways().size() > 1)
        out.append({"actions", "action", "switch-gateway", {}, tr("Switch Gateway"), {}, QStringLiteral("⇄"), {"server", "change"}});
    return out;
}

// ------------------------------------------------------------------------- voice memos (spec 1x-voice §4)

QString Backend::memoChat() const {
    return m_config.name + QChar(0x1f) + m_profile + QChar(0x1f) + m_storedId;
}

void Backend::setMemoEngine(Memo::Engine *engine) {
    m_memo.setEngine(engine);
}

void Backend::setMemoDirectory(const QString &dir) {
    m_memoDir = dir;
    m_memo.setDirectory(dir + QStringLiteral("/takes"));
    m_memoPlayer.setDirectory(dir);
}

bool Backend::sendMemo(const MemoRecorder::File &file, const QString &chat, const QString &typed) {
    if (chat != memoChat() || m_client.status() != GatewayClient::Status::Connected || !ready() || !chatViewOnlyReason().isEmpty())
        return false;
    // Its own shape, so its bubble draws at once.
    m_memoPlayer.rememberShape(file.path, file.peaks, file.seconds);
    if (m_busy) {
        // After the reply in progress, in the order sent.
        m_memosWaiting.append({file, typed});
        emit notice(tr("Your voice memo goes when %1 finishes replying.").arg(m_botName));
        return true;
    }
    stageMemo(file, typed);
    return true;
}

void Backend::stageMemo(const MemoRecorder::File &file, const QString &typed) {
    m_reader.stop();
    const QString profile = m_profile;
    const QString chat = memoChat();
    const QString session = m_sessionId;
    // The bubble shows at once, playing the file here, while it goes up.
    m_messages.append(MessageModel::Message{QStringLiteral("user"), Memo::optimistic(file.path, typed), false});
    const int key = m_messages.at(m_messages.count() - 1).key;
    setBusy(true);
    struct Run {
        MemoRecorder::File file;
        QString typed, profile, chat, session, root, staged, folder;
        bool stt = true;
        int sttDone = 0;
        QString gatewayPath, refText;
        bool uploaded = false;
    };
    auto run = std::make_shared<Run>();
    run->file = file;
    run->typed = typed;
    run->profile = profile;
    run->chat = chat;
    run->session = session;
    run->folder = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("profile"), profile);

    const auto fail = [this, run, key](const QString &why) {
        const int row = m_messages.rowOfKey(key);
        if (row >= 0)
            m_messages.remove(row);
        setBusy(false);
        m_memo.addDraft(run->chat, run->file, run->typed);
        emit notice(Diagnostics::failed(tr("Couldn't send the voice memo. %1").arg(why)));
    };
    const auto finish = [this, run, key](const QString &heard, const QString &state) {
        const QString said = tidied(heard);
        QString ref;
        if (Memo::isMemoPath(run->gatewayPath))
            ref = Memo::reference(run->gatewayPath, said, state);
        else
            ref = run->refText;
        const QString text = Memo::prompt(ref, run->typed);
        const int row = m_messages.rowOfKey(key);
        if (row >= 0)
            m_messages.update(row, text, false);
        m_memoPlayer.alias(run->gatewayPath, run->file.path);
        if (run->chat != memoChat()) {
            // Its chat left the window meanwhile: what it would have said is kept as its draft.
            m_memo.addDraft(run->chat, run->file, run->typed);
            setBusy(false);
            return;
        }
        submit(text, false, false, key);
    };
    // The transcript, once the memo is on the gateway (one paid call per recording).
    const auto transcribe = [this, run, finish]() {
        if (!run->stt) {
            finish(QString(), QStringLiteral("off"));
            return;
        }
        if (!Memo::isMemoPath(run->gatewayPath)) {
            finish(QString(), QStringLiteral("text"));
            return;
        }
        // Live Words already wrote the memo's words: they're its transcript, and the file isn't transcribed again.
        whenHeard(run->file.path, [this, run, finish](const QString &heard) {
            m_heard.remove(run->file.path);
            if (!heard.isEmpty()) {
                finish(heard, QStringLiteral("text"));
                return;
            }
            QFile f(run->file.path);
            if (!f.open(QIODevice::ReadOnly)) {
                finish(QString(), QStringLiteral("failed"));
                return;
            }
            const QByteArray bytes = f.readAll();
            QUrlQuery tq;
            tq.addQueryItem(QStringLiteral("profile"), run->profile);
            m_client.post(QStringLiteral("/api/audio/transcribe"), tq,
                          QJsonObject{{"data_url", QStringLiteral("data:audio/x-m4a;base64,") + QString::fromLatin1(bytes.toBase64())},
                                      {"mime_type", QStringLiteral("audio/x-m4a")}},
                          [this, finish](int status, const QByteArray &body) {
                const QJsonObject answer = QJsonDocument::fromJson(body).object();
                if (status != 200 || !answer.value("ok").toBool()) {
                    const QString why = answer.value("detail").toString();
                    m_memo.showNotice(QStringLiteral("warning"), tr("No Transcript for This Voice Memo"),
                                      tr("Transcription failed. The memo is still attached and plays in the chat; %1 gets it without the text.").arg(m_botName),
                                      why.isEmpty() ? (status ? tr("HTTP %1").arg(status) : QString()) : why);
                    finish(QString(), QStringLiteral("failed"));
                    return;
                }
                finish(answer.value("transcript").toString(), QStringLiteral("text"));
            });
        });
    };
    const auto attach = [this, run, fail, transcribe]() {
        m_client.call(QStringLiteral("file.attach"),
                      QJsonObject{{"session_id", run->session}, {"profile", run->profile}, {"name", QStringLiteral("voice-memo.m4a")},
                                  {"path", run->staged}},
                      [this, run, fail, transcribe](const QJsonValue &result, const QJsonObject &error) {
            const QJsonObject answer = result.toObject();
            if (!error.isEmpty() || !answer.value("attached").toBool(true)) {
                fail(error.value("message").toString(tr("Your gateway didn't accept it.")));
                return;
            }
            run->gatewayPath = answer.value("path").toString(run->staged);
            run->refText = answer.value("ref_text").toString();
            const QString staging = QStringLiteral("/.dispatch-attachments/") + run->folder;
            if (answer.value("uploaded").toBool() && !run->gatewayPath.contains(staging)) {
                QUrlQuery dq;
                dq.addQueryItem(QStringLiteral("profile"), run->profile);
                m_client.send("DELETE", QStringLiteral("/api/files"), dq,
                              QJsonObject{{"path", run->root + staging}, {"recursive", true}}, {});
            }
            // The STT lookup ran beside the upload: transcribe once both are done.
            if (++run->sttDone == 2)
                transcribe();
        }, 30000);
    };
    const auto upload = [this, run, fail, attach]() {
        run->staged = run->root + QStringLiteral("/.dispatch-attachments/") + run->folder + QStringLiteral("/voice-memo.m4a");
        auto *multi = new QHttpMultiPart(QHttpMultiPart::FormDataType);
        const auto field = [multi](const QByteArray &k, const QByteArray &v) {
            QHttpPart part;
            part.setHeader(QNetworkRequest::ContentDispositionHeader, QByteArray("form-data; name=\"") + k + "\"");
            part.setBody(v);
            multi->append(part);
        };
        field("path", run->staged.toUtf8());
        field("overwrite", "false");
        auto *f = new QFile(run->file.path, multi);
        if (!f->open(QIODevice::ReadOnly)) {
            delete multi;
            fail(tr("Lookout can't read the recording."));
            return;
        }
        QHttpPart content;
        content.setHeader(QNetworkRequest::ContentDispositionHeader, QByteArray("form-data; name=\"file\"; filename=\"voice-memo.m4a\""));
        content.setHeader(QNetworkRequest::ContentTypeHeader, QByteArray("application/octet-stream"));
        content.setBodyDevice(f);
        multi->append(content);
        QUrlQuery uq;
        uq.addQueryItem(QStringLiteral("profile"), run->profile);
        m_client.upload(QStringLiteral("/api/files/upload-stream"), uq, multi, [this, run, fail, attach](int status, const QByteArray &body) {
            const QString stored = QJsonDocument::fromJson(body).object().value("path").toString();
            if (status != 200 || stored.isEmpty()) {
                m_uploadRoot.clear();
                fail(status == 413 ? tr("It's too big for your gateway.") : status == 403 ? tr("Your gateway has no folder for uploads.")
                                                                                          : tr("The upload didn't go through."));
                return;
            }
            run->staged = stored;
            attach();
        });
    };
    // Is speech to text on? Any failure counts as on.
    m_client.get(QStringLiteral("/api/config"), q, [this, run, transcribe](int status, const QByteArray &body) {
        if (status == 200)
            run->stt = QJsonDocument::fromJson(body).object().value("stt").toObject().value("enabled").toBool(true);
        if (++run->sttDone == 2)
            transcribe();
    });
    if (!m_uploadRoot.isEmpty()) {
        run->root = m_uploadRoot;
        upload();
        return;
    }
    m_client.get(QStringLiteral("/api/files"), q, [this, run, upload, fail](int status, const QByteArray &body) {
        const QString root = QJsonDocument::fromJson(body).object().value("path").toString();
        if (status != 200 || root.isEmpty()) {
            fail(tr("Your gateway has no folder for uploads."));
            return;
        }
        m_uploadRoot = root;
        run->root = root;
        upload();
    });
}

// ---- Chat tabs (HQ's SessionStrip, chattabs.h) ----

void Backend::leaveWhileBusy() {
    if (m_busy && !m_sessionId.isEmpty() && !m_storedId.isEmpty())
        m_away.insert(m_sessionId, Away{m_profile, m_storedId, true});
}

void Backend::setChatTabsOn(bool on) {
    if (on == m_chatTabsOn)
        return;
    m_chatTabsOn = on;
    writeSettings();
    emit chatTabsOnChanged();
    paintChatTabs();
}

void Backend::paintChatTabs() {
    const QString profile = m_profile.isEmpty() ? QStringLiteral("default") : m_profile;
    const QString current = onBotChat() ? QString() : m_storedId;
    // What waits on you, and what answers out of view, by chat.
    QSet<QString> needs, working;
    for (const ApprovalModel::Approval &a : m_approvals.items()) {
        if (!m_sessionId.isEmpty() && a.sessionId == m_sessionId)
            needs.insert(m_storedId);
        else if (m_away.contains(a.sessionId))
            needs.insert(m_away.value(a.sessionId).id);
    }
    for (const Away &away : std::as_const(m_away))
        if (away.profile == profile && away.working)
            working.insert(away.id);
    if (m_busy && !m_storedId.isEmpty())
        working.insert(m_storedId);
    const auto ordinary = [](const Sessions::Row &row) {
        const QString source = row.source.trimmed().toLower();
        static const QSet<QString> runs{QStringLiteral("cron"), QStringLiteral("cron_inbox"), QStringLiteral("cron_output"), QStringLiteral("oneshot"),
                                        QStringLiteral("tool"), QStringLiteral("subagent"), QStringLiteral("kanban"), QStringLiteral("automation"),
                                        QStringLiteral("scheduled"), QStringLiteral("job"), QStringLiteral("system"), QStringLiteral("internal")};
        return !runs.contains(source) && !row.id.startsWith(u"cron_") && !Sessions::isHiddenHit(row);
    };
    QList<ChatTabs::Tab> all;
    QSet<QString> listed;
    for (const Sessions::Row &row : std::as_const(m_sessionRows)) {
        const QString owner = row.profile.isEmpty() ? QStringLiteral("default") : row.profile;
        if (owner != profile || row.archived || row.id == m_botChatId || !ordinary(row) || listed.contains(row.id))
            continue;
        listed.insert(row.id);
        ChatTabs::Tab tab;
        tab.id = row.id;
        tab.title = Sessions::titleOf(row);
        tab.detail = row.preview.left(120);
        tab.working = working.contains(row.id);
        tab.needs = needs.contains(row.id);
        tab.unread = row.id != current && (row.unread || m_tabUnread.contains(profile + u'\n' + row.id));
        tab.pinned = row.pinned;
        tab.at = row.lastActive;
        all << tab;
    }
    // The chat on show may be newer than the list, or older than its first page.
    if (!current.isEmpty() && !listed.contains(current)) {
        ChatTabs::Tab tab;
        tab.id = current;
        tab.title = m_chatTitle.isEmpty() ? tr("New chat") : m_chatTitle;
        tab.working = m_busy;
        tab.needs = needs.contains(current);
        tab.at = double(QDateTime::currentSecsSinceEpoch());
        all << tab;
    }
    ChatTabs::Order &order = m_tabOrders[profile];
    const ChatTabs::Selection selection = ChatTabs::select(all, current, order);
    if (m_client.status() == GatewayClient::Status::Connected)
        ChatTabs::remember(order, selection);
    ChatTabs::Tab main;
    main.working = onBotChat() && m_busy;
    main.needs = onBotChat() && needs.contains(m_storedId);
    for (const Away &away : std::as_const(m_away))
        if (away.profile == profile && away.id == m_botChatId && away.working)
            main.working = true;
    main.unread = !onBotChat() && m_tabUnread.contains(profile + u'\n' + m_botChatId);
    m_chatTabs.set(selection.tabs, int(all.size() - (!current.isEmpty() && !listed.contains(current) ? 1 : 0)), false, current, main,
                   m_chatTabsOn);
    paintWindowTabs();
}

void Backend::paintWindowTabs() {
    const bool there = m_client.status() == GatewayClient::Status::Connected && m_botModel.find(m_profile.isEmpty() ? QStringLiteral("default") : m_profile);
    const QString profile = m_profile.isEmpty() ? QStringLiteral("default") : m_profile;
    const QString route = there ? WindowTabs::key(profile, onBotChat() ? QString() : m_storedId) : QString();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    bool moved = false;
    // A new place on show: its tab, and a step in the history.
    if (!route.isEmpty() && route != m_windowRoute) {
        WindowTabs::Tab tab;
        tab.profile = profile;
        tab.sid = onBotChat() ? QString() : m_storedId;
        tab.used = now;
        m_windowTabs = WindowTabs::remember(m_windowTabs, tab);
        // Back and Forward set the place first, so the history stays as it was.
        m_tabHistory = WindowTabs::visit(m_tabHistory, route);
        moved = true;
    }
    if (!route.isEmpty())
        m_windowRoute = route;
    // Names as they are now: a bot's own, a chat's title from the list or the chat on show.
    QHash<QString, const Sessions::Row *> rows;
    for (const Sessions::Row &row : std::as_const(m_sessionRows))
        rows.insert(WindowTabs::key(row.profile, row.id), &row);
    QSet<QString> working;
    for (const Away &away : std::as_const(m_away))
        if (away.working)
            working.insert(WindowTabs::key(away.profile, away.id == m_botChatId ? QString() : away.id));
    if (m_busy && !route.isEmpty())
        working.insert(route);
    const auto busy = [&](const WindowTabs::Tab &t) { return working.contains(WindowTabs::key(t)); };
    const int most = WindowTabs::limit(m_windowTabRoom);
    if (moved)
        m_windowTabs = WindowTabs::trim(m_windowTabs, most, route, busy);
    QList<WindowTabModel::Row> shown;
    for (WindowTabs::Tab &t : m_windowTabs) {
        WindowTabModel::Row row;
        const BotModel::Bot *bot = m_botModel.find(t.profile);
        const QString botName = bot ? bot->name : t.profile;
        if (t.sid.isEmpty())
            t.title = botName;
        else if (WindowTabs::key(t) == route && !m_chatTitle.isEmpty())
            t.title = m_chatTitle;
        else if (const Sessions::Row *found = rows.value(WindowTabs::key(t)))
            t.title = Sessions::titleOf(*found);
        if (t.title.isEmpty())
            t.title = tr("New chat");
        row.tab = t;
        row.detail = t.sid.isEmpty() ? QString() : botName;
        row.working = busy(t);
        const Sessions::Row *listed = rows.value(WindowTabs::key(t));
        row.unread = WindowTabs::key(t) != route && ((listed && listed->unread) || m_tabUnread.contains(t.profile + u'\n' + t.sid));
        shown << row;
    }
    m_windowTabModel.set(shown, route, m_tabHistory.index > 0, m_tabHistory.index >= 0 && m_tabHistory.index < m_tabHistory.keys.size() - 1);
    if (moved && !m_config.name.isEmpty()) {
        m_windowTabsSaved.insert(m_config.name, WindowTabs::write(m_windowTabs));
        writeSettings();
    }
}

bool Backend::openRoute(const QString &key) {
    const QString profile = key.section(u'\n', 0, 0), sid = key.section(u'\n', 1);
    if (profile.isEmpty())
        return false;
    return sid.isEmpty() ? openBot(profile) : openChat(profile, sid);
}

bool Backend::openWindowTab(const QString &key) {
    if (key == m_windowRoute)
        return true;
    return openRoute(key);
}

void Backend::closeWindowTab(const QString &key, const QString &mode) {
    qsizetype at = -1;
    for (qsizetype i = 0; i < m_windowTabs.size(); ++i)
        if (WindowTabs::key(m_windowTabs.at(i)) == key)
            at = i;
    if (at < 0 && mode != u"all" && mode != u"inactive")
        return;
    QSet<QString> gone;
    for (qsizetype i = 0; i < m_windowTabs.size(); ++i) {
        const WindowTabs::Tab &t = m_windowTabs.at(i);
        const QString k = WindowTabs::key(t);
        if (mode == u"one" ? k == key
            : mode == u"others" ? k != key && !t.pinned
            : mode == u"right" ? i > at && !t.pinned
            : mode == u"inactive" ? k != m_windowRoute && !t.pinned
            : mode == u"all" ? !t.pinned : false)
            gone.insert(k);
    }
    if (gone.isEmpty())
        return;
    // The one on show closing: its neighbour opens, the next one right, or left at the end.
    QString next;
    if (gone.contains(m_windowRoute)) {
        for (qsizetype i = at + 1; i < m_windowTabs.size() && next.isEmpty(); ++i)
            if (!gone.contains(WindowTabs::key(m_windowTabs.at(i))))
                next = WindowTabs::key(m_windowTabs.at(i));
        for (qsizetype i = at - 1; i >= 0 && next.isEmpty(); --i)
            if (!gone.contains(WindowTabs::key(m_windowTabs.at(i))))
                next = WindowTabs::key(m_windowTabs.at(i));
    }
    m_windowTabs.removeIf([&](const WindowTabs::Tab &t) { return gone.contains(WindowTabs::key(t)); });
    m_tabHistory.keys.removeIf([&](const QString &k) { return gone.contains(k) && k != m_windowRoute; });
    m_tabHistory.index = int(m_tabHistory.keys.indexOf(m_windowRoute));
    if (!m_config.name.isEmpty()) {
        m_windowTabsSaved.insert(m_config.name, WindowTabs::write(m_windowTabs));
        writeSettings();
    }
    if (!next.isEmpty())
        openRoute(next);
    paintWindowTabs();
}

void Backend::pinWindowTab(const QString &key, bool pinned) {
    m_windowTabs = WindowTabs::pin(m_windowTabs, key, pinned, QDateTime::currentMSecsSinceEpoch());
    if (!m_config.name.isEmpty()) {
        m_windowTabsSaved.insert(m_config.name, WindowTabs::write(m_windowTabs));
        writeSettings();
    }
    paintWindowTabs();
}

void Backend::moveWindowTab(const QString &key, int by) {
    for (qsizetype i = 0; i < m_windowTabs.size(); ++i)
        if (WindowTabs::key(m_windowTabs.at(i)) == key) {
            const qsizetype to = i + by;
            if (to < 0 || to >= m_windowTabs.size())
                return;
            m_windowTabs = WindowTabs::move(m_windowTabs, key, WindowTabs::key(m_windowTabs.at(to)));
            break;
        }
    if (!m_config.name.isEmpty()) {
        m_windowTabsSaved.insert(m_config.name, WindowTabs::write(m_windowTabs));
        writeSettings();
    }
    paintWindowTabs();
}

bool Backend::goBack() {
    // A place that's gone (a chat deleted, a bot removed) is stepped over.
    for (int i = m_tabHistory.index - 1; i >= 0; --i) {
        const int was = m_tabHistory.index;
        m_tabHistory.index = i;
        if (openRoute(m_tabHistory.keys.at(i)))
            return true;
        m_tabHistory.index = was;
    }
    return false;
}

bool Backend::goForward() {
    for (int i = m_tabHistory.index + 1; i < m_tabHistory.keys.size(); ++i) {
        const int was = m_tabHistory.index;
        m_tabHistory.index = i;
        if (openRoute(m_tabHistory.keys.at(i)))
            return true;
        m_tabHistory.index = was;
    }
    return false;
}

void Backend::setWindowTabRoom(double width) {
    m_windowTabRoom = width;
}

bool Backend::openChatTab(const QString &id) {
    if (id.isEmpty())
        return openBotChat();
    return openChat(m_profile.isEmpty() ? QStringLiteral("default") : m_profile, id);
}

bool Backend::openInNewTab(const QString &profile, const QString &id) {
    const QString owner = profile.isEmpty() ? QStringLiteral("default") : profile;
    ChatTabs::keep(m_tabOrders[owner], id);
    if (!m_chatTabsOn)
        setChatTabsOn(true);
    const bool opened = openChat(owner, id);
    paintChatTabs();
    return opened;
}

void Backend::removeChatTab(const QString &id) {
    const ChatTabs::Tab *tab = m_chatTabs.find(id);
    if (!tab || !ChatTabs::removable(*tab, m_chatTabs.current()))
        return;
    ChatTabs::dismiss(m_tabOrders[m_profile.isEmpty() ? QStringLiteral("default") : m_profile], id);
    paintChatTabs();
}

bool Backend::nextChatTab(int step) {
    if (!m_chatTabs.shown())
        return false;
    QStringList ids{QString()};
    for (const ChatTabs::Tab &t : m_chatTabs.tabs())
        ids << t.id;
    const int at = int(ids.indexOf(m_chatTabs.current()));
    const int next = int(((at < 0 ? 0 : at) + step + ids.size() * 4) % ids.size());
    return openChatTab(ids.at(next));
}

void Backend::showBotChats() {
    setSessionBotFilter(m_profile.isEmpty() ? QStringLiteral("default") : m_profile);
    emit botChatsAsked();
}

void Backend::setChatsSort(const QString &sort) {
    if (sort == chatsSort() || !QStringList{"updated", "created", "status", "manual"}.contains(sort))
        return;
    if (sort == u"manual") {
        setChatsManual(true);
    } else {
        m_chatsSort = sort;
        if (chatsManual())
            setChatsManual(false);
        if (!m_adoptingSessions)
            m_sync.changed(QStringLiteral("sessions"));
        writeSettings();
        paintSessions();
    }
    emit sessionsChanged();
}

void Backend::toggleSidebarSection(const QString &section) {
    if (!QStringList{"bots", "groups", "chats"}.contains(section))
        return;
    if (!m_sidebarFolded.removeAll(section))
        m_sidebarFolded << section;
    writeSettings();
    emit sidebarFoldedChanged();
}

QStringList Backend::railPlaces() {
    return {"kanban", "jobs", "artifacts", "tasks", "tiles", "briefs", "gbrain", "capabilities", "marketplace"};
}

void Backend::pinPlace(const QString &place, bool pinned) {
    if (!railPlaces().contains(place) || pinned == m_railPins.contains(place))
        return;
    if (pinned)
        m_railPins << place;
    else
        m_railPins.removeAll(place);
    writeSettings();
    emit railPinsChanged();
}

void Backend::movePin(const QString &place, int by) {
    const qsizetype at = m_railPins.indexOf(place);
    const qsizetype to = at + by;
    if (at < 0 || to < 0 || to >= m_railPins.size())
        return;
    m_railPins.move(at, to);
    writeSettings();
    emit railPinsChanged();
}

QStringList Backend::chatStatusOrder() const {
    return {tr("Needs you"), tr("Working"), tr("Unread"), tr("Idle")};
}

QString Backend::chatStatusWords(const Sessions::Row &row) const {
    const QString profile = row.profile.isEmpty() ? QStringLiteral("default") : row.profile;
    const bool here = profile == (m_profile.isEmpty() ? QStringLiteral("default") : m_profile) && row.id == m_storedId;
    for (const ApprovalModel::Approval &a : m_approvals.items())
        if ((here && !m_sessionId.isEmpty() && a.sessionId == m_sessionId)
            || (m_away.contains(a.sessionId) && m_away.value(a.sessionId).profile == profile && m_away.value(a.sessionId).id == row.id))
            return tr("Needs you");
    if (here && m_busy)
        return tr("Working");
    for (const Away &away : std::as_const(m_away))
        if (away.working && away.profile == profile && away.id == row.id)
            return tr("Working");
    if (!here && (row.unread || m_tabUnread.contains(profile + u'\n' + row.id)))
        return tr("Unread");
    return tr("Idle");
}

void Backend::setInspectorOpen(bool open) {
    if (open == m_inspectorOpen)
        return;
    m_inspectorOpen = open;
    writeSettings();
    emit inspectorChanged();
}

void Backend::setInspectorTab(const QString &tab) {
    if (tab == m_inspectorTab || !QStringList{"activity", "library", "tools", "sessions"}.contains(tab))
        return;
    m_inspectorTab = tab;
    writeSettings();
    emit inspectorChanged();
}

QVariantMap Backend::chatDetails() const {
    QVariantList tools, files, links, chats;
    QSet<QString> seenFiles, seenLinks;
    static const QRegularExpression url(QStringLiteral(R"(https?://[^\s<>()\[\]"'`]+[^\s<>()\[\]"'`.,;:!?])"));
    static const QRegularExpression path(QStringLiteral(R"((?:^|[\s`(])((?:~|/)[\w.\-/~]*[\w\-]\.[A-Za-z0-9]{1,8})(?=$|[\s`),.;:]))"));
    QString activity;
    for (const MessageModel::Message &m : m_messages.all()) {
        if (m.kind != u"assistant" && m.kind != u"user")
            continue;
        for (const QJsonValue &a : m.attachments) {
            const QJsonObject o = a.toObject();
            const QString where = o.value("path").toString().isEmpty() ? o.value("local").toString() : o.value("path").toString();
            const QString name = o.value("name").toString().isEmpty() ? QFileInfo(where).fileName() : o.value("name").toString();
            if (name.isEmpty() || seenFiles.contains(where + u'\n' + name))
                continue;
            seenFiles.insert(where + u'\n' + name);
            files << QVariantMap{{"name", name}, {"path", where}, {"key", m.key}};
        }
        if (m.kind == u"assistant") {
            for (const QVariant &part : Steps::parts(m.text, m.steps, m.streaming)) {
                const QVariantMap p = part.toMap();
                if (p.value("kind").toString() != u"run")
                    continue;
                for (const QVariant &s : p.value("steps").toList()) {
                    const QVariantMap step = s.toMap();
                    tools << QVariantMap{{"title", step.value("title")}, {"running", step.value("running")},
                                         {"failed", step.value("failed")}, {"key", m.key}};
                    if (step.value("running").toBool())
                        activity = step.value("title").toString();
                }
            }
            for (auto it = path.globalMatch(m.text); it.hasNext();) {
                const QString found = it.next().captured(1);
                if (seenFiles.contains(found + u'\n' + QFileInfo(found).fileName()))
                    continue;
                seenFiles.insert(found + u'\n' + QFileInfo(found).fileName());
                files << QVariantMap{{"name", QFileInfo(found).fileName()}, {"path", found}, {"key", m.key}};
            }
        }
        for (auto it = url.globalMatch(m.text); it.hasNext();) {
            const QString found = it.next().captured(0);
            if (seenLinks.contains(found))
                continue;
            seenLinks.insert(found);
            links << QVariantMap{{"url", found}, {"host", QUrl(found).host()}, {"key", m.key}};
        }
    }
    // Newest first, as HQ's lists are.
    std::reverse(tools.begin(), tools.end());
    std::reverse(files.begin(), files.end());
    std::reverse(links.begin(), links.end());
    const QString profile = m_profile.isEmpty() ? QStringLiteral("default") : m_profile;
    QList<const Sessions::Row *> mine;
    for (const Sessions::Row &row : m_sessionRows)
        if ((row.profile.isEmpty() ? QStringLiteral("default") : row.profile) == profile && row.id != m_botChatId
            && row.id != m_storedId && !row.archived)
            mine << &row;
    std::stable_sort(mine.begin(), mine.end(), [](const Sessions::Row *a, const Sessions::Row *b) { return a->lastActive > b->lastActive; });
    for (const Sessions::Row *row : std::as_const(mine))
        chats << QVariantMap{{"id", row->id}, {"title", Sessions::titleOf(*row)}, {"when", row->lastActive},
                             {"unread", row->unread}, {"pinned", row->pinned}};
    return {{"working", m_busy}, {"activity", activity}, {"tools", tools}, {"files", files}, {"links", links}, {"chats", chats}};
}
