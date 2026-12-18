// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "prompts.h"

#include <QRegularExpression>
#include <QSet>

QVariant PromptModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_items.size())
        return {};
    const Prompt &prompt = m_items.at(index.row());
    switch (role) {
    case NumberRole: return prompt.number;
    case MethodRole: return prompt.method;
    case GatewayRole: return prompt.gateway;
    case ParamsRole: return prompt.params.toVariantMap();
    case QuestionsRole: return prompt.questions.toVariantList();
    case SendingRole: return prompt.sending;
    }
    return {};
}

QHash<int, QByteArray> PromptModel::roleNames() const {
    return {{NumberRole, "number"}, {MethodRole, "method"}, {GatewayRole, "gateway"},
            {ParamsRole, "params"}, {QuestionsRole, "questions"}, {SendingRole, "sending"}};
}

void PromptModel::append(const Prompt &prompt) {
    beginInsertRows({}, int(m_items.size()), int(m_items.size()));
    m_items.append(prompt);
    endInsertRows();
    emit countChanged();
}

void PromptModel::removeAt(int row) {
    if (row < 0 || row >= m_items.size())
        return;
    beginRemoveRows({}, row, row);
    m_items.removeAt(row);
    endRemoveRows();
    emit countChanged();
}

void PromptModel::touch(int row) {
    if (row >= 0 && row < m_items.size())
        emit dataChanged(index(row), index(row));
}

int PromptModel::rowOfNumber(int number) const {
    for (int row = 0; row < m_items.size(); ++row)
        if (m_items.at(row).number == number)
            return row;
    return -1;
}

int PromptModel::rowOfId(const QString &gateway, const QJsonValue &id) const {
    if (id.isUndefined() || id.isNull())
        return -1;
    for (int row = 0; row < m_items.size(); ++row)
        if (m_items.at(row).gateway == gateway && m_items.at(row).id == id)
            return row;
    return -1;
}

bool PromptModel::shown(const QString &method) {
    static const QSet<QString> methods{QStringLiteral("clarify"), QStringLiteral("sudo"), QStringLiteral("secret"),
                                       QStringLiteral("vault.unlock_prompt"), QStringLiteral("vault.save_login"),
                                       QStringLiteral("vault.code")};
    return methods.contains(method);
}

QJsonArray PromptModel::normalisedQuestions(const QJsonObject &params) {
    static const QRegularExpression recommended(QStringLiteral("\\s*\\(Recommended\\)\\s*$"));
    const QJsonObject answers = params.value("answers").toObject();
    QJsonArray questions;
    for (const QJsonValue &value : params.value("questions").toArray()) {
        const QJsonObject raw = value.toObject();
        const QString qid = raw.value("qid").toString().trimmed();
        const QString question = raw.value("question").toString().trimmed();
        if (qid.isEmpty() || question.isEmpty())
            continue;
        QJsonArray choices;
        for (const QJsonValue &choice : raw.value("choices").toArray()) {
            const QString text = choice.toString();
            QString bare = text;
            bare.remove(recommended);
            bare = bare.trimmed();
            if (bare.isEmpty() || bare.size() > 8000)
                continue;
            choices.append(QJsonObject{{"label", bare}, {"recommended", bare.size() != text.trimmed().size()}});
        }
        QJsonObject kept{{"qid", qid}, {"question", question}, {"choices", choices},
                         {"multi", !choices.isEmpty() && raw.value("multi_select").toBool()}};
        if (answers.contains(qid))
            kept.insert("answer", answers.value(qid));
        questions.append(kept);
    }
    return questions;
}
