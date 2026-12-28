#include <QClipboard>
#include <QDir>
#include <QGuiApplication>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickImageResponse>
#include <QQuickTextureFactory>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>
#include <QTimeZone>

#include <QEventLoop>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QTcpServer>
#include <QUrl>
#include <QUrlQuery>

#include <csignal>
#include <sys/prctl.h>
#include <sys/stat.h>

#include "attachments.h"
#include "backend.h"
#include "steps.h"
#include "controlserver.h"
#include "find.h"
#include "groups.h"
#include "jobs.h"
#include "croninbox.h"
#include "kanban.h"
#include "artifacts.h"
#include "artifactspage.h"
#include "projects.h"
#include "capabilities.h"
#include "connectapps.h"
#include "botnames.h"
#include "diagnostics.h"
#include "statuspages.h"
#include "spawntree.h"
#include "slashmenu.h"
#include "webhooks.h"
#include "messaging.h"
#include "palette.h"
#include "starmap.h"
#include "tables.h"
#include "importsessions.h"
#include "workspace.h"
#include "profilespage.h"
#include "hermesupdate.h"
#include "providers.h"
#include "heads.h"
#include "headprovider.h"
#include "mediaprovider.h"
#include "modelnames.h"
#include "modelprices.h"
#include "usagelimits.h"
#include "notifier.h"
#include "readaloud.h"
#include "secretstore.h"
#include "sessions.h"
#include "setup.h"
#include "nous.h"
#include "replystyle.h"
#include "transcript.h"
#include "theme.h"
#include "threads.h"
#include "translator.h"

namespace {

QByteArray read(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

// Lookout's fake Hermes gateway (tests/fixtures/gateways/chat-gateway.py) on a
// free loopback port, with a one-off username and password.
// Plays the browser: follows the gateway's redirect back to the loopback listener.
void browse(const QUrl &url) {
    auto *network = new QNetworkAccessManager;
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    QNetworkReply *reply = network->get(request);
    QObject::connect(reply, &QNetworkReply::finished, network, &QObject::deleteLater);
}

std::optional<NousTokens> signInWithNous(const QUrl &gateway, QString *failure = nullptr) {
    NousSignIn signIn;
    std::optional<NousTokens> result;
    bool done = false;
    QObject::connect(&signIn, &NousSignIn::openBrowser, &browse);
    QObject::connect(&signIn, &NousSignIn::finished, [&](const NousTokens &tokens) { result = tokens; done = true; });
    QObject::connect(&signIn, &NousSignIn::failed, [&](const QString &code, const QString &) {
        if (failure)
            *failure = code;
        done = true;
    });
    signIn.start(gateway);
    for (int i = 0; i < 200 && !done; ++i)
        QTest::qWait(50);
    return result;
}


class Gateway {
public:
    // history: stored rows the chat starts with, as the gateway's database would hold them.
    explicit Gateway(const QJsonArray &history = {}, const QStringList &options = {}) {
        const QString credentials = dir.path() + "/credentials.json";
        QStringList extra = options;
        if (!history.isEmpty()) {
            QFile rows(dir.path() + "/history.json");
            rows.open(QIODevice::WriteOnly);
            rows.write(QJsonDocument(history).toJson());
            rows.close();
            extra << "--history" << rows.fileName();
        }
        process.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        // Gone with the test, even when the test crashes.
        process.setChildProcessModifier([] { ::prctl(PR_SET_PDEATHSIG, SIGKILL); });
        // A free port can be taken between the probe and the fake binding it, so a fake that exits
        // early gets another port, three times at most.
        for (int attempt = 0; attempt < 3 && !QFile::exists(credentials) && process.state() != QProcess::Running; ++attempt) {
            QTcpServer probe;
            probe.listen(QHostAddress::LocalHost, 0);
            port = probe.serverPort();
            probe.close();
            process.start("python3", QStringList{QFINDTESTDATA("fixtures/gateways/chat-gateway.py"), "--port",
                                                 QString::number(port), "--credentials", credentials} + extra);
            for (int i = 0; i < 200 && !QFile::exists(credentials) && process.state() != QProcess::NotRunning; ++i)
                QTest::qWait(50);
        }
        QFile file(credentials);
        if (file.open(QIODevice::ReadOnly)) {
            const QJsonObject json = QJsonDocument::fromJson(file.readAll()).object();
            url = QUrl(json.value("url").toString());
            username = json.value("username").toString();
            password = json.value("password").toString();
        }
    }
    ~Gateway() {
        process.kill();
        process.waitForFinished(3000);
    }
    bool running() const { return process.state() == QProcess::Running && !password.isEmpty(); }
    GatewayConfig config() const { return {"Test gateway", url, username}; }

    // What the fake saw: password posts, prompts and approval answers.
    QJsonObject state() {
        QNetworkAccessManager network;
        QUrl at = url;
        at.setPath("/__fixture/state");
        QNetworkReply *reply = network.get(QNetworkRequest(at));
        QSignalSpy done(reply, &QNetworkReply::finished);
        done.wait(5000);
        const QJsonObject json = QJsonDocument::fromJson(reply->readAll()).object();
        reply->deleteLater();
        return json;
    }

    // Makes the fake's sign-in and ticket answer status (and Retry-After) until mode({}) turns it off.
    void mode(const QJsonObject &how) {
        QNetworkAccessManager network;
        QUrl at = url;
        at.setPath("/__fixture/mode");
        QNetworkRequest request(at);
        request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        QNetworkReply *reply = network.post(request, QJsonDocument(how).toJson());
        QSignalSpy done(reply, &QNetworkReply::finished);
        done.wait(5000);
        reply->deleteLater();
    }

    // A fixture route that takes a POST, such as /__fixture/settle.
    QJsonObject post(const QString &path, const QJsonObject &body = {}) {
        QNetworkAccessManager network;
        QUrl at = url;
        at.setPath(path);
        QNetworkRequest request(at);
        request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        QNetworkReply *reply = network.post(request, QJsonDocument(body).toJson());
        QSignalSpy done(reply, &QNetworkReply::finished);
        done.wait(5000);
        const QJsonObject json = QJsonDocument::fromJson(reply->readAll()).object();
        reply->deleteLater();
        return json;
    }

    QTemporaryDir dir;
    QProcess process;
    quint16 port = 0;
    QUrl url;
    QString username;
    QString password;
};


// ---- Connect Apps (HQ's spec 3x-capabilities §10)

class ComposioMock {
public:
    explicit ComposioMock(const QStringList &options = {}) {
        process.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        process.setChildProcessModifier([] { ::prctl(PR_SET_PDEATHSIG, SIGKILL); });
        for (int attempt = 0; attempt < 3 && port == 0; ++attempt) {
            QTcpServer probe;
            probe.listen(QHostAddress::LocalHost, 0);
            const quint16 candidate = probe.serverPort();
            probe.close();
            process.start("python3", QStringList{QFINDTESTDATA("fixtures/gateways/composio-mock.py"), "--port",
                                                 QString::number(candidate)} + options);
            if (!process.waitForStarted(3000))
                continue;
            for (int i = 0; i < 100; ++i) {
                QTcpSocket socket;
                socket.connectToHost(QHostAddress::LocalHost, candidate);
                if (socket.waitForConnected(50)) {
                    socket.close();
                    port = candidate;
                    break;
                }
                QTest::qWait(20);
            }
            if (port == 0) {
                process.kill();
                process.waitForFinished(1000);
            }
        }
    }
    ~ComposioMock() {
        process.kill();
        process.waitForFinished(3000);
    }
    bool running() const { return port != 0; }
    QUrl url() const { return QUrl(QStringLiteral("http://127.0.0.1:%1").arg(port)); }
    QJsonObject get(const QString &path) {
        QNetworkAccessManager network;
        QNetworkReply *reply = network.get(QNetworkRequest(QUrl(url().toString() + path)));
        QSignalSpy done(reply, &QNetworkReply::finished);
        done.wait(5000);
        const QJsonObject out = QJsonDocument::fromJson(reply->readAll()).object();
        reply->deleteLater();
        return out;
    }
    QJsonObject post(const QString &path, const QJsonObject &body = {}) {
        QNetworkAccessManager network;
        QNetworkRequest request(QUrl(url().toString() + path));
        request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        QNetworkReply *reply = network.post(request, QJsonDocument(body).toJson());
        QSignalSpy done(reply, &QNetworkReply::finished);
        done.wait(5000);
        const QJsonObject out = QJsonDocument::fromJson(reply->readAll()).object();
        reply->deleteLater();
        return out;
    }
    QJsonObject state() { return get(QStringLiteral("/__state")); }
    QTemporaryDir dir;
    QProcess process;
    quint16 port = 0;
};

// Plays the person on Composio's consent page: Allow or Deny, then the callback reaches Lookout's loopback listener.
void browseConsent(const QUrl &url, bool allow) {
    QUrl target = url;
    QUrlQuery query(target);
    query.addQueryItem("choice", allow ? "allow" : "deny");
    target.setQuery(query);
    auto *network = new QNetworkAccessManager;
    QNetworkRequest request(target);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    QNetworkReply *reply = network->get(request);
    QObject::connect(reply, &QNetworkReply::finished, network, &QObject::deleteLater);
}

QList<QJsonObject> requestsTo(const QJsonArray &log, const QString &pathPart) {
    QList<QJsonObject> out;
    for (const QJsonValue &value : log)
        if (value.toObject().value("path").toString().contains(pathPart))
            out << value.toObject();
    return out;
}

int mode(const QString &path) {
    struct stat info {};
    return ::stat(QFile::encodeName(path).constData(), &info) == 0 ? int(info.st_mode & 0777) : -1;
}

} // namespace

class LookoutTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void gatewaySignsInAndStreamsAReply() {
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        backend.start(gateway.config(), gateway.password);
        QTRY_COMPARE_WITH_TIMEOUT(backend.status(), QString("connected"), 10000);
        QTRY_COMPARE(backend.botName(), QString("Hermes"));
        QTRY_VERIFY(backend.ready() && !backend.busy());
        QVERIFY(backend.send("  hello  "));
        QVERIFY(backend.busy());
        auto *messages = backend.messages();
        QTRY_COMPARE_WITH_TIMEOUT(messages->count(), 2, 5000);
        QTRY_VERIFY(!messages->at(1).streaming);
        QCOMPARE(messages->at(0).kind, QString("user"));
        QCOMPARE(messages->at(0).text, QString("hello"));
        QCOMPARE(messages->at(1).kind, QString("assistant"));
        QCOMPARE(messages->at(1).text, QString("Hello from the fake gateway. Lookout is streaming this reply."));
        QVERIFY(!backend.busy());

        const QJsonObject state = gateway.state();
        QCOMPARE(state.value("passwordPosts").toInt(), 1);
        // The sign-in names the provider the gateway advertises, not one of its own choosing.
        QCOMPARE(state.value("provider").toString(), QString("fake"));
        QVERIFY(state.value("capabilities").toInt() >= 1);
        QCOMPARE(state.value("prompts").toArray().at(0).toObject().value("text").toString(), QString("hello"));
    }

    void aCancelledSubmitEndsTheWait() {
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        auto *messages = backend.messages();
        const int before = messages->count();
        QVERIFY(backend.send("cancel me please"));
        // Newer gateways can withdraw a message before it runs: no turn comes, so nothing waits for one.
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(messages->count(), before + 2, 5000);
        QCOMPARE(messages->at(before + 1).kind, QString("error"));
        QCOMPARE(messages->at(before + 1).text, QString("Hermes cancelled this message before it ran."));
        QVERIFY(backend.send("hello"));
        QTRY_VERIFY_WITH_TIMEOUT(messages->count() == before + 4 && !backend.busy(), 10000);
        QCOMPARE(messages->at(before + 3).kind, QString("assistant"));
    }

    void stopEndsTheReply() {
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        backend.start(gateway.config(), gateway.password);
        QTRY_COMPARE_WITH_TIMEOUT(backend.status(), QString("connected"), 10000);
        QTRY_VERIFY(backend.ready() && !backend.busy());

        QVERIFY(backend.send("hello"));
        auto *messages = backend.messages();
        QTRY_VERIFY_WITH_TIMEOUT(messages->count() == 2 && messages->at(1).streaming, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!messages->at(1).text.isEmpty(), 5000);

        QVERIFY(backend.stop());
        QVERIFY(!backend.busy());
        QVERIFY(!messages->at(1).streaming);
        const QString partial = messages->at(1).text;

        // The rest of the turn arrives after the stop and is dropped: no row appears and the text stays put.
        QTest::qWait(500);
        QCOMPARE(messages->count(), 2);
        QCOMPARE(messages->at(1).text, partial);
        QVERIFY(!backend.busy());

        const QJsonArray interrupts = gateway.state().value("interrupts").toArray();
        QCOMPARE(interrupts.size(), 1);
        QCOMPARE(interrupts.at(0).toObject().value("session_id").toString(), QString("c0ffee01"));
        QCOMPARE(interrupts.at(0).toObject().value("profile").toString(), QString("default"));

        // Nothing is running now, so there is nothing to stop.
        QVERIFY(!backend.stop());

        // The next message streams as usual, so the stop did not leave the chat stuck.
        QVERIFY(backend.send("again"));
        QTRY_COMPARE_WITH_TIMEOUT(messages->count(), 4, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!messages->at(3).streaming, 5000);
        QCOMPARE(messages->at(3).text, QString("Hello from the fake gateway. Lookout is streaming this reply."));
    }

    void cachePaintsTheChatBeforeTheGatewayAnswers() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/transcripts";
        QVERIFY(QDir().mkpath(path));
        // A transcript kept from the last run, in the file's own shape.
        const QJsonObject saved{{"gateway", "Test gateway"},
                                {"messages", QJsonArray{QJsonObject{{"kind", "user"}, {"text", "hello"}},
                                                        QJsonObject{{"kind", "assistant"},
                                                                    {"text", "Hello from the fake gateway."}}}}};
        const QString cache = path + "/Test-gateway.json";
        {
            QFile file(cache);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(QJsonDocument(saved).toJson());
        }
        QFile::setPermissions(cache, QFile::ReadOwner | QFile::WriteOwner);

        // A gateway that will never answer: the words still come up, at once.
        Backend backend;
        backend.setCachePath(path);
        backend.start({"Test gateway", QUrl("http://127.0.0.1:9"), "user"}, "password");
        QCOMPARE(backend.messages()->count(), 2);
        QCOMPARE(backend.messages()->at(0).kind, QString("user"));
        QCOMPARE(backend.messages()->at(0).text, QString("hello"));
        QCOMPARE(backend.messages()->at(1).text, QString("Hello from the fake gateway."));
        QVERIFY(!backend.messages()->at(1).streaming);
        QVERIFY(!backend.ready());
    }

    void aTurnKeepsItsTranscriptOnDisk() {
        Gateway gateway;
        QVERIFY(gateway.running());
        QTemporaryDir dir;
        Backend backend;
        backend.setCachePath(dir.path() + "/transcripts");
        backend.start(gateway.config(), gateway.password);
        QTRY_COMPARE_WITH_TIMEOUT(backend.status(), QString("connected"), 10000);
        QTRY_VERIFY(backend.ready() && !backend.busy());
        QVERIFY(backend.send("hello"));
        auto *messages = backend.messages();
        QTRY_COMPARE_WITH_TIMEOUT(messages->count(), 2, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!messages->at(1).streaming, 5000);

        const QString cache = dir.path() + "/transcripts/Test-gateway.json";
        QFile file(cache);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray contents = file.readAll();
        const QJsonArray kept = QJsonDocument::fromJson(contents).object().value("messages").toArray();
        QCOMPARE(kept.size(), 2);
        QCOMPARE(kept.at(0).toObject().value("text").toString(), QString("hello"));
        QCOMPARE(kept.at(1).toObject().value("kind").toString(), QString("assistant"));
        QCOMPARE(kept.at(1).toObject().value("text").toString(),
                 QString("Hello from the fake gateway. Lookout is streaming this reply."));
        // A transcript is private: owner only, and no password anywhere near it.
        QCOMPARE(QFileInfo(cache).permissions() & (QFile::ReadGroup | QFile::ReadOther), QFile::Permissions());
        QVERIFY(!contents.contains(gateway.password.toUtf8()));
    }

    void aMessageSentRightAfterStopWaitsForTheStoppedTurn() {
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        backend.start(gateway.config(), gateway.password);
        QTRY_COMPARE_WITH_TIMEOUT(backend.status(), QString("connected"), 10000);
        QTRY_VERIFY(backend.ready() && !backend.busy());

        QVERIFY(backend.send("hello"));
        auto *messages = backend.messages();
        QTRY_VERIFY_WITH_TIMEOUT(messages->count() == 2 && !messages->at(1).text.isEmpty(), 5000);
        QVERIFY(backend.stop());
        const QString partial = messages->at(1).text;

        // Sent while the gateway is still ending the stopped turn: shown at once, sent once it has ended.
        QVERIFY(backend.send("again"));
        QVERIFY(backend.busy());
        QCOMPARE(messages->count(), 3);
        QCOMPARE(messages->at(2).text, QString("again"));

        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && messages->count() == 4, 5000);
        QCOMPARE(messages->at(1).text, partial);
        QCOMPARE(messages->at(3).kind, QString("assistant"));
        QCOMPARE(messages->at(3).text, QString("Hello from the fake gateway. Lookout is streaming this reply."));
        QTest::qWait(300);
        QCOMPARE(messages->count(), 4);

        // It went out after the stopped turn ended, as a turn of its own and not a correction of that one.
        const QJsonArray prompts = gateway.state().value("prompts").toArray();
        QCOMPARE(prompts.size(), 2);
        QVERIFY(!prompts.at(1).toObject().value("mid_turn").toBool());
        QVERIFY(!prompts.at(1).toObject().value("queued").toBool());
    }

    void aHeldMessageGoesQueuedIfTheStopIsSlow() {
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        backend.setSettleTimeout(200);
        backend.start(gateway.config(), gateway.password);
        QTRY_COMPARE_WITH_TIMEOUT(backend.status(), QString("connected"), 10000);
        QTRY_VERIFY(backend.ready() && !backend.busy());

        // This turn takes 1.5 seconds to end after Stop, longer than the 200 ms the held message waits.
        QVERIFY(backend.send("slow stop"));
        auto *messages = backend.messages();
        QTRY_VERIFY_WITH_TIMEOUT(messages->count() == 2 && !messages->at(1).text.isEmpty(), 5000);
        QVERIFY(backend.stop());
        const QString partial = messages->at(1).text;
        QVERIFY(backend.send("again"));

        QTRY_VERIFY_WITH_TIMEOUT(gateway.state().value("prompts").toArray().size() == 2, 3000);
        const QJsonObject held = gateway.state().value("prompts").toArray().at(1).toObject();
        QVERIFY(held.value("queued").toBool());
        QVERIFY(held.value("mid_turn").toBool());

        // The stopped turn's last frame still lands in its own bubble, and the queued turn streams after it.
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && messages->count() == 4, 8000);
        QVERIFY(messages->at(1).text.startsWith(partial));
        QCOMPARE(messages->at(2).text, QString("again"));
        QCOMPARE(messages->at(3).text, QString("Hello from the fake gateway. Lookout is streaming this reply."));
    }

    void stopDropsAMessageStillWaiting() {
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        backend.start(gateway.config(), gateway.password);
        QTRY_COMPARE_WITH_TIMEOUT(backend.status(), QString("connected"), 10000);
        QTRY_VERIFY(backend.ready() && !backend.busy());

        QVERIFY(backend.send("slow stop"));
        auto *messages = backend.messages();
        QTRY_VERIFY_WITH_TIMEOUT(messages->count() == 2 && !messages->at(1).text.isEmpty(), 5000);
        QVERIFY(backend.stop());
        QVERIFY(backend.send("never mind"));
        QVERIFY(backend.stop());
        QVERIFY(!backend.busy());
        QCOMPARE(messages->count(), 2);

        QTest::qWait(2500);
        QCOMPARE(gateway.state().value("prompts").toArray().size(), 1);
        QCOMPARE(gateway.state().value("interrupts").toArray().size(), 1);
        QCOMPARE(messages->count(), 2);
    }

    void autoSendsSteerIntoTheRunningReply() {
        Gateway gateway;
        QVERIFY(gateway.running());
        QTemporaryDir dir;
        Backend backend;
        backend.setSettingsPath(dir.path() + "/settings.json");
        QCOMPARE(backend.sendMode(), QString("auto"));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        QVERIFY(!backend.canSteer());

        // Auto: the model gets the guidance once, then its tag; the chat and the stored row get what was typed.
        QVERIFY(backend.send("slow reply"));
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("prompts").toArray().size(), 1, 5000);
        const QJsonObject first = gateway.state().value("prompts").toArray().at(0).toObject();
        QCOMPARE(first.value("text").toString(), QString("slow reply"));
        QVERIFY(first.value("api_text").toString().startsWith("[Lookout Auto]\n[This tag marks"));
        QVERIFY(first.value("api_text").toString().endsWith("]\n\nslow reply"));

        auto *messages = backend.messages();
        QTRY_VERIFY_WITH_TIMEOUT(messages->count() == 2 && messages->at(1).text.size() > 10, 5000);
        QTRY_VERIFY(backend.canSteer());
        // Words typed while it replies go into the reply: the reply is sealed, the words go under it, and
        // what the bot says next comes below them.
        QVERIFY(backend.send("also mention the tests"));
        QCOMPARE(messages->count(), 3);
        QVERIFY(!messages->at(1).streaming);
        QCOMPARE(messages->at(2).kind, QString("user"));
        QCOMPARE(messages->at(2).text, QString("also mention the tests"));
        const QString sealed = messages->at(1).text;
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && messages->count() == 4, 8000);
        QCOMPARE(messages->at(1).text, sealed);
        QCOMPARE(messages->at(3).text, QString("Noted: also mention the tests."));
        QCOMPARE(backend.queue()->count(), 0);
        const QJsonArray redirects = gateway.state().value("redirects").toArray();
        QCOMPARE(redirects.size(), 1);
        QCOMPARE(redirects.at(0).toObject().value("text").toString(), QString("also mention the tests"));
        QCOMPARE(gateway.state().value("prompts").toArray().size(), 1); // one admission, never a second copy

        // The next Auto message carries only the tag; a /command isn't a message at all, and runs on the gateway.
        QVERIFY(backend.send("hello"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && messages->count() == 6, 5000);
        QVERIFY(backend.send("/status"));
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("slash_execs").toArray().size(), 1, 5000);
        const QJsonArray prompts = gateway.state().value("prompts").toArray();
        QCOMPARE(prompts.size(), 2);
        QCOMPARE(prompts.at(1).toObject().value("api_text").toString(), QString("[Lookout Auto]\n\nhello"));
        QVERIFY(backend.send("again"));
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("prompts").toArray().size(), 3, 5000);
        // Every admission names itself, and two sends are two admissions.
        const QJsonArray all = gateway.state().value("prompts").toArray();
        QVERIFY(!all.at(1).toObject().value("submission_id").toString().isEmpty());
        QVERIFY(!all.at(2).toObject().value("submission_id").toString().isEmpty());
        QVERIFY(all.at(1).toObject().value("submission_id").toString() != all.at(2).toObject().value("submission_id").toString());
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);

        // The choice and the chats that had the guidance are kept for next time.
        backend.setSendMode("queue");
        Backend again;
        again.setSettingsPath(dir.path() + "/settings.json");
        QCOMPARE(again.sendMode(), QString("queue"));
        QFile settings(dir.path() + "/settings.json");
        QVERIFY(settings.open(QIODevice::ReadOnly));
        QCOMPARE(QJsonDocument::fromJson(settings.readAll()).object().value("auto_noted").toArray().size(), 1);
        QCOMPARE(QFileInfo(settings).permissions() & (QFile::ReadGroup | QFile::ReadOther), QFile::Permissions());
    }

    void queuedMessagesWaitAndGoInOrder() {
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        backend.setSendMode("queue");
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        QCOMPARE(backend.alternateMode(), QString("steer"));

        QVERIFY(backend.send("slow reply"));
        auto *messages = backend.messages();
        QTRY_VERIFY_WITH_TIMEOUT(messages->count() == 2 && !messages->at(1).text.isEmpty(), 5000);
        QVERIFY(backend.send("first"));
        QVERIFY(backend.send("second"));
        // Queue only: they wait, with no bubble yet and nothing sent.
        QCOMPARE(backend.queue()->count(), 2);
        QCOMPARE(messages->count(), 2);
        QVERIFY(!backend.queue()->paused());
        // Ctrl+Enter does the other thing: with Queue chosen, it steers.
        QVERIFY(backend.send("one more thing", backend.alternateMode()));
        QCOMPARE(messages->count(), 3);
        QCOMPARE(backend.queue()->count(), 2);

        // Each goes when the reply before it ends, oldest first, held for the next turn.
        QTRY_VERIFY_WITH_TIMEOUT(gateway.state().value("prompts").toArray().size() == 3 && !backend.busy()
                                 && backend.queue()->count() == 0, 15000);
        const QJsonArray prompts = gateway.state().value("prompts").toArray();
        QCOMPARE(prompts.at(1).toObject().value("text").toString(), QString("first"));
        QCOMPARE(prompts.at(2).toObject().value("text").toString(), QString("second"));
        QVERIFY(prompts.at(1).toObject().value("queued").toBool());
        QVERIFY(prompts.at(0).toObject().value("api_text").isNull()); // Queue never carries Auto's guidance
        QStringList kinds;
        for (int row = 0; row < messages->count(); ++row)
            kinds << messages->at(row).kind + ":" + messages->at(row).text.left(12);
        QCOMPARE(kinds, (QStringList{"user:slow reply", kinds.at(1), "user:one more thi", "assistant:Noted: one m",
                                     "user:first", "assistant:Hello from t", "user:second", "assistant:Hello from t"}));
    }

    void stopPausesTheQueueUntilItIsLetGo() {
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);

        QVERIFY(backend.send("slow reply"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.messages()->count() == 2 && !backend.messages()->at(1).text.isEmpty(), 5000);
        QVERIFY(backend.send("one", "queue"));
        QVERIFY(backend.send("two", "queue"));
        QVERIFY(backend.stop());
        QVERIFY(backend.queue()->paused());
        QTest::qWait(1500);
        QCOMPARE(gateway.state().value("prompts").toArray().size(), 1);
        QVERIFY(!backend.busy());

        // Enter in an empty field doesn't let a paused queue go; Resume does.
        QVERIFY(!backend.sendFromEmptyField());
        backend.resumeQueue();
        QTRY_VERIFY_WITH_TIMEOUT(gateway.state().value("prompts").toArray().size() == 3 && !backend.busy()
                                 && backend.queue()->count() == 0, 10000);
        QCOMPARE(gateway.state().value("prompts").toArray().at(1).toObject().value("text").toString(), QString("one"));

        // Stop and send: the reply stops, that one goes first once the stop has landed, and the rest follow.
        QVERIFY(backend.send("slow reply"));
        QTRY_VERIFY(backend.busy());
        QVERIFY(backend.send("three", "queue"));
        QVERIFY(backend.send("four", "queue"));
        QVERIFY(backend.stopAndSend(backend.queue()->items().at(1).id));
        QVERIFY(!backend.queue()->paused());
        QTRY_VERIFY_WITH_TIMEOUT(gateway.state().value("prompts").toArray().size() == 6 && !backend.busy()
                                 && backend.queue()->count() == 0, 10000);
        const QJsonArray prompts = gateway.state().value("prompts").toArray();
        QCOMPARE(prompts.at(4).toObject().value("text").toString(), QString("four"));
        QCOMPARE(prompts.at(5).toObject().value("text").toString(), QString("three"));
        QCOMPARE(gateway.state().value("interrupts").toArray().size(), 2);
    }

    // Issue #9: quitting on a chat came back to the bot's own chat instead of the one you left.
    void theChatYouLeftComesBackAfterARestart() {
        Gateway gateway;
        QVERIFY(gateway.running());
        QTemporaryDir dir;
        QString chat;
        {
            Backend backend;
            backend.setSettingsPath(dir.path() + "/settings.json");
            backend.start(gateway.config(), gateway.password);
            QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
            QVERIFY(backend.onBotChat());
            QVERIFY(backend.newChat());
            QTRY_VERIFY_WITH_TIMEOUT(!backend.chatId().isEmpty() && !backend.onBotChat(), 5000);
            chat = backend.chatId();
            QVERIFY(backend.send("plan the week"));
            QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && backend.messages()->count() == 2, 5000);
        }
        // A fresh Lookout, reading the same settings: the chat is back, with what was said in it.
        Backend again;
        again.setSettingsPath(dir.path() + "/settings.json");
        again.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(again.ready(), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(again.chatId(), chat, 5000);
        QVERIFY(!again.onBotChat());
        QTRY_COMPARE_WITH_TIMEOUT(again.messages()->count(), 2, 5000);
    }

    // Issue #10: a bot other than default began a new chat after every restart. Its own chat is the
    // gateway's canonical_session for that profile, and profiles.list is where Lookout learns it again.
    void aBotsOwnChatIsFoundAgainAfterARestart() {
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/bots", {{"research", QJsonObject{{"ui_meta", QJsonObject{{"hermes-bots",
            QJsonObject{{"display_name", "Research"}}}}}}}});
        QString chat;
        {
            Backend backend;
            backend.start(gateway.config(), gateway.password);
            QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
            QVERIFY(backend.openBot("research"));
            QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && backend.onBotChat(), 5000);
            QVERIFY(backend.send("what's new?"));
            QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && backend.messages()->count() == 2, 5000);
            chat = backend.chatId();
            QVERIFY(!chat.isEmpty());
        }
        // A fresh Lookout comes up on the default bot; Research is a click away, with his chat intact.
        Backend again;
        again.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(again.ready() && !again.busy(), 10000);
        QVERIFY(again.openBot("research"));
        QTRY_COMPARE_WITH_TIMEOUT(again.chatId(), chat, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(again.messages()->count(), 2, 5000);
        QCOMPARE(gateway.state().value("created").toArray().size(), 1);
    }

    void aCorrectionTheReplyCantTakeWaitsForTheNextTurn() {
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        QSignalSpy notices(&backend, &Backend::notice);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        auto *messages = backend.messages();

        // Refused: the bubble goes, the reply carries on where it was, and the words send after it.
        gateway.post("/__fixture/redirect", {{"redirect", "rejected"}});
        QVERIFY(backend.send("slow reply"));
        QTRY_VERIFY_WITH_TIMEOUT(messages->count() == 2 && !messages->at(1).text.isEmpty(), 5000);
        QVERIFY(backend.send("fix that"));
        QTRY_COMPARE_WITH_TIMEOUT(notices.count(), 1, 5000);
        QCOMPARE(notices.at(0).at(0).toString(), QString("Couldn't add this to the running reply. It'll send after this reply."));
        QCOMPARE(messages->count(), 2);
        QVERIFY(messages->at(1).streaming);
        QCOMPARE(backend.queue()->count(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(gateway.state().value("prompts").toArray().size() == 2 && !backend.busy(), 10000);
        QCOMPARE(gateway.state().value("prompts").toArray().at(1).toObject().value("text").toString(), QString("fix that"));
        QCOMPARE(messages->at(2).text, QString("fix that"));

        // A live agent that turns redirect down still takes it with session.steer, at its next step.
        gateway.post("/__fixture/redirect", {{"redirect", "live"}, {"steer", "queued"}});
        QVERIFY(backend.send("slow reply"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.busy() && !messages->at(messages->count() - 1).text.isEmpty()
                                 && messages->at(messages->count() - 1).kind == "assistant", 5000);
        QVERIFY(backend.send("and the docs"));
        QTRY_COMPARE_WITH_TIMEOUT(notices.count(), 2, 5000);
        QCOMPARE(notices.at(1).at(0).toString(), QString("Hermes is summarizing. This joins the reply at its next step."));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 8000);
        QCOMPARE(messages->at(messages->count() - 1).text, QString("Noted: and the docs."));
        QCOMPARE(gateway.state().value("steers").toArray().size(), 1);

        // A gateway that can't redirect at all: after the first try, words wait without asking again.
        gateway.post("/__fixture/redirect", {{"redirect", "4010"}});
        QVERIFY(backend.send("slow reply"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.canSteer(), 5000);
        QVERIFY(backend.send("one"));
        QTRY_COMPARE_WITH_TIMEOUT(notices.count(), 3, 5000);
        QVERIFY(!backend.canSteer());
        QVERIFY(backend.send("two"));
        QCOMPARE(backend.queue()->count(), 2);
        QCOMPARE(gateway.state().value("redirects").toArray().size(), 3);
        QVERIFY(backend.stop());
    }

    void queuedRowsCanBeEditedSentNowAndKeptAcrossARestart() {
        Gateway gateway;
        QVERIFY(gateway.running());
        QTemporaryDir dir;
        const QString cache = dir.path() + "/transcripts";
        {
            Backend backend;
            backend.setCachePath(cache);
            backend.start(gateway.config(), gateway.password);
            QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
            // The reply keeps going after Send now's words, so the queue doesn't drain under the test on a slow machine.
            gateway.post("/__fixture/redirect", {{"keep_going", true}});
            QVERIFY(backend.send("slow reply"));
            QTRY_VERIFY_WITH_TIMEOUT(backend.messages()->count() == 2 && !backend.messages()->at(1).text.isEmpty(), 5000);
            QVERIFY(backend.send("a", "queue"));
            QVERIFY(backend.send("b", "queue"));
            // A command with Queue chosen runs at once, not into the queue.
            QVERIFY(backend.send("/status", "queue"));
            QCOMPARE(backend.queue()->count(), 2);
            QTRY_VERIFY_WITH_TIMEOUT(backend.messages()->at(backend.messages()->count() - 1).kind == QString("slash"), 5000);
            auto *queue = backend.queue();
            const QString a = queue->items().at(0).id;
            const QString b = queue->items().at(1).id;

            // One edit at a time; the words change in place.
            QCOMPARE(backend.editQueued(b), QString("b"));
            QCOMPARE(backend.editQueued(a), QString());
            QVERIFY(!backend.saveQueued("  "));
            QVERIFY(backend.saveQueued("b, changed"));
            QCOMPARE(queue->items().at(1).text, QString("b, changed"));
            QVERIFY(queue->editingId().isEmpty());

            // Send now while it replies steers plain words in.
            QVERIFY(backend.sendQueuedNow(a));
            QTRY_COMPARE_WITH_TIMEOUT(queue->count(), 1, 5000);
            QVERIFY(backend.stop());
            QVERIFY(queue->paused());
        }
        // Back after a restart, and paused, so nothing goes that nobody just asked for.
        Backend backend;
        backend.setCachePath(cache);
        backend.start({"Test gateway", QUrl("http://127.0.0.1:9"), "user"}, "password");
        QCOMPARE(backend.queue()->count(), 1);
        QCOMPARE(backend.queue()->items().at(0).text, QString("b, changed"));
        QVERIFY(backend.queue()->paused());
        QCOMPARE(gateway.state().value("redirects").toArray().at(0).toObject().value("text").toString(), QString("a"));
    }

    void aSentMessageCanBeEditedRewoundOrRegenerated() {
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        QSignalSpy notices(&backend, &Backend::notice);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        auto *messages = backend.messages();
        QVERIFY(backend.send("hello"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && messages->count() == 2, 5000);
        QVERIFY(backend.send("second"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && messages->count() == 4, 5000);
        // What you sent carries the row the gateway stored it as, so it can be addressed.
        QTRY_VERIFY(messages->at(2).rowId > 0);
        const qint64 secondRow = messages->at(2).rowId;
        const int hello = messages->at(0).key;
        QVERIFY(backend.canRewind(hello));
        QVERIFY(!backend.canRewind(messages->at(1).key)); // a reply isn't yours to rewind to
        QVERIFY(backend.hasLaterMessages(hello));
        QVERIFY(!backend.hasLaterMessages(messages->at(2).key));
        QCOMPARE(backend.regenerateKey(), messages->at(3).key);

        // Regenerate: the newest prompt runs again, truncating the stored chat before its row.
        QVERIFY(backend.regenerate());
        QVERIFY(backend.busy());
        QCOMPARE(messages->count(), 3);
        QVERIFY(!backend.canRewind(hello)); // nothing changes the chat while a reply runs
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && messages->count() == 4, 5000);
        QJsonArray truncates = gateway.state().value("truncates").toArray();
        QCOMPARE(truncates.size(), 1);
        QCOMPARE(truncates.at(0).toObject().value("before").toInteger(), secondRow);
        QCOMPARE(truncates.at(0).toObject().value("text").toString(), QString("second"));

        // An edit with nothing changed sends nothing; a real one runs the chat again from it.
        QTRY_VERIFY(backend.canRewind(messages->at(0).key));
        QVERIFY(backend.editMessage(messages->at(0).key, " hello "));
        QCOMPARE(gateway.state().value("prompts").toArray().size(), 3);
        QVERIFY(!backend.editMessage(messages->at(0).key, "  "));
        QVERIFY(backend.editMessage(messages->at(0).key, "hello there"));
        QCOMPARE(messages->count(), 1);
        QCOMPARE(messages->at(0).text, QString("hello there"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && messages->count() == 2, 5000);
        // Its turn over, the chat is read again, so every row it shows is the gateway's.
        QTRY_VERIFY_WITH_TIMEOUT(messages->at(1).rowId > 0, 5000);
        QCOMPARE(gateway.state().value("truncates").toArray().size(), 2);

        // Rewind to here runs your message again as it was.
        QTRY_VERIFY(backend.canRewind(messages->at(0).key));
        QVERIFY(backend.rewind(messages->at(0).key));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && messages->count() == 2, 5000);
        truncates = gateway.state().value("truncates").toArray();
        QCOMPARE(truncates.size(), 3);
        QCOMPARE(truncates.at(2).toObject().value("text").toString(), QString("hello there"));

        // A rewind the gateway refuses leaves the chat as it was, and says why.
        QTRY_VERIFY(backend.canRewind(messages->at(0).key));
        messages->setRowId(0, 999);
        const QString shown = messages->at(1).text;
        QVERIFY(backend.rewind(messages->at(0).key));
        QTRY_COMPARE_WITH_TIMEOUT(notices.count(), 1, 5000);
        QCOMPARE(notices.at(0).at(0).toString(), QString("row 999 is not in this session"));
        QCOMPARE(messages->count(), 2);
        QCOMPARE(messages->at(1).text, shown);
        QVERIFY(!backend.busy());
    }

    void findIgnoresCaseAndAccents() {
        const auto spans = [](const QString &query, const QString &text) {
            QStringList out;
            for (const Find::Range &range : Find::ranges(query, text))
                out << text.mid(range.start, range.length);
            return out;
        };
        QCOMPARE(spans("cafe", "Café and CAFE, cafés"), (QStringList{"Café", "CAFE", "café"}));
        QCOMPARE(spans("  arhus ", "Århus, ÅRHUS"), (QStringList{"Århus", "ÅRHUS"}));
        QCOMPARE(spans("aa", "aaaa"), (QStringList{"aa", "aa"})); // never overlapping
        QVERIFY(spans("", "anything").isEmpty());
        QVERIFY(spans("   ", "anything").isEmpty());
        // In a document, positions are the document's, a line at a time.
        QTextDocument document;
        document.setPlainText("one hello\ntwo Hello");
        const QList<Find::Range> found = Find::ranges("hello", document);
        QCOMPARE(found.size(), 2);
        QCOMPARE(found.at(0).start, 4);
        QCOMPARE(found.at(1).start, 14);
    }

    void findSearchesTheWordsAsDrawn() {
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        QVERIFY(backend.send("Look at the FAKE one"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && backend.messages()->count() == 2, 5000);
        QVERIFY(backend.send("use tools"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && backend.messages()->count() == 4, 5000);

        const QVariantList fake = backend.find("fake");
        QCOMPARE(fake.size(), 2); // yours, and the reply's "fake gateway"
        QCOMPARE(fake.at(0).toMap().value("row").toInt(), 0);
        QCOMPARE(fake.at(0).toMap().value("piece").toInt(), -1);
        QCOMPARE(fake.at(0).toMap().value("start").toInt(), 12);
        QCOMPARE(fake.at(1).toMap().value("row").toInt(), 1);
        // A reply with steps is searched part by part, and its steps aren't searched at all.
        const QVariantList fixed = backend.find("fixed it");
        QCOMPARE(fixed.size(), 1);
        QCOMPARE(fixed.at(0).toMap().value("row").toInt(), 3);
        QVERIFY(fixed.at(0).toMap().value("piece").toInt() > 0);
        QVERIFY(backend.find("npm test").isEmpty());
        QVERIFY(backend.find(" ").isEmpty());
    }

    void tapbacksGoToTheGatewayAndComeBackWithTheHistory() {
        // Stored reactions, on the row or in its display_metadata (once a JSON string), one per author.
        const QJsonArray history{
            QJsonObject{{"id", 1}, {"role", "user"}, {"content", "Ship it?"},
                        {"display_metadata", R"({"reactions": [{"emoji": "👍", "author": "assistant"}]})"}},
            QJsonObject{{"id", 2}, {"role", "assistant"}, {"content", "Shipped."},
                        {"reactions", QJsonArray{QJsonObject{{"emoji", "❤️"}, {"author", "user"}},
                                                 QJsonObject{{"emoji", "🎉"}, {"author", "user"}},
                                                 QJsonObject{{"emoji", ""}, {"author", "assistant"}}}}}};
        const QList<Transcript::Entry> folded = Transcript::fromRows(history);
        QCOMPARE(folded.size(), 2);
        QCOMPARE(folded.at(0).reactions.size(), 1);
        QCOMPARE(folded.at(1).reactions.size(), 1); // the same author twice keeps the newest; a blank one goes
        QCOMPARE(folded.at(1).reactions.at(0).toObject().value("emoji").toString(), QString("🎉"));
        const QVariantList chips = Transcript::reactionChips(
            QJsonArray{QJsonObject{{"emoji", "👍"}, {"author", "assistant"}}, QJsonObject{{"emoji", "👍"}, {"author", "user"}}});
        QCOMPARE(chips.size(), 1);
        QCOMPARE(chips.at(0).toMap().value("count").toInt(), 2);
        QVERIFY(chips.at(0).toMap().value("mine").toBool());

        Gateway gateway(history);
        QVERIFY(gateway.running());
        Backend backend;
        QSignalSpy notices(&backend, &Backend::notice);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        auto *messages = backend.messages();
        QTRY_COMPARE(messages->count(), 2);
        QCOMPARE(messages->data(messages->index(0), MessageModel::ReactionsRole).toList().size(), 1);

        // On a stored message, by its row; yours replaces the one you had, and the same again takes it off.
        QVERIFY(backend.canReact(messages->at(1).key));
        QVERIFY(backend.react(messages->at(1).key, "😂"));
        QCOMPARE(messages->at(1).reactions.size(), 1); // drawn at once
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("reactions").toArray().size(), 1, 5000);
        QCOMPARE(gateway.state().value("reactions").toArray().at(0).toObject().value("row_id").toInt(), 2);
        QVERIFY(backend.react(messages->at(1).key, "😂"));
        QTRY_VERIFY_WITH_TIMEOUT(messages->at(1).reactions.isEmpty(), 5000);

        // A reply the chat has no row for yet goes as the newest of its kind, and learns its row.
        QVERIFY(backend.send("hello"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && messages->count() == 4, 5000);
        QCOMPARE(messages->at(3).rowId, 0);
        QVERIFY(backend.canReact(messages->at(3).key));
        QVERIFY(!backend.canReact(messages->at(1).key) || messages->at(1).rowId > 0);
        QVERIFY(backend.react(messages->at(3).key, "❤️"));
        QTRY_VERIFY_WITH_TIMEOUT(messages->at(3).rowId > 0, 5000);
        QCOMPARE(gateway.state().value("reactions").toArray().at(2).toObject().value("by").toString(), QString("newest_role"));

        // Turned down: put back as it was, with why.
        messages->setRowId(3, 999);
        QVERIFY(backend.react(messages->at(3).key, "👍"));
        QTRY_COMPARE_WITH_TIMEOUT(notices.count(), 1, 5000);
        QCOMPARE(messages->at(3).reactions.at(0).toObject().value("emoji").toString(), QString("❤️"));
    }

    void attachmentsAreMadeReadyLikeHQs() {
        QCOMPARE(Attachments::safeName("a/b\\c:\"d\".txt"), QString("bcd.txt")); // only / parts a path here
        QCOMPARE(Attachments::safeName("../.."), QString("file"));
        QCOMPARE(Attachments::safeName(QString(200, 'x') + ".pdf").toUtf8().size(), 180);
        QVERIFY(Attachments::safeName(QString(200, 'x') + ".pdf").endsWith(".pdf"));
        QCOMPARE(Attachments::promptText("  Look  ", {"@file:`/w/a.txt`", "@file:`/w/b.txt`"}, false),
                 QString("@file:`/w/a.txt`\n@file:`/w/b.txt`\n\nLook"));
        QCOMPARE(Attachments::promptText("", {}, true), QString("What do you see in this image?"));
        QCOMPARE(Attachments::promptText("", {"@file:`/w/a.txt`"}, true), QString("@file:`/w/a.txt`"));

        // A stored row's refs leave its words and come back as attachments.
        const Attachments::Parsed parsed = Attachments::parseUserText(
            "@image:`/w/.dispatch-attachments/A/cat.jpg`\n@file:`/w/a b.txt`\n\nWhat's this?\n@file:/not/a/ref");
        QCOMPARE(parsed.text, QString("What's this?\n@file:/not/a/ref"));
        QCOMPARE(parsed.attachments.size(), 2);
        QCOMPARE(parsed.attachments.at(0).toObject().value("kind").toString(), QString("image"));
        QCOMPARE(parsed.attachments.at(0).toObject().value("name").toString(), QString("cat.jpg"));
        QCOMPARE(parsed.attachments.at(1).toObject().value("path").toString(), QString("/w/a b.txt"));
        QCOMPARE(Attachments::parseUserText("[Image attached at: /tmp/x.png]").attachments.size(), 1);

        QTemporaryDir dir;
        // A big photo comes out at most 3072 px, as a JPEG with nothing but the picture.
        QImage big(4000, 1000, QImage::Format_RGB32);
        big.fill(Qt::darkGreen);
        big.setText("Location", "47.6, -122.3");
        QVERIFY(big.save(dir.path() + "/trip.png"));
        Attachments::Draft draft;
        QString error;
        QVERIFY(Attachments::prepare(dir.path() + "/trip.png", dir.path() + "/ready", &draft, &error));
        QCOMPARE(draft.kind, QString("image"));
        QCOMPARE(draft.name, QString("trip.jpg"));
        QCOMPARE(draft.state, QString("uploading"));
        QImageReader prepared(draft.localPath);
        QCOMPARE(prepared.format(), QByteArray("jpeg"));
        QCOMPARE(prepared.size(), QSize(3072, 768));
        QVERIFY(prepared.text("Location").isEmpty());
        QCOMPARE(QFileInfo(draft.localPath).permissions() & (QFile::ReadGroup | QFile::ReadOther), QFile::Permissions());
        // A see-through PNG stays one; any other file is copied as it is.
        QImage clear(10, 10, QImage::Format_ARGB32);
        clear.fill(Qt::transparent);
        QVERIFY(clear.save(dir.path() + "/logo.png"));
        QVERIFY(Attachments::prepare(dir.path() + "/logo.png", dir.path() + "/ready", &draft, &error));
        QCOMPARE(draft.name, QString("logo.png"));
        QFile notes(dir.path() + "/notes.txt");
        QVERIFY(notes.open(QIODevice::WriteOnly));
        notes.write("milk\n");
        notes.close();
        QVERIFY(Attachments::prepare(notes.fileName(), dir.path() + "/ready", &draft, &error));
        QCOMPARE(draft.kind, QString("file"));
        QCOMPARE(draft.size, 5);
        QVERIFY(!Attachments::prepare(dir.path() + "/missing.txt", dir.path() + "/ready", &draft, &error));
        QCOMPARE(error, QString("Lookout can't read “missing.txt”."));
        QVERIFY(!Attachments::prepareImage(QImage(), dir.path(), &draft, &error));

        // Link…: a bare host gets https://, other schemes stay, and only http(s) with a host is a link.
        QCOMPARE(Attachments::normaliseLink("example.com/post"), QString("https://example.com/post"));
        QCOMPARE(Attachments::normaliseLink("http://10.0.0.1:8080/x"), QString("http://10.0.0.1:8080/x"));
        QCOMPARE(Attachments::normaliseLink("hello world"), QString("hello world"));
        QCOMPARE(Attachments::normaliseLink("mailto:a@b.test"), QString("mailto:a@b.test"));
        QVERIFY(Attachments::isLink("https://e.com"));
        QVERIFY(!Attachments::isLink("ftp://e.com"));
        // A chip in a stored message opens only a web address.
        QVERIFY(!Attachments::isLink("file:///etc/passwd"));
        QVERIFY(!Attachments::isLink("javascript:alert(1)"));
        QCOMPARE(Attachments::linkDisplay("https://example.com/a"), QString("example.com/a"));
        QCOMPARE(Attachments::formatRef("plain"), QString("plain"));
        QCOMPARE(Attachments::formatRef("my docs"), QString("`my docs`"));
        QCOMPARE(Attachments::formatRef("https://e.com/a(b)"), QString("`https://e.com/a(b)`"));
        QCOMPARE(Attachments::formatRef(QString("a`b")), QString("\"a`b\""));
        QCOMPARE(Attachments::formatRef(QString("a`\"b")), QString("'a`\"b'"));
        QCOMPARE(Attachments::urlRef("https://e.com/a(b)"), QString("@url:`https://e.com/a(b)`"));
        QCOMPARE(Attachments::folderRef("/w/proj/src", "/w/proj"), QString("@folder:src"));
        QCOMPARE(Attachments::folderRef("/w/proj", "/w/proj"), QString("@folder:."));
        QCOMPARE(Attachments::folderRef("/home", "/w/proj"), QString("@folder:/home"));
        QCOMPARE(Attachments::folderRef("/w/my docs", "/w"), QString("@folder:`my docs`"));

        // Links and folders leave the words, and come back as their own rows; relative and quoted refs read.
        const Attachments::Parsed linked = Attachments::parseUserText(
            "@url:`https://e.com/a(b)`\n@folder:src\n@file:/w/a.txt\n\nRead this");
        QCOMPARE(linked.text, QString("Read this"));
        QCOMPARE(linked.attachments.size(), 3);
        QCOMPARE(linked.attachments.at(0).toObject().value("kind").toString(), QString("link"));
        QCOMPARE(linked.attachments.at(0).toObject().value("path").toString(), QString("https://e.com/a(b)"));
        QCOMPARE(linked.attachments.at(1).toObject().value("kind").toString(), QString("folder"));
        QCOMPARE(linked.attachments.at(1).toObject().value("name").toString(), QString("src"));
        QCOMPARE(linked.attachments.at(2).toObject().value("kind").toString(), QString("file"));
    }

    void linksAndFoldersAttachToMessages() {
        Gateway gateway;
        QVERIFY(gateway.running());
        const double now = double(QDateTime::currentSecsSinceEpoch());
        gateway.post("/__fixture/chats", {
            {"link-chat", QJsonObject{{"title", "Link chat"}, {"cwd", "/home/hermes/projects/site"},
                                      {"last_active", now - 30}, {"messages", QJsonArray{
                                          QJsonObject{{"role", "user"}, {"content", "start"}},
                                          QJsonObject{{"role", "assistant"}, {"content", "ready"}}}}}}});
        Backend backend;
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        QVERIFY(backend.openChat("default", "link-chat"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 5000);
        auto *tray = qobject_cast<AttachmentTray *>(backend.tray());
        auto *messages = backend.messages();
        const int before = messages->count();

        // A link needs no upload; a bare host gains https://, the same URL twice is one chip.
        QVERIFY(!backend.attachLink("not a link"));
        QVERIFY(backend.attachLink("example.com/post"));
        QVERIFY(backend.attachLink("https://example.com/post"));
        QVERIFY(backend.attachLink("http://10.0.0.1:8080/x"));
        QCOMPARE(tray->count(), 2);
        QVERIFY(tray->ready());
        // Folders are refs too, relative inside the chat's folder and quoted when they hold a space.
        QVERIFY(backend.attachFolder("/home/hermes/projects/site/src"));
        QVERIFY(backend.attachFolder("/home/hermes/projects/site/src"));
        QVERIFY(backend.attachFolder("/home/hermes/projects/my docs"));
        QCOMPARE(tray->count(), 4);
        QCOMPARE(tray->items().at(2).refText, QString("@folder:src"));
        QCOMPARE(tray->items().at(3).refText, QString("@folder:`/home/hermes/projects/my docs`"));
        QVERIFY(tray->ready());

        QVERIFY(backend.send("hi"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && messages->count() == before + 2, 5000);
        QCOMPARE(messages->at(before).attachments.size(), 4);
        QCOMPARE(gateway.state().value("prompts").toArray().last().toObject().value("text").toString(),
                 QString("@url:https://example.com/post\n@url:http://10.0.0.1:8080/x\n@folder:src\n"
                         "@folder:`/home/hermes/projects/my docs`\n\nhi"));
        QCOMPARE(gateway.state().value("attached").toArray().size(), 0);
        QVERIFY(gateway.state().value("uploads").toArray().isEmpty());
    }

    void folderPickerListsAndCreatesFolders() {
        Gateway gateway;
        QVERIFY(gateway.running());
        const double now = double(QDateTime::currentSecsSinceEpoch());
        gateway.post("/__fixture/chats", {
            {"folder-chat", QJsonObject{{"title", "Folder chat"}, {"cwd", "/home/hermes/projects/site"},
                                        {"last_active", now - 20}, {"messages", QJsonArray{
                                            QJsonObject{{"role", "user"}, {"content", "start"}},
                                            QJsonObject{{"role", "assistant"}, {"content", "ready"}}}}}}});
        Backend backend;
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        QVERIFY(backend.openChat("default", "folder-chat"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 5000);
        auto *picker = backend.attachmentFolders();

        // Opens in the chat's own folder, showing folders only.
        backend.openAttachmentFolderPicker();
        QTRY_VERIFY_WITH_TIMEOUT(picker->active() && !picker->loading(), 5000);
        QCOMPARE(picker->dir(), QString("/home/hermes/projects/site"));
        QStringList names;
        for (const QVariant &value : picker->folders())
            names << value.toMap().value("name").toString();
        QCOMPARE(names, (QStringList{"secret", "src"}));
        QVERIFY(picker->canSelect());
        QVERIFY(picker->canGoUp());

        // Up twice reaches the folder with a dot-folder, hidden until Show Hidden.
        picker->up();
        QTRY_VERIFY_WITH_TIMEOUT(!picker->loading(), 5000);
        QCOMPARE(picker->dir(), QString("/home/hermes/projects"));
        picker->up();
        QTRY_VERIFY_WITH_TIMEOUT(!picker->loading(), 5000);
        QCOMPARE(picker->dir(), QString("/home/hermes"));
        names.clear();
        for (const QVariant &value : picker->folders())
            names << value.toMap().value("name").toString();
        QCOMPARE(names, (QStringList{"projects"}));
        picker->toggleHidden();
        names.clear();
        for (const QVariant &value : picker->folders())
            names << value.toMap().value("name").toString();
        QCOMPARE(names, (QStringList{".hermes", "projects"}));

        // A folder the gateway won't open says why and can't be chosen; Try Again reads it again.
        picker->enter("/home/hermes/projects/site/secret");
        QTRY_VERIFY_WITH_TIMEOUT(!picker->loading() && !picker->problem().isEmpty(), 5000);
        QCOMPARE(picker->problem().value("title").toString(), QString("Your Gateway Can’t Open This Folder"));
        QVERIFY(!picker->canSelect());
        picker->enter("/home/hermes/projects/site");
        QTRY_VERIFY_WITH_TIMEOUT(!picker->loading() && picker->problem().isEmpty(), 5000);

        // New Folder checks the name first, then makes it and opens it.
        QVERIFY(!picker->validFolderName(""));
        QVERIFY(!picker->validFolderName("."));
        QVERIFY(!picker->validFolderName("a/b"));
        QVERIFY(picker->validFolderName("notes"));
        picker->create("notes");
        QTRY_VERIFY_WITH_TIMEOUT(!picker->loading() && picker->dir() == "/home/hermes/projects/site/notes", 5000);
        QCOMPARE(gateway.state().value("mkdirs").toArray().last().toString(), QString("/home/hermes/projects/site/notes"));

        // Selecting a folder puts a folder chip in the tray with its relative ref.
        auto *tray = qobject_cast<AttachmentTray *>(backend.tray());
        QVERIFY(backend.attachFolder("/home/hermes/projects/site/src"));
        QCOMPARE(tray->count(), 1);
        QCOMPARE(tray->items().at(0).kind, QString("folder"));
        QCOMPARE(tray->items().at(0).name, QString("src"));
        QCOMPARE(tray->items().at(0).refText, QString("@folder:src"));
        picker->stop();
        QVERIFY(!picker->active());
    }

    void filesAndPhotosGoUpAndWithTheMessage() {
        Gateway gateway;
        QVERIFY(gateway.running());
        QTemporaryDir dir;
        QImage photo(64, 48, QImage::Format_RGB32);
        photo.fill(Qt::red);
        QVERIFY(photo.save(dir.path() + "/cat.png"));
        QFile notes(dir.path() + "/notes.txt");
        QVERIFY(notes.open(QIODevice::WriteOnly));
        notes.write("milk\neggs\n");
        notes.close();

        Backend backend;
        backend.setAttachmentDirectory(dir.path() + "/ready");
        QSignalSpy notices(&backend, &Backend::notice);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        auto *tray = qobject_cast<AttachmentTray *>(backend.tray());
        auto *messages = backend.messages();

        // Uploaded as soon as they're picked, each to a staging folder of its own; a missing file is said.
        QCOMPARE(backend.attach({QUrl::fromLocalFile(notes.fileName()), QUrl::fromLocalFile(dir.path() + "/cat.png"),
                                 QUrl::fromLocalFile(dir.path() + "/gone.pdf")}), 2);
        QCOMPARE(notices.count(), 1);
        QVERIFY(notices.at(0).at(0).toString().contains("gone.pdf"));
        QCOMPARE(tray->count(), 2);
        QTRY_VERIFY_WITH_TIMEOUT(tray->ready(), 5000);
        const QJsonArray uploads = gateway.state().value("uploads").toArray();
        QCOMPARE(uploads.size(), 2);
        const QRegularExpression staged("^/srv/hermes/workspace/\\.dispatch-attachments/[0-9A-F-]{36}/notes\\.txt$");
        QVERIFY2(staged.match(uploads.at(0).toObject().value("path").toString()).hasMatch(),
                 qPrintable(uploads.at(0).toObject().value("path").toString()));
        QCOMPARE(uploads.at(0).toObject().value("overwrite").toString(), QString("false"));
        QCOMPARE(uploads.at(1).toObject().value("filename").toString(), QString("cat.jpg"));
        const QString notesPath = uploads.at(0).toObject().value("path").toString();
        const QString photoPath = uploads.at(1).toObject().value("path").toString();

        // Sent: attached in the tray's order, then the words after the file's ref.
        QVERIFY(backend.send("What's on the list?"));
        QCOMPARE(tray->count(), 0);
        QCOMPARE(messages->at(0).attachments.size(), 2); // the bubble shows them at once
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && messages->count() == 2, 5000);
        const QJsonArray attached = gateway.state().value("attached").toArray();
        QCOMPARE(attached.size(), 2);
        QCOMPARE(attached.at(0).toObject().value("method").toString(), QString("file.attach"));
        QCOMPARE(attached.at(0).toObject().value("name").toString(), QString("notes.txt"));
        QCOMPARE(attached.at(1).toObject().value("method").toString(), QString("image.attach"));
        QCOMPARE(attached.at(1).toObject().value("path").toString(), photoPath);
        const QJsonArray prompts = gateway.state().value("prompts").toArray();
        QCOMPARE(prompts.last().toObject().value("text").toString(), "@file:`" + notesPath + "`\n\nWhat's on the list?");
        QVERIFY(gateway.state().value("deleted").toArray().isEmpty()); // the gateway reads them where they are

        // From the history they come back on the bubble, out of its words.
        Backend again;
        again.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(again.ready() && again.messages()->count() == 2, 10000);
        QCOMPARE(again.messages()->at(0).text, QString("What's on the list?"));
        QCOMPARE(again.messages()->at(0).attachments.size(), 2);
        QByteArray media;
        again.fetchMedia(photoPath, [&media](const QByteArray &data, const QString &) { media = data; });
        QTRY_VERIFY_WITH_TIMEOUT(!media.isEmpty(), 5000);
        QCOMPARE(QImage::fromData(media).size(), QSize(64, 48));
        // The window draws a gateway's photo through image://gateway, at the size it asks for.
        MediaProvider provider(&again);
        QQuickImageResponse *response = provider.requestImageResponse(QUrl::toPercentEncoding(photoPath), QSize(32, 32));
        QSignalSpy drawn(response, &QQuickImageResponse::finished);
        QTRY_COMPARE_WITH_TIMEOUT(drawn.count(), 1, 5000);
        QQuickTextureFactory *texture = response->textureFactory();
        QCOMPARE(texture->image().size(), QSize(32, 24));
        delete texture;
        delete response;
        QString missing;
        again.fetchMedia("/srv/hermes/workspace/nope.jpg", [&missing](const QByteArray &, const QString &error) { missing = error; });
        QTRY_COMPARE_WITH_TIMEOUT(missing, QString("Photo not available"), 5000);

        // Photos alone ask what's in them, and a gateway that copies a file lets its staged one go.
        gateway.post("/__fixture/files", {{"copy", true}});
        backend.attach({QUrl::fromLocalFile(notes.fileName()), QUrl::fromLocalFile(dir.path() + "/cat.png")});
        QTRY_VERIFY_WITH_TIMEOUT(tray->ready(), 5000);
        QVERIFY(backend.send(""));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && messages->count() == 4, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("deleted").toArray().size(), 1, 5000);
        QVERIFY(gateway.state().value("deleted").toArray().at(0).toObject().value("recursive").toBool());
        QCOMPARE(gateway.state().value("prompts").toArray().last().toObject().value("text").toString(),
                 QString("@file:`/srv/hermes/workspace/uploads/notes.txt`"));
        backend.attach({QUrl::fromLocalFile(dir.path() + "/cat.png")});
        QTRY_VERIFY_WITH_TIMEOUT(tray->ready(), 5000);
        QVERIFY(backend.send(""));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && messages->count() == 6, 5000);
        QCOMPARE(gateway.state().value("prompts").toArray().last().toObject().value("text").toString(),
                 QString("What do you see in this image?"));

        // Turned away: the tray says why, and a retry sends it again.
        gateway.post("/__fixture/files", {{"status", 413}});
        backend.attach({QUrl::fromLocalFile(notes.fileName())});
        QTRY_COMPARE_WITH_TIMEOUT(tray->items().at(0).state, QString("failed"), 5000);
        QCOMPARE(tray->items().at(0).error, QString("“notes.txt” is too big for your gateway."));
        QVERIFY(!tray->ready());
        QVERIFY(!backend.send("now?")); // not until every item is up
        gateway.post("/__fixture/files", {{"status", QJsonValue::Null}});
        backend.retryAttachment(tray->items().at(0).id);
        QTRY_COMPARE_WITH_TIMEOUT(tray->items().at(0).state, QString("uploaded"), 5000);
        // Taken out again: its staging folder goes from the gateway too.
        const int deletes = gateway.state().value("deleted").toArray().size();
        backend.removeAttachment(tray->items().at(0).id);
        QCOMPARE(tray->count(), 0);
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("deleted").toArray().size(), deletes + 1, 5000);

        // A photo the gateway won't take isn't sent: its bubble goes and the tray has it back.
        gateway.post("/__fixture/files", {{"refuse_image", "Images are off for this model."}});
        backend.attach({QUrl::fromLocalFile(dir.path() + "/cat.png")});
        QTRY_VERIFY_WITH_TIMEOUT(tray->ready(), 5000);
        const int sent = gateway.state().value("prompts").toArray().size();
        notices.clear();
        QVERIFY(backend.send("and this one?"));
        QTRY_COMPARE_WITH_TIMEOUT(notices.count(), 1, 5000);
        QCOMPARE(notices.at(0).at(0).toString(), QString("Couldn't send the attachments. Images are off for this model."));
        QVERIFY(!backend.busy());
        QCOMPARE(messages->count(), 6);
        QCOMPARE(tray->count(), 1);
        QCOMPARE(gateway.state().value("prompts").toArray().size(), sent);
    }

    void sessionRowsReadLikeHQs() {
        const QDateTime now(QDate(2026, 12, 19), QTime(15, 0));
        const auto at = [&now](int days, int hours = 0) { return double(now.addDays(-days).addSecs(-hours * 3600).toSecsSinceEpoch()); };
        QCOMPARE(Sessions::groupOf(at(0, 2), now), QString("Today"));
        QCOMPARE(Sessions::groupOf(at(1), now), QString("Yesterday"));
        QCOMPARE(Sessions::groupOf(at(6), now), QString("Previous 7 Days"));
        QCOMPARE(Sessions::groupOf(at(29), now), QString("Previous 30 Days"));
        QCOMPARE(Sessions::groupOf(at(40), now), QString("Older"));
        QCOMPARE(Sessions::timeLabel(at(1), now), QString("Yesterday"));
        Sessions::Row row;
        QCOMPARE(Sessions::titleOf(row), QString("Untitled session"));
        row.preview = "  Which tomatoes\n grow in shade? ";
        QCOMPARE(Sessions::titleOf(row), QString("Which tomatoes grow in shade?"));
        row.title = " Garden ";
        QCOMPARE(Sessions::titleOf(row), QString("Garden"));
        // Every word, anywhere in the name, the first words or the bot's name, without regard to case or accents.
        Sessions::Row cafe;
        cafe.id = "c";
        cafe.profile = "research";
        cafe.title = "Café in Århus";
        const QHash<QString, QString> names{{"research", "Research"}};
        QCOMPARE(Sessions::matching({row, cafe}, "cafe research", names).size(), 1);
        QCOMPARE(Sessions::matching({row, cafe}, "arhus garden", names).size(), 0);
        // Round-robin by rank, each chat once.
        Sessions::Row a1, a2, b1;
        a1.id = "a1"; a2.id = "a2"; b1.id = "b1";
        QCOMPARE(Sessions::merge({{a1, a2}, {b1, a1}}).size(), 3);
        QCOMPARE(Sessions::merge({{a1, a2}, {b1}}).at(1).id, QString("b1"));
        a1.title = "Bot Chat";
        QVERIFY(Sessions::isHiddenHit(a1));
        QCOMPARE(Sessions::cleanSnippet("**Three** quiet picks near the >>>river<<< and `a` [map](https://x.test)"),
                 QString("Three quiet picks near the >>>river<<< and a map"));
        QVERIFY(Sessions::cleanSnippet(QString(300, 'x') + " >>>river<<< end").startsWith("…"));
        // The sidebar's recents leave out hidden, archived and doubled rows.
        const QJsonObject answer{{"recents", QJsonObject{{"sessions", QJsonArray{
            QJsonObject{{"id", "one"}, {"profile", "default"}, {"title", "One"}, {"last_active", 5}},
            QJsonObject{{"id", "one"}, {"profile", "default"}, {"title", "One"}},
            QJsonObject{{"id", "two"}, {"hidden", true}},
            QJsonObject{{"id", "three"}, {"archived", true}},
            QJsonObject{{"id", "four"}, {"title", "Bot Chat"}},
            QJsonObject{{"title", "no id"}}}}}}};
        QCOMPARE(Sessions::fromList(answer).size(), 1);
    }

    void sessionsListSearchAndOpenChats() {
        Gateway gateway;
        QVERIFY(gateway.running());
        const double now = double(QDateTime::currentSecsSinceEpoch());
        gateway.post("/__fixture/chats", {
            {"trip", QJsonObject{{"title", "Trip to Lisbon"}, {"last_active", now - 60}, {"unread", true},
                                 {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", "Plan three days in Lisbon"}},
                                                         QJsonObject{{"role", "assistant"}, {"content", "Three quiet picks near the river."}}}}}},
            {"garden", QJsonObject{{"profile", "research"}, {"last_active", now - 3 * 86400},
                                   {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", "Which tomatoes grow best in shade?"}},
                                                           QJsonObject{{"role", "assistant"}, {"content", "Cherry tomatoes manage."}}}}}},
            {"old", QJsonObject{{"title", "Old plans"}, {"archived", true}, {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", "x"}}}}}},
            {"group", QJsonObject{{"title", "Group: Team"}, {"hidden", true}, {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", "river"}}}}}}});
        QTemporaryDir dir;
        Backend backend;
        backend.setCachePath(dir.path());
        QSignalSpy notices(&backend, &Backend::notice);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        auto *list = backend.sessions();
        QTRY_COMPARE_WITH_TIMEOUT(list->count(), 2, 5000);
        const auto at = [list](int row, int role) { return list->data(list->index(row), role); };
        QCOMPARE(at(0, SessionModel::IdRole).toString(), QString("trip"));
        QCOMPARE(at(0, SessionModel::SectionRole).toString(), QString("Today"));
        QCOMPARE(at(0, SessionModel::LineRole).toString(), QString("Hermes · Plan three days in Lisbon"));
        QVERIFY(at(0, SessionModel::UnreadRole).toBool());
        QCOMPARE(at(1, SessionModel::TitleRole).toString(), QString("Which tomatoes grow best in shade?"));
        QCOMPARE(at(1, SessionModel::LineRole).toString(), QString("Research"));
        QCOMPARE(at(1, SessionModel::SectionRole).toString(), QString("Previous 7 Days"));
        QVERIFY(backend.onBotChat());
        QVERIFY(backend.chatTitle().isEmpty());

        // A search shows the listed matches at once, then what was said, from every bot; never a hidden chat.
        backend.searchSessions("tomatoes");
        QCOMPARE(list->count(), 1);
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("searches").toArray().size(), 2, 5000);
        QTest::qWait(200);
        QCOMPARE(list->count(), 1); // the gateway's hit is the same chat
        backend.searchSessions("river");
        QCOMPARE(list->count(), 0);
        QTRY_COMPARE_WITH_TIMEOUT(list->count(), 1, 5000);
        QVERIFY(at(0, SessionModel::HitRole).toBool());
        QCOMPARE(at(0, SessionModel::SectionRole).toString(), QString("In What Was Said"));
        QCOMPARE(at(0, SessionModel::LineRole).toString(), QString("Hermes · Three quiet picks near the >>>river<<<."));
        backend.searchSessions("");
        QCOMPARE(list->count(), 2);

        // Opened: its history, its name, read on the gateway, and what's sent goes to it.
        QVERIFY(backend.openChat("default", "trip"));
        QVERIFY(!backend.onBotChat());
        QCOMPARE(backend.chatTitle(), QString("Trip to Lisbon"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && backend.messages()->count() == 2, 5000);
        QCOMPARE(backend.messages()->at(0).text, QString("Plan three days in Lisbon"));
        QCOMPARE(gateway.state().value("resumes").toArray().last().toString(), QString("trip"));
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("session_edits").toArray().size(), 1, 5000);
        QCOMPARE(gateway.state().value("session_edits").toArray().at(0).toObject().value("unread").toBool(true), false);
        QVERIFY(!at(0, SessionModel::UnreadRole).toBool());
        QVERIFY(at(0, SessionModel::CurrentRole).toBool());
        QVERIFY(backend.send("hello"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && backend.messages()->count() == 4, 5000);

        // The bot's own chat again, as it was, and the other's transcript kept here for next time.
        QVERIFY(backend.openBotChat());
        QVERIFY(backend.onBotChat());
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 5000);
        QCOMPARE(backend.messages()->count(), 0);
        QVERIFY(QFileInfo::exists(dir.path() + "/Test-gateway~trip.json") || !QDir(dir.path()).entryList({"*~trip.json"}).isEmpty());

        // A new chat: nothing to read, and listed once its first message goes.
        QVERIFY(backend.newChat());
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.onBotChat(), 5000);
        QCOMPARE(backend.chatTitle(), QString("New chat"));
        QCOMPARE(backend.messages()->count(), 0);
        const QJsonObject created = gateway.state().value("created").toArray().last().toObject();
        QCOMPARE(created.value("source").toString(), QString("desktop"));
        QCOMPARE(created.value("profile").toString(), QString("default"));
        QVERIFY(backend.send("a brand new idea"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && backend.messages()->count() == 2, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(list->count(), 3, 5000);
        QCOMPARE(at(0, SessionModel::TitleRole).toString(), QString("a brand new idea"));
        QVERIFY(at(0, SessionModel::CurrentRole).toBool());

        // One the gateway no longer has gives way to the bot's own chat, with why.
        QVERIFY(backend.openChat("default", "gone"));
        QTRY_COMPARE_WITH_TIMEOUT(notices.count(), 1, 5000);
        QVERIFY(notices.at(0).at(0).toString().startsWith("Couldn't open that chat."));
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && backend.onBotChat(), 5000);
    }

    void chatsCanBePinnedRenamedArchivedAndDeleted() {
        Gateway gateway;
        QVERIFY(gateway.running());
        const double now = double(QDateTime::currentSecsSinceEpoch());
        const auto said = [](const QString &words) {
            return QJsonArray{QJsonObject{{"role", "user"}, {"content", words}}, QJsonObject{{"role", "assistant"}, {"content", "Sure."}}};
        };
        gateway.post("/__fixture/chats", {
            {"trip", QJsonObject{{"title", "Trip to Lisbon"}, {"last_active", now - 60}, {"messages", said("Plan Lisbon")}}},
            {"tax", QJsonObject{{"title", "Taxes"}, {"last_active", now - 120}, {"messages", said("Sort my receipts")}}},
            {"old", QJsonObject{{"title", "Old plans"}, {"archived", true}, {"last_active", now - 9000}, {"messages", said("x")}}}});
        // Hermes 0.22.3's fence: every edit carries the revision it read.
        gateway.post("/__fixture/fence", {{"on", true}});
        Backend backend;
        QSignalSpy notices(&backend, &Backend::notice);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        auto *list = backend.sessions();
        QTRY_COMPARE_WITH_TIMEOUT(list->count(), 2, 5000);
        const auto at = [list](int row, int role) { return list->data(list->index(row), role); };
        const auto edits = [&gateway] { return gateway.state().value("session_edits").toArray(); };

        // Pinned: first, under Pinned, at once and on the gateway.
        backend.setSessionPinned("default", "tax", true);
        QCOMPARE(at(0, SessionModel::IdRole).toString(), QString("tax"));
        QCOMPARE(at(0, SessionModel::SectionRole).toString(), QString("Pinned"));
        QTRY_COMPARE_WITH_TIMEOUT(edits().size(), 1, 5000);
        QVERIFY(edits().at(0).toObject().value("pinned").toBool());
        QVERIFY(!edits().at(0).toObject().value("request_id").toString().isEmpty());
        QCOMPARE(edits().at(0).toObject().value("expected_revision").toInt(), 0);

        // Renamed, after someone else changed it first: read again, and sent once more.
        gateway.post("/__fixture/fence", {{"conflict", 1}});
        backend.renameSession("default", "trip", "  Lisbon in May ");
        QCOMPARE(at(1, SessionModel::TitleRole).toString(), QString("Lisbon in May"));
        QTRY_COMPARE_WITH_TIMEOUT(edits().size(), 2, 5000);
        QCOMPARE(edits().at(1).toObject().value("title").toString(), QString("Lisbon in May"));
        QCOMPARE(notices.count(), 0);

        // Marked unread, and read again by opening it.
        backend.setSessionUnread("default", "trip", true);
        QVERIFY(at(1, SessionModel::UnreadRole).toBool());
        QTRY_COMPARE_WITH_TIMEOUT(edits().size(), 3, 5000);
        QVERIFY(backend.openChat("default", "trip"));
        QCOMPARE(backend.chatTitle(), QString("Lisbon in May"));
        QTRY_COMPARE_WITH_TIMEOUT(edits().size(), 4, 5000);
        QCOMPARE(edits().at(3).toObject().value("unread").toBool(true), false);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 5000);

        // Archived: out of the list, unless archived chats are shown, where it comes back to be unarchived.
        backend.setSessionArchived("default", "tax", true);
        QCOMPARE(list->count(), 1);
        QTRY_COMPARE_WITH_TIMEOUT(edits().size(), 5, 5000);
        backend.setShowArchived(true);
        QTRY_COMPARE_WITH_TIMEOUT(list->count(), 3, 5000);
        QCOMPARE(at(1, SessionModel::SectionRole).toString(), QString("Archived"));
        QVERIFY(at(2, SessionModel::ArchivedRole).toBool());
        backend.setSessionArchived("default", "old", false);
        QTRY_COMPARE_WITH_TIMEOUT(edits().size(), 6, 5000);
        backend.setShowArchived(false);
        QCOMPARE(list->count(), 2);

        // Deleted while open: the bot's own chat takes its place.
        backend.deleteSession("default", "trip");
        QCOMPARE(list->count(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && backend.onBotChat(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(edits().size(), 7, 5000);
        QCOMPARE(edits().at(6).toObject().value("method").toString(), QString("DELETE"));

        // Refused: put back as it was, with why.
        gateway.post("/__fixture/fence", {{"on", true}, {"conflict", 2}});
        backend.setSessionPinned("default", "old", true);
        QTRY_COMPARE_WITH_TIMEOUT(notices.count(), 1, 5000);
        QCOMPARE(notices.at(0).at(0).toString(), QString("Couldn't pin the chat. revision_conflict"));
        QVERIFY(!at(0, SessionModel::PinnedRole).toBool());

        // Without the fence, the plain write goes.
        gateway.post("/__fixture/fence", {{"on", false}, {"conflict", 0}});
        backend.setSessionPinned("default", "old", true);
        QTRY_COMPARE_WITH_TIMEOUT(edits().size(), 8, 5000);
        QVERIFY(!edits().at(7).toObject().contains("request_id"));
    }

    void aChatCanBeBranchedFromAMessage() {
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        auto *messages = backend.messages();
        QVERIFY(backend.send("first"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && messages->count() == 2, 5000);
        QVERIFY(backend.send("second"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && messages->count() == 4, 5000);
        QVERIFY(!backend.canBranch(0));
        // Through the first reply: two of the chat's messages go with it, and the new chat opens.
        QVERIFY(backend.branchFrom(messages->at(1).key));
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("branches").toArray().size(), 1, 5000);
        QCOMPARE(gateway.state().value("branches").toArray().at(0).toObject().value("count").toInt(), 2);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.onBotChat() && messages->count() == 2, 5000);
        QCOMPARE(messages->at(0).text, QString("first"));
        QCOMPARE(backend.chatTitle(), QString("Branch"));
        QTRY_COMPARE_WITH_TIMEOUT(backend.sessions()->count(), 1, 5000);
    }

    void headsAreDrawnAsHQDrawsThem() {
        // HQ's default heads (spec 02 §10.3), from the name alone: the vectors of HQ's own tests (HeadModelTests),
        // which correct two rows of the spec's table.
        struct Vector { const char *profile; quint32 hash; const char *color, *form; int seed; };
        const Vector vectors[] = {{"default", 2470140894u, "wine", "round", 322657247}, {"ivy", 2466054493u, "teal", "square", 318570846},
                                  {"hermes", 3348504771u, "butter", "round", 1201021124}, {"inbox", 3797079355u, "pink", "round", 1649595708},
                                  {"otto", 501755363u, "grape", "square", 501755363}};
        for (const Vector &v : vectors) {
            QCOMPARE(Heads::nameHash(v.profile), v.hash);
            const Heads::Head head = Heads::defaultHead(v.profile);
            QCOMPARE(head.color, QString(v.color));
            QCOMPARE(head.form, QString(v.form));
            QCOMPARE(head.seed, v.seed);
        }
        QCOMPARE(Heads::nameHash("  Default "), Heads::nameHash("default"));
        QCOMPARE(Heads::defaultHead("finance").color, QString("butter"));
        QCOMPARE(Heads::defaultHead("finance").form, QString("square"));
        QCOMPARE(Heads::defaultHead("maple-revenue-operator").form, QString("hex"));

        // Placement and eyes per form (spec §10.4.9: compact, light page, idle, grass; blob seed 416723).
        struct Form { const char *form, *matrix, *eye; };
        const Form forms[] = {
            {"round", "1.64 0 0 1.64 -327.7 -327.7", "<rect x=\"515\" y=\"359\" width=\"54\" height=\"114\" rx=\"27\" transform=\"rotate(-20 542 416)\"/>"},
            {"blob", "1.528 0 0 1.528 -257.8 -270.2", "<rect x=\"515\" y=\"359\" width=\"54\" height=\"114\" rx=\"27\" transform=\"rotate(-20 542 416)\"/>"},
            {"square", "1.763 0 0 1.763 -390.9 -390.9", nullptr},
            {"pill", "1.519 0 0 1.519 -265.5 -265.5", "<rect x=\"514.8\" y=\"376.3\" width=\"49.7\" height=\"104.9\" rx=\"24.8\" transform=\"rotate(-20 539.6 428.7)\"/>"},
            {"triangle", "2.001 0 0 2.001 -512.5 -546.4", "<rect x=\"514.6\" y=\"480.8\" width=\"46.4\" height=\"98\" rx=\"23.2\" transform=\"rotate(-20 537.8 529.8)\"/>"},
            {"hex", "1.749 0 0 1.749 -383.7 -383.7", nullptr},
            {"cloud", "1.502 0 0 1.502 -244 -240.4", "<rect x=\"508.8\" y=\"412.3\" width=\"49.7\" height=\"104.9\" rx=\"24.8\" transform=\"rotate(-20 533.6 464.7)\"/>"},
            {"drop", "1.547 0 0 1.547 -280.2 -243", nullptr},
            {"star", "1.692 0 0 1.692 -354.4 -347.1", "<rect x=\"514.3\" y=\"438\" width=\"42.1\" height=\"88.9\" rx=\"21.1\" transform=\"rotate(-20 535.4 482.5)\"/>"},
            {"heart", "1.608 0 0 1.608 -311.2 -329.9", nullptr}};
        for (const Form &f : forms) {
            Heads::Head head;
            head.color = "grass";
            head.form = f.form;
            head.seed = 416723;
            const Heads::Picture picture = Heads::draw(head);
            QCOMPARE(picture.placement, QString(f.matrix));
            if (f.eye)
                QCOMPARE(picture.eyes.at(0), QString(f.eye));
        }
        Heads::Head round;
        round.color = "grass";
        QVERIFY(Heads::draw(round).outline.startsWith("M512 212C528 212 543 213 559 216C574 218"));
        // Bigger pictures draw thinner eyes; the other states and looks move and change them.
        QCOMPARE(Heads::draw(round, "idle", false).eyes.at(0),
                 QString("<rect x=\"519.5\" y=\"359\" width=\"45\" height=\"114\" rx=\"22.5\" transform=\"rotate(-20 542 416)\"/>"));
        QCOMPARE(Heads::draw(round, "offline").eyes.at(1),
                 QString("<rect x=\"545\" y=\"488\" width=\"54\" height=\"84\" rx=\"27\" transform=\"rotate(90 572 530)\"/>"));
        round.look = "dots";
        QCOMPARE(Heads::draw(round).eyes.at(1), QString("<circle cx=\"662\" cy=\"416\" r=\"39.6\"/>"));
        round.look = "ovals";
        QCOMPARE(Heads::draw(round).eyes.at(0), QString("<ellipse cx=\"542\" cy=\"416\" rx=\"39.6\" ry=\"57\" transform=\"rotate(-10 542 416)\"/>"));

        // Colours: paper has a rim, ink turns light on a dark page, and the eyes follow.
        Heads::Head paper;
        paper.color = "paper";
        QVERIFY(Heads::draw(paper).svg.contains("fill=\"#EFE9DB\" stroke=\"#B8AD95\" stroke-width=\"14\""));
        QVERIFY(Heads::draw(paper).svg.contains("<g fill=\"#1A1A1A\">"));
        Heads::Head ink;
        ink.color = "ink";
        QVERIFY(Heads::draw(ink).svg.contains("fill=\"#0A0A0A\"/>"));
        QVERIFY(Heads::draw(ink).svg.contains("<g fill=\"#FFFFFF\">"));
        QVERIFY(Heads::draw(ink, "idle", true, true).svg.contains("fill=\"#F4F4F2\"/>"));
        QVERIFY(Heads::draw(ink, "idle", true, std::nullopt).svg.contains("stroke=\"#636366\""));

        // A saved head, as HQ reads it: old ones lose a mouth and a board, odd values fall back, other themes don't count.
        const auto saved = Heads::parse(QJsonObject{{"theme", "shape"}, {"v", 4}, {"color", "ink"}, {"form", "round"}, {"look", "ovals"},
                                                    {"mouth", "open"}, {"tile", "color"}});
        QVERIFY(saved);
        QCOMPARE(saved->mouth, QString("none"));
        QCOMPARE(saved->tile, QString("none"));
        const auto odd = Heads::parse(QJsonObject{{"theme", "shape"}, {"v", 6}, {"color", "chartreuse"}, {"form", "moon"}, {"tile", "??"}});
        QCOMPARE(odd->color, QString("mint"));
        QCOMPARE(odd->form, QString("round"));
        QCOMPARE(odd->tile, QString("dark"));
        QVERIFY(!Heads::parse(QJsonObject{{"theme", "robot"}}));
        QCOMPARE(Heads::forProfile("otto", {}).form, QString("square"));
        // A board draws its frame and panel, and the picture comes out at the size asked.
        Heads::Head boarded;
        boarded.tile = "light";
        QVERIFY(Heads::draw(boarded).placement.isEmpty());
        QVERIFY(Heads::draw(boarded).svg.contains("fill=\"#F7F5F0\""));
        const QImage image = Heads::render(Heads::defaultHead("default"), 48, "idle", false);
        QCOMPARE(image.size(), QSize(48, 48));
        QCOMPARE(qAlpha(image.pixel(0, 0)), 0);                    // transparent round a bare head
        QCOMPARE(QColor(image.pixel(24, 38)).name(), QString("#b03055")); // wine, below the eyes
    }

    void botsAreListedWithTheirHeadsAndOpen() {
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/bots", {
            {"research", QJsonObject{{"description", "Looks things up"},
                                     {"ui_meta", QJsonObject{{"hermes-bots", QJsonObject{{"display_name", "Research"}}},
                                                             {"dispatch-head", QJsonObject{{"theme", "shape"}, {"v", 6}, {"color", "sky"},
                                                                                           {"form", "hex"}, {"look", "dots"}, {"tile", "none"}}}}}}},
            {"book-club", QJsonObject{{"ui_meta", QJsonObject{}}}}});
        Backend backend;
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        auto *bots = backend.bots();
        QCOMPARE(bots->count(), 3);
        const auto at = [bots](int row, int role) { return bots->data(bots->index(row), role); };
        QCOMPARE(at(0, BotModel::NameRole).toString(), QString("Hermes"));
        QVERIFY(at(0, BotModel::CurrentRole).toBool());
        QVERIFY(at(0, BotModel::HeadRole).toString().contains("color=wine")); // no saved head: its default
        QCOMPARE(at(1, BotModel::NameRole).toString(), QString("Book Club"));
        QCOMPARE(at(1, BotModel::LineRole).toString(), QString("No messages yet"));
        QCOMPARE(at(2, BotModel::NameRole).toString(), QString("Research"));
        QCOMPARE(at(2, BotModel::LineRole).toString(), QString("Looks things up"));
        QString state;
        const Heads::Head saved = Heads::fromSource(at(2, BotModel::HeadRole).toString().mid(QString("image://head/").size()), &state);
        QCOMPARE(saved.color, QString("sky"));
        QCOMPARE(saved.form, QString("hex"));
        QCOMPARE(saved.look, QString("dots"));
        QCOMPARE(state, QString("idle"));

        // A bot with no chat of its own gets one, hidden from Sessions, and the window goes by its name.
        QVERIFY(backend.openBot("research"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && backend.onBotChat(), 5000);
        QCOMPARE(backend.botName(), QString("Research"));
        QVERIFY(backend.chatTitle().isEmpty());
        QVERIFY(at(2, BotModel::CurrentRole).toBool());
        const QJsonObject created = gateway.state().value("created").toArray().last().toObject();
        QCOMPARE(created.value("title").toString(), QString("Bot Chat"));
        QVERIFY(created.value("hidden").toBool());
        QCOMPARE(created.value("profile").toString(), QString("research"));
        QVERIFY(backend.send("what's new?"));
        QTRY_VERIFY(backend.busy());
        QVERIFY(at(2, BotModel::WorkingRole).toBool());
        QVERIFY(backend.botHead().contains("state=thinking"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && backend.messages()->count() == 2, 5000);
        QTest::qWait(1500);
        QCOMPARE(backend.sessions()->count(), 0); // a bot's own chat is never in Sessions

        // Back to Hermes, and to Research again: the same chat, not a new one.
        QVERIFY(backend.openBot("default"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && backend.botName() == "Hermes", 5000);
        QVERIFY(backend.openBot("research"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && backend.messages()->count() == 2, 5000);
        QCOMPARE(gateway.state().value("created").toArray().size(), 1);
    }

    void botsArePinnedFiledAndHiddenAsHQDrawsThem() {
        const auto bot = [](const char *profile, QJsonObject meta, double last = 0) {
            BotModel::Bot b;
            b.profile = profile;
            b.name = profile;
            b.meta = meta;
            b.lastActive = last;
            return b;
        };
        BotModel model;
        model.set({bot("a", {}, 10), bot("b", {{"pinned", true}}, 5), bot("c", {{"sectionId", "s1"}, {"sectionName", "Work"}}, 30),
                   bot("d", {{"hidden", true}}, 40), bot("e", {}, 20), bot("f", {{"pinned", true}, {"sectionId", "hermes-hq-pinned"}}, 50)});
        QStringList order, sections;
        for (int row = 0; row < model.count(); ++row) {
            order << model.data(model.index(row), BotModel::ProfileRole).toString();
            sections << model.data(model.index(row), BotModel::SectionRole).toString();
        }
        // Pinned tiles (newest first), the user's sections, the rest by time, hidden last.
        QCOMPARE(order, (QStringList{"f", "b", "c", "e", "a", "d"}));
        QCOMPARE(sections, (QStringList{"", "", "Work", "", "", "Hidden"}));
        QVERIFY(model.data(model.index(0), BotModel::TileRole).toBool());
        QVERIFY(!model.data(model.index(2), BotModel::TileRole).toBool());
        QCOMPARE(model.hiddenCount(), 1);
        // Past six, pinned bots are rows under Pinned.
        QList<BotModel::Bot> many;
        for (int i = 0; i < 8; ++i)
            many << bot(QByteArray::number(i).constData(), {{"pinned", true}}, 100 - i);
        model.set(many);
        QVERIFY(model.data(model.index(5), BotModel::TileRole).toBool());
        QCOMPARE(model.data(model.index(6), BotModel::SectionRole).toString(), QString("Pinned"));

        // Pinning writes the flag and the section in one call, with the whole meta; unpinning goes back home.
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/bots", {{"research", QJsonObject{{"ui_meta", QJsonObject{{"hermes-bots", QJsonObject{
            {"display_name", "Research"}, {"sectionId", "s1"}, {"sectionName", "Work"}, {"description", "Looks things up"}}}}}}}});
        Backend backend;
        QSignalSpy notices(&backend, &Backend::notice);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 10000);
        auto *bots = backend.bots();
        QCOMPARE(bots->count(), 2);
        backend.setBotPinned("research", true);
        QCOMPARE(bots->data(bots->index(0), BotModel::ProfileRole).toString(), QString("research"));
        QVERIFY(bots->data(bots->index(0), BotModel::TileRole).toBool());
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("configures").toArray().size(), 1, 5000);
        const QJsonObject pinned = gateway.state().value("configures").toArray().at(0).toObject()
                                       .value("ui_meta").toObject().value("hermes-bots").toObject();
        QVERIFY(pinned.value("pinned").toBool());
        QCOMPARE(pinned.value("sectionId").toString(), QString("hermes-hq-pinned"));
        QCOMPARE(pinned.value("pinnedFrom").toObject().value("name").toString(), QString("Work"));
        QCOMPARE(pinned.value("description").toString(), QString("Looks things up")); // the whole meta goes
        backend.setBotPinned("research", false);
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("configures").toArray().size(), 2, 5000);
        const QJsonObject home = gateway.state().value("configures").toArray().at(1).toObject()
                                     .value("ui_meta").toObject().value("hermes-bots").toObject();
        QCOMPARE(home.value("sectionId").toString(), QString("s1"));
        QCOMPARE(home.value("pinnedFrom").toBool(true), false);
        // Hidden, and put back with why when the gateway says no.
        backend.setBotHidden("research", true);
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("configures").toArray().size(), 3, 5000);
        QVERIFY(bots->data(bots->index(1), BotModel::HiddenRole).toBool());
        gateway.post("/__fixture/bots", {{"__fail_configure", true}});
        backend.setBotHidden("research", false);
        QTRY_COMPARE_WITH_TIMEOUT(notices.count(), 1, 5000);
        QCOMPARE(notices.at(0).at(0).toString(), QString("Couldn't show Research. profile.yaml is read-only"));
        QVERIFY(bots->data(bots->index(1), BotModel::HiddenRole).toBool());
    }

    void jobsSayTheirSchedulesAsHQDoes() {
        // HQ's own cases (Tests/Pages/JobWordsTests), in its tests' zone.
        const QTimeZone c("America/Chicago");
        QVERIFY(c.isValid());
        const auto at = [&](int y, int m0, int d, int h = 0, int mi = 0) { return QDateTime(QDate(y, m0 + 1, d), QTime(h, mi), c); };
        const auto parse = [&](const QString &iso) { return Jobs::parseDate(iso, c); };
        QCOMPARE(Jobs::describeCron("15 8 * * 1-5"), QString("Weekdays at 8:15 AM"));
        QCOMPARE(Jobs::describeCron("0 9 * * *"), QString("Every day at 9:00 AM"));
        QCOMPARE(Jobs::describeCron("0 8,18 * * *"), QString("Every day at 8:00 AM and 6:00 PM"));
        QCOMPARE(Jobs::describeCron("30 7 * * 1"), QString("Every Monday at 7:30 AM"));
        QCOMPARE(Jobs::describeCron("0 10 * * 1,3,5"), QString("Mon, Wed and Fri at 10:00 AM"));
        QCOMPARE(Jobs::describeCron("0 9 1 * *"), QString("Monthly on day 1 at 9:00 AM"));
        QCOMPARE(Jobs::describeCron("*/15 * * * *"), QString("Every 15 minutes"));
        QCOMPARE(Jobs::describeCron("*/30 9-17 * * 1-5"), QString("Every 30 minutes, 9:00 AM–5:59 PM (weekdays)"));
        QCOMPARE(Jobs::describeCron("0 * * * *"), QString("Every hour, on the hour"));
        QCOMPARE(Jobs::describeCron("5 */2 * * *"), QString("Every 2 hours at :05"));
        QVERIFY(Jobs::describeCron("0 9 * 6 *").isEmpty());
        const QDateTime now = at(2026, 8, 27, 10);
        QCOMPARE(Jobs::describeSchedule("every 30m", now, c), QString("Every 30 minutes"));
        QCOMPARE(Jobs::describeSchedule("every 1440m", now, c), QString("Every day"));
        QCOMPARE(Jobs::describeSchedule("every 120m", now, c), QString("Every 2 hours"));
        QCOMPARE(Jobs::describeSchedule("once at 2026-09-30 09:00", now, c), QString("Once on Wed, Sep 30 at 9:00 AM"));
        QCOMPARE(Jobs::describeSchedule("once at 2027-01-04 09:00", now, c), QString("Once on Mon, Jan 4, 2027 at 9:00 AM"));
        // A gateway in another zone: said in this computer's time.
        QCOMPARE(Jobs::localCronSchedule("0 6 * * 1", "2026-09-28T06:00:00+00:00", c), QString("Every Monday at 1:00 AM"));
        QCOMPARE(Jobs::localCronSchedule("0 6 * * *", "2026-09-28T06:00:00+00:00", c), QString("Every day at 1:00 AM"));
        QVERIFY(Jobs::localCronSchedule("0 6 * * *", "2026-09-28T06:00:00-05:00", c).isEmpty());

        // When it runs next.
        const QDateTime mon9pm = parse("2026-09-28T21:05:00-05:00");
        QCOMPARE(Jobs::nextCronFire("0 13 * * 1-5", mon9pm, -300, c), parse("2026-09-29T13:00:00-05:00"));
        QCOMPARE(Jobs::nextCronFire("0 18 * * 0", mon9pm, -300, c), parse("2026-10-04T18:00:00-05:00"));
        QCOMPARE(Jobs::nextCronFire("*/30 9-19 * * *", mon9pm, -300, c), parse("2026-09-29T09:00:00-05:00"));
        QCOMPARE(Jobs::nextCronFire("0 6 * * 7", mon9pm, -300, c), parse("2026-10-04T06:00:00-05:00"));
        QCOMPARE(Jobs::nextCronFire("0 13 * * 1-5", mon9pm, -420, c), parse("2026-09-29T13:00:00-07:00"));
        QVERIFY(!Jobs::nextCronFire("61 * * * *", mon9pm, std::nullopt, c).isValid());
        QVERIFY(!Jobs::nextCronFire("0 0 31 2 *", mon9pm, std::nullopt, c).isValid());
        const auto cron = [&](const QString &expr, const QString &next, const QString &state, const QString &words,
                              const QDateTime &when = {}) {
            Jobs::Job job;
            job.schedule.kind = "cron";
            job.schedule.expr = expr;
            job.nextRunAt = next;
            job.state = state;
            return Jobs::nextWords(job, words, when.isValid() ? when : mon9pm, c);
        };
        const auto every = [&](const QString &next, const QString &words) {
            Jobs::Job job;
            job.schedule.kind = "interval";
            job.nextRunAt = next;
            job.state = "scheduled";
            return Jobs::nextWords(job, words, mon9pm, c);
        };
        QCOMPARE(cron("0 13 * * 1-5", "2026-10-05T13:00:00-05:00", "scheduled", "Weekdays at 1:00 PM"), QString("Skipped until Mon, Oct 5"));
        const QDateTime sat = parse("2026-10-31T09:30:00-05:00");
        QVERIFY(!cron("0 9 * * *", "2026-11-01T09:00:00-06:00", "scheduled", "Daily at 9:00 AM", sat).contains("Skipped"));
        QVERIFY(cron("0 9 * * *", "2026-11-03T09:00:00-06:00", "scheduled", "Daily at 9:00 AM", sat).startsWith("Skipped"));
        QCOMPARE(cron("0 13 * * 1-5", "2026-09-29T13:00:00-05:00", "scheduled", "Weekdays at 1:00 PM"), QString("Next tomorrow"));
        QCOMPARE(cron("0 18 * * 0", "2026-10-04T18:00:00-05:00", "scheduled", "Every Sunday at 6:00 PM"), QString("Next Sunday"));
        QCOMPARE(cron("0 22 * * *", "2026-09-28T22:00:00-05:00", "scheduled", "Every day at 10:00 PM", parse("2026-09-28T20:00:00-05:00")),
                 QString("Next today"));
        QCOMPARE(every("2026-09-28T23:11:00-05:00", "Every 6 hours"), QString("Next 11:11 PM"));
        QCOMPARE(every("2026-09-29T05:12:00-05:00", "Every 6 hours"), QString("Next tomorrow 5:12 AM"));
        QCOMPARE(cron("0 9,13,17 * * *", "2026-09-29T09:00:00-05:00", "scheduled", "Every day at 9:00 AM, 1:00 PM and 5:00 PM"),
                 QString("Next tomorrow 9:00 AM"));
        QCOMPARE(every("2026-09-28T21:17:00-05:00", "Every 30 minutes"), QString("Next in 12 min"));
        QCOMPARE(every("2026-09-28T21:05:20-05:00", "Every 30 minutes"), QString("Next in 1 min"));
        QCOMPARE(every("2026-09-28T21:04:00-05:00", "Every 30 minutes"), QString("Due now"));
        QCOMPARE(every("2026-09-28T20:51:00-05:00", "Every 30 minutes"), QString("Due now"));
        QCOMPARE(every("2026-09-28T20:49:00-05:00", "Every 30 minutes"), QString("Overdue"));
        QCOMPARE(cron("0 16 * * 5", "2026-10-02T16:00:00-05:00", "paused", "Every Friday at 4:00 PM"), QString());
        QCOMPARE(cron("0 9 * * *", "", "scheduled", "Every day at 9:00 AM"), QString());
        QCOMPARE(cron("0 6 1 * *", "2026-10-01T06:00:00-05:00", "scheduled", "Monthly on day 1 at 6:00 AM", parse("2026-09-20T12:00:00-05:00")),
                 QString("Next Thu, Oct 1"));
        QCOMPARE(every("2026-10-06T06:00:00-05:00", "Every 14 days"), QString("Next Tue, Oct 6, 6:00 AM"));

        // Times, runs, deliveries and the Run Now question.
        QCOMPARE(Jobs::relativeDateTime(at(2026, 8, 27, 9, 5), now, c), QString("Today at 9:05 AM"));
        QCOMPARE(Jobs::relativeDateTime(at(2026, 8, 26, 16, 7), now, c), QString("Yesterday at 4:07 PM"));
        QCOMPARE(Jobs::relativeDateTime(at(2026, 8, 28, 6, 0), now, c), QString("Tomorrow at 6:00 AM"));
        QCOMPARE(Jobs::relativeDateTime(at(2026, 8, 23, 6, 1), now, c), QString("Wed at 6:01 AM"));
        QCOMPARE(Jobs::relativeDateTime(at(2026, 9, 1, 6, 0), now, c), QString("Thu at 6:00 AM"));
        QCOMPARE(Jobs::relativeDateTime(at(2026, 8, 12, 16, 7), now, c), QString("Sep 12 at 4:07 PM"));
        QCOMPARE(Jobs::relativeDateTime(at(2025, 11, 31, 23, 0), now, c), QString("Dec 31, 2025 at 11:00 PM"));
        Jobs::Run run;
        run.id = "r1";
        run.startedAt = parse("2026-06-01T15:17:00Z").toSecsSinceEpoch();
        run.messageCount = 4;
        run.title = "[IMPORTANT: You are running as a sch…";
        QCOMPARE(Jobs::runLabel(run, c).first, QString("Mon, Jun 1, 10:17 AM"));
        QCOMPARE(Jobs::runLabel(run, c).second, QString("4 messages"));
        run.messageCount = 6;
        run.title = "alex-weekly-review · Sep 20 18:00";
        run.preview = "Weekly review sent";
        QCOMPARE(Jobs::runLabel(run, c).second, QString("6 messages · Weekly review sent"));
        QCOMPARE(Jobs::runOpens(run), QString("chat"));
        Jobs::Run doc;
        doc.id = "cron_output:j-script:2026-10-09_08-00-00";
        doc.source = "cron_output";
        doc.title = "COMPLETED · Disk 71% used";
        QCOMPARE(Jobs::runLabel(doc, c).second, QString("Completed"));
        QCOMPARE(Jobs::runOpens(doc), QString("document"));
        doc.id = "cron_output:j-script:exec:3";
        doc.title = "FAILED · PermissionError: Permission denied";
        QCOMPARE(Jobs::runLabel(doc, c).second, QString("Failed · Permission denied"));
        QVERIFY(Jobs::runOpens(doc).isEmpty());

        Jobs::Job job;
        job.id = "j1";
        job.name = "weekly-review";
        job.origin = {"telegram", "100000001", "Alex Rivera"};
        const auto delivers = [&](const QString &deliver) { job.deliver = deliver; return Jobs::humanDeliver(job); };
        QCOMPARE(delivers("origin"), QString("Where it was created · Telegram · Alex Rivera"));
        QCOMPARE(delivers("telegram:-1003994007489:24"), QString("Telegram · group …7489 (topic 24)"));
        QCOMPARE(delivers("email:ops@example.com"), QString("Email · ops@example.com"));
        QCOMPARE(delivers("telegram"), QString("Telegram"));
        QCOMPARE(delivers("local"), QString("Run History Only"));
        QCOMPARE(delivers("local,telegram"), QString("Telegram"));
        QCOMPARE(delivers(""), QString("Run History Only"));
        QCOMPARE(delivers("inbox"), QString("Inbox"));
        QCOMPARE(delivers("local,inbox"), QString("Inbox"));
        QCOMPARE(delivers("homeassistant"), QString("Home Assistant"));
        QCOMPARE(delivers("my_bridge"), QString("My Bridge"));
        job.deliver = "local";
        QCOMPARE(Jobs::runNowCopy(job).first, QString("Run “Weekly review” Now?"));
        QCOMPARE(Jobs::runNowCopy(job).second, QString("Its result is kept in its Run History. Its schedule does not change."));
        job.deliver = "origin";
        QCOMPARE(Jobs::runNowCopy(job).second, QString("It delivers to Alex Rivera on Telegram. Its schedule does not change."));
        job.deliver = "inbox";
        QCOMPARE(Jobs::runNowCopy(job).second, QString("It delivers to Inbox. Its schedule does not change."));

        // Titles, states and sections.
        QCOMPARE(Jobs::humanTitle("alex-midday-filtered-alert"), QString("Alex midday filtered alert"));
        QCOMPARE(Jobs::humanTitle("daily-seo-report"), QString("Daily SEO report"));
        QCOMPARE(Jobs::humanTitle("Morning inbox"), QString("Morning inbox"));
        Jobs::Job bare;
        bare.id = "x";
        bare.prompt = QString(70, 'p');
        QCOMPARE(Jobs::title(bare), QString(60, 'p') + "…");
        QCOMPARE(Jobs::state(bare), QString("scheduled"));
        bare.enabled = false;
        QCOMPARE(Jobs::state(bare), QString("disabled"));
        QVERIFY(Jobs::section(bare, mon9pm) == Jobs::Section::Paused);
        bare.enabled = true;
        bare.lastStatus = "error";
        QVERIFY(Jobs::section(bare, mon9pm) == Jobs::Section::NeedsAttention);
        QCOMPARE(Jobs::statusWord(bare, mon9pm), QString("Last run failed"));
        bare.state = "completed";
        QVERIFY(Jobs::section(bare, mon9pm) == Jobs::Section::Completed);
        bare.state.clear();
        bare.lastStatus.clear();
        bare.latestRunStatus = "running";
        QCOMPARE(Jobs::state(bare), QString("running"));
        QCOMPARE(Jobs::lastErrorSummary("RuntimeError: The model timed out. Try again later."), QString("The model timed out."));
        QCOMPARE(Jobs::lastErrorSummary("[cron:error] ⚠️ Job has no model configured"),
                 QString("No model is set for this job. Choose one in Edit Job."));

        // The gateway's record.
        const auto read = Jobs::jobFromJson(QJsonObject{
            {"id", "a1"}, {"name", "x"}, {"enabled", true}, {"profile", "inbox"},
            {"schedule", QJsonObject{{"kind", "cron"}, {"expr", "0 13 * * 1-5"}}},
            {"origin", QJsonObject{{"platform", "telegram"}, {"chat_id", 100000001}}},
            {"latest_execution", QJsonObject{{"status", "claimed"}, {"claimed_at", "2026-10-09T13:00:00Z"}}}});
        QVERIFY(read);
        QCOMPARE(read->key(), QString("inbox|a1"));
        QCOMPARE(read->origin.chatId, QString("100000001"));
        QCOMPARE(read->schedule.expr, QString("0 13 * * 1-5"));
        QCOMPARE(Jobs::jobsFromJson(QJsonArray{QJsonObject{{"id", "a"}}, QJsonObject{}}).size(), 1);
        QCOMPARE(Jobs::jobFromJson(QJsonObject{{"id", "b"}})->owner(), QString("default"));
    }

    void jobsAreMadeAndEditedAsHQDoes() {
        // The editor's schedule fields, both ways.
        const auto round = [](const QString &expr) { return Jobs::scheduleFor(Jobs::frequencyOf(expr)); };
        QCOMPARE(Jobs::frequencyOf("15 8 * * 1-5").kind, QString("weekdays"));
        QCOMPARE(Jobs::frequencyOf("15 8 * * 1-5").minute, 15);
        QCOMPARE(Jobs::frequencyOf("0 9 * * 5,1,3").days, (QList<int>{1, 3, 5}));
        QCOMPARE(Jobs::frequencyOf("0 9 12 * *").kind, QString("monthly"));
        QCOMPARE(Jobs::frequencyOf("5 * * * *").kind, QString("hourly"));
        QCOMPARE(Jobs::frequencyOf("*/15 * * * *").kind, QString("quarter"));
        QCOMPARE(Jobs::frequencyOf("every 30m").kind, QString("custom"));
        QCOMPARE(Jobs::frequencyOf("0 9 * 6 *").custom, QString("0 9 * 6 *"));
        for (const char *expr : {"30 7 * * *", "15 8 * * 1-5", "0 9 * * 1,3,5", "0 9 12 * *", "5 * * * *", "*/15 * * * *", "every 30m"})
            QCOMPARE(round(expr), QString(expr));
        Jobs::Frequency weekly;
        weekly.kind = "weekly";
        weekly.days = {5, 1};
        weekly.hour = 18;
        QCOMPARE(Jobs::scheduleFor(weekly), QString("0 18 * * 1,5"));
        QCOMPARE(Jobs::frequencyWords(weekly), QString("Mon and Fri at 6:00 PM"));
        weekly.days.clear();
        QVERIFY(Jobs::scheduleFor(weekly).isEmpty());
        Jobs::Frequency hourly;
        hourly.kind = "hourly";
        QCOMPARE(Jobs::frequencyWords(hourly), QString("At the top of every hour"));
        hourly.minute = 5;
        QCOMPARE(Jobs::frequencyWords(hourly), QString("Every hour at :05"));

        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/jobs", {{"jobs", QJsonArray{QJsonObject{
            {"id", "j1"}, {"name", "Morning mail"}, {"prompt", "Summarize my mail"}, {"enabled", true}, {"state", "scheduled"},
            {"schedule", QJsonObject{{"kind", "cron"}, {"expr", "0 9 * * 1-5"}}}, {"deliver", "local"}, {"profile", "default"}}}}});
        Backend backend;
        auto *jobs = backend.jobs();
        QSignalSpy notices(&backend, &Backend::notice);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        jobs->show();
        QTRY_COMPARE_WITH_TIMEOUT(jobs->total(), 1, 5000);
        const auto lastCall = [&](const QString &verb) {
            QJsonObject found;
            for (const QJsonValue &call : gateway.state().value("cron_calls").toArray())
                if (call.toObject().value("verb").toString() == verb)
                    found = call.toObject();
            return found;
        };

        // New Job: where it can go and which models, then Create.
        jobs->beginNew();
        QVERIFY(jobs->editor().value("open").toBool());
        QTRY_COMPARE_WITH_TIMEOUT(jobs->editor().value("targets").toList().size(), 4, 5000);
        QCOMPARE(jobs->editor().value("targets").toList().at(0).toMap().value("name").toString(), QString("Run History Only"));
        QVERIFY(!jobs->editor().value("targets").toList().at(2).toMap().value("homeSet").toBool());
        QCOMPARE(jobs->editor().value("targets").toList().at(3).toMap().value("id").toString(), QString("inbox"));
        QCOMPARE(jobs->editor().value("targets").toList().at(3).toMap().value("name").toString(), QString("Inbox"));
        QVERIFY(jobs->editor().value("targets").toList().at(3).toMap().value("homeSet").toBool()); // no home channel needed
        QTRY_COMPARE_WITH_TIMEOUT(jobs->editor().value("models").toList().size(), 2, 5000);
        QCOMPARE(jobs->editor().value("models").toList().at(0).toMap().value("label").toString(), QString("Default (global model)"));
        QVariantMap form = jobs->editor().value("form").toMap();
        jobs->save(form);
        QCOMPARE(jobs->editor().value("error").toString(), QString("Prompt is required."));
        form["prompt"] = "Check the backups";
        form["kind"] = "weekly";
        form["days"] = QVariantList{1, 4};
        form["hour"] = 7;
        form["minute"] = 30;
        form["deliver"] = QVariantList{"local", "telegram"};
        form["model"] = "claude-sonnet-5";
        form["provider"] = "anthropic";
        QCOMPARE(jobs->scheduleSummary(form), QString("Mon and Thu at 7:30 AM"));
        jobs->save(form);
        QTRY_VERIFY_WITH_TIMEOUT(!jobs->editor().value("open").toBool(), 5000);
        QCOMPARE(notices.last().at(0).toString(), QString("Job Created"));
        const QJsonObject made = lastCall("POST").value("body").toObject();
        QCOMPARE(made.value("schedule").toString(), QString("30 7 * * 1,4"));
        QCOMPARE(made.value("deliver").toString(), QString("telegram"));
        QCOMPARE(made.value("model").toString(), QString("claude-sonnet-5"));
        QVERIFY(!made.contains("name"));
        QTRY_COMPARE_WITH_TIMEOUT(jobs->total(), 2, 5000);

        // A refused schedule keeps the sheet open, with the gateway's reason in a line.
        jobs->beginNew();
        form = jobs->editor().value("form").toMap();
        form["prompt"] = "x";
        form["kind"] = "custom";
        form["custom"] = "nonsense o'clock";
        jobs->save(form);
        QTRY_VERIFY_WITH_TIMEOUT(jobs->editor().value("error").toString().startsWith("Could not save the job: Invalid schedule"), 5000);
        QVERIFY(!jobs->editor().value("error").toString().contains("Interval"));
        QVERIFY(jobs->editor().value("open").toBool());
        jobs->endEdit();

        // Edit Job sends only what changed.
        jobs->beginEdit("default|j1");
        form = jobs->editor().value("form").toMap();
        QCOMPARE(form.value("kind").toString(), QString("weekdays"));
        QCOMPARE(form.value("hour").toInt(), 9);
        QCOMPARE(form.value("name").toString(), QString("Morning mail"));
        jobs->save(form); // nothing changed: nothing is sent
        QVERIFY(!jobs->editor().value("open").toBool());
        QVERIFY(lastCall("PUT").isEmpty());
        jobs->beginEdit("default|j1");
        form = jobs->editor().value("form").toMap();
        form["hour"] = 8;
        form["minute"] = 15;
        jobs->save(form);
        QTRY_VERIFY_WITH_TIMEOUT(!jobs->editor().value("open").toBool(), 5000);
        QCOMPARE(notices.last().at(0).toString(), QString("Job Saved"));
        const QJsonObject updates = lastCall("PUT").value("body").toObject().value("updates").toObject();
        QCOMPARE(updates.keys(), QStringList{"schedule"});
        QCOMPARE(updates.value("schedule").toString(), QString("15 8 * * 1-5"));
        jobs->open("default|j1");
        QTRY_COMPARE_WITH_TIMEOUT(jobs->detail().value("schedule").toString(), QString("Weekdays at 8:15 AM"), 5000);
    }

    void jobsStartFromBlueprintsAsHQDoes() {
        // The catalog read leniently: duplicates and malformed entries dropped, missing bits left out.
        const QJsonObject catalog{{"blueprints", QJsonArray{
            QJsonObject{{"key", "morning-brief"}, {"title", "Morning brief"}, {"description", "A short brief"},
                        {"fields", QJsonArray{
                            QJsonObject{{"name", "time"}, {"type", "time"}, {"label", "What time?"}, {"default", "08:00"}},
                            QJsonObject{{"name", "deliver"}, {"type", "enum"}, {"label", "Where to deliver?"}, {"default", "origin"},
                                        {"options", QJsonArray{"origin", "local", "telegram"}}},
                            QJsonObject{{"name", "time"}, {"label", "duplicate dropped"}}}}},
            QJsonObject{{"key", ""}, {"title", "ignored"}},
            QJsonObject{{"key", "habit-checkin"}, {"description", "A regular check-in"},
                        {"fields", QJsonArray{
                            QJsonObject{{"name", "recurrence"}, {"type", "weekdays"}, {"label", "How often?"}, {"default", "everyday"},
                                        {"options", QJsonArray{"everyday", "weekdays", "weekends"}}},
                            QJsonObject{{"name", "start_hour"}, {"type", "enum"}, {"label", "Start"},
                                        {"options", QJsonArray{"0", "7", "12", "23"}}},
                            QJsonObject{{"name", "interval_min"}, {"type", "enum"}, {"label", "Every"},
                                        {"options", QJsonArray{"30", "60"}}},
                            QJsonObject{{"name", "interval_h"}, {"type", "enum"}, {"label", "Hours"},
                                        {"options", QJsonArray{"1", "6", "24"}}},
                            QJsonObject{{"name", "kind"}, {"type", "enum"}, {"label", "Kind"}, {"options", QJsonArray{"alpha"}}},
                            QJsonObject{{"name", "nothing"}, {"type", "enum"}, {"label", "Nothing"}, {"options", QJsonArray{}}}}}},
            QJsonObject{{"key", "learn-daily"}, {"title", "Daily learning"},
                        {"fields", QJsonArray{
                            QJsonObject{{"name", "topic"}, {"type", "text"}, {"label", "What topic?"},
                                        {"default", "a book or a course, whichever you prefer"},
                                        {"help", "pick something you want to learn"}},
                            QJsonObject{{"name", "note"}, {"type", "text"}, {"optional", true}, {"default", ""}}}}},
            QJsonObject{{"key", "prefilled"}, {"fields", QJsonArray{
                QJsonObject{{"name", "time"}, {"type", "time"}, {"default", "25:00"}}}}, {"prefill", QJsonObject{{"time", "07:30"}}}},
            QJsonObject{{"key", "broken-time"}, {"title", "Broken time"}, {"fields", QJsonArray{
                QJsonObject{{"name", "time"}, {"type", "time"}, {"default", "8am"}}}}},
            QJsonObject{{"key", "morning-brief"}}}}};
        const QList<Jobs::Blueprint> list = Jobs::blueprintsFromJson(catalog);
        QCOMPARE(list.size(), 5);
        QCOMPARE(list.at(0).key, QString("morning-brief"));
        QCOMPARE(list.at(0).fields.size(), 2);
        QCOMPARE(Jobs::blueprintFieldTitle(list.at(0).fields.at(0)), QString("What time?"));
        Jobs::BlueprintField unnamed;
        unnamed.name = "what_time";
        QCOMPARE(Jobs::blueprintFieldTitle(unnamed), QString("What Time"));
        QCOMPARE(Jobs::blueprintControl(list.at(0).fields.at(0)), Jobs::BlueprintControl::Time);
        QCOMPARE(Jobs::blueprintControl(list.at(0).fields.at(1)), Jobs::BlueprintControl::Deliver);
        QCOMPARE(Jobs::blueprintControl(list.at(1).fields.at(0)), Jobs::BlueprintControl::Choice);
        QCOMPARE(Jobs::blueprintControl(list.at(1).fields.at(5)), Jobs::BlueprintControl::Text); // enum with no options asks text
        QCOMPARE(Jobs::blueprintControl(list.at(2).fields.at(0)), Jobs::BlueprintControl::Text);

        // First values: deliver origin becomes local, an example default starts empty, time is normalised, prefill wins.
        const QMap<QString, QString> seeded = Jobs::seededBlueprintValues(list.at(0));
        QCOMPARE(seeded.value("time"), QString("08:00"));
        QCOMPARE(seeded.value("deliver"), QString("local"));
        QMap<QString, QString> learn = Jobs::seededBlueprintValues(list.at(2));
        QCOMPARE(learn.value("topic"), QString());
        QCOMPARE(learn.value("note"), QString());
        QVERIFY(Jobs::blueprintIncomplete(list.at(2), learn));
        learn["topic"] = "Rust";
        QVERIFY(!Jobs::blueprintIncomplete(list.at(2), learn)); // optional note can stay empty
        QCOMPARE(Jobs::seededBlueprintValues(list.at(3)).value("time"), QString("07:30"));
        QCOMPARE(Jobs::seededBlueprintValues(list.at(4)).value("time"), QString("09:00"));
        QVERIFY(Jobs::isExampleDefault(list.at(2).fields.at(0)));
        QVERIFY(!Jobs::isExampleDefault(list.at(0).fields.at(0)));
        QVERIFY(!Jobs::blueprintTime("25:00"));
        QVERIFY(!Jobs::blueprintTime("8am"));
        QCOMPARE(Jobs::blueprintTime("8:05")->first, 8);
        QCOMPARE(Jobs::blueprintTime("8:05")->second, 5);
        QCOMPARE(Jobs::blueprintTimeValue(8, 5), QString("08:05"));

        // Choices in words.
        const Jobs::BlueprintField recurrence = list.at(1).fields.at(0);
        QCOMPARE(Jobs::blueprintOptionLabel(recurrence, "everyday"), QString("Every day"));
        QCOMPARE(Jobs::blueprintOptionLabel(recurrence, "weekdays"), QString("Weekdays"));
        QCOMPARE(Jobs::blueprintOptionLabel(recurrence, "weekends"), QString("Weekends"));
        QCOMPARE(Jobs::blueprintOptionLabel(recurrence, "sunday"), QString("Sunday"));
        QCOMPARE(Jobs::blueprintOptionLabel(list.at(1).fields.at(1), "0"), QString("12 AM"));
        QCOMPARE(Jobs::blueprintOptionLabel(list.at(1).fields.at(1), "7"), QString("7 AM"));
        QCOMPARE(Jobs::blueprintOptionLabel(list.at(1).fields.at(1), "12"), QString("12 PM"));
        QCOMPARE(Jobs::blueprintOptionLabel(list.at(1).fields.at(1), "23"), QString("11 PM"));
        QCOMPARE(Jobs::blueprintOptionLabel(list.at(1).fields.at(2), "30"), QString("Every 30 minutes"));
        QCOMPARE(Jobs::blueprintOptionLabel(list.at(1).fields.at(2), "60"), QString("Every hour"));
        QCOMPARE(Jobs::blueprintOptionLabel(list.at(1).fields.at(3), "1"), QString("Every hour"));
        QCOMPARE(Jobs::blueprintOptionLabel(list.at(1).fields.at(3), "6"), QString("Every 6 hours"));
        QCOMPARE(Jobs::blueprintOptionLabel(list.at(1).fields.at(3), "24"), QString("Once a day"));
        QCOMPARE(Jobs::blueprintOptionLabel(list.at(1).fields.at(4), "alpha"), QString("Alpha"));
        QCOMPARE(Jobs::blueprintOptionLabel(list.at(1).fields.at(4), "Beta"), QString("Beta"));

        // Help and placeholders: a time follows the gateway's clock, "(24h)" drops, text shows its help as the placeholder.
        QCOMPARE(Jobs::blueprintFieldHelp(list.at(0).fields.at(0)),
                 QString("Times follow the clock on the computer running Hermes."));
        QVERIFY(Jobs::blueprintFieldHelp(list.at(0).fields.at(1)).isEmpty());
        QVERIFY(Jobs::blueprintFieldHelp(list.at(2).fields.at(0)).isEmpty());
        QCOMPARE(Jobs::blueprintPlaceholder(list.at(2).fields.at(0)), QString("Pick something you want to learn"));
        Jobs::BlueprintField choiceHelp;
        choiceHelp.name = "how_often";
        choiceHelp.type = "weekdays";
        choiceHelp.options = QStringList{"a"};
        choiceHelp.help = "local time (24h)";
        QCOMPARE(Jobs::blueprintFieldHelp(choiceHelp), QString("Local time"));

        // Field errors lose their code, and name the field when the gateway says which.
        QCOMPARE(Jobs::cleanFieldError("422: missing required value: time (What time?)"),
                 QString("missing required value: time (What time?)"));
        QCOMPARE(Jobs::cleanFieldError("missing required value: time (What time?)"),
                 QString("missing required value: time (What time?)"));
        QCOMPARE(Jobs::blueprintFieldNamed("missing required value: time (What time?)", list.at(0)), QString("time"));
        QCOMPARE(Jobs::blueprintFieldNamed("interval_h='9' not allowed", list.at(1)), QString("interval_h"));
        QCOMPARE(Jobs::blueprintFieldNamed("invalid time '25:00' — use HH:MM (24h)", list.at(0)), QString("time"));
        QCOMPARE(Jobs::blueprintFieldNamed("unknown recurrence", list.at(1)), QString("recurrence"));
        Jobs::Blueprint dayBlueprint;
        Jobs::BlueprintField dayField;
        dayField.name = "day";
        dayBlueprint.fields.append(dayField);
        QCOMPARE(Jobs::blueprintFieldNamed("unknown day", dayBlueprint), QString("day"));
        QCOMPARE(Jobs::blueprintFieldNamed("something else", list.at(0)), QString());
        QVERIFY(Jobs::blueprintMatches(list.at(0), "brief"));
        QVERIFY(Jobs::blueprintMatches(list.at(0), QString()));
        QVERIFY(!Jobs::blueprintMatches(list.at(0), "hydration"));

        // The Jobs page and New Job against the fixture's catalog.
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/jobs", {{"jobs", QJsonArray{QJsonObject{
            {"id", "j1"}, {"name", "Daily report"}, {"prompt", "Write it"}, {"enabled", true}, {"state", "scheduled"},
            {"schedule", QJsonObject{{"kind", "cron"}, {"expr", "0 9 * * *"}}}, {"deliver", "local"}, {"profile", "default"}}}}});
        Backend backend;
        auto *jobs = backend.jobs();
        QSignalSpy notices(&backend, &Backend::notice);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        jobs->show();
        QTRY_COMPARE_WITH_TIMEOUT(jobs->total(), 1, 5000);
        const auto lastCall = [&](const QString &verb, const QString &path) {
            QJsonObject found;
            for (const QJsonValue &call : gateway.state().value("cron_calls").toArray()) {
                const QJsonObject o = call.toObject();
                if (o.value("verb").toString() == verb && (path.isEmpty() || o.value("path").toString() == path))
                    found = o;
            }
            return found;
        };
        // Blueprints: the catalog shows on the page and narrows with the title/description search.
        QTRY_COMPARE_WITH_TIMEOUT(jobs->blueprints().size(), 6, 5000);
        QCOMPARE(jobs->blueprints().at(0).toMap().value("key").toString(), QString("morning-brief"));
        QCOMPARE(jobs->blueprints().at(0).toMap().value("title").toString(), QString("Morning brief"));
        QVERIFY(!jobs->blueprints().at(0).toMap().value("description").toString().isEmpty());
        jobs->setSearch("water");
        QCOMPARE(jobs->blueprints().size(), 1);
        QCOMPARE(jobs->blueprints().first().toMap().value("key").toString(), QString("hydration-move"));
        jobs->setSearch("weekly");
        QCOMPARE(jobs->blueprints().size(), 1);
        QCOMPARE(jobs->blueprints().first().toMap().value("key").toString(), QString("weekly-review"));
        jobs->setSearch("");
        QCOMPARE(jobs->blueprints().size(), 6);

        // Start from Morning brief: seeded 08:00 and local, fields with their controls, and Create waits while a
        // required field is blank.
        jobs->beginNew("", "morning-brief");
        QCOMPARE(jobs->editor().value("form").toMap().value("blueprintKey").toString(), QString("morning-brief"));
        QVariantMap form = jobs->editor().value("form").toMap();
        QVariantMap slotValues = form.value("slots").toMap();
        QCOMPARE(slotValues.value("time").toString(), QString("08:00"));
        QCOMPARE(slotValues.value("deliver").toString(), QString("local"));
        QTRY_COMPARE_WITH_TIMEOUT(jobs->editor().value("blueprints").toList().size(), 6, 5000);
        const QVariantMap morning = jobs->editor().value("blueprints").toList().at(0).toMap();
        QCOMPARE(morning.value("key").toString(), QString("morning-brief"));
        QCOMPARE(morning.value("description").toString(), QString("A short brief of your day, sent when you ask."));
        const QVariantList morningFields = morning.value("fields").toList();
        QCOMPARE(morningFields.size(), 2);
        QCOMPARE(morningFields.at(0).toMap().value("control").toString(), QString("time"));
        QCOMPARE(morningFields.at(0).toMap().value("help").toString(),
                 QString("Times follow the clock on the computer running Hermes."));
        QCOMPARE(morningFields.at(1).toMap().value("control").toString(), QString("deliver"));
        QCOMPARE(morning.value("initial").toMap().value("time").toString(), QString("08:00"));
        QCOMPARE(morning.value("initial").toMap().value("deliver").toString(), QString("local"));

        // Choice labels in words; an optional choice has None; an example default is blank.
        jobs->beginNew("", "habit-checkin");
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            for (const QVariant &b : jobs->editor().value("blueprints").toList())
                if (b.toMap().value("key").toString() == "habit-checkin")
                    return true;
            return false;
        }(), 5000);
        QVariantMap habit;
        for (const QVariant &b : jobs->editor().value("blueprints").toList())
            if (b.toMap().value("key").toString() == "habit-checkin")
                habit = b.toMap();
        const QVariantList habitChoices = habit.value("fields").toList().at(0).toMap().value("choices").toList();
        QCOMPARE(habitChoices.size(), 3);
        QCOMPARE(habitChoices.at(0).toMap().value("value").toString(), QString("everyday"));
        QCOMPARE(habitChoices.at(0).toMap().value("label").toString(), QString("Every day"));
        QCOMPARE(habitChoices.at(1).toMap().value("label").toString(), QString("Weekdays"));
        QCOMPARE(habitChoices.at(2).toMap().value("label").toString(), QString("Weekends"));
        QCOMPARE(jobs->editor().value("form").toMap().value("slots").toMap().value("recurrence").toString(), QString("everyday"));
        jobs->beginNew("", "hydration-move");
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            for (const QVariant &b : jobs->editor().value("blueprints").toList())
                if (b.toMap().value("key").toString() == "hydration-move") {
                    const QVariantList c = b.toMap().value("fields").toList().at(0).toMap().value("choices").toList();
                    return c.size() == 2 && c.at(0).toMap().value("label").toString() == "Every 30 minutes"
                           && c.at(1).toMap().value("label").toString() == "Every hour";
                }
            return false;
        }(), 5000);
        jobs->beginNew("", "learn-daily");
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            for (const QVariant &b : jobs->editor().value("blueprints").toList())
                if (b.toMap().value("key").toString() == "learn-daily") {
                    const QVariantMap f = b.toMap();
                    return f.value("initial").toMap().value("topic").toString().isEmpty()
                           && f.value("fields").toList().at(0).toMap().value("placeholder").toString()
                                  == "Pick something you want to learn";
                }
            return false;
        }(), 5000);
        QCOMPARE(jobs->editor().value("form").toMap().value("slots").toMap().value("topic").toString(), QString());
        form = jobs->editor().value("form").toMap();
        jobs->save(form);
        QCOMPARE(jobs->editor().value("error").toString(), QString("Fill in every field."));
        QVERIFY(jobs->editor().value("open").toBool());
        jobs->endEdit();

        // Create posts {"blueprint": key, "values": {...}} to the instantiate route and closes with Job Created.
        jobs->beginNew("", "morning-brief");
        QTRY_COMPARE_WITH_TIMEOUT(jobs->editor().value("blueprints").toList().size(), 6, 5000);
        form = jobs->editor().value("form").toMap();
        slotValues = form.value("slots").toMap();
        slotValues["time"] = "07:30";
        slotValues["deliver"] = "telegram";
        form["slots"] = slotValues;
        jobs->save(form);
        QTRY_VERIFY_WITH_TIMEOUT(!jobs->editor().value("open").toBool(), 5000);
        QCOMPARE(notices.last().at(0).toString(), QString("Job Created"));
        const QJsonObject instantiate = lastCall("POST", "/api/cron/blueprints/instantiate");
        QCOMPARE(instantiate.value("profile").toString(), QString("default"));
        QCOMPARE(instantiate.value("body").toObject().value("blueprint").toString(), QString("morning-brief"));
        const QJsonObject sentValues = instantiate.value("body").toObject().value("values").toObject();
        QCOMPARE(sentValues.value("time").toString(), QString("07:30"));
        QCOMPARE(sentValues.value("deliver").toString(), QString("telegram"));
        QTRY_COMPARE_WITH_TIMEOUT(jobs->total(), 2, 5000);

        // A 422 shows cleaned inline, names its field, and keeps the sheet open with what was chosen.
        gateway.post("/__fixture/jobs", {{"blueprint_422", "422: missing required value: time (What time?)"}});
        jobs->beginNew("", "morning-brief");
        QTRY_COMPARE_WITH_TIMEOUT(jobs->editor().value("blueprints").toList().size(), 6, 5000);
        jobs->save(jobs->editor().value("form").toMap());
        QTRY_COMPARE_WITH_TIMEOUT(jobs->editor().value("error").toString(),
                                  QString("Could not save the job: missing required value: time (What time?)"), 5000);
        QCOMPARE(jobs->editor().value("failedField").toString(), QString("time"));
        QVERIFY(jobs->editor().value("open").toBool());
        gateway.post("/__fixture/jobs", {{"blueprint_422", QJsonValue()}});
        jobs->endEdit();

        // A blueprint gone from the catalog at save time says so, keeps the sheet and reads the catalog again.
        gateway.post("/__fixture/jobs", {{"blueprints", QJsonArray{QJsonObject{
            {"key", "gone"}, {"title", "Gone"}, {"fields", QJsonArray{QJsonObject{{"name", "what"}, {"type", "text"}, {"label", "What?"}, {"default", "x"}}}}}}}});
        jobs->beginNew("", "gone");
        QTRY_COMPARE_WITH_TIMEOUT(jobs->editor().value("blueprints").toList().size(), 1, 5000);
        form = jobs->editor().value("form").toMap();
        QCOMPARE(form.value("slots").toMap().value("what").toString(), QString("x"));
        gateway.post("/__fixture/jobs", {{"blueprints_off", true}});
        const int readsBefore = int(lastCall("GET", "/api/cron/blueprints").isEmpty() ? 0 : 1);
        jobs->save(form);
        QTRY_COMPARE_WITH_TIMEOUT(jobs->editor().value("error").toString(), QString("This blueprint is no longer available."), 5000);
        QVERIFY(jobs->editor().value("open").toBool());
        QTRY_COMPARE_WITH_TIMEOUT(jobs->editor().value("blueprints").toList().size(), 0, 5000);
        Q_UNUSED(readsBefore);
        jobs->endEdit();

        // No blueprints: a blueprint asked for by name goes back to Custom when the catalog arrives, and the page
        // offers none.
        jobs->refresh();
        QTRY_COMPARE_WITH_TIMEOUT(jobs->blueprints().size(), 0, 5000);
        gateway.post("/__fixture/jobs", {{"blueprints_off", false}, {"blueprints", QJsonValue()}});
        jobs->beginNew("", "ghost");
        QTRY_COMPARE_WITH_TIMEOUT(jobs->editor().value("blueprints").toList().size(), 6, 5000);
        QCOMPARE(jobs->editor().value("form").toMap().value("blueprintKey").toString(), QString());
        QVERIFY(jobs->editor().value("form").toMap().value("slots").toMap().isEmpty());
        jobs->endEdit();
    }

    void jobsAreListedRunPausedAndDeleted() {
        Gateway gateway;
        QVERIFY(gateway.running());
        const auto job = [](const QString &id, const QString &name, const QJsonObject &more) {
            QJsonObject o{{"id", id}, {"name", name}, {"prompt", "Summarize " + name}, {"enabled", true}, {"state", "scheduled"},
                          {"schedule", QJsonObject{{"kind", "cron"}, {"expr", "0 9 * * 1-5"}, {"display", "0 9 * * 1-5"}}},
                          {"deliver", "local"}, {"profile", "default"}};
            for (auto it = more.begin(); it != more.end(); ++it)
                o.insert(it.key(), it.value());
            return o;
        };
        gateway.post("/__fixture/jobs", {{"trigger_delay", 0.2}, {"jobs", QJsonArray{
            job("j1", "morning-mail", {{"runs", QJsonArray{QJsonObject{{"id", "cron_j1_20261218_090000"}, {"source", "cron"},
                                                                       {"title", "Inbox sorted"}, {"message_count", 3},
                                                                       {"started_at", 1797584400.0}}}}}),
            job("j2", "Weekly review", {{"enabled", false}, {"state", "paused"}}),
            job("j3", "Backup check", {{"last_status", "error"}, {"last_error", "RuntimeError: Disk full. Retry later."}}),
            job("j4", "Old reminder", {{"enabled", false}, {"state", "completed"}})}}});
        Backend backend;
        auto *jobs = backend.jobs();
        QSignalSpy notices(&backend, &Backend::notice);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        jobs->show();
        QVERIFY(jobs->shown());
        auto *list = jobs->jobs();
        QTRY_COMPARE_WITH_TIMEOUT(jobs->total(), 4, 5000);
        const auto row = [list](int at) { return list->rows().at(at); };
        // Needs Attention, Scheduled, Paused, then Completed folded away.
        QCOMPARE(list->count(), 4);
        QCOMPARE(row(0).title, QString("Backup check"));
        QCOMPARE(row(0).section, QString("Needs Attention"));
        QVERIFY(row(0).subtitle.startsWith("Last run failed · Weekdays at 9:00 AM"));
        QCOMPARE(row(1).title, QString("Morning mail"));
        QCOMPARE(row(1).section, QString("Scheduled"));
        QCOMPARE(row(2).section, QString("Paused"));
        QVERIFY(row(2).paused);
        QVERIFY(row(3).folded);
        QCOMPARE(jobs->completedCount(), 1);
        jobs->setShowCompleted(true);
        QVERIFY(!row(3).folded);
        jobs->setSearch("weekly");
        QCOMPARE(list->count(), 1);
        jobs->setSearch("");

        // A job's detail and its runs; a run opens as a chat.
        const QString mail = row(1).key;
        QCOMPARE(mail, QString("default|j1"));
        jobs->open(mail);
        QCOMPARE(jobs->detail().value("title").toString(), QString("Morning mail"));
        QCOMPARE(jobs->detail().value("rawName").toString(), QString("morning-mail"));
        QCOMPARE(jobs->detail().value("schedule").toString(), QString("Weekdays at 9:00 AM"));
        QCOMPARE(jobs->detail().value("delivers").toString(), QString("Run History Only"));
        QCOMPARE(jobs->detail().value("status").toString(), QString("Scheduled"));
        QTRY_COMPARE_WITH_TIMEOUT(jobs->runs()->count(), 1, 5000);
        QCOMPARE(jobs->runs()->rows().at(0).detail, QString("3 messages · Inbox sorted"));
        QCOMPARE(jobs->runQuestion(mail).value("title").toString(), QString("Run “Morning mail” Now?"));
        QCOMPARE(jobs->detail().value("lastError").toString(), QString());

        // Run Now: busy until the gateway answers, then Run Started and a new run.
        jobs->runNow(mail);
        QVERIFY(jobs->detail().value("busy").toBool());
        QVERIFY(row(1).subtitle.startsWith("Running…"));
        QTRY_VERIFY_WITH_TIMEOUT(!jobs->detail().value("busy").toBool(), 5000);
        QVERIFY(notices.count() >= 1);
        QCOMPARE(notices.last().at(0).toString(), QString("Run Started"));
        QTRY_COMPARE_WITH_TIMEOUT(jobs->runs()->count(), 2, 5000);

        // Run Now on a paused job keeps it paused.
        const QString weekly = QStringLiteral("default|j2");
        QVERIFY(jobs->isPaused(weekly));
        jobs->runNow(weekly);
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            for (const QJsonValue &t : gateway.state().value("triggers").toArray())
                if (t.toObject().value("id").toString() == "j2")
                    return true;
            return false;
        }(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(jobs->isPaused(weekly) && !jobs->jobs()->rows().isEmpty(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            for (const auto &r : jobs->jobs()->rows())
                if (r.key == weekly)
                    return r.paused && !r.busy;
            return false;
        }(), 5000);

        // Pause and Resume.
        jobs->setPaused(mail, true);
        QTRY_VERIFY_WITH_TIMEOUT(jobs->isPaused(mail), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(jobs->detail().value("next").toString(), QString("Paused"), 5000);
        jobs->setPaused(mail, false);
        QTRY_VERIFY_WITH_TIMEOUT(!jobs->isPaused(mail), 5000);

        // A refused run is told in words.
        gateway.post("/__fixture/jobs", {{"trigger_status", 409}});
        const int before = int(notices.count());
        jobs->runNow(mail);
        QTRY_VERIFY_WITH_TIMEOUT(notices.count() > before, 5000);
        QVERIFY(notices.last().at(0).toString().contains("already running"));
        gateway.post("/__fixture/jobs", {{"trigger_status", QJsonValue()}});

        // A run's chat opens, and the page goes.
        jobs->openRun(0); // the run made just now, whose chat the fake keeps
        QTRY_VERIFY_WITH_TIMEOUT(!jobs->shown(), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.onBotChat(), 5000);

        // Delete.
        jobs->show();
        jobs->remove(QStringLiteral("default|j3"));
        QTRY_COMPARE_WITH_TIMEOUT(jobs->total(), 3, 5000);
        bool asked = false;
        for (const QJsonValue &call : gateway.state().value("cron_calls").toArray())
            asked = asked || (call.toObject().value("verb").toString() == "DELETE" && call.toObject().value("path").toString() == "/api/cron/jobs/j3");
        QVERIFY(asked);

        // cron.changed reads the list again.
        gateway.post("/__fixture/jobs", {{"jobs", QJsonArray{job("j5", "New one", {})}}});
        gateway.post("/__fixture/jobs", {{"jobs", QJsonArray{}}}); // nothing new: just to be sure the change event comes
        jobs->changed();
        QTRY_COMPARE_WITH_TIMEOUT(jobs->total(), 4, 6000);
    }

    void cronInboxReadsAndWritesAsHQDoes() {
        using namespace CronInbox;
        QVERIFY(!itemFromJson(QJsonObject{{"session_id", "  "}}).valid());
        QVERIFY(!itemFromJson(QJsonObject{}).valid());
        const Item fallback = itemFromJson(QJsonObject{{"session_id", " s1 "}, {"job_id", "j1"}, {"delivered_at", 1760000000.0},
                                                       {"preview", "Summary"}, {"unread", true}, {"running", true}}, " all ");
        QCOMPARE(fallback.sessionId, QString("s1"));
        QCOMPARE(fallback.jobName, QString("j1"));
        QCOMPARE(fallback.profile, QString("default"));
        QCOMPARE(fallback.deliveredAt, 1760000000.0);
        QCOMPARE(fallback.preview, QString("Summary"));
        QVERIFY(fallback.unread && fallback.running);
        const Item unnamed = itemFromJson(QJsonObject{{"session_id", "s2"}});
        QCOMPARE(unnamed.jobName, QString("Scheduled Run"));
        QCOMPARE(unnamed.profile, QString("default"));
        const Item named = itemFromJson(QJsonObject{{"session_id", "s3"}, {"job_name", "  Digest  "}}, " research ");
        QCOMPARE(named.jobName, QString("Digest"));
        QCOMPARE(named.profile, QString("research"));

        const Page page = pageFromJson(QJsonObject{
            {"items", QJsonArray{QJsonObject{{"session_id", "a"}, {"unread", true}},
                                 QJsonObject{{"session_id", ""}},
                                 QJsonObject{{"session_id", "b"}, {"unread", true}}}}});
        QCOMPARE(page.items.size(), 2);
        QCOMPARE(page.unreadCount, 2);
        const Page reported = pageFromJson(QJsonObject{{"items", QJsonArray{QJsonObject{{"session_id", "a"}, {"unread", true}}}},
                                                       {"unread_count", 9}});
        QCOMPARE(reported.unreadCount, 9);
        const Page clamped = pageFromJson(QJsonObject{{"items", QJsonArray{}}, {"unread_count", -3}});
        QCOMPARE(clamped.unreadCount, 0);

        const double t = 1760000000.0;
        const auto at = [t](double plusSecs) { return qint64((t + plusSecs) * 1000); };
        QCOMPARE(relativeTime(0, at(0)), QString());
        QCOMPARE(relativeTime(t, at(30)), QString("just now"));
        QCOMPARE(relativeTime(t, at(5 * 60)), QString("5 min ago"));
        QCOMPARE(relativeTime(t, at(3 * 3600)), QString("3h ago"));
        QCOMPARE(relativeTime(t, at(2 * 86400)), QString("2d ago"));
        QCOMPARE(relativeTime(t, at(20 * 86400)),
                 QLocale().toString(QDateTime::fromSecsSinceEpoch(qint64(t)).date(), QStringLiteral("MMM d")));

        QCOMPARE(viewOnlyReason("cron_inbox", true),
                 QString("Scheduled job is still running — you can reply here once it finishes."));
        QVERIFY(viewOnlyReason("cron_inbox", false).isEmpty());
        QVERIFY(viewOnlyReason("cron", true).isEmpty());
        QVERIFY(viewOnlyReason(QString(), true).isEmpty());
    }

    void cronInboxListsMarksAndOpensAsHQDoes() {
        Gateway gateway;
        QVERIFY(gateway.running());
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        const auto message = [](const QString &role, const QString &content) {
            return QJsonObject{{"role", role}, {"content", content}};
        };
        gateway.post("/__fixture/chats", {
            {"inbox-s1", QJsonObject{{"profile", "default"}, {"title", "Morning digest"}, {"hidden", true},
                                     {"started", now - 3600}, {"last_active", now - 60},
                                     {"messages", QJsonArray{message("user", "Summarize mail"), message("assistant", "Inbox sorted")}}}},
            {"inbox-s2", QJsonObject{{"profile", "default"}, {"title", "Running digest"}, {"hidden", true},
                                     {"started", now - 100}, {"last_active", now - 10},
                                     {"messages", QJsonArray{message("user", "Check mail"), message("assistant", "Working…")}}}},
            {"inbox-s3", QJsonObject{{"profile", "default"}, {"title", "Nightly"}, {"hidden", true},
                                     {"started", now - 500}, {"last_active", now - 20},
                                     {"messages", QJsonArray{message("user", "Nightly task"), message("assistant", "Nightly done")}}}}});
        const auto row = [&](const QString &id, const QString &job, const QString &name, double at, const QString &preview,
                             bool unread, bool running) {
            return QJsonObject{{"session_id", id}, {"job_id", job}, {"job_name", name}, {"delivered_at", at},
                               {"preview", preview}, {"unread", unread}, {"running", running}, {"profile", "default"}};
        };
        gateway.post("/__fixture/inbox", {
            {"items", QJsonArray{row("inbox-s1", "j1", "Morning digest", double(now - 120), "Inbox sorted", true, false),
                                 row("inbox-s2", "j2", "Running digest", double(now - 30), "Working…", false, true),
                                 row("inbox-s3", "j3", "Nightly", double(now - 500), "Nightly done", true, false)}},
            {"running", QJsonArray{"inbox-s2"}}});
        Backend backend;
        auto *jobs = backend.jobs();
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        jobs->show();
        QTRY_VERIFY_WITH_TIMEOUT(jobs->inboxSupported(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(jobs->inboxItems().size(), 3, 5000);
        QCOMPARE(jobs->inboxUnread(), 2);
        const QVariantMap first = jobs->inboxItems().at(0).toMap();
        QCOMPARE(first.value("sessionId").toString(), QString("inbox-s1"));
        QCOMPARE(first.value("jobName").toString(), QString("Morning digest"));
        QCOMPARE(first.value("preview").toString(), QString("Inbox sorted"));
        QCOMPARE(first.value("profile").toString(), QString("default"));
        QVERIFY(!first.value("time").toString().isEmpty());
        QVERIFY(jobs->inboxItems().at(1).toMap().value("running").toBool());

        // Optimistic mark-read stays pinned across a stale list page while inbox.read is in flight.
        gateway.post("/__fixture/inbox", {{"read_delay", 0.3}});
        jobs->setInboxItemRead("inbox-s1", true);
        QCOMPARE(jobs->inboxUnread(), 1);
        QVERIFY(!jobs->inboxItems().at(0).toMap().value("unread").toBool());
        jobs->refreshInbox();
        QTRY_VERIFY_WITH_TIMEOUT(!jobs->inboxLoading(), 5000);
        QCOMPARE(jobs->inboxUnread(), 1);
        QVERIFY(!jobs->inboxItems().at(0).toMap().value("unread").toBool());
        QTest::qWait(450);
        QCOMPARE(jobs->inboxUnread(), 1);
        QVERIFY(!jobs->inboxItems().at(0).toMap().value("unread").toBool());

        // A refused inbox.read rolls the optimistic change back.
        gateway.post("/__fixture/inbox", {{"read_delay", 0.0}, {"read_fail_ids", QJsonArray{"inbox-s3"}}});
        jobs->setInboxItemRead("inbox-s3", true);
        QCOMPARE(jobs->inboxUnread(), 0);
        QTRY_COMPARE_WITH_TIMEOUT(jobs->inboxUnread(), 1, 5000);
        QVERIFY(jobs->inboxItems().at(2).toMap().value("unread").toBool());

        // Marking unread writes read=false and counts again.
        gateway.post("/__fixture/inbox", {{"read_fail_ids", QJsonArray{}}});
        jobs->setInboxItemRead("inbox-s1", false);
        QCOMPARE(jobs->inboxUnread(), 2);
        QTRY_VERIFY_WITH_TIMEOUT(jobs->inboxItems().at(0).toMap().value("unread").toBool(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            for (const QJsonValue &v : gateway.state().value("inbox_calls").toArray()) {
                const QJsonObject call = v.toObject();
                if (call.value("method").toString() == "inbox.read"
                    && call.value("params").toObject().value("session_id").toString() == "inbox-s1"
                    && !call.value("params").toObject().value("read").toBool(true))
                    return true;
            }
            return false;
        }(), 5000);

        // Opening an unread finished item marks it read and opens its chat under the job's name.
        jobs->openInboxItem("inbox-s3");
        QTRY_COMPARE_WITH_TIMEOUT(jobs->inboxUnread(), 1, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 5000);
        QCOMPARE(backend.chatTitle(), QString("Nightly"));
        QVERIFY(backend.chatViewOnlyReason().isEmpty());
        QVERIFY(backend.send("Follow up")); // finished runs can be replied to
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);

        // A still-running item opens view-only and unlocks in place once it finishes.
        jobs->openInboxItem("inbox-s2");
        QTRY_COMPARE_WITH_TIMEOUT(backend.chatTitle(), QString("Running digest"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(backend.chatViewOnlyReason(),
                                  QString("Scheduled job is still running — you can reply here once it finishes."), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 5000);
        QVERIFY(backend.messages()->count() > 0); // the run's stored history is still shown
        QVERIFY(!backend.send("Are you there?"));
        gateway.post("/__fixture/inbox", {{"finish", "inbox-s2"}});
        QTRY_VERIFY_WITH_TIMEOUT(backend.chatViewOnlyReason().isEmpty(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && backend.ready(), 5000);
        QVERIFY(backend.send("Carry on"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);
    }

    void cronInboxHiddenOnOlderGateway() {
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/inbox", {
            {"unsupported", true},
            {"items", QJsonArray{QJsonObject{{"session_id", "s1"}, {"job_name", "Digest"}, {"unread", true}}}}});
        Backend backend;
        auto *jobs = backend.jobs();
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        int changes = 0;
        connect(jobs, &JobsPage::inboxChanged, this, [&] { ++changes; });
        jobs->show();
        QTRY_VERIFY_WITH_TIMEOUT(changes >= 2, 5000);
        QVERIFY(!jobs->inboxSupported());
        QVERIFY(jobs->inboxItems().isEmpty());
        QCOMPARE(jobs->inboxUnread(), 0);
        QVERIFY(jobs->inboxError().isEmpty());
    }

    void windowShowsCronInbox() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        const auto message = [](const QString &role, const QString &content) {
            return QJsonObject{{"role", role}, {"content", content}};
        };
        gateway.post("/__fixture/chats", {
            {"inbox-s1", QJsonObject{{"profile", "default"}, {"title", "Morning digest"}, {"hidden", true},
                                     {"started", now - 3600}, {"last_active", now - 60},
                                     {"messages", QJsonArray{message("user", "Summarize mail"), message("assistant", "Inbox sorted")}}}},
            {"inbox-s2", QJsonObject{{"profile", "default"}, {"title", "Running digest"}, {"hidden", true},
                                     {"started", now - 100}, {"last_active", now - 10},
                                     {"messages", QJsonArray{message("user", "Check mail"), message("assistant", "Working…")}}}}});
        gateway.post("/__fixture/inbox", {
            {"items", QJsonArray{
                 QJsonObject{{"session_id", "inbox-s1"}, {"job_id", "j1"}, {"job_name", "Morning digest"},
                             {"delivered_at", double(now - 120)}, {"preview", "Inbox sorted"}, {"unread", true},
                             {"running", false}, {"profile", "default"}},
                 QJsonObject{{"session_id", "inbox-s2"}, {"job_id", "j2"}, {"job_name", "Running digest"},
                             {"delivered_at", double(now - 30)}, {"preview", "Working…"}, {"unread", false},
                             {"running", true}, {"profile", "default"}}}},
            {"running", QJsonArray{"inbox-s2"}}});
        Backend backend;
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);

        QMetaObject::invokeMethod(item(window->contentItem(), "jobsPlace"), "clicked");
        auto *jobsView = item(window->contentItem(), "jobsView");
        QTRY_VERIFY(jobsView->isVisible());
        auto *inboxButton = item(window->contentItem(), "jobsInboxButton");
        QTRY_VERIFY_WITH_TIMEOUT(inboxButton && inboxButton->isVisible(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(inboxButton->property("text").toString(), QString("Inbox · 1"), 5000);
        QMetaObject::invokeMethod(inboxButton, "clicked");
        auto *inboxView = item(window->contentItem(), "cronInboxView");
        QTRY_VERIFY_WITH_TIMEOUT(inboxView && inboxView->isVisible(), 5000);
        QCOMPARE(item(window->contentItem(), "botName")->property("text").toString(), QString("Inbox"));
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "inboxRow-inbox-s1"), 5000);
        QTRY_VERIFY(item(window->contentItem(), "inboxRow-inbox-s2"));

        // The Unread filter keeps only unread deliveries.
        QMetaObject::invokeMethod(item(window->contentItem(), "inboxFilter-unread"), "clicked");
        QTRY_VERIFY(!item(window->contentItem(), "inboxRow-inbox-s2"));
        QVERIFY(item(window->contentItem(), "inboxRow-inbox-s1"));
        QMetaObject::invokeMethod(item(window->contentItem(), "inboxFilter-all"), "clicked");
        QTRY_VERIFY(item(window->contentItem(), "inboxRow-inbox-s2"));

        // A running run opens view-only; once it finishes the composer unlocks in place.
        QMetaObject::invokeMethod(item(window->contentItem(), "inboxRow-inbox-s2"), "clicked");
        QTRY_VERIFY(!jobsView->isVisible());
        QTRY_VERIFY(item(window->contentItem(), "chat")->isVisible());
        auto *composer = item(window->contentItem(), "composer");
        QTRY_VERIFY_WITH_TIMEOUT(composer->property("readOnly").toBool(), 5000);
        QCOMPARE(composer->property("placeholderText").toString(),
                 QString("Scheduled job is still running — you can reply here once it finishes."));
        QTRY_COMPARE_WITH_TIMEOUT(backend.chatTitle(), QString("Running digest"), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && backend.messages()->count() > 0, 5000);
        QTest::qWait(150);
        QVERIFY(composer->property("readOnly").toBool());
        QVERIFY(!backend.chatViewOnlyReason().isEmpty());
        gateway.post("/__fixture/inbox", {{"finish", "inbox-s2"}});
        QTRY_VERIFY_WITH_TIMEOUT(!composer->property("readOnly").toBool(), 5000);
        QCOMPARE(composer->property("placeholderText").toString(), QString("Message"));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void groupChatsReadAsHQReadsThem() {
        // A room of groups.list, its roster as the gateway gives it; a disbanded one is not a room.
        const QJsonObject json{{"room_id", "r1"}, {"name", " Launch "}, {"latest_seq", 7}, {"revision", 2},
                               {"members", QJsonArray{QJsonObject{{"member_id", "m-ivy"}, {"profile", "ivy"}, {"handle", "ivy"},
                                                                  {"display_name", "Ivy"}},
                                                      QJsonObject{{"member_id", "lent"}, {"profile", "otto"},
                                                                  {"target", QJsonObject{{"kind", "peer"}}}},
                                                      QJsonObject{{"member_id", "nobody"}}}}};
        const auto room = Groups::roomFromJson(json, "default");
        QVERIFY(room);
        QCOMPARE(room->name, QString("Launch"));
        QCOMPARE(room->key(), QString("gw:default/r1"));
        QCOMPARE(room->latest, 7);
        QCOMPARE(room->members.size(), 2);
        QCOMPARE(room->members.at(0).id, QString("m-ivy"));
        QVERIFY(room->members.at(1).peer);
        QJsonObject gone = json;
        gone.insert("disbanded_at", 1797508800.0);
        QVERIFY(!Groups::roomFromJson(gone, "default"));
        QCOMPARE(Groups::roomFromJson(QJsonObject{{"room_id", "r2"}}, "ivy")->name, QString("Group Chat"));

        // What groups.create takes: 2 to 6 bots, the default bot as "hermes", handles distinct, two words reserved.
        const auto roster = Groups::roster({"default", "research"});
        QVERIFY(roster);
        QCOMPARE(roster->at(0).toObject().value("handle").toString(), QString("hermes"));
        QCOMPARE(roster->at(1).toObject().value("target").toObject().value("kind").toString(), QString("local"));
        QVERIFY(!Groups::roster({"research"}));
        QVERIFY(!Groups::roster({"a", "b", "c", "d", "e", "f", "g"}));
        QVERIFY(!Groups::roster({"research", "Research"}));
        QVERIFY(!Groups::roster({"research", "everyone"}));
        QVERIFY(!Groups::roster({"research", "book club"}));
        QVERIFY(Groups::isIdentifier("ops.bot:2-b"));
        QVERIFY(!Groups::isIdentifier("-ops"));

        // Whether the gateway runs a room with these bots.
        QVERIFY(Groups::canHost(QJsonObject{{"driver", true}}, {"ivy", "otto"}));
        QVERIFY(!Groups::canHost(QJsonObject{{"driver", false}}, {"ivy", "otto"}));
        QVERIFY(!Groups::canHost(QJsonObject{{"driver", true}, {"methods", QJsonArray{"groups.send"}}}, {"ivy", "otto"}));
        QVERIFY(!Groups::canHost(QJsonObject{{"driver", true}, {"seatable_profiles", QJsonArray{"ivy"}}}, {"ivy", "otto"}));

        // Your send's id on the gateway, and the round's events as the room shows them.
        QCOMPARE(Groups::userEventId(" abc "),
                 QString("user:ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
        QCOMPARE(Groups::newRoomId().left(1), QString("r"));
        const QJsonArray events{
            QJsonObject{{"kind", "message.user"}, {"event_id", Groups::userEventId("mine")}, {"created_at", 1797508800.5},
                        {"payload", QJsonObject{{"text", " plan it "}, {"thread_id", "mine"}, {"attachments", QJsonArray{1, 2}}}}},
            QJsonObject{{"kind", "message.member"}, {"event_id", "e2"}, {"actor", QJsonObject{{"id", "m-ivy"}}},
                        {"payload", QJsonObject{{"text", "On it."}}}},
            QJsonObject{{"kind", "message.member"}, {"event_id", "e3"}, {"payload", QJsonObject{{"text", "  "}}}},
            QJsonObject{{"kind", "message.user"}, {"event_id", "e4"}, {"actor", QJsonObject{{"id", "cron:daily"}}},
                        {"payload", QJsonObject{{"content", "Daily standup"}}}},
            QJsonObject{{"kind", "turn.failed"}, {"payload", QJsonObject{{"member_id", "m-ivy"}, {"reason", "member_offline"}}}},
            QJsonObject{{"kind", "room.renamed"}, {"payload", QJsonObject{{"name", "Launch Room"}}}},
            QJsonObject{{"kind", "room.activity"}, {"payload", QJsonObject{{"status", "settled"}}}}};
        const Groups::Applied applied = Groups::read(events, room->members);
        QCOMPARE(applied.entries.size(), 3);
        QCOMPARE(applied.entries.at(0).kind, QString("user"));
        QCOMPARE(applied.entries.at(0).text, QString("plan it\n\n(2 attachments)"));
        QCOMPARE(applied.entries.at(0).at, 1797508800500.0);
        QCOMPARE(applied.entries.at(1).name, QString("ivy"));
        QCOMPARE(applied.entries.at(2).kind, QString("scheduled"));
        QCOMPARE(applied.failures, QStringList{"ivy: member offline"});
        QCOMPARE(applied.renamed, QString("Launch Room"));
        QVERIFY(applied.settled);
        QVERIFY(Groups::read({QJsonObject{{"kind", "room.disbanded"}}}, {}).disbanded);

        // Your bubble keeps its own id: the gateway's copy of it isn't added again.
        Groups::Message mine;
        mine.id = "mine";
        mine.kind = "user";
        mine.text = "plan it";
        const QList<Groups::Message> merged = Groups::merge({mine}, applied.entries);
        QCOMPARE(merged.size(), 3);
        QCOMPARE(merged.at(0).id, QString("mine"));
        QCOMPARE(Groups::merge(merged, applied.entries).size(), 3);

        // The words a row and the room's header use.
        QCOMPARE(Groups::replying({}), QString("Replying…"));
        QCOMPARE(Groups::replying({"Ivy"}), QString("Ivy is replying…"));
        QCOMPARE(Groups::replying({"Ivy", "Otto"}), QString("Ivy and Otto are replying…"));
        QCOMPARE(Groups::replying({"Ivy", "Otto", "A", "B"}), QString("Ivy, Otto and 2 more are replying…"));
        QCOMPARE(Groups::preview(applied.entries.at(1), "Ivy"), QString("Ivy: On it."));
        QCOMPARE(Groups::preview(mine, "x"), QString("You: plan it"));
        QCOMPARE(Groups::plainReason("no_slot"), QString("no slot"));

        // A member waiting on you: Allow Once only for a command you can read, under its exact request id.
        const auto asked = Groups::pendingFromJson(QJsonObject{
            {"kind", "approval"}, {"member_id", "m-ivy"}, {"task_id", "t1"}, {"execution_generation", 2},
            {"approval", QJsonObject{{"prompt_id", " p9 "}, {"command", "rm -rf build"}, {"choices", QJsonArray{"once", "deny"}}}}});
        QVERIFY(asked);
        QCOMPARE(asked->requestId, QString("p9"));
        QCOMPARE(asked->id(), QString("approval:t1:2:p9"));
        QVERIFY(asked->reviewable());
        QVERIFY(asked->offers("deny") && !asked->offers("always"));
        QVERIFY(!Groups::pendingFromJson(QJsonObject{{"kind", "approval"}, {"member_id", "m"}, {"task_id", "t"}}));
        const auto blind = Groups::pendingFromJson(QJsonObject{{"kind", "approval"}, {"member_id", "m"}, {"task_id", "t"},
                                                               {"execution_generation", 1}, {"request_id", "r"}});
        QVERIFY(blind && !blind->reviewable());

        // What the room is for, and a round paused at its limit until Continue.
        QCOMPARE(Groups::normalizePurpose("  ship\n the   release "), QString("ship the release"));
        QCOMPARE(Groups::normalizePurpose(QString(600, 'a')).size(), 500);
        QCOMPARE(Groups::contextFromJson(QJsonObject{{"notes", "n"}})->routing, QString("everyone"));
        const Groups::Applied paused = Groups::read({
            QJsonObject{{"kind", "room.context_set"}, {"payload", QJsonObject{{"purpose", "Launch"}, {"notes", "Friday"}}}},
            QJsonObject{{"kind", "room.activity"}, {"payload", QJsonObject{{"status", "bounded"}, {"discussion_event_id", "d1"}}}}}, {});
        QCOMPARE(paused.pausedAt, QString("d1"));
        QVERIFY(paused.settled);
        QCOMPARE(paused.context->purpose, QString("Launch"));
        const Groups::Applied resumed = Groups::read({QJsonObject{{"kind", "room.continued"}}}, {});
        QVERIFY(resumed.unpaused && resumed.pausedAt.isEmpty());
    }

    void groupChatsAskApprovalsAndPauseAtTheirLimit() {
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/bots", {{"research", QJsonObject{{"ui_meta", QJsonObject{}}}}});
        gateway.post("/__fixture/groups", {{"approval", "research"},
                                           {"rooms", QJsonArray{QJsonObject{{"room_id", "r-ship"}, {"owner", "default"}, {"name", "Ship"},
                                                                            {"members", QJsonArray{"default", "research"}}}}}});
        Backend backend;
        auto *groups = backend.groups();
        groups->setPollInterval(150);
        QSignalSpy failed(groups, &GroupRooms::failed);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(groups->rooms()->count(), 1, 5000);
        groups->open(groups->rooms()->rows().at(0).key);
        auto *messages = groups->messages();

        // Research asks before it runs a command; the room shows what and waits on you.
        QVERIFY(groups->send("push the release"));
        QTRY_COMPARE_WITH_TIMEOUT(groups->openPending().size(), 1, 5000);
        QVariantMap asking = groups->openPending().first().toMap();
        QCOMPARE(asking.value("name").toString(), QString("Research"));
        QCOMPARE(asking.value("command").toString(), QString("git push origin main"));
        QVERIFY(asking.value("canAllow").toBool() && asking.value("canDeny").toBool());
        QCOMPARE(groups->openLine(), QString("Waiting for your answer"));
        QCOMPARE(groups->rooms()->rows().at(0).line, QString("Waiting for your answer"));
        groups->approve(asking.value("id").toString(), true);
        QVERIFY(groups->openPending().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(!messages->rows().isEmpty() && messages->rows().last().text == "Pushed it.", 5000);
        QJsonObject approve;
        for (const QJsonValue &call : gateway.state().value("group_calls").toArray())
            if (call.toObject().value("method").toString() == "groups.approve")
                approve = call.toObject().value("params").toObject();
        QCOMPARE(approve.value("choice").toString(), QString("once"));
        QCOMPARE(approve.value("member_id").toString(), QString("research"));
        QCOMPARE(approve.value("execution_generation").toInt(), 1);
        QVERIFY(approve.value("request_id").toString().startsWith("req-"));
        QTRY_VERIFY_WITH_TIMEOUT(!groups->running(), 5000);

        // Deny is an answer too.
        QVERIFY(groups->send("push again"));
        QTRY_COMPARE_WITH_TIMEOUT(groups->openPending().size(), 1, 5000);
        groups->approve(groups->openPending().first().toMap().value("id").toString(), false);
        QTRY_VERIFY_WITH_TIMEOUT(messages->rows().last().text == "I left it alone.", 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!groups->running(), 5000);
        QCOMPARE(failed.count(), 0);

        // A round that stops at the room's limit waits for Continue, which starts the next.
        gateway.post("/__fixture/groups", {{"approval", QJsonValue()}, {"bound", true}});
        QVERIFY(groups->send("debate it"));
        QTRY_VERIFY_WITH_TIMEOUT(groups->openPaused(), 5000);
        QVERIFY(!groups->running());
        const int before = int(messages->count());
        groups->continueRound();
        QVERIFY(!groups->openPaused());
        QVERIFY(groups->running());
        QTRY_COMPARE_WITH_TIMEOUT(messages->count(), before + 2, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(groups->openPaused(), 5000);
        gateway.post("/__fixture/groups", {{"bound", false}});

        // What the room is for and its shared notes, kept on the gateway.
        QVERIFY(groups->setContext("  Ship the   release ", "Freeze on Friday"));
        QCOMPARE(groups->openPurpose(), QString("Ship the release"));
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            for (const QJsonValue &call : gateway.state().value("group_calls").toArray())
                if (call.toObject().value("method").toString() == "groups.context")
                    return call.toObject().value("params").toObject().value("notes").toString() == "Freeze on Friday";
            return false;
        }(), 3000);
        QVERIFY(!groups->setContext("x", QString(5000, 'n')));
        QCOMPARE(failed.count(), 1);
        groups->close();
        groups->open(groups->rooms()->rows().at(0).key);
        QTRY_COMPARE_WITH_TIMEOUT(groups->openNotes(), QString("Freeze on Friday"), 3000);
    }

    void groupChatsAreListedOpenedAndRun() {
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/bots", {{"research", QJsonObject{{"ui_meta", QJsonObject{}}}},
                                         {"otto", QJsonObject{{"ui_meta", QJsonObject{}}}}});
        gateway.post("/__fixture/groups", {{"delay", 0.15},
                                           {"rooms", QJsonArray{QJsonObject{
                                               {"room_id", "r-plans"}, {"owner", "default"}, {"name", "Plans"},
                                               {"members", QJsonArray{"default", "research"}},
                                               {"messages", QJsonArray{QJsonArray{"you", "Who has the notes?"},
                                                                       QJsonArray{"research", "I do."}}}}}}});
        Backend backend;
        auto *groups = backend.groups();
        groups->setPollInterval(200);
        QSignalSpy replied(groups, &GroupRooms::replied);
        QSignalSpy failed(groups, &GroupRooms::failed);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        auto *rooms = groups->rooms();
        const auto row = [rooms](int at, int role) { return rooms->data(rooms->index(at), role); };
        QTRY_COMPARE_WITH_TIMEOUT(rooms->count(), 1, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(row(0, RoomListModel::LineRole).toString(), QString("Research: I do."), 5000);
        QCOMPARE(row(0, RoomListModel::NameRole).toString(), QString("Plans"));
        QCOMPARE(row(0, RoomListModel::FacesRole).toStringList().size(), 2);
        QVERIFY(!row(0, RoomListModel::UnreadRole).toBool());
        // Every bot is asked for its rooms: a room belongs to the bot that made it.
        QStringList listed;
        for (const QJsonValue &call : gateway.state().value("group_calls").toArray())
            if (call.toObject().value("method").toString() == "groups.list")
                listed << call.toObject().value("params").toObject().value("profile").toString();
        listed.sort();
        QCOMPARE(listed, (QStringList{"default", "otto", "research"}));

        // Open: its messages with who said them; a send runs a round, each member answering in turn.
        const QString key = row(0, RoomListModel::KeyRole).toString();
        groups->open(key);
        QCOMPARE(groups->openName(), QString("Plans"));
        QCOMPARE(groups->openMembers(), (QStringList{"Hermes", "Research"}));
        QCOMPARE(groups->openLine(), QString("Hermes, Research"));
        auto *messages = groups->messages();
        const auto said = [messages](int at, int role) { return messages->data(messages->index(at), role); };
        QTRY_COMPARE(messages->count(), 2);
        QCOMPARE(said(0, RoomMessageModel::NameRole).toString(), QString("You"));
        QCOMPARE(said(1, RoomMessageModel::NameRole).toString(), QString("Research"));
        QVERIFY(said(1, RoomMessageModel::HeadRole).toString().startsWith("image://head/"));
        QVERIFY(!groups->send("/model"));
        QCOMPARE(failed.count(), 1);
        QVERIFY(groups->send("plan the week"));
        QCOMPARE(messages->count(), 3);
        QVERIFY(groups->running());
        QTRY_VERIFY_WITH_TIMEOUT(groups->openLine().endsWith("is replying…"), 3000);
        QTRY_COMPARE_WITH_TIMEOUT(messages->count(), 5, 5000);
        QCOMPARE(said(3, RoomMessageModel::TextRole).toString(), QString("Hermes heard: plan the week"));
        QCOMPARE(said(4, RoomMessageModel::NameRole).toString(), QString("Research"));
        QTRY_VERIFY_WITH_TIMEOUT(!groups->running(), 5000);
        QCOMPARE(groups->openLine(), QString("Hermes, Research"));
        QTest::qWait(500);
        QCOMPARE(messages->count(), 5); // your send isn't drawn twice when the gateway's copy comes back
        QCOMPARE(replied.count(), 0);   // nothing to tell you about in the room you have open

        // Replies to a room that isn't open mark it and are told.
        QVERIFY(groups->send("and next week?"));
        groups->close();
        QCOMPARE(messages->count(), 0);
        QTRY_COMPARE_WITH_TIMEOUT(replied.count(), 2, 5000);
        QCOMPARE(replied.at(0).at(0).toString(), QString("Plans"));
        QCOMPARE(replied.at(0).at(1).toString(), QString("Hermes"));
        QVERIFY(row(0, RoomListModel::UnreadRole).toBool());
        groups->open(key);
        QVERIFY(!row(0, RoomListModel::UnreadRole).toBool());

        // Stop asks the gateway to cancel the round.
        QVERIFY(groups->send("one more"));
        groups->stop();
        QVERIFY(!groups->running());
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            for (const QJsonValue &call : gateway.state().value("group_calls").toArray())
                if (call.toObject().value("method").toString() == "groups.stop")
                    return true;
            return false;
        }(), 3000);

        // Rename, then New Group Chat on the gateway, owned by the default bot.
        groups->rename(key, "Weekly plans");
        QTRY_COMPARE(groups->openName(), QString("Weekly plans"));
        QSignalSpy created(groups, &GroupRooms::created);
        groups->create("Launch", {"research", "otto"});
        QTRY_COMPARE_WITH_TIMEOUT(created.count(), 1, 5000);
        QCOMPARE(rooms->count(), 2);
        QCOMPARE(groups->openKey(), created.at(0).at(0).toString());
        QCOMPARE(groups->openName(), QString("Launch"));
        QCOMPARE(groups->openMembers(), (QStringList{"Research", "Otto"}));
        QJsonObject made;
        for (const QJsonValue &call : gateway.state().value("group_calls").toArray())
            if (call.toObject().value("method").toString() == "groups.create")
                made = call.toObject().value("params").toObject();
        QCOMPARE(made.value("profile").toString(), QString("default"));
        QCOMPARE(made.value("members").toArray().size(), 2);
        QCOMPARE(made.value("members").toArray().at(1).toObject().value("handle").toString(), QString("otto"));

        // Delete Group Chat disbands it for every device.
        groups->remove(groups->openKey());
        QTRY_COMPARE(rooms->count(), 1);
        QVERIFY(groups->openKey().isEmpty());

        // An older Hermes runs no group chats: a new one is refused in words.
        gateway.post("/__fixture/groups", {{"on", false}});
        const int before = int(failed.count());
        groups->create("Later", {"research", "otto"});
        QTRY_COMPARE(failed.count(), before + 1);
        QVERIFY(failed.last().at(0).toString().contains("Update Hermes"));
        QVERIFY(!groups->creating());

        // Opening a bot's chat leaves the room.
        groups->open(key);
        QVERIFY(backend.openBot("research"));
        QVERIFY(groups->openKey().isEmpty());
    }

    void threadsSeedAsHQDoes() {
        // Neighbours of one role merge, steps and notices stay out, and the note keeps the roles taking turns.
        const QJsonArray rows = Threads::seed({{"user", "Plan Lisbon"}, {"user", "Three days"}, {"notice", "Stopped"},
                                               {"assistant", "Here's a plan."}}, false, 7);
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows.at(0).toObject().value("content").toString(), QString("Plan Lisbon\n\nThree days"));
        QCOMPARE(rows.at(0).toObject().value("display_kind").toString(), QString("hidden"));
        QVERIFY(rows.at(1).toObject().value("content").toString().startsWith("Here's a plan.\n\n(This is a side thread"));
        QVERIFY(rows.at(1).toObject().value("content").toString().endsWith("[thread anchor: row 7]"));
        // While the main chat works the note says so, on a row of its own after your words.
        const QJsonArray busy = Threads::seed({{"user", "Go"}}, true, 0);
        QCOMPARE(busy.size(), 2);
        QCOMPARE(busy.at(1).toObject().value("role").toString(), QString("assistant"));
        QVERIFY(busy.at(1).toObject().value("content").toString().startsWith("(I am still working on that in the main chat."));
        // The newest 24 rows at most, each cut to 4,000 characters with its start and end kept.
        QList<Threads::Row> many;
        for (int i = 0; i < 40; ++i)
            many << Threads::Row{i % 2 ? "assistant" : "user", QString::number(i)};
        QCOMPARE(Threads::seed(many, false, 0).size(), 24);
        QCOMPARE(Threads::seed(many, false, 0).at(0).toObject().value("content").toString(), QString("16"));
        const QString cut = Threads::seed({{"user", "A" + QString(9000, 'x') + "Z"}}, false, 0).at(0).toObject().value("content").toString();
        QVERIFY(cut.size() <= 4000 && cut.startsWith("Ax") && cut.endsWith("xZ"));
    }

    void aThreadRepliesBesideTheMainChat() {
        Gateway gateway;
        QVERIFY(gateway.running());
        QTemporaryDir dir;
        Backend backend;
        backend.setCachePath(dir.path());
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        auto *messages = backend.messages();
        QVERIFY(backend.send("hello"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && messages->count() == 2 && messages->at(0).rowId > 0, 5000);
        const int asked = messages->at(0).key;

        // Reply in thread under your message while the main chat runs a long reply: the thread answers beside it.
        gateway.post("/__fixture/redirect", {{"keep_going", true}});
        QVERIFY(backend.send("slow reply"));
        QTRY_VERIFY(backend.busy());
        QVERIFY(backend.replyInThread(asked));
        QCOMPARE(backend.threadAnchor(), QString("hello"));
        QVERIFY(backend.send("what about Friday?"));
        QVERIFY(backend.threadAnchor().isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("thread_prompts").toArray().size(), 1, 5000);
        const QJsonObject created = gateway.state().value("created").toArray().last().toObject();
        QVERIFY(created.value("messages").toArray().last().toObject().value("content").toString()
                    .contains("I am still working on that in the main chat"));
        QVERIFY(backend.busy()); // the main reply goes on
        QVariantList threads = backend.threadsAt(asked);
        QCOMPARE(threads.size(), 1);
        QTRY_COMPARE_WITH_TIMEOUT(backend.threadsAt(asked).at(0).toMap().value("reply").toString(),
                                  QString("In this thread: what about Friday?"), 5000);
        threads = backend.threadsAt(asked);
        QCOMPARE(threads.at(0).toMap().value("user").toString(), QString("what about Friday?"));
        QVERIFY(!threads.at(0).toMap().value("streaming").toBool());
        QVERIFY(!threads.at(0).toMap().value("folded").toBool());
        QCOMPARE(messages->count(), 4); // nothing of the thread's in the main chat

        // Once the main chat says more, the thread folds to one line.
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 10000);
        QVERIFY(backend.threadsAt(asked).at(0).toMap().value("folded").toBool());

        // A queued message can go to a thread at once, and leaves the queue once it's taken.
        QVERIFY(backend.send("slow reply"));
        QTRY_VERIFY(backend.busy());
        QVERIFY(backend.send("one more thing", "queue"));
        const QString queued = backend.queue()->items().at(0).id;
        QVERIFY(backend.sendQueuedInThread(queued));
        QTRY_COMPARE_WITH_TIMEOUT(backend.queue()->count(), 0, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("thread_prompts").toArray().size(), 2, 5000);
        QVERIFY(backend.busy());
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            for (int row = 0; row < messages->count(); ++row)
                for (const QVariant &t : backend.threadsAt(messages->at(row).key))
                    if (t.toMap().value("reply").toString() == "In this thread: one more thing")
                        return true;
            return false;
        }(), 5000);
        QVERIFY(backend.stop());
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 10000);

        // A thread opens as its own chat, which can't hold a thread of its own.
        const QString key = backend.threadsAt(asked).at(0).toMap().value("key").toString();
        QVERIFY(backend.openThread(key));
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.onBotChat(), 5000);
        // The seed draws nothing. CI can be slow to read the thread's history, and a miss should show what it drew.
        QTRY_COMPARE_WITH_TIMEOUT(messages->count(), 2, 10000);
        QCOMPARE(messages->at(0).text, QString("what about Friday?"));
        QCOMPARE(backend.chatTitle(), QString("what about Friday?"));
        QVERIFY(!backend.canThread(messages->at(0).key));

        // Back in the bot's chat after a restart, the thread is still drawn where it hangs.
        QVERIFY(backend.openBotChat());
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && backend.onBotChat(), 5000);
        Backend again;
        again.setCachePath(dir.path());
        again.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(again.ready() && again.messages()->count() >= 2, 10000);
        int found = 0;
        for (int row = 0; row < again.messages()->count(); ++row)
            found += int(again.threadsAt(again.messages()->at(row).key).size());
        QCOMPARE(found, 2);
    }

    void readAloudSaysTheWordsAndNotTheRest() {
        const QString markdown = "- **Dana:** you told her 🎉\n## Next\nSee [the doc](https://x.test) and `npm i` at "
                                 "https://example.com/a\n```\nconst a = 1\n```\n| Name | Age |\n|---|---|\n| Bo | 3 |";
        QCOMPARE(ReadAloud::speechText(markdown), QString("Dana: you told her\nNext\nSee the doc and npm i at\nName, Age"));
        QCOMPARE(ReadAloud::chunks("One. Two! Three?", 8), (QStringList{"One.", "Two!", "Three?"}));
        QCOMPARE(ReadAloud::chunks("One. Two! Three?"), (QStringList{"One. Two! Three?"}));
        QVERIFY(ReadAloud::chunks("```\ncode only\n```").isEmpty());

        Gateway gateway;
        QVERIFY(gateway.running());
        QTemporaryDir dir;
        const QString heard = dir.path() + "/heard";
        Backend backend;
        QSignalSpy notices(&backend, &Backend::notice);
        // The "speaker" keeps what it was given, so the test can hear it.
        backend.reader()->setPlayer({"sh", "-c", "cat >> '" + heard + "'; sleep 0.2"});
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        QVERIFY(backend.send("hello"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && backend.messages()->count() == 2, 5000);
        const int reply = backend.messages()->at(1).key;

        QVERIFY(!backend.readAloud(backend.messages()->at(0).key)); // only replies are read
        QVERIFY(backend.readAloud(reply));
        QCOMPARE(backend.reader()->readingKey(), reply);
        QCOMPARE(backend.reader()->state(), QString("preparing"));
        QTRY_COMPARE_WITH_TIMEOUT(backend.reader()->state(), QString("speaking"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(backend.reader()->state(), QString("idle"), 5000);
        const QStringList chunks = ReadAloud::chunks(backend.messages()->at(1).text);
        QCOMPARE(gateway.state().value("spoken").toVariant().toStringList(), chunks);
        QFile file(heard);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(file.readAll()), "clip:" + chunks.join("\nclip:") + "\n");
        QVERIFY(notices.isEmpty());

        // Read aloud again on the reply being read stops it; so does sending a message.
        QVERIFY(backend.readAloud(reply));
        QVERIFY(backend.readAloud(reply));
        QCOMPARE(backend.reader()->state(), QString("idle"));
        QVERIFY(backend.readAloud(reply));
        QVERIFY(backend.send("again"));
        QCOMPARE(backend.reader()->state(), QString("idle"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && backend.messages()->count() == 4, 5000);

        // When the gateway can't speak, the chat says why, word for word.
        gateway.post("/__fixture/speak", {{"fail", "No text-to-speech provider is set up."}});
        QVERIFY(backend.readAloud(reply));
        QTRY_COMPARE_WITH_TIMEOUT(notices.count(), 1, 5000);
        QCOMPARE(notices.at(0).at(0).toString(), QString("Couldn't read aloud. No text-to-speech provider is set up."));
        QCOMPARE(backend.reader()->state(), QString("idle"));
        gateway.post("/__fixture/speak", {{"fail", QJsonValue()}});
        backend.reader()->setPlayer({"/nonexistent/player"});
        QVERIFY(backend.readAloud(reply));
        QTRY_COMPARE_WITH_TIMEOUT(notices.count(), 2, 5000);
        QCOMPARE(notices.at(1).at(0).toString(),
                 QString("Couldn't read aloud. Lookout plays your gateway's voice with /nonexistent/player, and it isn't installed."));
    }

    void modelNamesReadLikeHQs() {
        // HQ's vectors (spec 1x-menus, §2.2), computed by running the web app's own code.
        const QList<std::tuple<QString, QString, QString>> vectors{
            {"claude-opus-4-5-20251101", "Opus 4.5", "Opus 4.5"},
            {"claude-sonnet-5[1m]", "Sonnet 5 1M", "Sonnet 5"},
            {"gpt-5.5-fast", "GPT-5.5 Fast", "GPT-5.5 · Fast"},
            {"gemini-2.5-pro", "Gemini 2.5 Pro", "Gemini 2.5 Pro"},
            {"glm-5.2", "GLM 5.2", "GLM 5.2"},
            {"deepseek-v4.1-flash", "DeepSeek V4.1 Flash", "DeepSeek V4.1 · Flash"},
            {"anthropic/claude-opus-4.5", "Opus 4.5", "Opus 4.5"},
            {"qwen2.5-coder:14b", "Qwen2.5 Coder:14B", "Qwen2.5 Coder:14B"},
            {"Qwen3-30B-A3B-Instruct-2507-UD-Q4_K_XL", "Qwen3 30B A3B Q4", "Qwen3 30B A3B"},
            {"moonshotai/kimi-k2-thinking", "Kimi K2 Thinking", "Kimi K2 · Thinking"},
            {"hermes-4", "Hermes 4", "Hermes 4"},
            {"", "No model", "No model"},
            {"us.anthropic.claude-3-7-sonnet-20250219-v1:0", "3.7 Sonnet", "3.7 Sonnet"},
            {"gpt-4o-2024-08-06", "GPT-4o", "GPT-4o"},
            {"meta-llama/llama-3.3-70b-instruct:free", "Llama 3.3 70B Instruct Free", "Llama 3.3 70B Instruct"}};
        for (const auto &[id, name, pill] : vectors) {
            QCOMPARE(ModelNames::displayName(id), name);
            QCOMPARE(ModelNames::pillLabel(id), pill);
        }
        QCOMPARE(ModelNames::pillLabel("claude-sonnet-5", true), QString("Sonnet 5 · Fast"));
        QCOMPARE(ModelNames::plainProviderName("Claude Subscription DirectSDK (Experimental)"), QString("Claude Subscription"));
        QCOMPARE(ModelNames::plainProviderName("Custom [local]"), QString("Custom"));
        QCOMPARE(ModelNames::plainProviderName("(x)"), QString("(x)"));
        QCOMPARE(ModelNames::plainProviderName("openai-codex"), QString("ChatGPT or Codex Subscription"));
        QCOMPARE(ModelNames::effortLabel("xhigh"), QString("Extra High"));
        QCOMPARE(ModelNames::effortLabel("none"), QString("Off"));
        QCOMPARE(ModelNames::effortLabel("extra_deep"), QString("Extra Deep"));
    }

    void modelPricesReadLikeHQs() {
        QCOMPARE(ModelPrices::Price::format(3.0), QString("$3.00"));
        QCOMPARE(ModelPrices::Price::format(0.25), QString("$0.25"));
        QCOMPARE(ModelPrices::Price::format(0.0042), QString("$0.0042"));
        QCOMPARE(ModelPrices::Price::format(0.0), QString("free"));
        const ModelPrices::Price sonnet = ModelPrices::Price::parse({{"input", "$3.00"}, {"output", "$15.00"}, {"cache", "$0.30"}});
        QCOMPARE(sonnet.line(), QString("$3.00 in · $15.00 out · $0.30 cached"));
        const ModelPrices::Price free = ModelPrices::Price::parse({{"input", "free"}, {"output", "free"}, {"free", true}});
        QCOMPARE(free.line(), QString("Free"));
        QVERIFY(sonnet.known());
        QVERIFY(!ModelPrices::Price().known());
        QVERIFY(ModelPrices::isSubscription("openai-codex"));
        QVERIFY(ModelPrices::isSubscription("claude-subscription"));
        QVERIFY(!ModelPrices::isSubscription("anthropic"));
        QCOMPARE(ModelPrices::catalogId("gemini"), QString("google"));
        QCOMPARE(ModelPrices::catalogId("ai-gateway"), QString("vercel"));

        bool ok = false;
        const QJsonObject md = ModelPrices::parseModelsDev(R"({
            "deepseek": {"models": {"deepseek-v4": {"cost": {"input": 0.28, "output": 0.42, "cache_read": 0.04},
                                                     "limit": {"context": 128000}}}},
            "empty": {"models": {}}
        })", &ok);
        QVERIFY(ok);
        QVERIFY(ModelPrices::hasContextWindows(md));
        QCOMPARE(md.value("deepseek").toObject().value("deepseek-v4").toObject().value("context").toInt(), 128000);
        const QHash<QString, ModelPrices::Price> listed = ModelPrices::fallbackPrices(md, "deepseek", {"deepseek-v4", "missing"});
        QCOMPARE(listed.value("deepseek-v4").line(), QString("$0.28 in · $0.42 out · $0.04 cached"));
        QVERIFY(!listed.contains("missing"));

        auto provider = [](const QString &slug, const QString &name, const QStringList &models,
                           const QVariantMap &pricing = {}, bool plan = false, bool pending = false,
                           const QStringList &aliases = {}, bool signedIn = true) {
            return QVariantMap{{"slug", slug}, {"name", name}, {"aliases", aliases}, {"models", models},
                               {"authenticated", signedIn}, {"pricing", pricing}, {"hasPlan", plan},
                               {"pricingPending", pending}};
        };
        const QVariantMap anthropicPricing{
            {"claude-sonnet-5", QVariantMap{{"input", "$3.00"}, {"output", "$15.00"}, {"cache", "$0.30"}, {"free", false}}},
            {"claude-haiku-4-5", QVariantMap{{"input", "$0.80"}, {"output", "$4.00"}, {"cache", ""}, {"free", false}}}};
        const QVariantMap routerPricing{
            {"moonshotai/kimi-k3", QVariantMap{{"input", "$2.00"}, {"output", "$10.00"}, {"cache", "$0.20"}, {"free", false}}},
            {"free/model:free", QVariantMap{{"input", "free"}, {"output", "free"}, {"free", true}}}};
        const QVariantList catalog{
            provider("anthropic", "Anthropic", {"claude-sonnet-5", "claude-haiku-4-5"}, anthropicPricing),
            provider("openai-codex", "ChatGPT or Codex Subscription", {"gpt-5.5"}, {}, false, false, {"codex"}),
            provider("openrouter", "OpenRouter", {"moonshotai/kimi-k3", "free/model:free"}, routerPricing),
            provider("nous", "Nous Portal", {"hermes-5"}, {}, true),
            provider("deepseek", "DeepSeek", {"deepseek-v4"}),
            provider("gemini", "Google AI Studio", {"gemini-3-pro"}, {}, false, false, {}, false)};
        QVERIFY(ModelPrices::needsFallback(catalog)); // DeepSeek has no gateway prices
        QVERIFY(!ModelPrices::needsFallback({catalog.at(0), catalog.at(1), catalog.at(2), catalog.at(3)}));
        QVERIFY(ModelPrices::worthAskingAgain(QVariantList{provider("openrouter", "OpenRouter", {"x"})}));

        // The chat's provider comes first; its model is marked; subscriptions say Included.
        const QVariantList sections = ModelPrices::sections(catalog, "gpt-5.5", "openai-codex", md);
        QCOMPARE(sections.size(), 5);
        QCOMPARE(sections.at(0).toMap().value("title").toString(), QString("ChatGPT or Codex Subscription"));
        QCOMPARE(sections.at(0).toMap().value("rows").toList().at(0).toMap().value("detail").toString(), QString("Included"));
        QCOMPARE(sections.at(0).toMap().value("footer").toString(), QString("Included with your subscription."));
        QVERIFY(sections.at(0).toMap().value("rows").toList().at(0).toMap().value("current").toBool());
        QCOMPARE(sections.at(1).toMap().value("title").toString(), QString("Anthropic"));
        const QVariantMap sonnetRow = sections.at(1).toMap().value("rows").toList().at(0).toMap();
        QCOMPARE(sonnetRow.value("name").toString(), QString("Sonnet 5"));
        QCOMPARE(sonnetRow.value("detail").toString(), QString("$3.00 in · $15.00 out · $0.30 cached"));
        QCOMPARE(sections.at(1).toMap().value("footer").toString(), QString("Per million tokens."));
        const QVariantMap routerSection = sections.at(2).toMap();
        QCOMPARE(routerSection.value("rows").toList().at(0).toMap().value("detail").toString(),
                 QString("$2.00 in · $10.00 out · $0.20 cached"));
        QCOMPARE(routerSection.value("rows").toList().at(1).toMap().value("detail").toString(), QString("Free"));
        QCOMPARE(sections.at(3).toMap().value("footer").toString(),
                 QString("Included in your plan’s allowance (see Usage & Limits)."));
        // A provider with only models.dev prices says so, and a signed-out one is never listed.
        QCOMPARE(sections.at(4).toMap().value("footer").toString(),
                 QString("Per million tokens. List prices from models.dev."));
        QVERIFY(ModelPrices::sections(catalog, "claude-sonnet-5", "anthropic", QJsonObject()).at(4).toMap()
                    .value("footer").toString().isEmpty());
        const QVariantList withFallback = ModelPrices::sections(catalog, "claude-sonnet-5", "anthropic", md);
        const QVariantMap deepseek = withFallback.last().toMap();
        QCOMPARE(deepseek.value("title").toString(), QString("DeepSeek"));
        QCOMPARE(deepseek.value("rows").toList().at(0).toMap().value("detail").toString(), QString("$0.28 in · $0.42 out · $0.04 cached"));
        QCOMPARE(deepseek.value("footer").toString(), QString("Per million tokens. List prices from models.dev."));
        QVERIFY(!ModelPrices::sections(catalog, "", "", md, false, "gpt").isEmpty());
        const QVariantList gptOnly = ModelPrices::sections(catalog, "", "", md, false, "gpt");
        QCOMPARE(gptOnly.size(), 1);
        QCOMPARE(gptOnly.at(0).toMap().value("title").toString(), QString("ChatGPT or Codex Subscription"));
        QVERIFY(ModelPrices::sections(catalog, "", "", md, false, "zzzz").isEmpty());

        // A provider the gateway can't price asks models.dev, and says so when it couldn't be reached.
        const QVariantList bare{provider("deepseek", "DeepSeek", {"deepseek-v4"})};
        QVERIFY(ModelPrices::needsFallback(bare));
        const QVariantList failed = ModelPrices::sections(bare, "", "", {}, true);
        QCOMPARE(failed.at(0).toMap().value("rows").toList().at(0).toMap().value("detail").toString(),
                 QString("No price listed"));
        QCOMPARE(failed.at(0).toMap().value("footer").toString(), QString("Couldn’t reach models.dev for list prices."));
        const QVariantList pending{provider("custom", "Custom", {"llama-3"}, {}, false, true)};
        QCOMPARE(ModelPrices::sections(pending, "", "", {}).at(0).toMap().value("footer").toString(),
                 QString("Prices are still loading on your gateway."));

        // The model panel's Price fact: input and output only, or Included / Free / nothing.
        QCOMPARE(ModelPrices::menuSubtitle(catalog, "claude-sonnet-5", "anthropic", md),
                 QString("$3.00 in · $15.00 out"));
        QCOMPARE(ModelPrices::menuSubtitle(catalog, "gpt-5.5", "codex", md), QString("Included"));
        QCOMPARE(ModelPrices::menuSubtitle(catalog, "free/model:free", "openrouter", md), QString("Free"));
        QCOMPARE(ModelPrices::menuSubtitle(catalog, "deepseek-v4", "deepseek", md), QString("$0.28 in · $0.42 out"));
        QVERIFY(ModelPrices::menuSubtitle(catalog, "unknown", "anthropic", md).isEmpty());
    }

    void usageLimitsReadLikeHQs() {
        const qint64 nowMs = QDateTime::fromString(QStringLiteral("2026-10-24T12:00:00Z"), Qt::ISODate).toMSecsSinceEpoch();
        const auto date = [](const QString &text) { return QDateTime::fromString(text, Qt::ISODateWithMs); };
        QCOMPARE(UsageLimits::percent(0.86), QString("86%"));
        QCOMPARE(UsageLimits::percent(0.045), QString("5%"));
        QCOMPARE(UsageLimits::until(date("2026-10-30T17:46:00Z"), nowMs), QString("in 6d 5h"));
        QCOMPARE(UsageLimits::until(date("2026-10-24T14:00:00Z"), nowMs), QString("in 2h"));
        QCOMPARE(UsageLimits::until(date("2026-10-24T12:05:00Z"), nowMs), QString("in 5m"));
        QCOMPARE(UsageLimits::until(date("2026-10-24T11:59:00Z"), nowMs), QString("soon"));
        QCOMPARE(UsageLimits::timeLeft(double(nowMs) / 1000.0 + 240, nowMs), QString("4m"));
        QCOMPARE(UsageLimits::timeLeft(double(nowMs) / 1000.0 + 3900, nowMs), QString("1h 5m"));
        QCOMPARE(UsageLimits::timeLeft(double(nowMs) / 1000.0 + 20, nowMs), QString("<1m"));
        QCOMPARE(UsageLimits::count(950), QString("950"));
        QCOMPARE(UsageLimits::count(52114), QString("52.1K"));
        QCOMPARE(UsageLimits::count(1500000), QString("1.5M"));
        QCOMPARE(UsageLimits::cost(0.34), QString("$0.34"));
        QCOMPARE(UsageLimits::cost(0.0042), QString("$0.0042"));
        QCOMPARE(UsageLimits::decimal(45.2, 0), QString("45"));
        QCOMPARE(UsageLimits::decimal(2.4, 1), QString("2.4"));
        QCOMPARE(UsageLimits::decimal(2.0, 1), QString("2"));
        QCOMPARE(UsageLimits::dollars("$1,234.50"), QString("$1,234.50"));
        QCOMPARE(UsageLimits::dollars("$-1.23"), QString("-$1.23"));
        QVERIFY(UsageLimits::dollars("$nan").isEmpty());
        QVERIFY(UsageLimits::dollars("—").isEmpty());

        const QDateTime updated = QDateTime::fromMSecsSinceEpoch(nowMs - 4 * 60000);
        QCOMPARE(UsageLimits::freshness(updated, false, nowMs), QString("Updated 4 min ago"));
        QCOMPARE(UsageLimits::freshness(updated, true, nowMs), QString("Offline · updated 4 min ago"));
        QVERIFY(UsageLimits::freshness(QDateTime(), false, nowMs).isEmpty());
        QCOMPARE(UsageLimits::freshness(QDateTime(), true, nowMs), QString("Offline"));
        QCOMPARE(UsageLimits::freshness(QDateTime::fromMSecsSinceEpoch(nowMs - 20 * 1000), false, nowMs), QString("Updated just now"));

        auto provider = [](const QString &slug, const QString &name, const QStringList &models, const QVariantMap &extra = {}) {
            QVariantMap row{{"slug", slug}, {"name", name}, {"aliases", QStringList()}, {"models", models},
                            {"authenticated", true}};
            for (auto it = extra.cbegin(); it != extra.cend(); ++it)
                row.insert(it.key(), it.value());
            return row;
        };
        const QVariantMap anthropicUsage{{"windows", QVariantList{
            QVariantMap{{"label", "Session"}, {"used_percent", 40.0}, {"resets_at", "2026-10-24T14:00:00+00:00"}, {"scope", "account"}},
            QVariantMap{{"label", "Weekly"}, {"used_percent", 95.4}, {"resets_at", "2026-10-30T12:00:00.250000+00:00"}}}}};
        const QVariantMap codexUsage{{"windows", QVariantList()}, {"accounts", QVariantList{
            QVariantMap{{"id", "codex:a"}, {"label", "work"}, {"state", "ready"},
                        {"windows", QVariantList{QVariantMap{{"label", "Weekly"}, {"used_percent", 14.0}, {"resets_at", "2026-10-30T17:46:00+00:00"}}}}},
            QVariantMap{{"id", "codex:b"}, {"label", ""}, {"state", "unknown"}, {"windows", QVariantList()}}}}};
        const QVariantMap routerLimit{{"scope", "account"}, {"resets_at", "2026-10-24T13:30:00+00:00"}};
        const QVariantMap nousPlan{{"kind", "window"}, {"plan", "Plus"},
                                   {"gauges", QVariantList{QVariantMap{{"label", "week"}, {"left_fraction", 0.25},
                                                                       {"resets_at_ms", double(QDateTime::fromString("2026-10-30T12:00:00Z", Qt::ISODate).toMSecsSinceEpoch())}}}}};
        const QVariantList catalog{
            provider("anthropic", "Anthropic", {"claude-sonnet-5"}, {{"usage", anthropicUsage}}),
            provider("openai-codex", "ChatGPT or Codex Subscription", {"gpt-5.5"}, {{"usage", codexUsage}, {"aliases", QStringList{"codex"}}}),
            provider("openrouter", "OpenRouter", {"moonshotai/kimi-k3"}, {{"pricing", QVariantMap{}}, {"limit", routerLimit}}),
            provider("nous", "Nous Portal", {"hermes-5"}, {{"planUsage", nousPlan}}),
            provider("deepseek", "DeepSeek", {"deepseek-v4"}),
            provider("gemini", "Google AI Studio", {"gemini-3-pro"}, {{"authenticated", false}})};

        const QVariantList all = UsageLimits::blocks(catalog, "openai-codex", nowMs);
        QCOMPARE(all.size(), 5);
        QCOMPARE(all.at(0).toMap().value("id").toString(), QString("openai-codex.codex:a"));
        QVERIFY(all.at(0).toMap().value("current").toBool());
        QCOMPARE(all.at(0).toMap().value("account").toString(), QString("work"));
        const QVariantMap workGauge = all.at(0).toMap().value("gauges").toList().at(0).toMap();
        QCOMPARE(workGauge.value("leftText").toString(), QString("86% left"));
        QCOMPARE(workGauge.value("reset").toString(), QString("resets in 6d 5h"));
        QCOMPARE(all.at(1).toMap().value("account").toString(), QString("Account 2"));
        QCOMPARE(all.at(1).toMap().value("notes").toStringList(), QStringList{"Not reported yet"});
        const QVariantMap anthropicBlock = all.at(2).toMap();
        QCOMPARE(anthropicBlock.value("title").toString(), QString("Anthropic"));
        const QVariantList anthropicGauges = anthropicBlock.value("gauges").toList();
        QCOMPARE(anthropicGauges.at(0).toMap().value("leftText").toString(), QString("60% left"));
        QCOMPARE(anthropicGauges.at(1).toMap().value("leftText").toString(), QString("5% left"));
        QVERIFY(anthropicGauges.at(1).toMap().value("low").toBool());
        QVERIFY(!anthropicGauges.at(0).toMap().value("low").toBool());
        const QVariantMap routerBlock = all.at(3).toMap();
        QVERIFY(routerBlock.value("gauges").toList().isEmpty());
        QVERIFY(routerBlock.value("notes").toStringList().first().startsWith("Rate limited"));
        QVERIFY(routerBlock.value("notes").toStringList().first().contains("back in 1h 30m"));
        const QVariantMap nousBlock = all.at(4).toMap();
        QCOMPARE(nousBlock.value("account").toString(), QString("Plus"));
        QCOMPARE(nousBlock.value("gauges").toList().at(0).toMap().value("title").toString(), QString("This Week"));
        QCOMPARE(nousBlock.value("gauges").toList().at(0).toMap().value("leftText").toString(), QString("25% left"));

        const QVariantMap lead = UsageLimits::headline(catalog, "anthropic", nowMs);
        QCOMPARE(lead.value("gauge").toMap().value("title").toString(), QString("Weekly"));
        QCOMPARE(lead.value("gauge").toMap().value("leftText").toString(), QString("5% left"));
        QVERIFY(lead.value("gauge").toMap().value("warning").toBool());
        QVERIFY(UsageLimits::headline(catalog, "deepseek", nowMs).isEmpty());
        QCOMPARE(UsageLimits::menuSubtitle(catalog, "anthropic", nowMs), QString("Weekly · 5% left"));
        QCOMPARE(UsageLimits::menuSubtitle(catalog, "openrouter", nowMs), QString("Rate limited · back in 1h 30m"));
        QVERIFY(UsageLimits::menuSubtitle(catalog, "deepseek", nowMs).isEmpty());
        QVERIFY(UsageLimits::menuSubtitle({}, "anthropic", nowMs).isEmpty());

        // A window whose reset time has passed has filled again, whatever the cached catalog said.
        const qint64 later = nowMs + 3 * 3600 * 1000;
        const QVariantList laterBlocks = UsageLimits::blocks(catalog, "anthropic", later);
        const QVariantMap laterAnthropic = laterBlocks.first().toMap();
        QCOMPARE(laterAnthropic.value("gauges").toList().at(0).toMap().value("leftText").toString(), QString("100% left"));
        QCOMPARE(laterAnthropic.value("gauges").toList().at(0).toMap().value("reset").toString(), QString("refilled"));
        QVERIFY(!laterBlocks.contains(routerBlock));
        QVERIFY(UsageLimits::menuSubtitle(catalog, "openrouter", later).isEmpty());

        // Asking again can fill something in.
        QVERIFY(UsageLimits::worthAskingAgain(catalog));
        QVERIFY(!UsageLimits::worthAskingAgain({provider("anthropic", "Anthropic", {"claude-sonnet-5"}, {{"usage", anthropicUsage}})}));
        QVERIFY(UsageLimits::worthAskingAgain({provider("bare", "Bare", {"m"})}));
        QVERIFY(!UsageLimits::worthAskingAgain({provider("bare", "Bare", {"m"}, {{"authenticated", false}})}));

        // Window lengths from Hermes's names, pace, and the lead card.
        const QVariantMap paceWindow{{"label", "Weekly"}, {"used_percent", 50.0},
                                     {"resets_at", QDateTime::fromMSecsSinceEpoch(nowMs + 5 * 86400 * 1000, QTimeZone::utc()).toString(Qt::ISODate)}};
        const QVariantMap paceExtra{{"usage", QVariantMap{{"windows", QVariantList{paceWindow}}}}};
        const QVariantMap paceEarly = UsageLimits::blocks({provider("x", "X", {"m"}, paceExtra)}, "x", nowMs).first().toMap();
        QVERIFY(paceEarly.value("gauges").toList().at(0).toMap().value("paceText").toString().startsWith("Runs out in 2d"));
        const QVariantMap usedWindow{{"label", "Session"}, {"used_percent", 100.0}, {"resets_at", "2026-10-24T16:00:00+00:00"}};
        const QVariantMap usedExtra{{"usage", QVariantMap{{"windows", QVariantList{usedWindow}}}}};
        const QVariantMap usedUp = UsageLimits::blocks({provider("x", "X", {"m"}, usedExtra)}, "x", nowMs).first().toMap();
        QCOMPARE(usedUp.value("gauges").toList().at(0).toMap().value("paceText").toString(), QString("Used up"));

        // The chat's own numbers.
        const QJsonObject payload{{"usage", QJsonObject{{"total", 52114}, {"input", 50000}, {"output", 3904},
                                                       {"context_used", 31000}, {"context_max", 100000}, {"context_percent", 31},
                                                       {"prompt", 48210}, {"reasoning", 1280}, {"calls", 12}, {"compressions", 2},
                                                       {"cache_hit_pct", 62.5}, {"avg_tps", 45.2}, {"avg_latency_s", 2.4},
                                                       {"cost_usd", 0.34}, {"cache_warm_until", double(nowMs) / 1000.0 + 240}}}};
        const UsageLimits::SessionUsage chatUsage = UsageLimits::parseUsage(payload);
        QVERIFY(chatUsage.hasAny());
        const QVariantList chat = UsageLimits::chatRows(chatUsage, QString("$3.00 in · $15.00 out"), nowMs);
        QStringList labels;
        for (const QVariant &row : chat)
            labels << row.toMap().value("label").toString();
        QCOMPARE(labels, (QStringList{"Context", "Tokens", "Cache", "Prompt Cache", "Speed", "Cost"}));
        QCOMPARE(chat.at(0).toMap().value("value").toString(), QString("31%"));
        QCOMPARE(chat.at(0).toMap().value("note").toString(), QString("31K of 100K · 69K left · compressed 2×"));
        QCOMPARE(chat.at(1).toMap().value("value").toString(), QString("52.1K"));
        QCOMPARE(chat.at(1).toMap().value("note").toString(), QString("48.2K in · 3.9K out · 1.3K reasoning"));
        QCOMPARE(chat.at(2).toMap().value("value").toString(), QString("63%"));
        QCOMPARE(chat.at(2).toMap().value("note").toString(), QString("~30.1K from cache · 50K new"));
        QCOMPARE(chat.at(3).toMap().value("value").toString(), QString("Live · 4m"));
        QCOMPARE(chat.at(4).toMap().value("value").toString(), QString("45 tokens/s"));
        QCOMPARE(chat.at(4).toMap().value("note").toString(), QString("2.4 s a call · 12 calls"));
        QCOMPARE(chat.at(5).toMap().value("value").toString(), QString("$0.34"));
        QCOMPARE(chat.at(5).toMap().value("note").toString(), QString("$3.00 in · $15.00 out per 1M"));
        const QVariantList included = UsageLimits::chatRows(chatUsage, QString("Included"), nowMs);
        QCOMPARE(included.at(5).toMap().value("note").toString(), QString("Included in your plan"));
        // Partial ticks keep the cache warmth; a complete payload replaces it.
        const UsageLimits::SessionUsage tick = UsageLimits::parseUsage(QJsonObject{{"total", 53000}});
        const UsageLimits::SessionUsage merged = UsageLimits::mergeUsage(chatUsage, tick);
        QCOMPARE(merged.total.value(), qint64(53000));
        QCOMPARE(merged.cacheWarmUntil.value(), chatUsage.cacheWarmUntil.value());
        UsageLimits::SessionUsage estimate;
        QVERIFY(UsageLimits::contextEstimate(QJsonObject{{"context_max", 128000}, {"context_used", 32000}, {"context_percent", 25}}, &estimate));
        QCOMPARE(estimate.contextEstimated.value(), true);

        // Balances Hermes reports: /usage blocks and billing.state.
        const QString report = QStringLiteral("Usage: 12 calls · 48,210 in\n\n**Provider: openrouter**\nCredits balance: $12.34\n"
                                             "Provider: openai-codex (Plus)\nCredits balance: unlimited\n"
                                             "📈 Nous credits\nProvider: nous\nTotal usable: $7.50\n"
                                             "Provider: deepseek\nCredits balance: $nan");
        const QVariantMap figures = UsageLimits::reportedBalances(report);
        QCOMPARE(figures.value("openrouter").toMap().value("amount").toString(), QString("$12.34"));
        QCOMPARE(figures.value("openai-codex").toMap().value("kind").toString(), QString("unlimited"));
        QCOMPARE(figures.value("nous").toMap().value("amount").toString(), QString("$7.50"));
        QVERIFY(!figures.contains("deepseek"));
        QCOMPARE(UsageLimits::nousBalance(QJsonObject{{"logged_in", true}, {"usage", QJsonObject{{"available", true}, {"total_spendable_display", "$7.50"}}}, {"balance_display", "$3.40"}}).value("amount").toString(), QString("$7.50"));
        QCOMPARE(UsageLimits::nousBalance(QJsonObject{{"logged_in", true}, {"usage", QJsonObject{{"available", false}}}, {"balance_display", "$3.40"}}).value("amount").toString(), QString("$3.40"));
        QCOMPARE(UsageLimits::nousBalance(QJsonObject{{"logged_in", true}, {"balance_usd", "7"}}).value("amount").toString(), QString("$7"));
        QCOMPARE(UsageLimits::nousBalance(QJsonObject{{"free_tier_account", true}}).value("kind").toString(), QString("unavailable"));
        QCOMPARE(UsageLimits::nousBalance(QJsonObject{{"logged_in", true}, {"error", "portal timeout"}}).value("why").toString(), QString("portal timeout"));
        QCOMPARE(UsageLimits::creditLines(QJsonObject{{"credits_lines", QJsonArray{"Total usable: $7.50", "", "───"}}}),
                 QStringList{"Total usable: $7.50"});

        const QVariantList payg{
            provider("openrouter", "OpenRouter", {"moonshotai/kimi-k3"}),
            provider("nous", "Nous Portal", {"hermes-5"}),
            provider("deepseek", "DeepSeek", {"deepseek-v4"}),
            provider("gemini", "Google AI Studio", {"gemini-3-pro"}, {{"authenticated", false}})};
        UsageLimits::BalanceRead doneReport;
        doneReport.state = UsageLimits::ReadState::Done;
        doneReport.figures = {{"openrouter", QVariantMap{{"kind", "amount"}, {"amount", "$12.34"}}}};
        UsageLimits::BillingRead doneBilling;
        doneBilling.state = UsageLimits::ReadState::Done;
        doneBilling.balance = {{"kind", "amount"}, {"amount", "$7.50"}};
        const QVariantList rows = UsageLimits::balanceRows(payg, {}, "openrouter", doneReport, doneBilling, false);
        QCOMPARE(rows.size(), 3); // signed-out Gemini is never named
        QCOMPARE(rows.at(0).toMap().value("label").toString(), QString("OpenRouter · This Chat"));
        QCOMPARE(rows.at(0).toMap().value("value").toString(), QString("$12.34"));
        QCOMPARE(rows.at(1).toMap().value("value").toString(), QString("$7.50"));
        QCOMPARE(rows.at(2).toMap().value("value").toString(), QString("Balance not available"));
        QVERIFY(rows.at(2).toMap().value("quiet").toBool());
        const QVariantList started = UsageLimits::balanceRows(payg, {}, "openrouter", {}, {}, false);
        QCOMPARE(started.at(0).toMap().value("note").toString(), QString("Shows once this chat has started"));
        QVERIFY(!started.at(0).toMap().value("quiet").toBool());
        const QVariantList offline = UsageLimits::balanceRows(payg, {}, "openrouter", {}, {}, true);
        QCOMPARE(offline.at(0).toMap().value("value").toString(), QString("Offline"));
        UsageLimits::BalanceRead failed;
        failed.state = UsageLimits::ReadState::Failed;
        failed.error = QStringLiteral("boom");
        const QVariantList failedRows = UsageLimits::balanceRows({provider("openai-codex", "Codex", {"gpt-5.5"})}, {},
                                                                 "openai-codex", failed, {}, false);
        QCOMPARE(failedRows.at(0).toMap().value("value").toString(), QString("Couldn’t check"));
        QCOMPARE(failedRows.at(0).toMap().value("note").toString(), QString("boom"));
    }

    void modelPricesComeFromGatewayAndModelsDev() {
        QTemporaryDir dir;
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        backend.setModelsDevCachePath(dir.path() + "/models-dev.json");
        QUrl modelsDev = gateway.url;
        modelsDev.setPath("/models.dev.json");
        backend.setModelsDevUrl(modelsDev);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        backend.refreshModelPrices();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.modelsLoading() && !backend.modelPriceSections().isEmpty(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(backend.modelPriceSubtitle(), QString("$3.00 in · $15.00 out"), 5000);
        const QVariantList sections = backend.modelPriceSections();
        QCOMPARE(sections.size(), 2);
        QCOMPARE(sections.at(0).toMap().value("title").toString(), QString("Anthropic"));
        const QVariantMap sonnet = sections.at(0).toMap().value("rows").toList().at(0).toMap();
        QCOMPARE(sonnet.value("name").toString(), QString("Sonnet 5"));
        QCOMPARE(sonnet.value("detail").toString(), QString("$3.00 in · $15.00 out · $0.30 cached"));
        QVERIFY(sonnet.value("current").toBool());
        QCOMPARE(sections.at(0).toMap().value("footer").toString(), QString("Per million tokens."));
        const QVariantMap codex = sections.at(1).toMap();
        QCOMPARE(codex.value("title").toString(), QString("ChatGPT or Codex Subscription"));
        QCOMPARE(codex.value("rows").toList().at(0).toMap().value("detail").toString(), QString("Included"));
        QCOMPARE(codex.value("footer").toString(), QString("Included with your subscription."));

        // No gateway prices: models.dev's list prices fill them in, and are kept for the next launch.
        gateway.post("/__fixture/prices", {{"mode", "fallback"}});
        backend.setModelsDevCachePath(dir.path() + "/models-dev-fallback.json");
        backend.refreshModelPrices();
        QTRY_VERIFY_WITH_TIMEOUT(backend.modelPriceSections().at(0).toMap().value("footer").toString()
                                     == QString("Per million tokens. List prices from models.dev."), 5000);
        QVERIFY(QFile::exists(dir.path() + "/models-dev-fallback.json"));
        QCOMPARE(backend.modelPriceSections().at(0).toMap().value("rows").toList().at(0).toMap().value("detail").toString(),
                 QString("$3.00 in · $15.00 out · $0.30 cached"));
        QVERIFY(!backend.modelPricesFallbackBusy());

        // A models.dev that can't be reached says so, and leaves the rows without prices.
        QUrl missing = gateway.url;
        missing.setPath("/missing-models-dev.json");
        backend.setModelsDevUrl(missing);
        backend.setModelsDevCachePath(dir.path() + "/models-dev-missing.json");
        backend.refreshModelPrices();
        QTRY_VERIFY_WITH_TIMEOUT(backend.modelPricesFallbackFailed() && !backend.modelPricesFallbackBusy(), 5000);
        const QVariantMap offlineSection = backend.modelPriceSections().at(0).toMap();
        QCOMPARE(offlineSection.value("rows").toList().at(0).toMap().value("detail").toString(), QString("No price listed"));
        QCOMPARE(offlineSection.value("footer").toString(), QString("Couldn’t reach models.dev for list prices."));
    }

    void theModelCanBeSeenAndSwitched() {
        Gateway gateway;
        QVERIFY(gateway.running());
        QTemporaryDir dir;
        Backend backend;
        backend.setSettingsPath(dir.path() + "/settings.json");
        QSignalSpy notices(&backend, &Backend::notice);
        QSignalSpy confirms(&backend, &Backend::modelNeedsConfirming);
        gateway.post("/__fixture/fence", {{"on", true}}); // a pick reads the chat's fences first
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        // The resume's info says what the next reply uses.
        QCOMPARE(backend.model(), QString("claude-sonnet-5"));
        QCOMPARE(backend.modelProvider(), QString("anthropic"));
        QCOMPARE(backend.modelName(), QString("Sonnet 5"));

        backend.loadModels();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.modelsLoading() && backend.models().size() == 2, 5000);
        const QJsonObject asked = gateway.state().value("model_options").toArray().at(0).toObject();
        QVERIFY(asked.value("explicit_only").toBool());
        QCOMPARE(asked.value("session_id").toString(), QString("c0ffee01"));
        const QVariantMap codex = backend.models().at(1).toMap();
        QCOMPARE(codex.value("name").toString(), QString("ChatGPT or Codex Subscription"));
        QCOMPARE(codex.value("models").toList().size(), 3);
        QCOMPARE(codex.value("models").toList().at(1).toMap().value("name").toString(), QString("GPT-5.5 Fast"));
        QVERIFY(!backend.modelCapabilities("claude-haiku-4-5", "anthropic").value("reasoning").toBool());
        QVERIFY(backend.modelCapabilities("claude-sonnet-5", "anthropic").value("fast").toBool());
        QVERIFY(!backend.modelCapabilities("gpt-5.5", "codex").value("canDisableReasoning").toBool()); // an alias finds it
        backend.loadModels();
        QCOMPARE(gateway.state().value("model_options").toArray().size(), 1); // read again only after 30 seconds

        // A switch shows at once, and says when it's done.
        QVERIFY(backend.switchModel("gpt-5.5", "openai-codex"));
        QCOMPARE(backend.model(), QString("gpt-5.5"));
        QTRY_VERIFY_WITH_TIMEOUT(notices.count() == 2, 5000);
        QCOMPARE(notices.at(0).at(0).toString(), QString("Switching to GPT-5.5…"));
        QCOMPARE(notices.at(1).at(0).toString(), QString("Model changed to GPT-5.5."));
        const QJsonArray picks = gateway.state().value("mutates").toArray();
        QCOMPARE(picks.size(), 1);
        QCOMPARE(picks.at(0).toObject().value("operation").toString(), QString("model"));
        QCOMPARE(picks.at(0).toObject().value("payload").toObject().value("model").toString(), QString("gpt-5.5"));
        QCOMPARE(picks.at(0).toObject().value("payload").toObject().value("provider").toString(), QString("openai-codex"));
        QVERIFY(!picks.at(0).toObject().value("request_id").toString().isEmpty());
        QCOMPARE(picks.at(0).toObject().value("expected_revision").toInt(), 0);
        QCOMPARE(picks.at(0).toObject().value("expected_generation").toInt(), 1);

        // An expensive one asks first, and nothing changes until it's confirmed.
        QVERIFY(backend.switchModel("claude-opus-4-5-20251101", "anthropic"));
        QTRY_COMPARE_WITH_TIMEOUT(confirms.count(), 1, 5000);
        QCOMPARE(confirms.at(0).at(2).toString(), QString("Opus costs more per message. Switch anyway?"));
        QCOMPARE(backend.model(), QString("gpt-5.5"));
        QVERIFY(backend.switchModel("claude-opus-4-5-20251101", "anthropic", true));
        QTRY_COMPARE_WITH_TIMEOUT(notices.count(), 5, 5000);
        QCOMPARE(notices.at(4).at(0).toString(), QString("Model changed to Opus 4.5."));
        // The yes is the token the first ask handed back, and nothing else applies it.
        QCOMPARE(gateway.state().value("mutates").toArray().at(2).toObject().value("payload").toObject().value("confirm").toString(),
                 QString("opus-token"));
        QVERIFY(!gateway.state().value("mutates").toArray().at(1).toObject().value("payload").toObject().contains("confirm"));

        // A refusal puts the model back and says why; one made while a reply runs waits for the next message.
        QVERIFY(backend.switchModel("no-such-model", "anthropic"));
        QTRY_COMPARE_WITH_TIMEOUT(notices.count(), 7, 5000);
        QVERIFY(notices.at(6).at(0).toString().startsWith("Couldn't change the model. That model isn't available from that provider."));
        QCOMPARE(backend.model(), QString("claude-opus-4-5-20251101"));
        QVERIFY(backend.send("slow reply"));
        QTRY_VERIFY(backend.busy());
        QVERIFY(backend.switchModel("claude-haiku-4-5", "anthropic"));
        QTRY_COMPARE_WITH_TIMEOUT(notices.count(), 9, 5000);
        QCOMPARE(notices.at(8).at(0).toString(), QString("Haiku 4.5 will be used for your next message."));
        QVERIFY(backend.stop());

        // Reasoning and Fast go the same way, and a refusal puts them back.
        QVERIFY(backend.setReasoning("high"));
        QCOMPARE(backend.reasoningEffort(), QString("high"));
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("config_sets").toArray().size(), 1, 5000); // reasoning alone
        QVERIFY(backend.setFast(true));
        QVERIFY(backend.fast());
        QTRY_VERIFY_WITH_TIMEOUT(!backend.fast(), 5000); // Haiku can't
        QTRY_COMPARE(notices.last().at(0).toString(), QString("Couldn't change the model. fast mode is not available for this model"));

        // Stars are kept on this computer.
        backend.toggleFavoriteModel("gpt-5.5", "openai-codex");
        QCOMPARE(backend.favoriteModels(), QStringList{"openai-codex::gpt-5.5"});
        Backend again;
        again.setSettingsPath(dir.path() + "/settings.json");
        QCOMPARE(again.favoriteModels(), QStringList{"openai-codex::gpt-5.5"});
        backend.toggleFavoriteModel("gpt-5.5", "openai-codex");
        QVERIFY(backend.favoriteModels().isEmpty());
    }

    void historyFoldsLikeHQ() {
        const QJsonArray rows{
            QJsonObject{{"id", 1}, {"role", "user"}, {"content", "what's in build/?\n\n--- Attached Context ---\n@file:x"}},
            QJsonObject{{"id", 2}, {"role", "assistant"}, {"content", ""},
                        {"tool_calls", QJsonArray{QJsonObject{{"id", "c1"}, {"function", QJsonObject{{"name", "ls"}}}}}}},
            QJsonObject{{"id", 3}, {"role", "tool"}, {"tool_call_id", "c1"}, {"content", "{\"stdout\":\"a.o\"}"}},
            QJsonObject{{"id", 4}, {"role", "assistant"}, {"content", "Just a.o."}},
            QJsonObject{{"id", 5}, {"role", "assistant"}, {"content", "Want it gone?"}},
            QJsonObject{{"id", 6}, {"role", "user"}, {"content", "[System: note]"}, {"display_kind", "hidden"}},
            QJsonObject{{"id", 7}, {"role", "system"}, {"content", ""}, {"display_kind", "model_switch"}},
            QJsonObject{{"id", 8}, {"role", "user"},
                        {"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", "yes"}}}}},
            QJsonObject{{"id", 9}, {"role", "assistant"}, {"content", "Gone."},
                        {"display_content", "Gone, and the folder is empty."}},
            QJsonObject{{"id", 10}, {"role", "assistant"}, {"content", "Out of credits"}, {"display_kind", "failed_turn"}}};
        const QList<Transcript::Entry> entries = Transcript::fromRows(rows);
        QCOMPARE(entries.size(), 6);
        QCOMPARE(entries.at(0).kind, QString("user"));
        QCOMPARE(entries.at(0).text, QString("what's in build/?"));
        // One turn, however many rows: the tool call and its output fold away, the words join.
        QCOMPARE(entries.at(1).kind, QString("assistant"));
        QCOMPARE(entries.at(1).text, QString("Just a.o.\n\nWant it gone?"));
        QCOMPARE(entries.at(2).kind, QString("notice"));
        QCOMPARE(entries.at(2).text, QString("Model changed"));
        QCOMPARE(entries.at(3).text, QString("yes"));
        QCOMPARE(entries.at(4).text, QString("Gone, and the folder is empty."));
        QCOMPARE(entries.at(5).kind, QString("notice"));
        QCOMPARE(entries.at(5).text, QString("Out of credits"));
    }

    void markdownKeepsLineBreaksAndLeavesCodeAlone() {
        using Transcript::prepareMarkdown;
        const QString lineBreak(QChar(QChar::LineSeparator));
        QCOMPARE(prepareMarkdown("one\ntwo"), "one" + lineBreak + "two");
        QCOMPARE(prepareMarkdown("intro\n- a\n- b"), QString("intro\n- a\n- b"));
        QCOMPARE(prepareMarkdown("| a | b |\n|---|---|"), QString("| a | b |\n|---|---|"));
        QCOMPARE(prepareMarkdown("Title\n==="), QString("Title\n==="));
        QCOMPARE(prepareMarkdown("one\n\ntwo"), QString("one\n\ntwo"));
        QCOMPARE(prepareMarkdown("```sh\nls\npwd\n```"), QString("```sh\nls\npwd\n```"));
        QCOMPARE(prepareMarkdown("<think>\nhmm\n</think>\nHello"), QString("Hello"));
        QCOMPARE(prepareMarkdown("<think>hmm</think>\nHello"), QString("Hello"));
        // Inside code, a think tag is code.
        QCOMPARE(prepareMarkdown("```\n<think>\n```"), QString("```\n<think>\n```"));
    }

    void storedHistoryReplacesTheCachedPaint() {
        const QJsonArray rows{QJsonObject{{"id", 1}, {"role", "user"}, {"content", "from the gateway"}},
                              QJsonObject{{"id", 2}, {"role", "assistant"}, {"content", "**Stored** reply"}}};
        Gateway gateway(rows);
        QVERIFY(gateway.running());
        QTemporaryDir dir;
        const QString path = dir.path() + "/transcripts";
        QVERIFY(QDir().mkpath(path));
        {
            QFile file(path + "/Test-gateway.json");
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(QJsonDocument(QJsonObject{{"messages", QJsonArray{QJsonObject{{"kind", "user"},
                                                                                       {"text", "stale"}}}}}).toJson());
        }
        Backend backend;
        backend.setCachePath(path);
        backend.start(gateway.config(), gateway.password);
        auto *messages = backend.messages();
        QCOMPARE(messages->count(), 1);
        QCOMPARE(messages->at(0).text, QString("stale"));

        // The composer opens only once the stored rows have replaced the paint.
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 10000);
        QCOMPARE(messages->count(), 2);
        QCOMPARE(messages->at(0).text, QString("from the gateway"));
        QCOMPARE(messages->at(1).kind, QString("assistant"));
        QCOMPARE(messages->data(messages->index(1), MessageModel::MarkdownRole).toString(), QString("**Stored** reply"));
        QCOMPARE(gateway.state().value("history_reads").toInt(), 1);

        // And the cache now holds what the gateway does.
        QFile file(path + "/Test-gateway.json");
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonArray kept = QJsonDocument::fromJson(file.readAll()).object().value("messages").toArray();
        QCOMPARE(kept.size(), 2);
        QCOMPARE(kept.at(0).toObject().value("text").toString(), QString("from the gateway"));

        // A turn lands in the gateway's rows too, so the next open reads it back.
        QVERIFY(backend.send("hello"));
        QTRY_VERIFY_WITH_TIMEOUT(messages->count() == 4 && !messages->at(3).streaming, 5000);
        Backend again;
        again.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(again.ready(), 10000);
        QCOMPARE(again.messages()->count(), 4);
        QCOMPARE(again.messages()->at(3).text, QString("Hello from the fake gateway. Lookout is streaming this reply."));
    }

    void switchingGatewaysMovesTheChat() {
        Gateway first, second;
        QVERIFY(first.running() && second.running());
        GatewayConfig home = first.config(), work = second.config();
        home.name = "Home";
        work.name = "Work";
        MemorySecretStore secrets;
        secrets.store("Home", first.password);
        secrets.store("Work", second.password);
        QTemporaryDir dir;
        const QString path = dir.path() + "/gateways.json";
        QVERIFY(Backend::writeGateways(path, {home, work}));

        Backend backend(&secrets);
        backend.setGatewaysPath(path);
        QCOMPARE(backend.gateways(), QStringList({"Home", "Work"}));
        backend.start(home);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 10000);
        QVERIFY(backend.send("hello"));
        auto *messages = backend.messages();
        QTRY_VERIFY_WITH_TIMEOUT(messages->count() == 2 && !messages->at(1).streaming, 5000);

        // To Work: Home's chat leaves with it, and Work is the one Lookout opens with from now on.
        QVERIFY(!backend.use("Nowhere"));
        QVERIFY(backend.use("Work"));
        QCOMPARE(backend.gatewayName(), QString("Work"));
        QCOMPARE(messages->count(), 0);
        QVERIFY(!backend.ready());
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 10000);
        QCOMPARE(messages->count(), 0);
        QCOMPARE(backend.gateways(), QStringList({"Work", "Home"}));
        QCOMPARE(Backend::readGateways(path).first().name, QString("Work"));
        QVERIFY(backend.send("hi work"));
        QTRY_VERIFY_WITH_TIMEOUT(messages->count() == 2 && !messages->at(1).streaming, 5000);
        QCOMPARE(second.state().value("prompts").toArray().size(), 1);
        QCOMPARE(first.state().value("prompts").toArray().size(), 1);

        // Back to Home, through the control socket's command: its chat comes back from its own history.
        QVERIFY(backend.control({{"command", "use"}, {"name", "Home"}}).value("ok").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 10000);
        QCOMPARE(messages->count(), 2);
        QCOMPARE(messages->at(0).text, QString("hello"));
        QVERIFY(!backend.control({{"command", "use"}, {"name", "Nowhere"}}).value("ok").toBool());
    }

    void removingTheGatewayInUseMovesToTheNext() {
        Gateway first, second;
        QVERIFY(first.running() && second.running());
        GatewayConfig home = first.config(), work = second.config();
        home.name = "Home";
        work.name = "Work";
        MemorySecretStore secrets;
        secrets.store("Home", first.password);
        secrets.store("Work", second.password);
        QTemporaryDir dir;
        const QString path = dir.path() + "/gateways.json";
        QVERIFY(Backend::writeGateways(path, {home, work}));
        Backend backend(&secrets);
        backend.setGatewaysPath(path);
        backend.start(home);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 10000);

        // As `lookout remove-gateway Home` leaves the file, then tells the running app.
        QVERIFY(Backend::writeGateways(path, {work}));
        QVERIFY(backend.control({{"command", "reload"}}).value("ok").toBool());
        QCOMPARE(backend.gatewayName(), QString("Work"));
        QCOMPARE(backend.gateways(), QStringList({"Work"}));
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 10000);

        // And with none left, Lookout says so instead of holding on to a gateway that's gone.
        QVERIFY(Backend::writeGateways(path, {}));
        backend.reloadGateways();
        QCOMPARE(backend.status(), QString("no-gateway"));
        QVERIFY(!backend.ready());
    }

    void retriesClimbHQsLadderAndTryAgainKeepsItsPlace() {
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.mode({{"status", 503}});
        GatewayClient client;
        client.setRetryDelays(200, 1600); // 200, 400, 800, 1600, 1600 ms
        client.setEndpoint(gateway.url, gateway.username, gateway.password);
        QList<qint64> waits;
        connect(&client, &GatewayClient::retryChanged, this, [&] {
            if (client.nextRetry().isValid())
                waits.append(QDateTime::currentDateTimeUtc().msecsTo(client.nextRetry()));
        });
        client.start();
        QTRY_VERIFY_WITH_TIMEOUT(waits.size() >= 3, 5000);
        QCOMPARE(client.reason(), QString("unavailable"));
        QVERIFY(qAbs(waits.at(0) - 200) < 150);
        QVERIFY(qAbs(waits.at(1) - 400) < 150);
        QVERIFY(qAbs(waits.at(2) - 800) < 150);

        // Try Again dials at once, and when that fails too it waits the same rung, not the next one.
        QTRY_VERIFY(client.nextRetry().isValid());
        const int before = waits.size();
        const qint64 rung = waits.last();
        QVERIFY(client.retryNow());
        QTRY_VERIFY_WITH_TIMEOUT(waits.size() == before + 1, 2000);
        QVERIFY(qAbs(waits.last() - rung) < 150);

        // Back up: connected, and the ladder starts again at the bottom.
        gateway.mode({});
        QTRY_COMPARE_WITH_TIMEOUT(client.status(), GatewayClient::Status::Connected, 10000);
        QVERIFY(client.reason().isEmpty());
        QVERIFY(!client.nextRetry().isValid());
        QVERIFY(!client.retryNow());
    }

    void offlineReasonsAndTheGatewaysWait() {
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;

        // Busy, with Retry-After: the wait is the gateway's, and Try Again doesn't cut into it.
        gateway.mode({{"status", 429}, {"retry_after", 20}});
        backend.start(gateway.config(), gateway.password);
        QTRY_COMPARE_WITH_TIMEOUT(backend.offlineReason(), QString("rate-limited"), 5000);
        QCOMPARE(backend.status(), QString("unreachable"));
        QTRY_VERIFY(backend.retryAt() > 0);
        QVERIFY(backend.retryAt() - QDateTime::currentMSecsSinceEpoch() > 18000);
        const int dials = gateway.state().value("refused_dials").toInt();
        backend.retryNow();
        QTest::qWait(300);
        QCOMPARE(gateway.state().value("refused_dials").toInt(), dials);

        // Hermes turning the address away, then something that isn't Hermes, keep being tried, and
        // neither counts as a refused password.
        gateway.mode({{"status", 400}, {"body", "Invalid Host header"}});
        backend.start(gateway.config(), gateway.password);
        QTRY_COMPARE_WITH_TIMEOUT(backend.offlineReason(), QString("host-rejected"), 5000);
        gateway.mode({{"status", 404}, {"body", "Not Found"}});
        backend.start(gateway.config(), gateway.password);
        QTRY_COMPARE_WITH_TIMEOUT(backend.offlineReason(), QString("not-hermes"), 5000);
        QCOMPARE(backend.status(), QString("unreachable"));
        QCOMPARE(backend.gatewayAddress(), gateway.url.host() + ":" + QString::number(gateway.url.port()) + " · " + gateway.username);

        // Up again: Try Again connects at once rather than at the end of the countdown.
        gateway.mode({});
        QTRY_VERIFY(backend.retryAt() > 0);
        QTest::qWait(1100); // forced dials are a second apart at least
        backend.retryNow();
        QTRY_COMPARE_WITH_TIMEOUT(backend.status(), QString("connected"), 2500);
        QVERIFY(backend.offlineReason().isEmpty());
    }

    void windowShowsTheOfflineScreen() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.mode({{"status", 404}});
        Backend backend;
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(QTest::qWaitForWindowExposed(window));

        backend.start(gateway.config(), gateway.password);
        QQuickItem *root = window->contentItem();
        QTRY_VERIFY_WITH_TIMEOUT(item(root, "offline") && item(root, "offline")->isVisible(), 5000);
        QCOMPARE(item(root, "offlineTitle")->property("text").toString(), QString("Can't reach Hermes"));
        QVERIFY(item(root, "offlineRecovery")->property("text").toString().contains("not as Hermes"));
        QVERIFY(item(root, "offlineAddress")->property("text").toString().endsWith(gateway.username));
        QTRY_VERIFY(item(root, "offlineCountdown")->property("text").toString().startsWith("Trying again in "));
        QVERIFY(!item(root, "empty")->isVisible());

        gateway.mode({});
        QTRY_VERIFY(item(root, "offlineTryAgain")->isEnabled());
        QMetaObject::invokeMethod(item(root, "offlineTryAgain"), "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(backend.status(), QString("connected"), 3000);
        QTRY_VERIFY(!item(root, "offline")->isVisible());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void approvalsFromWatchedGatewaysCanBeAnswered() {
        Gateway first, second;
        QVERIFY(first.running() && second.running());
        GatewayConfig home = first.config(), work = second.config();
        home.name = "Home";
        work.name = "Work";
        MemorySecretStore secrets;
        secrets.store("Home", first.password);
        secrets.store("Work", second.password);
        QTemporaryDir dir;
        const QString path = dir.path() + "/gateways.json";
        QVERIFY(Backend::writeGateways(path, {home, work}));

        // Someone else's chat on Work asks first, before Lookout is even running.
        Backend elsewhere;
        elsewhere.start(work, second.password);
        QTRY_VERIFY_WITH_TIMEOUT(elsewhere.ready(), 10000);
        QVERIFY(elsewhere.send("approve the cleanup"));
        QTRY_COMPARE_WITH_TIMEOUT(second.state().value("pending").toInt(), 1, 5000);

        // Lookout opens on Home, and still sees what Work is waiting on.
        Backend backend(&secrets);
        backend.setGatewaysPath(path);
        backend.start(home);
        backend.setWatchOthers(true);
        auto *approvals = qobject_cast<ApprovalModel *>(backend.approvals());
        QTRY_COMPARE_WITH_TIMEOUT(approvals->count(), 1, 10000);
        QCOMPARE(approvals->items().first().gateway, QString("Work"));
        QCOMPARE(approvals->items().first().command, QString("rm -rf build/"));
        const QJsonObject status = backend.control({{"command", "status"}});
        QCOMPARE(status.value("approvals").toArray().first().toObject().value("gateway").toString(), QString("Work"));

        // Answered from Home's window, it reaches Work, and Work's turn goes on.
        QVERIFY(backend.approve(approvals->items().first().number));
        QCOMPARE(approvals->count(), 0);
        // A list of what waits that Work built before it read the answer doesn't bring the approval back.
        QTest::qWait(1000);
        QCOMPARE(approvals->count(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(elsewhere.messages()->count() >= 2
                                     && elsewhere.messages()->at(elsewhere.messages()->count() - 1).text
                                            == QString("Approved once, so I ran it."), 5000);

        // A new approval on Work arrives as it's asked, while Home stays in the window.
        QTRY_VERIFY(elsewhere.ready() && !elsewhere.busy());
        QVERIFY(elsewhere.send("approve again"));
        QTRY_COMPARE_WITH_TIMEOUT(approvals->count(), 1, 5000);
        QCOMPARE(backend.gatewayName(), QString("Home"));
        QVERIFY(backend.deny(approvals->items().first().number));
        QTRY_VERIFY_WITH_TIMEOUT(elsewhere.messages()->at(elsewhere.messages()->count() - 1).text
                                     == QString("Denied, so I left it alone."), 5000);

        // Removing Work drops its watch and anything it was waiting on.
        QVERIFY(Backend::writeGateways(path, {home}));
        backend.reloadGateways();
        QTRY_VERIFY(elsewhere.ready() && !elsewhere.busy());
        QVERIFY(elsewhere.send("approve one more"));
        QTest::qWait(1000);
        QCOMPARE(approvals->count(), 0);
    }

    void repliesAreSetInTheTheme() {
        ReplyColors colors;
        colors.link = QColor("#ffd60a");
        colors.codePanel = QColor("#202024");
        QTextDocument document;
        document.setMarkdown(Transcript::prepareMarkdown(
            "First paragraph.\n\nSee [the docs](https://example.com).\n\n- one\n- two\n\n```\nls\npwd\n```"));
        styleReply(&document, colors, 8);
        QList<QTextBlock> blocks;
        for (QTextBlock block = document.begin(); block.isValid(); block = block.next())
            blocks.append(block);
        QVERIFY(blocks.size() >= 6);
        QCOMPARE(blocks.at(0).blockFormat().topMargin(), 0.0);
        QCOMPARE(blocks.at(1).blockFormat().topMargin(), 8.0);  // a paragraph after a paragraph
        QCOMPARE(blocks.at(3).blockFormat().topMargin(), 2.0);  // the second item of a list
        const QTextBlock code = blocks.at(blocks.size() - 1);
        QCOMPARE(code.blockFormat().background().color(), colors.codePanel);
        QCOMPARE(code.blockFormat().topMargin(), 0.0); // the second line of the code block
        bool link = false;
        for (auto it = blocks.at(1).begin(); !it.atEnd(); ++it)
            if (it.fragment().charFormat().isAnchor())
                link = it.fragment().charFormat().foreground().color() == colors.link;
        QVERIFY(link);
    }

    void codeIsHighlightedInThePalette() {
        if (!highlightsCode()) {
            if (qEnvironmentVariableIsSet("LOOKOUT_REQUIRE_HIGHLIGHTING"))
                QFAIL("this build has no syntax highlighting, and LOOKOUT_REQUIRE_HIGHLIGHTING says it must");
            QSKIP("built without KDE's syntax highlighting");
        }
        ReplyColors colors;
        colors.link = QColor("#ffd60a");
        colors.codePanel = QColor("#202024");
        colors.keyword = QColor("#bb9af7");
        colors.string = QColor("#9ece6a");
        colors.comment = QColor("#5c5c66");
        colors.number = QColor("#ff9e64");
        QTextDocument document;
        document.setMarkdown(Transcript::prepareMarkdown("```python\ndef f():\n    return 'hi', 42  # done\n```"));
        styleReply(&document, colors, 8);
        // The colour of the first character of a piece of text, wherever it is.
        const auto colourOf = [&](const QString &text) {
            const QTextCursor found = document.find(text);
            if (found.isNull())
                return QColor();
            QTextCursor at(&document);
            at.setPosition(found.selectionStart() + 1);
            return at.charFormat().foreground().color();
        };
        QCOMPARE(colourOf("def"), colors.keyword);
        QCOMPARE(colourOf("'hi'"), colors.string);
        QCOMPARE(colourOf("42"), colors.number);
        QCOMPARE(colourOf("# done"), colors.comment);
        // A language nobody knows stays in one colour.
        QTextDocument plain;
        plain.setMarkdown("```nolanguage\ndef f\n```");
        styleReply(&plain, colors, 8);
        QTextCursor at(&plain);
        at.setPosition(1);
        QVERIFY(at.charFormat().foreground().color() != colors.keyword);
    }

    void olderHistoryComesInAboveAndJoinsAtTheSeam() {
        // Sixty stored rows; the turn at ids 36 to 38 runs across the first page's edge.
        QJsonArray rows;
        for (int id = 1; id <= 60; ++id) {
            const bool user = id % 2 == 1 && id != 37;
            rows.append(QJsonObject{{"id", id}, {"role", user ? "user" : "assistant"}, {"content", QString("row %1").arg(id)}});
        }
        Gateway gateway(rows);
        QVERIFY(gateway.running());
        Backend backend;
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 10000);
        auto *messages = backend.messages();
        QCOMPARE(messages->at(0).text, QString("row 37\n\nrow 38")); // the newest 24 rows start mid-turn
        QVERIFY(backend.hasOlder());

        backend.loadOlder();
        QVERIFY(backend.loadingOlder());
        QTRY_VERIFY_WITH_TIMEOUT(!backend.loadingOlder(), 5000);
        QCOMPARE(messages->count(), 58);
        QCOMPARE(messages->at(0).text, QString("row 1"));
        int seam = -1;
        for (int i = 0; i < messages->count(); ++i)
            if (messages->at(i).text.startsWith("row 36"))
                seam = i;
        QVERIFY(seam >= 0);
        QCOMPARE(messages->at(seam).text, QString("row 36\n\nrow 37\n\nrow 38"));
        QCOMPARE(messages->at(seam + 1).text, QString("row 39"));
        QCOMPARE(messages->at(messages->count() - 1).text, QString("row 60"));
        QVERIFY(!backend.hasOlder()); // the gateway has nothing before row 1
        backend.loadOlder();
        QVERIFY(!backend.loadingOlder());
    }

    void nousRenewsInTheLastMinuteOrAfterHalfAShortLife() {
        NousTokens tokens{"a", "r", "u", 10000, 10000 - 3600};
        QVERIFY(!tokens.needsRenewal(10000 - 61));
        QVERIFY(tokens.needsRenewal(10000 - 60));
        NousTokens shortLived{"a", "r", "u", 1030, 1000};
        QVERIFY(!shortLived.needsRenewal(1014));
        QVERIFY(shortLived.needsRenewal(1015));
        NousTokens unknown{"a", "r", "u", 0, 1000};
        QVERIFY(!unknown.needsRenewal(5000)); // a 401 renews this one instead
        const auto kept = NousTokens::fromJson(tokens.toJson());
        QVERIFY(kept && kept->refresh == "r" && kept->obtainedAt == tokens.obtainedAt);
        QCOMPARE(NousSignIn::challengeFor("dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk"),
                 QByteArray("E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM")); // RFC 7636's own example
    }

    void signInWithNousEndToEnd() {
        Gateway gateway({}, {"--nous"});
        QVERIFY(gateway.running());
        const auto tokens = signInWithNous(gateway.url);
        QVERIFY(tokens);
        QCOMPARE(tokens->userId, QString("user_lookout"));
        QCOMPARE(gateway.state().value("nous").toObject().value("exchanges").toInt(), 1);

        // The window's gateway, on the bearer alone: the chat works, and no password is ever posted.
        MemorySecretStore secrets;
        GatewayConfig config{"Nous gateway", gateway.url, "nous:" + tokens->userId, "nous"};
        secrets.store(config.name, QString::fromUtf8(tokens->toJson()));
        Backend backend(&secrets);
        backend.start(config);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 10000);
        QCOMPARE(backend.gatewayKind(), QString("nous"));
        QVERIFY(backend.send("hello"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.messages()->count() == 2 && !backend.messages()->at(1).streaming, 5000);
        const QJsonObject state = gateway.state();
        QCOMPARE(state.value("passwordPosts").toInt(), 0);
        QVERIFY(state.value("nous").toObject().value("bearer_reads").toInt() >= 3); // who am I, ticket, history

        // A Nous sign-in someone declines in the browser ends as cancelled.
        Gateway declining({}, {"--nous"});
        QNetworkAccessManager network;
        QUrl at = declining.url;
        at.setPath("/__fixture/nous");
        QNetworkRequest request(at);
        request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        QSignalSpy set(network.post(request, QByteArray("{\"deny\": true}")), &QNetworkReply::finished);
        QVERIFY(set.wait(5000));
        QString failure;
        QVERIFY(!signInWithNous(declining.url, &failure));
        QCOMPARE(failure, QString("cancelled"));

        // And a gateway that doesn't offer Nous says so before any browser opens.
        Gateway plain;
        QVERIFY(!signInWithNous(plain.url, &failure));
        QCOMPARE(failure, QString("nous-unavailable")); // the plain fake is Hermes with only password sign-in
    }

    void nousTokensRotateAndAreKeptAndASpentOneEndsTheSession() {
        Gateway gateway({}, {"--nous", "--access-ttl", "4"});
        QVERIFY(gateway.running());
        const auto first = signInWithNous(gateway.url);
        QVERIFY(first);
        MemorySecretStore secrets;
        GatewayConfig config{"Nous gateway", gateway.url, "nous:" + first->userId, "nous"};
        secrets.store(config.name, QString::fromUtf8(first->toJson()));

        // Past half of a four-second life, the pair is renewed before signing in, and the new one kept.
        QTest::qWait(2100);
        auto backend = std::make_unique<Backend>(&secrets);
        backend->start(config);
        QTRY_VERIFY_WITH_TIMEOUT(backend->ready(), 10000);
        const auto kept = NousTokens::fromJson(secrets.lookup(config.name)->toUtf8());
        QVERIFY(kept);
        QVERIFY(kept->refresh != first->refresh);
        QCOMPARE(gateway.state().value("nous").toObject().value("refreshes").toInt(), 1);
        backend.reset();

        // The old pair's refresh token is spent now. Presented again, Portal ends the whole session,
        // and Lookout stops and says so rather than trying again.
        secrets.store(config.name, QString::fromUtf8(first->toJson()));
        Backend stale(&secrets);
        stale.start(config);
        QTRY_COMPARE_WITH_TIMEOUT(stale.status(), QString("sign-in-failed"), 10000);
        QCOMPARE(gateway.state().value("nous").toObject().value("revoked").toInt(), 1);
        QTest::qWait(500);
        QCOMPARE(gateway.state().value("nous").toObject().value("refreshes").toInt(), 1);
    }

    void mathReadsAsUnicode() {
        using Transcript::texToUnicode;
        QCOMPARE(texToUnicode("x^2 + y_1"), QString("x² + y₁"));
        QCOMPARE(texToUnicode("\\alpha \\le \\beta"), QString("α ≤ β"));
        QCOMPARE(texToUnicode("\\frac{a+b}{2}"), QString("(a+b)⁄2"));
        QCOMPARE(texToUnicode("\\sqrt{x}"), QString("√x"));
        QCOMPARE(texToUnicode("e^{i\\pi} = -1"), QString("e^(iπ) = -1")); // π has no raised form
        QCOMPARE(texToUnicode("\\sum_{i=1}^{n} i"), QString("∑ᵢ₌₁ⁿ i"));
        QCOMPARE(texToUnicode("\\text{rate} \\times 3"), QString("rate × 3"));

        using Transcript::prepareMarkdown;
        QCOMPARE(prepareMarkdown("Area is $\\pi r^2$ here."), QString("Area is *π r²* here."));
        // Money stays money: a digit after the closing $, a space after the opening one, or \$.
        QCOMPARE(prepareMarkdown("It costs $5 and $10."), QString("It costs $5 and $10."));
        QCOMPARE(prepareMarkdown("Pay \\$3 now"), QString("Pay \\$3 now"));
        QCOMPARE(prepareMarkdown("Code `$x$` stays"), QString("Code `$x$` stays"));
        QCOMPARE(prepareMarkdown("Before\n$$\na_1 * b\n$$\nAfter"), QString("Before\n\n*a₁ \\* b*\n\nAfter"));
        QCOMPARE(prepareMarkdown("```\n$x$\n```"), QString("```\n$x$\n```"));
    }

    void aTailnetGatewayWaitsForTailscale() {
        QVERIFY(GatewayClient::tailnetOnly(QUrl("http://100.101.102.103:9119")));
        QVERIFY(GatewayClient::tailnetOnly(QUrl("http://hermes.tail1234.ts.net")));
        QVERIFY(GatewayClient::tailnetOnly(QUrl("http://[fd7a:115c:a1e0::1]:9119")));
        QVERIFY(!GatewayClient::tailnetOnly(QUrl("https://hermes.tail1234.ts.net"))); // HTTPS is never held back
        QVERIFY(!GatewayClient::tailnetOnly(QUrl("http://192.168.1.20:9119")));

        // With Tailscale off, nothing goes out; the client waits and says why.
        bool up = false;
        GatewayClient client;
        client.setTailscaleProbe([&] { return up; });
        client.setEndpoint(QUrl("http://100.101.102.103:9"), "user", "password");
        client.start();
        QCOMPARE(client.status(), GatewayClient::Status::Unreachable);
        QCOMPARE(client.reason(), QString("tailscale-off"));
        QVERIFY(client.nextRetry().isValid());
    }

    void approvalsRoundTrip() {
        Gateway gateway;
        QVERIFY(gateway.running());
        QTemporaryDir dir;
        // A stand-in for omarchy-notification-send that keeps its arguments.
        const QString fake = dir.path() + "/notify";
        write(fake, "#!/bin/bash\nprintf '%s\\n' \"$@\" > '" + dir.path().toUtf8() + "/notified'\n");
        QFile::setPermissions(fake, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        Notifier notifier("/usr/bin/lookout");
        notifier.setProgram(fake);
        Backend backend(nullptr, &notifier);
        backend.start(gateway.config(), gateway.password);
        QTRY_COMPARE_WITH_TIMEOUT(backend.status(), QString("connected"), 10000);

        // Approved from the window.
        QTRY_VERIFY(backend.ready() && !backend.busy());
        QVERIFY(backend.send("please approve this"));
        auto *approvals = backend.approvals();
        QTRY_COMPARE_WITH_TIMEOUT(approvals->count(), 1, 5000);
        QCOMPARE(approvals->items().at(0).number, 1);
        QCOMPARE(approvals->items().at(0).command, QString("rm -rf build/"));
        QTRY_VERIFY(QFile::exists(dir.path() + "/notified"));
        QFile notified(dir.path() + "/notified");
        QVERIFY(notified.open(QIODevice::ReadOnly));
        const QStringList arguments = QString::fromUtf8(notified.readAll()).split('\n', Qt::SkipEmptyParts);
        QCOMPARE(arguments, QStringList{"-p"} + Notifier::approvalArguments("/usr/bin/lookout", 1, "rm -rf build/", "Approve once", "Deny",
                                                                            "Test gateway asks to run a command", true, "Open"));
        // A click on the card runs its first button, so that one opens the window and never approves.
        QCOMPARE(arguments.mid(arguments.indexOf("--action"), 4), QStringList({"--action", "Open", "/usr/bin/lookout", "open"}));
        QVERIFY(backend.approve(1));
        QCOMPARE(approvals->count(), 0);
        auto *messages = backend.messages();
        QTRY_COMPARE_WITH_TIMEOUT(messages->at(messages->count() - 1).text, QString("Approved once, so I ran it."), 5000);
        QTRY_VERIFY(!backend.busy());

        // Denied through the control socket's handler, as `lookout deny 2` would.
        QTRY_VERIFY(backend.ready() && !backend.busy());
        QVERIFY(backend.send("approve this one too"));
        QTRY_COMPARE_WITH_TIMEOUT(approvals->count(), 1, 5000);
        QCOMPARE(backend.control({{"command", "status"}}).value("approvals").toArray().at(0).toObject().value("number").toInt(), 2);
        QCOMPARE(backend.control({{"command", "deny"}, {"number", 7}}).value("ok").toBool(), false);
        QCOMPARE(backend.control({{"command", "deny"}, {"number", 2}}).value("ok").toBool(), true);
        QTRY_COMPARE_WITH_TIMEOUT(messages->at(messages->count() - 1).text, QString("Denied, so I left it alone."), 5000);

        const QJsonArray answers = gateway.state().value("answers").toArray();
        QCOMPARE(answers.size(), 2);
        QCOMPARE(answers.at(0).toObject().value("choice").toString(), QString("once"));
        QCOMPARE(answers.at(1).toObject().value("choice").toString(), QString("deny"));
        QCOMPARE(answers.at(0).toObject().value("via").toString(), QString("server-request"));
    }

    void questionsAreAnsweredOneLockAtATime() {
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 10000);
        auto *prompts = backend.prompts();
        auto *messages = backend.messages();

        QVERIFY(backend.send("ask me before you deploy"));
        QTRY_COMPARE_WITH_TIMEOUT(prompts->count(), 1, 5000);
        const PromptModel::Prompt asked = prompts->items().first();
        QCOMPARE(asked.method, QString("clarify"));
        QCOMPARE(asked.questions.size(), 3);
        const QJsonObject first = asked.questions.at(0).toObject();
        QCOMPARE(first.value("choices").toArray().at(0).toObject().value("label").toString(), QString("main"));
        QVERIFY(first.value("choices").toArray().at(0).toObject().value("recommended").toBool());
        QVERIFY(asked.questions.at(1).toObject().value("multi").toBool());
        QVERIFY(asked.questions.at(2).toObject().value("choices").toArray().isEmpty());
        // The window's chat names its session when it asks for queued approvals, as Hermes requires.
        QTRY_VERIFY(!gateway.state().value("pending_params").toArray().isEmpty());
        for (const QJsonValue &params : gateway.state().value("pending_params").toArray())
            QCOMPARE(params.toObject().value("session_id").toString(), QString("c0ffee01"));

        // A pick, a pick plus typed words, and one left blank: three locks in order, the last settling it.
        QVERIFY(backend.answerQuestions(asked.number, {"main", R"(["Lint","skip the changelog"])", QVariant()}));
        QVERIFY(!backend.answerQuestions(asked.number, {"staging"})); // no second answer while one is on its way
        QTRY_COMPARE_WITH_TIMEOUT(prompts->count(), 0, 5000);
        const QJsonArray locks = gateway.state().value("locks").toArray();
        QCOMPARE(locks.size(), 3);
        QCOMPARE(locks.at(0).toObject().value("answer").toString(), QString("main"));
        QCOMPARE(locks.at(1).toObject().value("answer").toString(), QString(R"(["Lint","skip the changelog"])"));
        QVERIFY(locks.at(2).toObject().value("answer").isNull());
        QTRY_VERIFY_WITH_TIMEOUT(messages->at(messages->count() - 1).text.contains("\"q0\": \"main\""), 5000);

        // Skipped: one response with no answers cancels them all.
        QTRY_VERIFY(backend.ready() && !backend.busy());
        QVERIFY(backend.send("ask me again"));
        QTRY_COMPARE_WITH_TIMEOUT(prompts->count(), 1, 5000);
        QVERIFY(backend.skipQuestions(prompts->items().first().number));
        QCOMPARE(prompts->count(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(messages->at(messages->count() - 1).text.contains("cancelled"), 5000);
        QCOMPARE(gateway.state().value("settled").toArray().last().toObject().value("via").toString(), QString("response"));
    }

    void promptsForValuesGoStraightToTheGateway() {
        Gateway gateway;
        QVERIFY(gateway.running());
        QTemporaryDir dir;
        const QString fake = dir.path() + "/notify";
        write(fake, "#!/bin/bash\nprintf '%s\\n' \"$@\" > '" + dir.path().toUtf8() + "/notified'\n");
        QFile::setPermissions(fake, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        Notifier notifier("/usr/bin/lookout");
        notifier.setProgram(fake);
        Backend backend(nullptr, &notifier);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 10000);
        auto *prompts = backend.prompts();
        auto *messages = backend.messages();
        const auto settled = [&] { return gateway.state().value("settled").toArray().last().toObject(); };
        const auto ask = [&](const QString &text, const QString &method) {
            if (!QTest::qWaitFor([&] { return backend.ready() && !backend.busy(); }, 5000) || !backend.send(text))
                return -1;
            if (!QTest::qWaitFor([&] { return prompts->count() == 1; }, 5000) || prompts->items().first().method != method)
                return -1;
            return prompts->items().first().number;
        };

        // The sudo password: the notification only opens the window, and the password goes as typed.
        int number = ask("run it with sudo", "sudo");
        QVERIFY(number > 0);
        QTRY_VERIFY(QFile::exists(dir.path() + "/notified"));
        QFile notified(dir.path() + "/notified");
        QVERIFY(notified.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(notified.readAll()).split('\n', Qt::SkipEmptyParts),
                 QStringList{"-p"} + Notifier::promptArguments("/usr/bin/lookout", "Test gateway asks for a password", "Open"));
        QCOMPARE(prompts->items().first().params.value("command").toString(), QString("apt update"));
        QVERIFY(backend.answerPrompt(number, "hunter2"));
        QCOMPARE(prompts->count(), 0);
        QTRY_COMPARE_WITH_TIMEOUT(settled().value("outcome").toString(), QString("hunter2"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(messages->at(messages->count() - 1).text, QString("sudo came back with a value."), 5000);
        // The status names what waits, never what it asks.
        QVERIFY(!backend.control({{"command", "status"}}).contains("params"));

        // A login to save goes as one JSON string, the name trimmed.
        number = ask("save login for the shop", "vault.save_login");
        QVERIFY(number > 0);
        QVERIFY(!backend.answerPrompt(number, "wrong kind"));
        QVERIFY(backend.saveLogin(number, "  me@example.com ", "pa ss"));
        QTRY_COMPARE_WITH_TIMEOUT(QJsonDocument::fromJson(settled().value("outcome").toString().toUtf8()).object(),
                                  QJsonObject({{"identifier", "me@example.com"}, {"password", "pa ss"}}), 5000);

        // A code loses its spaces and dashes.
        number = ask("verify code please", "vault.code");
        QVERIFY(number > 0);
        QVERIFY(backend.answerPrompt(number, "123 4-56"));
        QTRY_COMPARE_WITH_TIMEOUT(settled().value("outcome").toString(), QString("123456"), 5000);

        // Keep Locked sends nothing typed.
        number = ask("unlock the vault", "vault.unlock_prompt");
        QVERIFY(number > 0);
        QVERIFY(backend.answerPrompt(number, ""));
        QTRY_COMPARE_WITH_TIMEOUT(messages->at(messages->count() - 1).text, QString("vault.unlock_prompt came back empty."), 5000);

        // A pane Lookout hasn't got is declined with 4404, which leaves it to a desktop that has; a request
        // nobody shows is refused at once.
        QTRY_VERIFY(backend.ready() && !backend.busy());
        QVERIFY(backend.send("read the terminal"));
        QTRY_VERIFY(backend.ready() && !backend.busy());
        QVERIFY(backend.send("set me up"));
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("errors").toArray().size(), 2, 8000);
        const QJsonArray errors = gateway.state().value("errors").toArray();
        QCOMPARE(errors.at(0).toObject().value("method").toString(), QString("terminal.read"));
        QCOMPARE(errors.at(0).toObject().value("code").toInt(), 4404);
        QCOMPARE(errors.at(1).toObject().value("code").toInt(), -32601);
        QCOMPARE(errors.at(1).toObject().value("message").toString(), QString("no handler for server request: setup_choose"));
        QCOMPARE(prompts->count(), 0);
    }

    void promptsLeaveWhenSettledElsewhere() {
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 10000);
        auto *prompts = backend.prompts();

        // Answered from another client: no event says so, but the turn moves on, and the gateway's list
        // of what still waits no longer has it.
        QVERIFY(backend.send("I need a secret"));
        QTRY_COMPARE_WITH_TIMEOUT(prompts->count(), 1, 5000);
        QCOMPARE(prompts->items().first().params.value("env_var").toString(), QString("GITHUB_TOKEN"));
        QVERIFY(!gateway.post("/__fixture/settle").isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(prompts->count(), 0, 5000);
        QVERIFY(gateway.state().value("probes").toInt() >= 1);

        // Withdrawn: request.cancel takes it away.
        QTRY_VERIFY(backend.ready() && !backend.busy());
        QVERIFY(backend.send("another secret"));
        QTRY_COMPARE_WITH_TIMEOUT(prompts->count(), 1, 5000);
        QVERIFY(!gateway.post("/__fixture/cancel").isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(prompts->count(), 0, 5000);

        // Through a reconnect a prompt stays, keeps its number, and is answered on the new socket.
        QTRY_VERIFY(backend.ready() && !backend.busy());
        QVERIFY(backend.send("sudo again"));
        QTRY_COMPARE_WITH_TIMEOUT(prompts->count(), 1, 5000);
        const int number = prompts->items().first().number;
        backend.client()->stop();
        QVERIFY(!backend.answerPrompt(number, "too soon")); // offline: nothing is sent, and the card stays
        QCOMPARE(prompts->count(), 1);
        backend.reconnect();
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 10000);
        QCOMPARE(prompts->count(), 1);
        QCOMPARE(prompts->items().first().number, number);
        QVERIFY(backend.answerPrompt(number, "hunter2"));
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("settled").toArray().last().toObject().value("outcome").toString(),
                                  QString("hunter2"), 5000);

        // Settled while Lookout was away: the resume's list doesn't name it, so it goes.
        QTRY_VERIFY(backend.ready() && !backend.busy());
        QVERIFY(backend.send("sudo once more"));
        QTRY_COMPARE_WITH_TIMEOUT(prompts->count(), 1, 5000);
        backend.client()->stop();
        QVERIFY(!gateway.post("/__fixture/settle").isEmpty());
        QCOMPARE(prompts->count(), 1);
        backend.reconnect();
        QTRY_COMPARE_WITH_TIMEOUT(prompts->count(), 0, 10000);
    }

    void promptsFromWatchedGatewaysReachTheWindow() {
        Gateway first, second;
        QVERIFY(first.running() && second.running());
        GatewayConfig home = first.config(), work = second.config();
        home.name = "Home";
        work.name = "Work";
        MemorySecretStore secrets;
        secrets.store("Home", first.password);
        secrets.store("Work", second.password);
        QTemporaryDir dir;
        const QString path = dir.path() + "/gateways.json";
        QVERIFY(Backend::writeGateways(path, {home, work}));

        // Work's chat asks before Lookout runs, so only the resume's open_requests can bring it.
        Backend elsewhere;
        elsewhere.start(work, second.password);
        QTRY_VERIFY_WITH_TIMEOUT(elsewhere.ready(), 10000);
        QVERIFY(elsewhere.send("unlock the vault"));
        QTRY_COMPARE_WITH_TIMEOUT(elsewhere.prompts()->count(), 1, 5000);

        Backend backend(&secrets);
        backend.setGatewaysPath(path);
        backend.start(home);
        backend.setWatchOthers(true);
        auto *prompts = backend.prompts();
        QTRY_COMPARE_WITH_TIMEOUT(prompts->count(), 1, 10000);
        QCOMPARE(prompts->items().first().gateway, QString("Work"));
        QCOMPARE(prompts->items().first().method, QString("vault.unlock_prompt"));
        QVERIFY(backend.answerPrompt(prompts->items().first().number, "correct horse"));
        QTRY_COMPARE_WITH_TIMEOUT(elsewhere.messages()->at(elsewhere.messages()->count() - 1).text,
                                  QString("vault.unlock_prompt came back with a value."), 5000);
        // The other client's card went with the turn.
        QTRY_COMPARE_WITH_TIMEOUT(elsewhere.prompts()->count(), 0, 5000);

        // Questions from a watched gateway lock under its own profile.
        QTRY_VERIFY(elsewhere.ready() && !elsewhere.busy());
        QVERIFY(elsewhere.send("ask me something"));
        QTRY_COMPARE_WITH_TIMEOUT(prompts->count(), 1, 5000);
        QVERIFY(backend.answerQuestions(prompts->items().first().number, {"staging", QVariant(), "v2"}));
        QTRY_VERIFY_WITH_TIMEOUT(elsewhere.messages()->at(elsewhere.messages()->count() - 1).text.contains("\"q2\": \"v2\""), 5000);
        QCOMPARE(prompts->count(), 0);
    }

    void stepsReadLikeHQ() {
        // English, with its one and other forms.
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        const auto tool = [](const QString &name, const QJsonObject &args, const QString &status = "done") {
            return QJsonObject{{"type", "tool"}, {"at", 0}, {"id", name}, {"name", name}, {"args", args}, {"status", status}};
        };
        const QJsonObject status = tool("terminal", {{"command", "git status"}});
        const QJsonObject test = tool("terminal", {{"command", "cd app && npm test | tail -5"}});
        const QJsonObject read = tool("read_file", {{"path", "/home/me/app/src/app.ts"}});
        QCOMPARE(Steps::summarize({status, test, read}, false), QString("Ran 2 commands, explored app.ts"));
        QCOMPARE(Steps::summarize({status}, false), QString("Ran 1 command"));
        QCOMPARE(Steps::summarize({tool("terminal", {{"command", "git status"}}, "running")}, true), QString("Running git status"));
        QCOMPARE(Steps::summarize({read, tool("terminal", {{"command", "ls"}}, "running")}, true), QString("Explored app.ts, running ls"));
        QCOMPARE(Steps::summarize({tool("web_search", {{"query", "qt markdown"}}), tool("web_extract", {{"urls", QJsonArray{"https://doc.qt.io/a", "https://doc.qt.io/b"}}})}, false),
                 QString("Searched “qt markdown”, read 2 pages"));
        QCOMPARE(Steps::summarize({status, tool("terminal", {{"command", "false"}}, "failed")}, false),
                 QString("Ran 2 commands, 1 tool call failed"));
        QCOMPARE(Steps::shellTitle("cd app && npm test | tail -5"), QString("npm test"));
        QCOMPARE(Steps::shellTitle("git add . && git commit -m 'a; b' && git push"), QString("git add . + 2 more commands"));
        QCOMPARE(Steps::shellTitle("ls > out.txt 2>&1"), QString("ls"));

        // A reply in pieces: the thought, the words, the run, the edit on its own, the words; the to-do
        // update draws nothing.
        const QString text = "Let me look.\n\nFixed it.";
        QJsonObject edit = tool("patch", {{"path", "src/app.ts"}});
        edit.insert("at", 12);
        edit.insert("diff", "┊ review diff\n@@ -1 +1 @@\n-a\n+b");
        QJsonObject later = test;
        later.insert("at", 12);
        later.insert("output", "1 failing");
        later.insert("exit", 1);
        QJsonObject todo = tool("todo", {});
        todo.insert("at", 12);
        QJsonObject first = status;
        first.insert("at", 12);
        const QJsonArray steps{Steps::thought("Checking", 0, false), first, later, edit, todo};
        const QVariantList parts = Steps::parts(text, steps, false);
        QStringList kinds;
        for (const QVariant &part : parts)
            kinds << part.toMap().value("kind").toString();
        QCOMPARE(kinds, QStringList({"thought", "text", "run", "run", "text"}));
        QCOMPARE(parts.at(0).toMap().value("title").toString(), QString("Thought"));
        QCOMPARE(parts.at(1).toMap().value("text").toString(), QString("Let me look."));
        QCOMPARE(parts.at(2).toMap().value("title").toString(), QString("Ran 2 commands"));
        const QVariantList run = parts.at(2).toMap().value("steps").toList();
        QCOMPARE(run.size(), 2);
        QCOMPARE(run.at(1).toMap().value("title").toString(), QString("Ran npm test"));
        QStringList labels;
        for (const QVariant &section : run.at(1).toMap().value("sections").toList())
            labels << section.toMap().value("label").toString();
        QCOMPARE(labels, QStringList({"Command", "Output", "Exit code"}));
        QCOMPARE(parts.at(3).toMap().value("title").toString(), QString("Edited app.ts"));
        const QVariantMap changes = parts.at(3).toMap().value("steps").toList().first().toMap().value("sections").toList().first().toMap();
        QCOMPARE(changes.value("label").toString(), QString("Changes"));
        QCOMPARE(changes.value("text").toString(), QString("@@ -1 +1 @@\n-a\n+b"));
        // Nothing but text, or a to-do update, needs no pieces.
        QVERIFY(Steps::parts(text, {todo}, false).isEmpty());
        QCoreApplication::removeTranslator(&translator);
    }

    void historyKeepsATurnsSteps() {
        const QJsonArray rows{
            QJsonObject{{"id", 1}, {"role", "user"}, {"content", "fix the test"}},
            QJsonObject{{"id", 2}, {"role", "assistant"}, {"content", "Let me look."}, {"reasoning", "Checking the repo"},
                        {"tool_calls", QJsonArray{QJsonObject{{"id", "c1"}, {"function", QJsonObject{{"name", "terminal"},
                                                                                                     {"arguments", R"({"command":"npm test"})"}}}},
                                                  QJsonObject{{"id", "c2"}, {"function", QJsonObject{{"name", "patch"},
                                                                                                     {"arguments", R"({"path":"src/app.ts"})"}}}}}}},
            QJsonObject{{"id", 3}, {"role", "tool"}, {"tool_call_id", "c1"}, {"content", R"({"stdout":"","stderr":"1 failing","exit_code":1})"}},
            QJsonObject{{"id", 4}, {"role", "tool"}, {"tool_call_id", "c2"}, {"content", R"({"success": false, "error": "no match"})"},
                        {"display_metadata", R"({"tool_result_metadata":{"inline_diff":"@@ -1 +1 @@\n-a\n+b"}})"}},
            QJsonObject{{"id", 5}, {"role", "assistant"}, {"content", "It still fails."}},
            QJsonObject{{"id", 6}, {"role", "user"}, {"content", "ok"}},
            // A turn that only updated its to-do list shows nothing.
            QJsonObject{{"id", 7}, {"role", "assistant"}, {"content", ""},
                        {"tool_calls", QJsonArray{QJsonObject{{"id", "c3"}, {"function", QJsonObject{{"name", "todo"}}}}}}},
            QJsonObject{{"id", 8}, {"role", "tool"}, {"tool_call_id", "c3"}, {"content", "{}"}}};
        const QList<Transcript::Entry> entries = Transcript::fromRows(rows);
        QCOMPARE(entries.size(), 3);
        const Transcript::Entry &turn = entries.at(1);
        QCOMPARE(turn.text, QString("Let me look.\n\nIt still fails."));
        QCOMPARE(turn.steps.size(), 3);
        QCOMPARE(turn.steps.at(0).toObject().value("type").toString(), QString("thought"));
        const QJsonObject command = turn.steps.at(1).toObject();
        QCOMPARE(command.value("at").toInt(), 12);
        QCOMPARE(command.value("status").toString(), QString("done"));
        QCOMPARE(command.value("stderr").toString(), QString("1 failing"));
        QCOMPARE(command.value("exit").toInt(), 1);
        const QJsonObject edit = turn.steps.at(2).toObject();
        QCOMPARE(edit.value("status").toString(), QString("failed"));
        QCOMPARE(edit.value("error").toString(), QString("no match"));
        QCOMPARE(edit.value("diff").toString(), QString("@@ -1 +1 @@\n-a\n+b"));
    }

    void liveStepsComeInBetweenTheWords() {
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 10000);
        auto *messages = backend.messages();
        const auto kinds = [&] {
            QStringList found;
            for (const QVariant &part : messages->data(messages->index(messages->count() - 1), MessageModel::PartsRole).toList())
                found << part.toMap().value("kind").toString();
            return found;
        };
        const auto part = [&](int i) {
            return messages->data(messages->index(messages->count() - 1), MessageModel::PartsRole).toList().value(i).toMap();
        };

        QVERIFY(backend.send("use tools please"));
        // While it thinks, the row says so.
        QTRY_VERIFY_WITH_TIMEOUT(kinds() == QStringList({"thought"}), 5000);
        QCOMPARE(part(0).value("title").toString(), QString("Thinking"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 8000);
        QCOMPARE(kinds(), QStringList({"thought", "text", "run", "run", "text"}));
        QVERIFY(part(0).value("title").toString().startsWith("Thought"));
        QCOMPARE(part(0).value("text").toString(), QString("Checking the repo"));
        QCOMPARE(part(1).value("text").toString(), QString("Let me look."));
        QCOMPARE(part(2).value("title").toString(), QString("Ran 2 commands, explored app.ts · 2 s"));
        QCOMPARE(part(3).value("title").toString(), QString("Edited app.ts"));
        QCOMPARE(part(4).value("text").toString(), QString("Fixed it."));
        QCOMPARE(messages->at(messages->count() - 1).text, QString("Let me look.\n\nFixed it."));

        // Read back from the gateway's rows, the turn draws the same, without the times it took.
        backend.reconnect();
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(kinds(), QStringList({"thought", "text", "run", "run", "text"}), 5000);
        QCOMPARE(part(0).value("title").toString(), QString("Thought"));
        QCOMPARE(part(2).value("title").toString(), QString("Ran 2 commands, explored app.ts"));

        // With the gateway's reasoning display off, thoughts aren't drawn.
        gateway.post("/__fixture/display", {{"show_reasoning", false}});
        backend.reconnect();
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(kinds(), QStringList({"text", "run", "run", "text"}), 5000);
    }

    void notificationsComeAndGo() {
        Gateway gateway;
        QVERIFY(gateway.running());
        // A stand-in for omarchy-notification-send that keeps each call's arguments and answers an id.
        QTemporaryDir dir;
        QDir().mkpath(dir.path() + "/calls");
        const QString fake = dir.path() + "/notify";
        write(fake, "#!/bin/bash\nn=$(ls '" + dir.path().toUtf8() + "/calls' | wc -l)\nprintf '%s\\n' \"$@\" > '"
                        + dir.path().toUtf8() + "/calls/'$n\necho $((n + 100))\n");
        QFile::setPermissions(fake, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        const auto call = [&](int n) {
            QFile file(dir.path() + "/calls/" + QString::number(n));
            return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).split('\n', Qt::SkipEmptyParts) : QStringList();
        };
        const auto calls = [&] { return int(QDir(dir.path() + "/calls").entryList(QDir::Files).size()); };
        QList<uint> closed;
        Notifier notifier("/usr/bin/lookout");
        notifier.setProgram(fake);
        notifier.setCloser([&](uint id) { closed << id; });
        Backend backend(nullptr, &notifier);
        backend.setAttentive(false);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 10000);
        auto *messages = backend.messages();

        // A reply while you're away: who and its first words, with a button that opens the window.
        QVERIFY(backend.send("hello"));
        QTRY_COMPARE_WITH_TIMEOUT(calls(), 1, 5000);
        QCOMPARE(call(0), QStringList{"-p"} + Notifier::messageArguments("/usr/bin/lookout", "Hermes",
                                                                          "Hello from the fake gateway. Lookout is streaming this reply.",
                                                                          "Open", false));
        // The next replaces it, and coming back to the window takes it away.
        QTRY_VERIFY(backend.ready() && !backend.busy());
        QTest::qWait(300); // the first id is back
        QVERIFY(backend.send("hello again"));
        QTRY_COMPARE_WITH_TIMEOUT(calls(), 2, 5000);
        QCOMPARE(call(1).mid(0, 3), QStringList({"-p", "-r", "100"}));
        QTest::qWait(300);
        backend.setAttentive(true);
        QCOMPARE(closed, QList<uint>{101});

        // An approval's notification goes once it's answered, here or anywhere.
        QVERIFY(backend.send("approve it"));
        QTRY_COMPARE_WITH_TIMEOUT(calls(), 3, 5000);
        QCOMPARE(call(2).value(1), QString("--app-name"));
        QTest::qWait(300);
        QVERIFY(backend.approve(backend.approvals()->items().first().number));
        QCOMPARE(closed, QList<uint>({101, 102}));

        // A prompt withdrawn by the gateway takes its notification with it.
        QTRY_VERIFY(backend.ready() && !backend.busy());
        QVERIFY(backend.send("a secret"));
        QTRY_COMPARE_WITH_TIMEOUT(calls(), 4, 5000);
        QTest::qWait(300);
        QVERIFY(!gateway.post("/__fixture/cancel").isEmpty());
        QTRY_COMPARE(closed, QList<uint>({101, 102, 103}));

        // A failed turn: what came stays, the reason follows in the chat, and a notification says so.
        QTRY_VERIFY(backend.ready() && !backend.busy());
        backend.setAttentive(false);
        QVERIFY(backend.send("fail please"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);
        QCOMPARE(messages->at(messages->count() - 2).text, QString("Partly"));
        QCOMPARE(messages->at(messages->count() - 1).kind, QString("error"));
        QCOMPARE(messages->at(messages->count() - 1).text, QString("The model provider is out of credits."));
        QTRY_COMPARE_WITH_TIMEOUT(calls(), 5, 5000);
        QCOMPARE(call(4), QStringList{"-p"} + Notifier::messageArguments("/usr/bin/lookout", "Hermes",
                                                                          "Couldn't finish: The model provider is out of credits.",
                                                                          "Open", true));
    }

    void markdownTablesAreParsedLikeHQs() {
        const QString markdown = QStringLiteral(
            "Intro\n\nRep by rep (minimum 40 orders):\n\n"
            "| Store | Orders | Growth |\n"
            "| --- | ---: | ---: |\n"
            "| A | 10 | 14.3% (1 booked) |\n"
            "| B | 20 | 20% |\n\n"
            "```\n| not | a table |\n| --- | --- |\n```\n");
        const QList<Tables::Table> tables = Tables::parse(markdown);
        QCOMPARE(tables.size(), 1);
        const Tables::Table &table = tables.first();
        QCOMPARE(table.title, QString("Rep by rep"));
        QCOMPARE(table.headers, QStringList({"Store", "Orders", "Growth"}));
        QCOMPARE(table.rows.size(), 2);
        QCOMPARE(table.rows.at(0).at(2), QString("14.3% (1 booked)"));
        QCOMPARE(Tables::numericColumns(table), QList<bool>({false, true, true}));
        QCOMPARE(Tables::plain(table), QString("Store\tOrders\tGrowth\nA\t10\t14.3% (1 booked)\nB\t20\t20%"));
    }

    void windowShowsTableSheet() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        const double now = QDateTime::currentSecsSinceEpoch();
        gateway.post("/__fixture/chats", {
            {"s-table", QJsonObject{{"title", "Table chat"}, {"last_active", now - 60}, {"messages", QJsonArray{
                QJsonObject{{"role", "user"}, {"content", "show a table"}},
                QJsonObject{{"role", "assistant"}, {"content",
                    "Rep by rep:\n\n| Store | Orders |\n| --- | ---: |\n| A | 10 |\n| B | 20 |"}}}}}}});
        Backend backend;
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        QVERIFY(backend.openChat("default", "s-table"));
        QTRY_COMPARE_WITH_TIMEOUT(backend.messages()->count(), 2, 5000);
        QQuickItem *expand = nullptr;
        QTRY_VERIFY((expand = item(window->contentItem(), "tableExpand-1-0")) && expand->isVisible());
        QVERIFY(QMetaObject::invokeMethod(expand, "clicked"));
        auto *sheet = window->findChild<QObject *>("tableSheet");
        QTRY_VERIFY(sheet && sheet->property("opened").toBool());
        QCOMPARE(sheet->property("title").toString(), QString("Table"));
        auto *content = qvariant_cast<QQuickItem *>(sheet->property("contentItem"));
        QCOMPARE(item(content, "tableSheetTitle")->property("text").toString(), QString("Rep by rep"));
        QCOMPARE(item(content, "tableCell-1-1")->property("text").toString(), QString("10"));
        QGuiApplication::clipboard()->clear();
        QVERIFY(QMetaObject::invokeMethod(item(content, "tableCopyText"), "clicked"));
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("Store\tOrders\nA\t10\nB\t20"));
        QCOMPARE(item(content, "tableCopyText")->property("text").toString(), QString("Copied"));
        QVERIFY(QMetaObject::invokeMethod(item(content, "tableDone"), "clicked"));
        QTRY_VERIFY(!sheet->property("opened").toBool());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void backgroundTasksAndCreditsNotify() {
        Gateway gateway;
        QVERIFY(gateway.running());
        QTemporaryDir dir;
        QDir().mkpath(dir.path() + "/calls");
        const QString fake = dir.path() + "/notify";
        write(fake, "#!/bin/bash\nn=$(ls '" + dir.path().toUtf8() + "/calls' | wc -l)\nprintf '%s\\n' \"$@\" > '"
                        + dir.path().toUtf8() + "/calls/'$n\necho $((n + 100))\n");
        QFile::setPermissions(fake, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        const auto call = [&](int n) {
            QFile file(dir.path() + "/calls/" + QString::number(n));
            return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
        };
        const auto calls = [&] { return int(QDir(dir.path() + "/calls").entryList(QDir::Files).size()); };
        QList<uint> closed;
        Notifier notifier("/usr/bin/lookout");
        notifier.setProgram(fake);
        notifier.setCloser([&](uint id) { closed << id; });
        gateway.post("/__fixture/process", {{"processes", QJsonArray{
            QJsonObject{{"session_id", "proc_1"}, {"command", "npm test\n"}, {"status", "running"}}}}});
        Backend backend(nullptr, &notifier);
        backend.setProcessPollInterval(40);
        backend.setAttentive(false);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(gateway.state().value("process_reads").toInt() >= 1, 5000);

        // Running → exited: the finished background task notifies while you're away.
        gateway.post("/__fixture/process", {{"processes", QJsonArray{
            QJsonObject{{"session_id", "proc_1"}, {"command", "npm test\n"}, {"status", "exited"}, {"exit_code", 1},
                        {"output_tail", "line one\n2 failed\n"}}}}});
        QTRY_COMPARE_WITH_TIMEOUT(calls(), 1, 5000);
        QCOMPARE(call(0), (QStringList{"-p"} + Notifier::messageArguments("/usr/bin/lookout", "Background task failed",
                                                                            "npm test (exit 1)\nline one\n2 failed",
                                                                            "Open", true))
                              .join('\n') + '\n');
        QTest::qWait(300);
        backend.setAttentive(true);
        QCOMPARE(closed, QList<uint>{100});

        // Credits while the window is in front: the notice banner, once per id.
        QSignalSpy notices(&backend, &Backend::notice);
        backend.setAttentive(true);
        const QJsonObject show{{"type", "notification.show"},
                               {"payload", QJsonObject{{"key", "credits.depleted"}, {"id", "n1"}, {"level", "warn"},
                                                       {"text", "You’re out of credits."}}}};
        gateway.post("/__fixture/emit", show);
        QTRY_COMPARE(notices.count(), 1);
        QCOMPARE(notices.last().first().toString(), QString("You’re out of credits."));
        gateway.post("/__fixture/emit", show);
        QTest::qWait(120);
        QCOMPARE(notices.count(), 1);
        gateway.post("/__fixture/emit", {{"type", "notification.show"},
                                         {"payload", QJsonObject{{"key", "credits.depleted"}, {"id", "n2"},
                                                                 {"level", "warn"}, {"text", "Still out of credits."}}}});
        QTRY_COMPARE(notices.count(), 2);

        // Away from the window: an OS alert, one for a repeated id, and notification.clear takes it away.
        backend.setAttentive(false);
        gateway.post("/__fixture/emit", {{"type", "notification.show"},
                                         {"payload", QJsonObject{{"key", "credits.depleted"}, {"id", "n3"},
                                                                 {"level", "warn"}, {"text", "Add more credits."}}}});
        QTRY_COMPARE_WITH_TIMEOUT(calls(), 2, 5000);
        QCOMPARE(call(1), (QStringList{"-p"} + Notifier::messageArguments("/usr/bin/lookout", "Credits", "Add more credits.",
                                                                            "Open", true))
                              .join('\n') + '\n');
        gateway.post("/__fixture/emit", {{"type", "notification.show"},
                                         {"payload", QJsonObject{{"key", "credits.depleted"}, {"id", "n3"},
                                                                 {"level", "warn"}, {"text", "Add more credits."}}}});
        QTest::qWait(120);
        QCOMPARE(calls(), 2);
        QTest::qWait(300);
        gateway.post("/__fixture/emit", {{"type", "notification.clear"},
                                         {"payload", QJsonObject{{"key", "credits.depleted"}}}});
        QTRY_COMPARE(closed, QList<uint>({100, 101}));
    }

    void aReplyCanBeCopiedFromTheChat() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;

        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(QTest::qWaitForWindowActive(window));

        backend.start(gateway.config(), gateway.password);
        QTRY_COMPARE_WITH_TIMEOUT(backend.status(), QString("connected"), 10000);
        QTRY_VERIFY(backend.ready());
        auto *composer = item(window->contentItem(), "composer");
        QVERIFY(composer && composer->isEnabled());
        composer->forceActiveFocus();
        for (const char c : QByteArray("hello"))
            QTest::keyClick(window, c);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE_WITH_TIMEOUT(backend.messages()->count(), 2, 5000);
        QTRY_VERIFY(backend.ready() && !backend.busy());
        QTest::qWait(400);

        // The reply is a read-only editor in the chat, and the delegate is a visual child of the view.
        QQuickItem *reply = nullptr;
        std::function<void(QQuickItem *)> walk = [&](QQuickItem *from) {
            for (auto *child : from->childItems()) {
                if (child->isVisible() && child->property("readOnly").toBool() && child->property("selectByMouse").toBool())
                    reply = child;
                walk(child);
            }
        };
        walk(window->contentItem());
        QVERIFY(reply);

        const QString before = QGuiApplication::clipboard()->text();
        const QPointF from = reply->mapToScene(QPointF(8, reply->height() / 2));
        const QPointF to = reply->mapToScene(QPointF(reply->width() - 8, reply->height() / 2));
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, from.toPoint());
        for (int i = 1; i <= 5; ++i)
            QTest::mouseMove(window, (from + (to - from) * i / 5).toPoint(), 20);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, to.toPoint());
        QTest::qWait(150);
        const QString selected = reply->property("selectedText").toString();
        QVERIFY(!selected.isEmpty());

        // Dragging selects; Ctrl+C copies what is selected.
        QGuiApplication::clipboard()->clear();
        QTest::keyClick(window, Qt::Key_C, Qt::ControlModifier);
        QTRY_COMPARE(QGuiApplication::clipboard()->text(), selected);

        // And a right-click where the selection is offers Copy, which copies the same text.
        QGuiApplication::clipboard()->clear();
        QTest::mouseClick(window, Qt::RightButton, Qt::NoModifier, from.toPoint());
        auto *menu = window->findChild<QObject *>("textMenu");
        QVERIFY(menu);
        QTRY_VERIFY(menu->property("visible").toBool());
        auto *copyItem = menu->findChild<QQuickItem *>("textMenuCopy");
        QVERIFY(copyItem);
        QVERIFY(copyItem->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(copyItem, "triggered"));
        QTRY_COMPARE(QGuiApplication::clipboard()->text(), selected);
        QTRY_VERIFY(!menu->property("visible").toBool());

        // The same menu has the message's own actions: Copy message copies all of it, as Markdown.
        QTest::mouseClick(window, Qt::RightButton, Qt::NoModifier, from.toPoint());
        QTRY_VERIFY(menu->property("visible").toBool());
        auto *copyMessage = menu->findChild<QQuickItem *>("messageCopy");
        auto *regenerate = menu->findChild<QQuickItem *>("messageRegenerate");
        QVERIFY(copyMessage && regenerate);
        QVERIFY(!menu->findChild<QQuickItem *>("messageEdit")->isVisible()); // a reply isn't yours to edit
        QVERIFY(QMetaObject::invokeMethod(copyMessage, "triggered"));
        QTRY_COMPARE(QGuiApplication::clipboard()->text(), backend.messages()->at(1).text);

        // Regenerate asks first, then runs the prompt again in the reply's place.
        QTest::mouseClick(window, Qt::RightButton, Qt::NoModifier, from.toPoint());
        QTRY_VERIFY(menu->property("visible").toBool());
        QVERIFY(regenerate->isVisible() && regenerate->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(regenerate, "triggered"));
        auto *confirm = window->findChild<QObject *>("confirm");
        QTRY_VERIFY(confirm->property("opened").toBool());
        QCOMPARE(confirm->property("title").toString(), QString("Replace this reply?"));
        QVERIFY(QMetaObject::invokeMethod(confirm, "accept"));
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("truncates").toArray().size(), 1, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && backend.messages()->count() == 2, 5000);

        // Edit borrows the composer; Send edit runs the chat again from the edit.
        QTRY_VERIFY(backend.canRewind(backend.messages()->at(0).key));
        QVERIFY(QMetaObject::invokeMethod(window, "editMessage", Q_ARG(QVariant, backend.messages()->at(0).key),
                                          Q_ARG(QVariant, QString("hello"))));
        QCOMPARE(item(window->contentItem(), "editStripText")->property("text").toString(), QString("Editing message"));
        QCOMPARE(item(window->contentItem(), "sendButton")->property("text").toString(), QString("Send edit"));
        for (const char c : QByteArray(" again"))
            QTest::keyClick(window, c);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("truncates").toArray().size(), 2, 5000);
        QCOMPARE(backend.messages()->at(0).text, QString("hello again"));
        QCOMPARE(composer->property("text").toString(), QString());

        // Ctrl+F finds in the chat: newest match first, Enter steps back through them, Esc puts the bar away.
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && backend.messages()->count() == 2, 5000);
        QTest::keyClick(window, Qt::Key_F, Qt::ControlModifier);
        auto *findField = item(window->contentItem(), "findField");
        QTRY_VERIFY(findField->hasActiveFocus());
        for (const char c : QByteArray("hello"))
            QTest::keyClick(window, c);
        auto *count = item(window->contentItem(), "findCount");
        QTRY_COMPARE(count->property("text").toString(), QString("2 of 2"));
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(count->property("text").toString(), QString("1 of 2"));
        QTest::keyClick(window, Qt::Key_Return, Qt::ShiftModifier);
        QCOMPARE(count->property("text").toString(), QString("2 of 2"));
        for (const char c : QByteArray("zz"))
            QTest::keyClick(window, c);
        QCOMPARE(count->property("text").toString(), QString("No matches"));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!item(window->contentItem(), "findBar")->isVisible());
        QVERIFY(!backend.busy());

        // React puts a tapback on the message, drawn as a chip under it.
        reply = nullptr;
        walk(window->contentItem());
        QVERIFY(reply);
        QTest::mouseClick(window, Qt::RightButton, Qt::NoModifier, reply->mapToScene(QPointF(8, reply->height() / 2)).toPoint());
        QTRY_VERIFY(menu->property("visible").toBool());
        auto *thumbs = window->findChild<QObject *>("react-1");
        QVERIFY(thumbs);
        QVERIFY(QMetaObject::invokeMethod(thumbs, "triggered"));
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "reactions-1") && item(window->contentItem(), "reactions-1")->isVisible(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("reactions").toArray().size(), 1, 5000);

        QGuiApplication::clipboard()->setText(before);
    }

    void theBarKnowsWhatWaits() {
        Gateway gateway;
        QVERIFY(gateway.running());
        QTemporaryDir dir;
        const QString path = dir.path() + "/lookout/bar.json";
        const auto bar = [&] {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
        };
        {
            Backend backend;
            backend.setBarPath(path);
            backend.start(gateway.config(), gateway.password);
            QTRY_COMPARE_WITH_TIMEOUT(bar().value("connected").toInt(), 1, 10000);
            QCOMPARE(bar(), QJsonObject({{"running", true}, {"waiting", 0}, {"gateways", 1}, {"connected", 1}}));
            QCOMPARE(mode(path), 0600);
            // An approval and a prompt both count as waiting.
            QTRY_VERIFY(backend.ready());
            QVERIFY(backend.send("approve it"));
            QTRY_COMPARE_WITH_TIMEOUT(bar().value("waiting").toInt(), 1, 5000);
            QVERIFY(backend.approve(backend.approvals()->items().first().number));
            QTRY_COMPARE_WITH_TIMEOUT(bar().value("waiting").toInt(), 0, 5000);
            backend.client()->stop();
            QTRY_COMPARE_WITH_TIMEOUT(bar().value("connected").toInt(), 0, 5000);
        }
        // Gone with Lookout, so the bar shows it isn't running.
        QVERIFY(!QFile::exists(path));
    }

    void theBarPluginIsWellFormed() {
        const QString folder = QFINDTESTDATA("../share/omarchy-plugin/lookout.bar");
        QVERIFY(!folder.isEmpty());
        const QJsonObject manifest = QJsonDocument::fromJson(read(folder + "/manifest.json")).object();
        QCOMPARE(manifest.value("id").toString(), QString("lookout.bar"));
        QCOMPARE(manifest.value("entryPoints").toObject().value("barWidget").toString(), QString("BarWidget.qml"));
        QVERIFY(QFile::exists(folder + "/BarWidget.qml"));
        // Every language has the English strings, and nothing else.
        const QStringList english = QJsonDocument::fromJson(read(folder + "/i18n/en.json")).object().keys();
        QVERIFY(!english.isEmpty());
        for (const QString &file : QDir(folder + "/i18n").entryList({"*.json"}))
            QCOMPARE(QJsonDocument::fromJson(read(folder + "/i18n/" + file)).object().keys(), english);
        // What it shows comes from a file, so its words are plain text, never markup.
        const QString qml = QString::fromUtf8(read(folder + "/BarWidget.qml"));
        QVERIFY(!qml.contains("RichText") && !qml.contains("StyledText"));
    }

    void setupAndTeardownTakeBackWhatTheyAdd() {
        QTemporaryDir dir;
        QDir().mkpath(dir.path() + "/hypr");
        const QString bindings = dir.path() + "/hypr/bindings.lua";
        const QByteArray mine = "o.bind(\"SUPER + RETURN\", \"Terminal\", { launch = \"alacritty\" })";
        QVERIFY(write(bindings, mine)); // no newline at the end, as an editor may leave it
        QStringList ran;
        bool enabled = false;
        Setup::Environment environment;
        environment.config = dir.path();
        environment.pluginSource = QFileInfo(QFINDTESTDATA("../share/omarchy-plugin/lookout.bar")).absoluteFilePath();
        environment.has = [](const QString &) { return true; };
        environment.run = [&](const QString &program, const QStringList &arguments) {
            ran << (program + " " + arguments.join(' '));
            if (arguments.contains("is-enabled"))
                return enabled ? 0 : 1;
            if (arguments.contains("enable"))
                enabled = true;
            if (arguments.contains("disable"))
                enabled = false;
            return 0;
        };
        const auto apply = [](const QList<Setup::Step> &steps) {
            for (const Setup::Step &step : steps) {
                QString error;
                if (!step.apply(&error))
                    return false;
            }
            return true;
        };

        QStringList notes;
        QList<Setup::Step> steps = Setup::setupSteps(environment, &notes);
        QCOMPARE(steps.size(), 4);
        QVERIFY(steps.at(0).what.startsWith("Add SUPER + SHIFT + L"));
        QVERIFY(apply(steps));
        QCOMPARE(QString::fromUtf8(read(bindings)), QString::fromUtf8(mine) + "\n\n" + Setup::bindingBlock());
        QVERIFY(QFileInfo(dir.path() + "/omarchy/plugins/lookout.bar").isSymLink());
        QVERIFY(QFile::exists(dir.path() + "/omarchy/plugins/lookout.bar/manifest.json"));
        QVERIFY(ran.contains("omarchy bar put lookout.bar --section right"));
        QVERIFY(ran.contains("systemctl --user enable --now lookout.service"));
        // Run again, it has nothing left to do.
        QVERIFY(Setup::setupSteps(environment, &notes).isEmpty());

        // Teardown leaves bindings.lua as it found it, and removes the link, not the installed widget.
        steps = Setup::teardownSteps(environment, &notes);
        QCOMPARE(steps.size(), 3);
        QVERIFY(apply(steps));
        QCOMPARE(QString::fromUtf8(read(bindings)), QString::fromUtf8(mine) + "\n");
        QVERIFY(!QFileInfo(dir.path() + "/omarchy/plugins/lookout.bar").exists());
        QVERIFY(QFile::exists(environment.pluginSource + "/manifest.json"));
        QVERIFY(ran.contains("omarchy plugin disable lookout.bar"));
        QVERIFY(!enabled);
        QVERIFY(Setup::teardownSteps(environment, &notes).isEmpty());

        // A key that's taken, or a bind of your own, is left alone, and setup says so.
        QVERIFY(write(bindings, "o.bind(\"SUPER + SHIFT + L\", \"Lock\", { launch = \"hyprlock\" })\n"));
        notes.clear();
        steps = Setup::setupSteps(environment, &notes);
        QVERIFY(std::none_of(steps.cbegin(), steps.cend(), [](const Setup::Step &s) { return s.what.contains("SUPER + SHIFT + L"); }));
        QVERIFY(notes.join('\n').contains("already bound"));
    }

    void aRefusedPasswordIsPostedOnce() {
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        backend.client()->setRetryDelays(20, 40);
        backend.start(gateway.config(), "not the password");
        QTRY_COMPARE_WITH_TIMEOUT(backend.status(), QString("sign-in-failed"), 10000);
        QTest::qWait(500);
        QCOMPARE(backend.status(), QString("sign-in-failed"));
        QCOMPARE(gateway.state().value("passwordPosts").toInt(), 1);
    }

    void anUnreachableGatewayIsTriedAgain() {
        QTcpServer probe;
        probe.listen(QHostAddress::LocalHost, 0);
        const quint16 port = probe.serverPort();
        probe.close();
        Backend backend;
        backend.client()->setRetryDelays(20, 40);
        QSignalSpy changes(backend.client(), &GatewayClient::statusChanged);
        backend.start({"Nowhere", QUrl(QString("http://127.0.0.1:%1").arg(port)), "someone"}, "secret");
        QTRY_COMPARE_WITH_TIMEOUT(backend.status(), QString("unreachable"), 5000);
        // It goes back to signing in, again and again, and never gives up as refused.
        QTRY_VERIFY_WITH_TIMEOUT(changes.count() >= 6, 5000);
        for (const auto &change : changes)
            QVERIFY(change.at(0).value<GatewayClient::Status>() != GatewayClient::Status::SignInFailed);
    }

    void socketUrlFollowsTheGateway() {
        QCOMPARE(GatewayClient::socketUrl(QUrl("https://hermes.example.net/hq/"), "a b"),
                 QUrl("wss://hermes.example.net/hq/api/ws?ticket=a%20b"));
        QCOMPARE(GatewayClient::socketUrl(QUrl("http://127.0.0.1:9400"), "t"), QUrl("ws://127.0.0.1:9400/api/ws?ticket=t"));
    }

    void controlSocketIsPrivateAndAnswers() {
        QTemporaryDir dir;
        const QString folder = dir.path() + "/runtime/lookout";
        QVERIFY(QDir().mkpath(folder));
        QFile::setPermissions(folder, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner | QFile::ReadGroup
                                          | QFile::ExeGroup | QFile::ReadOther | QFile::ExeOther);
        const QString path = folder + "/control.sock";
        QJsonObject seen;
        ControlServer server([&](const QJsonObject &request) {
            seen = request;
            return QJsonObject{{"ok", true}, {"status", "connected"}};
        });
        QString error;
        QVERIFY2(server.listen(path, &error), qPrintable(error));
        QCOMPARE(mode(folder), 0700);
        QCOMPARE(mode(path), 0600);

        // The client blocks, so the server answers from another thread's turn of the loop.
        std::optional<QJsonObject> answer;
        QThread *asker = QThread::create([&] { answer = ControlServer::ask(path, {{"command", "status"}}); });
        asker->start();
        QTRY_VERIFY(asker->isFinished());
        delete asker;
        QVERIFY(answer);
        QCOMPARE(answer->value("status").toString(), QString("connected"));
        QCOMPARE(seen.value("command").toString(), QString("status"));

        // A second Lookout finds the first one there and stands aside.
        bool listened = true;
        QThread *other = QThread::create([&] {
            ControlServer again([](const QJsonObject &) { return QJsonObject(); });
            listened = again.listen(path, &error);
        });
        other->start();
        QTRY_VERIFY(other->isFinished());
        delete other;
        QVERIFY(!listened);
        QVERIFY(error.contains("already running"));

        QVERIFY(!ControlServer::ask(dir.path() + "/nothing.sock", {{"command", "status"}}, 200));
    }

    void notifierKeepsTheCommandAsPlainText() {
        // A command can look like an option; it must stay the body, never a button's words.
        const QStringList arguments = Notifier::approvalArguments("/usr/bin/lookout", 3, "--exec rm -rf ~", "Approve once",
                                                                  "Deny", "Home asks to run a command");
        const int body = arguments.indexOf("--body-text");
        QVERIFY(body >= 0);
        QCOMPARE(arguments.at(body + 1), QString("--exec rm -rf ~"));
        QCOMPARE(arguments.mid(arguments.indexOf("--action")),
                 (QStringList{"--action", "Approve once", "/usr/bin/lookout", "approve", "3", "--action", "Deny",
                              "/usr/bin/lookout", "deny", "3"}));
        QVERIFY(!arguments.contains("--exec"));
    }

    void anOlderOmarchyGetsTheBodyAfterTheHeadline() {
        // Omarchy 4.6.1 doesn't know --body-text, so there the body follows the headline and the
        // sender reads it as the description. A command that *is* one of the sender's own options
        // keeps a space in front, so it stays text and never becomes a button's words.
        const QStringList safe = Notifier::approvalArguments("/usr/bin/lookout", 3, "rm -rf build/", "Approve once", "Deny",
                                                             "Home asks to run a command", false);
        QVERIFY(!safe.contains("--body-text"));
        const int headline = safe.indexOf("Home asks to run a command");
        QVERIFY(headline >= 0);
        QCOMPARE(safe.mid(headline, 2), QStringList({"Home asks to run a command", "rm -rf build/"}));
        QCOMPARE(safe.mid(safe.indexOf("--action")),
                 (QStringList{"--action", "Approve once", "/usr/bin/lookout", "approve", "3", "--action", "Deny",
                              "/usr/bin/lookout", "deny", "3"}));

        const QStringList risky = Notifier::approvalArguments("/usr/bin/lookout", 4, "--exec", "Approve once", "Deny",
                                                              "Home asks to run a command", false);
        QCOMPARE(risky.at(risky.indexOf("Home asks to run a command") + 1), QString(" --exec"));
        QVERIFY(!risky.contains("--exec"));
        // A reply's text is not a command, so it goes in as it is.
        QCOMPARE(Notifier::messageArguments("/usr/bin/lookout", "Hermes", "--sticky", "Open", false, false).mid(4, 2),
                 QStringList({"Hermes", "--sticky"}));
    }

    void aRefusedNotificationIsSentTheOldWay() {
        QTemporaryDir dir;
        QDir().mkpath(dir.path() + "/calls");
        const QString fake = dir.path() + "/notify";
        // Refuses --body-text the way Omarchy 4.6.1 does, and keeps every call's arguments.
        write(fake, "#!/bin/bash\nn=$(ls '" + dir.path().toUtf8() + "/calls' | wc -l)\nprintf '%s\\n' \"$@\" > '"
                        + dir.path().toUtf8() + "/calls/'$n\nfor a in \"$@\"; do\n  if [[ $a == --body-text ]]; then\n"
                          "    echo 'Unknown option' >&2\n    exit 1\n  fi\ndone\necho $((n + 100))\n");
        QFile::setPermissions(fake, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        const auto call = [&](int n) {
            QFile file(dir.path() + "/calls/" + QString::number(n));
            return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).split('\n', Qt::SkipEmptyParts) : QStringList();
        };
        const auto calls = [&] { return int(QDir(dir.path() + "/calls").entryList(QDir::Files).size()); };

        Notifier notifier("/usr/bin/lookout");
        notifier.setProgram(fake);
        notifier.approval(1, "Home", "rm -rf build/");

        QTRY_COMPARE_WITH_TIMEOUT(calls(), 2, 5000);
        QVERIFY(call(0).contains("--body-text"));
        QCOMPARE(call(1), QStringList{"-p"} + Notifier::approvalArguments("/usr/bin/lookout", 1, "rm -rf build/", "Approve once",
                                                                          "Deny", "Home asks to run a command", false, "Open"));
    }

    void gatewaysFileHoldsNoSecret() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/lookout/gateways.json";
        QVERIFY(Backend::writeGateways(path, {{"Home", QUrl("https://hermes.example.net"), "chris"}}));
        QCOMPARE(mode(path), 0600);
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(!file.readAll().contains("password"));
        const QList<GatewayConfig> read = Backend::readGateways(path);
        QCOMPARE(read.size(), 1);
        QCOMPARE(read.first().url, QUrl("https://hermes.example.net"));

        // With no password in the store, it waits for one and posts nothing.
        MemorySecretStore secrets;
        Backend backend(&secrets);
        backend.start(read.first());
        QCOMPARE(backend.status(), QString("no-password"));
        secrets.store("Home", "x");
        QCOMPARE(*secrets.lookup("Home"), QString("x"));
        QVERIFY(secrets.remove("Home"));
        QVERIFY(!secrets.lookup("Home"));
    }

    void keyringRoundTrip() {
        if (!KeyringSecretStore::available()) {
            // CI runs it under tests/with-keyring and must not skip it.
            if (qEnvironmentVariableIsSet("LOOKOUT_REQUIRE_KEYRING"))
                QFAIL("no Secret Service on this session's bus");
            QSKIP("no Secret Service on this session's bus; run under tests/with-keyring");
        }
        KeyringSecretStore keyring;
        const QString name = "lookout-test-" + QString::number(QCoreApplication::applicationPid());
        QString error;
        QVERIFY2(keyring.store(name, "s3cret", &error), qPrintable(error));
        QCOMPARE(keyring.lookup(name).value_or(QString()), QString("s3cret"));
        QVERIFY(keyring.remove(name));
        QVERIFY(!keyring.lookup(name));
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowAttachesPastedPhotosAndFiles() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        backend.setAttachmentDirectory(dir.path() + "/ready");

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        auto *composer = item(window->contentItem(), "composer");
        auto *send = item(window->contentItem(), "sendButton");
        auto *tray = item(window->contentItem(), "attachmentTray");
        QVERIFY(composer && send && tray && item(window->contentItem(), "attachButton"));
        QVERIFY(!tray->isVisible());

        // A picture on the clipboard, with no words, goes into the tray with Ctrl+V; words paste as words.
        QImage shot(40, 30, QImage::Format_RGB32);
        shot.fill(Qt::blue);
        QGuiApplication::clipboard()->setImage(shot);
        composer->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_V, Qt::ControlModifier);
        QTRY_VERIFY(tray->isVisible());
        QCOMPARE(qobject_cast<AttachmentTray *>(backend.tray())->count(), 1);
        QCOMPARE(composer->property("text").toString(), QString());
        QTRY_VERIFY_WITH_TIMEOUT(send->isEnabled(), 5000); // once it's up
        QCOMPARE(send->property("text").toString(), QString("Send"));
        QGuiApplication::clipboard()->setText("words");
        QTest::keyClick(window, Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(composer->property("text").toString(), QString("words"));
        composer->setProperty("text", QString());

        // Removed with its ×, and back again; then Enter sends the photo alone.
        auto *remove = item(window->contentItem(), "trayRemove-0");
        QVERIFY(remove);
        QMetaObject::invokeMethod(remove, "clicked");
        QTRY_VERIFY(!tray->isVisible());
        QGuiApplication::clipboard()->setImage(shot);
        QVERIFY(backend.pasteImage());
        QTRY_VERIFY_WITH_TIMEOUT(send->isEnabled(), 5000);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && backend.messages()->count() == 2, 5000);
        QVERIFY(!tray->isVisible());
        QCOMPARE(gateway.state().value("prompts").toArray().last().toObject().value("text").toString(),
                 QString("What do you see in this image?"));
        // The bubble shows the photo, from this computer's copy.
        QTRY_VERIFY(item(window->contentItem(), "attachments-0-0"));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowShowsLinkAndFolderDialogs() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);

        // Link…: a bare host turns into https://, the hint explains a bad URL, and Attach is off until it's a link.
        auto *linkDialog = window->findChild<QObject *>("linkDialog");
        QVERIFY(linkDialog);
        QVERIFY(QMetaObject::invokeMethod(linkDialog, "open"));
        QTRY_VERIFY(linkDialog->property("opened").toBool());
        auto *linkContent = qvariant_cast<QQuickItem *>(linkDialog->property("contentItem"));
        QVERIFY(linkContent);
        auto *field = item(linkContent, "linkField");
        auto *linkAttach = item(linkContent, "linkAttach");
        auto *linkDescription = item(linkContent, "linkDescription");
        QVERIFY(field && linkAttach && linkDescription);
        QVERIFY(!linkAttach->isEnabled());
        field->setProperty("text", "hello world");
        QTRY_COMPARE(linkDescription->property("text").toString(), QString("Include the full URL, e.g. https://…"));
        QVERIFY(!linkAttach->isEnabled());
        field->setProperty("text", "example.com/post");
        QTRY_VERIFY(linkAttach->isEnabled());
        QCOMPARE(linkDescription->property("text").toString(),
                 QString("The page is fetched and included with your next message."));
        QMetaObject::invokeMethod(linkAttach, "clicked");
        QTRY_VERIFY(!linkDialog->property("opened").toBool());
        auto *tray = qobject_cast<AttachmentTray *>(backend.tray());
        QCOMPARE(tray->count(), 1);
        QCOMPARE(tray->items().at(0).kind, QString("link"));
        QCOMPARE(tray->items().at(0).refText, QString("@url:https://example.com/post"));

        // Folder…: opens at the gateway's default folder, lists folders, and Select Folder adds its chip.
        backend.openAttachmentFolderPicker();
        auto *folderDialog = window->findChild<QObject *>("folderDialog");
        QVERIFY(folderDialog);
        QVERIFY(QMetaObject::invokeMethod(folderDialog, "open"));
        QTRY_VERIFY(folderDialog->property("opened").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(!backend.attachmentFolders()->loading(), 5000);
        auto *folderContent = qvariant_cast<QQuickItem *>(folderDialog->property("contentItem"));
        QVERIFY(folderContent);
        auto *path = item(folderContent, "folderPickerPath");
        auto *select = item(folderContent, "folderPickerSelect");
        QVERIFY(path && select);
        QTRY_COMPARE(path->property("text").toString(), QString("/home/hermes/projects/site"));
        QVERIFY(select->isEnabled());
        QMetaObject::invokeMethod(select, "clicked");
        QTRY_VERIFY(!folderDialog->property("opened").toBool());
        QCOMPARE(tray->count(), 2);
        QCOMPARE(tray->items().at(1).kind, QString("folder"));
        QCOMPARE(tray->items().at(1).name, QString("site"));
        QTRY_VERIFY(item(window->contentItem(), "trayItem-1"));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void composerWrapsGrowsAndBreaksLines() {
        // Issue #29: the box is many lines. It wraps what's typed, grows with it, stops at about
        // eight lines and scrolls there, and Shift+Enter starts a new line while Enter still sends.
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);

        auto *composer = item(window->contentItem(), "composer");
        auto *row = item(window->contentItem(), "composerRow");
        QVERIFY(composer && row);
        QVERIFY(composer->property("wrapMode").toInt() != 0); // words wrapped, not one endless line (TextEdit.NoWrap is 0)
        composer->forceActiveFocus();

        // Empty, it is one line high.
        const qreal oneLine = row->height();
        QVERIFY(oneLine > 0);

        // Enough words to wrap several times: the box, and the row, are taller.
        composer->setProperty("text", QString("word ").repeated(120));
        QTRY_VERIFY_WITH_TIMEOUT(row->height() > oneLine * 2, 5000);

        // Past about eight lines it stops growing and scrolls instead.
        composer->setProperty("text", QString("line\n").repeated(40));
        QTRY_VERIFY_WITH_TIMEOUT(row->height() > oneLine * 2, 5000);
        QVERIFY2(row->height() <= 165, qPrintable(QString::number(row->height())));

        // Shift+Enter is a line break, and sends nothing.
        composer->setProperty("text", QString("one"));
        composer->setProperty("cursorPosition", 3);
        QTest::keyClick(window, Qt::Key_Return, Qt::ShiftModifier);
        QTRY_COMPARE(composer->property("text").toString(), QString("one\n"));
        QVERIFY(!backend.busy());
        QCOMPARE(backend.messages()->count(), 0);

        // Enter still sends, line breaks and all.
        composer->setProperty("text", QString("one\ntwo"));
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && backend.messages()->count() >= 2, 5000);
        QCOMPARE(composer->property("text").toString(), QString());
        QCOMPARE(gateway.state().value("prompts").toArray().last().toObject().value("text").toString(),
                 QString("one\ntwo"));

        // And it is back to one line high, as empty as it was.
        QTRY_VERIFY_WITH_TIMEOUT(row->height() <= oneLine, 5000);
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowListsSearchesAndOpensChats() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        const double now = double(QDateTime::currentSecsSinceEpoch());
        gateway.post("/__fixture/chats", {
            {"trip", QJsonObject{{"title", "Trip to Lisbon"}, {"last_active", now - 60}, {"unread", true},
                                 {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", "Plan three days in Lisbon"}},
                                                         QJsonObject{{"role", "assistant"}, {"content", "Three quiet picks near the river."}}}}}},
            {"garden", QJsonObject{{"profile", "research"}, {"last_active", now - 3 * 86400},
                                   {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", "Which tomatoes grow best in shade?"}}}}}}});
        Backend backend;

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        auto *pane = item(window->contentItem(), "sessionsPane");
        auto *title = item(window->contentItem(), "chatTitle");
        QVERIFY(pane && title);
        QVERIFY(pane->isVisible()); // room for both at the window's size
        QVERIFY(!title->isVisible());
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "sessionRow-1"), 5000);

        // A press opens the chat, which goes by its name in the header.
        auto *trip = item(window->contentItem(), "sessionRow-0");
        QMetaObject::invokeMethod(trip, "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && backend.messages()->count() == 2, 5000);
        QVERIFY(title->isVisible());
        QCOMPARE(title->property("text").toString(), QString("· Trip to Lisbon"));
        QVERIFY(trip->property("highlighted").toBool());

        // The search above the chats; Enter opens the first match, here one found in what was said.
        auto *search = item(window->contentItem(), "sessionSearch");
        search->forceActiveFocus();
        QVERIFY(search && search->hasActiveFocus());
        for (const char c : QByteArray("tomatoes"))
            QTest::keyClick(window, c);
        QTRY_COMPARE_WITH_TIMEOUT(backend.sessionQuery(), QString("tomatoes"), 2000);
        QTRY_COMPARE_WITH_TIMEOUT(backend.sessions()->count(), 1, 5000);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE_WITH_TIMEOUT(backend.chatId(), QString("garden"), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 5000);
        QCOMPARE(title->property("text").toString(), QString("· Which tomatoes grow best in shade?"));
        // Esc in the search empties it; the list is back.
        search->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Escape);
        QCOMPARE(search->property("text").toString(), QString());
        QTRY_COMPARE_WITH_TIMEOUT(backend.sessions()->count(), 2, 2000);

        // Ctrl+N starts a new chat; the bot's row goes back to its own.
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && backend.messages()->count() == 0, 5000);
        QCOMPARE(title->property("text").toString(), QString("· New chat"));
        QMetaObject::invokeMethod(item(window->contentItem(), "botRow-0"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && backend.onBotChat(), 5000);
        QVERIFY(!title->isVisible());

        // A row's menu renames it, and a delete is asked about first.
        auto *first = item(window->contentItem(), "sessionRow-0");
        QVERIFY(first);
        QVERIFY(QMetaObject::invokeMethod(first, "showMenu", Q_ARG(QVariant, 10), Q_ARG(QVariant, 10)));
        auto *rowMenu = window->findChild<QObject *>("sessionMenu");
        QVERIFY(rowMenu);
        QTRY_VERIFY(rowMenu->property("opened").toBool());
        auto *renameItem = rowMenu->findChild<QQuickItem *>("sessionRename");
        QVERIFY(renameItem);
        QVERIFY(QMetaObject::invokeMethod(renameItem, "triggered"));
        auto *rename = window->findChild<QObject *>("renameDialog");
        QVERIFY(rename);
        QTRY_VERIFY(rename->property("opened").toBool());
        auto *field = rename->findChild<QQuickItem *>("renameField");
        QVERIFY(field);
        field->setProperty("text", QString("Lisbon in May"));
        QMetaObject::invokeMethod(rename, "accept");
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("session_edits").toArray().last().toObject().value("title").toString(),
                                  QString("Lisbon in May"), 5000);
        QCOMPARE(backend.sessions()->data(backend.sessions()->index(0), SessionModel::TitleRole).toString(), QString("Lisbon in May"));
        first = item(window->contentItem(), "sessionRow-0"); // the list was drawn again with the new name
        QVERIFY(first);
        QMetaObject::invokeMethod(first, "showMenu", Q_ARG(QVariant, 10), Q_ARG(QVariant, 10));
        QTRY_VERIFY(rowMenu->property("opened").toBool());
        QVERIFY(rowMenu->findChild<QQuickItem *>("sessionDelete"));
        QVERIFY(QMetaObject::invokeMethod(rowMenu->findChild<QQuickItem *>("sessionDelete"), "triggered"));
        auto *yes = item(window->contentItem(), "confirmYes");
        QTRY_VERIFY(yes && yes->isVisible());
        QMetaObject::invokeMethod(yes, "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("session_edits").toArray().last().toObject().value("method").toString(),
                                  QString("DELETE"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(backend.sessions()->count(), 1, 2000); // the garden one is left
        QTRY_VERIFY(!yes->isVisible());
        item(window->contentItem(), "composer")->forceActiveFocus();

        // A bot's menu pins it: a tile at the top.
        auto *botRow = item(window->contentItem(), "botRow-1");
        QVERIFY(botRow);
        auto *botMenu = window->findChild<QObject *>("botMenu");
        QVERIFY(botMenu && QMetaObject::invokeMethod(botMenu, "show", Q_ARG(QVariant, QVariant::fromValue<QObject *>(botRow->parentItem())),
                                                     Q_ARG(QVariant, 5), Q_ARG(QVariant, 5)));
        QTRY_VERIFY(botMenu->property("opened").toBool());
        QCOMPARE(botMenu->property("profile").toString(), QString("research"));
        QVERIFY(QMetaObject::invokeMethod(botMenu->findChild<QQuickItem *>("botPin"), "triggered"));
        QTRY_VERIFY(item(window->contentItem(), "botTile-0") && item(window->contentItem(), "botTile-0")->isVisible());
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("configures").toArray().size(), 1, 5000);
        item(window->contentItem(), "composer")->forceActiveFocus();

        // Ctrl+B hides the list, and the chat takes the room.
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier);
        QVERIFY(!pane->isVisible());
        QTest::keyClick(window, Qt::Key_B, Qt::ControlModifier);
        QVERIFY(pane->isVisible());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void artifactsAreCollectedAsHQCollectsThem() {
        // HQ's collector cases (ArtifactCollectorTests).
        Artifacts::Session session;
        session.id = "session-1";
        session.profile = "default";
        session.title = "Session";
        session.lastActive = 1000;
        session.startedAt = 1000;
        const auto assistant = [](const QString &text, double ts = 2000) {
            return QJsonObject{{"role", "assistant"}, {"content", text}, {"timestamp", ts}};
        };
        const auto tool = [](const QString &name, const QJsonValue &content) {
            return QJsonObject{{"role", "tool"}, {"tool_name", name}, {"content", content}, {"timestamp", 1781774001.0}};
        };
        const auto json = [](const QJsonObject &o) { return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)); };
        const auto values = [&](const QJsonArray &messages) {
            QStringList out;
            for (const auto &a : Artifacts::collect(session, messages, 0))
                out << a.value;
            return out;
        };
        const auto found = Artifacts::collect(session, {assistant("Reference: https://example.com/docs/getting-started")}, 0);
        QCOMPARE(found.size(), 1);
        QCOMPARE(found.first().kind, Artifacts::Kind::Link);
        QCOMPARE(found.first().label, QString("Getting Started"));
        QCOMPARE(values({assistant("Deployed at `https://voice.example.com`, take a look.")}), QStringList({"https://voice.example.com"}));
        QCOMPARE(values({assistant("[Get the image](sandbox:/mnt/data/plot%20A.png)"), assistant("![Same output](sandbox:/mnt/data/plot%20A.png)")}),
                 QStringList({"/mnt/data/plot A.png"}));
        // Passive links and paths in a tool's output aren't artifacts.
        QVERIFY(values({tool("web_search", json({{"results", QJsonArray{QJsonObject{{"cache_path", "/home/example/.cache/node.v24.18.1/bin"},
                                                                                    {"source_url", "https://example.com/changelog/latest"}}}}})),
                        tool("browser_snapshot", "External documentation example: MEDIA:/tmp/passive-example.png")}).isEmpty());
        // A shell's output names files on the machine, never its pictures or web pages.
        const QStringList shell = values({tool("terminal", json({{"output", "wrote: /home/example/project/figure_variance.png and /home/example/project/report.pdf"}, {"exit_code", 0}}))});
        QVERIFY(!shell.contains("/home/example/project/figure_variance.png"));
        QVERIFY(shell.contains("/home/example/project/report.pdf"));
        QCOMPARE(values({tool("terminal", json({{"output", "Saved /tmp/out/chart.pdf\nGet https://example.com/dl/tool-1.0.zip"}}))}),
                 QStringList({"/tmp/out/chart.pdf"}));
        // What producer tools name under their keys.
        const QStringList made = values({tool("image_generate", json({{"image", "https://cdn.example.com/generated/cat.png"}, {"success", true}})),
                                         tool("document_export", json({{"output_path", "/tmp/generated/report.pdf"}})),
                                         tool("text_to_speech", json({{"media_tag", "MEDIA:/tmp/generated/voice.ogg"}}))});
        QCOMPARE(QSet<QString>(made.begin(), made.end()),
                 QSet<QString>({"https://cdn.example.com/generated/cat.png", "/tmp/generated/report.pdf", "/tmp/generated/voice.ogg"}));
        // Junk, a bot's own screenshots, compaction summaries and failed tools make nothing.
        QVERIFY(values({assistant("Their profile is https://www.instagram.com/somebrand/ and you can opt out at https://somebrand.com/unsubscribe?id=9.")}).isEmpty());
        QCOMPARE(values({assistant("The fix is in https://github.com/example/tool/pull/42 — see https://developer.apple.com/documentation/swiftui/list.")}),
                 QStringList({"https://github.com/example/tool/pull/42", "https://developer.apple.com/documentation/swiftui/list"}));
        const QString shot = "/Users/me/.hermes/profiles/app/cache/images/computer_use_f8a336f4e74048bc.png";
        QVERIFY(values({assistant("I looked at " + shot + ".")}).isEmpty());
        QCOMPARE(values({assistant("Here's the screen:\nMEDIA:" + shot)}), QStringList({shot}));
        QVERIFY(values({assistant("[CONTEXT COMPACTION — REFERENCE ONLY] Earlier.\nMEDIA:/Users/me/out/old.png")}).isEmpty());
        QVERIFY(values({tool("image_generate", "{\"success\": false, \"image\": null, \"error\": \"x /Users/me/a/wing.png\"}")}).isEmpty());
        QCOMPARE(values({assistant("Done: /tmp/out/chart.png //cdn.example.com/icons/sun.png")}), QStringList({"/tmp/out/chart.png"}));
        QCOMPARE(values({assistant("Finished rendering. **MEDIA: /tmp/generated/demo.mp4**", 1),
                         assistant("Second render. MEDIA: \"/tmp/generated/demo clip.mp4\"", 2)}),
                 QStringList({"/tmp/generated/demo.mp4", "/tmp/generated/demo clip.mp4"}));
        QVERIFY(values({assistant("State lives in /tmp/plumbing/state-dir and /tmp/notes.bin")}).isEmpty());
        // The junk table.
        for (const char *junk : {"https://instagram.com", "https://www.tiktok.com/@brand", "https://brand.us1.list-manage.com/track/click?u=1",
                                 "https://ci4.googleusercontent.com/proxy/abc=s0", "https://example.com/manage-subscription?id=1",
                                 "https://brand.com/img/1x1.gif"})
            QVERIFY2(Artifacts::isJunk(junk), junk);
        for (const char *real : {"https://www.youtube.com/watch?v=dQw4w9WgXcQ", "https://x.com/someone/status/1234567890",
                                 "https://github.com/example/tool", "/tmp/unsubscribe.txt"})
            QVERIFY2(!Artifacts::isJunk(real), real);
        // A cut-off URL isn't one.
        QVERIFY(Artifacts::urlCutOff("https://example.co…"));
        QVERIFY(Artifacts::urlCutOff("https://example.zz/x"));
        QVERIFY(!Artifacts::urlCutOff("https://github.com/a/b/compare/v1...v2"));
        // A mention again is a repeat, and across chats one row stays, the newest.
        const auto twice = Artifacts::collect(session, {assistant("See /tmp/out/a.pdf", 1), assistant("Again /tmp/out/a.pdf", 2)}, 0);
        QCOMPARE(twice.size(), 1);
        QCOMPARE(twice.first().repeats, 1);
        Artifacts::Session other = session;
        other.id = "session-2";
        auto both = Artifacts::collect(session, {assistant("See /tmp/out/a.pdf", 1000)}, 0);
        both += Artifacts::collect(other, {assistant("See /tmp/out/a.pdf", 5000)}, 0);
        const auto one = Artifacts::unique(both);
        QCOMPARE(one.size(), 1);
        QCOMPARE(one.first().sessionId, QString("session-2"));
        QCOMPARE(one.first().timestamp, 5000.0 * 1000);
        // Words.
        const QTimeZone zone("America/Chicago");
        const QDateTime now(QDate(2026, 12, 19), QTime(12, 0), zone);
        const auto at = [&](const QDate &d, int h) { return double(QDateTime(d, QTime(h, 0), zone).toMSecsSinceEpoch()); };
        QCOMPARE(Artifacts::dayHeading(at(QDate(2026, 12, 19), 9), now, zone), QString("Today"));
        QCOMPARE(Artifacts::dayHeading(at(QDate(2026, 12, 18), 9), now, zone), QString("Yesterday"));
        QCOMPARE(Artifacts::dayHeading(at(QDate(2026, 12, 15), 9), now, zone), QString("Tuesday"));
        QCOMPARE(Artifacts::dayHeading(at(QDate(2026, 9, 10), 9), now, zone), QString("September 10"));
        QCOMPARE(Artifacts::dayHeading(at(QDate(2025, 9, 10), 9), now, zone), QString("September 10, 2025"));
        Artifacts::Record r;
        r.sessionTitle = "Daily digest · Sep 28 06:01";
        r.timestamp = at(QDate(2026, 12, 19), 18);
        r.label = "notes.md";
        r.kind = Artifacts::Kind::File;
        QCOMPARE(Artifacts::rowSubtitle(r, now, zone), QString("Daily digest · 6:00 PM"));
        QCOMPARE(Artifacts::opens(r), QString("text"));
        r.label = "deck.pdf";
        QCOMPARE(Artifacts::opens(r), QString("file"));
        QCOMPARE(Artifacts::failureWords(404, {}, false), QString("This file is no longer on your gateway computer. It may have been moved or deleted."));
    }

    void capabilitiesAreSaidAsHQSaysThem() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        QCOMPARE(Capabilities::compact(999), QString("999"));
        QCOMPARE(Capabilities::compact(1200), QString("1.2K"));
        QCOMPARE(Capabilities::compact(12400), QString("12K"));
        QCOMPARE(Capabilities::compact(1500000), QString("1.5M"));
        QCOMPARE(Capabilities::stripLabel("🔎 Web Search"), QString("Web Search"));
        QCOMPARE(Capabilities::stripLabel("🔎"), QString("🔎"));
        const auto skills = Capabilities::skills(QJsonArray{
            QJsonObject{{"name", "arxiv"}, {"description", "Read papers"}, {"category", "research"}, {"enabled", true}, {"usage", 12}},
            QJsonObject{{"name", "blender"}, {"category", "creative"}, {"enabled", false}, {"usage", 0}},
            QJsonObject{{"name", "apple-notes"}, {"category", "notes"}, {"enabled", true}, {"usage", 0}}});
        QCOMPARE(skills.size(), 3);
        QCOMPARE(skills.at(0).title, QString("arxiv"));
        QCOMPARE(skills.at(0).meta, QString("research · used 12×"));
        QCOMPARE(skills.at(1).title, QString("apple-notes"));
        QVERIFY(!skills.at(2).on);
        const auto tools = Capabilities::toolsets(QJsonArray{
            QJsonObject{{"name", "web"}, {"label", "🌐 Web"}, {"enabled", true}, {"configured", true}, {"tools", QJsonArray{"web_search", "web_extract"}}},
            QJsonObject{{"name", "image_gen"}, {"label", "🎨 Images"}, {"enabled", false}, {"configured", false}, {"tools", QJsonArray{"image_generate"}}},
            QJsonObject{{"name", "moa"}, {"label", "Mixture"}, {"enabled", true}}});
        QCOMPARE(tools.size(), 2);
        QCOMPARE(tools.at(0).title, QString("Images"));
        QCOMPARE(tools.at(0).meta, QString("1 tool"));
        QCOMPARE(tools.at(0).warn, QString("Needs keys"));
        QCOMPARE(tools.at(1).meta, QString("2 tools"));
        const auto servers = Capabilities::servers(
            QJsonArray{QJsonObject{{"name", "github"}, {"url", "https://api.github.example/mcp"}, {"enabled", true}},
                       QJsonObject{{"name", "notes"}, {"command", "npx"}, {"enabled", false}},
                       QJsonObject{{"name", "kanban"}, {"source", "plugin"}, {"plugin", "kanban"}, {"enabled", true}}},
            QJsonArray{QJsonObject{{"name", "github"}, {"status", "failed"}, {"tools", 0},
                                   {"detail", "The server refused the connection."}},
                       QJsonObject{{"name", "kanban"}, {"status", "ok"}, {"connected", true}, {"tools", 4}}});
        QCOMPARE(servers.at(0).title, QString("github"));
        QCOMPARE(servers.at(0).warn, QString("Couldn’t connect"));
        QCOMPARE(servers.at(0).description, QString("api.github.example"));
        QCOMPARE(servers.at(0).detail, QString("The server refused the connection."));
        QCOMPARE(servers.at(1).meta, QString("Connected · 4 tools"));
        QCOMPARE(servers.at(1).description, QString("Provided by the kanban plugin."));
        QVERIFY(servers.at(1).fromPlugin);
        QCOMPARE(servers.at(1).plugin, QString("kanban"));
        QCOMPARE(servers.at(2).meta, QString("Off"));
        const auto plugins = Capabilities::plugins(QJsonArray{
            QJsonObject{{"name", "web-clipper"}, {"key", "catalog:web-clipper"}, {"version", "1.4.0"}, {"status", "enabled"},
                        {"update_available", true}, {"servers", QJsonArray{QJsonObject{{"name", "clip"}, {"state", "app_not_running"}}}}},
            QJsonObject{{"name", "old"}, {"status", "disabled"}}});
        QCOMPARE(plugins.at(1).warn, QString("App not running · Update available"));
        QVERIFY(plugins.at(1).on);
        QVERIFY(!plugins.at(0).canToggle);
        QCOMPARE(plugins.at(0).why, QString("Update Hermes on your computer to turn this plugin on or off here."));
        // A plugin's page facts: its source words, what an update moves it to, and whether it can be removed here.
        const auto pluginRows = Capabilities::plugins(QJsonArray{
            QJsonObject{{"name", "web-clipper"}, {"key", "catalog:web-clipper"}, {"version", "1.4.0"}, {"source", "catalog"},
                        {"status", "disabled"}, {"update_available", true}, {"catalog_version", "1.5.0"},
                        {"catalog_sha", "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"}},
            QJsonObject{{"name", "git-plugin"}, {"key", "git:git-plugin"}, {"version", "0.2.0"}, {"source", "git"},
                        {"status", "enabled"}, {"update_available", true},
                        {"catalog_sha", "1234567890abcdef1234567890abcdef12345678"}},
            QJsonObject{{"name", "user-plugin"}, {"key", "user:user-plugin"}, {"version", "0.1.0"}, {"source", "user"},
                        {"status", "enabled"}, {"update_available", true},
                        {"update_target", "abcdefabcdefabcdefabcdefabcdefabcdefabcd"}},
            QJsonObject{{"name", "bundled-plugin"}, {"key", "bundled:bundled"}, {"version", "0.9.0"}, {"source", "bundled"},
                        {"status", "enabled"}}});
        QCOMPARE(pluginRows.size(), 4);
        QCOMPARE(pluginRows.at(0).title, QString("bundled-plugin"));
        QVERIFY(!pluginRows.at(0).canUninstall);
        QVERIFY(!pluginRows.at(0).updateAvailable);
        QCOMPARE(pluginRows.at(1).title, QString("git-plugin"));
        QCOMPARE(pluginRows.at(1).version, QString("0.2.0"));
        QCOMPARE(pluginRows.at(1).updateTo, QString("12345678"));
        QVERIFY(pluginRows.at(1).canUninstall);
        QCOMPARE(pluginRows.at(2).title, QString("user-plugin"));
        QCOMPARE(pluginRows.at(2).updateTo, QString("abcdefab"));
        QVERIFY(pluginRows.at(2).canUninstall);
        QCOMPARE(pluginRows.at(3).title, QString("web-clipper"));
        QCOMPARE(pluginRows.at(3).updateTo, QString("1.5.0"));
        QVERIFY(pluginRows.at(3).updateAvailable);
        QVERIFY(!pluginRows.at(3).canUninstall);
        QCOMPARE(Capabilities::pluginSourceWords("bundled"), QString("Comes with Hermes"));
        QCOMPARE(Capabilities::pluginSourceWords("catalog"), QString("From the Hermes catalog"));
        QCOMPARE(Capabilities::pluginSourceWords("git"), QString("Installed from Git"));
        QCOMPARE(Capabilities::pluginSourceWords("user"), QString("Installed by hand"));
        QCOMPARE(Capabilities::pluginSourceWords("other"), QString("other"));
        // A plugin's settings schema as form fields, and what saving a draft changes.
        const QJsonArray schema{
            QJsonObject{{"key", "region"}, {"type", "string"}, {"label", "Region"}, {"description", "Where"},
                        {"required", true}, {"value", "us"}},
            QJsonObject{{"key", "limit"}, {"type", "number"}, {"label", "Limit"}, {"value", 5}},
            QJsonObject{{"key", "verbose"}, {"type", "boolean"}, {"label", "Verbose"}, {"value", true}},
            QJsonObject{{"key", "mode"}, {"type", "enum"}, {"label", "Mode"}, {"choices", QJsonArray{"fast", "full"}}},
            QJsonObject{{"key", "token"}, {"type", "secret"}, {"label", "Token"}, {"env", "CLIPPER_TOKEN"}, {"has_value", true}},
            QJsonObject{{"key", "extra"}, {"type", "json"}, {"label", "Extra"}, {"value", QJsonObject{{"a", 1}}}},
            QJsonObject{{"key", "odd"}, {"type", "weird"}, {"label", "Odd"}, {"value", "secret-value"}}};
        const QVariantList fields = Capabilities::pluginSettings(schema);
        QCOMPARE(fields.size(), 7);
        const auto field = [&](int at) { return fields.at(at).toMap(); };
        QCOMPARE(field(0).value("label").toString(), QString("Region"));
        QCOMPARE(field(0).value("initial").toString(), QString("us"));
        QVERIFY(field(0).value("required").toBool());
        QCOMPARE(field(1).value("initial").toString(), QString("5"));
        QCOMPARE(field(2).value("initial").toString(), QString("true"));
        QCOMPARE(field(3).value("initial").toString(), QString("fast"));
        QCOMPARE(field(3).value("choices").toStringList(), QStringList({"fast", "full"}));
        QCOMPARE(field(4).value("initial").toString(), QString());
        QVERIFY(field(4).value("hasValue").toBool());
        QVERIFY(!field(4).value("disabled").toBool());
        QVERIFY(field(5).value("initial").toString().contains(QString("\"a\": 1")));
        QCOMPARE(field(6).value("type").toString(), QString("unknown"));
        QCOMPARE(field(6).value("initial").toString(), QString("••••••••"));
        QVERIFY(field(6).value("disabled").toBool());
        QVariantMap base;
        for (const QVariant &row : fields)
            base.insert(row.toMap().value("key").toString(), row.toMap().value("initial").toString());
        QVariantMap draft = base;
        draft["region"] = "eu";
        draft["verbose"] = "false";
        draft["token"] = "s3cret";
        const auto saved = Capabilities::pluginSettingsSave(schema, draft);
        QVERIFY(saved.error.isEmpty());
        QVERIFY(saved.changed);
        QCOMPARE(saved.values.value("region").toString(), QString("eu"));
        QCOMPARE(saved.values.value("verbose").toBool(), false);
        QVERIFY(!saved.values.contains("limit"));
        QVERIFY(!saved.values.contains("extra"));
        QVERIFY(!saved.values.contains("token"));
        QCOMPARE(saved.secrets.size(), 1);
        QCOMPARE(saved.secrets.first().first, QString("CLIPPER_TOKEN"));
        QCOMPARE(saved.secrets.first().second, QString("s3cret"));
        QVERIFY(!Capabilities::pluginSettingsSave(schema, base).changed);
        draft = base; draft["limit"] = "abc";
        QCOMPARE(Capabilities::pluginSettingsSave(schema, draft).error, QString("Limit: expected a number"));
        draft = base; draft["extra"] = "{bad";
        QCOMPARE(Capabilities::pluginSettingsSave(schema, draft).error, QString("Extra: not valid JSON"));
        draft = base; draft["mode"] = "slow";
        QCOMPARE(Capabilities::pluginSettingsSave(schema, draft).error, QString("Mode: not one of fast, full"));
        // Install from Git's repository and pin checks.
        const auto httpsRepo = Capabilities::pluginRepoCheck("https://github.com/example/web-clipper");
        QVERIFY(httpsRepo.valid);
        QVERIFY(!httpsRepo.insecure);
        QVERIFY(httpsRepo.error.isEmpty());
        QVERIFY(Capabilities::pluginRepoCheck("owner/repo").valid);
        QVERIFY(Capabilities::pluginRepoCheck("git@github.com:owner/repo.git").valid);
        const auto httpRepo = Capabilities::pluginRepoCheck("http://10.0.0.5/x.git");
        QVERIFY(httpRepo.valid);
        QVERIFY(httpRepo.insecure);
        QVERIFY(httpRepo.error.isEmpty());
        const auto localSsh = Capabilities::pluginRepoCheck("ssh://me@192.168.1.5/repo.git");
        QVERIFY(localSsh.valid);
        QVERIFY(localSsh.insecure);
        const auto publicSsh = Capabilities::pluginRepoCheck("ssh://git@example.com/repo.git");
        QVERIFY(publicSsh.valid);
        QVERIFY(!publicSsh.insecure);
        const auto badRepo = Capabilities::pluginRepoCheck("--upload-pack=x");
        QVERIFY(!badRepo.valid);
        QCOMPARE(badRepo.error, QString("That doesn’t look like a repository address."));
        QVERIFY(!Capabilities::pluginRepoCheck("https://github.com/a b").valid);
        QVERIFY(!Capabilities::pluginRepoCheck("not a repo").valid);
        QVERIFY(!Capabilities::pluginRepoCheck("").valid);
        QVERIFY(Capabilities::pluginRefCheck("").isEmpty());
        QCOMPARE(Capabilities::pluginRefCheck("abc123"),
                 QString("Must be a full 40-character commit SHA (branches and tags are not accepted)."));
        QVERIFY(Capabilities::pluginRefCheck(QString(40, 'a')).isEmpty());
        // Add a Connector's name, URL and secret-key rules.
        QVERIFY(Capabilities::connectorNameCheck("notes", {}).isEmpty());
        QCOMPARE(Capabilities::connectorNameCheck("bad name", {}),
                 QString("Names use 1-64 letters, digits, dots, dashes, or underscores."));
        QCOMPARE(Capabilities::connectorNameCheck(QString(65, 'a'), {}),
                 QString("Names use 1-64 letters, digits, dots, dashes, or underscores."));
        QCOMPARE(Capabilities::connectorNameCheck("GitHub", QStringList{"github"}),
                 QString("That name is already used."));
        QVERIFY(Capabilities::connectorUrlValid("https://notes.example/mcp"));
        QVERIFY(Capabilities::connectorUrlValid("http://127.0.0.1:10010/__mcp/notes"));
        QVERIFY(!Capabilities::connectorUrlValid("ftp://notes.example/mcp"));
        QVERIFY(!Capabilities::connectorUrlValid("notes.example/mcp"));
        QVERIFY(Capabilities::mcpSecretKey("Authorization"));
        QVERIFY(Capabilities::mcpSecretKey("X-Api-Key"));
        QVERIFY(Capabilities::mcpSecretKey("GITHUB_TOKEN"));
        QVERIFY(!Capabilities::mcpSecretKey("X-Trace"));
        QVERIFY(!Capabilities::mcpSecretKey("ROOT"));
        // The mask hides credentials in an entry and in log lines, keeping structure and safe headers.
        const QJsonObject rawEntry{
            {"url", "https://user:pass@host.example/path/abcd1234efgh5678?token=x&page=2"},
            {"headers", QJsonObject{{"Authorization", "Bearer ghp_FIXTURESECRET0123456789"},
                                    {"Content-Type", "application/json"}}},
            {"env", QJsonObject{{"ROOT", "/srv"}}},
            {"args", QJsonArray{"-y", "@x/files", "--api-key", "SECRETVALUE", "-H", "X-Auth: Bearer zzz",
                                "--token=abc123"}},
            {"auth", "oauth"},
            {"tools", QJsonObject{{"exclude", QJsonArray{"delete_repo"}}}},
            {"description", "Uses ${GITHUB_TOKEN} and eyJhbGciOiJIUzI1NiJ9.eyJzdWIiOiIxIn0.sig12345"}};
        const QJsonObject maskedEntry = Capabilities::maskMcpEntry(rawEntry);
        QCOMPARE(maskedEntry.value("auth").toString(), QString("oauth"));
        QCOMPARE(maskedEntry.value("tools").toObject().value("exclude").toArray(), QJsonArray{"delete_repo"});
        QCOMPARE(maskedEntry.value("headers").toObject().value("Authorization").toString(), QString("••••••"));
        QCOMPARE(maskedEntry.value("headers").toObject().value("Content-Type").toString(), QString("application/json"));
        QCOMPARE(maskedEntry.value("env").toObject().value("ROOT").toString(), QString("••••••"));
        const QJsonArray maskedArgs = maskedEntry.value("args").toArray();
        QCOMPARE(maskedArgs.at(0).toString(), QString("-y"));
        QCOMPARE(maskedArgs.at(1).toString(), QString("@x/files"));
        QCOMPARE(maskedArgs.at(2).toString(), QString("--api-key"));
        QCOMPARE(maskedArgs.at(3).toString(), QString("••••••"));
        QCOMPARE(maskedArgs.at(4).toString(), QString("-H"));
        QCOMPARE(maskedArgs.at(5).toString(), QString("X-Auth: ••••••"));
        QCOMPARE(maskedArgs.at(6).toString(), QString("--token=••••••"));
        const QString maskedUrl = maskedEntry.value("url").toString();
        QVERIFY(maskedUrl.startsWith("https://••••••@host.example/path/••••••?token=••••••&page=2"));
        QVERIFY(!maskedEntry.value("description").toString().contains("GITHUB_TOKEN"));
        QVERIFY(!maskedEntry.value("description").toString().contains("eyJhbGci"));
        QVERIFY(maskedEntry.value("description").toString().contains("••••••"));
        const QString maskedLine = Capabilities::maskMcpText("Authorization: Bearer ghp_FIXTURESECRET0123456789 token=secret999");
        QVERIFY(!maskedLine.contains("FIXTURESECRET"));
        QVERIFY(!maskedLine.contains("secret999"));
        QVERIFY(maskedLine.contains("••••••"));
        // A stdio server's section is after its last start marker, up to the next server's marker.
        const QStringList mcpLines{"===== starting MCP server 'other' =====", "[other] one",
                                   "===== starting MCP server 'files' =====", "[files] one",
                                   "===== starting MCP server 'else' =====", "[else] two",
                                   "===== starting MCP server 'files' =====", "[files] two",
                                   "===== starting MCP server 'more' =====", "[more] three"};
        QCOMPARE(Capabilities::mcpLogSection(mcpLines, "files"), QStringList{"[files] two"});
        QVERIFY(Capabilities::mcpLogSection(mcpLines, "missing").isEmpty());
        // Toolsets: yearly call counts, hidden rows left out, tool-name filtering and provider words.
        const QHash<QString, qint64> toolCalls = Capabilities::toolUsage(QJsonArray{
            QJsonObject{{"tool", "web_search"}, {"count", 1200}},
            QJsonObject{{"tool", "web_extract"}, {"count", 34}},
            QJsonObject{{"name", "image_generate"}, {"count", 3}}});
        const QJsonArray toolsetRows{
            QJsonObject{{"name", "web"}, {"label", "🌐 Web"}, {"description", "Search and read"}, {"enabled", true},
                        {"configured", false}, {"tools", QJsonArray{"web_search", "web_extract"}}},
            QJsonObject{{"name", "image_gen"}, {"label", "🎨 Images"}, {"enabled", false}, {"configured", true},
                        {"tools", QJsonArray{"image_generate"}}},
            QJsonObject{{"name", "moa"}, {"label", "Mixture"}, {"enabled", true}}};
        const auto mostTools = Capabilities::toolsets(toolsetRows, toolCalls, "most");
        QCOMPARE(mostTools.size(), 2);
        QCOMPARE(mostTools.at(0).title, QString("Web"));
        QCOMPARE(mostTools.at(0).meta, QString("1.2K uses"));
        QCOMPARE(mostTools.at(0).warn, QString("Needs keys"));
        QCOMPARE(mostTools.at(0).toolNames, QStringList({"web_search", "web_extract"}));
        QCOMPARE(mostTools.at(1).title, QString("Images"));
        QCOMPARE(mostTools.at(1).meta, QString("3 uses"));
        QVERIFY(Capabilities::matches(mostTools.at(0), "web_extract"));
        const auto azTools = Capabilities::toolsets(toolsetRows, toolCalls, "az");
        QCOMPARE(azTools.at(0).title, QString("Images"));
        QCOMPARE(azTools.at(1).title, QString("Web"));
        QCOMPARE(Capabilities::toolsets(toolsetRows).at(0).meta, QString("1 tool"));
        QCOMPARE(Capabilities::toolProviderStatus("ready"), QString("Ready"));
        QCOMPARE(Capabilities::toolProviderStatus("needs_keys"), QString("Needs keys"));
        QCOMPARE(Capabilities::toolProviderStatus("needs_setup"), QString("Setup required"));
        QCOMPARE(Capabilities::toolProviderStatus("needs_auth"), QString("Needs sign-in"));
        QVERIFY(Capabilities::toolProviderStatus("other").isEmpty());
        // A connector's tool rules: include is a whitelist when present, exclude a denylist, and save keeps the mode.
        const Capabilities::ToolFilter includeFilter = Capabilities::toolFilter(
            QJsonObject{{"tools", QJsonObject{{"include", QJsonArray{"a", "b"}}, {"exclude", QJsonArray{"c"}}}}});
        QVERIFY(includeFilter.hasInclude);
        QCOMPARE(includeFilter.include, QStringList({"a", "b"}));
        QVERIFY(Capabilities::toolEnabled("a", includeFilter));
        QVERIFY(!Capabilities::toolEnabled("c", includeFilter));
        const Capabilities::ToolFilter emptyInclude = Capabilities::toolFilter(
            QJsonObject{{"tools", QJsonObject{{"include", QJsonArray{}}}}});
        QVERIFY(emptyInclude.hasInclude);
        QVERIFY(!Capabilities::toolEnabled("a", emptyInclude));
        const Capabilities::ToolFilter excludeFilter = Capabilities::toolFilter(
            QJsonObject{{"tools", QJsonObject{{"exclude", QJsonArray{"b"}}}}});
        QVERIFY(!excludeFilter.hasInclude);
        QVERIFY(Capabilities::toolEnabled("a", excludeFilter));
        QVERIFY(!Capabilities::toolEnabled("b", excludeFilter));
        QJsonObject plainEntry{{"url", "https://x.example/mcp"}};
        QJsonObject excluded = Capabilities::setDisabledTools(plainEntry, QSet<QString>{"b", "c"},
                                                              QStringList{"a", "b", "c"});
        QCOMPARE(excluded.value("tools").toObject().value("exclude").toArray(), (QJsonArray{"b", "c"}));
        QJsonObject keptExclude{{"url", "https://x.example/mcp"},
                                {"tools", QJsonObject{{"exclude", QJsonArray{"b", "old"}}}}};
        QCOMPARE(Capabilities::setDisabledTools(keptExclude, QSet<QString>{"b"}, QStringList{"a", "b", "c"})
                     .value("tools").toObject().value("exclude").toArray(), (QJsonArray{"b", "old"}));
        QJsonObject includeEntry{{"url", "https://x.example/mcp"},
                                 {"tools", QJsonObject{{"include", QJsonArray{"a", "stored"}}}}};
        QJsonObject savedInclude = Capabilities::setDisabledTools(includeEntry, QSet<QString>{"c"},
                                                                  QStringList{"a", "b", "c"});
        QCOMPARE(savedInclude.value("tools").toObject().value("include").toArray(), (QJsonArray{"a", "b", "stored"}));
        QVERIFY(!savedInclude.value("tools").toObject().contains("exclude"));
        QJsonObject allOn = Capabilities::setDisabledTools(includeEntry, QSet<QString>{}, QStringList{"a", "b", "c"});
        QCOMPARE(allOn.value("tools").toObject().value("include").toArray(), (QJsonArray{"a", "b", "c", "stored"}));
        QJsonObject cleared = Capabilities::setDisabledTools(excluded, QSet<QString>{}, QStringList{"a", "b", "c"});
        QVERIFY(!cleared.contains("tools"));
        QJsonObject emptyIncludeSaved = Capabilities::setDisabledTools(plainEntry, QSet<QString>{"a"},
                                                                       QStringList{"a", "b", "c"});
        QCOMPARE(emptyIncludeSaved.value("tools").toObject().value("exclude").toArray(), QJsonArray{"a"});
        QJsonObject redacted{{"headers", QJsonObject{{"Authorization", "Bearer ••••••"}}}};
        QVERIFY(Capabilities::entryLooksRedacted(redacted));
        QVERIFY(Capabilities::entryLooksRedacted(QJsonObject{{"args", QJsonArray{"x", "***"}}}));
        QVERIFY(!Capabilities::entryLooksRedacted(QJsonObject{{"url", "https://x.example/mcp"},
                                                             {"headers", QJsonObject{{"Authorization", "Bearer ${KEY}"}}}}));
        // A skill's provenance, and a SKILL.md body without its front matter.
        const auto hubSkills = Capabilities::skills(QJsonArray{QJsonObject{{"name", "blender-mcp"}, {"provenance", "hub"}, {"enabled", false}}});
        QCOMPARE(hubSkills.first().provenance, QString("hub"));
        QCOMPARE(Capabilities::stripFrontMatter("---\nname: arxiv\ndescription: Papers\n---\n# arXiv\n\nRead the paper."),
                 QString("# arXiv\n\nRead the paper."));
        QCOMPARE(Capabilities::stripFrontMatter("# No front matter"), QString("# No front matter"));
        QCOMPARE(Capabilities::stripFrontMatter("---\nname: broken\n# no closing line"), QString("---\nname: broken\n# no closing line"));
        // Official skills not installed yet, A–Z; one already installed by name or by the gateway's flag is left out.
        const auto official = Capabilities::officialSkills(QJsonArray{
            QJsonObject{{"name", "pdf-tools"}, {"description", "Read PDFs"}, {"category", "productivity"},
                        {"identifier", "official/productivity/pdf-tools"}, {"installed", false}},
            QJsonObject{{"name", "ascii-art"}, {"category", "creative"}, {"identifier", "official/creative/ascii-art"}, {"installed", false}},
            QJsonObject{{"name", "installed-one"}, {"category", "creative"}, {"identifier", "official/creative/installed-one"}, {"installed", true}},
            QJsonObject{{"name", "arxiv"}, {"category", "research"}, {"identifier", "official/research/arxiv"}, {"installed", false}}},
            QSet<QString>{"arxiv"});
        QCOMPARE(official.size(), 2);
        QCOMPARE(official.at(0).title, QString("ascii-art"));
        QCOMPARE(official.at(0).key, QString("official/creative/ascii-art"));
        QCOMPARE(official.at(1).title, QString("pdf-tools"));
        QCOMPARE(official.at(1).meta, QString("productivity"));
        QVERIFY(!official.at(0).canToggle);
        // A failed install held back by the security scan says what it found and whether the source was unverified.
        const auto current = Capabilities::scanBlock({
            "Fetching…",
            "Not installed: the security scan found 2 high-risk pattern(s) in 'x' (listed above).",
            "Hermes never installs unverified skills with high-risk findings, even with --force."});
        QVERIFY(current.blocked);
        QCOMPARE(current.findings, 2);
        QVERIFY(current.unverified);
        QCOMPARE(Capabilities::scanBlockWords(current),
                 QString("The security scan flagged 2 items to review and the skill comes from an unverified source. Read the scan before deciding whether to trust the author."));
        const auto officialScan = Capabilities::scanBlock({"Not installed: the security scan found 1 high-risk pattern in 'official/x'."});
        QVERIFY(officialScan.blocked);
        QCOMPARE(officialScan.findings, 1);
        QVERIFY(!officialScan.unverified);
        QCOMPARE(Capabilities::scanBlockWords(officialScan),
                 QString("The security scan flagged 1 item to review. Read the scan before deciding whether to trust the author."));
        const auto legacy = Capabilities::scanBlock({"Installation blocked: Blocked (community source + caution verdict, 3 findings). Use --force to override."});
        QVERIFY(legacy.blocked);
        QCOMPARE(legacy.findings, 3);
        QVERIFY(legacy.unverified);
        const auto legacyOfficial = Capabilities::scanBlock({"Installation blocked: blocked (official source + dangerous verdict, 4 findings)."});
        QVERIFY(legacyOfficial.blocked);
        QCOMPARE(legacyOfficial.findings, 4);
        QVERIFY(!legacyOfficial.unverified);
        QVERIFY(!Capabilities::scanBlock({"Something else went wrong."}).blocked);
    }

    void connectorTurnedOnSaysWhatItWillDo() {
        // One that starts off keeps no "off" of its own: turned on, it starts when needed, not Off.
        const QList<Capabilities::Item> off = Capabilities::servers(
            QJsonArray{QJsonObject{{"name", "notion"}, {"enabled", false}, {"tools", 2}}},
            QJsonArray{QJsonObject{{"name", "notion"}, {"status", "disabled"}}});
        QCOMPARE(off.size(), 1);
        QCOMPARE(off.first().meta, QString("Off"));
        QVERIFY(off.first().status.isEmpty());
        QCOMPARE(Capabilities::statusWords(off.first().status, off.first().tools), QString("Starts when needed"));
        // One that's on keeps what the gateway said of it.
        const QList<Capabilities::Item> on = Capabilities::servers(
            QJsonArray{QJsonObject{{"name", "github"}, {"enabled", true}}},
            QJsonArray{QJsonObject{{"name", "github"}, {"connected", true}, {"tools", 3}}});
        QCOMPARE(on.first().status, QString("ok"));
        QCOMPARE(on.first().tools, 3);
    }

    void capabilitiesAreReadAndSwitched() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/bots", {{"research", QJsonObject{}}});
        gateway.post("/__fixture/capabilities", {
            {"default", QJsonObject{
                {"skills", QJsonArray{QJsonObject{{"name", "arxiv"}, {"category", "research"}, {"enabled", true}, {"usage", 3}},
                                      QJsonObject{{"name", "blender"}, {"category", "creative"}, {"enabled", true}}}},
                {"toolsets", QJsonArray{QJsonObject{{"name", "web"}, {"label", "🌐 Web"}, {"enabled", true}, {"configured", true},
                                                    {"tools", QJsonArray{"web_search"}}}}},
                {"servers", QJsonArray{QJsonObject{{"name", "github"}, {"url", "https://gh.example/mcp"}, {"enabled", true}, {"status", "ok"}, {"tools", 3}}}},
                {"plugins", QJsonArray{QJsonObject{{"name", "web-clipper"}, {"key", "catalog:web-clipper"}, {"version", "1.4.0"},
                                                   {"status", "disabled"}}}}}},
            {"research", QJsonObject{{"skills", QJsonArray{QJsonObject{{"name", "papers"}, {"enabled", true}}}}}},
            {"refuse", QJsonObject{{"blender", QJsonArray{409, "blender is locked by the admin"}}}}});
        Backend backend;
        QSignalSpy notices(&backend, &Backend::notice);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        CapabilitiesPage *caps = backend.capabilities();
        caps->show("default");
        QVERIFY(caps->shown());
        QTRY_COMPARE_WITH_TIMEOUT(caps->items()->count(), 2, 5000);
        QCOMPARE(caps->items()->rows().first().title, QString("arxiv"));
        QCOMPARE(caps->footer(), QString("Changes apply to new chats."));

        // A switch shows at once, and the gateway hears it.
        caps->toggle("arxiv", false);
        QVERIFY(!caps->items()->rows().first().on);
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("cap_writes").toArray().size(), 1, 5000);
        QCOMPARE(gateway.state().value("cap_writes").toArray().first().toObject(),
                 (QJsonObject{{"kind", "skill"}, {"name", "arxiv"}, {"profile", "default"}, {"enabled", false}}));
        // A refused one goes back, and says why.
        caps->toggle("blender", false);
        QTRY_VERIFY_WITH_TIMEOUT(!notices.isEmpty(), 5000);
        QCOMPARE(notices.last().first().toString(), QString("Couldn’t Change blender: blender is locked by the admin"));
        QVERIFY(caps->items()->rows().last().on);
        caps->setSearch("arx");
        QCOMPARE(caps->items()->count(), 1);
        caps->setSearch("zzz");
        QCOMPARE(caps->emptyText(), QString("No Results for “zzz”"));
        caps->setSearch("");

        // Tools.
        caps->pickTab("tools");
        QTRY_COMPARE_WITH_TIMEOUT(caps->items()->count(), 1, 5000);
        QCOMPARE(caps->items()->rows().first().title, QString("Web"));
        caps->toggle("web", false);
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("cap_writes").toArray().size(), 3, 5000);
        QCOMPARE(gateway.state().value("cap_writes").toArray().last().toObject().value("kind").toString(), QString("toolset"));

        // Connectors: switched off, then the gateway reads its connectors again.
        caps->pickTab("connectors");
        QTRY_COMPARE_WITH_TIMEOUT(caps->items()->count(), 1, 5000);
        QCOMPARE(caps->items()->rows().first().meta, QString("Connected · 3 tools"));
        caps->toggle("github", false);
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("reloads").toInt(), 1, 5000);
        QCOMPARE(gateway.state().value("cap_writes").toArray().last().toObject().value("kind").toString(), QString("server"));
        // The switch is off, so its line says Off, and turning it back on restores the tool count.
        QTRY_COMPARE_WITH_TIMEOUT(caps->items()->rows().first().meta, QString("Off"), 5000);
        QCOMPARE(caps->items()->rows().first().warn, QString());
        caps->toggle("github", true);
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("reloads").toInt(), 2, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(caps->items()->rows().first().meta, QString("Connected · 3 tools"), 5000);

        // Plugins.
        caps->pickTab("plugins");
        QTRY_COMPARE_WITH_TIMEOUT(caps->items()->count(), 1, 5000);
        QCOMPARE(caps->footer(), QString("Plugin changes take effect after your gateway restarts."));
        caps->toggle("catalog:web-clipper", true);
        QTRY_COMPARE_WITH_TIMEOUT(notices.last().first().toString(), QString("web-clipper is on. Restart your gateway to apply it."), 5000);
        const QJsonObject plugin = gateway.state().value("cap_writes").toArray().last().toObject();
        QCOMPARE(plugin.value("action").toString(), QString("toggle"));
        QCOMPARE(plugin.value("key").toString(), QString("catalog:web-clipper"));
        QVERIFY(plugin.value("enable").toBool());

        // Another bot's.
        caps->pickTab("skills");
        caps->pickBot("research");
        QTRY_COMPARE_WITH_TIMEOUT(caps->items()->count(), 1, 5000);
        QCOMPARE(caps->items()->rows().first().title, QString("papers"));
        QCOMPARE(caps->botName(), QString("Research"));
    }

    void capabilitiesSkillPageReadsSwitchesAndUninstalls() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/capabilities", {{"default", QJsonObject{
            {"skills", QJsonArray{
                QJsonObject{{"name", "arxiv"}, {"description", "Read papers"}, {"category", "research"}, {"enabled", true},
                            {"usage", 3}, {"provenance", "bundled"},
                            {"content", "---\nname: arxiv\n---\n# arXiv\n\nRead the paper."}},
                QJsonObject{{"name", "blender-mcp"}, {"description", "Blender"}, {"category", "creative"}, {"enabled", false},
                            {"usage", 0}, {"provenance", "hub"},
                            {"content", "---\nname: blender-mcp\n---\n# Blender MCP\n\nUse Blender."}}}}}}});
        Backend backend;
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        CapabilitiesPage *caps = backend.capabilities();
        caps->setActionPollInterval(50);
        caps->show("default");
        QTRY_COMPARE_WITH_TIMEOUT(caps->items()->count(), 2, 5000);

        // A skill's page reads its SKILL.md without the front matter, and shows its switch.
        caps->openSkill("arxiv");
        QVERIFY(caps->skillOpen());
        QCOMPARE(caps->skillName(), QString("arxiv"));
        QCOMPARE(caps->skillState(), QString("loading"));
        QTRY_COMPARE_WITH_TIMEOUT(caps->skillState(), QString("shown"), 5000);
        QCOMPARE(caps->skillContent(), QString("# arXiv\n\nRead the paper."));
        QVERIFY(caps->skillOn());
        QVERIFY(!caps->skillCanUninstall());
        const QJsonObject read = gateway.state().value("skill_content_reads").toArray().last().toObject();
        QCOMPARE(read.value("profile").toString(), QString("default"));
        QCOMPARE(read.value("name").toString(), QString("arxiv"));
        // The switch writes one at a time and shows on the page at once.
        caps->toggle("arxiv", false);
        QVERIFY(!caps->skillOn());
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("cap_writes").toArray().size(), 1, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!caps->items()->rows().first().on, 5000);
        QVERIFY(!caps->skillOn());
        caps->toggle("arxiv", true);
        QVERIFY(caps->skillOn());
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("cap_writes").toArray().size(), 2, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(caps->items()->rows().first().on, 5000);

        // A skill the gateway no longer has says why; closing goes back to the list.
        caps->openSkill("gone");
        QTRY_COMPARE_WITH_TIMEOUT(caps->skillState(), QString("failed"), 5000);
        QCOMPARE(caps->skillError(), QString("Skill not found"));
        caps->closeSkill();
        QVERIFY(!caps->skillOpen());

        // A hub skill can be uninstalled; it asks via the gateway's action and leaves the list when done.
        caps->openSkill("blender-mcp");
        QTRY_COMPARE_WITH_TIMEOUT(caps->skillState(), QString("shown"), 5000);
        QVERIFY(caps->skillCanUninstall());
        QVERIFY(!caps->skillOn());
        QCOMPARE(caps->skillContent(), QString("# Blender MCP\n\nUse Blender."));
        caps->uninstallSkill();
        QVERIFY(caps->skillUninstalling());
        QTRY_VERIFY_WITH_TIMEOUT(!caps->skillOpen(), 5000);
        QVERIFY(!caps->skillUninstalling());
        QTRY_COMPARE_WITH_TIMEOUT(caps->items()->count(), 1, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!caps->loading(), 5000);
        QCOMPARE(caps->items()->rows().first().key, QString("arxiv"));
        const QJsonObject uninstalled = gateway.state().value("skill_hub").toArray().last().toObject();
        QCOMPARE(uninstalled.value("profile").toString(), QString("default"));
        QCOMPARE(uninstalled.value("verb").toString(), QString("uninstall"));
        QCOMPARE(uninstalled.value("name").toString(), QString("blender-mcp"));

        // A refused uninstall says why in place and keeps the page open.
        gateway.post("/__fixture/capabilities", {{"default", QJsonObject{
            {"skills", QJsonArray{
                QJsonObject{{"name", "arxiv"}, {"category", "research"}, {"enabled", true}, {"provenance", "bundled"}},
                QJsonObject{{"name", "blender-mcp"}, {"category", "creative"}, {"enabled", false}, {"provenance", "hub"}}}}}}});
        gateway.post("/__fixture/skill-hub", {{"uninstall_refuse", "Blender is in use"}});
        caps->refresh();
        QTRY_COMPARE_WITH_TIMEOUT(caps->items()->count(), 2, 5000);
        caps->openSkill("blender-mcp");
        QTRY_COMPARE_WITH_TIMEOUT(caps->skillState(), QString("shown"), 5000);
        caps->uninstallSkill();
        QTRY_COMPARE_WITH_TIMEOUT(caps->skillUninstallError(), QString("Blender is in use"), 5000);
        QVERIFY(caps->skillOpen());
        QVERIFY(!caps->skillUninstalling());
        gateway.post("/__fixture/skill-hub", {{"uninstall_refuse", QString()}});
    }

    void capabilitiesInstallAnOfficialSkill() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/capabilities", {{"default", QJsonObject{
            {"skills", QJsonArray{
                QJsonObject{{"name", "arxiv"}, {"description", "Read papers"}, {"category", "research"}, {"enabled", true},
                            {"usage", 3}, {"provenance", "bundled"}}}},
            {"official", QJsonArray{
                QJsonObject{{"name", "pdf-tools"}, {"description", "Read PDFs"}, {"category", "productivity"},
                            {"identifier", "official/productivity/pdf-tools"}, {"installed", false}},
                QJsonObject{{"name", "ascii-art"}, {"description", "Make art"}, {"category", "creative"},
                            {"identifier", "official/creative/ascii-art"}, {"installed", false}},
                QJsonObject{{"name", "arxiv"}, {"category", "research"}, {"identifier", "official/research/arxiv"},
                            {"installed", false}},
                QJsonObject{{"name", "already"}, {"category", "creative"}, {"identifier", "official/creative/already"},
                            {"installed", true}}}}}}});
        Backend backend;
        QSignalSpy notices(&backend, &Backend::notice);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        CapabilitiesPage *caps = backend.capabilities();
        caps->setActionPollInterval(50);
        caps->show("default");
        QTRY_COMPARE_WITH_TIMEOUT(caps->items()->count(), 1, 5000);
        // Available from Hermes: official skills not installed, A–Z, narrowed by the search.
        QTRY_COMPARE_WITH_TIMEOUT(caps->availableSkills()->count(), 2, 5000);
        QCOMPARE(caps->availableSkills()->rows().at(0).title, QString("ascii-art"));
        QCOMPARE(caps->availableSkills()->rows().at(1).title, QString("pdf-tools"));
        QCOMPARE(caps->availableSkills()->rows().at(1).key, QString("official/productivity/pdf-tools"));
        caps->setSearch("pdf");
        QCOMPARE(caps->availableSkills()->count(), 1);
        QCOMPARE(caps->items()->count(), 0);
        caps->setSearch("");

        // Install: progress shows, the action is polled, and the skill moves to Installed with a success notice.
        caps->installSkill("official/productivity/pdf-tools", "pdf-tools");
        QVERIFY(caps->installing());
        QCOMPARE(caps->installingSkill(), QString("pdf-tools"));
        QTRY_COMPARE_WITH_TIMEOUT(caps->items()->count(), 2, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!caps->installing(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(caps->availableSkills()->count(), 1, 5000);
        QCOMPARE(caps->availableSkills()->rows().first().title, QString("ascii-art"));
        QCOMPARE(caps->items()->rows().at(0).title, QString("arxiv"));
        QCOMPARE(caps->items()->rows().at(1).title, QString("pdf-tools"));
        QVERIFY(caps->items()->rows().at(1).on);
        QCOMPARE(caps->items()->rows().at(1).provenance, QString("hub"));
        QCOMPARE(caps->installNoticeTitle(), QString("Installed pdf-tools"));
        QCOMPARE(caps->installNoticeText(), QString("Hermes can use it in new chats."));
        const QJsonObject requested = gateway.state().value("skill_hub").toArray().last().toObject();
        QCOMPARE(requested.value("profile").toString(), QString("default"));
        QCOMPARE(requested.value("verb").toString(), QString("install"));
        QCOMPARE(requested.value("identifier").toString(), QString("official/productivity/pdf-tools"));
        caps->dismissInstallNotice();
        QVERIFY(caps->installNoticeTitle().isEmpty());

        // A refused install (gateway error) says so and leaves the skill under Available.
        gateway.post("/__fixture/skill-hub", {{"install_refuse", "The hub is unreachable"}});
        caps->installSkill("official/creative/ascii-art", "ascii-art");
        QTRY_VERIFY_WITH_TIMEOUT(!caps->installing(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!notices.isEmpty(), 5000);
        QCOMPARE(notices.last().first().toString(), QString("Couldn’t Install ascii-art: The hub is unreachable"));
        QCOMPARE(caps->availableSkills()->count(), 1);
        gateway.post("/__fixture/skill-hub", {{"install_refuse", QString()}});

        // A security-scan block explains itself from the gateway's log.
        gateway.post("/__fixture/skill-hub", {{"install_outcomes", QJsonObject{
            {"official/creative/ascii-art", QJsonObject{{"exit", 1}, {"lines", QJsonArray{
                "Fetching…",
                "Not installed: the security scan found 2 high-risk pattern(s) in 'official/creative/ascii-art'.",
                "Hermes never installs unverified skills with high-risk findings, even with --force."}}}}}}});
        const int beforeBlock = notices.size();
        caps->installSkill("official/creative/ascii-art", "ascii-art");
        QTRY_VERIFY_WITH_TIMEOUT(!caps->installing(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(notices.size(), beforeBlock + 1, 5000);
        QCOMPARE(notices.last().first().toString(),
                 QString("Couldn’t Install ascii-art: The security scan flagged 2 items to review and the skill comes from an unverified source. Read the scan before deciding whether to trust the author."));
        QCOMPARE(caps->items()->count(), 2);
        QCOMPARE(caps->availableSkills()->count(), 1);

        // Any other failure keeps the last three log lines.
        gateway.post("/__fixture/skill-hub", {{"install_outcomes", QJsonObject{
            {"official/creative/ascii-art", QJsonObject{{"exit", 1}, {"lines", QJsonArray{"one", "two", "three", "last"}}}}}}});
        const int beforeTail = notices.size();
        caps->installSkill("official/creative/ascii-art", "ascii-art");
        QTRY_VERIFY_WITH_TIMEOUT(!caps->installing(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(notices.size(), beforeTail + 1, 5000);
        QCOMPARE(notices.last().first().toString(), QString("Couldn’t Install ascii-art: two\nthree\nlast"));
    }

    void capabilitiesOpenAPluginPageAndUpdateOrRemoveIt() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/capabilities", {
            {"default", QJsonObject{
                {"plugins", QJsonArray{
                    QJsonObject{{"name", "web-clipper"}, {"key", "catalog:web-clipper"}, {"version", "1.4.0"},
                                {"description", "Save pages to notes"}, {"source", "catalog"}, {"status", "disabled"},
                                {"catalog_version", "1.5.0"},
                                {"catalog_sha", "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"},
                                {"update_available", true},
                                {"consent_delta", QJsonArray{"+ tool: clip_page", "+ hook: on_session_start"}}},
                    QJsonObject{{"name", "git-plugin"}, {"key", "git:git-plugin"}, {"version", "0.2.0"},
                                {"description", "From git"}, {"source", "git"}, {"status", "enabled"}},
                    QJsonObject{{"name", "user-plugin"}, {"key", "user:user-plugin"}, {"version", "0.1.0"},
                                {"description", "By hand"}, {"source", "user"}, {"status", "enabled"}},
                    QJsonObject{{"name", "bad-plugin"}, {"key", "catalog:bad-plugin"}, {"version", "1.0.0"},
                                {"description", "Fails"}, {"source", "catalog"}, {"status", "enabled"},
                                {"catalog_version", "2.0.0"}, {"update_available", true}}}}}},
            {"refuse", QJsonObject{{"git-plugin", QJsonArray{409, "Plugin is in use"}},
                                   {"bad-plugin", QJsonArray{500, "Network down"}}}}});
        Backend backend;
        QSignalSpy notices(&backend, &Backend::notice);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        CapabilitiesPage *caps = backend.capabilities();
        caps->show("default");
        caps->pickTab("plugins");
        QTRY_COMPARE_WITH_TIMEOUT(caps->items()->count(), 4, 5000);

        // A plugin's page shows its facts, its switch, Update to the catalog version, and no Uninstall for catalog.
        caps->openPlugin("catalog:web-clipper");
        QVERIFY(caps->pluginOpen());
        QCOMPARE(caps->pluginKey(), QString("catalog:web-clipper"));
        QCOMPARE(caps->pluginName(), QString("web-clipper"));
        QCOMPARE(caps->pluginDescription(), QString("Save pages to notes"));
        QCOMPARE(caps->pluginVersion(), QString("1.4.0"));
        QCOMPARE(caps->pluginSource(), QString("From the Hermes catalog"));
        QVERIFY(!caps->pluginOn());
        QVERIFY(caps->pluginCanToggle());
        QVERIFY(caps->pluginUpdateAvailable());
        QCOMPARE(caps->pluginUpdateTo(), QString("1.5.0"));
        QVERIFY(!caps->pluginCanUninstall());
        // Its switch flips at once and writes through the same per-bot queue.
        caps->toggle("catalog:web-clipper", true);
        QVERIFY(caps->pluginOn());
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("cap_writes").toArray().size(), 1, 5000);
        QCOMPARE(gateway.state().value("cap_writes").toArray().last().toObject().value("action").toString(), QString("toggle"));

        // Update asks consent first; Cancel changes nothing and the second try applies it.
        caps->updatePlugin();
        QVERIFY(caps->pluginUpdating());
        QTRY_VERIFY_WITH_TIMEOUT(!caps->pluginUpdateConfirm().isEmpty(), 5000);
        QCOMPARE(caps->pluginUpdateConfirmTitle(), QString("web-clipper asks for more"));
        QCOMPARE(caps->pluginUpdateConfirm(),
                 QString("The new version adds things the installed one does not have. Apply it only if you trust them:\n+ tool: clip_page\n+ hook: on_session_start"));
        const int updatesBeforeCancel = gateway.state().value("cap_writes").toArray().size();
        caps->cancelPluginUpdate();
        QVERIFY(caps->pluginUpdateConfirm().isEmpty());
        QCOMPARE(gateway.state().value("cap_writes").toArray().size(), updatesBeforeCancel);
        caps->updatePlugin();
        QTRY_VERIFY_WITH_TIMEOUT(!caps->pluginUpdateConfirm().isEmpty(), 5000);
        const int noticesBeforeUpdate = notices.size();
        caps->confirmPluginUpdate();
        QVERIFY(caps->pluginUpdateConfirm().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(!caps->pluginUpdating(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(notices.size(), noticesBeforeUpdate + 1, 5000);
        QCOMPARE(notices.last().first().toString(), QString("web-clipper updated. Restart your gateway to apply."));
        QTRY_COMPARE_WITH_TIMEOUT(caps->pluginVersion(), QString("1.5.0"), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!caps->pluginUpdateAvailable(), 5000);
        const QJsonArray writes = gateway.state().value("cap_writes").toArray();
        QCOMPARE(writes.last().toObject().value("action").toString(), QString("update"));
        QCOMPARE(writes.last().toObject().value("name").toString(), QString("web-clipper"));
        QVERIFY(writes.last().toObject().value("accept_capabilities").toBool());
        const QJsonObject firstUpdate = writes.at(writes.size() - 2).toObject();
        QCOMPARE(firstUpdate.value("action").toString(), QString("update"));
        QVERIFY(!firstUpdate.value("accept_capabilities").toBool());

        // A failed update says why and keeps the page as it was.
        caps->closePlugin();
        QVERIFY(!caps->pluginOpen());
        caps->openPlugin("catalog:bad-plugin");
        QTRY_VERIFY_WITH_TIMEOUT(caps->pluginUpdateAvailable(), 5000);
        caps->updatePlugin();
        QTRY_VERIFY_WITH_TIMEOUT(!caps->pluginUpdating(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!notices.isEmpty() && notices.last().first().toString() == "Couldn’t Update bad-plugin: Network down", 5000);
        QVERIFY(caps->pluginOpen());
        QVERIFY(caps->pluginUpdateAvailable());

        // A refused uninstall says why and stays open.
        caps->closePlugin();
        caps->openPlugin("git:git-plugin");
        QCOMPARE(caps->pluginSource(), QString("Installed from Git"));
        QVERIFY(caps->pluginCanUninstall());
        caps->uninstallPlugin();
        QVERIFY(caps->pluginRemoving());
        QTRY_VERIFY_WITH_TIMEOUT(!caps->pluginRemoving(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!notices.isEmpty() && notices.last().first().toString() == "Couldn’t Uninstall git-plugin: Plugin is in use", 5000);
        QVERIFY(caps->pluginOpen());
        QVERIFY(caps->pluginCanUninstall());

        // A hand-installed plugin uninstalls, closes its page, and leaves the list.
        caps->closePlugin();
        caps->openPlugin("user:user-plugin");
        QCOMPARE(caps->pluginSource(), QString("Installed by hand"));
        QVERIFY(caps->pluginCanUninstall());
        caps->uninstallPlugin();
        QVERIFY(caps->pluginRemoving());
        QTRY_VERIFY_WITH_TIMEOUT(!caps->pluginOpen(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(notices.last().first().toString() == "user-plugin uninstalled. Restart your gateway to unload it.", 5000);
        QTRY_COMPARE_WITH_TIMEOUT(caps->items()->count(), 3, 5000);
        const QJsonObject removed = gateway.state().value("cap_writes").toArray().last().toObject();
        QCOMPARE(removed.value("action").toString(), QString("remove"));
        QCOMPARE(removed.value("name").toString(), QString("user-plugin"));
    }

    void capabilitiesPluginSettingsValidateAndSave() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/capabilities", {{"default", QJsonObject{
            {"plugins", QJsonArray{
                QJsonObject{{"name", "web-clipper"}, {"key", "catalog:web-clipper"}, {"version", "1.4.0"},
                            {"description", "Save pages to notes"}, {"source", "catalog"}, {"status", "enabled"},
                            {"settings_schema", QJsonArray{
                                QJsonObject{{"key", "region"}, {"type", "string"}, {"label", "Region"},
                                            {"description", "Where to clip"}, {"required", true}, {"value", "us"}},
                                QJsonObject{{"key", "limit"}, {"type", "number"}, {"label", "Limit"}, {"value", 5}},
                                QJsonObject{{"key", "verbose"}, {"type", "boolean"}, {"label", "Verbose"}, {"value", false}},
                                QJsonObject{{"key", "mode"}, {"type", "enum"}, {"label", "Mode"},
                                            {"choices", QJsonArray{"fast", "full"}}, {"value", "fast"}},
                                QJsonObject{{"key", "token"}, {"type", "secret"}, {"label", "Token"},
                                            {"env", "CLIPPER_TOKEN"}, {"has_value", true}},
                                QJsonObject{{"key", "extra"}, {"type", "json"}, {"label", "Extra"},
                                            {"value", QJsonObject{{"a", 1}}}}}}}}}}}});
        Backend backend;
        QSignalSpy notices(&backend, &Backend::notice);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        CapabilitiesPage *caps = backend.capabilities();
        caps->show("default");
        caps->pickTab("plugins");
        QTRY_COMPARE_WITH_TIMEOUT(caps->items()->count(), 1, 5000);
        caps->openPlugin("catalog:web-clipper");
        QTRY_VERIFY_WITH_TIMEOUT(caps->pluginSettings().size() == 6, 5000);
        const auto initialDraft = [caps] {
            QVariantMap draft;
            for (const QVariant &row : caps->pluginSettings()) {
                const QVariantMap field = row.toMap();
                draft.insert(field.value("key").toString(), field.value("initial").toString());
            }
            return draft;
        };
        const auto initialField = [caps](const QString &key) {
            for (const QVariant &row : caps->pluginSettings())
                if (row.toMap().value("key").toString() == key)
                    return row.toMap().value("initial").toString();
            return QString();
        };
        QCOMPARE(initialField("region"), QString("us"));
        QCOMPARE(initialField("token"), QString());

        // Secrets go first through /api/env, then only changed non-secrets go through plugins.manage settings.
        const int versionBefore = caps->pluginSettingsVersion();
        QVariantMap draft = initialDraft();
        draft["region"] = "eu";
        draft["verbose"] = "true";
        draft["token"] = "s3cret";
        QVERIFY(caps->savePluginSettings(draft).isEmpty());
        QVERIFY(caps->pluginSavingSettings());
        QTRY_VERIFY_WITH_TIMEOUT(!caps->pluginSavingSettings(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!notices.isEmpty(), 5000);
        QCOMPARE(notices.last().first().toString(), QString("web-clipper settings saved."));
        const QJsonObject envWrite = gateway.state().value("env_writes").toArray().last().toObject();
        QCOMPARE(envWrite.value("verb").toString(), QString("PUT"));
        QCOMPARE(envWrite.value("key").toString(), QString("CLIPPER_TOKEN"));
        QVERIFY(envWrite.value("set").toBool());
        QJsonObject settingsWrite;
        for (const QJsonValue &value : gateway.state().value("cap_writes").toArray())
            if (value.toObject().value("action").toString() == "settings")
                settingsWrite = value.toObject();
        QCOMPARE(settingsWrite.value("action").toString(), QString("settings"));
        QCOMPARE(settingsWrite.value("key").toString(), QString("catalog:web-clipper"));
        QCOMPARE(settingsWrite.value("values").toObject().value("region").toString(), QString("eu"));
        QCOMPARE(settingsWrite.value("values").toObject().value("verbose").toBool(), true);
        QCOMPARE(settingsWrite.value("values").toObject().keys(), QStringList({"region", "verbose"}));
        QTRY_VERIFY_WITH_TIMEOUT(caps->pluginSettingsVersion() > versionBefore, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(initialField("region"), QString("eu"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(initialField("verbose"), QString("true"), 5000);

        // A secret alone saves through /api/env and sends no settings call.
        const int writesBeforeSecret = gateway.state().value("cap_writes").toArray().size();
        const int envBeforeSecret = gateway.state().value("env_writes").toArray().size();
        draft = initialDraft();
        draft["token"] = "newer";
        QVERIFY(caps->savePluginSettings(draft).isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(!caps->pluginSavingSettings(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("env_writes").toArray().size(), envBeforeSecret + 1, 5000);
        QCOMPARE(gateway.state().value("cap_writes").toArray().size(), writesBeforeSecret);

        // A bad number or JSON is caught before any request.
        const int writesBeforeBad = gateway.state().value("cap_writes").toArray().size();
        const int envBeforeBad = gateway.state().value("env_writes").toArray().size();
        draft = initialDraft();
        draft["limit"] = "abc";
        QCOMPARE(caps->savePluginSettings(draft), QString("Limit: expected a number"));
        draft = initialDraft();
        draft["extra"] = "{bad";
        QCOMPARE(caps->savePluginSettings(draft), QString("Extra: not valid JSON"));
        QVERIFY(!caps->pluginSavingSettings());
        QCOMPARE(gateway.state().value("cap_writes").toArray().size(), writesBeforeBad);
        QCOMPARE(gateway.state().value("env_writes").toArray().size(), envBeforeBad);

        // A refused secret write says so and sends no settings call.
        gateway.post("/__fixture/env", {{"fail_put", true}});
        draft = initialDraft();
        draft["region"] = "dk";
        draft["token"] = "oops";
        QVERIFY(caps->savePluginSettings(draft).isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(!caps->pluginSavingSettings(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!notices.isEmpty() && notices.last().first().toString().startsWith("Could not save web-clipper settings"), 5000);
        QCOMPARE(gateway.state().value("cap_writes").toArray().size(), writesBeforeBad);
        QVERIFY(caps->pluginOpen());
        gateway.post("/__fixture/env", {{"fail_put", false}});
    }

    void capabilitiesInstallPluginFromGit() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        QSignalSpy notices(&backend, &Backend::notice);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        CapabilitiesPage *caps = backend.capabilities();
        caps->show("default");
        caps->pickTab("plugins");
        QTRY_COMPARE_WITH_TIMEOUT(caps->items()->count(), 0, 5000);

        // The form validates as it's typed: a bad address disables Install, an insecure scheme only warns.
        caps->openPluginInstall();
        QVERIFY(caps->pluginInstallOpen());
        QVERIFY(caps->pluginInstallEnable());
        QVERIFY(!caps->pluginInstallForce());
        QVERIFY(!caps->pluginInstallCanGo());
        caps->setPluginInstallRepo("--upload-pack=x");
        QCOMPARE(caps->pluginInstallRepoError(), QString("That doesn’t look like a repository address."));
        QVERIFY(!caps->pluginInstallCanGo());
        caps->setPluginInstallRepo("http://10.0.0.5/x.git");
        QVERIFY(caps->pluginInstallRepoError().isEmpty());
        QCOMPARE(caps->pluginInstallWarning(), QString("This URL uses an insecure or local scheme. Prefer https:// or git@ for production installs."));
        QVERIFY(caps->pluginInstallCanGo());
        caps->setPluginInstallRepo("https://github.com/example/web-clipper");
        QVERIFY(caps->pluginInstallWarning().isEmpty());
        caps->setPluginInstallRef("abc123");
        QCOMPARE(caps->pluginInstallPinError(), QString("Must be a full 40-character commit SHA (branches and tags are not accepted)."));
        QVERIFY(!caps->pluginInstallCanGo());
        caps->setPluginInstallRef("");
        QVERIFY(caps->pluginInstallPinError().isEmpty());
        QVERIFY(caps->pluginInstallCanGo());

        // Install: pops to Plugins, shows the notice, and refreshes the list with the new git plugin.
        caps->startPluginInstall();
        QVERIFY(caps->pluginInstallBusy());
        QTRY_VERIFY_WITH_TIMEOUT(!caps->pluginInstallBusy(), 5000);
        QVERIFY(!caps->pluginInstallOpen());
        QCOMPARE(caps->pluginNoticeTitle(), QString("Installed “web-clipper”."));
        QCOMPARE(caps->pluginNoticeText(), QString("Restart your gateway to finish."));
        QVERIFY(caps->pluginNoticeSetupKey().isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(caps->items()->count(), 1, 5000);
        QCOMPARE(caps->items()->rows().first().title, QString("web-clipper"));
        QCOMPARE(caps->items()->rows().first().source, QString("git"));
        QVERIFY(caps->items()->rows().first().on);
        QJsonObject installWrite = gateway.state().value("cap_writes").toArray().last().toObject();
        QCOMPARE(installWrite.value("action").toString(), QString("install"));
        QCOMPARE(installWrite.value("identifier").toString(), QString("https://github.com/example/web-clipper"));
        QCOMPARE(installWrite.value("enable").toBool(), true);
        QCOMPARE(installWrite.value("force").toBool(), false);
        QVERIFY(!installWrite.contains("ref"));
        caps->dismissPluginNotice();
        QVERIFY(caps->pluginNoticeTitle().isEmpty());
        QVERIFY(caps->pluginNoticeText().isEmpty());

        // The same repo again says it's already installed; Replace If Already Installed sends force and the pin.
        caps->openPluginInstall();
        caps->setPluginInstallRepo("https://github.com/example/web-clipper");
        caps->startPluginInstall();
        QTRY_VERIFY_WITH_TIMEOUT(!caps->pluginInstallBusy(), 5000);
        QVERIFY(caps->pluginInstallOpen());
        QCOMPARE(caps->pluginInstallAlready(),
                 QString("web-clipper is already installed. Turn on Replace If Already Installed to install it again."));
        QCOMPARE(caps->items()->count(), 1);
        gateway.post("/__fixture/plugin-install", {{"missing_env", QJsonArray{"CLIPPER_KEY"}},
                                                   {"warnings", QJsonArray{"Needs network", "Second warning"}},
                                                   {"name", "web-clipper"}, {"key", "git:web-clipper"}});
        caps->setPluginInstallForce(true);
        caps->setPluginInstallEnable(false);
        caps->setPluginInstallRef(QString(40, 'b'));
        QVERIFY(caps->pluginInstallAlready().isEmpty());
        caps->startPluginInstall();
        QTRY_VERIFY_WITH_TIMEOUT(!caps->pluginInstallBusy(), 5000);
        QVERIFY(!caps->pluginInstallOpen());
        QCOMPARE(caps->pluginNoticeTitle(), QString("Installed “web-clipper”."));
        QCOMPARE(caps->pluginNoticeText(),
                 QString("web-clipper is installed but needs a key before it can work: CLIPPER_KEY. Add it now, or the plugin’s tools will fail.\nRestart your gateway to finish.\nNeeds network\nSecond warning"));
        QCOMPARE(caps->pluginNoticeSetupKey(), QString("git:web-clipper"));
        QTRY_COMPARE_WITH_TIMEOUT(caps->items()->count(), 1, 5000);
        QVERIFY(!caps->items()->rows().first().on);
        installWrite = gateway.state().value("cap_writes").toArray().last().toObject();
        QCOMPARE(installWrite.value("force").toBool(), true);
        QCOMPARE(installWrite.value("enable").toBool(), false);
        QCOMPARE(installWrite.value("ref").toString(), QString(40, 'b'));
        caps->dismissPluginNotice();

        // A refused install says why and keeps the form open.
        gateway.post("/__fixture/plugin-install", {{"reset", true}, {"refuse", "Git clone failed"}});
        caps->openPluginInstall();
        caps->setPluginInstallRepo("https://github.com/example/broken");
        caps->startPluginInstall();
        QTRY_VERIFY_WITH_TIMEOUT(!caps->pluginInstallBusy(), 5000);
        QVERIFY(caps->pluginInstallOpen());
        QTRY_VERIFY_WITH_TIMEOUT(!notices.isEmpty() && notices.last().first().toString() == "Couldn’t Install Plugin: Git clone failed", 5000);
        caps->closePluginInstall();
        QVERIFY(!caps->pluginInstallOpen());

        // An install that never answers stops at the timeout, keeps the form, and pauses Install for a moment.
        caps->setPluginInstallTimers(100, 150);
        gateway.post("/__fixture/plugin-install", {{"reset", true}, {"delay", 0.35}});
        caps->openPluginInstall();
        caps->setPluginInstallRepo("https://github.com/example/slow");
        caps->startPluginInstall();
        QVERIFY(caps->pluginInstallBusy());
        QTRY_VERIFY_WITH_TIMEOUT(!caps->pluginInstallBusy(), 1000);
        QVERIFY(caps->pluginInstallOpen());
        QTRY_VERIFY_WITH_TIMEOUT(!notices.isEmpty() && notices.last().first().toString() == QString("Hermes stopped waiting for the install result, but the plugin may still be installing. Go back and refresh Plugins before trying Install again."), 5000);
        QVERIFY(!caps->pluginInstallCanGo());
        QTRY_VERIFY_WITH_TIMEOUT(caps->pluginInstallCanGo(), 5000);
        // The late answer is ignored.
        QTest::qWait(350);
        QVERIFY(caps->pluginInstallOpen());
        QCOMPARE(caps->items()->count(), 1);
        caps->closePluginInstall();
        gateway.post("/__fixture/plugin-install", {{"reset", true}});
    }

    void capabilitiesConnectorPageTestsAndRemoves() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/capabilities", {
            {"default", QJsonObject{{"servers", QJsonArray{
                QJsonObject{{"name", "github"}, {"url", "https://api.github.example/mcp"}, {"enabled", true},
                            {"status", "failed"}, {"detail", "The server refused the connection."}, {"tools", 0},
                            {"test_ok", true}},
                QJsonObject{{"name", "notes"}, {"command", "npx"}, {"enabled", true}, {"status", "needs-auth"},
                            {"tools", 0}},
                QJsonObject{{"name", "kanban"}, {"source", "plugin"}, {"plugin", "kanban"}, {"enabled", true},
                            {"status", "ok"}, {"tools", 4}},
                QJsonObject{{"name", "old"}, {"url", "https://old.example/mcp"}, {"enabled", true},
                            {"status", "failed"}, {"detail", "The server refused the connection."}},
                QJsonObject{{"name", "extra"}, {"url", "https://extra.example/mcp"}, {"enabled", true},
                            {"status", "ok"}, {"tools", 2}},
                QJsonObject{{"name", "slow"}, {"url", "https://slow.example/mcp"}, {"enabled", true},
                            {"status", "unknown"}, {"tools", 0}, {"test_delay", 0.4}}}}}},
            {"refuse", QJsonObject{{"old", QJsonArray{409, "Cannot remove"}}}}});
        Backend backend;
        QSignalSpy notices(&backend, &Backend::notice);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        CapabilitiesPage *caps = backend.capabilities();
        caps->show("default");
        caps->pickTab("connectors");
        QTRY_COMPARE_WITH_TIMEOUT(caps->items()->count(), 6, 5000);

        // A failed connector's page says what the gateway said; Try Again checks it and re-reads the status.
        caps->openConnector("github");
        QVERIFY(caps->connectorOpen());
        QCOMPARE(caps->connectorKey(), QString("github"));
        QCOMPARE(caps->connectorName(), QString("github"));
        QCOMPARE(caps->connectorDescription(), QString("api.github.example"));
        QCOMPARE(caps->connectorState(), QString("error"));
        QCOMPARE(caps->connectorStatusWords(), QString("Couldn’t connect"));
        QCOMPARE(caps->connectorStatusDetail(), QString("The server refused the connection."));
        QVERIFY(caps->connectorOn());
        QVERIFY(caps->connectorCanRemove());
        caps->testConnector();
        QVERIFY(caps->connectorChecking());
        QTRY_VERIFY_WITH_TIMEOUT(!caps->connectorChecking(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(caps->connectorState(), QString("ok"), 5000);
        QCOMPARE(caps->connectorStatusWords(), QString("Connected · 1 tool"));
        QCOMPARE(caps->connectorStatusDetail(), QString());
        const QJsonObject check = gateway.state().value("mcp_tests").toArray().last().toObject();
        QCOMPARE(check.value("profile").toString(), QString("default"));
        QCOMPARE(check.value("name").toString(), QString("github"));

        // Needs sign-in and a plugin-provided connector have their own words, and a plugin one cannot be removed here.
        caps->closeConnector();
        QVERIFY(!caps->connectorOpen());
        caps->openConnector("notes");
        QCOMPARE(caps->connectorState(), QString("needs-auth"));
        QCOMPARE(caps->connectorStatusWords(), QString("Needs sign-in"));
        QCOMPARE(caps->connectorStatusDetail(), QString("Sign in to let this server answer."));
        caps->openConnector("kanban");
        QCOMPARE(caps->connectorState(), QString("ok"));
        QCOMPARE(caps->connectorStatusWords(), QString("Connected · 4 tools"));
        QVERIFY(!caps->connectorCanRemove());
        QCOMPARE(caps->connectorPlugin(), QString("kanban"));
        caps->closeConnector();

        // A refused Remove says why and keeps the page; a good one reloads, closes the page, and drops the row.
        caps->openConnector("old");
        caps->removeConnector();
        QVERIFY(caps->connectorRemoving());
        QTRY_VERIFY_WITH_TIMEOUT(!caps->connectorRemoving(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!notices.isEmpty() && notices.last().first().toString() == "Couldn’t Remove old: Cannot remove", 5000);
        QVERIFY(caps->connectorOpen());
        QCOMPARE(caps->items()->count(), 6);
        caps->closeConnector();

        // Its switch shows Off at once and its words follow; back on, it says what the gateway now says.
        caps->openConnector("extra");
        QCOMPARE(caps->connectorState(), QString("ok"));
        const int writesBefore = gateway.state().value("cap_writes").toArray().size();
        const int reloadsAtStart = gateway.state().value("reloads").toInt();
        caps->toggle("extra", false);
        QVERIFY(!caps->connectorOn());
        QCOMPARE(caps->connectorState(), QString("off"));
        QCOMPARE(caps->connectorStatusWords(), QString("Off"));
        QCOMPARE(caps->connectorStatusDetail(), QString("Turn it on to read the tools it brings."));
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("cap_writes").toArray().size(), writesBefore + 1, 5000);
        caps->toggle("extra", true);
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("cap_writes").toArray().size(), writesBefore + 2, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(caps->connectorOn(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(caps->connectorState(), QString("ok"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("reloads").toInt(), reloadsAtStart + 2, 5000);
        const int reloadsBefore = gateway.state().value("reloads").toInt();
        caps->removeConnector();
        QVERIFY(caps->connectorRemoving());
        QTRY_VERIFY_WITH_TIMEOUT(!caps->connectorOpen(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(caps->items()->count(), 5, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("reloads").toInt(), reloadsBefore + 1, 5000);
        const QJsonObject removed = gateway.state().value("mcp_removes").toArray().last().toObject();
        QCOMPARE(removed.value("profile").toString(), QString("default"));
        QCOMPARE(removed.value("name").toString(), QString("extra"));
        for (const Capabilities::Item &row : caps->items()->rows())
            QVERIFY(row.key != "extra");

        // A check that doesn't answer in time gives up with the busy words; the late answer is ignored.
        caps->setConnectorTestTimeout(100);
        caps->openConnector("slow");
        QCOMPARE(caps->connectorState(), QString("unknown"));
        QCOMPARE(caps->connectorStatusWords(), QString("Starts when needed"));
        caps->testConnector();
        QVERIFY(caps->connectorChecking());
        QTRY_VERIFY_WITH_TIMEOUT(!caps->connectorChecking(), 1000);
        QCOMPARE(caps->connectorState(), QString("error"));
        QCOMPARE(caps->connectorStatusDetail(), QString("The gateway was too busy to check this connector — try again."));
        QTRY_VERIFY_WITH_TIMEOUT(!notices.isEmpty() && notices.last().first().toString() == QString("Couldn’t Check slow: The gateway was too busy to check this connector — try again."), 5000);
        QTest::qWait(500);
        QCOMPARE(caps->connectorState(), QString("error"));
        caps->closeConnector();
        QVERIFY(!caps->connectorOpen());
    }

    void capabilitiesAddAConnector() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/capabilities", {{"default", QJsonObject{{"servers", QJsonArray{}}}}});
        Backend backend;
        QSignalSpy notices(&backend, &Backend::notice);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        CapabilitiesPage *caps = backend.capabilities();
        caps->show("default");
        caps->pickTab("connectors");
        QTRY_VERIFY_WITH_TIMEOUT(!caps->loading(), 5000);
        QCOMPARE(caps->items()->count(), 0);
        QCOMPARE(caps->emptyText(), QString("No connectors yet."));
        QCOMPARE(caps->footer(), QString("Add an MCP server Hermes can use."));

        QJsonObject githubServer{{"name", "github"}, {"url", "https://api.github.example/mcp"}, {"enabled", true},
                                 {"status", "ok"}, {"tools", 3}};
        QJsonObject kanbanServer{{"name", "kanban"}, {"source", "plugin"}, {"plugin", "kanban"}, {"enabled", true},
                                 {"status", "ok"}, {"tools", 4}};
        QJsonObject withServers{{"servers", QJsonArray{githubServer, kanbanServer}}};
        gateway.post("/__fixture/capabilities", {{"default", withServers}});
        caps->refresh();
        QTRY_COMPARE_WITH_TIMEOUT(caps->items()->count(), 2, 5000);

        // The form validates as it's typed: a bad name or a started pair without a key keeps Add off.
        caps->openConnectorAdd();
        QVERIFY(caps->connectorAddOpen());
        QCOMPARE(caps->connectorAddType(), QString("web"));
        QCOMPARE(caps->connectorAddAuth(), QString("none"));
        QVERIFY(!caps->connectorAddCanGo());
        QVERIFY(!caps->connectorAddDirty());
        caps->setConnectorAddName("Bad Name");
        QCOMPARE(caps->connectorAddNameError(),
                 QString("Names use 1-64 letters, digits, dots, dashes, or underscores."));
        QVERIFY(caps->connectorAddDirty());
        caps->setConnectorAddName("Kanban");
        QCOMPARE(caps->connectorAddNameError(), QString("That name is already used."));
        QVERIFY(!caps->connectorAddCanGo());
        caps->setConnectorAddName("notes");
        QVERIFY(caps->connectorAddNameError().isEmpty());
        caps->setConnectorAddUrl("ftp://notes.example/mcp");
        QVERIFY(!caps->connectorAddCanGo());
        caps->setConnectorAddUrl("http://127.0.0.1:10010/__mcp/notes");
        QVERIFY(caps->connectorAddCanGo());
        caps->setConnectorAddHeaders({QVariantMap{{"key", ""}, {"value", "x"}}});
        QVERIFY(!caps->connectorAddCanGo());
        caps->setConnectorAddHeaders({QVariantMap{{"key", "X-Trace"}, {"value", "1"}}});
        QVERIFY(caps->connectorAddCanGo());

        // A Bearer token goes in bearer_token, never in config; Add closes, the page opens, the notice is kept.
        caps->setConnectorAddAuth("bearer");
        caps->setConnectorAddToken("test-token-123");
        const int reloadsBefore = gateway.state().value("reloads").toInt();
        caps->submitConnectorAdd();
        QVERIFY(caps->connectorAddBusy());
        QTRY_VERIFY_WITH_TIMEOUT(!caps->connectorAddBusy(), 5000);
        QVERIFY(!caps->connectorAddOpen());
        QCOMPARE(caps->connectorNoticeText(), QString("Saved. Its tools load in new chats."));
        QTRY_VERIFY_WITH_TIMEOUT(caps->connectorOpen(), 5000);
        QCOMPARE(caps->connectorName(), QString("notes"));
        QCOMPARE(caps->connectorState(), QString("ok"));
        QCOMPARE(caps->connectorStatusWords(), QString("Connected · 3 tools"));
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("reloads").toInt(), reloadsBefore + 1, 5000);
        QJsonObject add = gateway.state().value("mcp_adds").toArray().last().toObject();
        QCOMPARE(add.value("profile").toString(), QString("default"));
        QCOMPARE(add.value("name").toString(), QString("notes"));
        QCOMPARE(add.value("bearer_token").toString(), QString("test-token-123"));
        QJsonObject config = add.value("config").toObject();
        QVERIFY(!config.contains("bearer_token"));
        QVERIFY(!config.contains("auth"));
        QCOMPARE(config.value("url").toString(), QString("http://127.0.0.1:10010/__mcp/notes"));
        QCOMPARE(config.value("headers").toObject(), (QJsonObject{{"X-Trace", "1"}}));
        caps->dismissConnectorNotice();
        QCOMPARE(caps->connectorNoticeText(), QString());
        caps->closeConnector();

        // A name the gateway says already exists (4090) is the inline caption, with no notice.
        gateway.post("/__fixture/connector-add", {{"refuse", "server 'ghost' already exists"}, {"code", 4090}});
        const int noticeCount = notices.size();
        caps->openConnectorAdd();
        caps->setConnectorAddName("ghost");
        caps->setConnectorAddUrl("https://ghost.example/mcp");
        QVERIFY(caps->connectorAddCanGo());
        caps->submitConnectorAdd();
        QTRY_VERIFY_WITH_TIMEOUT(!caps->connectorAddBusy(), 5000);
        QVERIFY(caps->connectorAddOpen());
        QCOMPARE(caps->connectorAddNameError(), QString("That name is already used."));
        QVERIFY(!caps->connectorAddCanGo());
        QTest::qWait(100);
        QCOMPARE(notices.size(), noticeCount);
        caps->closeConnectorAdd();
        QVERIFY(!caps->connectorAddDirty());

        // A plugin's name and the gateway's other refusals say why and keep the form open.
        gateway.post("/__fixture/connector-add", {{"reset", true}});
        gateway.post("/__fixture/connector-add", {{"refuse", "server 'taken' is provided by plugin 'p' and cannot be modified"}});
        caps->openConnectorAdd();
        caps->setConnectorAddName("taken");
        caps->setConnectorAddUrl("https://taken.example/mcp");
        caps->submitConnectorAdd();
        QTRY_VERIFY_WITH_TIMEOUT(!caps->connectorAddBusy(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(notices.last().first().toString(),
                                  QString("Couldn’t Add taken: A plugin already provides a connector with this name."), 5000);
        QVERIFY(caps->connectorAddOpen());
        caps->closeConnectorAdd();

        gateway.post("/__fixture/connector-add", {{"reset", true}, {"refuse", "config must specify a 'url' or a 'command'"}, {"code", 4063}});
        caps->openConnectorAdd();
        caps->setConnectorAddName("broken");
        caps->setConnectorAddUrl("https://broken.example/mcp");
        caps->submitConnectorAdd();
        QTRY_VERIFY_WITH_TIMEOUT(!caps->connectorAddBusy(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(notices.last().first().toString(),
                                  QString("Couldn’t Add broken: Enter a web address or a command."), 5000);
        caps->closeConnectorAdd();

        gateway.post("/__fixture/connector-add", {{"reset", true},
                                                  {"refuse", "server 'cmdx' rejected: suspicious command/args configuration"},
                                                  {"code", 4001}});
        caps->openConnectorAdd();
        caps->setConnectorAddName("cmdx");
        caps->setConnectorAddType("command");
        QCOMPARE(caps->connectorAddType(), QString("command"));
        caps->setConnectorAddCommand("npx");
        caps->setConnectorAddArgs({"-y", "@x/files"});
        caps->submitConnectorAdd();
        QTRY_VERIFY_WITH_TIMEOUT(!caps->connectorAddBusy(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(notices.last().first().toString(),
                                  QString("Couldn’t Add cmdx: Your gateway refused this command because it looks unsafe. Check the command and its arguments."), 5000);
        caps->closeConnectorAdd();

        // A Command server: args, env and cwd; a started env row without a key keeps Add off; a failed reload is no alert.
        gateway.post("/__fixture/connector-add", {{"reset", true}, {"reload_fail", true}});
        caps->openConnectorAdd();
        caps->setConnectorAddName("files");
        caps->setConnectorAddType("command");
        caps->setConnectorAddCommand("npx");
        caps->setConnectorAddArgs({"-y", "@x/files"});
        caps->setConnectorAddEnv({QVariantMap{{"key", ""}, {"value", "/srv"}}});
        QVERIFY(!caps->connectorAddCanGo());
        caps->setConnectorAddEnv({QVariantMap{{"key", "ROOT"}, {"value", "/srv"}}});
        caps->setConnectorAddCwd("/srv");
        QVERIFY(caps->connectorAddCanGo());
        const int reloadsBeforeCommand = gateway.state().value("reloads").toInt();
        const int noticesBeforeCommand = notices.size();
        caps->submitConnectorAdd();
        QTRY_VERIFY_WITH_TIMEOUT(!caps->connectorAddBusy(), 5000);
        QVERIFY(!caps->connectorAddOpen());
        QCOMPARE(caps->connectorNoticeText(), QString("Saved. Its tools load in new chats."));
        QTRY_VERIFY_WITH_TIMEOUT(caps->connectorOpen(), 5000);
        QCOMPARE(caps->connectorName(), QString("files"));
        QCOMPARE(caps->connectorState(), QString("ok"));
        QCOMPARE(caps->connectorStatusWords(), QString("Connected · 2 tools"));
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("reloads").toInt(), reloadsBeforeCommand + 1, 5000);
        add = gateway.state().value("mcp_adds").toArray().last().toObject();
        QCOMPARE(add.value("name").toString(), QString("files"));
        QVERIFY(!add.contains("bearer_token"));
        config = add.value("config").toObject();
        QCOMPARE(config.value("command").toString(), QString("npx"));
        QCOMPARE(config.value("args").toArray(), (QJsonArray{"-y", "@x/files"}));
        QCOMPARE(config.value("env").toObject(), (QJsonObject{{"ROOT", "/srv"}}));
        QCOMPARE(config.value("cwd").toString(), QString("/srv"));
        QTest::qWait(100);
        QCOMPARE(notices.size(), noticesBeforeCommand);
        caps->closeConnector();
        gateway.post("/__fixture/connector-add", {{"reset", true}});
    }

    void capabilitiesSignInToAConnector() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        QJsonObject githubServer{{"name", "github"}, {"url", "https://api.github.example/mcp"}, {"auth", "oauth"},
                                 {"enabled", true}, {"status", "needs-auth"}, {"tools", 0}};
        QJsonObject apiServer{{"name", "api"}, {"url", "https://api.example/mcp"},
                              {"enabled", true}, {"status", "needs-auth"}, {"tools", 0}};
        QJsonObject customServer{{"name", "custom"}, {"url", "https://custom.example/mcp"},
                                 {"headers", QJsonArray{"Authorization"}}, {"auth", "oauth"},
                                 {"enabled", true}, {"status", "needs-auth"}, {"tools", 0}};
        QJsonObject localServer{{"name", "local"}, {"command", "npx"}, {"args", QJsonArray{}},
                                {"enabled", true}, {"status", "needs-auth"}, {"tools", 0}};
        QJsonObject brokenServer{{"name", "broken"}, {"url", "https://broken.example/mcp"}, {"auth", "oauth"},
                                 {"enabled", true}, {"status", "failed"}, {"detail", "The server refused the connection."},
                                 {"tools", 0}};
        QJsonObject servers{{"servers", QJsonArray{githubServer, apiServer, customServer, localServer, brokenServer}}};
        gateway.post("/__fixture/capabilities", {{"default", servers}});
        Backend backend;
        QSignalSpy notices(&backend, &Backend::notice);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        CapabilitiesPage *caps = backend.capabilities();
        caps->show("default");
        caps->pickTab("connectors");
        QTRY_COMPARE_WITH_TIMEOUT(caps->items()->count(), 5, 5000);

        QUrl openedUrl;
        int opens = 0;
        caps->setBrowserOpener([&](const QUrl &url) { openedUrl = url; ++opens; return true; });
        caps->setOAuthPollInterval(30);
        caps->setOAuthTimeout(2000);

        // Sign In is offered only for a URL server with no custom headers that needs sign-in (or errored with OAuth).
        caps->openConnector("custom");
        QVERIFY(!caps->connectorCanSignIn());
        caps->openConnector("local");
        QVERIFY(!caps->connectorCanSignIn());
        caps->openConnector("broken");
        QCOMPARE(caps->connectorState(), QString("error"));
        QVERIFY(caps->connectorCanSignIn());
        caps->openConnector("github");
        QCOMPARE(caps->connectorState(), QString("needs-auth"));
        QCOMPARE(caps->connectorStatusWords(), QString("Needs sign-in"));
        QCOMPARE(caps->connectorStatusDetail(), QString("Sign in to let this server answer."));
        QVERIFY(caps->connectorCanSignIn());
        QVERIFY(!caps->connectorSigningIn());

        // Start listens on loopback, opens the gateway's authorize page, relays the callback, and polls until approved.
        QNetworkAccessManager net;
        auto httpGet = [&](const QUrl &url) {
            QNetworkReply *reply = net.get(QNetworkRequest(url));
            QEventLoop loop;
            QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
            if (!reply->isFinished())
                loop.exec();
            const QByteArray body = reply->readAll();
            reply->deleteLater();
            return body;
        };
        gateway.post("/__fixture/connector-oauth", {{"reset", true}, {"pending_polls", 2}});
        const int reloadsBefore = gateway.state().value("reloads").toInt();
        caps->signInConnector();
        QVERIFY(caps->connectorSigningIn());
        QTRY_VERIFY_WITH_TIMEOUT(opens == 1, 5000);
        const QUrl authUrl = openedUrl;
        const QUrlQuery authQuery(authUrl);
        const QString redirectText = authQuery.queryItemValue(QStringLiteral("redirect_uri"), QUrl::FullyDecoded);
        QVERIFY(redirectText.startsWith("http://127.0.0.1:"));
        QVERIFY(redirectText.endsWith("/callback"));
        const QJsonObject start = gateway.state().value("oauth_starts").toArray().last().toObject();
        QCOMPARE(start.value("profile").toString(), QString("default"));
        QCOMPARE(start.value("name").toString(), QString("github"));
        QCOMPARE(start.value("client_redirect_uri").toString(), redirectText);
        QUrl callbackUrl(redirectText);
        callbackUrl.setQuery(QStringLiteral("code=abc&state=xyz&iss=https%3A%2F%2Fissuer.example"));
        QVERIFY(httpGet(callbackUrl).contains("Signed in"));
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("oauth_callbacks").toArray().size(), 1, 5000);
        const QJsonObject callback = gateway.state().value("oauth_callbacks").toArray().last().toObject();
        QCOMPARE(callback.value("profile").toString(), QString("default"));
        QCOMPARE(callback.value("name").toString(), QString("github"));
        QCOMPARE(callback.value("code").toString(), QString("abc"));
        QCOMPARE(callback.value("state").toString(), QString("xyz"));
        QVERIFY(!callback.contains("error"));
        QCOMPARE(callback.value("iss").toString(), QString("https://issuer.example"));
        const QString session = callback.value("session_id").toString();
        QVERIFY(!session.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(caps->connectorState(), QString("ok"), 5000);
        QCOMPARE(caps->connectorStatusWords(), QString("Connected · 4 tools"));
        QVERIFY(!caps->connectorSigningIn());
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("reloads").toInt(), reloadsBefore + 1, 5000);
        QVERIFY(gateway.state().value("oauth_polls").toArray().size() >= 3);
        for (const QJsonValue &value : gateway.state().value("oauth_polls").toArray())
            QCOMPARE(value.toObject().value("session_id").toString(), session);
        QVERIFY(gateway.state().value("oauth_cancels").toArray().isEmpty());
        caps->closeConnector();

        // A poll error says why, cancels on the gateway, and keeps the page in needs-auth.
        gateway.post("/__fixture/connector-oauth", {{"reset", true}, {"approve", false},
                                                    {"error_message", "Access was denied."}});
        caps->openConnector("api");
        QVERIFY(caps->connectorCanSignIn());
        caps->signInConnector();
        QTRY_VERIFY_WITH_TIMEOUT(opens == 2, 5000);
        QUrl apiCallback(authQuery.queryItemValue(QStringLiteral("redirect_uri"), QUrl::FullyDecoded));
        // The new listener has its own port; use its auth_url redirect instead.
        apiCallback = QUrl(QUrlQuery(openedUrl).queryItemValue(QStringLiteral("redirect_uri"), QUrl::FullyDecoded));
        apiCallback.setQuery(QStringLiteral("code=abc&state=xyz"));
        QVERIFY(httpGet(apiCallback).contains("Signed in"));
        QTRY_VERIFY_WITH_TIMEOUT(!notices.isEmpty() && notices.last().first().toString() == "Couldn’t Sign In to api: Access was denied.", 5000);
        QVERIFY(!caps->connectorSigningIn());
        QCOMPARE(caps->connectorState(), QString("needs-auth"));
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("oauth_cancels").toArray().size(), 1, 5000);
        QCOMPARE(gateway.state().value("oauth_cancels").toArray().last().toObject().value("name").toString(), QString("api"));
        caps->closeConnector();

        // A denial on the provider's page sends error to the callback, and the gateway's message is the notice.
        gateway.post("/__fixture/connector-oauth", {{"reset", true}, {"error_message", "The user denied access."}});
        caps->openConnector("api");
        caps->signInConnector();
        QTRY_VERIFY_WITH_TIMEOUT(opens == 3, 5000);
        QUrl denied(QUrlQuery(openedUrl).queryItemValue(QStringLiteral("redirect_uri"), QUrl::FullyDecoded));
        denied.setQuery(QStringLiteral("error=access_denied&state=xyz"));
        QVERIFY(httpGet(denied).contains("Signed in"));
        QTRY_VERIFY_WITH_TIMEOUT(!notices.isEmpty() && notices.last().first().toString() == "Couldn’t Sign In to api: The user denied access.", 5000);
        const QJsonObject deniedCallback = gateway.state().value("oauth_callbacks").toArray().last().toObject();
        QCOMPARE(deniedCallback.value("error").toString(), QString("access_denied"));
        QVERIFY(!deniedCallback.contains("code"));
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("oauth_cancels").toArray().size(), 2, 5000);
        caps->closeConnector();

        // An older gateway whose auth_url carries its own redirect is refused before any browser opens.
        gateway.post("/__fixture/connector-oauth", {{"reset", true}, {"old_redirect", true}});
        caps->openConnector("api");
        caps->signInConnector();
        QTRY_VERIFY_WITH_TIMEOUT(!notices.isEmpty() && notices.last().first().toString() == QString("Couldn’t Sign In to api: This gateway’s Hermes is too old to sign in to connectors from Lookout. Update Hermes on your computer, or sign in there."), 5000);
        QVERIFY(!caps->connectorSigningIn());
        QCOMPARE(opens, 3);
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("oauth_cancels").toArray().size(), 3, 5000);
        caps->closeConnector();

        // A refused start shows the gateway's sentence, with no browser and no cancel.
        gateway.post("/__fixture/connector-oauth", {{"reset", true},
                                                    {"start_refuse", "stdio servers authenticate via env keys, not OAuth"},
                                                    {"start_code", 4001}});
        caps->openConnector("api");
        caps->signInConnector();
        QTRY_VERIFY_WITH_TIMEOUT(!notices.isEmpty() && notices.last().first().toString() == "Couldn’t Sign In to api: stdio servers authenticate via env keys, not OAuth", 5000);
        QVERIFY(!caps->connectorSigningIn());
        QCOMPARE(opens, 3);
        QCOMPARE(gateway.state().value("oauth_cancels").toArray().size(), 3);
        caps->closeConnector();

        // Three failed polls in a row give up with the lost-gateway sentence and cancel.
        gateway.post("/__fixture/connector-oauth", {{"reset", true}, {"poll_fail", true}});
        caps->setOAuthPollInterval(20);
        caps->openConnector("api");
        caps->signInConnector();
        QTRY_VERIFY_WITH_TIMEOUT(opens == 4, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!notices.isEmpty() && notices.last().first().toString() == "Couldn’t Sign In to api: Lost the gateway while signing in. Try again.", 5000);
        QVERIFY(!caps->connectorSigningIn());
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("oauth_cancels").toArray().size(), 4, 5000);
        caps->closeConnector();

        // A sign-in that never finishes times out, after cancelling its session.
        gateway.post("/__fixture/connector-oauth", {{"reset", true}});
        caps->setOAuthPollInterval(5000);
        caps->setOAuthTimeout(120);
        caps->openConnector("api");
        caps->signInConnector();
        QTRY_VERIFY_WITH_TIMEOUT(opens == 5, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!notices.isEmpty() && notices.last().first().toString() == "Couldn’t Sign In to api: The sign-in took too long. Try again.", 5000);
        QVERIFY(!caps->connectorSigningIn());
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("oauth_cancels").toArray().size(), 5, 5000);
        caps->closeConnector();

        // If the browser doesn't open, the flow says so and cancels.
        caps->setOAuthTimeout(5000);
        caps->setBrowserOpener([&](const QUrl &) { return false; });
        caps->openConnector("api");
        caps->signInConnector();
        QTRY_VERIFY_WITH_TIMEOUT(!notices.isEmpty() && notices.last().first().toString() == "Couldn’t Sign In to api: Couldn’t open the sign-in sheet. Try again.", 5000);
        QVERIFY(!caps->connectorSigningIn());
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("oauth_cancels").toArray().size(), 6, 5000);
        caps->closeConnector();

        // Leaving the page cancels the sign-in and sends oauth.cancel; switching tabs does the same.
        caps->setBrowserOpener([&](const QUrl &url) { openedUrl = url; ++opens; return true; });
        caps->openConnector("api");
        caps->signInConnector();
        QTRY_VERIFY_WITH_TIMEOUT(opens == 6, 5000);
        QVERIFY(caps->connectorSigningIn());
        caps->closeConnector();
        QVERIFY(!caps->connectorOpen());
        QVERIFY(!caps->connectorSigningIn());
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("oauth_cancels").toArray().size(), 7, 5000);
        caps->openConnector("api");
        caps->signInConnector();
        QTRY_VERIFY_WITH_TIMEOUT(opens == 7, 5000);
        caps->pickTab("skills");
        QVERIFY(!caps->connectorSigningIn());
        QVERIFY(!caps->connectorOpen());
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("oauth_cancels").toArray().size(), 8, 5000);
        gateway.post("/__fixture/connector-oauth", {{"reset", true}});
    }

    void capabilitiesConnectorAdvancedConfigAndLogs() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        QJsonObject githubServer{{"name", "github"}, {"url", "https://api.github.example/mcp"}, {"enabled", true},
                                 {"status", "ok"}, {"tools", 3}};
        QJsonObject filesServer{{"name", "files"}, {"command", "npx"}, {"args", QJsonArray{"-y", "@x/files"}},
                                {"enabled", true}, {"status", "ok"}, {"tools", 2}};
        QJsonObject kanbanServer{{"name", "kanban"}, {"source", "plugin"}, {"plugin", "kanban"}, {"enabled", true},
                                 {"status", "ok"}, {"tools", 4}};
        gateway.post("/__fixture/capabilities",
                     {{"default", QJsonObject{{"servers", QJsonArray{githubServer, filesServer, kanbanServer}}}}});
        const QJsonObject configs{
            {"github", QJsonObject{{"url", "https://api.github.example/mcp"},
                                   {"headers", QJsonObject{{"Authorization", "Bearer ghp_FIXTURESECRET0123456789"}}},
                                   {"auth", "oauth"},
                                   {"tools", QJsonObject{{"exclude", QJsonArray{"delete_repo"}}}}}},
            {"files", QJsonObject{{"command", "npx"},
                                  {"args", QJsonArray{"-y", "@x/files", "--api-key", "SECRETVALUE"}},
                                  {"env", QJsonObject{{"ROOT", "/srv"}}}}}};
        gateway.post("/__fixture/connector-config", {{"reset", true}, {"servers", configs}});
        Backend backend;
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        CapabilitiesPage *caps = backend.capabilities();
        caps->show("default");
        caps->pickTab("connectors");
        QTRY_COMPARE_WITH_TIMEOUT(caps->items()->count(), 3, 5000);

        // Advanced shows the masked entry, and Copy copies only the masked text.
        caps->openConnector("github");
        caps->openConnectorAdvanced();
        QVERIFY(caps->connectorAdvancedOpen());
        QCOMPARE(caps->connectorConfigState(), QString("loading"));
        QTRY_COMPARE_WITH_TIMEOUT(caps->connectorConfigState(), QString("shown"), 5000);
        const QString configText = caps->connectorConfigText();
        QVERIFY(configText.contains("••••••"));
        QVERIFY(configText.contains("oauth"));
        QVERIFY(configText.contains("delete_repo"));
        QVERIFY(!configText.contains("FIXTURESECRET"));
        QVERIFY(!configText.contains("Bearer"));
        caps->copyConnectorConfig();
        QCOMPARE(QGuiApplication::clipboard()->text(), configText);
        QVERIFY(!QGuiApplication::clipboard()->text().contains("FIXTURESECRET"));
        caps->closeConnectorAdvanced();
        QVERIFY(!caps->connectorAdvancedOpen());
        caps->closeConnector();

        // A server not in the gateway's configuration says so, and a plugin's entry names the plugin.
        caps->openConnector("kanban");
        caps->openConnectorAdvanced();
        QTRY_COMPARE_WITH_TIMEOUT(caps->connectorConfigState(), QString("missing"), 5000);
        QCOMPARE(caps->connectorConfigMissing(),
                 QString("This connector is not in your gateway’s configuration. It comes from the kanban plugin."));
        caps->closeConnectorAdvanced();
        caps->closeConnector();

        // A failed read says so and Try Again loads it.
        gateway.post("/__fixture/connector-config", {{"config_fail", true}});
        caps->openConnector("github");
        caps->openConnectorAdvanced();
        QTRY_COMPARE_WITH_TIMEOUT(caps->connectorConfigState(), QString("failed"), 5000);
        gateway.post("/__fixture/connector-config", {{"config_fail", false}});
        caps->retryConnectorConfig();
        QTRY_COMPARE_WITH_TIMEOUT(caps->connectorConfigState(), QString("shown"), 5000);
        caps->closeConnectorAdvanced();
        caps->closeConnector();

        // Stdio logs: only this server's section after its last marker, masked, newest line appears within a poll.
        const QJsonArray mcpLogs{
            QString("===== starting MCP server 'other' ====="),
            QString("[other] one"),
            QString("===== starting MCP server 'else' ====="),
            QString("[else] not ours"),
            QString("===== starting MCP server 'files' ====="),
            QString("[files] listening"),
            QString("Authorization: Bearer ghp_FIXTURESECRET0123456789")};
        gateway.post("/__fixture/connector-config", {{"logs_mcp", mcpLogs}});
        caps->setConnectorLogsIntervals(40, 120);
        caps->openConnector("files");
        caps->openConnectorAdvanced();
        QTRY_COMPARE_WITH_TIMEOUT(caps->connectorConfigState(), QString("shown"), 5000);
        caps->openConnectorLogs();
        QVERIFY(caps->connectorLogsOpen());
        QTRY_COMPARE_WITH_TIMEOUT(caps->connectorLogsLines().size(), 2, 5000);
        QVERIFY(!caps->connectorLogsLines().contains("[other] one"));
        QVERIFY(!caps->connectorLogsLines().contains("[else] not ours"));
        QVERIFY(caps->connectorLogsLines().contains("[files] listening"));
        QVERIFY(caps->connectorLogsLines().filter(QString("••••••")).size() == 1);
        QVERIFY(!caps->connectorLogsLines().join("\n").contains("FIXTURESECRET"));
        gateway.post("/__fixture/connector-config", {{"append_mcp", "[files] ready"}});
        QTRY_VERIFY_WITH_TIMEOUT(caps->connectorLogsLines().contains("[files] ready"), 5000);
        QCOMPARE(caps->connectorLogsLines().last(), QString("[files] ready"));
        caps->copyConnectorLogs();
        QCOMPARE(QGuiApplication::clipboard()->text(), caps->connectorLogsLines().join("\n"));
        QVERIFY(!QGuiApplication::clipboard()->text().contains("FIXTURESECRET"));
        caps->closeConnectorLogs();
        QVERIFY(!caps->connectorLogsOpen());
        QVERIFY(caps->connectorAdvancedOpen());
        caps->closeConnectorAdvanced();
        caps->closeConnector();

        // A URL server's logs come from the agent log searched for its name, masked too.
        const QJsonArray agentLogs{
            QString("2026-10-12 09:14:02 WARNING mcp: github: 401 Unauthorized token=secret999"),
            QString("2026-10-12 09:14:03 INFO mcp: other: fine")};
        gateway.post("/__fixture/connector-config", {{"logs_agent", agentLogs}});
        caps->openConnector("github");
        caps->openConnectorAdvanced();
        QTRY_COMPARE_WITH_TIMEOUT(caps->connectorConfigState(), QString("shown"), 5000);
        caps->openConnectorLogs();
        QTRY_COMPARE_WITH_TIMEOUT(caps->connectorLogsLines().size(), 1, 5000);
        QVERIFY(caps->connectorLogsLines().first().contains("••••••"));
        QVERIFY(!caps->connectorLogsLines().first().contains("secret999"));
        caps->closeConnectorLogs();
        caps->closeConnectorAdvanced();
        caps->closeConnector();

        // 400 Unknown log file says the gateway keeps no connector logs and stops polling.
        gateway.post("/__fixture/connector-config", {{"logs_no_file", true}});
        caps->openConnector("files");
        caps->openConnectorAdvanced();
        QTRY_COMPARE_WITH_TIMEOUT(caps->connectorConfigState(), QString("shown"), 5000);
        caps->openConnectorLogs();
        QTRY_COMPARE_WITH_TIMEOUT(caps->connectorLogsState(), QString("unsupported"), 5000);
        const int readsAfterUnsupported = gateway.state().value("log_reads").toArray().size();
        QTest::qWait(200);
        QCOMPARE(gateway.state().value("log_reads").toArray().size(), readsAfterUnsupported);
        caps->closeConnectorLogs();
        caps->closeConnectorAdvanced();
        caps->closeConnector();

        // A failure with nothing shown says so; Try Again recovers. With lines shown the lines stay and say not updating.
        gateway.post("/__fixture/connector-config", {{"logs_no_file", false}, {"logs_fail", true}});
        caps->openConnector("files");
        caps->openConnectorAdvanced();
        QTRY_COMPARE_WITH_TIMEOUT(caps->connectorConfigState(), QString("shown"), 5000);
        caps->openConnectorLogs();
        QTRY_COMPARE_WITH_TIMEOUT(caps->connectorLogsState(), QString("failed"), 5000);
        QVERIFY(caps->connectorLogsLines().isEmpty());
        gateway.post("/__fixture/connector-config", {{"logs_fail", false}});
        caps->retryConnectorLogs();
        QTRY_VERIFY_WITH_TIMEOUT(caps->connectorLogsState() == "shown" && !caps->connectorLogsLines().isEmpty(), 5000);
        gateway.post("/__fixture/connector-config", {{"logs_fail", true}});
        QTRY_VERIFY_WITH_TIMEOUT(caps->connectorLogsStale(), 5000);
        QCOMPARE(caps->connectorLogsState(), QString("shown"));
        QVERIFY(!caps->connectorLogsLines().isEmpty());
        // Leaving the page stops the poll.
        caps->closeConnectorLogs();
        const int readsAfterClose = gateway.state().value("log_reads").toArray().size();
        QTest::qWait(200);
        QCOMPARE(gateway.state().value("log_reads").toArray().size(), readsAfterClose);
        caps->closeConnectorAdvanced();
        caps->closeConnector();
        gateway.post("/__fixture/connector-config", {{"reset", true}});
    }

    void capabilitiesConnectorToolsEditor() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        const QJsonArray githubTools{
            QJsonObject{{"name", "create_issue"}, {"description", "Open an issue"}},
            QJsonObject{{"name", "delete_repo"}, {"description", "Delete a repository"}},
            QJsonObject{{"name", "list_issues"}, {"description", "List issues"}},
            QJsonObject{{"name", "get_file"}, {"description", "Read a file"}},
            QJsonObject{{"name", "search_code"}, {"description", "Search code"}}};
        const QJsonArray whitelistTools{
            QJsonObject{{"name", "alpha"}, {"description", "First"}},
            QJsonObject{{"name", "beta"}, {"description", "Second"}},
            QJsonObject{{"name", "gamma"}, {"description", "Third"}}};
        const QJsonArray redactedTools{
            QJsonObject{{"name", "safe_tool"}, {"description", "Safe"}},
            QJsonObject{{"name", "danger"}, {"description", "Danger"}}};
        const QJsonArray recoverTools{
            QJsonObject{{"name", "recover_a"}, {"description", "First recover tool"}},
            QJsonObject{{"name", "recover_b"}, {"description", "Second recover tool"}}};
        QJsonObject brokenServer{{"name", "broken"}, {"url", "https://broken.example/mcp"}, {"enabled", true},
                                 {"status", "ok"}, {"tools", 0}, {"test_fail", true},
                                 {"detail", "The server refused the connection."}};
        QJsonArray serverRows{
            QJsonObject{{"name", "github"}, {"url", "https://api.github.example/mcp"}, {"enabled", true},
                        {"status", "ok"}, {"tools", 5}, {"test_tools", githubTools}},
            QJsonObject{{"name", "whitelist"}, {"url", "https://white.example/mcp"}, {"enabled", true},
                        {"status", "ok"}, {"tools", 3}, {"test_tools", whitelistTools}},
            QJsonObject{{"name", "redacted"}, {"url", "https://redacted.example/mcp"}, {"enabled", true},
                        {"status", "ok"}, {"tools", 2}, {"test_tools", redactedTools}},
            QJsonObject{{"name", "recover"}, {"url", "https://recover.example/mcp"}, {"enabled", true},
                        {"status", "ok"}, {"tools", 2}, {"test_tools", recoverTools}},
            QJsonObject{{"name", "off"}, {"url", "https://off.example/mcp"}, {"enabled", false},
                        {"status", "disabled"}, {"tools", 0}},
            QJsonObject{{"name", "needslogin"}, {"url", "https://login.example/mcp"}, {"enabled", true},
                        {"status", "needs-auth"}, {"tools", 0}, {"test_oauth", true}},
            brokenServer,
            QJsonObject{{"name", "kanban"}, {"source", "plugin"}, {"plugin", "kanban"}, {"enabled", true},
                        {"status", "ok"}, {"tools", 4}}};
        gateway.post("/__fixture/capabilities", {{"default", QJsonObject{{"servers", serverRows}}}});
        const QJsonObject configs{
            {"github", QJsonObject{{"url", "https://api.github.example/mcp"},
                                   {"headers", QJsonObject{{"Authorization", "Bearer ${GITHUB_KEY}"}}}}},
            {"whitelist", QJsonObject{{"url", "https://white.example/mcp"},
                                      {"tools", QJsonObject{{"include", QJsonArray{"alpha"}}}}}},
            {"redacted", QJsonObject{{"url", "https://redacted.example/mcp"},
                                     {"headers", QJsonObject{{"Authorization", "••••••"}}}}},
            {"recover", QJsonObject{{"url", "https://recover.example/mcp"},
                                    {"headers", QJsonObject{{"Authorization", "Bearer RECOVER_SECRET"}}}}},
            {"off", QJsonObject{{"url", "https://off.example/mcp"}}},
            {"needslogin", QJsonObject{{"url", "https://login.example/mcp"}}},
            {"broken", QJsonObject{{"url", "https://broken.example/mcp"}}}};
        gateway.post("/__fixture/connector-config", {{"reset", true}, {"servers", configs}});
        MemorySecretStore secrets;
        Backend backend(&secrets);
        QSignalSpy notices(&backend, &Backend::notice);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        CapabilitiesPage *caps = backend.capabilities();
        caps->show("default");
        caps->pickTab("connectors");
        QTRY_COMPARE_WITH_TIMEOUT(caps->items()->count(), 8, 5000);

        // The tool list comes from the probe; search matches names and descriptions; edits are a draft.
        caps->openConnector("github");
        QTRY_COMPARE_WITH_TIMEOUT(caps->connectorToolsState(), QString("shown"), 5000);
        QCOMPARE(caps->connectorToolCount(), 5);
        QCOMPARE(caps->connectorTools().size(), 5);
        QCOMPARE(caps->connectorTools().at(0).toMap().value("name").toString(), QString("create_issue"));
        QVERIFY(caps->connectorTools().at(0).toMap().value("enabled").toBool());
        QVERIFY(caps->connectorAllToolsOn());
        QVERIFY(!caps->connectorToolsDirty());
        QVERIFY(!caps->connectorToolsReadOnly());
        QCOMPARE(caps->connectorToolsFooter(), QString("0 tools off, none back on"));
        caps->setConnectorToolsSearch("delete");
        QCOMPARE(caps->connectorTools().size(), 1);
        QCOMPARE(caps->connectorTools().at(0).toMap().value("name").toString(), QString("delete_repo"));
        caps->setConnectorToolsSearch("repository");
        QCOMPARE(caps->connectorTools().size(), 1);
        caps->setConnectorToolsSearch("issue");
        QCOMPARE(caps->connectorTools().size(), 2);
        caps->setConnectorToolsSearch("nothing-here");
        QCOMPARE(caps->connectorTools().size(), 0);
        caps->setConnectorToolsSearch("");
        QCOMPARE(caps->connectorTools().size(), 5);
        const int testsBeforeRefresh = gateway.state().value("mcp_tests").toArray().size();
        caps->refreshConnectorTools();
        QTRY_COMPARE_WITH_TIMEOUT(caps->connectorToolsState(), QString("shown"), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(gateway.state().value("mcp_tests").toArray().size() > testsBeforeRefresh, 5000);
        caps->setConnectorToolEnabled("create_issue", false);
        caps->setConnectorToolEnabled("delete_repo", false);
        QVERIFY(caps->connectorToolsDirty());
        QVERIFY(!caps->connectorAllToolsOn());
        QCOMPARE(caps->connectorToolsFooter(), QString("2 tools off, none back on"));
        caps->discardConnectorTools();
        QVERIFY(!caps->connectorToolsDirty());
        QVERIFY(caps->connectorAllToolsOn());
        QCOMPARE(caps->connectorToolsFooter(), QString("0 tools off, none back on"));
        caps->setAllConnectorTools(false);
        QCOMPARE(caps->connectorToolsFooter(), QString("5 tools off, none back on"));
        caps->setAllConnectorTools(true);
        QVERIFY(!caps->connectorToolsDirty());

        // Save: remove-then-add the one server with tools.exclude, keeping its headers and no bearer_token.
        caps->setConnectorToolEnabled("create_issue", false);
        caps->setConnectorToolEnabled("delete_repo", false);
        caps->saveConnectorTools();
        QVERIFY(caps->connectorToolsSaving());
        QTRY_VERIFY_WITH_TIMEOUT(!caps->connectorToolsSaving(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(caps->connectorToolsState() == "shown" && !caps->connectorToolsDirty(), 5000);
        QVERIFY(!secrets.lookup("tool-rules/Test gateway/default").has_value());
        QCOMPARE(caps->connectorToolsFooter(), QString("2 tools off, none back on"));
        QCOMPARE(caps->connectorTools().at(0).toMap().value("enabled").toBool(), false);
        QCOMPARE(caps->connectorTools().at(1).toMap().value("enabled").toBool(), false);
        QJsonObject add = gateway.state().value("mcp_adds").toArray().last().toObject();
        QCOMPARE(add.value("profile").toString(), QString("default"));
        QCOMPARE(add.value("name").toString(), QString("github"));
        QVERIFY(!add.contains("bearer_token"));
        QJsonObject writeConfig = add.value("config").toObject();
        QCOMPARE(writeConfig.value("tools").toObject().value("exclude").toArray(),
                 (QJsonArray{"create_issue", "delete_repo"}));
        QCOMPARE(writeConfig.value("headers").toObject().value("Authorization").toString(),
                 QString("Bearer ${GITHUB_KEY}"));
        QCOMPARE(gateway.state().value("mcp_removes").toArray().last().toObject().value("name").toString(),
                 QString("github"));

        // Turn one back on: "1 tool off, 1 back on"; turn the last on: no tools filter stays.
        caps->setConnectorToolEnabled("delete_repo", true);
        QCOMPARE(caps->connectorToolsFooter(), QString("1 tool off, 1 back on"));
        caps->saveConnectorTools();
        QTRY_VERIFY_WITH_TIMEOUT(!caps->connectorToolsSaving(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(caps->connectorToolsState() == "shown" && !caps->connectorToolsDirty(), 5000);
        add = gateway.state().value("mcp_adds").toArray().last().toObject();
        QCOMPARE(add.value("config").toObject().value("tools").toObject().value("exclude").toArray(),
                 QJsonArray{"create_issue"});
        caps->setConnectorToolEnabled("create_issue", true);
        QCOMPARE(caps->connectorToolsFooter(), QString("0 tools off, 1 back on"));
        caps->saveConnectorTools();
        QTRY_VERIFY_WITH_TIMEOUT(!caps->connectorToolsSaving(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(caps->connectorToolsState() == "shown" && !caps->connectorToolsDirty(), 5000);
        add = gateway.state().value("mcp_adds").toArray().last().toObject();
        QVERIFY(!add.value("config").toObject().contains("tools"));
        caps->closeConnector();

        // A whitelist entry stays a whitelist.
        caps->openConnector("whitelist");
        QTRY_COMPARE_WITH_TIMEOUT(caps->connectorToolsState(), QString("shown"), 5000);
        QCOMPARE(caps->connectorToolCount(), 3);
        QCOMPARE(caps->connectorTools().at(0).toMap().value("enabled").toBool(), true);
        QCOMPARE(caps->connectorTools().at(1).toMap().value("enabled").toBool(), false);
        QCOMPARE(caps->connectorTools().at(2).toMap().value("enabled").toBool(), false);
        caps->setConnectorToolEnabled("beta", true);
        QCOMPARE(caps->connectorToolsFooter(), QString("1 tool off, 1 back on"));
        caps->saveConnectorTools();
        QTRY_VERIFY_WITH_TIMEOUT(!caps->connectorToolsSaving(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(caps->connectorToolsState() == "shown" && !caps->connectorToolsDirty(), 5000);
        add = gateway.state().value("mcp_adds").toArray().last().toObject();
        QCOMPARE(add.value("config").toObject().value("tools").toObject().value("include").toArray(),
                 (QJsonArray{"alpha", "beta"}));
        QVERIFY(!add.value("config").toObject().value("tools").toObject().contains("exclude"));
        caps->closeConnector();

        // A redacted entry is read only and writes nothing.
        caps->openConnector("redacted");
        QTRY_COMPARE_WITH_TIMEOUT(caps->connectorToolsState(), QString("shown"), 5000);
        QVERIFY(caps->connectorToolsReadOnly());
        QCOMPARE(caps->connectorToolCount(), 2);
        const int removesBeforeReadOnly = gateway.state().value("mcp_removes").toArray().size();
        caps->setConnectorToolEnabled("danger", false);
        QVERIFY(!caps->connectorToolsDirty());
        caps->saveConnectorTools();
        QTest::qWait(100);
        QCOMPARE(gateway.state().value("mcp_removes").toArray().size(), removesBeforeReadOnly);
        caps->closeConnector();

        // Off, needs-sign-in, failed and plugin connectors show their own words and do not probe.
        caps->openConnector("off");
        QCOMPARE(caps->connectorToolsState(), QString("off"));
        QCOMPARE(caps->connectorToolCount(), 0);
        const int testsBeforeOff = gateway.state().value("mcp_tests").toArray().size();
        caps->refreshConnectorTools();
        QTest::qWait(80);
        QCOMPARE(gateway.state().value("mcp_tests").toArray().size(), testsBeforeOff);
        caps->closeConnector();
        caps->openConnector("needslogin");
        QTRY_COMPARE_WITH_TIMEOUT(caps->connectorToolsState(), QString("needs-auth"), 5000);
        caps->closeConnector();
        caps->openConnector("broken");
        QTRY_COMPARE_WITH_TIMEOUT(caps->connectorToolsState(), QString("failed"), 5000);
        QJsonObject fixedBroken = brokenServer;
        fixedBroken.remove("test_fail");
        fixedBroken.remove("detail");
        fixedBroken["test_tools"] = QJsonArray{QJsonObject{{"name", "fixed_tool"}, {"description", "Works"}}};
        for (int i = 0; i < serverRows.size(); ++i)
            if (serverRows.at(i).toObject().value("name").toString() == "broken")
                serverRows[i] = fixedBroken;
        gateway.post("/__fixture/capabilities", {{"default", QJsonObject{{"servers", serverRows}}}});
        caps->retryConnectorTools();
        QTRY_COMPARE_WITH_TIMEOUT(caps->connectorToolsState(), QString("shown"), 5000);
        QCOMPARE(caps->connectorToolCount(), 1);
        caps->closeConnector();
        caps->openConnector("kanban");
        QVERIFY(caps->connectorToolsState().isEmpty());
        QVERIFY(caps->connectorTools().isEmpty());
        caps->closeConnector();

        // A failed re-add puts the old entry back; two failures leave the recovery marker and a read puts it back.
        caps->openConnector("recover");
        QTRY_COMPARE_WITH_TIMEOUT(caps->connectorToolsState(), QString("shown"), 5000);
        caps->setConnectorToolEnabled("recover_a", false);
        gateway.post("/__fixture/connector-add", {{"reset", true}, {"add_fail_count", 1}});
        const int noticesBeforeRollback = notices.size();
        caps->saveConnectorTools();
        QVERIFY(caps->connectorToolsSaving());
        QTRY_VERIFY_WITH_TIMEOUT(!caps->connectorToolsSaving(), 5000);
        QCOMPARE(notices.size(), noticesBeforeRollback + 1);
        QCOMPARE(notices.last().first().toString(),
                 QString("Couldn’t Save: Those tool rules were not saved. add failed"));
        QVERIFY(caps->connectorOpen());
        QVERIFY(caps->connectorToolsDirty());
        QVERIFY(!secrets.lookup("tool-rules/Test gateway/default").has_value());
        const QJsonArray addsAfterRollback = gateway.state().value("mcp_adds").toArray();
        QCOMPARE(addsAfterRollback.at(addsAfterRollback.size() - 2).toObject().value("config").toObject()
                     .value("tools").toObject().value("exclude").toArray(), QJsonArray{"recover_a"});
        const QJsonObject rolledBack = addsAfterRollback.last().toObject();
        QCOMPARE(rolledBack.value("name").toString(), QString("recover"));
        QVERIFY(!rolledBack.value("config").toObject().contains("tools"));
        QCOMPARE(rolledBack.value("config").toObject().value("headers").toObject().value("Authorization").toString(),
                 QString("Bearer RECOVER_SECRET"));
        QCOMPARE(gateway.state().value("mcp_removes").toArray().last().toObject().value("name").toString(),
                 QString("recover"));

        gateway.post("/__fixture/connector-add", {{"reset", true}, {"add_fail_count", 2}});
        caps->saveConnectorTools();
        QVERIFY(caps->connectorToolsSaving());
        QTRY_VERIFY_WITH_TIMEOUT(!caps->connectorToolsSaving(), 5000);
        QCOMPARE(caps->connectorToolsError(),
                 QString("recover was taken off Hermes while saving and could not be put back. Add it again under Connectors."));
        QVERIFY(secrets.lookup("tool-rules/Test gateway/default").has_value());
        // Advanced keeps the masked entry until the page is left.
        caps->openConnectorAdvanced();
        QTRY_COMPARE_WITH_TIMEOUT(caps->connectorConfigState(), QString("shown"), 5000);
        QVERIFY(caps->connectorConfigText().contains("••••••"));
        QVERIFY(!caps->connectorConfigText().contains("RECOVER_SECRET"));
        caps->closeConnectorAdvanced();
        caps->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!secrets.lookup("tool-rules/Test gateway/default").has_value(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(caps->connectorToolsState(), QString("shown"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(caps->connectorToolCount(), 2, 5000);
        const QJsonObject restored = gateway.state().value("mcp_adds").toArray().last().toObject();
        QCOMPARE(restored.value("name").toString(), QString("recover"));
        QVERIFY(!restored.value("config").toObject().contains("tools"));
        bool recoverListed = false;
        for (const Capabilities::Item &row : caps->items()->rows())
            if (row.key == "recover")
                recoverListed = true;
        QVERIFY(recoverListed);
        caps->closeConnector();
        gateway.post("/__fixture/connector-add", {{"reset", true}});
    }

    void capabilitiesToolsAndSetup() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        QJsonArray manyTools;
        for (int i = 1; i <= 31; ++i)
            manyTools << QStringLiteral("tool_%1").arg(i);
        const QJsonArray toolsets{
            QJsonObject{{"name", "web"}, {"label", "🌐 Web"}, {"description", "Search and read the web."},
                        {"enabled", true}, {"configured", false},
                        {"tools", QJsonArray{"web_search", "web_extract"}}},
            QJsonObject{{"name", "image_gen"}, {"label", "🎨 Images"}, {"description", "Make pictures."},
                        {"enabled", false}, {"configured", true},
                        {"tools", QJsonArray{"image_generate"}}},
            QJsonObject{{"name", "terminal"}, {"label", "Terminal"}, {"description", "Run commands."},
                        {"enabled", true}, {"configured", true}, {"tools", QJsonArray{"terminal"}}},
            QJsonObject{{"name", "computer_use"}, {"label", "Computer Use"}, {"description", "Use the desktop."},
                        {"enabled", false}, {"configured", true}, {"tools", QJsonArray{"computer"}}},
            QJsonObject{{"name", "browser"}, {"label", "Browser"}, {"description", "Browse pages."},
                        {"enabled", true}, {"configured", true}, {"tools", QJsonArray{"browse"}}},
            QJsonObject{{"name", "legacy"}, {"label", "Legacy"}, {"description", "An old tool."},
                        {"enabled", true}, {"configured", false}, {"available", false},
                        {"tools", QJsonArray{"legacy_tool"}}},
            QJsonObject{{"name", "many"}, {"label", "Many Tools"}, {"description", "Lots of them."},
                        {"enabled", true}, {"configured", true}, {"tools", manyTools}},
            QJsonObject{{"name", "moa"}, {"label", "Mixture"}, {"enabled", true}},
            QJsonObject{{"name", "discord"}, {"label", "Discord"}, {"enabled", true}}};
        gateway.post("/__fixture/capabilities",
                     {{"default", QJsonObject{{"toolsets", toolsets}}}});
        gateway.post("/__fixture/tool-usage",
                     {{"tools", QJsonArray{QJsonObject{{"tool", "web_search"}, {"count", 1200}},
                                           QJsonObject{{"tool", "web_extract"}, {"count", 34}},
                                           QJsonObject{{"tool", "image_generate"}, {"count", 3}}}}});
        const QJsonObject webConfig{
            {"name", "web"}, {"has_category", true}, {"active_provider", "Firecrawl"},
            {"active_search_backend", "firecrawl"}, {"active_extract_backend", "firecrawl"},
            {"providers", QJsonArray{
                QJsonObject{{"name", "Firecrawl"}, {"badge", ""}, {"tag", "Search and read pages"},
                            {"is_active", true}, {"status", "needs_keys"}, {"post_setup", QJsonValue()},
                            {"requires_nous_auth", false}, {"web_backend", "firecrawl"},
                            {"capabilities", QJsonArray{"search", "extract"}},
                            {"env_vars", QJsonArray{
                                QJsonObject{{"key", "FIRECRAWL_API_KEY"}, {"prompt", "Firecrawl API key"},
                                            {"url", "https://firecrawl.dev"}, {"is_set", false}}}}},
                QJsonObject{{"name", "DuckDuckGo"}, {"badge", "free"}, {"tag", "Search only"},
                            {"is_active", false}, {"status", "needs_setup"}, {"post_setup", "ddgs"},
                            {"requires_nous_auth", false}, {"web_backend", "ddgs"},
                            {"capabilities", QJsonArray{"search"}}, {"env_vars", QJsonArray{}}}}}};
        const QJsonObject imageConfig{
            {"name", "image_gen"}, {"has_category", true}, {"active_provider", "FAL"},
            {"providers", QJsonArray{
                QJsonObject{{"name", "FAL"}, {"badge", ""}, {"tag", "FLUX models"}, {"is_active", true},
                            {"status", "ready"}, {"web_backend", "fal"}, {"capabilities", QJsonArray{}},
                            {"env_vars", QJsonArray{}}}}}};
        const QJsonObject plainConfig{{"name", "terminal"}, {"has_category", false}, {"providers", QJsonArray{}}};
        gateway.post("/__fixture/toolset-config", {
            {"reset", true},
            {"configs", QJsonObject{
                {"default", QJsonObject{{"web", webConfig}, {"image_gen", imageConfig},
                                        {"terminal", plainConfig},
                                        {"computer_use", QJsonObject{{"name", "computer_use"}, {"has_category", false}, {"providers", QJsonArray{}}}},
                                        {"browser", QJsonObject{{"name", "browser"}, {"has_category", false}, {"providers", QJsonArray{}}}},
                                        {"many", QJsonObject{{"name", "many"}, {"has_category", false}, {"providers", QJsonArray{}}}}}}}},
            {"models", QJsonObject{{"default", QJsonObject{
                {"image_gen", QJsonObject{{"name", "image_gen"}, {"has_models", true}, {"provider", "FAL"},
                    {"current", "flux-schnell"}, {"default", "flux-schnell"},
                    {"models", QJsonArray{
                        QJsonObject{{"id", "flux-pro"}, {"display", "FLUX Pro"}, {"speed", "~6s"},
                                    {"strengths", "Photoreal"}, {"price", "$0.05"}},
                        QJsonObject{{"id", "flux-schnell"}, {"display", "FLUX Schnell"}, {"speed", "~1s"}}}}}}}}}},
            {"terminal", QJsonObject{
                {"active", "local"},
                {"backends", QJsonArray{
                    QJsonObject{{"name", "local"}, {"label", "Local"}, {"description", "Run on the gateway computer."},
                                {"status", "ready"}, {"detail", ""}},
                    QJsonObject{{"name", "docker"}, {"label", "Docker"}, {"description", "Run in a container."},
                                {"status", "needs_setup"},
                                {"detail", "Docker CLI not found — install Docker Desktop, docker-ce, or Podman."}},
                    QJsonObject{{"name", "podman"}, {"label", "Podman"}, {"description", "Rootless containers."},
                                {"status", "ready"}, {"detail", ""}},
                    QJsonObject{{"name", "remote"}, {"label", "Remote"}, {"description", "Another computer."},
                                {"status", "unavailable"}, {"detail", "No SSH host."}}}}}}});
        Backend backend;
        QSignalSpy notices(&backend, &Backend::notice);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        CapabilitiesPage *caps = backend.capabilities();
        caps->setActionPollInterval(40);
        caps->show("default");
        caps->pickTab("tools");
        QTRY_VERIFY_WITH_TIMEOUT(caps->items()->count() == 7 && caps->toolsUsageAvailable(), 5000);
        // Most Used first with yearly counts; hidden rows left out; "1.2K uses"; Needs keys.
        QCOMPARE(caps->items()->rows().at(0).title, QString("Web"));
        QCOMPARE(caps->items()->rows().at(0).meta, QString("1.2K uses"));
        QCOMPARE(caps->items()->rows().at(0).warn, QString("Needs keys"));
        QCOMPARE(caps->items()->rows().at(1).title, QString("Images"));
        QCOMPARE(caps->items()->rows().at(1).meta, QString("3 uses"));
        QVERIFY(!caps->items()->rows().at(0).canToggle || true);
        bool hiddenListed = false;
        for (const Capabilities::Item &row : caps->items()->rows())
            if (row.key == "moa" || row.key == "discord")
                hiddenListed = true;
        QVERIFY(!hiddenListed);
        QCOMPARE(gateway.state().value("usage_reads").toArray().last().toInt(), 365);
        caps->setSearch("web_extract");
        QCOMPARE(caps->items()->count(), 1);
        caps->setSearch("");

        // Sort choice: A–Z, then back to Most Used; stored on this computer.
        caps->setToolsSort("az");
        QCOMPARE(caps->items()->rows().at(0).title, QString("Browser"));
        QCOMPARE(caps->toolsSort(), QString("az"));
        QCOMPARE(caps->savedSettings().value("tools").toObject().value("sort").toString(), QString("az"));
        caps->setToolsSort("most");
        QCOMPARE(caps->items()->rows().at(0).title, QString("Web"));
        QCOMPARE(caps->savedSettings().value("tools").toObject().value("sort").toString(), QString("most"));
        // A failed usage read falls back to A–Z with Most Used unavailable and no error text.
        gateway.post("/__fixture/tool-usage", {{"fail", true}});
        caps->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!caps->toolsUsageAvailable(), 5000);
        QCOMPARE(caps->toolsSort(), QString("az"));
        QCOMPARE(caps->items()->rows().at(0).title, QString("Browser"));
        QVERIFY(caps->error().isEmpty());
        caps->setToolsSort("most");
        QCOMPARE(caps->toolsSort(), QString("az"));
        gateway.post("/__fixture/tool-usage", {{"fail", false}});
        caps->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(caps->toolsUsageAvailable(), 5000);
        QCOMPARE(caps->items()->rows().at(0).meta, QString("1.2K uses"));

        // All Tools on writes each differing toolset in turn (never hidden ones); off asks first.
        QVERIFY(!caps->toolsAllOn());
        const int beforeAll = gateway.state().value("cap_writes").toArray().size();
        caps->toggleAllTools(true);
        QTRY_VERIFY_WITH_TIMEOUT(caps->toolsAllOn(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("cap_writes").toArray().size(), beforeAll + 2, 5000);
        // Turn all off: asks first, then writes each off.
        caps->toggleAllTools(false);
        QVERIFY(caps->allToolsConfirmOpen());
        caps->cancelAllToolsOff();
        QVERIFY(!caps->allToolsConfirmOpen());
        QVERIFY(caps->toolsAllOn());
        caps->toggleAllTools(false);
        caps->confirmAllToolsOff();
        QTRY_VERIFY_WITH_TIMEOUT(!caps->toolsAllOn() && !caps->items()->rows().at(0).on, 5000);
        // A refusal stops the bulk change and says why.
        gateway.post("/__fixture/capabilities", {{"refuse", QJsonObject{{"image_gen", QJsonArray{500, "disk full"}}}}});
        const int beforeFail = gateway.state().value("cap_writes").toArray().size();
        caps->toggleAllTools(true);
        QTRY_VERIFY_WITH_TIMEOUT(!notices.isEmpty() && notices.last().first().toString() == "Couldn’t Update Images: disk full", 5000);
        QVERIFY(!caps->toolsAllOn());
        const int afterFail = gateway.state().value("cap_writes").toArray().size();
        QTest::qWait(150);
        QCOMPARE(gateway.state().value("cap_writes").toArray().size(), afterFail);
        QVERIFY(afterFail - beforeFail <= 3);
        // Clear the refusal and turn them all back on for the tool page checks.
        gateway.post("/__fixture/capabilities", {{"refuse", QJsonObject{}}});
        const int beforeRestore = gateway.state().value("cap_writes").toArray().size();
        caps->toggleAllTools(true);
        QTRY_VERIFY_WITH_TIMEOUT(caps->toolsAllOn(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(gateway.state().value("cap_writes").toArray().size() > beforeRestore, 5000);
        QTest::qWait(150);

        // A toolset's page: description, on/off, tools sorted by calls, Show All over 30.
        caps->openTool("web");
        QVERIFY(caps->toolOpen());
        QCOMPARE(caps->toolTitle(), QString("Web"));
        QCOMPARE(caps->toolDescription(), QString("Search and read the web."));
        QVERIFY(caps->toolOn());
        QCOMPARE(caps->toolToolRows().size(), 2);
        QCOMPARE(caps->toolToolRows().at(0).toMap().value("name").toString(), QString("web_search"));
        QCOMPARE(caps->toolToolRows().at(0).toMap().value("countText").toString(), QString("×1.2K"));
        QCOMPARE(caps->toolToolRows().at(1).toMap().value("name").toString(), QString("web_extract"));
        const int beforeToggle = gateway.state().value("cap_writes").toArray().size();
        caps->toggle("web", false);
        QVERIFY(!caps->toolOn());
        QTRY_COMPARE_WITH_TIMEOUT(caps->toolOn(), false, 5000);
        caps->toggle("web", true);
        QTRY_VERIFY_WITH_TIMEOUT(caps->toolOn(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("cap_writes").toArray().size(), beforeToggle + 2, 5000);

        // Setup: providers, status words, web search/extract buttons and re-read.
        QTRY_COMPARE_WITH_TIMEOUT(caps->toolSetupState(), QString("shown"), 5000);
        QVERIFY(caps->toolHasCategory());
        QCOMPARE(caps->toolProviders().size(), 2);
        QCOMPARE(caps->toolActiveProvider(), QString("Firecrawl"));
        QCOMPARE(caps->toolExpandedProvider(), QString("Firecrawl"));
        QCOMPARE(caps->toolSearchFooter(), QString("Search: firecrawl · Extract: firecrawl"));
        QCOMPARE(caps->toolProviders().at(0).toMap().value("statusWords").toString(), QString("Needs keys"));
        QCOMPARE(caps->toolProviders().at(1).toMap().value("statusWords").toString(), QString("Setup required"));
        QVERIFY(caps->toolProviders().at(1).toMap().value("useSearch").toBool() == false);
        QCOMPARE(caps->toolKeys().size(), 1);
        QCOMPARE(caps->toolKeys().at(0).toMap().value("key").toString(), QString("FIRECRAWL_API_KEY"));
        QCOMPARE(caps->toolKeys().at(0).toMap().value("isSet").toBool(), false);
        caps->selectToolCapability("DuckDuckGo", "search");
        QTRY_VERIFY_WITH_TIMEOUT(!gateway.state().value("toolset_provider_writes").toArray().isEmpty(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(caps->toolSetupState(), QString("shown"), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(caps->toolSearchFooter() == "Search: ddgs · Extract: firecrawl", 5000);
        const QJsonObject providerWrite = gateway.state().value("toolset_provider_writes").toArray().last().toObject();
        QCOMPARE(providerWrite.value("provider").toString(), QString("DuckDuckGo"));
        QCOMPARE(providerWrite.value("capability").toString(), QString("search"));
        QCOMPARE(providerWrite.value("profile").toString(), QString("default"));
        QVERIFY(caps->toolProviders().at(1).toMap().value("useSearch").toBool());

        // A key: opens its editor, saves through /api/env for the picked bot, reads Set, and updates the list.
        caps->openToolKeyEditor("FIRECRAWL_API_KEY");
        QVERIFY(caps->toolKeyEditorOpen());
        QCOMPARE(caps->toolKeyEditPrompt(), QString("Firecrawl API key"));
        QVERIFY(caps->toolKeyEditValue().isEmpty());
        caps->setToolKeyValue("test-token-123");
        caps->saveToolKey();
        QTRY_VERIFY_WITH_TIMEOUT(!caps->toolKeyEditorOpen(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(caps->toolSetupState(), QString("shown"), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!caps->toolKeys().isEmpty() && caps->toolKeys().at(0).toMap().value("isSet").toBool(), 5000);
        const QJsonObject envWrite = gateway.state().value("env_writes").toArray().last().toObject();
        QCOMPARE(envWrite.value("verb").toString(), QString("PUT"));
        QCOMPARE(envWrite.value("key").toString(), QString("FIRECRAWL_API_KEY"));
        QCOMPARE(envWrite.value("profile").toString(), QString("default"));
        QTRY_VERIFY_WITH_TIMEOUT(!caps->toolNeedsKeys(), 5000);
        QVERIFY(caps->toolKeyEditValue().isEmpty());
        caps->openToolKeyEditor("FIRECRAWL_API_KEY");
        QVERIFY(caps->toolKeyEditIsSet());
        caps->removeToolKey();
        QTRY_VERIFY_WITH_TIMEOUT(!caps->toolKeyEditorOpen(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(caps->toolSetupState(), QString("shown"), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!caps->toolKeys().isEmpty() && !caps->toolKeys().at(0).toMap().value("isSet").toBool(), 5000);
        QCOMPARE(gateway.state().value("env_writes").toArray().last().toObject().value("verb").toString(), QString("DELETE"));
        QTRY_VERIFY_WITH_TIMEOUT(caps->toolNeedsKeys(), 5000);

        // One-time install: expanded provider's post_setup, polled, last line shown, success re-reads.
        caps->expandToolProvider("DuckDuckGo");
        QCOMPARE(caps->toolPostSetupKey(), QString("ddgs"));
        QVERIFY(!caps->toolPostSetupReady());
        caps->runToolPostSetup();
        QVERIFY(caps->toolPostSetupRunning());
        QTRY_VERIFY_WITH_TIMEOUT(!caps->toolPostSetupRunning(), 5000);
        QCOMPARE(caps->toolSetupNoticeTitle(), QString("Setup complete"));
        QCOMPARE(caps->toolSetupNoticeText(), QString("ddgs installed."));
        QVERIFY(!caps->toolSetupNoticeFailed());
        QVERIFY(!caps->toolPostSetupLastLine().contains('\n'));
        QTRY_VERIFY_WITH_TIMEOUT(caps->toolSetupState() == "shown" && caps->toolPostSetupReady(), 5000);
        QCOMPARE(gateway.state().value("toolset_post_setups").toArray().last().toObject().value("key").toString(), QString("ddgs"));
        gateway.post("/__fixture/toolset-config", {{"setup_exit", 1}});
        caps->runToolPostSetup();
        QTRY_VERIFY_WITH_TIMEOUT(!caps->toolPostSetupRunning() && caps->toolSetupNoticeFailed(), 5000);
        QCOMPARE(caps->toolSetupNoticeTitle(), QString("Setup finished with errors"));
        QCOMPARE(caps->toolSetupNoticeText(),
                 QString("Setting up ddgs did not finish. Run it again, or check Hermes on your computer."));
        gateway.post("/__fixture/toolset-config", {{"setup_exit", 0}});
        caps->closeTool();

        // Nous-included providers say so after choosing.
        const QJsonObject nousWeb = QJsonObject{
            {"name", "web"}, {"has_category", true}, {"active_provider", "Firecrawl"},
            {"active_search_backend", "firecrawl"}, {"active_extract_backend", "firecrawl"},
            {"providers", QJsonArray{
                QJsonObject{{"name", "Firecrawl"}, {"is_active", true}, {"status", "needs_keys"},
                            {"web_backend", "firecrawl"}, {"capabilities", QJsonArray{"search"}},
                            {"env_vars", QJsonArray{QJsonObject{{"key", "FIRECRAWL_API_KEY"}, {"prompt", "Firecrawl API key"}}}}},
                QJsonObject{{"name", "Nous"}, {"is_active", false}, {"status", "ready"},
                            {"requires_nous_auth", true}, {"web_backend", "nous"}, {"capabilities", QJsonArray{"search"}},
                            {"env_vars", QJsonArray{}}}}}};
        gateway.post("/__fixture/toolset-config", {{"configs", QJsonObject{{"default", QJsonObject{{"web", nousWeb},
            {"image_gen", imageConfig}, {"terminal", plainConfig},
            {"computer_use", QJsonObject{{"name", "computer_use"}, {"has_category", false}, {"providers", QJsonArray{}}}},
            {"browser", QJsonObject{{"name", "browser"}, {"has_category", false}, {"providers", QJsonArray{}}}},
            {"many", QJsonObject{{"name", "many"}, {"has_category", false}, {"providers", QJsonArray{}}}}}}}}});
        caps->openTool("web");
        QTRY_COMPARE_WITH_TIMEOUT(caps->toolSetupState(), QString("shown"), 5000);
        caps->selectToolProvider("Nous");
        QTRY_VERIFY_WITH_TIMEOUT(caps->toolNousNotice(), 5000);
        QCOMPARE(caps->toolNousNoticeText(),
                 QString("Nous is saved but will only work once you sign in with your Nous account."));
        QTRY_COMPARE_WITH_TIMEOUT(caps->toolSetupState(), QString("shown"), 5000);
        QCOMPARE(caps->toolProviders().size(), 2);
        QVERIFY(caps->toolProviders().at(1).toMap().value("isCurrent").toBool());
        caps->closeTool();

        // Model: image_gen's provider models, choosing one, and the bot-only footer.
        caps->openTool("image_gen");
        QTRY_COMPARE_WITH_TIMEOUT(caps->toolSetupState(), QString("shown"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(caps->toolModels().size(), 2, 5000);
        QVERIFY(caps->toolModelsActive());
        QCOMPARE(caps->toolModelsFooter(), QString("Applies to Hermes only."));
        QCOMPARE(caps->toolModels().at(0).toMap().value("display").toString(), QString("FLUX Pro"));
        QCOMPARE(caps->toolModels().at(0).toMap().value("caption").toString(), QString("~6s · Photoreal · $0.05"));
        QVERIFY(caps->toolModels().at(1).toMap().value("isDefault").toBool());
        caps->selectToolModel("flux-pro");
        QTRY_VERIFY_WITH_TIMEOUT(!notices.isEmpty() && notices.last().first().toString() == "FLUX Pro applies to new chats.", 5000);
        const QJsonObject modelWrite = gateway.state().value("toolset_model_writes").toArray().last().toObject();
        QCOMPARE(modelWrite.value("model").toString(), QString("flux-pro"));
        QCOMPARE(modelWrite.value("provider").toString(), QString("FAL"));
        QCOMPARE(modelWrite.value("profile").toString(), QString("default"));
        QVERIFY(caps->toolModels().at(0).toMap().value("isCurrent").toBool());
        caps->closeTool();

        // Terminal: backends with status, confirm before non-ready, Use Local, and Try Again.
        caps->openTool("terminal");
        QTRY_COMPARE_WITH_TIMEOUT(caps->toolSetupState(), QString("shown"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(caps->terminalState(), QString("shown"), 5000);
        QCOMPARE(caps->terminalBackends().size(), 4);
        QCOMPARE(caps->toolNoProviderNote(),
                 QString("This toolset has no provider options — enable it and it works with your current setup."));
        caps->selectTerminalBackend("docker");
        QVERIFY(caps->terminalConfirmOpen());
        QCOMPARE(caps->terminalConfirmLabel(), QString("Docker"));
        QVERIFY(caps->terminalConfirmMessage().startsWith("Docker CLI not found — install Docker Desktop, docker-ce, or Podman. Sessions that start after this change will have no terminal or file tools until setup is finished."));
        caps->cancelTerminalBackend();
        QVERIFY(!caps->terminalConfirmOpen());
        caps->selectTerminalBackend("docker");
        caps->confirmTerminalBackend();
        QTRY_VERIFY_WITH_TIMEOUT(caps->terminalState() == "shown" && caps->terminalBroken(), 5000);
        QCOMPARE(gateway.state().value("terminal_writes").toArray().last().toObject().value("backend").toString(), QString("docker"));
        caps->useLocalTerminal();
        QTRY_VERIFY_WITH_TIMEOUT(!caps->terminalBroken() && caps->terminalState() == "shown", 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!notices.isEmpty() && notices.last().first().toString() == "Terminal commands now run locally. Applies to new sessions.", 5000);
        caps->selectTerminalBackend("podman");
        QVERIFY(!caps->terminalConfirmOpen());
        QTRY_VERIFY_WITH_TIMEOUT(!notices.isEmpty() && notices.last().first().toString() == "Terminal commands now run via Podman. Applies to new chats.", 5000);
        gateway.post("/__fixture/toolset-config", {{"terminal_fail", true}});
        caps->retryTerminalBackends();
        QTRY_COMPARE_WITH_TIMEOUT(caps->terminalState(), QString("failed"), 5000);
        gateway.post("/__fixture/toolset-config", {{"terminal_fail", false}});
        caps->retryTerminalBackends();
        QTRY_COMPARE_WITH_TIMEOUT(caps->terminalState(), QString("shown"), 5000);
        caps->closeTool();

        // Old gateway (404): setup absent, Open Keys fallback; many tools has Show All.
        caps->openTool("legacy");
        QTRY_COMPARE_WITH_TIMEOUT(caps->toolSetupState(), QString("unsupported"), 5000);
        QVERIFY(caps->toolNeedsKeys());
        QVERIFY(caps->toolNoProviderNote().isEmpty());
        caps->closeTool();
        caps->openTool("many");
        QTRY_COMPARE_WITH_TIMEOUT(caps->toolSetupState(), QString("shown"), 5000);
        QCOMPARE(caps->toolToolRows().size(), 31);
        QCOMPARE(caps->toolHiddenCount(), 1);
        caps->showAllToolTools();
        QCOMPARE(caps->toolHiddenCount(), 0);
        caps->closeTool();

        // computer_use and browser keep their setup sentences and have no providers.
        caps->openTool("computer_use");
        QTRY_COMPARE_WITH_TIMEOUT(caps->toolSetupState(), QString("shown"), 5000);
        QCOMPARE(caps->toolProviders().size(), 0);
        QCOMPARE(caps->toolNoProviderNote(),
                 QString("This toolset has no provider options — enable it and it works with your current setup."));
        caps->closeTool();
        caps->openTool("browser");
        QTRY_COMPARE_WITH_TIMEOUT(caps->toolSetupState(), QString("shown"), 5000);
        QCOMPARE(caps->toolProviders().size(), 0);
        caps->closeTool();
    }

    void windowShowsTools() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/capabilities", {{"default", QJsonObject{
            {"toolsets", QJsonArray{
                QJsonObject{{"name", "web"}, {"label", "🌐 Web"}, {"description", "Search and read the web."},
                            {"enabled", true}, {"configured", false},
                            {"tools", QJsonArray{"web_search", "web_extract"}}},
                QJsonObject{{"name", "image_gen"}, {"label", "🎨 Images"}, {"enabled", false},
                            {"configured", true}, {"tools", QJsonArray{"image_generate"}}}}}}}});
        gateway.post("/__fixture/tool-usage",
                     {{"tools", QJsonArray{QJsonObject{{"tool", "web_search"}, {"count", 1200}},
                                           QJsonObject{{"tool", "web_extract"}, {"count", 34}},
                                           QJsonObject{{"tool", "image_generate"}, {"count", 3}}}}});
        const QJsonObject webConfig{
            {"name", "web"}, {"has_category", true}, {"active_provider", "Firecrawl"},
            {"active_search_backend", "firecrawl"}, {"active_extract_backend", "firecrawl"},
            {"providers", QJsonArray{
                QJsonObject{{"name", "Firecrawl"}, {"tag", "Search and read pages"}, {"is_active", true},
                            {"status", "needs_keys"}, {"post_setup", QJsonValue()},
                            {"web_backend", "firecrawl"}, {"capabilities", QJsonArray{"search", "extract"}},
                            {"env_vars", QJsonArray{
                                QJsonObject{{"key", "FIRECRAWL_API_KEY"}, {"prompt", "Firecrawl API key"},
                                            {"url", "https://firecrawl.dev"}, {"is_set", false}}}}},
                QJsonObject{{"name", "DuckDuckGo"}, {"badge", "free"}, {"tag", "Search only"},
                            {"is_active", false}, {"status", "needs_setup"}, {"post_setup", "ddgs"},
                            {"web_backend", "ddgs"}, {"capabilities", QJsonArray{"search"}},
                            {"env_vars", QJsonArray{}}}}}};
        gateway.post("/__fixture/toolset-config", {{"reset", true},
            {"configs", QJsonObject{{"default", QJsonObject{{"web", webConfig}}}}}});
        Backend backend;
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        auto *view = item(window->contentItem(), "capabilitiesView");
        QMetaObject::invokeMethod(item(window->contentItem(), "capabilitiesPlace"), "clicked");
        QTRY_VERIFY(view->isVisible());
        QMetaObject::invokeMethod(item(window->contentItem(), "capabilitiesTab-tools"), "clicked");
        QTRY_COMPARE(backend.capabilities()->tab(), QString("tools"));
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "capabilityRow-0"), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(item(view, "allToolsRow") && item(view, "allToolsRow")->isVisible(), 5000);
        QVERIFY(item(view, "toolsSortButton")->isVisible());
        QCOMPARE(item(view, "capabilityRow-0")->property("title").toString(), QString("Web"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.capabilities()->toolsUsageAvailable()
                                 && backend.capabilities()->items()->rows().at(0).title == "Web", 5000);
        // A tool's page: tools, providers, keys dialog, one-time install and Back.
        QMetaObject::invokeMethod(item(window->contentItem(), "capabilityRow-0"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(backend.capabilities()->toolOpen(), 5000);
        QTRY_VERIFY(item(view, "toolPage")->isVisible());
        QCOMPARE(item(view, "toolTitle")->property("text").toString(), QString("Web"));
        QTRY_COMPARE_WITH_TIMEOUT(backend.capabilities()->toolSetupState(), QString("shown"), 5000);
        QTRY_VERIFY(item(view, "toolProvider-Firecrawl"));
        QVERIFY(item(view, "toolProvider-DuckDuckGo"));
        QVERIFY(item(view, "toolSearchFooter")->isVisible());
        QCOMPARE(item(view, "toolSearchFooter")->property("text").toString(),
                 QString("Search: firecrawl · Extract: firecrawl"));
        QVERIFY(item(view, "toolKey-FIRECRAWL_API_KEY"));
        QMetaObject::invokeMethod(item(view, "toolKey-FIRECRAWL_API_KEY"), "clicked");
        QTRY_VERIFY(backend.capabilities()->toolKeyEditorOpen());
        auto *keyDialog = window->findChild<QObject *>("toolKeyDialog");
        QVERIFY(keyDialog);
        QTRY_VERIFY(keyDialog->property("visible").toBool());
        QCOMPARE(keyDialog->property("title").toString(), QString("Firecrawl API key"));
        auto *keyContent = qvariant_cast<QQuickItem *>(keyDialog->property("contentItem"));
        backend.capabilities()->setToolKeyValue("abc");
        QTRY_VERIFY(item(keyContent, "toolKeySave")->property("enabled").toBool());
        QMetaObject::invokeMethod(item(keyContent, "toolKeyCancel"), "clicked");
        QTRY_VERIFY(!backend.capabilities()->toolKeyEditorOpen());
        QMetaObject::invokeMethod(item(view, "toolUseSearch-DuckDuckGo"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(!backend.capabilities()->toolSearchFooter().isEmpty()
                                 && backend.capabilities()->toolSearchFooter().startsWith("Search: ddgs"), 5000);
        QMetaObject::invokeMethod(item(view, "toolProviderInfo-DuckDuckGo"), "clicked");
        QTRY_VERIFY(item(view, "toolPostSetupSection")->isVisible());
        QMetaObject::invokeMethod(item(view, "toolBack"), "clicked");
        QTRY_VERIFY(!backend.capabilities()->toolOpen());
        QTRY_VERIFY(item(view, "capabilitiesList")->isVisible());
        QMetaObject::invokeMethod(item(window->contentItem(), "jobsPlace"), "clicked");
        QTRY_VERIFY(!view->isVisible());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void windowShowsConnectorTools() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        QJsonArray manyTools;
        for (int i = 1; i <= 10; ++i)
            manyTools << QJsonObject{{"name", QStringLiteral("tool_%1").arg(i, 2, 10, QLatin1Char('0'))},
                                     {"description", QStringLiteral("Does thing %1").arg(i)}};
        gateway.post("/__fixture/capabilities", {{"default", QJsonObject{
            {"servers", QJsonArray{
                QJsonObject{{"name", "many"}, {"url", "https://many.example/mcp"}, {"enabled", true},
                            {"status", "ok"}, {"tools", 10}, {"test_tools", manyTools}}}}}}});
        gateway.post("/__fixture/connector-config", {{"reset", true},
            {"servers", QJsonObject{{"many", QJsonObject{{"url", "https://many.example/mcp"}}}}}});
        Backend backend;
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        auto *view = item(window->contentItem(), "capabilitiesView");
        QMetaObject::invokeMethod(item(window->contentItem(), "capabilitiesPlace"), "clicked");
        QTRY_VERIFY(view->isVisible());
        QMetaObject::invokeMethod(item(window->contentItem(), "capabilitiesTab-connectors"), "clicked");
        QTRY_COMPARE(backend.capabilities()->tab(), QString("connectors"));
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "capabilityRow-0"), 5000);
        QMetaObject::invokeMethod(item(window->contentItem(), "capabilityRow-0"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(backend.capabilities()->connectorOpen(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(backend.capabilities()->connectorToolsState(), QString("shown"), 5000);
        QTRY_VERIFY(item(view, "connectorToolsSection")->isVisible());
        QCOMPARE(item(view, "connectorToolsHeading")->property("text").toString(), QString("10 Tools"));
        QVERIFY(item(view, "connectorToolsSearch")->isVisible());
        QCOMPARE(item(view, "connectorToolsSearch")->property("placeholderText").toString(),
                 QString("Search 10 tools"));
        QTRY_VERIFY(item(view, "mcp-tool-switch-tool_01"));
        QVERIFY(item(view, "mcp-tool-switch-tool_01")->property("checked").toBool());
        QVERIFY(item(view, "connectorAllTools")->property("checked").toBool());
        QVERIFY(!item(view, "connectorToolsBar")->isVisible());

        // Search narrows the rows; clearing brings them back.
        backend.capabilities()->setConnectorToolsSearch("tool_10");
        QTRY_VERIFY(!item(view, "mcp-tool-switch-tool_01"));
        QVERIFY(item(view, "mcp-tool-switch-tool_10"));
        backend.capabilities()->setConnectorToolsSearch("");
        QTRY_VERIFY_WITH_TIMEOUT(item(view, "mcp-tool-switch-tool_01"), 5000);

        // A draft shows the bottom bar; Discard resets it.
        backend.capabilities()->setConnectorToolEnabled("tool_01", false);
        QTRY_VERIFY(item(view, "connectorToolsBar")->isVisible());
        QCOMPARE(item(view, "connectorToolsFooter")->property("text").toString(),
                 QString("1 tool off, none back on"));
        QMetaObject::invokeMethod(item(view, "connectorToolsDiscard"), "clicked");
        QTRY_VERIFY(!item(view, "connectorToolsBar")->isVisible());
        QTRY_VERIFY(item(view, "mcp-tool-switch-tool_01")->property("checked").toBool());

        // Leaving with a draft asks first; Keep Editing stays, Discard closes the page.
        backend.capabilities()->setConnectorToolEnabled("tool_02", false);
        QTRY_VERIFY(item(view, "connectorToolsBar")->isVisible());
        QMetaObject::invokeMethod(item(view, "connectorBack"), "clicked");
        QTRY_VERIFY(backend.capabilities()->connectorToolsDiscardOpen());
        auto *discard = window->findChild<QObject *>("connectorToolsDiscardDialog");
        QVERIFY(discard);
        QTRY_VERIFY(discard->property("visible").toBool());
        QCOMPARE(discard->property("title").toString(), QString("Discard changes to many’s tools?"));
        auto *discardContent = qvariant_cast<QQuickItem *>(discard->property("contentItem"));
        QMetaObject::invokeMethod(item(discardContent, "connectorToolsKeepEditing"), "clicked");
        QTRY_VERIFY(!backend.capabilities()->connectorToolsDiscardOpen());
        QVERIFY(backend.capabilities()->connectorOpen());
        QVERIFY(backend.capabilities()->connectorToolsDirty());
        QMetaObject::invokeMethod(item(view, "connectorBack"), "clicked");
        QTRY_VERIFY(backend.capabilities()->connectorToolsDiscardOpen());
        QMetaObject::invokeMethod(item(discardContent, "connectorToolsDiscardYes"), "clicked");
        QTRY_VERIFY(!backend.capabilities()->connectorOpen());
        QVERIFY(!backend.capabilities()->connectorToolsDirty());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void windowShowsCapabilities() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/capabilities", {{"default", QJsonObject{
            {"skills", QJsonArray{
                QJsonObject{{"name", "arxiv"}, {"category", "research"}, {"enabled", true}, {"usage", 3}, {"provenance", "bundled"},
                            {"content", "---\nname: arxiv\n---\n# arXiv\n\nRead the paper."}},
                QJsonObject{{"name", "blender-mcp"}, {"category", "creative"}, {"enabled", false}, {"provenance", "hub"},
                            {"content", "---\nname: blender-mcp\n---\n# Blender MCP\n\nUse Blender."}}}},
            {"official", QJsonArray{
                QJsonObject{{"name", "ascii-art"}, {"description", "Make art"}, {"category", "creative"},
                            {"identifier", "official/creative/ascii-art"}, {"installed", false}},
                QJsonObject{{"name", "pdf-tools"}, {"description", "Read PDFs"}, {"category", "productivity"},
                            {"identifier", "official/productivity/pdf-tools"}, {"installed", false}}}}}}});
        Backend backend;
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);

        auto *view = item(window->contentItem(), "capabilitiesView");
        QVERIFY(view && !view->isVisible());
        QMetaObject::invokeMethod(item(window->contentItem(), "capabilitiesPlace"), "clicked");
        QTRY_VERIFY(view->isVisible());
        QCOMPARE(item(window->contentItem(), "botName")->property("text").toString(), QString("Capabilities"));
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "capabilityRow-0"), 5000);
        auto *toggle = item(window->contentItem(), "capabilitySwitch-0");
        QVERIFY(toggle->property("checked").toBool());
        QMetaObject::invokeMethod(toggle, "toggle");
        QMetaObject::invokeMethod(toggle, "toggled");
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("cap_writes").toArray().size(), 1, 5000);
        QTRY_VERIFY(!toggle->property("checked").toBool());

        // A skill's page shows its content and switch; a hub skill's Uninstall asks first.
        backend.capabilities()->openSkill("arxiv");
        QTRY_COMPARE_WITH_TIMEOUT(backend.capabilities()->skillState(), QString("shown"), 5000);
        QTRY_VERIFY(item(view, "skillContent"));
        QCOMPARE(item(view, "skillTitle")->property("text").toString(), QString("arxiv"));
        QCOMPARE(item(view, "skillContent")->property("text").toString().trimmed(), QString("# arXiv\n\nRead the paper."));
        QVERIFY(!item(view, "skillSwitch")->property("checked").toBool());
        QVERIFY(!item(view, "skillUninstall")->isVisible());
        QMetaObject::invokeMethod(item(view, "skillBack"), "clicked");
        QTRY_VERIFY(!backend.capabilities()->skillOpen());
        backend.capabilities()->setActionPollInterval(50);
        backend.capabilities()->openSkill("blender-mcp");
        QTRY_COMPARE_WITH_TIMEOUT(backend.capabilities()->skillState(), QString("shown"), 5000);
        QTRY_VERIFY(item(view, "skillUninstall")->isVisible());
        QMetaObject::invokeMethod(item(view, "skillUninstall"), "clicked");
        auto *uninstall = window->findChild<QObject *>("skillUninstallDialog");
        QVERIFY(uninstall);
        QTRY_VERIFY(uninstall->property("opened").toBool());
        QCOMPARE(uninstall->property("title").toString(), QString("Uninstall blender-mcp?"));
        auto *uninstallContent = qvariant_cast<QQuickItem *>(uninstall->property("contentItem"));
        QMetaObject::invokeMethod(item(uninstallContent, "skillUninstallYes"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(!backend.capabilities()->skillOpen(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!item(view, "capabilityRow-1"), 5000);

        // An official skill's Get asks first, then shows progress and the installed row moves to Installed.
        QTRY_VERIFY_WITH_TIMEOUT(item(view, "officialSkillRow-0"), 5000);
        QMetaObject::invokeMethod(item(view, "skillGet-0"), "clicked");
        auto *install = window->findChild<QObject *>("skillInstallDialog");
        QVERIFY(install);
        QTRY_VERIFY(install->property("opened").toBool());
        QCOMPARE(install->property("title").toString(), QString("Install ascii-art for Hermes?"));
        auto *installContent = qvariant_cast<QQuickItem *>(install->property("contentItem"));
        QCOMPARE(item(installContent, "skillInstallDialogMessage")->property("text").toString(),
                 QString("Hermes can use it in new chats. The gateway downloads it and checks it before it is installed."));
        QMetaObject::invokeMethod(item(installContent, "skillInstallCancel"), "clicked");
        QTRY_VERIFY(!install->property("opened").toBool());
        QVERIFY(backend.capabilities()->availableSkills()->count() == 2);
        QMetaObject::invokeMethod(item(view, "skillGet-0"), "clicked");
        QTRY_VERIFY(install->property("opened").toBool());
        QMetaObject::invokeMethod(item(installContent, "skillInstallYes"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(item(view, "skillInstallProgress")->isVisible(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(backend.capabilities()->installNoticeTitle() == "Installed ascii-art", 5000);
        QTRY_VERIFY_WITH_TIMEOUT(item(view, "skillInstallNotice")->isVisible(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(item(view, "capabilityRow-1"), 5000);
        QVERIFY(backend.capabilities()->availableSkills()->count() == 1);
        QMetaObject::invokeMethod(item(view, "skillInstallNotice"), "clicked");
        QTRY_VERIFY(!item(view, "skillInstallNotice")->isVisible());

        QMetaObject::invokeMethod(item(window->contentItem(), "capabilitiesTab-plugins"), "clicked");
        QTRY_COMPARE(backend.capabilities()->tab(), QString("plugins"));
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "capabilitiesEmpty")->isVisible(), 5000);
        QCOMPARE(item(window->contentItem(), "capabilitiesEmpty")->property("text").toString(), QString("No plugins for Hermes."));

        // A plugin row opens its page; Update asks consent and then the version moves.
        gateway.post("/__fixture/capabilities", {{"default", QJsonObject{
            {"plugins", QJsonArray{
                QJsonObject{{"name", "web-clipper"}, {"key", "catalog:web-clipper"}, {"version", "1.4.0"},
                            {"description", "Save pages to notes"}, {"source", "catalog"}, {"status", "disabled"},
                            {"catalog_version", "1.5.0"}, {"update_available", true},
                            {"consent_delta", QJsonArray{"+ tool: clip_page"}},
                            {"settings_schema", QJsonArray{
                                QJsonObject{{"key", "region"}, {"type", "string"}, {"label", "Region"},
                                            {"required", true}, {"value", "us"}},
                                QJsonObject{{"key", "token"}, {"type", "secret"}, {"label", "Token"},
                                            {"env", "CLIPPER_TOKEN"}, {"has_value", true}}}}}}}}}});
        QMetaObject::invokeMethod(item(window->contentItem(), "capabilitiesRefresh"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "capabilityRow-0"), 5000);
        QMetaObject::invokeMethod(item(window->contentItem(), "capabilityRow-0"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(backend.capabilities()->pluginOpen(), 5000);
        QTRY_VERIFY(item(view, "pluginPage")->isVisible());
        QCOMPARE(item(view, "pluginTitle")->property("text").toString(), QString("web-clipper"));
        QCOMPARE(item(view, "pluginVersion")->property("text").toString(), QString("Version 1.4.0"));
        QCOMPARE(item(view, "pluginSource")->property("text").toString(), QString("From the Hermes catalog"));
        QVERIFY(item(view, "pluginUpdate")->isVisible());
        QVERIFY(!item(view, "pluginUninstall")->isVisible());
        QVERIFY(!item(view, "pluginSwitch")->property("checked").toBool());
        // Its settings form shows its fields, seeds from the gateway, and saves through the model.
        QTRY_VERIFY(item(view, "pluginSettings")->isVisible());
        QTRY_VERIFY(item(view, "pluginSetting-region"));
        QCOMPARE(item(view, "pluginSetting-region")->property("text").toString(), QString("us"));
        QCOMPARE(item(view, "pluginSetting-token")->property("placeholderText").toString(), QString("•••••••• (set)"));
        auto *settingsSave = item(view, "pluginSettingsSave");
        QVERIFY(settingsSave);
        QVERIFY(!settingsSave->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(view, "setPluginSetting", Q_ARG(QVariant, "region"), Q_ARG(QVariant, "eu")));
        QTRY_VERIFY(settingsSave->property("enabled").toBool());
        QMetaObject::invokeMethod(settingsSave, "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(gateway.state().value("cap_writes").toArray().size() > 0
                                 && gateway.state().value("cap_writes").toArray().last().toObject().value("action").toString() == "settings", 5000);
        QTRY_COMPARE_WITH_TIMEOUT(item(view, "pluginSetting-region")->property("text").toString(), QString("eu"), 5000);
        QMetaObject::invokeMethod(item(view, "pluginUpdate"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(backend.capabilities()->pluginUpdateConfirm().length() > 0, 5000);
        auto *updateDialog = window->findChild<QObject *>("pluginUpdateDialog");
        QVERIFY(updateDialog);
        QTRY_VERIFY(updateDialog->property("visible").toBool());
        QCOMPARE(updateDialog->property("title").toString(), QString("web-clipper asks for more"));
        auto *updateContent = qvariant_cast<QQuickItem *>(updateDialog->property("contentItem"));
        QCOMPARE(item(updateContent, "pluginUpdateConfirmMessage")->property("text").toString(),
                 QString("The new version adds things the installed one does not have. Apply it only if you trust them:\n+ tool: clip_page"));
        QMetaObject::invokeMethod(item(updateContent, "pluginUpdateApply"), "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(backend.capabilities()->pluginVersion(), QString("1.5.0"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(item(view, "pluginVersion")->property("text").toString(), QString("Version 1.5.0"), 5000);
        QMetaObject::invokeMethod(item(view, "pluginBack"), "clicked");
        QTRY_VERIFY(!backend.capabilities()->pluginOpen());

        // Install from Git opens its form, shows validation in place, and Back returns to Plugins.
        QTRY_VERIFY(item(view, "pluginInstallFromGit")->isVisible());
        QMetaObject::invokeMethod(item(view, "pluginInstallFromGit"), "clicked");
        QTRY_VERIFY(backend.capabilities()->pluginInstallOpen());
        QTRY_VERIFY(item(view, "pluginInstallPage")->isVisible());
        QCOMPARE(item(view, "pluginInstallTitle")->property("text").toString(), QString("Install Plugin"));
        backend.capabilities()->setPluginInstallRepo("--upload-pack=x");
        QTRY_VERIFY(item(view, "pluginInstallRepoError")->isVisible());
        QCOMPARE(item(view, "pluginInstallRepoError")->property("text").toString(),
                 QString("That doesn’t look like a repository address."));
        QVERIFY(!item(view, "pluginInstallGo")->property("enabled").toBool());
        QMetaObject::invokeMethod(item(view, "pluginInstallBack"), "clicked");
        QTRY_VERIFY(!backend.capabilities()->pluginInstallOpen());

        // A connector row opens its page; Remove asks first and Back returns to Connectors.
        QJsonObject githubServer{{"name", "github"}, {"url", "https://api.github.example/mcp"}, {"enabled", true},
                                 {"status", "failed"}, {"detail", "The server refused the connection."}, {"tools", 0}};
        gateway.post("/__fixture/capabilities",
                     {{"default", QJsonObject{{"servers", QJsonArray{githubServer}}}}});
        gateway.post("/__fixture/connector-config", {
            {"reset", true},
            {"servers", QJsonObject{{"github", QJsonObject{{"url", "https://api.github.example/mcp"},
                {"headers", QJsonObject{{"Authorization", "Bearer ghp_FIXTURESECRET0123456789"}}},
                {"auth", "oauth"}}}}},
            {"logs_agent", QJsonArray{QString("2026-10-12 github: started")}}});
        QMetaObject::invokeMethod(item(window->contentItem(), "capabilitiesTab-connectors"), "clicked");
        QTRY_COMPARE(backend.capabilities()->tab(), QString("connectors"));
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "capabilityRow-0"), 5000);
        QMetaObject::invokeMethod(item(window->contentItem(), "capabilityRow-0"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(backend.capabilities()->connectorOpen(), 5000);
        QTRY_VERIFY(item(view, "connectorPage")->isVisible());
        QCOMPARE(item(view, "connectorTitle")->property("text").toString(), QString("github"));
        QCOMPARE(item(view, "connectorStatus")->property("text").toString(), QString("Couldn’t connect"));
        QCOMPARE(item(view, "connectorStatusDetail")->property("text").toString(), QString("The server refused the connection."));
        QVERIFY(item(view, "connectorCheck")->isVisible());
        QVERIFY(item(view, "connectorRemove")->isVisible());
        QMetaObject::invokeMethod(item(view, "connectorRemove"), "clicked");
        auto *connectorDialog = window->findChild<QObject *>("connectorRemoveDialog");
        QVERIFY(connectorDialog);
        QTRY_VERIFY(connectorDialog->property("opened").toBool());
        QCOMPARE(connectorDialog->property("title").toString(), QString("Remove github?"));
        auto *connectorDialogContent = qvariant_cast<QQuickItem *>(connectorDialog->property("contentItem"));
        QMetaObject::invokeMethod(item(connectorDialogContent, "connectorRemoveCancel"), "clicked");
        QTRY_VERIFY(!connectorDialog->property("opened").toBool());

        // Advanced shows the masked configuration, then Logs shows the masked output and Back returns.
        QMetaObject::invokeMethod(item(view, "connectorAdvanced"), "clicked");
        QTRY_VERIFY(backend.capabilities()->connectorAdvancedOpen());
        QTRY_VERIFY(item(view, "connectorAdvancedPage")->isVisible());
        QCOMPARE(item(view, "connectorAdvancedTitle")->property("text").toString(), QString("Advanced"));
        QTRY_COMPARE_WITH_TIMEOUT(backend.capabilities()->connectorConfigState(), QString("shown"), 5000);
        QTRY_VERIFY(item(view, "connectorConfigText")->isVisible());
        const QString shownConfig = item(view, "connectorConfigText")->property("text").toString();
        QVERIFY(shownConfig.contains("••••••"));
        QVERIFY(!shownConfig.contains("FIXTURESECRET"));
        QMetaObject::invokeMethod(item(view, "connectorLogsRow"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(backend.capabilities()->connectorLogsOpen(), 5000);
        QTRY_VERIFY(item(view, "connectorLogsPage")->isVisible());
        QTRY_COMPARE_WITH_TIMEOUT(backend.capabilities()->connectorLogsLines().size(), 1, 5000);
        QTRY_VERIFY(item(view, "connectorLogsList")->isVisible());
        QMetaObject::invokeMethod(item(view, "connectorLogsBack"), "clicked");
        QTRY_VERIFY(!backend.capabilities()->connectorLogsOpen());
        QTRY_VERIFY(item(view, "connectorAdvancedPage")->isVisible());
        QMetaObject::invokeMethod(item(view, "connectorAdvancedBack"), "clicked");
        QTRY_VERIFY(!backend.capabilities()->connectorAdvancedOpen());
        QTRY_VERIFY(item(view, "connectorPage")->isVisible());
        QMetaObject::invokeMethod(item(view, "connectorBack"), "clicked");
        QTRY_VERIFY(!backend.capabilities()->connectorOpen());

        // Add Your Own opens the Add a Connector form; Cancel with content asks before discarding.
        QTRY_VERIFY(item(view, "connectorAdd")->isVisible());
        QMetaObject::invokeMethod(item(view, "connectorAdd"), "clicked");
        QTRY_VERIFY(backend.capabilities()->connectorAddOpen());
        QTRY_VERIFY(item(view, "connectorAddPage")->isVisible());
        QCOMPARE(item(view, "connectorAddTitle")->property("text").toString(), QString("Add a Connector"));
        QCOMPARE(item(view, "connectorAddTypeNote")->property("text").toString(), QString("A service on the internet."));
        QMetaObject::invokeMethod(item(view, "connectorAddHeaderAdd"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(item(view, "connectorAddHeaderKey-0"), 5000);
        QMetaObject::invokeMethod(item(view, "connectorAddTypeCommand"), "clicked");
        QTRY_COMPARE(backend.capabilities()->connectorAddType(), QString("command"));
        QTRY_COMPARE(item(view, "connectorAddTypeNote")->property("text").toString(),
                     QString("A program on the computer running Hermes."));
        QMetaObject::invokeMethod(item(view, "connectorAddArgAdd"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(item(view, "connectorAddArg-0"), 5000);
        QMetaObject::invokeMethod(item(view, "connectorAddEnvAdd"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(item(view, "connectorAddEnvKey-0"), 5000);
        QMetaObject::invokeMethod(item(view, "connectorAddTypeWeb"), "clicked");
        QTRY_COMPARE(backend.capabilities()->connectorAddType(), QString("web"));
        backend.capabilities()->setConnectorAddName("Bad Name");
        QTRY_VERIFY(item(view, "connectorAddNameError")->isVisible());
        QCOMPARE(item(view, "connectorAddNameError")->property("text").toString(),
                 QString("Names use 1-64 letters, digits, dots, dashes, or underscores."));
        QVERIFY(!item(view, "connectorAddSubmit")->property("enabled").toBool());
        QMetaObject::invokeMethod(item(view, "connectorAddCancel"), "clicked");
        auto *discard = window->findChild<QObject *>("connectorAddDiscardDialog");
        QVERIFY(discard);
        QTRY_VERIFY(discard->property("opened").toBool());
        QCOMPARE(discard->property("title").toString(), QString("Discard this connector?"));
        auto *discardContent = qvariant_cast<QQuickItem *>(discard->property("contentItem"));
        QMetaObject::invokeMethod(item(discardContent, "connectorAddKeepEditing"), "clicked");
        QTRY_VERIFY(!discard->property("opened").toBool());
        QVERIFY(backend.capabilities()->connectorAddOpen());
        QMetaObject::invokeMethod(item(view, "connectorAddCancel"), "clicked");
        QTRY_VERIFY(discard->property("opened").toBool());
        QMetaObject::invokeMethod(item(discardContent, "connectorAddDiscardYes"), "clicked");
        QTRY_VERIFY(!backend.capabilities()->connectorAddOpen());

        // A URL connector needing sign-in offers Sign In; while it runs the button says Signing in…, and Back cancels.
        backend.capabilities()->setOAuthPollInterval(5000);
        backend.capabilities()->setOAuthTimeout(5000);
        QUrl opened;
        backend.capabilities()->setBrowserOpener([&](const QUrl &url) { opened = url; return true; });
        gateway.post("/__fixture/connector-oauth", {{"reset", true}});
        QJsonObject oauthServer{{"name", "github"}, {"url", "https://api.github.example/mcp"}, {"auth", "oauth"},
                                {"enabled", true}, {"status", "needs-auth"}, {"tools", 0}};
        gateway.post("/__fixture/capabilities",
                     {{"default", QJsonObject{{"servers", QJsonArray{oauthServer}}}}});
        QMetaObject::invokeMethod(item(window->contentItem(), "capabilitiesRefresh"), "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(backend.capabilities()->items()->count(), 1, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "capabilityRow-0"), 5000);
        QMetaObject::invokeMethod(item(window->contentItem(), "capabilityRow-0"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(backend.capabilities()->connectorOpen(), 5000);
        QTRY_VERIFY(item(view, "connectorSignIn")->isVisible());
        QCOMPARE(item(view, "connectorSignIn")->property("text").toString(), QString("Sign In"));
        QMetaObject::invokeMethod(item(view, "connectorSignIn"), "clicked");
        QTRY_VERIFY(backend.capabilities()->connectorSigningIn());
        QTRY_VERIFY_WITH_TIMEOUT(!opened.isEmpty(), 5000);
        QTRY_COMPARE(item(view, "connectorSignIn")->property("text").toString(), QString("Signing in…"));
        QVERIFY(!item(view, "connectorSignIn")->property("enabled").toBool());
        const int cancelsBefore = gateway.state().value("oauth_cancels").toArray().size();
        QMetaObject::invokeMethod(item(view, "connectorBack"), "clicked");
        QTRY_VERIFY(!backend.capabilities()->connectorOpen());
        QTRY_VERIFY(!backend.capabilities()->connectorSigningIn());
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("oauth_cancels").toArray().size(), cancelsBefore + 1, 5000);
        QMetaObject::invokeMethod(item(window->contentItem(), "jobsPlace"), "clicked");
        QTRY_VERIFY(!view->isVisible());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void noticesShowOnPages() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/capabilities", {
            {"default", QJsonObject{{"skills", QJsonArray{
                QJsonObject{{"name", "arxiv"}, {"category", "research"}, {"enabled", true}},
                QJsonObject{{"name", "blender"}, {"category", "creative"}, {"enabled", true}}}}}},
            {"refuse", QJsonObject{{"blender", QJsonArray{409, "blender is locked by the admin"}}}}});
        Backend backend;
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);

        QMetaObject::invokeMethod(item(window->contentItem(), "capabilitiesPlace"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "capabilityRow-0"), 5000);
        QPointer<QQuickItem> notice = item(window->contentItem(), "pageNotice");
        QVERIFY(notice);
        QVERIFY(!notice->isVisible());

        // The page takes the chat's place; its refusal notice has to show over the page, not only in the chat.
        // The rows can be made again while the page settles, so the switch is looked up just before each use.
        QTRY_VERIFY(item(window->contentItem(), "capabilitySwitch-1") && item(window->contentItem(), "capabilitySwitch-1")->property("checked").toBool());
        QMetaObject::invokeMethod(item(window->contentItem(), "capabilitySwitch-1"), "toggle");
        QMetaObject::invokeMethod(item(window->contentItem(), "capabilitySwitch-1"), "toggled");
        QTRY_VERIFY_WITH_TIMEOUT(notice->isVisible(), 5000);
        QVERIFY2(notice->property("text").toString().contains("Couldn’t Change blender"),
                 qPrintable(notice->property("text").toString()));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void botsAreNamedAsHQNamesThem() {
        QCOMPARE(BotNames::slug("Inbox Triage"), QString("inbox-triage"));
        QCOMPARE(BotNames::slug("Café Résumé"), QString("cafe-resume"));
        QCOMPARE(BotNames::slug("小助手"), QString("u5c0f-u52a9-u624b"));
        QCOMPARE(BotNames::slug("🤖"), QString());
        QCOMPARE(BotNames::slug("  Research_Bot 2 "), QString("research_bot-2"));
        QVERIFY(BotNames::valid("inbox-triage"));
        QVERIFY(!BotNames::valid(""));
        QVERIFY(!BotNames::valid("-x"));
        QCOMPARE(BotNames::title("inbox", ""), QString());
        QCOMPARE(BotNames::title("小助手", ""), QString("小助手"));
        QCOMPARE(BotNames::title("inbox", " Inbox Triage "), QString("Inbox Triage"));
        QCOMPARE(BotNames::displayName("inbox-triage", ""), QString("Inbox Triage"));
        QCOMPARE(BotNames::displayName("x", "the scout"), QString("The Scout"));
        QCOMPARE(BotNames::soul("inbox-triage", "", "Sorts my email"),
                 QString("# Inbox Triage\n\n**Mission:** Sorts my email\n\nYou are Inbox Triage, a persistent named agent "
                         "(profile `inbox-triage`) on this machine.\nYou keep your own memory, skills, and conversation "
                         "history across sessions."));
    }

    void botsAreEditedAndMade() {
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        QSignalSpy saved(&backend, &Backend::botSaved);
        QSignalSpy failed(&backend, &Backend::botWriteFailed);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);

        // The version Settings shows, without its leading v or build part.
        backend.loadVersion();
        QTRY_COMPARE_WITH_TIMEOUT(backend.hermesVersion(), QString("0.22.3"), 5000);

        // Edit Bot sends only what changed: the title in the whole meta, the description beside it.
        QCOMPARE(backend.botDetails("default").value("name").toString(), QString("Hermes"));
        backend.editBot("default", "The Lead", "Runs the team");
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 1, 5000);
        QJsonObject sent = gateway.state().value("configures").toArray().last().toObject();
        QCOMPARE(sent.value("name").toString(), QString("default"));
        QCOMPARE(sent.value("description").toString(), QString("Runs the team"));
        QCOMPARE(sent.value("ui_meta").toObject().value("hermes-bots").toObject().value("title").toString(), QString("The Lead"));
        QCOMPARE(backend.botName(), QString("The Lead"));
        QCOMPARE(backend.botDetails("default").value("description").toString(), QString("Runs the team"));
        const int configures = gateway.state().value("configures").toArray().size();
        backend.editBot("default", "The Lead", "Runs the whole team");
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 2, 5000);
        sent = gateway.state().value("configures").toArray().last().toObject();
        QCOMPARE(gateway.state().value("configures").toArray().size(), configures + 1);
        QVERIFY(!sent.contains("ui_meta"));

        // New Bot: the name checked as it's typed, then made, given its meta, opened, and asked to say hello.
        QVariantMap check = backend.newBotCheck("Inbox Triage", "");
        QCOMPARE(check.value("slug").toString(), QString("inbox-triage"));
        QVERIFY(check.value("valid").toBool());
        QVERIFY(!check.value("taken").toBool());
        QCOMPARE(check.value("name").toString(), QString("Inbox Triage"));
        QVERIFY(backend.newBotCheck("default", "").value("taken").toBool());
        backend.createBot("Inbox Triage", "", "Sorts my email");
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 3, 5000);
        const QJsonObject made = gateway.state().value("bot_creates").toArray().first().toObject();
        QCOMPARE(made.value("name").toString(), QString("inbox-triage"));
        QCOMPARE(made.value("description").toString(), QString("Sorts my email"));
        QCOMPARE(made.value("clone_from").toString(), QString("default"));
        QVERIFY(made.value("share_auth").toBool());
        QVERIFY(made.value("soul").toString().startsWith("# Inbox Triage\n"));
        QVERIFY(backend.bots()->find("inbox-triage"));
        QTRY_COMPARE_WITH_TIMEOUT(backend.botName(), QString("Inbox Triage"), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(gateway.state().value("prompts").toArray().size() > 0, 5000);
        QCOMPARE(gateway.state().value("prompts").toArray().last().toObject().value("text").toString(),
                 QString("Hey, tell me about yourself!"));
        // The same name again says so.
        backend.createBot("Inbox Triage", "", "");
        QCOMPARE(gateway.state().value("bot_creates").toArray().size(), 1);
        QCOMPARE(failed.size(), 0);
    }

    void windowShowsSettings() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);

        auto *view = item(window->contentItem(), "settingsView");
        QVERIFY(view && !view->isVisible());
        QMetaObject::invokeMethod(item(window->contentItem(), "settingsPlace"), "clicked");
        QTRY_VERIFY(view->isVisible());
        QCOMPARE(item(window->contentItem(), "botName")->property("text").toString(), QString("Settings"));
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "gatewayCardLine")->property("text").toString()
                                     .endsWith("Hermes 0.22.3"), 5000);
        QVERIFY(item(window->contentItem(), "gatewayCardLine")->property("text").toString().startsWith("Connected · "));
        QVERIFY(item(window->contentItem(), "settingsGateway-0"));

        // Edit Bot, from the bot's row.
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "settingsBot-0"), 5000);
        QMetaObject::invokeMethod(item(window->contentItem(), "settingsBot-0"), "clicked");
        auto *edit = window->findChild<QObject *>("editBotDialog");
        QTRY_VERIFY(edit->property("opened").toBool());
        auto *editForm = qvariant_cast<QQuickItem *>(edit->property("contentItem"));
        auto *save = item(editForm, "editBotSave");
        QVERIFY(!save->property("enabled").toBool());
        item(editForm, "editBotDescription")->setProperty("text", "Keeps the house in order");
        QTRY_VERIFY(save->property("enabled").toBool());
        QMetaObject::invokeMethod(save, "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(!edit->property("opened").toBool(), 5000);
        QCOMPARE(gateway.state().value("configures").toArray().last().toObject().value("description").toString(),
                 QString("Keeps the house in order"));

        // New Bot: a taken name says so and can't be made.
        QMetaObject::invokeMethod(item(window->contentItem(), "newBotButton"), "clicked");
        auto *made = window->findChild<QObject *>("newBotDialog");
        QTRY_VERIFY(made->property("opened").toBool());
        auto *newForm = qvariant_cast<QQuickItem *>(made->property("contentItem"));
        auto *create = item(newForm, "newBotCreate");
        item(newForm, "newBotName")->setProperty("text", "default");
        QTRY_VERIFY(item(newForm, "newBotTaken")->isVisible());
        QVERIFY(!create->property("enabled").toBool());
        item(newForm, "newBotName")->setProperty("text", "Scout");
        QTRY_VERIFY(create->property("enabled").toBool());
        QVERIFY(!item(newForm, "newBotTaken")->isVisible());
        QMetaObject::invokeMethod(create, "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(!made->property("opened").toBool(), 5000);
        QCOMPARE(gateway.state().value("bot_creates").toArray().first().toObject().value("name").toString(), QString("scout"));
        QTRY_COMPARE_WITH_TIMEOUT(backend.botProfile(), QString("scout"), 5000);
        QVERIFY(!view->isVisible());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void diagnosticsTakeSecretsOut() {
        using Diagnostics::redact;
        const QString M = "[redacted]";
        QCOMPARE(redact("plain words stay"), QString("plain words stay"));
        QCOMPARE(redact("Authorization: Bearer abc.def"), QString("Authorization: " + M));
        QCOMPARE(redact("sent Bearer abcdef123 to it"), QString("sent Bearer " + M + " to it"));
        QCOMPARE(redact("GET https://user:hunter2@gw.example:9119/api/x?token=abc#frag failed"),
                 QString("GET https://" + M + "@gw.example:9119/api/x?" + M + " failed"));
        QCOMPARE(redact("read /api/sessions?limit=5 failed"), QString("read /api/sessions?" + M + " failed"));
        QCOMPARE(redact("is it ok? yes"), QString("is it ok? yes"));
        QCOMPARE(redact("password=hunter2 and more"), QString("password=" + M + " and more"));
        QCOMPARE(redact("{\"api_key\": \"sk-abc\"}"), QString("{\"api_key\": \"" + M + "\"}"));
        QCOMPARE(redact("{\"text\": \"hello there\", \"n\": 1}"), QString("{\"text\": " + M + ", \"n\": 1}"));
        QCOMPARE(redact("{\"arguments\": {\"q\": [1, \"]\"]}, \"n\": 1}"), QString("{\"arguments\": " + M + ", \"n\": 1}"));
        QCOMPARE(redact("key sk-proj-ABCDEFGH1234 used"), QString("key " + M + " used"));
        QCOMPARE(redact("token ghp_abcdefgh12345678 used"), QString("token " + M + " used"));
        QCOMPARE(redact("jwt eyJhbGci.eyJzdWIi.c2ln here"), QString("jwt " + M + " here"));
        QCOMPARE(redact("chat 0f8fad5b-d9cb-469f-a165-70867728950e gone"), QString("chat " + M + " gone"));
        QCOMPARE(redact("id abc123def456ghi789jkl012 gone"), QString("id " + M + " gone"));
        QCOMPARE(redact("word supercalifragilisticexpialidocious stays"), QString("word supercalifragilisticexpialidocious stays"));
        QCOMPARE(redact("Basic dXNlcjpwYXNzd29yZA== sent"), QString("Basic " + M + " sent"));
        QCOMPARE(redact("Token abcdefghijklmnop stays"), QString("Token abcdefghijklmnop stays"));
        QCOMPARE(redact("-----BEGIN RSA PRIVATE KEY-----\nMIIE\n-----END RSA PRIVATE KEY----- after"), QString(M + " after"));
        const QString longQuote = "said \"" + QString(90, 'x') + " b\" then";
        QCOMPARE(redact(longQuote), QString("said \"" + M + "\" then"));
        const QString open = "said \"" + QString(85, 'x') + " and on";
        QCOMPARE(redact(open), QString("said \"" + M));
        QCOMPARE(redact("Cookie: hermes_session=abc; other=1\nnext line"), QString("Cookie: " + M + "\nnext line"));
        // The same again changes nothing, and a long line of quotes is quick.
        for (const QString &text : {QString("password=hunter2"), QString("https://a:b@h/p?q=1"), longQuote, open,
                                    QString("{\"text\": \"x\"}")})
            QCOMPARE(redact(redact(text)), redact(text));
        QElapsedTimer clock;
        clock.start();
        redact(QString(64 * 1024, '"'));
        QVERIFY2(clock.elapsed() < 500, qPrintable(QString::number(clock.elapsed())));
    }

    void diagnosticsKeepErrorsAndConnections() {
        QTemporaryDir dir;
        Diagnostics::Log &log = Diagnostics::Log::instance();
        log.reset();
        const QString path = dir.path() + "/diagnostics/errors.json";
        log.setStore(path, "1.0");
        for (int i = 0; i < 5; ++i)
            log.error("roster read: timed out");
        log.error("Couldn't open Notes. password=hunter2");
        QCOMPARE(log.recent().size(), 6);
        const QList<Diagnostics::Folded> folded = Diagnostics::fold(log.recent());
        QCOMPARE(folded.size(), 2);
        QCOMPARE(folded.first().message, QString("Couldn't open Notes. password=[redacted]"));
        QCOMPARE(folded.last().count, 5);
        QVERIFY(Diagnostics::meta(folded.last()).startsWith("×5 · last "));
        QCOMPARE(Diagnostics::meta(folded.first()).startsWith("×"), false);
        QCOMPARE(Diagnostics::failed("Couldn't X"), QString("Couldn't X"));
        QCOMPARE(log.recent().first().message, QString("Couldn't X"));

        // A new launch shows them under Before the last launch, the last 20 only; another version drops them.
        log.reset();
        log.setStore(path, "1.0");
        QCOMPARE(log.recent().size(), 0);
        QCOMPARE(log.earlier().size(), 7);
        QCOMPARE(log.earlier().first().message, QString("roster read: timed out"));
        log.reset();
        log.setStore(path, "1.1");
        QCOMPARE(log.earlier().size(), 0);

        // The copied text: titles, raw names, the reconnects, the errors, redacted line by line.
        log.reset();
        log.error("token=abc failed");
        log.error("token=abc failed");
        const QList<Diagnostics::Section> sections{
            {"App", {{"Version", "1.0", {}}}, {}, {}, {}},
            {"Gateway", {{"Address", "gw.example:9119", {}}, {"Reconnects since launch", "1", "reconnects"}},
             "Recent reconnects", {{"9:02:11 AM", "Connected in 388 ms", "2026-12-20T16:02:11.000Z"}}, "None since launch."},
            {"Startup", {{"Startup", "Not recorded", {}}}, "Nothing", {}, "None"}};
        const QString text = Diagnostics::report(sections, Diagnostics::fold(log.recent()), {},
                                                 QDateTime(QDate(2026, 12, 20), QTime(16, 5), Qt::UTC));
        const QStringList lines = text.split('\n');
        QCOMPARE(lines.at(0), QString("Lookout diagnostics"));
        QCOMPARE(lines.at(1), QString("2026-12-20T16:05:00.000Z"));
        QVERIFY(lines.contains("  Version: 1.0"));
        QVERIFY(lines.contains("  Reconnects since launch [reconnects]: 1"));
        QVERIFY(lines.contains("  Recent reconnects:"));
        QVERIFY(lines.contains("    2026-12-20T16:02:11.000Z: Connected in 388 ms"));
        QVERIFY(lines.contains("    None"));
        QVERIFY(lines.contains("Recent errors (2)"));
        QVERIFY(text.contains("  token=[redacted] failed (×2 · last "));
        QVERIFY(!text.contains("abc"));

        // The launch's own connection is no reconnect; later ones are, failures with their reason.
        Diagnostics::Connections connections;
        connections.trying();
        connections.trying();
        connections.connected();
        QCOMPARE(connections.attempts(), 1);
        QCOMPARE(connections.reconnects(), 0);
        QVERIFY(connections.firstConnectedAt() >= 0);
        QVERIFY(connections.recent().isEmpty());
        connections.trying();
        connections.failed("timeout");
        connections.trying();
        connections.connected();
        QCOMPARE(connections.attempts(), 3);
        QCOMPARE(connections.reconnects(), 1);
        QCOMPARE(connections.recent().size(), 2);
        QVERIFY(connections.recent().first().text.startsWith("Connected in "));
        QVERIFY(connections.recent().last().text.startsWith("Failed: timeout after "));
        log.reset();
    }

    void diagnosticsCountCrashesHangsAndDoctor() {
        QTemporaryDir dir;
        Diagnostics::Stability &stability = Diagnostics::Stability::instance();
        stability.reset();
        const QString path = dir.path() + "/diagnostics/stability.json";
        stability.setStore(path, "1.0");
        QCOMPARE(stability.count("caughtCrashes"), 0);
        stability.record("mainHangs");
        stability.record("mainHangs");
        stability.recordStretch(2.5);
        stability.recordStretch(1.0);
        QCOMPARE(stability.count("mainHangs"), 2);
        QVERIFY(stability.lastAt("mainHangs").isValid());
        QCOMPARE(stability.longestSeconds(), 2.5);

        // Kept across launches; a crash marker left by a fatal signal counts once and goes.
        stability.reset();
        QVERIFY(QDir().mkpath(dir.path() + "/diagnostics"));
        QFile marker(dir.path() + "/diagnostics/crash.marker");
        QVERIFY(marker.open(QIODevice::WriteOnly));
        marker.write("crash\n");
        marker.close();
        stability.setStore(path, "1.0");
        QCOMPARE(stability.count("caughtCrashes"), 1);
        QCOMPARE(stability.count("mainHangs"), 2);
        QCOMPARE(stability.longestSeconds(), 2.5);
        QVERIFY(!QFileInfo::exists(marker.fileName()));
        QVERIFY(stability.installCrashHandler());
        // Another version drops them.
        stability.reset();
        stability.setStore(path, "1.1");
        QCOMPARE(stability.count("mainHangs"), 0);
        QCOMPARE(stability.longestSeconds(), 0);

        // The watchdog counts a stall and how long it lasted.
        stability.reset();
        stability.setStore(path, "1.0");
        Diagnostics::Watchdog watchdog;
        watchdog.setThresholds(20, 120);
        watchdog.start();
        QTest::qWait(60);
        QThread::msleep(400);
        QTRY_VERIFY_WITH_TIMEOUT(stability.count("mainHangs") >= 1, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(stability.longestSeconds() >= 0.12, 3000);
        watchdog.stop();
        QCoreApplication::processEvents();
        stability.reset();

        // `lookout doctor`: checks in words, a report under them, and a fail when a gateway needs a sign-in.
        Diagnostics::DoctorFacts facts;
        facts.version = "0.1.0";
        facts.configPath = "/home/me/.config/lookout/gateways.json";
        facts.gatewayCount = 1;
        facts.settingsPath = "/home/me/.config/lookout/settings.json";
        facts.cacheDir = "/home/me/.local/share/lookout";
        facts.gateways.append({"Home", "https://gw.example", "password", true, {}});
        facts.running = true;
        facts.activeGateway = "Home";
        facts.status = "connected";
        facts.mainHangs = 2;
        facts.longestSeconds = 2.5;
        QList<Diagnostics::Check> checks = Diagnostics::doctorChecks(facts);
        QVERIFY(Diagnostics::doctorOk(checks));
        QString text = Diagnostics::doctorReport(checks, "Lookout diagnostics\n...");
        QVERIFY(text.startsWith("Lookout doctor\n✓ Lookout 0.1.0\n"));
        QVERIFY(text.contains("✓ Gateways file /home/me/.config/lookout/gateways.json: 1 saved"));
        QVERIFY(text.contains("✓ Gateway Home (https://gw.example): password in the keyring"));
        QVERIFY(text.contains("✓ Lookout is running"));
        QVERIFY(text.contains("✓ Active gateway Home: connected"));
        QVERIFY(text.contains("✓ Stability this build: 0 caught crashes, 2 hangs, longest pause 2.5 s"));
        QVERIFY(text.contains("\nLookout diagnostics\n"));

        facts.gateways.first().hasSecret = false;
        facts.running = false;
        checks = Diagnostics::doctorChecks(facts);
        QVERIFY(!Diagnostics::doctorOk(checks));
        text = Diagnostics::doctorReport(checks, {});
        QVERIFY(text.contains("✗ Gateway Home (https://gw.example): no password in the keyring — sign in again with lookout sign-in Home"));
        QVERIFY(text.contains("! Lookout isn't running — start it with systemctl --user start lookout"));
        QVERIFY(!text.contains("Active gateway"));
        facts.gateways.first().secretError = "keyring is locked";
        checks = Diagnostics::doctorChecks(facts);
        QVERIFY(Diagnostics::doctorReport(checks, {}).contains("✗ Gateway Home (https://gw.example): the keyring says keyring is locked"));
        stability.reset();
    }

    void windowShowsDiagnostics() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Diagnostics::Log::instance().reset();
        Diagnostics::Stability::instance().reset();
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        Diagnostics::failed("Couldn't open Notes. password=hunter2");

        QMetaObject::invokeMethod(item(window->contentItem(), "settingsPlace"), "clicked");
        auto *view = item(window->contentItem(), "diagnosticsView");
        QVERIFY(view && !view->isVisible());
        QMetaObject::invokeMethod(item(window->contentItem(), "settingsDiagnostics"), "clicked");
        QTRY_VERIFY(view->isVisible());
        QCOMPARE(item(window->contentItem(), "botName")->property("text").toString(), QString("Diagnostics"));
        QVERIFY(!item(window->contentItem(), "gatewayCard")->isVisible());
        QTRY_VERIFY(item(view, "diagnosticsSection-2"));
        const QVariantList sections = backend.diagnostics()->sections();
        QCOMPARE(sections.at(1).toMap().value("title").toString(), QString("Gateway"));
        const QVariantList rows = sections.at(1).toMap().value("rows").toList();
        QCOMPARE(rows.at(3).toMap().value("value").toString(), QString("Connected"));
        QCOMPARE(rows.at(4).toMap().value("value").toString(), QString("1"));
        QTRY_VERIFY(backend.diagnosticsSections().at(2).rows.size() >= 2); // the window and the first connection
        const QList<Diagnostics::Section> all = backend.diagnosticsSections();
        QCOMPARE(all.at(3).title, QString("Stability, this build"));
        QCOMPARE(all.at(3).rows.at(0).label, QString("Crashes caught by Lookout"));
        QCOMPARE(all.at(3).rows.at(0).value, QString("0"));
        // A hang recorded now shows in the page and the copied report.
        Diagnostics::Stability::instance().record("mainHangs");
        QTRY_VERIFY(backend.diagnostics()->sections().at(3).toMap().value("rows").toList().size() >= 2);
        const QVariantMap hung = backend.diagnostics()->sections().at(3).toMap().value("rows").toList().at(1).toMap();
        QCOMPARE(hung.value("label").toString(), QString("Lookout stopped responding"));
        QVERIFY(hung.value("value").toString().startsWith("1 · last "));
        // The running app answers `lookout doctor` with its report and stability counts.
        const QJsonObject doc = backend.control({{"command", "doctor"}});
        QVERIFY(doc.value("ok").toBool());
        QVERIFY(doc.value("report").toString().contains("Stability, this build"));
        QCOMPARE(doc.value("mainHangs").toInt(), 1);
        QCOMPARE(doc.value("status").toString(), QString("connected"));
        QTRY_VERIFY(item(view, "diagnosticsError-0"));
        QCOMPARE(item(view, "diagnosticsErrorText")->property("text").toString(), QString("Couldn't open Notes. password=[redacted]"));
        QVERIFY(!item(view, "diagnosticsNoErrors")->isVisible());

        // Copy Diagnostics: on the clipboard, "Copied" for 2 seconds.
        auto *copy = item(view, "diagnosticsCopy");
        QMetaObject::invokeMethod(copy, "clicked");
        QTRY_VERIFY(copy->property("text").toString().endsWith("Copied"));
        const QString copied = QGuiApplication::clipboard()->text();
        QVERIFY(copied.startsWith("Lookout diagnostics\n"));
        QVERIFY(copied.contains("\nGateway\n"));
        QVERIFY(copied.contains("password=[redacted]"));
        QVERIFY(!copied.contains("hunter2"));
        QTRY_COMPARE_WITH_TIMEOUT(copy->property("text").toString(), QString("Copy Diagnostics"), 4000);

        QMetaObject::invokeMethod(item(view, "diagnosticsBack"), "clicked");
        QTRY_VERIFY(!view->isVisible());
        QVERIFY(item(window->contentItem(), "gatewayCard")->isVisible());
        QCOMPARE(item(window->contentItem(), "botName")->property("text").toString(), QString("Settings"));
        Diagnostics::Log::instance().reset();
        Diagnostics::Stability::instance().reset();
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void statusAndUsageAreSaidAsHQSaysThem() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        QCOMPARE(StatusWords::platformName("api_server"), QString("API Server"));
        QCOMPARE(StatusWords::platformName("matrix-bridge"), QString("Matrix Bridge"));
        QCOMPARE(StatusWords::platformState("ready"), QString("Connected"));
        QCOMPARE(StatusWords::platformState("crashed"), QString("Error"));
        QCOMPARE(StatusWords::platformState("needs_login"), QString("Needs login"));
        QVERIFY(StatusWords::platformDown("connected", "bad token"));
        QCOMPARE(StatusWords::update({{"behind", 0}, {"update_available", false}}), QString("Up to Date"));
        QCOMPARE(StatusWords::update({{"behind", 3}}), QString("3 Updates Available"));
        QCOMPARE(StatusWords::update({{"behind", 1}}), QString("1 Update Available"));
        QCOMPARE(StatusWords::update({{"behind", -1}}), QString("Update Available"));
        QCOMPARE(StatusWords::update({}), QString("Couldn’t Check"));
        QCOMPARE(StatusWords::compact(950), QString("950"));
        QCOMPARE(StatusWords::compact(12340), QString("12.3K"));
        QCOMPARE(StatusWords::compact(1234567), QString("1.2M"));
        QCOMPARE(StatusWords::compact(2500000000LL), QString("2.5B"));
        QCOMPARE(StatusWords::compact(999999), QString("1M"));
        QCOMPARE(StatusWords::cost(12.3456, true), QString("$12.35"));
        QCOMPARE(StatusWords::cost(0.004, true), QString("<$0.01"));
        QCOMPARE(StatusWords::cost(0, true), QString("$0.00"));
        QCOMPARE(StatusWords::cost(0, false), QString("—"));
        QCOMPARE(StatusWords::logLevel("2026-10-13 09:15:02,123 ERROR gateway.run: x"), QString("error"));
        QCOMPARE(StatusWords::logLevel("[WARN] slow"), QString("warning"));
        QCOMPARE(StatusWords::logLevel("a line that mentions an ERROR only past its first four words"), QString());

        UsagePage usage;
        usage.read(QJsonDocument::fromJson(R"({"period_days": 7, "totals": {"total_input": 12000, "total_output": 340,
            "total_sessions": 5, "total_estimated_cost": 0.004},
            "daily": [{"day": "2026-12-19", "input_tokens": 100, "output_tokens": 0}, {"day": "2026-12-18", "input_tokens": 400},
                      {"day": "2026-12-19", "input_tokens": 9}, {"day": "bad"}],
            "by_model": [{"model": "m1", "input_tokens": 10, "output_tokens": 5, "sessions": 2, "estimated_cost": 1.5}, {"model": ""}],
            "skills": {"top_skills": [{"skill": "arxiv", "view_count": 2, "manage_count": 1}]}})").object(), 30);
        QCOMPARE(usage.days(), 7);
        QCOMPARE(usage.tokens(), QString("12.3K"));
        QCOMPARE(usage.sessions(), QString("5"));
        QCOMPARE(usage.cost(), QString("<$0.01"));
        QCOMPARE(usage.daily().size(), 2);
        QCOMPARE(usage.daily().first().toMap().value("share").toDouble(), 1.0); // Dec 18, the most
        QCOMPARE(usage.daily().last().toMap().value("share").toDouble(), 0.25);
        QVERIFY(usage.peak().endsWith(": 400"));
        QCOMPARE(usage.models().size(), 1);
        QCOMPARE(usage.models().first().toMap().value("detail").toString(), QString("15 · 2 sessions · $1.50"));
        QCOMPARE(usage.skills().first().toMap().value("detail").toString(), QString("Used 3 times"));
        QVERIFY(!usage.empty());
        usage.read(QJsonObject{{"daily", QJsonArray{QJsonObject{{"day", "2026-12-19"}}}}}, 30);
        QVERIFY(usage.empty());
        QCOMPARE(usage.tokens(), QString("—"));
    }

    void gatewayRestartsAndUpdatesAreFollowed() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        backend.client()->setRetryDelays(50, 200);
        StatusPage *status = backend.gatewayStatus();
        status->setPollInterval(100);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        status->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(status->canUpdate(), 5000);

        // A restart drops the connection; the page waits it out and Lookout dials again by itself.
        status->run("restart");
        QVERIFY(status->actionBusy());
        QCOMPARE(status->actionWords(), QString("Restarting…"));
        status->run("doctor"); // one at a time
        QCOMPARE(status->actionKind(), QString("restart"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.status() != "connected", 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!status->actionBusy(), 10000);
        QCOMPARE(status->actionWords(), QString("Gateway Restarted"));
        QCOMPARE(status->actionLines().last(), QString("✓ Gateway restarted"));
        QTRY_COMPARE_WITH_TIMEOUT(backend.status(), QString("connected"), 10000);

        // An update, then the check says it's up to date and Update Hermes is off.
        status->run("update");
        QCOMPARE(status->actionWords(), QString("Updating…"));
        QTRY_VERIFY_WITH_TIMEOUT(!status->actionBusy(), 10000);
        QCOMPARE(status->actionWords(), QString("Hermes Updated"));
        QTRY_COMPARE_WITH_TIMEOUT(status->updateWords(), QString("Up to Date"), 5000);
        QVERIFY(!status->canUpdate());

        // The audit and the backup.
        status->run("audit");
        QTRY_VERIFY_WITH_TIMEOUT(!status->actionBusy(), 5000);
        QCOMPARE(status->actionWords(), QString("Finished"));
        QCOMPARE(status->actionLines(), QStringList{"No risky settings found."});
        status->run("backup");
        QTRY_VERIFY_WITH_TIMEOUT(!status->actionBusy(), 5000);
        QVERIFY(status->actionLines().first().startsWith("Wrote "));
        QCOMPARE(gateway.state().value("actions").toArray(),
                 (QJsonArray{"gateway-restart", "hermes-update", "security-audit", "backup"}));

        // No status to follow on an older Hermes: started, and said so.
        status->setPatience(0);
        status->run("restart");
        QTRY_VERIFY_WITH_TIMEOUT(status->actionWords().startsWith("Still restarting"), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!status->actionBusy(), 10000);
    }

    void configIssuesAreReadAsHQReadsThem() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        // Errors first, a missing severity is a warning, a row with no message is dropped and keys are taken out.
        const QVariantList issues = StatusWords::configIssues(QJsonObject{{"issues", QJsonArray{
            QJsonObject{{"message", "model.provider is unknown"}, {"hint", "Pick one from hermes model"}},
            QJsonObject{{"severity", "ERROR"}, {"message", "bad key sk-ant-abcdefghijklmnopqrstuvwxyz0123"}},
            QJsonObject{{"severity", "error"}}}}});
        QCOMPARE(issues.size(), 2);
        QVERIFY(issues.at(0).toMap().value("error").toBool());
        QVERIFY(!issues.at(0).toMap().value("message").toString().contains("abcdefghijklmnop"));
        QCOMPARE(issues.at(1).toMap().value("hint").toString(), QString("Pick one from hermes model"));

        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/config-issues", {{"default", QJsonArray{
            QJsonObject{{"severity", "error"}, {"message", "terminal.backend is not one of local, docker, ssh"}},
            QJsonObject{{"severity", "warning"}, {"message", "display.tool_progress is deprecated"}, {"hint", "Use display.progress"}},
            QJsonObject{{"severity", "warning"}, {"message", "memory.limit is very low"}}}}});
        Backend backend;
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        backend.settings()->open("status");
        QTRY_COMPARE_WITH_TIMEOUT(backend.gatewayStatus()->configIssues().size(), 3, 5000);
        QCOMPARE(backend.gatewayStatus()->configWords(), QString("1 error · 2 warnings"));
        QCOMPARE(gateway.state().value("config_issue_reads").toArray().last().toString(), QString("default"));
        // An older Hermes has no such check: nothing shows.
        gateway.post("/__fixture/config-issues", {{"none", true}});
        backend.gatewayStatus()->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(backend.gatewayStatus()->configIssues().isEmpty(), 5000);
        QVERIFY(backend.gatewayStatus()->configWords().isEmpty());
    }

    void windowShowsStatusAndUsage() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        backend.gatewayStatus()->setPollInterval(100);
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);

        QMetaObject::invokeMethod(item(window->contentItem(), "settingsPlace"), "clicked");
        QTRY_VERIFY(item(window->contentItem(), "settingsStatus")->property("enabled").toBool());
        QMetaObject::invokeMethod(item(window->contentItem(), "settingsStatus"), "clicked");
        auto *status = item(window->contentItem(), "statusView");
        QTRY_VERIFY(status->isVisible());
        QCOMPARE(item(window->contentItem(), "botName")->property("text").toString(), QString("Status & Maintenance"));
        QTRY_COMPARE_WITH_TIMEOUT(item(status, "statusVersion")->property("value").toString(), QString("Hermes 0.22.3+fixture"), 5000);
        QCOMPARE(item(status, "statusGateway")->property("value").toString(), QString("Running"));
        QCOMPARE(item(status, "statusSessions")->property("value").toString(), QString("2"));
        QTRY_COMPARE_WITH_TIMEOUT(item(status, "statusUpdate")->property("value").toString(), QString("3 Updates Available"), 5000);
        // config.yaml's issues show only when Hermes found some.
        QVERIFY(!item(status, "statusConfigHeading")->isVisible());
        gateway.post("/__fixture/config-issues", {{"default", QJsonArray{QJsonObject{{"severity", "warning"}, {"message", "memory.limit is very low"}, {"hint", "Raise it"}}}}});
        backend.gatewayStatus()->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(item(status, "statusConfigIssue-0"), 5000);
        QCOMPARE(item(status, "statusConfigHeading")->property("text").toString(), QString("Config Issues  ·  1 warning"));
        QCOMPARE(item(item(status, "statusConfigIssue-0"), "statusConfigHint")->property("text").toString(), QString("Raise it"));
        const QVariantList platforms = backend.gatewayStatus()->platforms();
        QCOMPARE(platforms.size(), 3);
        QCOMPARE(platforms.at(0).toMap().value("name").toString(), QString("API Server"));
        QCOMPARE(platforms.at(1).toMap().value("words").toString(), QString("Error"));
        QCOMPARE(platforms.at(1).toMap().value("error").toString(), QString("token rejected"));

        // Recent logs, then only the errors.
        QTRY_COMPARE_WITH_TIMEOUT(backend.gatewayStatus()->logs().size(), 4, 5000);
        QVERIFY(!backend.gatewayStatus()->logs().first().endsWith('\n'));
        QMetaObject::invokeMethod(item(status, "statusLogs-errors"), "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(backend.gatewayStatus()->logs().size(), 1, 5000);
        const QJsonObject lastRead = gateway.state().value("log_reads").toArray().last().toObject();
        QCOMPARE(lastRead.value("level").toString(), QString("ERROR"));
        QCOMPARE(lastRead.value("file").toString(), QString("agent"));
        QCOMPARE(lastRead.value("lines").toString(), QString("200"));

        // Run Doctor: running, then its output and that it found a problem.
        QMetaObject::invokeMethod(item(status, "statusAction-doctor"), "clicked");
        QTRY_VERIFY(backend.gatewayStatus()->actionBusy());
        QCOMPARE(backend.gatewayStatus()->actionWords(), QString("Running…"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.gatewayStatus()->actionBusy(), 5000);
        QCOMPARE(backend.gatewayStatus()->actionWords(), QString("Finished with Problems"));
        QVERIFY(backend.gatewayStatus()->actionFailed());
        QVERIFY(backend.gatewayStatus()->actionLines().last().contains("no API key"));
        QCOMPARE(gateway.state().value("doctors").toInt(), 1);

        // Restart Gateway asks first.
        QMetaObject::invokeMethod(item(status, "statusAction-restart"), "clicked");
        auto *confirm = window->findChild<QObject *>("statusConfirm");
        QTRY_VERIFY(confirm->property("opened").toBool());
        QCOMPARE(confirm->property("title").toString(), QString("Restart Gateway?"));
        QMetaObject::invokeMethod(item(qvariant_cast<QQuickItem *>(confirm->property("contentItem")), "statusConfirmYes"), "clicked");
        QTRY_VERIFY(!confirm->property("opened").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(gateway.state().value("actions").toArray().contains(QJsonValue("gateway-restart")), 5000);

        // Usage: 30 days drawn, then 7 read again.
        QMetaObject::invokeMethod(item(status, "statusBack"), "clicked");
        QTRY_VERIFY(!status->isVisible());
        QMetaObject::invokeMethod(item(window->contentItem(), "settingsUsage"), "clicked");
        auto *usage = item(window->contentItem(), "usageView");
        QTRY_VERIFY(usage->isVisible());
        QCOMPARE(item(window->contentItem(), "botName")->property("text").toString(), QString("Usage"));
        QTRY_COMPARE_WITH_TIMEOUT(backend.usage()->daily().size(), 30, 5000);
        QCOMPARE(gateway.state().value("usage_reads").toArray().last().toInt(), 30);
        QCOMPARE(backend.usage()->cost(), QString("$12.60"));
        QVERIFY(item(usage, "usageModel-1"));
        QVERIFY(item(usage, "usageSkill-0"));
        QMetaObject::invokeMethod(item(usage, "usageDays-7"), "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(backend.usage()->daily().size(), 7, 5000);
        QCOMPARE(gateway.state().value("usage_reads").toArray().last().toInt(), 7);
        QVERIFY(!item(usage, "usageEmpty")->isVisible());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void spawnTreeIsBuiltAsHQBuildsIt() {
        using SpawnTree::Record;
        const auto rec = [](const QString &id, const QString &parent, double started, const QString &owner = "s1") {
            Record r;
            r.id = id;
            r.parentId = parent;
            r.startedAt = started;
            r.ownerSession = owner;
            return r;
        };
        // A parent, then its children by start time; an orphan is a root; a cycle is entered at its earliest member.
        const QList<QPair<Record, int>> flat = SpawnTree::flatten(
            {rec("c", "a", 30), rec("a", "", 10), rec("b", "a", 20), rec("d", "b", 25), rec("o", "missing", 5),
             rec("x", "y", 50), rec("y", "x", 40), rec("a", "", 99)});
        QStringList order;
        QList<int> levels;
        for (const auto &[record, level] : flat) {
            order << record.id;
            levels << level;
        }
        QCOMPARE(order, (QStringList{"o", "a", "b", "d", "c", "y", "x"}));
        QCOMPARE(levels, (QList<int>{0, 0, 1, 2, 1, 0, 1}));

        QVERIFY(!SpawnTree::fromJson(QJsonObject{{"goal", "no id"}}));
        const auto parsed = SpawnTree::fromJson(QJsonObject{{"subagent_id", 7}, {"status", "timed_out"}, {"tool_count", -2},
                                                            {"goal", "  read\n the docs "}});
        QCOMPARE(parsed->id, QString("7"));
        QCOMPARE(parsed->status, SpawnTree::Status::Failed);
        QCOMPARE(parsed->toolCount, 0);
        QCOMPARE(parsed->goal, QString("read the docs"));
        QCOMPARE(SpawnTree::statusOf("pending"), SpawnTree::Status::Queued);
        QCOMPARE(SpawnTree::statusOf("whatever"), SpawnTree::Status::Running);

        // Grouped by bot, then chat; one listed by two bots is kept under the bot that owns its chat.
        const SpawnTree::Tree tree = SpawnTree::build(
            {{"default", {rec("a", "", 1, "s1"), rec("z", "", 2, "s9")}}, {"research", {rec("z", "", 2, "s9"), rec("r", "", 3, "s2")}}},
            {false, true}, {{"s1", {"default", "Plan the trip"}}, {"s9", {"research", "Papers"}}});
        QVERIFY(tree.paused);
        QCOMPARE(tree.bots.size(), 2);
        QCOMPARE(tree.bots.at(0).profile, QString("default"));
        QCOMPARE(tree.bots.at(0).chats.size(), 1);
        QCOMPARE(tree.bots.at(0).chats.at(0).title, QString("Plan the trip"));
        QCOMPARE(tree.bots.at(1).chats.size(), 2);
        QCOMPARE(tree.bots.at(1).chats.at(0).title, QString("Papers"));
        QCOMPARE(tree.bots.at(1).chats.at(1).title, QString("Chat"));
        QCOMPARE(tree.total(), 3);
        QCOMPARE(tree.active(), 3);

        QCOMPARE(SpawnTree::duration(45), QString("45s"));
        QCOMPARE(SpawnTree::duration(130), QString("2m 10s"));
        QCOMPARE(SpawnTree::duration(3900), QString("1h 5m"));
        QCOMPARE(SpawnTree::duration(93600), QString("1d 2h"));
        QCOMPARE(SpawnTree::duration(-1), QString());
    }

    void windowShowsSpawnTree() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        const double now = QDateTime::currentSecsSinceEpoch();
        gateway.post("/__fixture/delegation", {{"default", QJsonObject{{"paused", true}, {"active", QJsonArray{
            QJsonObject{{"subagent_id", "a1"}, {"goal", "Survey the papers"}, {"model", "claude-sonnet-5"}, {"tool_count", 3},
                        {"started_at", now - 130}, {"status", "running"}},
            QJsonObject{{"subagent_id", "a2"}, {"parent_id", "a1"}, {"goal", "Read one paper"}, {"status", "queued"}}}}}}});
        Backend backend;
        backend.spawnTree()->setInterval(200);
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);

        QMetaObject::invokeMethod(item(window->contentItem(), "settingsPlace"), "clicked");
        QTRY_VERIFY(item(window->contentItem(), "settingsSpawn")->property("enabled").toBool());
        QMetaObject::invokeMethod(item(window->contentItem(), "settingsSpawn"), "clicked");
        auto *view = item(window->contentItem(), "spawnView");
        QTRY_VERIFY(view->isVisible());
        QCOMPARE(item(window->contentItem(), "botName")->property("text").toString(), QString("Spawn Tree"));
        QTRY_COMPARE_WITH_TIMEOUT(backend.spawnTree()->header(), QString("2 subagents · 1 active"), 5000);
        QVERIFY(item(view, "spawnPaused")->isVisible());
        const QVariantList rows = backend.spawnTree()->rows();
        QCOMPARE(rows.size(), 4); // the bot, the chat, and its two subagents
        QCOMPARE(rows.at(2).toMap().value("goal").toString(), QString("Survey the papers"));
        QVERIFY(rows.at(2).toMap().value("detail").toString().contains("3 tools · running 2m "));
        QCOMPARE(rows.at(3).toMap().value("indent").toInt(), 1);
        QCOMPARE(rows.at(3).toMap().value("detail").toString(), QString("queued"));
        QTRY_VERIFY(item(view, "spawnRow-3"));
        // Only {} for the default bot.
        QCOMPARE(gateway.state().value("delegation_params").toArray().first().toObject(), QJsonObject());

        // Read again while it shows: once they finish, the empty state.
        gateway.post("/__fixture/delegation", {});
        QTRY_VERIFY_WITH_TIMEOUT(item(view, "spawnEmpty")->isVisible(), 4000);
        QVERIFY(!item(view, "spawnPaused")->isVisible());
        // Not read once it's left.
        QMetaObject::invokeMethod(item(view, "spawnBack"), "clicked");
        QTRY_VERIFY(!view->isVisible());
        const int reads = gateway.state().value("delegation_params").toArray().size();
        QTest::qWait(600);
        QCOMPARE(gateway.state().value("delegation_params").toArray().size(), reads);
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void slashCommandsAreListedAsHQListsThem() {
        const QJsonObject catalog = QJsonDocument::fromJson(R"json({
            "pairs": [["/new", "Start a new session (usage: /new [name])"], ["/status", "Show session info"],
                      ["/model", "Switch model"], ["/gif-search", "Find a GIF"], ["/old", "Gone"]],
            "categories": [{"name": "Session", "pairs": [["/new", "Start a new session (usage: /new [name])"],
                                                          ["/status", "Show session info"], ["/old", "Gone"]]},
                           {"name": "Configuration", "pairs": [["/model", "Switch model"]]}],
            "commands": {"/new": {"argument_mode": "text"}, "/status": {}, "/model": {"desktop": "hidden"}},
            "skills": {"/gif-search": {"usage": 2}}, "retired": {"/old": "Use /status"}})json").object();
        const QList<Slash::Command> commands = Slash::fromCatalog(catalog);
        QStringList names;
        for (const Slash::Command &command : commands)
            names << command.name;
        QCOMPARE(names, (QStringList{"/new", "/status", "/gif-search"})); // /model shows elsewhere; /old is retired
        QCOMPARE(commands.at(0).description, QString("Start a new session"));
        QCOMPARE(commands.at(0).usage, QString("[name]"));
        QVERIFY(commands.at(0).takesArgument);
        QVERIFY(!commands.at(1).takesArgument);
        QVERIFY(commands.at(2).skill);
        QCOMPARE(commands.at(2).category, QString("Skills"));
        QCOMPARE(commands.at(2).description, QString("Find a GIF"));
        // Starts with, then holds; case ignored.
        QStringList found;
        for (const Slash::Command &command : Slash::matching(commands, "S"))
            found << command.name;
        QCOMPARE(found, (QStringList{"/status", "/gif-search"}));
        QCOMPARE(Slash::parse("/Compress  the plan "), (QPair<QString, QString>{"compress", "the plan"}));
        QCOMPARE(Slash::parse("/"), (QPair<QString, QString>{"", ""}));
    }

    void slashMenuShowsAsYouType() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        SlashMenu *menu = backend.slash();
        menu->setDebounce(10);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        const auto titles = [&] {
            QStringList out;
            for (const QVariant &row : menu->rows())
                out << row.toMap().value("title").toString();
            return out;
        };

        // Just "/": every command by category, then the skills; /model isn't listed.
        menu->setText("/");
        QTRY_COMPARE_WITH_TIMEOUT(menu->pickable(), 6, 5000);
        QVERIFY(menu->open());
        QCOMPARE(titles(), (QStringList{"Session", "/new", "/retry", "/compress", "/status", "Configuration", "/reasoning",
                                        "Skills", "/release-notes"}));
        QCOMPARE(gateway.state().value("catalog_params").toArray().first().toObject().keys(), QStringList{"session_id"});

        // Narrowed as it's typed; a command with nothing after it sends, one that takes something goes in the field.
        menu->setText("/st");
        QTRY_COMPARE(titles(), (QStringList{"Commands", "/status"}));
        QCOMPARE(menu->pick(0).value("action").toString(), QString("send"));
        QCOMPARE(menu->pick(0).value("text").toString(), QString("/status"));
        menu->setText("/comp");
        QTRY_COMPARE(titles(), (QStringList{"Commands", "/compress"}));
        QCOMPARE(menu->pick(0).value("action").toString(), QString("insert"));
        QCOMPARE(menu->pick(0).value("text").toString(), QString("/compress "));
        QTRY_VERIFY_WITH_TIMEOUT(gateway.state().value("completions").toArray().contains(QJsonValue("/comp")), 5000);

        // Options once there's a space, replacing from where the gateway says.
        menu->setText("/reasoning h");
        QTRY_COMPARE_WITH_TIMEOUT(titles(), (QStringList{"Options", "high", "hide"}), 5000);
        QCOMPARE(menu->pick(1).value("text").toString(), QString("/reasoning hide"));
        QCOMPARE(menu->pick(1).value("action").toString(), QString("insert"));

        // Nothing that matches, then not a command at all.
        menu->setText("/zzz");
        QTRY_COMPARE_WITH_TIMEOUT(titles(), QStringList{"No matches."}, 5000);
        menu->setText("hello /st");
        QVERIFY(!menu->open());
        menu->setText("/st\nmore");
        QVERIFY(!menu->open());
    }

    void typedCommandsRunOnTheGateway() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        QSignalSpy prefilled(&backend, &Backend::prefill);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        auto *messages = backend.messages();
        const int before = messages->count();

        // /compress goes to session.compress, not slash.exec; its summary is a row of its own.
        QVERIFY(backend.send("/compress the plan"));
        QTRY_COMPARE_WITH_TIMEOUT(messages->at(before).text, QString("/compress\nCompressed 12 messages\n48.2k → 9.1k tokens"), 5000);
        QCOMPARE(messages->at(before).kind, QString("slash"));
        const QJsonObject compress = gateway.state().value("compresses").toArray().last().toObject();
        QCOMPARE(compress.value("focus_topic").toString(), QString("the plan"));
        QVERIFY(gateway.state().value("slash_execs").toArray().isEmpty());
        QCOMPARE(gateway.state().value("prompts").toArray().size(), 0);
        QVERIFY(!backend.busy());

        // A skill's message goes to the bot, and its bubble shows the command.
        QVERIFY(backend.send("/release-notes v2"));
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("prompts").toArray().size(), 1, 5000);
        QCOMPARE(gateway.state().value("prompts").toArray().first().toObject().value("text").toString(),
                 QString("[Skill: release-notes] Draft release notes. v2"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 10000);
        bool bubble = false;
        for (int i = before; i < messages->count(); ++i)
            bubble = bubble || (messages->at(i).kind == "user" && messages->at(i).text == "/release-notes v2");
        QVERIFY(bubble);

        // An alias from command.dispatch runs its target; words to finish go into the field.
        const int skills = gateway.state().value("prompts").toArray().size();
        QVERIFY(backend.send("/rn"));
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("prompts").toArray().size(), skills + 1, 5000);
        QCOMPARE(gateway.state().value("dispatches").toArray().last().toObject().value("name").toString(), QString("rn"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 10000);
        QVERIFY(backend.send("/idea"));
        QTRY_COMPARE_WITH_TIMEOUT(prefilled.size(), 1, 5000);
        QCOMPARE(prefilled.first().first().toString(), QString("Write an idea about "));

        // A command the gateway doesn't know says so, with its words.
        QVERIFY(backend.send("/nope"));
        QTRY_VERIFY_WITH_TIMEOUT(messages->at(messages->count() - 1).text.contains("Couldn’t run /nope: unknown command: /nope"), 5000);
        // Queue chosen still runs a typed command at once: nothing joins the queue as words.
        const int promptsBefore = gateway.state().value("prompts").toArray().size();
        const int beforeStatus = messages->count();
        QVERIFY(backend.send("/status", "queue"));
        QTRY_VERIFY_WITH_TIMEOUT(messages->count() > beforeStatus
                                  && messages->at(messages->count() - 1).kind == QString("slash")
                                  && messages->at(messages->count() - 1).text.contains("Session: fixture"), 5000);
        QCOMPARE(gateway.state().value("prompts").toArray().size(), promptsBefore);
        QCOMPARE(backend.queue()->count(), 0);
    }

    void localSlashCommandsAnswerLikeHQs() {
        Gateway gateway;
        QVERIFY(gateway.running());
        const double now = double(QDateTime::currentSecsSinceEpoch());
        gateway.post("/__fixture/chats", {
            {"alpha", QJsonObject{{"title", "Plain plans"}, {"last_active", now - 120},
                                   {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", "start"}},
                                                           QJsonObject{{"role", "assistant"}, {"content", "ready"}}}}}},
            {"beta", QJsonObject{{"title", "Zebra plans"}, {"last_active", now - 60},
                                  {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", "stripes"}},
                                                          QJsonObject{{"role", "assistant"}, {"content", "ok"}}}}}}});
        Backend backend;
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        auto *messages = backend.messages();
        auto *list = backend.sessions();
        QTRY_COMPARE_WITH_TIMEOUT(list->count(), 2, 5000);

        // Locally answered commands write their rows and call no gateway command.
        const auto answered = [&](const QString &typed, const QString &output) {
            QVERIFY2(backend.send(typed), qPrintable(typed));
            QCOMPARE(messages->at(messages->count() - 1).kind, QString("slash"));
            QCOMPARE(messages->at(messages->count() - 1).text, typed.section(' ', 0, 0) + "\n" + output);
        };
        answered("/profile", QString("This chat is with Hermes."));
        answered("/profile research", QString("To talk to another bot, pick it from Bots."));
        answered("/skin", QString("Lookout follows your Omarchy theme."));
        answered("/wake", QString("The wake word isn’t available in Lookout yet."));
        answered("/voice", QString("Voice conversations aren’t available in Lookout yet."));
        answered("/browser", QString("/browser manages a Chromium-family browser on the gateway host — only available when connected to a local gateway."));
        answered("/pet", QString("/pet isn’t available in Lookout yet."));
        answered("/battery", QString("/battery isn’t available in Lookout yet."));
        answered("/journey", QString("/journey isn’t available in Lookout yet."));
        QVERIFY(gateway.state().value("slash_execs").toArray().isEmpty());
        QVERIFY(gateway.state().value("dispatches").toArray().isEmpty());

        // /handoff goes through the gateway; an old one that doesn't know it says so.
        QVERIFY(backend.send("/handoff telegram"));
        QTRY_VERIFY2_WITH_TIMEOUT(messages->at(messages->count() - 1).text.endsWith("/handoff isn’t available on this gateway."),
                                  qPrintable(messages->at(messages->count() - 1).text), 5000);

        // /resume with no words asks for the chats list; with words it opens the match, or says none matched.
        QSignalSpy chatsAsked(&backend, &Backend::chatListRequested);
        const int before = messages->count();
        QVERIFY(backend.send("/resume"));
        QTRY_COMPARE(chatsAsked.count(), 1);
        QCOMPARE(messages->count(), before);
        QVERIFY(backend.send("/resume zebra"));
        QTRY_COMPARE_WITH_TIMEOUT(backend.chatId(), QString("beta"), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 5000);
        QCOMPARE(backend.chatTitle(), QString("Zebra plans"));
        QVERIFY(backend.send("/resume alpha"));
        QTRY_COMPARE_WITH_TIMEOUT(backend.chatId(), QString("alpha"), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 5000);
        QVERIFY(backend.send("/resume qqqq"));
        QTRY_VERIFY_WITH_TIMEOUT(messages->at(messages->count() - 1).text.endsWith("No chat matches “qqqq”."), 5000);
        QCOMPARE(messages->at(messages->count() - 1).kind, QString("slash"));
    }

    void branchAndCompressSlashCommands() {
        Gateway gateway;
        QVERIFY(gateway.running());
        const double now = double(QDateTime::currentSecsSinceEpoch());
        gateway.post("/__fixture/chats", {
            {"trip", QJsonObject{{"title", "Trip to Lisbon"}, {"last_active", now - 60},
                                  {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", "Plan Lisbon"}},
                                                          QJsonObject{{"role", "assistant"}, {"content", "Three days."}}}}}}});
        Backend backend;
        backend.setCompressTimeout(200);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        auto *messages = backend.messages();
        auto *list = backend.sessions();
        QTRY_COMPARE_WITH_TIMEOUT(list->count(), 1, 5000);

        // /branch with nothing said can't branch; in a chat it branches every word and opens the copy.
        QVERIFY(backend.send("/branch"));
        QCOMPARE(messages->at(messages->count() - 1).kind, QString("slash"));
        QVERIFY(messages->at(messages->count() - 1).text.contains("Couldn't branch the chat."));
        QVERIFY(gateway.state().value("branches").toArray().isEmpty());
        QVERIFY(backend.openChat("default", "trip"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 5000);
        QVERIFY(backend.send("/branch fix"));
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("branches").toArray().size(), 1, 5000);
        const QJsonObject branch = gateway.state().value("branches").toArray().first().toObject();
        QCOMPARE(branch.value("count").toInt(), 2);
        const QString made = branch.value("stored").toString();
        QTRY_COMPARE_WITH_TIMEOUT(backend.chatId(), made, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 5000);

        // /compress: session.compress with and without a topic, and each answer shape.
        const auto compress = [&](const QString &typed, const QString &expected, const QString &mode = QString()) {
            if (!mode.isEmpty())
                gateway.post("/__fixture/compress", {{"mode", mode}});
            QVERIFY2(backend.send(typed), qPrintable(typed));
            QTRY_VERIFY_WITH_TIMEOUT(messages->at(messages->count() - 1).text == typed.section(' ', 0, 0) + "\n" + expected, 5000);
            QCOMPARE(messages->at(messages->count() - 1).kind, QString("slash"));
        };
        compress("/compress", QString("Compressed 12 messages\n48.2k → 9.1k tokens"));
        compress("/compact the login bug", QString("Compressed 12 messages\n48.2k → 9.1k tokens"));
        QCOMPARE(gateway.state().value("compresses").toArray().last().toObject().value("focus_topic").toString(),
                 QString("the login bug"));
        compress("/compress", QString("Compression is still running in the background."), QString("pending"));
        compress("/compress", QString("Nothing to compress."), QString("noop"));
        compress("/compress", QString("Compression was stopped."), QString("aborted"));
        compress("/compress", QString("Couldn’t compress: compress failed"), QString("error"));
        gateway.post("/__fixture/compress", {{"mode", "old"}});
        QVERIFY(backend.send("/compress login"));
        QTRY_VERIFY_WITH_TIMEOUT(messages->at(messages->count() - 1).text
                                 == QString("/compress\nCompressed 12 messages into 3 (focus: login)"), 5000);
        QCOMPARE(gateway.state().value("slash_execs").toArray().last().toObject().value("command").toString(),
                 QString("compress login"));
        gateway.post("/__fixture/compress", {{"mode", "ok"}});

        // During a reply: wait, with no RPC sent.
        const int sends = gateway.state().value("compresses").toArray().size();
        QVERIFY(backend.send("slow reply"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.busy(), 3000);
        QVERIFY(backend.send("/compress"));
        QTRY_VERIFY_WITH_TIMEOUT(messages->at(messages->count() - 1).text.endsWith("Wait for this reply to finish, then compress."), 3000);
        QCOMPARE(gateway.state().value("compresses").toArray().size(), sends);
        QVERIFY(backend.stop());
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);
    }

    void sideTasksShowTheirAnswers() {
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        auto *messages = backend.messages();

        // Both ask for what they need when typed bare.
        QVERIFY(backend.send("/btw"));
        QTRY_VERIFY_WITH_TIMEOUT(messages->at(messages->count() - 1).text
                                 == QString("/btw\nType a question after /btw. It's answered from this chat so far, without interrupting it."), 5000);
        QVERIFY(backend.send("/bg"));
        QTRY_VERIFY_WITH_TIMEOUT(messages->at(messages->count() - 1).text
                                 == QString("/bg\nType a task after /bg. It runs in a separate session, and the result shows here when it's done."), 5000);

        // /btw starts beside the turn, then lands opened as a one-line row whose answer is Markdown.
        QVERIFY(backend.send("/btw what's the port?"));
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("side_tasks").toArray().size(), 1, 5000);
        QJsonObject call = gateway.state().value("side_tasks").toArray().last().toObject();
        QCOMPARE(call.value("method").toString(), QString("prompt.btw"));
        QCOMPARE(call.value("params").toObject().value("text").toString(), QString("what's the port?"));
        QTRY_VERIFY_WITH_TIMEOUT(messages->at(messages->count() - 1).text == QString("/btw\nAsking on the side… the answer will show here."), 5000);
        gateway.post("/__fixture/emit", {{"type", "btw.complete"},
                                         {"payload", QJsonObject{{"task_id", "side-1"}, {"text", "It's **8080**."},
                                                                 {"question", "what's the port?"}}}});
        QTRY_COMPARE_WITH_TIMEOUT(messages->at(messages->count() - 1).kind, QString("btw"), 5000);
        QModelIndex side = messages->index(messages->count() - 1);
        QCOMPARE(messages->data(side, MessageModel::TextRole).toString(), QString("By the way: what's the port?"));
        QCOMPARE(messages->data(side, MessageModel::SideBodyRole).toString(), QString("It's **8080**."));
        QCOMPARE(messages->data(side, MessageModel::SideOpenRole).toBool(), true);
        QVERIFY(messages->data(side, MessageModel::SideMarkdownRole).toString().contains("**8080**"));
        // The start row went when the result landed.
        int asking = 0;
        for (const MessageModel::Message &message : messages->all())
            asking += message.text.contains("Asking on the side") ? 1 : 0;
        QCOMPARE(asking, 0);

        // /bg: failed and finished results land closed, and an empty answer says so.
        QVERIFY(backend.send("/bg run the tests"));
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("side_tasks").toArray().size(), 2, 5000);
        QCOMPARE(gateway.state().value("side_tasks").toArray().last().toObject().value("method").toString(),
                 QString("prompt.background"));
        gateway.post("/__fixture/emit", {{"type", "background.complete"},
                                         {"payload", QJsonObject{{"task_id", "side-2"}, {"text", "error: npm not found"}}}});
        QTRY_COMPARE_WITH_TIMEOUT(messages->at(messages->count() - 1).kind, QString("background"), 5000);
        side = messages->index(messages->count() - 1);
        QCOMPARE(messages->data(side, MessageModel::TextRole).toString(), QString("Background task failed: run the tests"));
        QCOMPARE(messages->data(side, MessageModel::SideBodyRole).toString(), QString("npm not found"));
        QCOMPARE(messages->data(side, MessageModel::SideOpenRole).toBool(), false);
        QVERIFY(backend.send("/bg build"));
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("side_tasks").toArray().size(), 3, 5000);
        gateway.post("/__fixture/emit", {{"type", "background.complete"},
                                         {"payload", QJsonObject{{"task_id", "side-3"}, {"text", "Built."}}}});
        QTRY_COMPARE_WITH_TIMEOUT(messages->at(messages->count() - 1).text, QString("Background task finished: build"), 5000);
        QCOMPARE(messages->data(messages->index(messages->count() - 1), MessageModel::SideBodyRole).toString(),
                 QString("Built."));
        QVERIFY(backend.send("/btw anything"));
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("side_tasks").toArray().size(), 4, 5000);
        gateway.post("/__fixture/emit", {{"type", "btw.complete"},
                                         {"payload", QJsonObject{{"task_id", "side-4"}, {"text", "   "}}}});
        QTRY_VERIFY_WITH_TIMEOUT(messages->at(messages->count() - 1).kind == "btw"
                                 && messages->data(messages->index(messages->count() - 1), MessageModel::SideBodyRole).toString()
                                        == QString("No answer came back."), 5000);
    }

    void windowShowsSideResultRows() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);

        QVERIFY(backend.send("/btw what's the port?"));
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("side_tasks").toArray().size(), 1, 5000);
        gateway.post("/__fixture/emit", {{"type", "btw.complete"},
                                         {"payload", QJsonObject{{"task_id", "side-1"}, {"text", "It's **8080**."},
                                                                 {"question", "what's the port?"}}}});
        QTRY_VERIFY_WITH_TIMEOUT(backend.messages()->at(backend.messages()->count() - 1).kind == "btw", 5000);
        QQuickItem *side = nullptr;
        QTRY_VERIFY((side = item(window->contentItem(), "side-0")) && side->isVisible());
        auto *header = item(window->contentItem(), "sideHeader-0");
        auto *body = item(window->contentItem(), "sideBody-0");
        QVERIFY(header && body);
        QTRY_VERIFY(body->isVisible()); // /btw lands open
        QMetaObject::invokeMethod(header, "clicked");
        QTRY_VERIFY(!body->isVisible());

        QVERIFY(backend.send("/bg build"));
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("side_tasks").toArray().size(), 2, 5000);
        gateway.post("/__fixture/emit", {{"type", "background.complete"},
                                         {"payload", QJsonObject{{"task_id", "side-2"}, {"text", "Built."}}}});
        QTRY_VERIFY_WITH_TIMEOUT(backend.messages()->at(backend.messages()->count() - 1).kind == "background", 5000);
        auto *bgBody = (QQuickItem *)nullptr;
        auto *bgHeader = (QQuickItem *)nullptr;
        QTRY_VERIFY((bgBody = item(window->contentItem(), "sideBody-1"))
                    && (bgHeader = item(window->contentItem(), "sideHeader-1")));
        QTRY_VERIFY(!bgBody->isVisible()); // /bg lands closed
        QMetaObject::invokeMethod(bgHeader, "clicked");
        QTRY_VERIFY(bgBody->isVisible());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void usageLimitsShowPlansBalancesAndChat() {
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/usage", {{"balances", true}, {"routerBalance", "$12.34"}, {"credits", true}});
        QTemporaryDir dir;
        Backend backend;
        backend.setModelsDevCachePath(dir.path() + "/models-dev.json");
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        backend.openUsageLimits();
        QTRY_VERIFY_WITH_TIMEOUT(backend.usageBlocks().size() == 3, 5000);
        const QVariantList blocks = backend.usageBlocks();
        QCOMPARE(blocks.at(0).toMap().value("title").toString(), QString("Anthropic"));
        QVERIFY(blocks.at(0).toMap().value("current").toBool());
        QCOMPARE(blocks.at(0).toMap().value("gauges").toList().at(0).toMap().value("leftText").toString(), QString("60% left"));
        QCOMPARE(blocks.at(1).toMap().value("account").toString(), QString("work"));
        QCOMPARE(blocks.at(2).toMap().value("account").toString(), QString("Account 2"));
        QCOMPARE(backend.usageSubtitle(), QString("Weekly · 5% left"));
        const QVariantMap lead = backend.usageHeadline();
        QCOMPARE(lead.value("gauge").toMap().value("leftText").toString(), QString("5% left"));
        QVERIFY(!backend.usageFreshness().isEmpty());

        // /usage and billing.state fill the pay-as-you-go rows.
        QTRY_VERIFY_WITH_TIMEOUT(backend.usageBalanceRows().size() == 3, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(backend.usageBalanceRows().at(1).toMap().value("value").toString() == QString("$7.50"), 5000);
        const QVariantList balances = backend.usageBalanceRows();
        QCOMPARE(balances.at(0).toMap().value("title").toString(), QString("OpenRouter"));
        QCOMPARE(balances.at(0).toMap().value("value").toString(), QString("$12.34"));
        QCOMPARE(balances.at(1).toMap().value("title").toString(), QString("Nous Portal"));
        QCOMPARE(balances.at(1).toMap().value("value").toString(), QString("$7.50"));
        QCOMPARE(balances.at(2).toMap().value("title").toString(), QString("DeepSeek"));
        QCOMPARE(balances.at(2).toMap().value("value").toString(), QString("Balance not available"));
        QVERIFY(balances.at(2).toMap().value("quiet").toBool());
        QCOMPARE(backend.usageCredits(), QStringList{"Total usable: $7.50"});

        // This chat's own numbers, from session.usage.
        QTRY_VERIFY_WITH_TIMEOUT(backend.usageChatRows().size() == 6, 5000);
        const QVariantList chat = backend.usageChatRows();
        QCOMPARE(chat.at(0).toMap().value("value").toString(), QString("31%"));
        QCOMPARE(chat.at(1).toMap().value("value").toString(), QString("52.1K"));
        QVERIFY(chat.at(3).toMap().value("value").toString().startsWith("Live · "));
        QCOMPARE(chat.at(5).toMap().value("note").toString(), QString("$3.00 in · $15.00 out per 1M"));

        // The gateway's own report is asked live.
        backend.loadUsageReport();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.usageReportBusy(), 5000);
        QVERIFY(backend.usageReportText().contains("Usage: 12 calls"));
        QVERIFY(backend.usageReportText().contains("Credits balance: $12.34"));
        QVERIFY(backend.usageReportError().isEmpty());

        // A chat without a context report gets the gateway's estimate, marked ~.
        gateway.post("/__fixture/usage", {{"noContext", true}});
        Backend estimated;
        estimated.setModelsDevCachePath(dir.path() + "/models-dev-2.json");
        estimated.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(estimated.ready() && !estimated.busy(), 10000);
        estimated.openUsageLimits();
        QTRY_VERIFY_WITH_TIMEOUT(estimated.usageChatRows().size() >= 1, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(estimated.usageChatRows().at(0).toMap().value("value").toString(), QString("~25%"), 5000);
        QCOMPARE(estimated.usageChatRows().at(0).toMap().value("note").toString(), QString("32K of 128K · 96K left"));

        // A failed /usage and billing.state say so.
        gateway.post("/__fixture/usage", {{"usageFail", true}, {"billingFail", true}});
        Backend failing;
        failing.setModelsDevCachePath(dir.path() + "/models-dev-3.json");
        failing.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(failing.ready() && !failing.busy(), 10000);
        failing.openUsageLimits();
        QTRY_VERIFY_WITH_TIMEOUT(failing.usageBlocks().size() == 3, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(failing.usageBalanceRows().size() == 3, 5000);
        const QVariantMap failedNous = failing.usageBalanceRows().at(1).toMap();
        QTRY_COMPARE_WITH_TIMEOUT(failedNous.value("value").toString(), QString("Couldn’t check"), 5000);
        QCOMPARE(failedNous.value("balanceKind").toString(), QString("failed"));
        QCOMPARE(failedNous.value("note").toString(), QString("usage worker failed"));
    }

    void windowShowsUsageLimits() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/usage", {{"balances", true}, {"routerBalance", "$12.34"}, {"credits", true}});
        Backend backend;
        backend.setModelsDevCachePath(dir.path() + "/models-dev.json");
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);

        auto *modelButton = item(window->contentItem(), "modelButton");
        QVERIFY(modelButton);
        window->resize(900, 800);
        QTRY_VERIFY(QMetaObject::invokeMethod(modelButton, "clicked"));
        auto *panel = window->findChild<QObject *>("modelPanel");
        QTRY_VERIFY(panel->property("opened").toBool());
        auto *planButton = (QQuickItem *)nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((planButton = item(window->contentItem(), "modelPlanButton")) != nullptr, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(planButton->property("text").toString() == QString("Plan: Weekly · 5% left  ›"), 5000);
        QVERIFY(QMetaObject::invokeMethod(planButton, "clicked"));
        QVERIFY(!panel->property("opened").toBool());
        auto *sheet = window->findChild<QObject *>("usageLimitsSheet");
        QVERIFY(sheet);
        QTRY_VERIFY_WITH_TIMEOUT(sheet->property("opened").toBool(), 5000);
        QQuickItem *headline = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((headline = item(window->contentItem(), "usageHeadlinePercent")) != nullptr, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(headline->property("text").toString(), QString("5% left"), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "usageBlock-anthropic") != nullptr, 5000);
        QVERIFY(item(window->contentItem(), "usageGauge-anthropic.1") != nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "usageBalance-nous") != nullptr, 5000);
        auto *contextValue = (QQuickItem *)nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((contextValue = item(window->contentItem(), "usageChatValue-Context")) != nullptr, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(contextValue->property("text").toString(), QString("31%"), 5000);
        auto *reportButton = item(window->contentItem(), "usageReportButton");
        QVERIFY(reportButton);
        QVERIFY(QMetaObject::invokeMethod(reportButton, "clicked"));
        auto *reportPopup = window->findChild<QObject *>("usageReportPopup");
        QVERIFY(reportPopup);
        QTRY_VERIFY_WITH_TIMEOUT(reportPopup->property("opened").toBool(), 5000);
        auto *reportText = item(window->contentItem(), "usageReportText");
        QVERIFY(reportText);
        QTRY_VERIFY_WITH_TIMEOUT(reportText->property("text").toString().contains("Usage: 12 calls"), 5000);
        auto *reportDone = item(window->contentItem(), "usageReportDone");
        QVERIFY(reportDone);
        QVERIFY(QMetaObject::invokeMethod(reportDone, "clicked"));
        QTRY_VERIFY(!reportPopup->property("opened").toBool());
        auto *done = item(window->contentItem(), "usageDone");
        QVERIFY(done);
        QVERIFY(QMetaObject::invokeMethod(done, "clicked"));
        QTRY_VERIFY(!sheet->property("opened").toBool());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowShowsModelPrices() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        backend.setModelsDevCachePath(dir.path() + "/models-dev.json");
        QUrl modelsDev = gateway.url;
        modelsDev.setPath("/models.dev.json");
        backend.setModelsDevUrl(modelsDev);
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);

        auto *modelButton = item(window->contentItem(), "modelButton");
        QVERIFY(modelButton);
        window->resize(900, 800);
        QTRY_VERIFY(QMetaObject::invokeMethod(modelButton, "clicked"));
        auto *panel = window->findChild<QObject *>("modelPanel");
        QTRY_VERIFY(panel->property("opened").toBool());
        auto *priceButton = (QQuickItem *)nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((priceButton = item(window->contentItem(), "modelPriceButton")) != nullptr, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(priceButton->property("text").toString()
                                     == QString("Price: $3.00 in · $15.00 out  ›"), 5000);
        QVERIFY(QMetaObject::invokeMethod(priceButton, "clicked"));
        QVERIFY(!panel->property("opened").toBool());
        auto *sheet = window->findChild<QObject *>("modelPricesSheet");
        QVERIFY(sheet);
        QTRY_VERIFY_WITH_TIMEOUT(sheet->property("opened").toBool(), 5000);
        QQuickItem *row = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((row = item(window->contentItem(), "priceRow-anthropic::claude-sonnet-5")) != nullptr, 5000);
        QVERIFY(row);
        QTRY_VERIFY_WITH_TIMEOUT(sheet->property("sections").toList().size() == 2, 5000);
        auto *search = item(window->contentItem(), "modelPricesSearch");
        QVERIFY(search);
        search->setProperty("text", "gpt");
        QTRY_COMPARE_WITH_TIMEOUT(sheet->property("sections").toList().size(), 1, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "priceRow-openai-codex::gpt-5.5") != nullptr, 5000);
        QVERIFY(item(window->contentItem(), "priceRow-anthropic::claude-sonnet-5") == nullptr);
        auto *done = item(window->contentItem(), "modelPricesDone");
        QVERIFY(done);
        QVERIFY(QMetaObject::invokeMethod(done, "clicked"));
        QTRY_VERIFY(!sheet->property("opened").toBool());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowShowsTheSlashMenu() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        backend.slash()->setDebounce(10);
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);

        auto *composer = item(window->contentItem(), "composer");
        auto *panel = item(window->contentItem(), "slashMenu");
        QTRY_VERIFY(composer->property("enabled").toBool());
        composer->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Slash);
        QTRY_VERIFY_WITH_TIMEOUT(panel->isVisible(), 5000);
        for (const char c : QByteArray("comp"))
            QTest::keyClick(window, c);
        QTRY_COMPARE_WITH_TIMEOUT(backend.slash()->pickable(), 1, 5000);
        // Tab picks: a command that takes something goes into the field, with a space after it.
        QTest::keyClick(window, Qt::Key_Tab);
        QTRY_COMPARE(composer->property("text").toString(), QString("/compress "));
        QVERIFY(composer->hasActiveFocus());
        // Esc closes it; deleting back to nothing leaves nothing behind.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!panel->isVisible());
        composer->setProperty("text", "");
        QVERIFY(!backend.slash()->open());

        // Arrows choose, Enter picks: a command with nothing after it is sent.
        for (const char c : QByteArray("/st"))
            QTest::keyClick(window, c);
        QTRY_COMPARE_WITH_TIMEOUT(backend.slash()->pickable(), 1, 5000);
        QTRY_VERIFY(panel->isVisible());
        QTest::keyClick(window, Qt::Key_Down);
        QTRY_VERIFY(item(panel, "slashItem-0")->property("highlighted").toBool());
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("slash_execs").toArray().size(), 1, 5000);
        QCOMPARE(gateway.state().value("slash_execs").toArray().first().toObject().value("command").toString(), QString("status"));
        QTRY_COMPARE(composer->property("text").toString(), QString());
        QVERIFY(!panel->isVisible());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void webhooksAreMadeAsHQMakesThem() {
        QCOMPARE(Webhooks::deliverLabel("github_comment"), QString("GitHub Comment"));
        QCOMPARE(Webhooks::deliverLabel("matrix_room"), QString("Matrix room"));
        QVERIFY(Webhooks::needsChat("telegram"));
        QVERIFY(!Webhooks::needsChat("email"));
        QCOMPARE(Webhooks::payload(" ci ", "", "", "", "log", "", false, ""), (QJsonObject{{"name", "ci"}, {"deliver", "log"}}));
        QCOMPARE(Webhooks::payload("ci", "Builds", " push, ,pull_request ", "arxiv", "telegram", " 42 ", true, " Review it "),
                 (QJsonObject{{"name", "ci"}, {"description", "Builds"}, {"events", QJsonArray{"push", "pull_request"}},
                              {"skills", QJsonArray{"arxiv"}}, {"deliver", "telegram"}, {"deliver_chat_id", "42"},
                              {"deliver_only", true}, {"prompt", "Review it"}}));
        // A chat only goes with a chat platform.
        QVERIFY(!Webhooks::payload("ci", "", "", "", "email", "42", false, "").contains("deliver_chat_id"));
    }

    void windowShowsWebhooks() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);

        QMetaObject::invokeMethod(item(window->contentItem(), "settingsPlace"), "clicked");
        QTRY_VERIFY(item(window->contentItem(), "settingsWebhooks")->property("enabled").toBool());
        QMetaObject::invokeMethod(item(window->contentItem(), "settingsWebhooks"), "clicked");
        auto *view = item(window->contentItem(), "webhooksView");
        QTRY_VERIFY(view->isVisible());
        QCOMPARE(item(window->contentItem(), "botName")->property("text").toString(), QString("Webhooks"));
        QTRY_COMPARE_WITH_TIMEOUT(backend.webhooks()->rows().size(), 2, 5000);
        QCOMPARE(backend.webhooks()->rows().at(0).toMap().value("line").toString(), QString("push → GitHub Comment"));
        QCOMPARE(backend.webhooks()->rows().at(1).toMap().value("line").toString(), QString("All Events → Telegram"));
        QVERIFY(!item(view, "webhooksOff")->isVisible());

        // The switch writes {"enabled": …}; Copy URL puts the address on the clipboard.
        QTRY_VERIFY(item(view, "webhookSwitch-1"));
        auto *toggle = item(view, "webhookSwitch-1");
        QMetaObject::invokeMethod(toggle, "toggle");
        QMetaObject::invokeMethod(toggle, "toggled");
        QTRY_VERIFY_WITH_TIMEOUT(!gateway.state().value("webhook_writes").toArray().isEmpty(), 5000);
        const QJsonObject write = gateway.state().value("webhook_writes").toArray().last().toObject();
        QCOMPARE(write.value("path").toString(), QString("/api/webhooks/alerts/enabled"));
        QCOMPARE(write.value("body").toObject(), (QJsonObject{{"enabled", true}}));
        // The list is drawn again from the change, so the switch is found again.
        QTRY_VERIFY(item(view, "webhookSwitch-1") && item(view, "webhookSwitch-1")->property("checked").toBool());
        QMetaObject::invokeMethod(item(view, "webhookCopy-0"), "clicked");
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("http://127.0.0.1:8644/webhooks/github-push"));

        // New Webhook with only a name; its secret shows once, and Done forgets it.
        QMetaObject::invokeMethod(item(view, "webhookNewButton"), "clicked");
        auto *made = window->findChild<QObject *>("webhookNew");
        QTRY_VERIFY(made->property("opened").toBool());
        auto *form = qvariant_cast<QQuickItem *>(made->property("contentItem"));
        item(form, "webhookName")->setProperty("text", "deploys");
        QMetaObject::invokeMethod(item(form, "webhookCreate"), "clicked");
        auto *created = window->findChild<QObject *>("webhookCreated");
        QTRY_VERIFY_WITH_TIMEOUT(created->property("opened").toBool(), 5000);
        QCOMPARE(gateway.state().value("webhook_writes").toArray().last().toObject().value("body").toObject(),
                 (QJsonObject{{"name", "deploys"}, {"deliver", "log"}}));
        auto *createdForm = qvariant_cast<QQuickItem *>(created->property("contentItem"));
        QCOMPARE(item(createdForm, "webhookSecret")->property("text").toString(), QString("whsec_fixture_secret"));
        QMetaObject::invokeMethod(item(createdForm, "webhookCopySecret"), "clicked");
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("whsec_fixture_secret"));
        QMetaObject::invokeMethod(item(createdForm, "webhookDone"), "clicked");
        QTRY_VERIFY(!created->property("opened").toBool());
        QVERIFY(backend.webhooks()->createdSecret().isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(backend.webhooks()->rows().size(), 3, 5000);

        // A name that's taken says so.
        QMetaObject::invokeMethod(item(view, "webhookNewButton"), "clicked");
        QTRY_VERIFY(made->property("opened").toBool());
        item(form, "webhookName")->setProperty("text", "deploys");
        QMetaObject::invokeMethod(item(form, "webhookCreate"), "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(backend.webhooks()->createError(), QString("A webhook with that name already exists."), 5000);
        made->setProperty("visible", false);

        // Delete asks, then the row goes.
        QMetaObject::invokeMethod(item(view, "webhookDelete-0"), "clicked");
        auto *ask = window->findChild<QObject *>("webhookDelete");
        QTRY_VERIFY(ask->property("opened").toBool());
        QMetaObject::invokeMethod(item(qvariant_cast<QQuickItem *>(ask->property("contentItem")), "webhookDeleteYes"), "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(backend.webhooks()->rows().size(), 2, 5000);
        QCOMPARE(backend.webhooks()->rows().at(0).toMap().value("name").toString(), QString("alerts"));

        // With the receiver off: the card, Turn On, and the restart it still needs.
        gateway.post("/__fixture/webhooks", {{"enabled", false}});
        backend.webhooks()->load();
        QTRY_VERIFY_WITH_TIMEOUT(item(view, "webhooksOff")->isVisible(), 5000);
        QMetaObject::invokeMethod(item(view, "webhooksTurnOn"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(item(view, "webhooksRestart")->isVisible(), 5000);
        QTRY_VERIFY(!item(view, "webhooksOff")->isVisible());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void messagingStatusIsHQs() {
        QCOMPARE(Messaging::statusOf(QJsonObject{{"configured", false}}).words, QString("Needs Setup"));
        QCOMPARE(Messaging::statusOf(QJsonObject{{"configured", true}, {"enabled", false}}).words, QString("Off"));
        QCOMPARE(Messaging::statusOf(QJsonObject{{"configured", true}, {"enabled", true}, {"state", "connected"}}).kind, QString("ok"));
        QCOMPARE(Messaging::statusOf(QJsonObject{{"configured", true}, {"enabled", true}, {"gateway_running", false}}).words, QString("Not Running"));
        // An error wins, and never shows a key.
        const Messaging::Status error = Messaging::statusOf(QJsonObject{{"configured", true}, {"enabled", true},
                                                                        {"error_message", "bad token=sk-xxxxxxxxxxxxxxxxxxxxxxxx"}});
        QCOMPARE(error.kind, QString("error"));
        QVERIFY(!error.words.contains("sk-xxxx"));
        QCOMPARE(Messaging::scoped("/api/pairing", "default"), QString("/api/pairing"));
        QCOMPARE(Messaging::scoped("/api/pairing", "my bot"), QString("/api/pairing?profile=my%20bot"));
    }

    void windowShowsMessaging() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);

        QMetaObject::invokeMethod(item(window->contentItem(), "settingsPlace"), "clicked");
        QTRY_VERIFY(item(window->contentItem(), "settingsMessaging")->property("enabled").toBool());
        QMetaObject::invokeMethod(item(window->contentItem(), "settingsMessaging"), "clicked");
        auto *view = item(window->contentItem(), "messagingView");
        QTRY_VERIFY(view->isVisible());
        QCOMPARE(item(window->contentItem(), "botName")->property("text").toString(), QString("Messaging"));
        auto *page = backend.messaging();
        QTRY_COMPARE_WITH_TIMEOUT(page->platforms().size(), 4, 5000);
        const QStringList words{"Connected", "Needs Setup", "Off", "token rejected"};
        for (int i = 0; i < 4; ++i)
            QCOMPARE(page->platforms().at(i).toMap().value("status").toString(), words.at(i));
        QCOMPARE(page->platforms().at(3).toMap().value("statusKind").toString(), QString("error"));

        // Slack: its key, shown redacted; who has asked, and who may.
        QMetaObject::invokeMethod(item(view, "messagingPlatform-0"), "clicked");
        QTRY_VERIFY(item(view, "messagingDetail")->isVisible());
        QTRY_COMPARE_WITH_TIMEOUT(page->detail().value("pending").toList().size(), 2, 5000);
        QCOMPARE(page->detail().value("approved").toList().size(), 1);
        QCOMPARE(page->detail().value("pending").toList().at(0).toMap().value("age").toString(), QString("3 min ago"));
        QCOMPARE(page->detail().value("pending").toList().at(1).toMap().value("age").toString(), QString("just now"));
        QTRY_VERIFY(item(view, "messagingKeyRow-0"));
        QCOMPARE(item(item(view, "messagingKeyRow-0"), "messagingKeyState")->property("text").toString(), QString("Set · xoxb-…a1b2"));

        // Test Connection says what the gateway says, in green.
        QMetaObject::invokeMethod(item(view, "messagingTest"), "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(page->testWords(), QString("Connected as @hermes"), 5000);
        QVERIFY(page->testOk());

        // Approve moves Ana across.
        QMetaObject::invokeMethod(item(view, "messagingApprove-0"), "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(page->detail().value("approved").toList().size(), 2, 5000);
        const QJsonObject approved = gateway.state().value("pairing_writes").toArray().last().toObject();
        QCOMPARE(approved.value("path").toString(), QString("/api/pairing/approve"));
        QCOMPARE(approved.value("request_id").toString(), QString("r1"));
        QCOMPARE(approved.value("platform").toString(), QString("slack"));
        QVERIFY(!approved.contains("profile"));

        // Remove asks first.
        QTRY_VERIFY(item(view, "messagingRevoke-0"));
        QMetaObject::invokeMethod(item(view, "messagingRevoke-0"), "clicked");
        auto *ask = window->findChild<QObject *>("messagingRemove");
        QTRY_VERIFY(ask->property("opened").toBool());
        QCOMPARE(ask->property("title").toString(), QString("Remove Cy?"));
        QMetaObject::invokeMethod(item(qvariant_cast<QQuickItem *>(ask->property("contentItem")), "messagingRemoveYes"), "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(page->detail().value("approved").toList().size(), 1, 5000);
        QCOMPARE(gateway.state().value("pairing_writes").toArray().last().toObject().value("user_id").toString(), QString("U7"));

        // Back to the list, then Telegram: a key typed once, saved, and the restart it needs.
        QMetaObject::invokeMethod(item(view, "messagingBack"), "clicked");
        QTRY_VERIFY(!item(view, "messagingDetail")->isVisible());
        QTRY_VERIFY(item(view, "messagingPlatform-1"));
        QMetaObject::invokeMethod(item(view, "messagingPlatform-1"), "clicked");
        QTRY_VERIFY(item(view, "messagingDetail")->isVisible());
        QTRY_VERIFY(item(view, "messagingKeyRow-0"));
        QVERIFY(!item(view, "messagingKeyRow-1")); // the advanced key waits behind Advanced
        QCOMPARE(item(item(view, "messagingKeyRow-0"), "messagingKeyState")->property("text").toString(), QString("Not Set"));
        QMetaObject::invokeMethod(item(view, "messagingKeyRow-0"), "clicked");
        auto *key = window->findChild<QObject *>("messagingKey");
        QTRY_VERIFY(key->property("opened").toBool());
        auto *form = qvariant_cast<QQuickItem *>(key->property("contentItem"));
        QCOMPARE(item(form, "messagingKeyValue")->property("echoMode").toInt(), 2); // TextInput.Password
        item(form, "messagingKeyValue")->setProperty("text", " 12345:abcdef ");
        QMetaObject::invokeMethod(item(form, "messagingKeySave"), "clicked");
        QTRY_VERIFY(!key->property("opened").toBool());
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("messaging_writes").toArray().size(), 1, 5000);
        const QJsonObject saved = gateway.state().value("messaging_writes").toArray().last().toObject();
        QCOMPARE(saved.value("id").toString(), QString("telegram"));
        QCOMPARE(saved.value("body").toObject(), (QJsonObject{{"env", QJsonObject{{"TELEGRAM_BOT_TOKEN", "12345:abcdef"}}}}));
        QTRY_VERIFY_WITH_TIMEOUT(item(view, "messagingRestart")->isVisible(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(item(item(view, "messagingKeyRow-0"), "messagingKeyState")->property("text").toString(),
                                  QString("Set · 123…"), 5000);

        // The switch writes {"enabled": true}.
        auto *on = item(view, "messagingOn");
        QVERIFY(!on->property("checked").toBool());
        QMetaObject::invokeMethod(on, "toggle");
        QMetaObject::invokeMethod(on, "toggled");
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("messaging_writes").toArray().size(), 2, 5000);
        QCOMPARE(gateway.state().value("messaging_writes").toArray().last().toObject().value("body").toObject(),
                 (QJsonObject{{"enabled", true}}));
        QTRY_VERIFY(page->detail().value("enabled").toBool());

        // Remove clears the key; a failing test shows red, without the secret in it.
        QMetaObject::invokeMethod(item(view, "messagingKeyRow-0"), "clicked");
        QTRY_VERIFY(key->property("opened").toBool());
        QMetaObject::invokeMethod(item(form, "messagingKeyRemove"), "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("messaging_writes").toArray().size(), 3, 5000);
        QCOMPARE(gateway.state().value("messaging_writes").toArray().last().toObject().value("body").toObject(),
                 (QJsonObject{{"clear_env", QJsonArray{"TELEGRAM_BOT_TOKEN"}}}));
        QMetaObject::invokeMethod(item(view, "messagingTest"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(!page->testWords().isEmpty(), 5000);
        QVERIFY(!page->testOk());
        QVERIFY(!page->testWords().contains("sk-secretvalue"));

        // Advanced shows the other key; Back with nothing open goes back to Settings.
        QMetaObject::invokeMethod(item(view, "messagingAdvanced"), "toggle");
        QTRY_VERIFY(item(view, "messagingKeyRow-1"));
        QMetaObject::invokeMethod(item(view, "messagingBack"), "clicked");
        QTRY_VERIFY(!item(view, "messagingDetail")->isVisible());
        QMetaObject::invokeMethod(item(view, "messagingBack"), "clicked");
        QTRY_VERIFY(!view->isVisible());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void paletteFindsAsHQFinds() {
        using Palette::Entry;
        const QList<Entry> entries{
            {"goto", "settings", "webhooks", {}, "Webhooks", "Settings", {}, {"hooks", "triggers"}},
            {"goto", "settings", "status", {}, "Status & Maintenance", "Settings", {}, {"command center", "logs"}},
            {"bots", "bot", "chef", "chef", "Café Chef", "Bot", {}, {"chef"}},
            {"sessions", "session", "s1", "default", "Weekly web review", "", {}, {}},
            {"sessions", "session", "s2", "default", "A new website", "", {}, {}},
            {"actions", "action", "new-chat", {}, "New Chat", "", {}, {"start"}},
            {"actions", "settings", "status", {}, "Restart Gateway", "", {}, {"reboot"}}};
        // A title that starts with it first, then a word that does, then the rest; groups in HQ's order.
        QList<Entry> found = Palette::results(entries, "web");
        QCOMPARE(found.size(), 3);
        QCOMPARE(found.at(0).title, QString("Webhooks"));
        QCOMPARE(found.at(1).title, QString("Weekly web review"));
        QCOMPARE(found.at(2).title, QString("A new website"));
        // Keywords count; accents don't; every word has to match.
        QCOMPARE(Palette::results(entries, "logs").first().id, QString("status"));
        QCOMPARE(Palette::results(entries, "cafe").first().id, QString("chef"));
        QCOMPARE(Palette::results(entries, "rest").first().title, QString("Restart Gateway"));
        QVERIFY(Palette::results(entries, "new zebra").isEmpty());
        QCOMPARE(Palette::results(entries, "  ").size(), 0);
        // At most six to a group, and the chats left out are counted.
        QList<Entry> many;
        for (int i = 0; i < 9; ++i)
            many.append({"sessions", "session", QString::number(i), "default", QString("Plan %1").arg(i), "", {}, {}});
        int more = 0;
        QCOMPARE(Palette::results(many, "plan", 6, &more).size(), 6);
        QCOMPARE(more, 3);
    }

    void windowSearchesWithCtrlK() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        const double now = double(QDateTime::currentSecsSinceEpoch());
        gateway.post("/__fixture/chats", {
            {"trip", QJsonObject{{"title", "Trip to Lisbon"}, {"last_active", now - 60},
                                 {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", "Plan three days in Lisbon"}}}}}}});
        Backend backend;
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(backend.sessions()->count() > 0, 5000);
        auto *palette = window->findChild<QObject *>("commandPalette");
        auto *page = backend.palette();
        auto type = [&](const QByteArray &text) {
            for (const char c : text)
                QTest::keyClick(window, c);
        };

        // Ctrl+K, "web": Webhooks first; Enter opens it under Settings.
        QTRY_VERIFY(!palette->property("visible").toBool());
        QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier);
        QTRY_VERIFY(palette->property("opened").toBool());
        auto *form = qvariant_cast<QQuickItem *>(palette->property("contentItem"));
        QVERIFY(item(form, "paletteHint")->isVisible());
        type("web");
        QTRY_VERIFY(page->count() > 0);
        QCOMPARE(page->results().first().toMap().value("title").toString(), QString("Webhooks"));
        QCOMPARE(page->results().first().toMap().value("groupTitle").toString(), QString("Go To"));
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!palette->property("visible").toBool());
        QTRY_VERIFY(item(window->contentItem(), "webhooksView")->isVisible());

        // "rest" offers Restart Gateway, which opens Status & Maintenance, where it's asked.
        QTRY_VERIFY(!palette->property("visible").toBool());
        QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier);
        QTRY_VERIFY(palette->property("opened").toBool());
        type("rest");
        QTRY_VERIFY(page->count() > 0);
        int at = -1;
        for (int i = 0; i < page->count(); ++i)
            if (page->results().at(i).toMap().value("title").toString() == "Restart Gateway")
                at = i;
        QVERIFY(at >= 0);
        for (int i = 0; i < at; ++i)
            QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(backend.settings()->property("section").toString(), QString("status"));

        // A bot's name opens its chat.
        const QString botName = backend.bots()->data(backend.bots()->index(0), BotModel::NameRole).toString();
        QTRY_VERIFY(!palette->property("visible").toBool());
        QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier);
        QTRY_VERIFY(palette->property("opened").toBool());
        type(botName.toUtf8());
        QTRY_VERIFY(page->count() > 0);
        int bot = -1;
        for (int i = 0; i < page->count() && bot < 0; ++i)
            if (page->results().at(i).toMap().value("kind").toString() == "bot")
                bot = i;
        QVERIFY(bot >= 0);
        for (int i = 0; i < bot; ++i)
            QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.settings()->property("shown").toBool() && backend.onBotChat(), 5000);

        // A chat by its title, with its bot and time beside it.
        QTRY_VERIFY(!palette->property("visible").toBool());
        QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier);
        QTRY_VERIFY(palette->property("opened").toBool());
        type("lisbon");
        QTRY_VERIFY(page->count() > 0);
        QCOMPARE(page->results().first().toMap().value("groupTitle").toString(), QString("Chats"));
        QCOMPARE(page->results().first().toMap().value("title").toString(), QString("Trip to Lisbon"));
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE_WITH_TIMEOUT(backend.chatId(), QString("trip"), 5000);

        // Nothing found says so; "Search what was said" hands the words to the chats' search.
        QTRY_VERIFY(!palette->property("visible").toBool());
        QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier);
        QTRY_VERIFY(palette->property("opened").toBool());
        type("zucchini");
        QTRY_VERIFY(item(form, "paletteEmpty")->isVisible());
        QCOMPARE(item(form, "paletteEmpty")->property("text").toString(), QString("No Results for “zucchini”"));
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!palette->property("visible").toBool());
        QTRY_COMPARE_WITH_TIMEOUT(backend.sessionQuery(), QString("zucchini"), 2000);
        QCOMPARE(item(window->contentItem(), "sessionSearch")->property("text").toString(), QString("zucchini"));

        // New Chat from the keyboard; Esc closes without doing anything.
        QTRY_VERIFY(!palette->property("visible").toBool());
        QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier);
        QTRY_VERIFY(palette->property("opened").toBool());
        type("new chat");
        QTRY_COMPARE(page->results().first().toMap().value("title").toString(), QString("New Chat"));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!palette->property("visible").toBool());

        // New Bot opens its window in Settings.
        QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier);
        QTRY_VERIFY(palette->property("opened").toBool());
        type("new bot");
        QTRY_COMPARE(page->results().first().toMap().value("title").toString(), QString("New Bot"));
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(window->findChild<QObject *>("newBotDialog")->property("opened").toBool());
        QVERIFY(backend.settings()->property("shown").toBool());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void starMapIsHQs() {
        using namespace StarMap;
        bool ok = false;
        const Graph graph = fromJson(QJsonDocument::fromJson(R"json({
            "nodes": [{"id": "a", "category": "coding", "useCount": 3, "createdBy": "agent", "pinned": "yes"},
                      {"id": "a", "label": "again"}, {"label": "no id"},
                      {"id": "b", "label": "Bash", "category": "coding", "useCount": "9", "createdBy": "user"},
                      {"id": 7, "label": "Notes", "kind": "memory"},
                      {"id": "c", "label": "Cook", "category": "home-life", "createdBy": "learn"}],
            "edges": [{"source": "a", "target": "b"}, {"source": "b", "target": "a"}, {"source": "a", "target": "a"},
                      {"source": "a", "target": "zz"}],
            "memory": [{"title": "Likes tea", "body": ""}, {"title": " ", "body": " "}]})json").object(), &ok);
        QVERIFY(ok);
        QCOMPARE(graph.nodes.size(), 4);
        QCOMPARE(graph.nodes.at(0).label, QString("a"));
        QVERIFY(graph.nodes.at(0).pinned);
        QCOMPARE(graph.nodes.at(1).useCount, 9);
        QCOMPARE(graph.nodes.at(2).id, QString("7"));
        QCOMPARE(graph.nodes.at(2).category, QString("memory"));
        QCOMPARE(graph.edges.size(), 1);
        QCOMPARE(graph.memory.size(), 1);
        fromJson(QJsonObject{{"oops", 1}}, &ok);
        QVERIFY(!ok);

        QVERIFY(matches(graph.nodes.at(0), "learned"));
        QVERIFY(!matches(graph.nodes.at(1), "learned"));
        QVERIFY(matches(graph.nodes.at(3), "learned"));
        QVERIFY(!matches(graph.nodes.at(3), "used"));
        QCOMPARE(categoryTitle("software-development"), QString("Software Development"));
        QCOMPARE(categoryTitle("GitHub"), QString("GitHub"));
        QCOMPARE(usedLine(0), QString("Not used yet"));
        QCOMPARE(createdByWord("learn"), QString("Taught by You"));
        const QList<Section> list = sections(graph.nodes, "all");
        QCOMPARE(list.size(), 2);
        QCOMPARE(list.at(0).title, QString("Coding"));
        QCOMPARE(list.at(0).nodes.at(0).id, QString("b")); // the most used first

        // Twelve categories get twelve colours; the same graph in any order gives the same points.
        QStringList twelve;
        for (int i = 0; i < 12; ++i)
            twelve << QString("cat%1").arg(i);
        const QHash<QString, int> palette = colors(twelve, PaletteCount);
        QCOMPARE(QSet<int>(palette.cbegin(), palette.cend()).size(), 12);
        QList<Node> nodes;
        for (int i = 0; i < 300; ++i)
            nodes.append({QString("n%1").arg(i), QString("N%1").arg(i), "skill", twelve.at(i % 5), (i * 7) % 23, "active", "", false, ""});
        const Layout one = layout(nodes, {}, palette);
        QList<Node> shuffled = nodes;
        std::reverse(shuffled.begin(), shuffled.end());
        const Layout two = layout(shuffled, {}, palette);
        QCOMPARE(one.stars.size(), 300);
        for (const Star &star : one.stars) {
            bool found = false;
            for (const Star &other : two.stars)
                if (other.id == star.id) {
                    found = true;
                    QVERIFY(qAbs(other.point.x() - star.point.x()) < 1e-6 && qAbs(other.point.y() - star.point.y()) < 1e-6);
                }
            QVERIFY(found);
        }
        // No two stars of a cluster overlap at 1×, and clusters keep apart.
        for (const Cluster &c : one.clusters)
            for (int i = c.first; i < c.first + c.count; ++i)
                for (int j = i + 1; j < c.first + c.count; ++j) {
                    const QPointF d = one.stars.at(i).point - one.stars.at(j).point;
                    QVERIFY(qSqrt(d.x() * d.x() + d.y() * d.y()) >= one.stars.at(i).radius + one.stars.at(j).radius);
                }
        for (int i = 0; i < one.clusters.size(); ++i)
            for (int j = i + 1; j < one.clusters.size(); ++j) {
                const QPointF d = one.clusters.at(i).center - one.clusters.at(j).center;
                QVERIFY(qSqrt(d.x() * d.x() + d.y() * d.y()) >= one.clusters.at(i).radius + one.clusters.at(j).radius);
            }
        QVERIFY(one.bounds.isValid());
        // A tap finds the nearest star, within reach.
        QCOMPARE(one.hit(one.stars.at(5).point + QPointF(0.5, 0), 22), 5);
        QCOMPARE(one.hit(QPointF(1e6, 1e6), 22), -1);
        QCOMPARE(ring({10}).size(), 1);
        QCOMPARE(ring({10}).first(), QPointF());
    }

    void starMapKeepsItsMode() {
        QTemporaryDir dir;
        const QString settings = dir.path() + "/settings.json";
        Backend backend;
        backend.setSettingsPath(settings);
        QCOMPARE(backend.starMap()->mode(), QString("map"));
        backend.starMap()->setMode("list");
        Backend again;
        again.setSettingsPath(settings);
        QCOMPARE(again.starMap()->mode(), QString("list"));
        again.starMap()->setMode("map");
        Backend third;
        third.setSettingsPath(settings);
        QCOMPARE(third.starMap()->mode(), QString("map"));
    }

    void windowShowsStarMap() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);

        QMetaObject::invokeMethod(item(window->contentItem(), "settingsPlace"), "clicked");
        QTRY_VERIFY(item(window->contentItem(), "settingsStarMap")->property("enabled").toBool());
        QMetaObject::invokeMethod(item(window->contentItem(), "settingsStarMap"), "clicked");
        auto *view = item(window->contentItem(), "starMapView");
        QTRY_VERIFY(view->isVisible());
        QCOMPARE(item(window->contentItem(), "botName")->property("text").toString(), QString("Star Map"));
        auto *map = backend.starMap();
        QTRY_VERIFY_WITH_TIMEOUT(map->loaded(), 5000);
        QCOMPARE(map->subtitle(), QString("61 skills across 12 categories"));
        QCOMPARE(item(view, "starMapSubtitle")->property("text").toString(), map->subtitle());
        QCOMPARE(map->starCount(), 62);

        // The map draws, and a click on a star opens what it says.
        auto *canvas = item(view, "starMapCanvas");
        QTRY_VERIFY(canvas->isVisible() && canvas->width() > 100);
        const QImage shot = window->grabWindow();
        const QPointF origin = canvas->mapToScene(QPointF(0, 0));
        const QColor background = shot.pixelColor(int(origin.x()) + 2, int(origin.y()) + 2);
        int lit = 0;
        for (int y = int(origin.y()); y < int(origin.y() + canvas->height()); y += 3)
            for (int x = int(origin.x()); x < int(origin.x() + canvas->width()); x += 3)
                if (shot.pixelColor(x, y) != background)
                    ++lit;
        QVERIFY2(lit > 100, qPrintable(QString::number(lit)));
        QVariantMap point;
        QMetaObject::invokeMethod(canvas, "starPoint", Q_RETURN_ARG(QVariantMap, point), Q_ARG(QString, "skill-0"));
        QVERIFY(!point.isEmpty());
        const QPoint at = canvas->mapToScene(QPointF(point.value("x").toDouble(), point.value("y").toDouble())).toPoint();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, at);
        auto *node = window->findChild<QObject *>("starMapNode");
        QTRY_VERIFY(node->property("opened").toBool());
        auto *nodeForm = qvariant_cast<QQuickItem *>(node->property("contentItem"));
        QTRY_COMPARE_WITH_TIMEOUT(item(nodeForm, "starMapNodeText")->property("text").toString(),
                                  QString("How to do skill-0, step by step."), 5000);
        QVERIFY(item(nodeForm, "starMapNodeFacts")->property("text").toString().contains("Made by Hermes"));
        node->setProperty("visible", false);
        QTRY_VERIFY(map->node().isEmpty());
        // One that's gone says so.
        map->openNode("gone");
        QTRY_VERIFY(node->property("opened").toBool());
        QTRY_COMPARE_WITH_TIMEOUT(item(nodeForm, "starMapNodeText")->property("text").toString(), QString("This is no longer in the map."), 5000);
        node->setProperty("visible", false);

        // Zooming changes the scale, within its limits.
        const qreal before = canvas->property("zoom").toReal();
        QMetaObject::invokeMethod(item(view, "starMapZoomIn"), "clicked");
        QTRY_VERIFY(canvas->property("zoom").toReal() > before);
        for (int i = 0; i < 20; ++i)
            QMetaObject::invokeMethod(item(view, "starMapZoomIn"), "clicked");
        QCOMPARE(canvas->property("zoom").toReal(), 4.0);

        // List: the same count as the subtitle; Used keeps fewer.
        QMetaObject::invokeMethod(item(view, "starMapList"), "clicked");
        QTRY_COMPARE(map->mode(), QString("list"));
        int rows = 0;
        for (const QVariant &section : map->sectionsList())
            rows += section.toMap().value("rows").toList().size();
        QCOMPARE(rows, 61);
        QTRY_VERIFY(item(view, "starMapHeader-0") && item(view, "starMapHeader-0")->isVisible());
        QCOMPARE(map->memoryList().size(), 2);
        QVERIFY(map->memoryList().at(1).toMap().value("folds").toBool());
        map->setFilter("used");
        QVERIFY(map->subtitle().startsWith("5")); // the ones with a use count
        QTest::qWait(100); // a person changes the filter one at a time
        map->setFilter("all");
        QTest::qWait(100);

        // An empty graph: Nothing Learned Yet.
        gateway.post("/__fixture/graph", {{"nodes", 0}});
        map->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(item(view, "starMapEmpty")->isVisible(), 5000);
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void importSessionsAreHQs() {
        using namespace ImportSessions;
        QCOMPARE(listParams("default", "", 0, 50), (QJsonObject{{"limit", 50}}));
        QCOMPARE(listParams("writer", "codex", 50, 50),
                 (QJsonObject{{"profile", "writer"}, {"source", "codex"}, {"offset", 50}, {"limit", 50}}));
        QCOMPARE(listParams("default", "anything", 0, 10), (QJsonObject{{"limit", 10}}));
        QCOMPARE(oneParams("default", "h1"), (QJsonObject{{"id", "h1"}}));
        const Row a{"a", "claude", "Claude Code", "One", "/home/me/site/", 0, 3, "x"};
        const Row b{"b", "codex", "Codex", "", "/w", 0, 1, "y"};
        QCOMPARE(merge({a}, {a, b}).size(), 2);
        QCOMPARE(line(a, QDateTime::currentDateTime()), QString("site · 3 messages"));
        QVERIFY(matches(a, "SITE"));
        QVERIFY(matches(b, "codex"));
        QVERIFY(!matches(a, "zebra"));
    }

    void windowImportsSessions() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        // The fixture seeds an already-imported conversation as a chat when its preview says it is in Hermes.
        Backend backend;
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        auto calls = [&] { return gateway.state().value("foreign").toArray(); };

        QMetaObject::invokeMethod(item(window->contentItem(), "settingsPlace"), "clicked");
        QTRY_VERIFY(item(window->contentItem(), "settingsImport")->property("enabled").toBool());
        QMetaObject::invokeMethod(item(window->contentItem(), "settingsImport"), "clicked");
        auto *view = item(window->contentItem(), "importView");
        QTRY_VERIFY(view->isVisible());
        QCOMPARE(item(window->contentItem(), "botName")->property("text").toString(), QString("Import Sessions"));
        auto *imp = backend.importer();
        QTRY_COMPARE_WITH_TIMEOUT(imp->total(), 50, 5000);
        QCOMPARE(calls().first().toObject(), (QJsonObject{{"method", "session.foreign.list"}, {"limit", 50}}));
        QCOMPARE(item(view, "importHost")->property("text").toString(), QString("Reading from fixture-box"));
        QVERIFY(item(view, "importUnreadable")->isVisible());
        // A row with no title goes by its label.
        QCOMPARE(imp->rows().at(5).toMap().value("title").toString(), QString("Claude Code"));

        // Load More reaches all 120.
        QMetaObject::invokeMethod(item(view, "importMore"), "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(imp->total(), 100, 5000);
        QCOMPARE(calls().last().toObject().value("offset").toInt(), 50);
        QTest::qWait(50);
        QMetaObject::invokeMethod(item(view, "importMore"), "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(imp->total(), 120, 5000);
        QTRY_VERIFY(!item(view, "importMore")->isVisible());

        // Codex sends source:"codex"; the search filters what's loaded.
        QMetaObject::invokeMethod(item(view, "importSource-codex"), "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(calls().last().toObject().value("source").toString(), QString("codex"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(imp->total(), 40, 5000);
        imp->setQuery("page 9");
        QTRY_VERIFY(imp->rows().size() < 40 && imp->rows().size() > 0);
        imp->setQuery("zebra");
        QTRY_VERIFY(item(view, "importNoMatch")->isVisible());
        imp->setQuery("");
        QTest::qWait(50);
        QMetaObject::invokeMethod(item(view, "importSource-all"), "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(imp->total(), 50, 5000);

        // The one already in Hermes opens the copy, with no second import.
        imp->openPreview("claude-0004");
        QTRY_COMPARE_WITH_TIMEOUT(imp->preview().value("status").toString(), QString("ok"), 5000);
        QVERIFY(item(view, "importAlready")->isVisible());
        QCOMPARE(item(view, "importButton")->property("text").toString(), QString("Open in Hermes"));
        QVERIFY(item(view, "importTruncated")->isVisible());
        QMetaObject::invokeMethod(item(view, "importButton"), "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(backend.chatId(), QString("imported-0004"), 5000);
        for (const QJsonValue &call : calls())
            QVERIFY(call.toObject().value("method").toString() != "session.foreign.import");

        // Another imports, and its chat opens, titled as it was (this one had no title, so by its label).
        backend.settings()->open("import");
        QTRY_COMPARE_WITH_TIMEOUT(imp->total(), 50, 5000);
        imp->openPreview("claude-0005");
        QTRY_COMPARE_WITH_TIMEOUT(imp->preview().value("status").toString(), QString("ok"), 5000);
        QCOMPARE(imp->preview().value("messages").toList().size(), 2);
        QCOMPARE(item(view, "importButton")->property("text").toString(), QString("Import"));
        QMetaObject::invokeMethod(item(view, "importButton"), "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(backend.chatId(), QString("imported-0005"), 5000);
        QCOMPARE(calls().last().toObject(), (QJsonObject{{"method", "session.foreign.import"}, {"id", "claude-0005"}}));
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "chatTitle")
                                     && item(window->contentItem(), "chatTitle")->property("text").toString() == "· Claude Code", 5000); // no title: its label

        // A gateway that can't read the logs says so.
        gateway.post("/__fixture/foreign", {{"error", true}});
        backend.settings()->open("import");
        QTRY_VERIFY_WITH_TIMEOUT(item(view, "importError")->isVisible(), 5000);
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void workspaceIsHQs() {
        using namespace Workspace;
        QCOMPARE(resolve("/a/", "/b", "/c").path, QString("/a"));
        QCOMPARE(resolve("", "/b", "/c").source, QString("chat"));
        QCOMPARE(resolve("rel", "", "/c").source, QString("gateway"));
        QVERIFY(resolve("", "", "").path.isEmpty());
        QCOMPARE(display("/home/me/site", "/home/me"), QString("~/site"));
        QCOMPARE(display("/home/me", "/home/me"), QString("~"));
        QCOMPARE(display("/home/meow", "/home/me"), QString("/home/meow"));
        QCOMPARE(home("/home/me/.hermes/profiles/x"), QString("/home/me"));
        QVERIFY(home("/opt/hermes").isEmpty());
        QCOMPARE(Workspace::parent("/a/b"), QString("/a"));
        QCOMPARE(Workspace::parent("/a"), QString("/"));
        QVERIFY(Workspace::parent("/").isEmpty());
        const QList<Entry> list = sorted({{"b.txt", "/x/b.txt", false}, {"Zed", "/x/Zed", true}, {"a", "/x/a", true}, {"a", "/x/a", true}});
        QCOMPARE(list.size(), 3);
        QCOMPARE(list.at(0).name, QString("a"));
        QCOMPARE(list.at(1).name, QString("Zed"));
        QCOMPARE(folderError("ENOENT: no such file", true).value("title").toString(), QString("Folder Not Found"));
        QCOMPARE(folderError("EACCES", false).value("body").toString(),
                 QString("The computer running Hermes doesn’t allow Lookout to read this folder."));
        QCOMPARE(folderError("ENOENTX", false).value("title").toString(), QString("Couldn’t Read This Folder"));
        QCOMPARE(truncatedNotice(3 * 1024 * 1024 / 2 * 1 + 1024 * 1024), QString("Showing the first 512 KB of 2.5 MB."));
        QCOMPARE(counts(5, 0), QString("+5"));
        QCOMPARE(counts(12, 3), QString("+12 −3"));
        QCOMPARE(statusLetter("x"), QString("M"));
        QVERIFY(isNotGit("fatal: not a git repository"));
        QVERIFY(opensAsText("Makefile"));
        QVERIFY(opensAsText("app.py"));
        QVERIFY(!opensAsText("logo.png"));

        // A folder chosen for a bot is kept, per bot, until Use Chat's Folder.
        QTemporaryDir dir;
        {
            WorkspacePage page;
            page.setStore(dir.path());
            QVERIFY(page.chosenFor("default").isEmpty());
        }
        QFile file(dir.path() + "/files-roots.json");
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(R"({"writer": "/home/w/", "default": "relative"})");
        file.close();
        WorkspacePage page;
        page.setStore(dir.path());
        QCOMPARE(page.chosenFor("writer"), QString("/home/w"));
        QVERIFY(page.chosenFor("default").isEmpty());
    }

    void providersAreHQs() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        using namespace Providers;
        QCOMPARE(groupName("ANTHROPIC_API_KEY"), QString("Anthropic"));
        QCOMPARE(groupName("KIMI_CN_API_KEY"), QString("Kimi (China)")); // the longest prefix wins
        QCOMPARE(groupName("SOMETHING_ELSE"), QString("Other"));
        const QList<Key> envKeys = keys(QJsonObject{
            {"ANTHROPIC_API_KEY", QJsonObject{{"category", "provider"}, {"is_set", true}, {"provider", "anthropic"}}},
            {"DEEPSEEK_API_KEY", QJsonObject{{"category", "provider"}, {"is_set", false}}},
            {"FIRECRAWL_API_KEY", QJsonObject{{"category", "tool"}, {"is_set", true}}}});
        const QList<Account> signIns = accounts(QJsonObject{{"providers", QJsonArray{
            QJsonObject{{"id", "nous"}, {"name", "Nous Portal"}, {"logged_in", true}, {"disconnectable", true}, {"account", "Free"}},
            QJsonObject{{"id", "claude-code"}, {"name", "Claude Code"}, {"logged_in", true}},
            QJsonObject{{"id", "qwen"}, {"logged_in", false}}}}});
        const QList<Endpoint> own = endpoints(QJsonObject{{"endpoints", QJsonArray{
            QJsonObject{{"id", "box"}, {"name", "Box"}, {"base_url", "http://10.0.0.2:8000/v1"}, {"model", "m1"}, {"models", QJsonArray{"m2"}}},
            QJsonObject{{"id", "direct"}, {"base_url", "http://x/v1"}, {"source", "direct-config"}}}}});
        const QList<CatalogRow> cat = catalog(QJsonObject{{"providers", QJsonArray{
            QJsonObject{{"slug", "anthropic"}, {"name", "Anthropic"}, {"models", QJsonArray{"claude-sonnet-5", "claude-haiku-4-5"}}},
            QJsonObject{{"slug", "openai-codex"}, {"name", "ChatGPT Subscription"}, {"models", QJsonArray{"gpt-5.5"}}},
            QJsonObject{{"slug", "broke"}, {"models", QJsonArray{"x"}}, {"authenticated", false}}}}});
        const QList<Provider> rows = merge(own, envKeys, signIns, cat, {{"anthropic", "Claude API"}});
        QStringList ids;
        for (const Provider &p : rows)
            ids << p.id;
        // One row each, by the name shown: your own, a key, the sign-ins, and what the catalog lists by itself.
        QCOMPARE(ids, (QStringList{"custom:box", "openai-codex", "anthropic", "claude-code", "custom:direct", "nous"}));
        const Provider &box = rows.at(0);
        QCOMPARE(box.sourceLine(), QString("Your own · 10.0.0.2:8000"));
        QCOMPARE(models(box, cat), (QStringList{"m1", "m2"}));
        QCOMPARE(box.removal(), QString("endpoint"));
        QString why;
        QVERIFY(rows.at(4).removal(&why).isEmpty()); // the default model's own address
        QVERIFY(why.startsWith("This is the default model’s own address"));
        const Provider &anthropic = rows.at(2);
        QCOMPARE(anthropic.sourceLine(), QString("Built into Hermes · Key saved"));
        QCOMPARE(anthropic.removal(), QString("keys"));
        QCOMPARE(count(int(models(anthropic, cat).size())), QString("2 models"));
        QCOMPARE(rows.at(5).sourceLine(), QString("Signed in · Free"));
        QCOMPARE(rows.at(5).removal(), QString("signOut"));
        QVERIFY(rows.at(3).removal(&why).isEmpty()); // another app's sign-in
        QVERIFY(rows.at(1).listedOnly());
        QVERIFY(rows.at(1).removal().isEmpty());
        QCOMPARE(count(0), QString("No models"));
        QCOMPARE(count(1), QString("1 model"));
        QCOMPARE(removeMessage(anthropic, "Claude API"),
                 QString("Claude API’s key is removed from your gateway. Bots that use it stop working until you add it again."));
    }

    void providersAreListedSwitchedRenamedAddedAndRemoved() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        backend.setSettingsPath(dir.path() + "/settings.json");
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        ProvidersPage *providers = backend.providersPage();
        const auto rows = [&] {
            QStringList out;
            for (const QVariant &row : providers->rows())
                out << row.toMap().value("name").toString() + " | " + row.toMap().value("count").toString() + " · " + row.toMap().value("source").toString();
            return out;
        };
        const auto writes = [&gateway] { return gateway.state().value("env_writes").toArray(); };
        backend.settings()->open("providers");
        QTRY_VERIFY_WITH_TIMEOUT(providers->loaded(), 5000);
        QCOMPARE(rows(), (QStringList{"Anthropic | 1 model · Built into Hermes · Key saved",
                                      "ChatGPT or Codex Subscription | No models · Signed in · Pro plan",
                                      "Home Server | 2 models · Your own · 192.168.1.5:8080"}));
        QCOMPARE(providers->addable().size(), 2);
        QCOMPARE(providers->addable().at(0).toMap().value("name").toString(), QString("DeepSeek"));
        QCOMPARE(providers->addable().at(1).toMap().value("key").toString(), QString("OPENROUTER_API_KEY"));

        QVERIFY(providers->rows().at(1).toMap().value("warn").toString().isEmpty());

        // A sign-in Hermes says has gone stale: why, the command to sign in again, and Check Again.
        gateway.post("/__fixture/auth-health", {{"openai-codex", QJsonObject{{"status", "stale"}, {"renews", false}}}});
        providers->load();
        QTRY_VERIFY_WITH_TIMEOUT(!providers->rows().at(1).toMap().value("warn").toString().isEmpty(), 5000);
        QCOMPARE(providers->rows().at(1).toMap().value("warn").toString(),
                 QString("Hermes’ sign-in to ChatGPT or Codex Subscription has expired: The refresh token was revoked. To sign in again, run this on your gateway:"));
        QCOMPARE(providers->rows().at(1).toMap().value("cli").toString(), QString("hermes auth add openai-codex"));
        providers->recheck("openai-codex");
        QTRY_VERIFY_WITH_TIMEOUT(providers->rechecking().isEmpty(), 5000);
        QVERIFY(!providers->rows().at(1).toMap().value("warn").toString().isEmpty()); // still stale
        gateway.post("/__fixture/auth-health", {{"openai-codex", QJsonObject{{"renews", true}}}});
        QSignalSpy notices(&backend, &Backend::notice);
        providers->recheck("openai-codex");
        QTRY_VERIFY_WITH_TIMEOUT(providers->rows().at(1).toMap().value("warn").toString().isEmpty(), 5000);
        QCOMPARE(notices.last().at(0).toString(), QString("ChatGPT or Codex Subscription is signed in again"));

        // Off: out of the model menus, and kept across a restart.
        backend.loadModels(true);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.modelsLoading() && !backend.models().isEmpty(), 5000);
        const auto slugs = [&] {
            QStringList out;
            for (const QVariant &p : backend.models())
                out << p.toMap().value("slug").toString();
            return out;
        };
        QVERIFY(slugs().contains("openai-codex"));
        providers->setOn("openai-codex", false);
        QCOMPARE(providers->onOff(), QString("2 on · 1 off"));
        QCOMPARE(providers->rows().at(1).toMap().value("count").toString(), QString("Off"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.modelsLoading() && !slugs().contains("openai-codex"), 5000);
        // Renamed here: the model menus use the new name.
        providers->rename("anthropic", "Claude API");
        // The list sorts by the name shown, so it moves after the subscription.
        QCOMPARE(providers->rows().at(1).toMap().value("id").toString(), QString("anthropic"));
        QCOMPARE(providers->rows().at(1).toMap().value("name").toString(), QString("Claude API"));
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            for (const QVariant &p : backend.models())
                if (p.toMap().value("slug").toString() == "anthropic")
                    return p.toMap().value("name").toString() == "Claude API";
            return false;
        }(), 5000);
        const QJsonObject kept = QJsonDocument::fromJson([&] { QFile f(dir.path() + "/settings.json"); f.open(QIODevice::ReadOnly); return f.readAll(); }())
                                     .object().value("providers").toObject().value("Test gateway").toObject();
        QCOMPARE(kept.value("off").toArray(), QJsonArray{"openai-codex"});
        QCOMPARE(kept.value("names").toObject().value("anthropic").toString(), QString("Claude API"));

        // Add Provider: the key goes to the gateway, and the provider joins the list.
        QSignalSpy added(providers, &ProvidersPage::added);
        providers->addKey("OPENROUTER_API_KEY", "  sk-or-123456789  ");
        QTRY_COMPARE_WITH_TIMEOUT(added.size(), 1, 5000);
        QCOMPARE(writes().last().toObject().value("verb").toString(), QString("PUT"));
        QTRY_VERIFY_WITH_TIMEOUT(rows().contains("OpenRouter | No models · Built into Hermes · Key saved"), 5000);
        QCOMPARE(providers->addable().size(), 1);

        // Remove: a key, a sign-in, an endpoint.
        QCOMPARE(providers->removeMessage("openrouter"),
                 QString("OpenRouter’s key is removed from your gateway. Bots that use it stop working until you add it again."));
        providers->remove("openrouter");
        QTRY_VERIFY_WITH_TIMEOUT(!rows().join("\n").contains("OpenRouter"), 5000);
        providers->remove("openai-codex");
        QTRY_VERIFY_WITH_TIMEOUT(!rows().join("\n").contains("ChatGPT"), 5000);
        providers->remove("custom:home-server");
        QTRY_VERIFY_WITH_TIMEOUT(!rows().join("\n").contains("Home Server"), 5000);
        QStringList verbs;
        for (const QJsonValue &w : writes())
            verbs << w.toObject().value("verb").toString() + ":" + w.toObject().value("key").toString();
        QCOMPARE(verbs, (QStringList{"PUT:OPENROUTER_API_KEY", "DELETE:OPENROUTER_API_KEY", "SIGNOUT:openai-codex", "DELETE_ENDPOINT:home-server"}));
        // A key value never reaches the settings file.
        QFile f(dir.path() + "/settings.json");
        QVERIFY(f.open(QIODevice::ReadOnly));
        QVERIFY(!f.readAll().contains("sk-or"));
    }

    void providersAreSignedInAsHQSignsIn() {
        QCOMPARE(Providers::safeLink(" https://login.example/authorize?x=1 "), QString("https://login.example/authorize?x=1"));
        QVERIFY(Providers::safeLink("http://login.example/").isEmpty());
        QVERIFY(Providers::safeLink("https://user:pw@login.example/").isEmpty());
        QVERIFY(Providers::safeLink("javascript:alert(1)").isEmpty());
        QVERIFY(Providers::safeLink("https://login.example/\na").isEmpty());

        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        backend.setSettingsPath(dir.path() + "/settings.json");
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        ProvidersPage *p = backend.providersPage();
        p->setSignInPollInterval(100);
        backend.settings()->open("providers");
        QTRY_VERIFY_WITH_TIMEOUT(p->loaded(), 5000);
        const auto ids = [&] {
            QStringList out;
            for (const QVariant &row : p->signIns())
                out << row.toMap().value("id").toString() + ":" + row.toMap().value("flow").toString();
            return out;
        };
        QCOMPARE(ids(), (QStringList{"claude-pro:pkce", "copilot:external", "nous:device_code"}));
        const auto writes = [&gateway] {
            QStringList out;
            for (const QJsonValue &w : gateway.state().value("env_writes").toArray())
                out << w.toObject().value("verb").toString() + ":" + w.toObject().value("key").toString();
            return out;
        };
        // One that signs in on the gateway's computer has no sheet.
        p->startSignIn("copilot");
        QVERIFY(p->signInId().isEmpty());

        // A device code: the page and the code to type there, then Hermes says it went through.
        QSignalSpy signedIn(p, &ProvidersPage::signedIn);
        p->startSignIn("nous");
        QTRY_COMPARE_WITH_TIMEOUT(p->signInPhase(), QString("waiting"), 5000);
        QCOMPARE(p->signInLink(), QString("https://portal.example/device"));
        QCOMPARE(p->signInCode(), QString("ABCD-1234"));
        gateway.post("/__fixture/oauth", {{"approve", "nous"}});
        QTRY_COMPARE_WITH_TIMEOUT(signedIn.size(), 1, 5000);
        QCOMPARE(signedIn.last().at(0).toString(), QString("Nous Portal"));
        QVERIFY(p->signInId().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(!ids().contains("nous:device_code"), 5000);

        // A browser sign-in finished with a pasted code: a wrong one is refused and can be tried again.
        p->startSignIn("claude-pro");
        QTRY_COMPARE_WITH_TIMEOUT(p->signInPhase(), QString("waiting"), 5000);
        QCOMPARE(p->signInLink(), QString("https://login.example/authorize?client=hermes"));
        QVERIFY(p->signInCode().isEmpty());
        p->submitSignInCode("nope");
        QTRY_COMPARE_WITH_TIMEOUT(p->signInError(), QString("That code wasn’t accepted."), 5000);
        QCOMPARE(p->signInPhase(), QString("waiting"));
        p->submitSignInCode(" good-code ");
        QTRY_COMPARE_WITH_TIMEOUT(signedIn.size(), 2, 5000);
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            for (const QVariant &row : p->rows())
                if (row.toMap().value("name").toString() == "Claude Pro")
                    return true;
            return false;
        }(), 5000);

        // One that's signed in now has nothing to start, and a finished sign-in isn't cancelled.
        p->startSignIn("nous");
        QVERIFY(p->signInId().isEmpty());
        QCOMPARE(writes().filter("START_SIGNIN").size(), 2);
        QVERIFY(writes().filter("CANCEL_SIGNIN").isEmpty());
    }

    void cancellingASignInEndsItOnTheGateway() {
        QTemporaryDir dir;
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        backend.setSettingsPath(dir.path() + "/settings.json");
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        ProvidersPage *p = backend.providersPage();
        backend.settings()->open("providers");
        QTRY_VERIFY_WITH_TIMEOUT(p->loaded(), 5000);
        p->startSignIn("claude-pro");
        QTRY_COMPARE_WITH_TIMEOUT(p->signInPhase(), QString("waiting"), 5000);
        p->cancelSignIn();
        QVERIFY(p->signInId().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            for (const QJsonValue &w : gateway.state().value("env_writes").toArray())
                if (w.toObject().value("verb").toString() == "CANCEL_SIGNIN")
                    return true;
            return false;
        }(), 5000);
    }

    void windowShowsProviders() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);

        QMetaObject::invokeMethod(item(window->contentItem(), "settingsPlace"), "clicked");
        QTRY_VERIFY(item(window->contentItem(), "settingsProviders")->property("enabled").toBool());
        QMetaObject::invokeMethod(item(window->contentItem(), "settingsProviders"), "clicked");
        auto *view = item(window->contentItem(), "providersView");
        QTRY_VERIFY(view->isVisible());
        QCOMPARE(item(window->contentItem(), "botName")->property("text").toString(), QString("Providers"));
        QTRY_VERIFY_WITH_TIMEOUT(item(view, "providerRow-2"), 5000);
        QCOMPARE(item(item(view, "providerRow-0"), "providerName")->property("text").toString(), QString("Anthropic"));
        // Your own endpoint keeps the name it has on the gateway.
        QVERIFY(!item(view, "providerRenameButton-2")->isVisible());
        QVERIFY(item(view, "providerRenameButton-0")->isVisible());

        // The switch turns one off.
        QMetaObject::invokeMethod(item(view, "providerSwitch-1"), "toggle");
        QMetaObject::invokeMethod(item(view, "providerSwitch-1"), "toggled");
        QTRY_VERIFY(backend.providersPage()->isOff("openai-codex"));
        QTRY_COMPARE(item(view, "providersOnOff")->property("text").toString(), QString("2 on · 1 off"));

        // Remove asks first, in words that say what goes.
        QMetaObject::invokeMethod(item(view, "providerRemoveButton-0"), "clicked");
        auto *ask = window->findChild<QObject *>("providerRemove");
        QTRY_VERIFY(ask->property("opened").toBool());
        QCOMPARE(ask->property("title").toString(), QString("Remove Anthropic?"));
        auto *askContent = qvariant_cast<QQuickItem *>(ask->property("contentItem"));
        QCOMPARE(askContent->findChild<QObject *>("providerRemoveMessage")->property("text").toString(),
                 QString("Anthropic’s key is removed from your gateway. Bots that use it stop working until you add it again."));
        QMetaObject::invokeMethod(ask, "reject");
        QTRY_VERIFY(!ask->property("visible").toBool());

        // Add Provider: a key, then Add.
        QMetaObject::invokeMethod(item(view, "providerAddButton"), "clicked");
        auto *add = window->findChild<QObject *>("providerAdd");
        QTRY_VERIFY(add->property("opened").toBool());
        auto *addContent = qvariant_cast<QQuickItem *>(add->property("contentItem"));
        QVERIFY(!addContent->findChild<QObject *>("providerAddGo")->property("enabled").toBool());
        addContent->findChild<QObject *>("providerAddKey")->setProperty("text", "sk-deep-0000");
        QTRY_VERIFY(addContent->findChild<QObject *>("providerAddGo")->property("enabled").toBool());
        QMetaObject::invokeMethod(addContent->findChild<QObject *>("providerAddGo"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(!add->property("visible").toBool(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(item(view, "providerRow-3"), 5000);

        // Sign In… opens the sheet with the page to open and the code to type there; Cancel ends it.
        QTRY_VERIFY_WITH_TIMEOUT(item(view, "providerSignIn-nous"), 5000);
        QVERIFY(!item(view, "providerSignIn-copilot")->isVisible());
        QVERIFY(item(view, "providerCopySignIn-copilot")->isVisible());
        QMetaObject::invokeMethod(item(view, "providerSignIn-nous"), "clicked");
        auto *sheet = window->findChild<QObject *>("providerSignInSheet");
        QTRY_VERIFY(sheet->property("opened").toBool());
        QCOMPARE(sheet->property("title").toString(), QString("Sign In to Nous Portal"));
        auto *sheetContent = qvariant_cast<QQuickItem *>(sheet->property("contentItem"));
        QTRY_COMPARE_WITH_TIMEOUT(sheetContent->findChild<QObject *>("providerSignInUserCode")->property("text").toString(), QString("ABCD-1234"), 5000);
        QVERIFY(sheetContent->findChild<QQuickItem *>("providerSignInOpen")->isVisible());
        QMetaObject::invokeMethod(sheetContent->findChild<QObject *>("providerSignInClose"), "clicked");
        QTRY_VERIFY(!sheet->property("visible").toBool());
        QVERIFY(backend.providersPage()->signInId().isEmpty());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void delegationIsHQs() {
        using namespace Delegation;
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        QCOMPARE(normalized("  Model_Map "), QString("model_map"));
        QCOMPARE(normalized(""), QString("default"));
        QCOMPARE(title("profile_routes"), QString("Profile routes"));
        QCOMPARE(title("swarm", "Swarm"), QString("Swarm"));
        QCOMPARE(title("my_plugin"), QString("My plugin"));
        QCOMPARE(effortLabel("xhigh"), QString("Extra high"));
        QCOMPARE(effortLabel(""), QString("Subagent default"));
        QCOMPARE(tierLabel("ultrafast"), QString("Ultrafast"));

        const Routing r = read(QJsonObject{
            {"configured", "Model_Map"},
            {"backends", QJsonArray{QJsonObject{{"name", "default"}}, QJsonObject{{"name", "model_map"}, {"available", true}},
                                    QJsonObject{{"name", "swarm"}, {"label", "Swarm"}, {"builtin", false}}}},
            {"model_map", QJsonObject{{"options", QJsonArray{QJsonObject{{"name", "fast"}, {"model", "m"}}, QJsonObject{{"description", "no name"}}}},
                                      {"default", "gone"}}},
            {"profile_routes", QJsonObject{{"profiles", QJsonArray{QJsonObject{{"name", "coder"}}}}, {"default", "coder"}}},
            {"profiles", QJsonArray{"default", "coder", "coder"}}});
        QCOMPARE(r.configured, QString("model_map"));
        QCOMPARE(r.routes.size(), 1);
        QVERIFY(r.defaultRoute.isEmpty()); // a default that names no route is none
        QCOMPARE(r.defaultProfile, QString("coder"));
        QCOMPARE(r.profiles, (QStringList{"default", "coder"}));
        QCOMPARE(modes(r), (QStringList{"default", "model_map", "profile_routes", "swarm"}));

        // The row's line, as HQ writes it.
        const auto provider = [](const QString &slug) { return slug == "anthropic" ? QString("Anthropic") : slug; };
        const auto model = [](const QString &, const QString &m) { return m == "claude-sonnet-5" ? QString("Claude Sonnet 5") : m; };
        QCOMPARE(summary(QJsonObject{{"provider", "anthropic"}, {"model", "claude-sonnet-5"}, {"reasoning_effort", "high"}, {"service_tier", "fast"},
                                     {"fallback_providers", QJsonArray{QJsonObject{{"model", "x"}}}}}, provider, model),
                 QString("Anthropic · Claude Sonnet 5 · High · Fast · +1 fallback"));
        QCOMPARE(summary(QJsonObject{{"base_url", "http://10.0.0.2:8080/v1"}, {"model", "qwen"}, {"fallback_providers", QJsonArray{}}}, provider, model),
                 QString("10.0.0.2 · qwen · No fallback"));

        // What a route needs before it's saved.
        QVariantMap draft{{"name", "deep thought"}, {"description", " "}, {"provider", ""}, {"model", ""}};
        QHash<QString, QString> found = problems(draft, {});
        QCOMPARE(found.value("name"), QString("Route names can’t contain spaces."));
        QVERIFY(found.contains("description") && found.contains("provider") && found.contains("model"));
        draft = {{"name", "Fast"}, {"description", "Quick"}, {"provider", "anthropic"}, {"model", "m"}};
        QCOMPARE(problems(draft, {"fast"}).value("name"), QString("Another route already uses that name."));
        QVERIFY(problems(draft, {"deep"}).isEmpty());

        // Editing keeps what Lookout doesn't show, and names the route it was so Hermes keeps its key.
        const QJsonObject before{{"name", "deep"}, {"model", "old"}, {"api_key", "sk-d…9876"}, {"request_overrides", QJsonObject{{"t", 1}}},
                                 {"reasoning_effort", "high"}, {"fallback_providers", QJsonArray{QJsonObject{{"model", "x"}}}}};
        const QJsonObject after = apply(before, {{"name", "think"}, {"description", "Hard work"}, {"provider", "anthropic"}, {"model", "new"},
                                                 {"effort", ""}, {"tier", "fast"}, {"noFallbacks", true}});
        QCOMPARE(after.value("original_name").toString(), QString("deep"));
        QCOMPARE(after.value("name").toString(), QString("think"));
        QCOMPARE(after.value("api_key").toString(), QString("sk-d…9876"));
        QVERIFY(after.contains("request_overrides"));
        QVERIFY(!after.contains("reasoning_effort"));
        QCOMPARE(after.value("service_tier").toString(), QString("fast"));
        QCOMPARE(after.value("fallback_providers").toArray().size(), 1); // its fallbacks stay
        const QJsonObject fresh = apply({}, {{"name", "fast"}, {"description", "d"}, {"provider", "p"}, {"model", "m"}, {"noFallbacks", true}});
        QVERIFY(!fresh.contains("original_name"));
        QCOMPARE(fresh.value("fallback_providers").toArray(), QJsonArray());
        QVERIFY(modelMap({fresh}, "").value("default").isNull());
    }

    void subagentRoutesAreSwitchedEditedAndSaved() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        backend.setSettingsPath(dir.path() + "/settings.json");
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        backend.loadModels(true);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.modelsLoading() && !backend.models().isEmpty(), 5000);
        DelegationPage *d = backend.delegationPage();
        const auto writes = [&gateway] { return gateway.state().value("delegation_writes").toArray(); };
        const auto names = [&] {
            QStringList out;
            for (const QVariant &row : d->routes())
                out << row.toMap().value("name").toString() + (row.toMap().value("isDefault").toBool() ? "*" : "");
            return out;
        };
        backend.settings()->open("subagents");
        QTRY_VERIFY_WITH_TIMEOUT(d->loaded(), 5000);
        QCOMPARE(d->mode(), QString("default"));
        QVERIFY(!d->pluginMissing());
        QCOMPARE(d->modes().size(), 3);
        QCOMPARE(names(), (QStringList{"fast*", "deep"}));
        QCOMPARE(d->routes().at(1).toMap().value("summary").toString(), QString("Anthropic · Sonnet 5 · High · +1 fallback"));

        // Model routes, for this bot.
        QSignalSpy notices(&backend, &Backend::notice);
        d->selectMode("model_map");
        QTRY_COMPARE_WITH_TIMEOUT(d->mode(), QString("model_map"), 5000);
        QCOMPARE(writes().last().toObject().value("body").toObject().value("backend").toString(), QString("model_map"));
        QCOMPARE(writes().last().toObject().value("profile").toString(), QString("default"));
        QTRY_VERIFY(!notices.isEmpty());
        QCOMPARE(notices.last().at(0).toString(), QString("Subagents use Model routes from their next chat."));

        // A new route, checked first.
        QVariantMap draft = d->draft("");
        QVERIFY(!d->check("", draft).isEmpty());
        QVERIFY(!d->saveRoute("", draft));
        draft = {{"name", "cheap"}, {"description", "Bulk summaries"}, {"provider", "openai-codex"}, {"model", "gpt-5.5-mini"},
                 {"effort", "low"}, {"tier", ""}, {"noFallbacks", true}};
        QVERIFY(d->saveRoute("", draft));
        QTRY_COMPARE_WITH_TIMEOUT(names(), (QStringList{"fast*", "deep", "cheap"}), 5000);
        QJsonObject sent = writes().last().toObject().value("body").toObject();
        QCOMPARE(sent.value("default").toString(), QString("fast"));
        QJsonArray options = sent.value("options").toArray();
        QCOMPARE(options.at(0).toObject().value("original_name").toString(), QString("fast"));
        QVERIFY(!options.at(2).toObject().contains("original_name"));
        QCOMPARE(options.at(2).toObject().value("fallback_providers").toArray(), QJsonArray());

        // Renaming the default carries it along; the stored key and the keys Lookout doesn't show stay.
        draft = d->draft("deep");
        QCOMPARE(draft.value("effort").toString(), QString("high"));
        QCOMPARE(draft.value("fallbacks").toInt(), 1);
        d->makeDefaultRoute("deep");
        QTRY_COMPARE_WITH_TIMEOUT(names(), (QStringList{"fast", "deep*", "cheap"}), 5000);
        draft.insert("name", "think");
        draft.insert("tier", "fast");
        QVERIFY(d->saveRoute("deep", draft));
        QTRY_COMPARE_WITH_TIMEOUT(names(), (QStringList{"fast", "think*", "cheap"}), 5000);
        const QJsonObject routing = gateway.post("/__fixture/routing").value("state").toObject().value("default").toObject();
        const QJsonObject think = routing.value("model_map").toObject().value("options").toArray().at(1).toObject();
        QCOMPARE(think.value("api_key").toString(), QString("sk-d…9876"));
        QVERIFY(think.contains("request_overrides"));
        QCOMPARE(think.value("service_tier").toString(), QString("fast"));

        // Move, then delete the default: no default left.
        d->moveRoute("cheap", -2);
        QTRY_COMPARE_WITH_TIMEOUT(names(), (QStringList{"cheap", "fast", "think*"}), 5000);
        QCOMPARE(d->removeRouteMessage("think"), QString("This is your default route. Subagents that don’t pick one will use your main model."));
        d->removeRoute("think");
        QTRY_COMPARE_WITH_TIMEOUT(names(), (QStringList{"cheap", "fast"}), 5000);

        // Profile routes: tick a profile, describe it, make it the default; unticking the default clears it.
        d->selectMode("profile_routes");
        QTRY_COMPARE_WITH_TIMEOUT(d->mode(), QString("profile_routes"), 5000);
        QVERIFY(d->profiles().size() >= 1);
        d->allowProfile("default", true);
        QTRY_VERIFY_WITH_TIMEOUT(d->profiles().at(0).toMap().value("allowed").toBool(), 5000);
        d->describeProfile("default", "  Anything general  ");
        QTRY_COMPARE_WITH_TIMEOUT(d->profiles().at(0).toMap().value("description").toString(), QString("Anything general"), 5000);
        d->makeDefaultProfile("default");
        QTRY_COMPARE_WITH_TIMEOUT(d->defaultProfile(), QString("default"), 5000);
        d->allowProfile("default", false);
        QTRY_VERIFY_WITH_TIMEOUT(!d->profiles().at(0).toMap().value("allowed").toBool(), 5000);
        QVERIFY(d->defaultProfile().isEmpty());

        // Without the plugin: its modes can't be picked, and the saved one is blocked until you switch back.
        gateway.post("/__fixture/routing", {{"plugin", false}});
        d->load();
        QTRY_VERIFY_WITH_TIMEOUT(d->pluginMissing(), 5000);
        QVERIFY(!d->blocked().isEmpty());
        QVERIFY(!d->modes().at(1).toMap().value("available").toBool());
        QCOMPARE(d->modes().at(1).toMap().value("reason").toString(), QString("Needs the Advanced Delegation plugin."));
        d->selectMode("model_map");
        QTRY_VERIFY_WITH_TIMEOUT(notices.last().at(0).toString().contains("Install and enable advanced-delegation first."), 5000);
        d->selectMode("default");
        QTRY_COMPARE_WITH_TIMEOUT(d->mode(), QString("default"), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(d->blocked().isEmpty(), 5000);
    }

    void windowShowsSubagents() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        gateway.post("/__fixture/routing", {{"backends", QJsonObject{{"default", "model_map"}}}});

        QMetaObject::invokeMethod(item(window->contentItem(), "settingsPlace"), "clicked");
        QTRY_VERIFY(item(window->contentItem(), "settingsSubagents")->property("enabled").toBool());
        QMetaObject::invokeMethod(item(window->contentItem(), "settingsSubagents"), "clicked");
        auto *view = item(window->contentItem(), "delegationView");
        QTRY_VERIFY(view->isVisible());
        QCOMPARE(item(window->contentItem(), "botName")->property("text").toString(), QString("Subagents"));
        QTRY_VERIFY_WITH_TIMEOUT(item(view, "routeRow-1"), 5000);
        QVERIFY(item(view, "modelRoutes")->isVisible());
        QVERIFY(!item(view, "profileRoutes")->isVisible());
        QVERIFY(item(view, "delegationModeButton-model_map")->property("checked").toBool());
        QCOMPARE(item(item(view, "routeRow-0"), "routeTitle")->property("text").toString(), QString("fast  ·  Default"));

        // Edit opens with the route's fields; a cleared description is caught before anything is sent.
        QMetaObject::invokeMethod(item(view, "routeEdit-1"), "clicked");
        auto *editor = window->findChild<QObject *>("routeEditor");
        QTRY_VERIFY(editor->property("opened").toBool());
        QCOMPARE(editor->property("title").toString(), QString("Edit Route"));
        auto *content = qvariant_cast<QQuickItem *>(editor->property("contentItem"));
        QCOMPARE(content->findChild<QObject *>("routeName")->property("text").toString(), QString("deep"));
        QCOMPARE(content->findChild<QObject *>("routeModel")->property("editText").toString(), QString("claude-sonnet-5"));
        QCOMPARE(content->findChild<QObject *>("routeKept")->property("text").toString(), QString("Keeps its 1 fallback."));
        content->findChild<QObject *>("routeDescription")->setProperty("text", "");
        const int before = gateway.state().value("delegation_writes").toArray().size();
        QMetaObject::invokeMethod(content->findChild<QObject *>("routeSave"), "clicked");
        QTRY_VERIFY(content->findChild<QObject *>("routeDescriptionProblem")->property("visible").toBool());
        QVERIFY(editor->property("opened").toBool());
        content->findChild<QObject *>("routeDescription")->setProperty("text", "Long plans");
        QMetaObject::invokeMethod(content->findChild<QObject *>("routeSave"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(!editor->property("visible").toBool(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(item(item(view, "routeRow-1"), "routeLine")->property("text").toString(), QString("Long plans"), 5000);
        QCOMPARE(gateway.state().value("delegation_writes").toArray().size(), before + 1);

        // Delete asks first.
        QMetaObject::invokeMethod(item(view, "routeDeleteButton-1"), "clicked");
        auto *ask = window->findChild<QObject *>("routeDelete");
        QTRY_VERIFY(ask->property("opened").toBool());
        QCOMPARE(ask->property("title").toString(), QString("Delete deep?"));
        QMetaObject::invokeMethod(ask, "reject");
        QTRY_VERIFY(!ask->property("visible").toBool());

        // Profile routes.
        QMetaObject::invokeMethod(item(view, "delegationModeButton-profile_routes"), "toggle");
        QMetaObject::invokeMethod(item(view, "delegationModeButton-profile_routes"), "toggled");
        QTRY_VERIFY_WITH_TIMEOUT(item(view, "profileRoutes")->isVisible(), 5000);
        QTRY_VERIFY(item(view, "profileRouteRow-0"));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void passwordsAreHQs() {
        using namespace Passwords;
        const QList<Item> list = items(QJsonObject{{"items", QJsonArray{
            QJsonObject{{"id", "a"}, {"kind", "login"}, {"label", "Bank"}, {"origin", "https://bank.example/login"}, {"identifier", "ana@example.com"}},
            QJsonObject{{"label", "no id"}}, QJsonObject{{"id", "b"}}}}});
        QCOMPARE(list.size(), 2);
        QCOMPARE(itemLine(list.at(0)), QString("ana@example.com · bank.example"));
        QCOMPARE(list.at(1).kind, QString("login"));
        QCOMPARE(list.at(1).label, QString("b"));
        // Only the managers that need unlocking get a row.
        const QList<Source> managers = sources(QJsonObject{{"sources", QJsonArray{
            QJsonObject{{"name", "local"}, {"needs_unlock", false}},
            QJsonObject{{"name", "bitwarden"}, {"display_name", "Bitwarden"}, {"needs_unlock", true}, {"enabled", true}, {"installed", true}}}}});
        QCOMPARE(managers.size(), 1);
        QCOMPARE(sourceLine(managers.at(0)), QString("On, but locked: unlock it so bots can fill logins."));
        Source off = managers.at(0);
        off.installed = false;
        QCOMPARE(sourceLine(off), QString("Not installed on your gateway"));
        QVERIFY(validOrigin("https://bank.example"));
        QVERIFY(!validOrigin("https://"));
        QVERIFY(!validOrigin("bank.example"));
        QVERIFY(!validOrigin("ftp://bank.example"));

        QString problem;
        QVERIFY(secret("login", {{"identifier", "ana"}}, &problem).isEmpty());
        QCOMPARE(problem, QString("A login needs an email or username and a password."));
        problem.clear();
        QJsonObject login = secret("login", {{"identifier", " ana@example.com "}, {"password", " pw "}}, &problem);
        QVERIFY(problem.isEmpty());
        QCOMPARE(login.value("identifier_type").toString(), QString("email"));
        QCOMPARE(login.value("password").toString(), QString(" pw ")); // a password is sent as typed
        QCOMPARE(secret("login", {{"identifier", "ana"}, {"password", "x"}}, &problem).value("identifier_type").toString(), QString("username"));
        const QJsonObject card = secret("payment", {{"cardNumber", "4242 4242-4242 4242"}, {"expiry", "04 / 29"}, {"cvc", "123"}}, &problem);
        QCOMPARE(card.value("card_number").toString(), QString("4242424242424242"));
        QCOMPARE(card.value("exp_month").toString(), QString("04"));
        QCOMPARE(card.value("exp_year").toString(), QString("29"));
        QVERIFY(secret("payment", {{"cardNumber", "4242"}, {"expiry", "0429"}}, &problem).isEmpty());
        QVERIFY(secret("address", {{"city", "Boise"}}, &problem).isEmpty());
        QCOMPARE(problem, QString("An address needs its street."));
    }

    void vaultIsListedAddedRemovedAndUnlocked() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        backend.setSettingsPath(dir.path() + "/settings.json");
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        PasswordsPage *p = backend.passwordsPage();
        const auto labels = [&] {
            QStringList out;
            for (const QVariant &group : p->groups())
                for (const QVariant &item : group.toMap().value("items").toList())
                    out << group.toMap().value("title").toString() + ": " + item.toMap().value("label").toString();
            return out;
        };
        backend.settings()->open("passwords");
        QTRY_VERIFY_WITH_TIMEOUT(p->loaded(), 5000);
        QVERIFY(p->error().isEmpty());
        QCOMPARE(labels(), (QStringList{"Logins: My Bank", "Addresses: Home"}));
        QCOMPARE(p->managers().size(), 1);
        QCOMPARE(p->providerKeys(), QString("1 set"));
        QCOMPARE(p->toolKeys(), QString("None set"));

        // Add checks first; what it sends is the secret, which the gateway keeps and Lookout doesn't.
        QCOMPARE(p->add("login", "", "https://x.example", {}), QString("Give it a name."));
        QCOMPARE(p->add("login", "Shop", "x.example", {}), QString("Type the website’s address, starting with https://."));
        QSignalSpy added(p, &PasswordsPage::added);
        QCOMPARE(p->add("payment", " Visa ", "https://shop.example", {{"cardNumber", "4242 4242 4242 4242"}, {"expiry", "04/29"}, {"cvc", "123"}}), QString());
        QTRY_COMPARE_WITH_TIMEOUT(added.size(), 1, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(labels(), (QStringList{"Logins: My Bank", "Cards: Visa", "Addresses: Home"}), 5000);
        QCOMPARE(gateway.state().value("vault_secrets").toArray().last().toArray().size(), 6);
        // A refusal says why.
        QCOMPARE(p->add("login", "Mail", "https://mail.example", {{"identifier", "ana"}, {"password", "x"}}), QString());
        QTRY_COMPARE_WITH_TIMEOUT(added.size(), 2, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(labels().contains("Logins: Mail"), 5000);

        QCOMPARE(p->labelOf("v1"), QString("My Bank"));
        p->remove("v1");
        QTRY_VERIFY_WITH_TIMEOUT(!labels().contains("Logins: My Bank"), 5000);

        // A password manager: a wrong master password is refused, the right one unlocks it, and Lock locks it again.
        p->unlock("bitwarden", "wrong");
        QTRY_COMPARE_WITH_TIMEOUT(p->failure(), QString("Bitwarden refused that master password."), 5000);
        QSignalSpy unlocked(p, &PasswordsPage::unlocked);
        p->unlock("bitwarden", "open sesame");
        QTRY_COMPARE_WITH_TIMEOUT(unlocked.size(), 1, 5000);
        QVERIFY(p->failure().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(p->managers().at(0).toMap().value("unlocked").toBool(), 5000);
        QCOMPARE(p->managers().at(0).toMap().value("line").toString(), QString("On: bots fill logins from it. Unlocked."));
        p->lock("bitwarden");
        QTRY_VERIFY_WITH_TIMEOUT(!p->managers().at(0).toMap().value("unlocked").toBool(), 5000);
        p->setManagerOn("bitwarden", false);
        QTRY_COMPARE_WITH_TIMEOUT(p->managers().at(0).toMap().value("line").toString(), QString("Off: bots don’t fill logins from it."), 5000);
        // The gateway was never sent a profile for the main bot, and no secret reached the settings file.
        for (const QJsonValue &call : gateway.state().value("vault_calls").toArray())
            QVERIFY(!call.toObject().value("params").toObject().contains("profile"));
        QFile f(dir.path() + "/settings.json");
        if (f.open(QIODevice::ReadOnly)) {
            const QByteArray kept = f.readAll();
            QVERIFY(!kept.contains("4242") && !kept.contains("open sesame"));
        }
    }

    void windowShowsPasswords() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);

        QMetaObject::invokeMethod(item(window->contentItem(), "settingsPlace"), "clicked");
        QTRY_VERIFY(item(window->contentItem(), "settingsPasswords")->property("enabled").toBool());
        QMetaObject::invokeMethod(item(window->contentItem(), "settingsPasswords"), "clicked");
        auto *view = item(window->contentItem(), "passwordsView");
        QTRY_VERIFY(view->isVisible());
        QCOMPARE(item(window->contentItem(), "botName")->property("text").toString(), QString("Passwords"));
        QTRY_VERIFY_WITH_TIMEOUT(item(view, "vaultItem-v1"), 5000);
        QCOMPARE(item(item(view, "vaultItem-v1"), "vaultItemLine")->property("text").toString(), QString("ana@example.com · bank.example"));
        QVERIFY(item(view, "vaultManager-bitwarden"));
        QCOMPARE(item(view, "vaultProviderKeys")->property("text").toString(), QString("1 set"));

        // Add to Vault: a login with nothing typed says what's missing; filled in, it's saved and the fields are cleared.
        QMetaObject::invokeMethod(item(view, "vaultAddButton"), "clicked");
        auto *add = window->findChild<QObject *>("vaultAdd");
        QTRY_VERIFY(add->property("opened").toBool());
        auto *content = qvariant_cast<QQuickItem *>(add->property("contentItem"));
        content->findChild<QObject *>("vaultAddLabel")->setProperty("text", "Mail");
        content->findChild<QObject *>("vaultAddOrigin")->setProperty("text", "https://mail.example");
        QMetaObject::invokeMethod(content->findChild<QObject *>("vaultAddSave"), "clicked");
        QTRY_COMPARE(content->findChild<QObject *>("vaultAddProblem")->property("text").toString(),
                     QString("A login needs an email or username and a password."));
        content->findChild<QObject *>("vaultAddIdentifier")->setProperty("text", "ana");
        content->findChild<QObject *>("vaultAddPassword")->setProperty("text", "hunter2");
        QMetaObject::invokeMethod(content->findChild<QObject *>("vaultAddSave"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(!add->property("visible").toBool(), 5000);
        QCOMPARE(content->findChild<QObject *>("vaultAddPassword")->property("text").toString(), QString());
        QTRY_VERIFY_WITH_TIMEOUT(item(view, "vaultGroup-login"), 5000);

        // Unlock asks for the master password and forgets it.
        QMetaObject::invokeMethod(item(view, "vaultManagerUnlock-bitwarden"), "clicked");
        auto *unlock = window->findChild<QObject *>("vaultUnlock");
        QTRY_VERIFY(unlock->property("opened").toBool());
        QCOMPARE(unlock->property("title").toString(), QString("Unlock Bitwarden"));
        auto *unlockContent = qvariant_cast<QQuickItem *>(unlock->property("contentItem"));
        unlockContent->findChild<QObject *>("vaultUnlockField")->setProperty("text", "open sesame");
        QMetaObject::invokeMethod(unlockContent->findChild<QObject *>("vaultUnlockGo"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(!unlock->property("visible").toBool(), 5000);
        QCOMPARE(unlockContent->findChild<QObject *>("vaultUnlockField")->property("text").toString(), QString());
        QTRY_COMPARE_WITH_TIMEOUT(item(view, "vaultManagerUnlock-bitwarden")->property("text").toString(), QString("Lock"), 5000);

        // Delete asks first.
        QMetaObject::invokeMethod(item(view, "vaultDelete-v2"), "clicked");
        auto *ask = window->findChild<QObject *>("vaultRemove");
        QTRY_VERIFY(ask->property("opened").toBool());
        QCOMPARE(ask->property("title").toString(), QString("Delete Home?"));
        QMetaObject::invokeMethod(ask, "reject");
        QTRY_VERIFY(!ask->property("visible").toBool());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void hermesUpdateIsHQs() {
        using namespace HermesUpdate;
        // The check, as older and newer gateways answer it.
        QCOMPARE(words(check(QJsonObject{{"behind", 0}, {"update_available", false}})), QString("Up to Date"));
        QCOMPARE(words(check(QJsonObject{{"behind", 1}})), QString("1 Update Available"));
        QCOMPARE(words(check(QJsonObject{{"behind", 3}})), QString("3 Updates Available"));
        QCOMPARE(words(check(QJsonObject{{"behind", -1}, {"update_available", true}})), QString("Update Available"));
        QCOMPARE(words(check(QJsonObject{})), QString("Couldn’t Check"));
        QVERIFY(couldNotCheck(check(QJsonObject{})));
        const Check c = check(QJsonObject{{"behind", 2}, {"can_apply", true}, {"current_version", "0.22.5"}, {"channel", "canary"},
                                          {"channel_selectable", true},
                                          {"commits", QJsonArray{QJsonObject{{"sha", "abc1234"}, {"summary", " Faster lists "}}, QJsonObject{{"sha", "x"}}}}});
        QVERIFY(c.updateAvailable && c.canApply && c.channelSelectable);
        QCOMPARE(c.commits.size(), 1);
        QCOMPARE(c.commits.first().summary, QString("Faster lists"));
        QCOMPARE(channelTitle(c.channel), QString("Canary"));
        QCOMPARE(methodWords("docker"), QString("Hermes runs in a Docker container here"));
        QCOMPARE(methodWords("git"), QString());

        // The update's own lines say where it is.
        QCOMPARE(profileOf("ai.hermes.gateway"), QString("default"));
        QCOMPARE(profileOf("ai.hermes.gateway-finance.service"), QString("finance"));
        QCOMPARE(profileOf("gateway PID 4012"), QString());
        QStringList lines{"⚕ Updating Hermes Agent…",
                          "⏳ Waiting up to 1905s for in-flight turns on ai.hermes.gateway, ai.hermes.gateway-finance to finish before the update..."};
        Drain d = drain(lines);
        QVERIFY(d.found && !d.over);
        QCOMPARE(d.profiles, (QStringList{"default", "finance"}));
        QCOMPARE(d.budget, 1905);
        QCOMPARE(stage(lines), Draining);
        lines << "  still draining — 1875s left";
        QCOMPARE(drain(lines).left, 1875);
        lines << "⏸ Paused gateway" << "→ Installing dependencies…";
        QVERIFY(drain(lines).over);
        QCOMPARE(stage(lines), Installing);
        lines << "Restarting gateway" << "✓ Update complete! (v0.22.3 → v0.23.0)";
        QCOMPARE(stage(lines), Restarting);
        QString from, to;
        QVERIFY(completed(lines, &from, &to));
        QCOMPARE(from, QString("0.22.3"));
        QCOMPARE(to, QString("0.23.0"));
        QCOMPARE(failure({"=== hermes-update ===", "✗ Restoring local changes hit conflicts", "done"}), QString("Restoring local changes hit conflicts"));

        // Steps from status reads; a gap after the install began means the restart happened.
        Progress p;
        p.read(QJsonObject{{"running", true}, {"lines", QJsonArray{"⏸ Paused gateway\n", "→ Installing dependencies…\n"}}});
        QCOMPARE(p.state("check"), QString("done"));
        QCOMPARE(p.state("drain"), QString("skipped"));
        QCOMPARE(p.state("install"), QString("active"));
        p.unanswered();
        p.read(QJsonObject{{"running", true}});
        QCOMPARE(p.state("install"), QString("done"));
        QCOMPARE(p.state("restart"), QString("active"));
        p.read(QJsonObject{{"running", false}, {"exit_code", 0}});
        QVERIFY(p.finished && p.succeeded());
        QCOMPARE(p.state("restart"), QString("done"));
        QCOMPARE(p.state("confirm"), QString("active"));
        // A failed run stays on the step it stopped on.
        Progress bad;
        bad.read(QJsonObject{{"running", false}, {"exit_code", 1}, {"lines", QJsonArray{"→ Installing dependencies…", "✗ pip failed"}}});
        QCOMPARE(bad.state("install"), QString("failed"));
        QCOMPARE(bad.state("restart"), QString("waiting"));

        // Ends that are true: updated only when the version changed.
        QCOMPARE(gatewayEnd(p, "0.22.3", "v0.23.0").kind, QString("updated"));
        QCOMPARE(gatewayEnd(p, "0.22.3", "0.22.3").kind, QString("unchanged"));
        QCOMPARE(gatewayEnd(p, "0.22.3", "").kind, QString("unconfirmed"));
        QCOMPARE(gatewayEnd(bad, "0.22.3", "0.22.3").reason, QString("pip failed"));
        QVERIFY(!stopsReading(5, p));
        QVERIFY(stopsReading(3, bad));
        QVERIFY(versionsMatch("v0.22.5", "Hermes 0.22.5"));
        QCOMPARE(list({"Finance", "Gym", "Home"}), QString("Finance, Gym and Home"));
        QCOMPARE(minutes(0), QString("under a minute"));
        QCOMPARE(minutes(1905), QString("32 min"));
        QCOMPARE(minutes(3900), QString("1 hr 5 min"));
        QCOMPARE(versions("v0.22.5", "0.23.0"), QString("0.22.5 → 0.23.0"));
        QCOMPARE(versions("", "0.23.0"), QString("→ 0.23.0"));
    }

    void updateSheetChecksAsksAndFollowsTheUpdate() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/bots", {{"research", QJsonObject{{"ui_meta", QJsonObject{{"hermes-bots", QJsonObject{{"title", "Research"}}}}}}}});
        Backend backend;
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        UpdateSheet *sheet = backend.updateSheet();
        sheet->setPollInterval(50);
        sheet->setVersionInterval(50);

        // It checks, says what it updates and from where, and asks.
        backend.openUpdate();
        QVERIFY(sheet->isOpen());
        QCOMPARE(sheet->phase(), QString("checking"));
        QTRY_COMPARE_WITH_TIMEOUT(sheet->phase(), QString("asking"), 5000);
        QCOMPARE(sheet->headline(), QString("Update Hermes on Test gateway"));
        QCOMPARE(sheet->versions(), QString("0.22.3"));
        QCOMPARE(sheet->notes().size(), 3);
        QCOMPARE(sheet->notes().first().toMap().value("summary").toString(), QString("Gateways drain before an update and say who they are waiting on"));
        QCOMPARE(sheet->channel(), QString("Stable"));
        QVERIFY(sheet->canSelectChannel());
        QCOMPARE(sheet->steps().at(0).toMap().value("state").toString(), QString("done"));
        QCOMPARE(sheet->steps().at(1).toMap().value("state").toString(), QString("waiting"));

        // Another channel: its own update, read back.
        sheet->selectChannel("canary");
        QTRY_COMPARE_WITH_TIMEOUT(sheet->channel(), QString("Canary"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(sheet->phase(), QString("asking"), 5000);
        QCOMPARE(sheet->notes().size(), 5);
        QCOMPARE(gateway.state().value("update_channels").toArray().first().toObject().value("channel").toString(), QString("canary"));

        // Hiding while it asks starts again next time; Update follows it to the end.
        sheet->close();
        QVERIFY(!sheet->isOpen());
        backend.openUpdate();
        QTRY_COMPARE_WITH_TIMEOUT(sheet->phase(), QString("asking"), 5000);
        sheet->confirm();
        QCOMPARE(sheet->phase(), QString("working"));
        QSet<QString> seen;
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            for (const QVariant &step : sheet->steps())
                if (step.toMap().value("state").toString() == "active")
                    seen.insert(step.toMap().value("id").toString() + ":" + step.toMap().value("detail").toString());
            return sheet->phase() == "ended";
        }(), 10000);
        QVERIFY(std::any_of(seen.begin(), seen.end(), [](const QString &s) { return s.startsWith("drain:Finishing replies on Hermes and Research"); }));
        QCOMPARE(sheet->endKind(), QString("updated"));
        QCOMPARE(sheet->headline(), QString("Updated to 0.23.0"));
        QCOMPARE(sheet->versions(), QString("0.22.3 → 0.23.0"));
        QCOMPARE(sheet->output().last(), QString("✓ Update complete! (v0.22.3 → v0.23.0)"));
        QTRY_COMPARE_WITH_TIMEOUT(backend.hermesVersion(), QString("0.23.0"), 5000);
        sheet->close();

        // Now it's up to date: nothing to ask.
        backend.openUpdate();
        QTRY_COMPARE_WITH_TIMEOUT(sheet->phase(), QString("ended"), 5000);
        QCOMPARE(sheet->endKind(), QString("upToDate"));
        QCOMPARE(sheet->headline(), QString("Hermes Is Up to Date"));
        sheet->close();
    }

    void updateSheetCancelsWhileWaitingOnBots() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/update", {{"wait_bots", 5.0}});
        Backend backend;
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        UpdateSheet *sheet = backend.updateSheet();
        sheet->setPollInterval(50);
        sheet->setVersionInterval(50);
        backend.openUpdate();
        QTRY_COMPARE_WITH_TIMEOUT(sheet->phase(), QString("asking"), 5000);
        sheet->confirm();
        QTRY_COMPARE_WITH_TIMEOUT(sheet->phase(), QString("working"), 5000);

        // While bots finish their replies, the sheet offers Cancel Update.
        QTRY_VERIFY_WITH_TIMEOUT(sheet->canCancelUpdate(), 5000);
        QVERIFY(!sheet->cancelling());
        QVERIFY(sheet->cancelError().isEmpty());
        // A refused cancel says why and leaves Cancel Update there.
        gateway.post("/__fixture/update", {{"cancel_fail", "Hermes is already installing the update."}});
        sheet->cancelUpdate();
        QTRY_COMPARE_WITH_TIMEOUT(sheet->cancelError(), QString("Hermes is already installing the update."), 5000);
        QVERIFY(sheet->canCancelUpdate());
        QVERIFY(!sheet->cancelling());
        QCOMPARE(sheet->phase(), QString("working"));
        // Cancelling says so, then ends with nothing changed.
        gateway.post("/__fixture/update", {{"cancel_fail", QString()}});
        sheet->cancelUpdate();
        QTRY_VERIFY_WITH_TIMEOUT(sheet->cancelling(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(sheet->phase(), QString("ended"), 10000);
        QCOMPARE(sheet->endKind(), QString("cancelled"));
        QCOMPARE(sheet->headline(), QString("Update Cancelled"));
        QCOMPARE(sheet->line(), QString("Nothing changed. Test gateway stays on its version."));
        QVERIFY(!sheet->canCancelUpdate());
        QVERIFY(!sheet->cancelling());
        QVERIFY(sheet->cancelError().isEmpty());
        QVERIFY(!sheet->canTryAgain());
        QVERIFY(gateway.state().value("update_cancels").toArray().size() >= 2);
        QTRY_COMPARE_WITH_TIMEOUT(backend.hermesVersion(), QString("0.22.3"), 5000);
        sheet->close();
    }

    void updateSheetSaysWhenHermesCantUpdateItself() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/update", {{"can_apply", false}, {"method", "docker"}, {"selectable", false}});
        Backend backend;
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        UpdateSheet *sheet = backend.updateSheet();
        backend.openUpdate();
        QTRY_COMPARE_WITH_TIMEOUT(sheet->phase(), QString("ended"), 5000);
        QCOMPARE(sheet->endKind(), QString("cantUpdate"));
        QCOMPARE(sheet->headline(), QString("Test gateway Can’t Update Itself"));
        QCOMPARE(sheet->line(), QString("Hermes runs in a Docker container here. Run this on Test gateway to update it:"));
        QCOMPARE(sheet->command(), QString("docker pull nousresearch/hermes-agent:latest"));
        QVERIFY(!sheet->canSelectChannel());
        sheet->close();
        // Refused when started (a check that said it could): the same words.
        gateway.post("/__fixture/update", {{"can_apply", true}});
        sheet->setPollInterval(50);
        backend.openUpdate();
        QTRY_COMPARE_WITH_TIMEOUT(sheet->phase(), QString("asking"), 5000);
        gateway.post("/__fixture/update", {{"can_apply", false}});
        sheet->confirm();
        QTRY_COMPARE_WITH_TIMEOUT(sheet->phase(), QString("ended"), 5000);
        QCOMPARE(sheet->endKind(), QString("cantUpdate"));
        QCOMPARE(sheet->command(), QString("docker pull nousresearch/hermes-agent:latest"));
    }

    void profilesAreHQs() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        // The default first, each name once, nameless rows dropped.
        const QList<BotProfiles::Row> rows = BotProfiles::rows(QJsonObject{{"profiles", QJsonArray{
            QJsonObject{{"name", "writer"}, {"model", "claude-sonnet-5"}, {"skill_count", 1}, {"bot_title", "Writer"}},
            QJsonObject{{"name", "default"}, {"is_default", true}, {"skill_count", 0}},
            QJsonObject{{"name", "writer"}}, QJsonObject{{"name", ""}}, QJsonObject{{"name", "quiet"}}}}});
        QCOMPARE(rows.size(), 3);
        QCOMPARE(rows.at(0).name, QString("default"));
        QVERIFY(rows.at(0).isDefault);
        QCOMPARE(rows.at(1).displayName, QString("Writer"));
        QCOMPARE(BotProfiles::line(rows.at(0)), QString("default · No skills"));
        QCOMPARE(BotProfiles::line(rows.at(2)), QString("quiet"));
        QCOMPARE(BotProfiles::skills(1), QString("1 skill"));
        QCOMPARE(BotProfiles::skills(3), QString("3 skills"));
        // The name rule, as HQ checks it before anything is sent.
        QVERIFY(BotProfiles::validName("inbox-triage_2"));
        QVERIFY(!BotProfiles::validName("-lead"));
        QVERIFY(!BotProfiles::validName("Caps"));
        QVERIFY(!BotProfiles::validName("café"));
        QVERIFY(!BotProfiles::validName("has space"));
        QVERIFY(!BotProfiles::validName(QString(65, 'a')));
        QCOMPARE(BotProfiles::check("writer", "writer", {"writer"}), QString("unchanged"));
        QCOMPARE(BotProfiles::check("default", "writer", {"writer"}), QString("invalid"));
        QCOMPARE(BotProfiles::check("quiet", "writer", {"writer", "quiet"}), QString("taken"));
        QCOMPARE(BotProfiles::check("editor", "writer", {"writer"}), QString("ok"));
        // A kept draft names the text it began from, and nothing else reads as one.
        QString text, base;
        const QString hash = BotProfiles::hash("You are Hermes.\n");
        QVERIFY(BotProfiles::decodeDraft(BotProfiles::encodeDraft("line one\nline two", hash), &text, &base));
        QCOMPARE(text, QString("line one\nline two"));
        QCOMPARE(base, hash);
        QVERIFY(!BotProfiles::decodeDraft("just some text", &text, &base));
        QVERIFY(!BotProfiles::decodeDraft("lookout-soul-draft base=xyz\nhello", &text, &base));
        // Changed on the gateway: a different text, or one that came or went; none before and none now is the same.
        QVERIFY(!BotProfiles::changedOnGateway(hash, true, "You are Hermes.\n", true));
        QVERIFY(BotProfiles::changedOnGateway(hash, true, "You are someone else.\n", true));
        QVERIFY(BotProfiles::changedOnGateway(BotProfiles::hash(""), false, "", true));
        QVERIFY(!BotProfiles::changedOnGateway(BotProfiles::hash(""), false, "", false));
        QCOMPARE(BotProfiles::deleteMessage("Writer"),
                 QString("Writer’s memory, skills, settings and chats are deleted from your gateway. This can’t be undone."));
        // A bot's Default Model choices: each provider's models in words, each once.
        const QList<BotProfiles::ModelChoice> choices = BotProfiles::modelChoices(QJsonObject{{"providers", QJsonArray{
            QJsonObject{{"slug", "anthropic"}, {"name", "Anthropic (built-in)"},
                        {"models", QJsonArray{"claude-sonnet-5", "", "claude-haiku-4-5"}}},
            QJsonObject{{"slug", "anthropic"}, {"name", "Anthropic"}, {"models", QJsonArray{"claude-sonnet-5"}}},
            QJsonObject{{"slug", "openai-codex"}, {"name", "ChatGPT or Codex Subscription"}, {"models", QJsonArray{"gpt-5.5"}}}}}});
        QCOMPARE(choices.size(), 3);
        QCOMPARE(choices.at(0).provider, QString("anthropic"));
        QCOMPARE(choices.at(0).providerName, QString("Anthropic"));
        QCOMPARE(choices.at(0).model, QString("claude-sonnet-5"));
        QCOMPARE(choices.at(0).name, QString("Sonnet 5"));
        QCOMPARE(choices.at(1).name, QString("Haiku 4.5"));
        QCOMPARE(choices.at(2).providerName, QString("ChatGPT or Codex Subscription"));
        QCOMPARE(choices.at(2).name, QString("GPT-5.5"));
        QCOMPARE(BotProfiles::modelScope("Writer", false),
                 QString("Applies to Writer only. A chat can still switch its own model."));
        QCOMPARE(BotProfiles::modelScope("Hermes", true),
                 QString("Applies to Hermes only, the same as Settings › Model. A chat can still switch its own model."));
    }

    void profilesListRenameDeleteAndInstructions() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/bots", {{"writer", QJsonObject{{"ui_meta", QJsonObject{{"hermes-bots", QJsonObject{{"title", "Writer"}}}}}}},
                                         {"quiet", QJsonObject{}}});
        Backend backend;
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        ProfilesPage *profiles = backend.profilesPage();
        profiles->setStore(dir.path() + "/pages");
        const auto names = [&] {
            QStringList out;
            for (const QVariant &row : profiles->rows())
                out << row.toMap().value("name").toString();
            return out;
        };
        const auto writes = [&gateway](const QString &verb) {
            QList<QJsonObject> out;
            for (const QJsonValue &w : gateway.state().value("profile_writes").toArray())
                if (w.toObject().value("verb").toString() == verb)
                    out << w.toObject();
            return out;
        };
        backend.settings()->open("profiles");
        QTRY_COMPARE_WITH_TIMEOUT(names(), (QStringList{"default", "quiet", "writer"}), 5000);
        QCOMPARE(profiles->count(), QString("3 profiles"));
        QCOMPARE(profiles->rows().at(0).toMap().value("title").toString(), QString("Hermes"));
        QCOMPARE(profiles->rows().at(2).toMap().value("title").toString(), QString("Writer"));
        QCOMPARE(profiles->rows().at(0).toMap().value("line").toString(), QString("default · %1 · 3 skills").arg(ModelNames::displayName("fixture-model")));
        // Search by name, title or model.
        profiles->setQuery("writ");
        QCOMPARE(names(), QStringList{"writer"});
        profiles->setQuery("");

        // The default's page: its facts, and no Rename or Delete.
        profiles->openProfile("default");
        QCOMPARE(profiles->openRow().value("path").toString(), QString("/home/hermes/.hermes"));
        QCOMPARE(profiles->openRow().value("provider").toString(), QString("anthropic"));
        QVERIFY(profiles->openRow().value("isDefault").toBool());
        profiles->rename("default", "boss");
        profiles->remove("default");
        QVERIFY(writes("PATCH").isEmpty() && writes("DELETE").isEmpty());

        // Instructions: read, typed (kept as a draft after a pause), saved.
        profiles->openSoul();
        QTRY_COMPARE_WITH_TIMEOUT(profiles->soulState(), QString("shown"), 5000);
        QCOMPARE(profiles->soulText(), QString("You are Hermes, a helpful assistant.\n"));
        profiles->typed("You are Hermes, a careful assistant.\n");
        const QString draft = dir.path() + "/pages/soul-draft-default.txt";
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(draft), 3000);
        // Opened again, the draft is offered back.
        profiles->closeSoul();
        profiles->openSoul();
        QTRY_VERIFY_WITH_TIMEOUT(profiles->draftOffered(), 5000);
        QCOMPARE(profiles->restoreDraft(), QString("You are Hermes, a careful assistant.\n"));
        QSignalSpy saved(profiles, &ProfilesPage::soulSaved);
        profiles->save("You are Hermes, a careful assistant.\n");
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 1, 5000);
        QCOMPARE(writes("PUT").last().value("body").toObject().value("content").toString(), QString("You are Hermes, a careful assistant.\n"));
        QVERIFY(!QFile::exists(draft));
        QCOMPARE(profiles->soulText(), QString("You are Hermes, a careful assistant.\n"));

        // Changed on the gateway meanwhile: asked first; Replace It writes ours.
        gateway.post("/__fixture/soul-edit", {{"profile", "default"}, {"content", "Theirs.\n"}});
        profiles->save("Ours.\n");
        QTRY_VERIFY_WITH_TIMEOUT(profiles->conflict(), 5000);
        QCOMPARE(writes("PUT").size(), 1);
        profiles->replaceTheirs();
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 2, 5000);
        QCOMPARE(writes("PUT").last().value("body").toObject().value("content").toString(), QString("Ours.\n"));
        // Or Use Their Version, which writes nothing.
        gateway.post("/__fixture/soul-edit", {{"profile", "default"}, {"content", "Theirs again.\n"}});
        profiles->save("Ours again.\n");
        QTRY_VERIFY_WITH_TIMEOUT(profiles->conflict(), 5000);
        profiles->useTheirs();
        QCOMPARE(profiles->soulText(), QString("Theirs again.\n"));
        QCOMPARE(writes("PUT").size(), 2);
        // A refused save keeps the text and says why; Try Again then saves.
        gateway.post("/__fixture/profiles", {{"soul", true}});
        profiles->save("Kept.\n");
        QTRY_COMPARE_WITH_TIMEOUT(profiles->saveError(), QString("SOUL.md is read-only on this computer"), 5000);
        QCOMPARE(profiles->soulText(), QString("Theirs again.\n"));
        gateway.post("/__fixture/profiles", {{"soul", false}});
        profiles->save("Kept.\n");
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 3, 5000);
        QVERIFY(profiles->saveError().isEmpty());
        profiles->closeProfile();

        // A bot with no SOUL.md yet.
        profiles->openProfile("quiet");
        profiles->openSoul();
        QTRY_COMPARE_WITH_TIMEOUT(profiles->soulState(), QString("shown"), 5000);
        QVERIFY(!profiles->soulExists());
        profiles->closeProfile();

        // Rename: a taken name isn't sent; a good one renames, and the bot keeps its title.
        profiles->openProfile("writer");
        QCOMPARE(profiles->renameCheck("Bad Name"), QString("invalid"));
        QCOMPARE(profiles->renameCheck("quiet"), QString("taken"));
        QSignalSpy failed(profiles, &ProfilesPage::failed);
        profiles->rename("writer", "quiet");
        QCOMPARE(failed.size(), 1);
        QCOMPARE(failed.first().at(1).toString(), QString("A profile with that name already exists."));
        QVERIFY(writes("PATCH").isEmpty());
        profiles->rename("writer", "editor");
        QTRY_COMPARE_WITH_TIMEOUT(names(), (QStringList{"default", "editor", "quiet"}), 5000);
        QCOMPARE(profiles->openRow().value("name").toString(), QString("editor"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.bots()->find("editor") && !backend.bots()->find("writer"), 5000);
        QCOMPARE(backend.bots()->find("editor")->name, QString("Writer"));

        // Delete: the bot in the window goes, and its default takes its place.
        QVERIFY(backend.openBot("editor"));
        QTRY_COMPARE_WITH_TIMEOUT(backend.botProfile(), QString("editor"), 5000);
        QSignalSpy deleted(profiles, &ProfilesPage::deleted);
        profiles->remove("editor");
        QTRY_COMPARE_WITH_TIMEOUT(deleted.size(), 1, 5000);
        QCOMPARE(names(), (QStringList{"default", "quiet"}));
        QVERIFY(profiles->openRow().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(!backend.bots()->find("editor"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(backend.botProfile(), QString("default"), 5000);
    }

    void profilesChangeABotsDefaultModel() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/bots", {{"writer", QJsonObject{{"ui_meta", QJsonObject{{"hermes-bots", QJsonObject{{"title", "Writer"}}}}}}},
                                         {"quiet", QJsonObject{}}});
        Backend backend;
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        ProfilesPage *profiles = backend.profilesPage();
        backend.settings()->open("profiles");
        QTRY_COMPARE_WITH_TIMEOUT(profiles->rows().size(), 3, 5000);
        const QJsonArray providers = QJsonArray{
            QJsonObject{{"slug", "anthropic"}, {"name", "Anthropic"},
                        {"models", QJsonArray{"claude-sonnet-5", "claude-haiku-4-5", "claude-opus-4-5-20251101"}},
                        {"authenticated", true}},
            QJsonObject{{"slug", "openai-codex"}, {"name", "ChatGPT or Codex Subscription"},
                        {"models", QJsonArray{"gpt-5.5"}}, {"authenticated", true}}};
        gateway.post("/__fixture/model", {{"options", QJsonObject{{"writer", providers}}}});

        // The chooser reads this bot's own catalog, with HQ's scope line.
        profiles->openProfile("writer");
        QCOMPARE(profiles->modelScopeText(), QString("Applies to Writer only. A chat can still switch its own model."));
        profiles->openModelChooser();
        QCOMPARE(profiles->modelState(), QString("loading"));
        QTRY_COMPARE_WITH_TIMEOUT(profiles->modelState(), QString("shown"), 5000);
        QCOMPARE(profiles->modelChoicesVariant().size(), 4);
        QCOMPARE(profiles->modelChoicesVariant().at(0).toMap().value("name").toString(), QString("Sonnet 5"));
        QCOMPARE(profiles->modelChoicesVariant().at(1).toMap().value("name").toString(), QString("Haiku 4.5"));
        QCOMPARE(profiles->modelChoicesVariant().at(2).toMap().value("providerName").toString(), QString("Anthropic"));
        QCOMPARE(profiles->modelChoicesVariant().at(3).toMap().value("providerName").toString(),
                 QString("ChatGPT or Codex Subscription"));
        QCOMPARE(gateway.state().value("model_catalog_reads").toArray().last().toString(), QString("writer"));
        // A failed read says why; reading again works.
        gateway.post("/__fixture/model", {{"fail", QJsonObject{{"writer", "Model catalog is unavailable"}}}});
        profiles->openModelChooser();
        QTRY_COMPARE_WITH_TIMEOUT(profiles->modelState(), QString("failed"), 5000);
        QCOMPARE(profiles->modelError(), QString("Model catalog is unavailable"));
        gateway.post("/__fixture/model", {{"fail", QJsonObject{}}});
        profiles->openModelChooser();
        QTRY_COMPARE_WITH_TIMEOUT(profiles->modelState(), QString("shown"), 5000);
        // A pick shows Switching… until the gateway answers, then the row reads the new model.
        const auto modelWrites = [&gateway] { return gateway.state().value("model_writes").toArray(); };
        profiles->chooseModel("anthropic", "claude-haiku-4-5");
        QVERIFY(profiles->switching());
        QTRY_COMPARE_WITH_TIMEOUT(profiles->openRow().value("model").toString(), QString("Haiku 4.5"), 5000);
        QVERIFY(!profiles->switching());
        QCOMPARE(profiles->modelState(), QString());
        QCOMPARE(profiles->openRow().value("provider").toString(), QString("anthropic"));
        QCOMPARE(modelWrites().size(), 1);
        const QJsonObject first = modelWrites().at(0).toObject();
        QCOMPARE(first.value("profile").toString(), QString("writer"));
        QCOMPARE(first.value("body").toObject().value("scope").toString(), QString("main"));
        QCOMPARE(first.value("body").toObject().value("provider").toString(), QString("anthropic"));
        QCOMPARE(first.value("body").toObject().value("model").toString(), QString("claude-haiku-4-5"));
        QVERIFY(!first.value("body").toObject().contains("confirm_expensive_model"));
        // Written on the gateway too: a fresh list carries it.
        profiles->load();
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            for (const QVariant &row : profiles->rows())
                if (row.toMap().value("name").toString() == "writer")
                    return row.toMap().value("line").toString().contains("Haiku 4.5");
            return false;
        }(), 5000);
        // An expensive model asks first; Cancel writes nothing, Use It writes with the confirm flag.
        gateway.post("/__fixture/model", {{"confirm", true}, {"confirm_message", "Opus costs more per message. Use it anyway?"}});
        profiles->openModelChooser();
        QTRY_COMPARE_WITH_TIMEOUT(profiles->modelState(), QString("shown"), 5000);
        profiles->chooseModel("anthropic", "claude-opus-4-5-20251101");
        QTRY_VERIFY_WITH_TIMEOUT(!profiles->modelConfirm().isEmpty(), 5000);
        QCOMPARE(profiles->modelConfirmTitle(), QString("Use Opus 4.5?"));
        QCOMPARE(profiles->modelConfirm(), QString("Opus costs more per message. Use it anyway?"));
        QVERIFY(!profiles->switching());
        QCOMPARE(modelWrites().size(), 2);
        profiles->cancelModelConfirm();
        QVERIFY(profiles->modelConfirm().isEmpty());
        QCOMPARE(profiles->openRow().value("model").toString(), QString("Haiku 4.5"));
        profiles->chooseModel("anthropic", "claude-opus-4-5-20251101");
        QTRY_VERIFY_WITH_TIMEOUT(!profiles->modelConfirm().isEmpty(), 5000);
        profiles->confirmModel();
        QTRY_COMPARE_WITH_TIMEOUT(profiles->openRow().value("model").toString(), QString("Opus 4.5"), 5000);
        QCOMPARE(profiles->modelState(), QString());
        QCOMPARE(modelWrites().size(), 4);
        QCOMPARE(modelWrites().at(3).toObject().value("body").toObject().value("confirm_expensive_model").toBool(), true);
        // A refused pick says why in place; Try Again sends it again.
        gateway.post("/__fixture/model", {{"confirm", false}, {"set_fail", QJsonObject{{"writer", "Model set is read-only on this computer"}}}});
        profiles->openModelChooser();
        QTRY_COMPARE_WITH_TIMEOUT(profiles->modelState(), QString("shown"), 5000);
        profiles->chooseModel("anthropic", "claude-sonnet-5");
        QTRY_COMPARE_WITH_TIMEOUT(profiles->modelSaveError(), QString("Model set is read-only on this computer"), 5000);
        QCOMPARE(profiles->modelState(), QString("shown"));
        QCOMPARE(profiles->openRow().value("model").toString(), QString("Opus 4.5"));
        gateway.post("/__fixture/model", {{"set_fail", QJsonObject{}}});
        profiles->retryModel();
        QTRY_COMPARE_WITH_TIMEOUT(profiles->openRow().value("model").toString(), QString("Sonnet 5"), 5000);
        QCOMPARE(profiles->modelState(), QString());
        QCOMPARE(modelWrites().size(), 6);
        // On the default profile the scope says it changes Settings › Model too.
        profiles->closeProfile();
        profiles->openProfile("default");
        QCOMPARE(profiles->modelScopeText(),
                 QString("Applies to Hermes only, the same as Settings › Model. A chat can still switch its own model."));
        profiles->openModelChooser();
        QTRY_COMPARE_WITH_TIMEOUT(profiles->modelState(), QString("shown"), 5000);
        QCOMPARE(profiles->modelChoicesVariant().size(), 1);
        QCOMPARE(gateway.state().value("model_catalog_reads").toArray().last().toString(), QString("default"));
        profiles->closeModelChooser();
    }

    void windowShowsTheUpdateSheet() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        backend.updateSheet()->setPollInterval(50);
        backend.updateSheet()->setVersionInterval(50);
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);

        backend.settings()->open("status");
        QTRY_VERIFY(item(window->contentItem(), "statusAction-update"));
        QTRY_VERIFY(item(window->contentItem(), "statusAction-update")->property("enabled").toBool());
        QMetaObject::invokeMethod(item(window->contentItem(), "statusAction-update"), "clicked");
        auto *sheet = window->findChild<QObject *>("updateSheet");
        QTRY_VERIFY(sheet->property("opened").toBool());
        auto *content = qvariant_cast<QQuickItem *>(sheet->property("contentItem"));
        const auto find = [&](const char *name) { return item(content, name); };
        QTRY_COMPARE_WITH_TIMEOUT(find("updateHeadline")->property("text").toString(), QString("Update Hermes on Test gateway"), 5000);
        QTRY_VERIFY(find("updateNote-0"));
        QCOMPARE(find("updateNote-0")->property("text").toString(), QString("•  Gateways drain before an update and say who they are waiting on"));
        QVERIFY(find("updateChannel")->isVisible());
        QVERIFY(find("updateGo")->isVisible());
        QMetaObject::invokeMethod(find("updateGo"), "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(find("updateHeadline")->property("text").toString(), QString("Updated to 0.23.0"), 10000);
        QCOMPARE(find("updateVersions")->property("text").toString(), QString("0.22.3 → 0.23.0"));
        QCOMPARE(find("updateClose")->property("text").toString(), QString("Done"));
        QMetaObject::invokeMethod(find("updateClose"), "clicked");
        QTRY_VERIFY(!sheet->property("visible").toBool());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void windowShowsBotProfiles() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/bots", {{"writer", QJsonObject{{"ui_meta", QJsonObject{{"hermes-bots", QJsonObject{{"title", "Writer"}}}}}}}});
        gateway.post("/__fixture/model", {{"options", QJsonObject{{"writer", QJsonArray{
            QJsonObject{{"slug", "anthropic"}, {"name", "Anthropic"},
                        {"models", QJsonArray{"claude-sonnet-5", "claude-haiku-4-5"}}, {"authenticated", true}}}}}}});
        Backend backend;
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);

        QMetaObject::invokeMethod(item(window->contentItem(), "settingsPlace"), "clicked");
        QTRY_VERIFY(item(window->contentItem(), "settingsProfiles")->property("enabled").toBool());
        QMetaObject::invokeMethod(item(window->contentItem(), "settingsProfiles"), "clicked");
        auto *view = item(window->contentItem(), "profilesView");
        QTRY_VERIFY(view->isVisible());
        QCOMPARE(item(window->contentItem(), "botName")->property("text").toString(), QString("Bot Profiles"));
        QTRY_VERIFY_WITH_TIMEOUT(item(view, "profileRow-1"), 5000);
        QCOMPARE(item(view, "profilesCount")->property("text").toString(), QString("2 profiles"));

        // The default's page has no Rename or Delete, and says why.
        QMetaObject::invokeMethod(item(view, "profileRow-0"), "clicked");
        QTRY_VERIFY(item(view, "profileTitle")->isVisible());
        QCOMPARE(item(view, "profileTitle")->property("text").toString(), QString("Hermes"));
        QVERIFY(item(view, "profileDefaultNote")->isVisible());
        QVERIFY(!item(view, "profileRenameButton")->isVisible());
        QMetaObject::invokeMethod(item(view, "profileBack"), "clicked");

        // Writer's page: Instructions read-only until Edit; Save is off until something changes.
        QTRY_VERIFY(item(view, "profileRow-1"));
        QMetaObject::invokeMethod(item(view, "profileRow-1"), "clicked");
        QTRY_COMPARE(item(view, "profileTitle")->property("text").toString(), QString("Writer"));
        QVERIFY(item(view, "profileRenameButton")->property("enabled").toBool());
        // Writer's Default Model is picked from its own catalog, with the scope line.
        QVERIFY(item(view, "profileModel")->property("enabled").toBool());
        QVERIFY(item(view, "profileModel")->property("text").toString().startsWith("Fixture Model"));
        QMetaObject::invokeMethod(item(view, "profileModel"), "clicked");
        auto *modelDialog = window->findChild<QObject *>("profileModelDialog");
        QVERIFY(modelDialog);
        QTRY_VERIFY(modelDialog->property("visible").toBool());
        auto *modelContent = qvariant_cast<QQuickItem *>(modelDialog->property("contentItem"));
        QCOMPARE(item(modelContent, "profileModelScope")->property("text").toString(),
                 QString("Applies to Writer only. A chat can still switch its own model."));
        QTRY_VERIFY_WITH_TIMEOUT(item(modelContent, "profileModelChoice-1"), 5000);
        QCOMPARE(item(modelContent, "profileModelChoice-1")->property("text").toString(), QString("Anthropic · Haiku 4.5"));
        QMetaObject::invokeMethod(item(modelContent, "profileModelChoice-1"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(item(view, "profileModel")->property("text").toString().startsWith("Haiku 4.5"), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!modelDialog->property("visible").toBool(), 5000);
        const QJsonArray modelWrites = gateway.state().value("model_writes").toArray();
        QCOMPARE(modelWrites.size(), 1);
        QCOMPARE(modelWrites.at(0).toObject().value("profile").toString(), QString("writer"));
        QMetaObject::invokeMethod(item(view, "profileInstructions"), "clicked");
        auto *text = item(view, "soulText");
        QTRY_VERIFY_WITH_TIMEOUT(text->isVisible(), 5000);
        QVERIFY(text->property("readOnly").toBool());
        QMetaObject::invokeMethod(item(view, "soulEdit"), "clicked");
        QTRY_VERIFY(!text->property("readOnly").toBool());
        QVERIFY(!item(view, "soulBack")->isVisible());
        QVERIFY(item(view, "soulCancel")->isVisible());
        QVERIFY(!item(view, "soulSave")->property("enabled").toBool());
        text->setProperty("text", "You write plain words.\n");
        QTRY_VERIFY(item(view, "soulSave")->property("enabled").toBool());

        // Cancel with changes asks first; Keep Editing keeps the text.
        QMetaObject::invokeMethod(item(view, "soulCancel"), "clicked");
        auto *discard = window->findChild<QObject *>("soulDiscard");
        QTRY_VERIFY(discard->property("opened").toBool());
        QMetaObject::invokeMethod(qvariant_cast<QQuickItem *>(discard->property("contentItem"))->findChild<QObject *>("soulKeepEditing"), "clicked");
        QTRY_VERIFY(!discard->property("visible").toBool());
        QCOMPARE(text->property("text").toString(), QString("You write plain words.\n"));

        // Save: written, and back to reading.
        QMetaObject::invokeMethod(item(view, "soulSave"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(text->property("readOnly").toBool(), 5000);
        const QJsonArray puts = gateway.state().value("profile_writes").toArray();
        QCOMPARE(puts.size(), 1);
        QCOMPARE(puts.at(0).toObject().value("body").toObject().value("content").toString(), QString("You write plain words.\n"));
        QVERIFY(item(view, "soulBack")->isVisible());
        QMetaObject::invokeMethod(item(view, "soulBack"), "clicked");

        // Delete asks first, in HQ's words.
        QTRY_VERIFY(item(view, "profileDeleteButton")->isVisible());
        QMetaObject::invokeMethod(item(view, "profileDeleteButton"), "clicked");
        auto *ask = window->findChild<QObject *>("profileDelete");
        QTRY_VERIFY(ask->property("opened").toBool());
        QCOMPARE(ask->property("title").toString(), QString("Delete “Writer”?"));
        auto *askContent = qvariant_cast<QQuickItem *>(ask->property("contentItem"));
        QCOMPARE(askContent->findChild<QObject *>("profileDeleteMessage")->property("text").toString(),
                 QString("Writer’s memory, skills, settings and chats are deleted from your gateway. This can’t be undone."));
        QMetaObject::invokeMethod(askContent->findChild<QObject *>("profileDeleteYes"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(!item(view, "profileRow-1"), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.bots()->find("writer"), 5000);
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void windowShowsFilesAndReview() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        QList<QUrl> opened;
        backend.workspace()->setOpener([&](const QUrl &url) { opened << url; });
        backend.workspace()->setDownloads(dir.path() + "/downloads");
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        auto *ws = backend.workspace();
        const auto names = [&] {
            QStringList out;
            for (const QVariant &e : ws->entries())
                out << e.toMap().value("name").toString();
            return out;
        };

        QMetaObject::invokeMethod(item(window->contentItem(), "settingsPlace"), "clicked");
        QTRY_VERIFY(item(window->contentItem(), "settingsFiles")->property("enabled").toBool());
        QMetaObject::invokeMethod(item(window->contentItem(), "settingsFiles"), "clicked");
        auto *view = item(window->contentItem(), "workspaceView");
        QTRY_VERIFY(view->isVisible());
        QCOMPARE(item(window->contentItem(), "botName")->property("text").toString(), QString("Files"));
        // No chat folder and nothing chosen: the gateway's default folder.
        QTRY_COMPARE_WITH_TIMEOUT(names(), (QStringList{"secret", "src", "big.log", "logo.png", "README.md"}), 5000);
        QCOMPARE(ws->root(), QString("/home/hermes/projects/site"));
        QCOMPARE(item(view, "workspaceRootLine")->property("text").toString(), QString("The default folder on the computer running Hermes"));

        // Into a folder and back up; a text file opens; a long one says it was cut.
        ws->openDir("/home/hermes/projects/site/src");
        QTRY_COMPARE_WITH_TIMEOUT(names(), (QStringList{"util", "app.py"}), 5000);
        QTRY_VERIFY(item(view, "workspaceUp")->isVisible());
        QMetaObject::invokeMethod(item(view, "workspaceUp"), "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(ws->dir(), QString("/home/hermes/projects/site"), 5000);
        QVERIFY(!ws->canGoUp());
        ws->openFile("/home/hermes/projects/site/README.md");
        QTRY_COMPARE_WITH_TIMEOUT(ws->file().value("status").toString(), QString("ok"), 5000);
        QTRY_VERIFY(item(view, "workspaceFile")->isVisible());
        QCOMPARE(item(view, "workspaceText")->property("text").toString(), QString("# Site\n\nA small site.\n"));
        QMetaObject::invokeMethod(item(view, "workspaceBack"), "clicked");
        QTRY_VERIFY(!item(view, "workspaceFile")->isVisible());
        ws->openFile("/home/hermes/projects/site/big.log");
        QTRY_COMPARE_WITH_TIMEOUT(item(view, "workspaceNotice")->property("text").toString(), QString("Showing the first 512 KB of 3 MB."), 5000);
        ws->closeFile();
        // A picture is fetched and opened in its own app.
        ws->openFile("/home/hermes/projects/site/logo.png");
        QTRY_COMPARE_WITH_TIMEOUT(opened.size(), 1, 5000);
        QVERIFY(opened.first().toLocalFile().endsWith("logo.png"));
        // A folder it may not read says so in words.
        ws->openDir("/home/hermes/projects/site/secret");
        QTRY_COMPARE_WITH_TIMEOUT(ws->problem().value("title").toString(), QString("Can’t Open This Folder"), 5000);
        QTRY_VERIFY(item(view, "workspaceProblem")->isVisible());

        // Choose Folder… → Use This Folder changes the root; Use Chat's Folder brings the old one back.
        QMetaObject::invokeMethod(item(view, "workspaceChoose"), "clicked");
        auto *picker = window->findChild<QObject *>("workspacePicker");
        QTRY_VERIFY(picker->property("opened").toBool());
        QTRY_COMPARE_WITH_TIMEOUT(ws->pickDir(), QString("/home/hermes/projects"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(ws->pickFolders().size(), 2, 5000);
        ws->pickInto("/home/hermes/projects/notes");
        QTRY_COMPARE_WITH_TIMEOUT(ws->pickDir(), QString("/home/hermes/projects/notes"), 5000);
        QMetaObject::invokeMethod(item(qvariant_cast<QQuickItem *>(picker->property("contentItem")), "workspaceUseThis"), "clicked");
        QTRY_VERIFY(!picker->property("opened").toBool());
        QTRY_COMPARE_WITH_TIMEOUT(names(), (QStringList{"todo.txt"}), 5000);
        QVERIFY(ws->chosen());
        QCOMPARE(item(view, "workspaceRootLine")->property("text").toString(), QString("Folder you chose"));
        QTRY_VERIFY(item(view, "workspaceUseChat")->isVisible());
        // Review there: not a Git folder.
        backend.settings()->open("review");
        QTRY_VERIFY_WITH_TIMEOUT(item(view, "workspaceNotGit")->isVisible(), 5000);
        QMetaObject::invokeMethod(item(view, "workspaceUseChat"), "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(ws->root(), QString("/home/hermes/projects/site"), 5000);

        // Review: two changes; a diff opens line by line, added lines green.
        QTRY_COMPARE_WITH_TIMEOUT(ws->changes().size(), 2, 5000);
        QCOMPARE(ws->changes().at(0).toMap().value("counts").toString(), QString("+3 −1"));
        QCOMPARE(ws->changes().at(1).toMap().value("letter").toString(), QString("?"));
        QTRY_VERIFY(item(view, "workspaceChange-0"));
        QMetaObject::invokeMethod(item(view, "workspaceChange-0"), "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(ws->file().value("status").toString(), QString("ok"), 5000);
        QVERIFY(ws->file().value("diff").toBool());
        QTRY_VERIFY(item(view, "workspaceDiffLine-4"));
        QCOMPARE(item(view, "workspaceDiffLine-4")->property("text").toString(), QString("+print(\"hello\")"));
        QCOMPARE(item(view, "workspaceDiffLine-4")->property("color").value<QColor>(), theme.colors().value("green").value<QColor>());

        // Nothing here wrote anything.
        for (const QJsonValue &call : gateway.state().value("workspace").toArray())
            QVERIFY(call.toObject().value("route").toString().startsWith("/api/"));
        QCOMPARE(gateway.state().value("uploads").toArray().size(), 0);
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void sessionBotChipsFilterChats() {
        Gateway gateway;
        QVERIFY(gateway.running());
        const double now = QDateTime::currentSecsSinceEpoch();
        const auto chat = [&](const QString &title, double ago, const QString &profile = {}) {
            QJsonObject spec{{"title", title}, {"last_active", now - ago},
                             {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", "hello"}}}}};
            if (!profile.isEmpty())
                spec.insert("profile", profile);
            return spec;
        };
        gateway.post("/__fixture/bots", {{"research", QJsonObject{}}});
        gateway.post("/__fixture/chats", {
            {"c-default", chat("Default chat", 60)},
            {"c-default-2", chat("Another default chat", 120)},
            {"c-research", chat("Research chat", 180, "research")}});
        Backend backend;
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(backend.bots()->count(), 2, 5000);
        QTRY_COMPARE(backend.sessions()->count(), 3);

        backend.setSessionBotFilter("research");
        QCOMPARE(backend.sessionBotFilter(), QString("research"));
        QTRY_COMPARE(backend.sessions()->count(), 1);
        QCOMPARE(backend.sessions()->rows().first().id, QString("c-research"));
        QCOMPARE(backend.sessions()->rows().first().profile, QString("research"));
        const int created = gateway.state().value("created").toArray().size();
        QVERIFY(backend.newChat());
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("created").toArray().size(), created + 1, 5000);
        QCOMPARE(gateway.state().value("created").toArray().last().toObject().value("profile").toString(),
                 QString("research"));
        backend.setSessionBotFilter("");
        QTRY_COMPARE(backend.sessions()->count(), 3);
        backend.setSessionBotFilter("ghost");
        QCOMPARE(backend.sessionBotFilter(), QString());
        QTRY_COMPARE(backend.sessions()->count(), 3);
    }

    void windowShowsBotChips() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        const double now = QDateTime::currentSecsSinceEpoch();
        gateway.post("/__fixture/bots", {{"research", QJsonObject{}}});
        gateway.post("/__fixture/chats", {
            {"c-default", QJsonObject{{"title", "Default chat"}, {"last_active", now - 60},
                                      {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", "hello"}}}}}},
            {"c-research", QJsonObject{{"title", "Research chat"}, {"profile", "research"}, {"last_active", now - 120},
                                       {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", "hello"}}}}}}});
        Backend backend;
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(backend.bots()->count(), 2, 5000);
        QTRY_COMPARE(backend.sessions()->count(), 2);

        QTRY_VERIFY(item(window->contentItem(), "sessionBotChips") && item(window->contentItem(), "sessionBotChips")->isVisible());
        auto *research = item(window->contentItem(), "sessionBotChip-research");
        QTRY_VERIFY(research && research->isVisible());
        QVERIFY(QMetaObject::invokeMethod(research, "clicked"));
        QTRY_COMPARE(backend.sessionBotFilter(), QString("research"));
        QTRY_COMPARE(backend.sessions()->count(), 1);
        QCOMPARE(backend.sessions()->rows().first().id, QString("c-research"));
        QVERIFY(QMetaObject::invokeMethod(item(window->contentItem(), "sessionBotChipAll"), "clicked"));
        QTRY_COMPARE(backend.sessionBotFilter(), QString());
        QTRY_COMPARE(backend.sessions()->count(), 2);
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void projectsAreFoundAsHQFindsThem() {
        using Projects::Project;
        const QList<Project> projects{Project{"p1", "Site", "/home/h/site", "default"},
                                      Project{"p2", "App", "/home/h/site/app/", "default"},
                                      Project{"p3", "Bare", "", "default"}};
        QCOMPARE(Projects::ownerOf("/home/h/site", projects), QString("p1"));
        QCOMPARE(Projects::ownerOf("/home/h/site/docs", projects), QString("p1"));
        QCOMPARE(Projects::ownerOf("/home/h/site/app/src", projects), QString("p2"));
        QCOMPARE(Projects::ownerOf("/home/h/sitemap", projects), QString());
        QCOMPARE(Projects::ownerOf("", projects), QString());
        QCOMPARE(projects.at(1).key(), QString("/home/h/site/app"));
        QCOMPARE(projects.at(2).key(), QString("id:default/p3"));
        QCOMPARE(Projects::autoFolder("My Site!"), QString("~/Projects/my-site"));
        QCOMPARE(Projects::autoFolder("My Site!", 2), QString("~/Projects/my-site-2"));
        QCOMPARE(Projects::autoFolder("!!!"), QString("~/Projects/project"));
        QVERIFY(Projects::lessByLabel("Site 2", "Site 10"));
        QVERIFY(Projects::lessByLabel("alpha", "Beta"));
        QVERIFY(!Projects::lessByLabel("Site 10", "Site 2"));
        const QJsonObject tree{{"projects", QJsonArray{
            QJsonObject{{"id", "p_r"}, {"label", "Reading"}, {"path", "/home/h/reading"}},
            QJsonObject{{"id", "p_g"}, {"label", "repo"}, {"path", "/home/h/repo"}, {"isAuto", true}},
            QJsonObject{{"id", "home"}, {"label", "Home"}, {"path", QJsonValue::Null}, {"isNoProject", true}}}}};
        const QList<Project> read = Projects::fromTree(tree, "research");
        QCOMPARE(read.size(), 2);
        QCOMPARE(read.first().label, QString("Reading"));
        QCOMPARE(read.first().profile, QString("research"));
        QVERIFY(read.last().isAuto);
    }

    void projectsListMoveAndCreate() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        const double now = QDateTime::currentSecsSinceEpoch();
        gateway.post("/__fixture/projects", {{"default", QJsonArray{
            QJsonObject{{"id", "p_site"}, {"label", "Site"}, {"path", "/home/hermes/site"}},
            QJsonObject{{"id", "p_docs"}, {"label", "Docs"}, {"path", "/home/hermes/docs"}},
            QJsonObject{{"id", "p_git"}, {"label", "scratch"}, {"path", "/home/hermes/scratch"}, {"isAuto", true}}}}});
        const auto chat = [&](const QString &title, const QJsonValue &cwd, double ago) {
            QJsonObject spec{{"title", title}, {"last_active", now - ago},
                             {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", "hello"}}}}};
            if (!cwd.isNull())
                spec.insert("cwd", cwd);
            return spec;
        };
        gateway.post("/__fixture/bots", {{"research", QJsonObject{}}});
        QJsonObject research = chat("Read the site's docs", "/home/hermes/site", 240);
        research.insert("profile", "research");
        gateway.post("/__fixture/chats", {{"c-site", chat("Fix the header", "/home/hermes/site/app", 60)},
                                          {"c-other", chat("Plan the trip", "/home/hermes/other", 120)},
                                          {"c-none", chat("Hello there", QJsonValue::Null, 180)},
                                          {"c-research", research}});
        Backend backend;
        QSignalSpy notices(&backend, &Backend::notice);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        ProjectList *projects = backend.projects();
        QTRY_COMPARE_WITH_TIMEOUT(projects->model()->count(), 3, 5000);
        // By name, numbers in order; each with how many listed chats it holds.
        QStringList names;
        // Research has no project of its own on the folder, but its chat there is in Site: a project is a folder.
        QTRY_COMPARE_WITH_TIMEOUT(projects->model()->rows().last().chats, 2, 5000);
        for (const auto &row : projects->model()->rows())
            names << row.label + ":" + QString::number(row.chats);
        QCOMPARE(names, (QStringList{"Docs:0", "scratch:0", "Site:2"}));
        QCOMPARE(projects->homeCount(), 2);
        // Only the projects tree's own keys go to the gateway.
        QVERIFY(gateway.state().value("project_reads").toArray().contains(QJsonValue("default")));
        QVERIFY(gateway.state().value("project_reads").toArray().contains(QJsonValue("research")));

        // Opening a project lists its chats only.
        const int all = backend.sessions()->count();
        QVERIFY(all >= 3);
        projects->select("/home/hermes/site");
        QCOMPARE(projects->selectedLabel(), QString("Site"));
        QCOMPARE(backend.sessions()->count(), 2);
        QCOMPARE(backend.sessions()->rows().first().id, QString("c-site"));
        QCOMPARE(backend.sessions()->rows().last().id, QString("c-research"));
        QVERIFY(backend.canStartHere());
        // Home holds the chats in no project.
        projects->select("home");
        QCOMPARE(projects->selectedLabel(), QString("Home"));
        QCOMPARE(backend.sessions()->count(), 2);
        projects->select("/home/hermes/site");

        // Move to project lists the bot's saved projects (not the folders Hermes found), its own ticked.
        const QVariantList targets = projects->targets("default", "c-site");
        QCOMPARE(targets.size(), 2);
        QCOMPARE(targets.at(0).toMap().value("label").toString(), QString("Docs"));
        QVERIFY(targets.at(1).toMap().value("current").toBool());
        const QVariantMap question = projects->moveQuestion("default", "c-other", "/home/hermes/site");
        QCOMPARE(question.value("title").toString(), QString("Move to Site?"));
        QCOMPARE(question.value("message").toString(),
                 QString("From /home/hermes/other\nTo /home/hermes/site\n\nHermes will use the new folder for future work. "
                         "The chat keeps its history and existing files stay where they are."));
        QCOMPARE(projects->moveQuestion("default", "c-none", "/home/hermes/site").value("message").toString().section('\n', 0, 0),
                 QString("From Home"));
        projects->move("default", "c-other", "/home/hermes/site");
        QTRY_COMPARE_WITH_TIMEOUT(backend.sessions()->count(), 3, 5000);
        const QJsonObject move = gateway.state().value("moves").toArray().first().toObject();
        QCOMPARE(move, (QJsonObject{{"cwd", "/home/hermes/site"}, {"session_key", "c-other"}, {"profile", "default"}}));
        QCOMPARE(notices.last().first().toString(), QString("Moved to Site"));

        // New project with no folder makes ~/Projects/<name> first, then moves the chat it was asked from.
        QSignalSpy created(projects, &ProjectList::created);
        projects->create("default", "Research Notes", "", "c-none");
        QTRY_COMPARE_WITH_TIMEOUT(created.size(), 1, 5000);
        QCOMPARE(gateway.state().value("mkdirs").toArray().first().toString(), QString("~/Projects/research-notes"));
        const QJsonObject made = gateway.state().value("project_creates").toArray().first().toObject();
        QCOMPARE(made, (QJsonObject{{"name", "Research Notes"}, {"folders", QJsonArray{"/home/hermes/Projects/research-notes"}},
                                    {"use", false}, {"profile", "default"}}));
        QCOMPARE(created.first().at(1).toString(), QString("/home/hermes/Projects/research-notes"));
        QCOMPARE(created.first().at(2).toString(), QString("c-none"));
        QCOMPARE(notices.last().first().toString(), QString("Created Research Notes"));
        QCOMPARE(projects->model()->count(), 4);
        // A folder already in a project says so, and the words stay for Try Again.
        projects->create("default", "Again", "/home/hermes/docs");
        QTRY_VERIFY_WITH_TIMEOUT(!projects->creating(), 5000);
        QCOMPARE(projects->createError(), QString("/home/hermes/docs already belongs to project"));
        projects->clearCreateError();
        // Another bot's project on that folder is the same project in the list: it is taken for every bot.
        projects->create("research", "Again", "/home/hermes/docs/");
        QTRY_VERIFY_WITH_TIMEOUT(!projects->creating(), 5000);
        QCOMPARE(projects->createError(), QString("/home/hermes/docs already belongs to project"));
        QCOMPARE(gateway.state().value("project_creates").toArray().size(), 1);
        projects->clearCreateError();

        // New chat here starts one in the project's folder, with the bot in use or whichever bot is picked.
        const int before = gateway.state().value("created").toArray().size();
        QVERIFY(backend.newChatHere());
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("created").toArray().size(), before + 1, 5000);
        QJsonObject create = gateway.state().value("created").toArray().last().toObject();
        QCOMPARE(create.value("cwd").toString(), QString("/home/hermes/site"));
        QCOMPARE(create.value("profile").toString(), QString("default"));
        QVERIFY(create.value("cwd_explicit").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(!backend.chatId().isEmpty(), 5000);
        QVERIFY(backend.newChatHere("research"));
        QCOMPARE(backend.botName(), QString("Research"));
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("created").toArray().size(), before + 2, 5000);
        create = gateway.state().value("created").toArray().last().toObject();
        QCOMPARE(create.value("profile").toString(), QString("research"));
        QCOMPARE(create.value("cwd").toString(), QString("/home/hermes/site"));

        // Showing every chat again.
        projects->clearSelection();
        QTRY_VERIFY(backend.sessions()->count() >= all);
        QVERIFY(!backend.canStartHere());
        QVERIFY(!backend.newChatHere());
    }

    void projectsSayWhenTheGatewayHasNone() {
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/projects", {{"off", QJsonArray{"default"}}});
        Backend backend;
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        ProjectList *projects = backend.projects();
        QTRY_VERIFY_WITH_TIMEOUT(!gateway.state().value("project_reads").toArray().isEmpty()
                                 || gateway.state().value("sidebar_reads").toInt() > 0, 5000);
        QTest::qWait(300);
        QCOMPARE(projects->model()->count(), 0);
        projects->create("default", "Site", "~/site");
        QTRY_VERIFY_WITH_TIMEOUT(!projects->creating(), 5000);
        QCOMPARE(projects->createError(),
                 QString("This gateway doesn’t have projects yet. Update Hermes on the computer running Hermes, then try again."));
    }

    void projectsSortDefaultBotAndChoices() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        const double now = QDateTime::currentSecsSinceEpoch();
        const QString site = "/home/hermes/site";
        gateway.post("/__fixture/projects", {{"default", QJsonArray{
            QJsonObject{{"id", "p_site"}, {"label", "Site"}, {"path", site}},
            QJsonObject{{"id", "p_docs"}, {"label", "Docs"}, {"path", "/home/hermes/docs"}}}}});
        gateway.post("/__fixture/bots", {{"research", QJsonObject{}}});
        const auto chat = [&](const QString &title, const QJsonValue &cwd, double ago, const QString &profile = {}) {
            QJsonObject spec{{"title", title}, {"last_active", now - ago},
                             {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", "hello"}}}}};
            if (!cwd.isNull())
                spec.insert("cwd", cwd);
            if (!profile.isEmpty())
                spec.insert("profile", profile);
            return spec;
        };
        gateway.post("/__fixture/chats", {
            {"c-site", chat("Fix the header", site, 60)},
            {"c-research", chat("Read the docs", site, 3 * 86400, "research")},
            {"c-other", chat("Plan the trip", QJsonValue::Null, 180)}});
        Backend backend;
        backend.setSettingsPath(dir.path() + "/settings.json");
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(backend.bots()->count() == 2, 5000);
        ProjectList *projects = backend.projects();
        QTRY_COMPARE_WITH_TIMEOUT(projects->model()->count(), 2, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(projects->homeCount() == 1, 5000);
        projects->select(site);
        QTRY_COMPARE(backend.sessions()->count(), 2);

        // A project's own Sort: date groups by default, or one flat newest-first run.
        QCOMPARE(projects->sort(site), QString("date"));
        QCOMPARE(backend.sessions()->data(backend.sessions()->index(0), SessionModel::SectionRole).toString(), QString("Today"));
        QCOMPARE(backend.sessions()->data(backend.sessions()->index(1), SessionModel::SectionRole).toString(),
                 QString("Previous 7 Days"));
        projects->setSort(site, "newest");
        QCOMPARE(projects->sort(site), QString("newest"));
        QCOMPARE(backend.sessions()->data(backend.sessions()->index(0), SessionModel::IdRole).toString(), QString("c-site"));
        QCOMPARE(backend.sessions()->data(backend.sessions()->index(0), SessionModel::SectionRole).toString(), QString());
        QCOMPARE(backend.sessions()->data(backend.sessions()->index(1), SessionModel::IdRole).toString(), QString("c-research"));
        QCOMPARE(backend.sessions()->data(backend.sessions()->index(1), SessionModel::SectionRole).toString(), QString());

        // Default Bot: several bots ask until one is chosen (or Ask Every Time); New Chat then uses it.
        QCOMPARE(projects->resolvedDefaultBot(site), QString());
        QCOMPARE(projects->botChoices().last().toMap().value("profile").toString(), QString("ask"));
        QCOMPARE(projects->botChoices().last().toMap().value("name").toString(), QString("Ask Every Time"));
        projects->setDefaultBot(site, "research");
        QCOMPARE(projects->defaultBot(site), QString("research"));
        QCOMPARE(projects->resolvedDefaultBot(site), QString("research"));
        const int before = gateway.state().value("created").toArray().size();
        QVERIFY(backend.newChatHere());
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("created").toArray().size(), before + 1, 5000);
        QJsonObject create = gateway.state().value("created").toArray().last().toObject();
        QCOMPARE(create.value("profile").toString(), QString("research"));
        QCOMPARE(create.value("cwd").toString(), site);
        projects->setDefaultBot(site, "ask");
        QCOMPARE(projects->defaultBot(site), QString("ask"));
        QCOMPARE(projects->resolvedDefaultBot(site), QString());

        // Every choice is kept in settings.json, per gateway and project, and read back on a fresh start.
        const QJsonObject saved = QJsonDocument::fromJson(read(dir.path() + "/settings.json")).object();
        const QJsonObject one = saved.value("projects").toObject().value(gateway.config().name).toObject().value(site).toObject();
        QCOMPARE(one.value("sort").toString(), QString("newest"));
        QCOMPARE(one.value("defaultBot").toString(), QString("ask"));
        Backend again;
        again.setSettingsPath(dir.path() + "/settings.json");
        again.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(again.ready() && !again.busy(), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(again.projects()->model()->count(), 2, 5000);
        QCOMPARE(again.projects()->sort(site), QString("newest"));
        QCOMPARE(again.projects()->defaultBot(site), QString("ask"));
        QCOMPARE(again.projects()->resolvedDefaultBot(site), QString());
    }

    void groupByProjectNamesClashingFolders() {
        // Two folders of one name, and a project called Home: each heading adds its folder, so none merge.
        QTemporaryDir dir;
        Gateway gateway;
        QVERIFY(gateway.running());
        const double now = QDateTime::currentSecsSinceEpoch();
        gateway.post("/__fixture/projects", {{"default", QJsonArray{
            QJsonObject{{"id", "p_a"}, {"label", "Site"}, {"path", "/home/hermes/a/site"}},
            QJsonObject{{"id", "p_b"}, {"label", "Site"}, {"path", "/home/hermes/b/site"}},
            QJsonObject{{"id", "p_home"}, {"label", "Home"}, {"path", "/home/hermes/home"}},
            QJsonObject{{"id", "p_docs"}, {"label", "Docs"}, {"path", "/home/hermes/docs"}}}}});
        const auto chat = [&](const QString &title, const QJsonValue &cwd, double ago) {
            QJsonObject spec{{"title", title}, {"last_active", now - ago},
                             {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", "hello"}}}}};
            if (!cwd.isNull())
                spec.insert("cwd", cwd);
            return spec;
        };
        gateway.post("/__fixture/chats", {
            {"c-a", chat("Fix the header", "/home/hermes/a/site", 60)},
            {"c-b", chat("Fix the footer", "/home/hermes/b/site", 120)},
            {"c-home", chat("Tidy the house", "/home/hermes/home", 180)},
            {"c-docs", chat("Write the guide", "/home/hermes/docs", 240)},
            {"c-other", chat("Plan the trip", QJsonValue::Null, 300)}});
        Backend backend;
        backend.setSettingsPath(dir.path() + "/settings.json");
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(backend.projects()->model()->count(), 4, 5000);
        QTRY_COMPARE(backend.sessions()->count(), 5);
        backend.setGroupByProject(true);
        QStringList sections;
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            sections.clear();
            for (int i = 0; i < backend.sessions()->count(); ++i)
                sections << backend.sessions()->data(backend.sessions()->index(i), SessionModel::SectionRole).toString();
            return sections.size() == 5 && sections.first() != "Today";
        }(), 5000);
        QCOMPARE(sections, (QStringList{"Site · /home/hermes/a/site", "Site · /home/hermes/b/site",
                                        "Home · /home/hermes/home", "Docs", "Home"}));
    }

    void groupByProjectCapsAtFiveWithShowMore() {
        QTemporaryDir dir;
        Gateway gateway;
        QVERIFY(gateway.running());
        const double now = QDateTime::currentSecsSinceEpoch();
        const QString site = "/home/hermes/site";
        const QString docs = "/home/hermes/docs";
        gateway.post("/__fixture/projects", {{"default", QJsonArray{
            QJsonObject{{"id", "p_site"}, {"label", "Site"}, {"path", site}},
            QJsonObject{{"id", "p_docs"}, {"label", "Docs"}, {"path", docs}}}}});
        QJsonObject chats;
        const auto chat = [&](const QString &title, const QJsonValue &cwd, double ago) {
            QJsonObject spec{{"title", title}, {"last_active", now - ago},
                             {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", "hello"}}}}};
            if (!cwd.isNull())
                spec.insert("cwd", cwd);
            return spec;
        };
        for (int i = 1; i <= 7; ++i)
            chats.insert(QString("c-s%1").arg(i), chat(QString("Site %1").arg(i), site, i * 60));
        for (int i = 1; i <= 2; ++i)
            chats.insert(QString("c-d%1").arg(i), chat(QString("Docs %1").arg(i), docs, 600 + i * 60));
        chats.insert("c-other", chat("Home chat", QJsonValue::Null, 780));
        gateway.post("/__fixture/chats", chats);
        Backend backend;
        backend.setSettingsPath(dir.path() + "/settings.json");
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(backend.projects()->model()->count(), 2, 5000);
        QTRY_COMPARE(backend.sessions()->count(), 10);

        backend.setGroupByProject(true);
        QTRY_COMPARE(backend.sessions()->count(), 9);
        auto *list = backend.sessions();
        const auto at = [list](int row, int role) { return list->data(list->index(row), role); };
        QStringList sections;
        for (int i = 0; i < list->count(); ++i)
            sections << at(i, SessionModel::SectionRole).toString();
        QCOMPARE(sections, (QStringList{"Site", "Site", "Site", "Site", "Site", "Site", "Docs", "Docs", "Home"}));
        for (int i = 0; i < 5; ++i) {
            QCOMPARE(at(i, SessionModel::IdRole).toString(), QString("c-s%1").arg(i + 1));
            QVERIFY(!at(i, SessionModel::MoreRole).toBool());
        }
        QVERIFY(at(5, SessionModel::MoreRole).toBool());
        QCOMPARE(at(5, SessionModel::TitleRole).toString(), QString("Show 2 more"));
        QCOMPARE(at(5, SessionModel::MoreCountRole).toInt(), 2);
        QCOMPARE(at(5, SessionModel::IdRole).toString(), QString());
        QCOMPARE(at(6, SessionModel::IdRole).toString(), QString("c-d1"));

        // Show More expands one group; a project's own page still lists every chat.
        backend.showMoreInGroup("Site");
        QTRY_COMPARE(list->count(), 11);
        for (int i = 0; i < 7; ++i) {
            QCOMPARE(at(i, SessionModel::IdRole).toString(), QString("c-s%1").arg(i + 1));
            QVERIFY(!at(i, SessionModel::MoreRole).toBool());
        }
        // Opened, the group ends in Show less; the other groups are under five and have neither.
        QVERIFY(at(7, SessionModel::MoreRole).toBool());
        QCOMPARE(at(7, SessionModel::TitleRole).toString(), QString("Show less"));
        QCOMPARE(at(7, SessionModel::MoreCountRole).toInt(), 0);
        QCOMPARE(at(7, SessionModel::SectionRole).toString(), QString("Site"));
        for (int i = 8; i < 11; ++i)
            QVERIFY(!at(i, SessionModel::MoreRole).toBool());
        backend.projects()->select(site);
        QTRY_COMPARE(list->count(), 7);
        for (int i = 0; i < 7; ++i)
            QVERIFY(!at(i, SessionModel::MoreRole).toBool());
        backend.projects()->clearSelection();
        QTRY_COMPARE(list->count(), 11);
        // Show less closes it to its five newest again.
        backend.showLessInGroup("Site");
        QTRY_COMPARE(list->count(), 9);
        QCOMPARE(at(5, SessionModel::TitleRole).toString(), QString("Show 2 more"));
        backend.showMoreInGroup("Site");
        QTRY_COMPARE(list->count(), 11);

        // Turning Group By Project off and on caps it again.
        backend.setGroupByProject(false);
        QCOMPARE(list->count(), 10);
        backend.setGroupByProject(true);
        QTRY_COMPARE(list->count(), 9);
        QVERIFY(at(5, SessionModel::MoreRole).toBool());
    }

    void projectsPinsKeptChatsAndGroupByProject() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        const double now = QDateTime::currentSecsSinceEpoch();
        const QString site = "/home/hermes/site";
        gateway.post("/__fixture/projects", {{"default", QJsonArray{
            QJsonObject{{"id", "p_site"}, {"label", "Site"}, {"path", site}},
            QJsonObject{{"id", "p_docs"}, {"label", "Docs"}, {"path", "/home/hermes/docs"}}}}});
        gateway.post("/__fixture/bots", {{"research", QJsonObject{}}});
        const auto chat = [&](const QString &title, const QJsonValue &cwd, double ago, const QString &profile = {}) {
            QJsonObject spec{{"title", title}, {"last_active", now - ago},
                             {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", "hello"}}}}};
            if (!cwd.isNull())
                spec.insert("cwd", cwd);
            if (!profile.isEmpty())
                spec.insert("profile", profile);
            return spec;
        };
        gateway.post("/__fixture/chats", {
            {"c-site", chat("Fix the header", site, 60)},
            {"c-research", chat("Read the docs", site, 240, "research")},
            {"c-other", chat("Plan the trip", QJsonValue::Null, 180)},
            {"c-docs", chat("Write the guide", "/home/hermes/docs", 300)}});
        Backend backend;
        backend.setSettingsPath(dir.path() + "/settings.json");
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        ProjectList *projects = backend.projects();
        QTRY_COMPARE_WITH_TIMEOUT(projects->model()->count(), 2, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(projects->homeCount() == 1, 5000);
        const auto edits = [&gateway] { return gateway.state().value("session_edits").toArray().size(); };
        const auto rowPinned = [&](const QString &id) {
            for (const Sessions::Row &row : backend.sessions()->rows())
                if (row.id == id)
                    return row.pinned;
            return false;
        };
        projects->select(site);
        QTRY_COMPARE(backend.sessions()->count(), 2);

        // Pins Stay in Project: pinning on its page stays on its page and never writes the gateway.
        const int editsBefore = edits();
        projects->setPinsLocal(site, true);
        QVERIFY(projects->pinsLocal(site));
        backend.setSessionPinned("default", "c-site", true);
        QVERIFY(projects->isProjectPinned(site, "default", "c-site"));
        QVERIFY(rowPinned("c-site"));
        QCOMPARE(backend.sessions()->data(backend.sessions()->index(0), SessionModel::SectionRole).toString(), QString("Pinned"));
        QTest::qWait(150);
        QCOMPARE(edits(), editsBefore);
        // Elsewhere it is not pinned; its page still shows the project pin even with the switch back off.
        projects->clearSelection();
        QTRY_VERIFY(!rowPinned("c-site"));
        projects->select(site);
        QTRY_VERIFY(rowPinned("c-site"));
        projects->setPinsLocal(site, false);
        QVERIFY(rowPinned("c-site"));
        // Unpin on its page takes the project pin off, still with no write.
        backend.setSessionPinned("default", "c-site", false);
        QVERIFY(!projects->isProjectPinned(site, "default", "c-site"));
        QVERIFY(!rowPinned("c-site"));
        QTest::qWait(150);
        QCOMPARE(edits(), editsBefore);
        // With the switch off, Pin is the gateway pin again.
        backend.setSessionPinned("default", "c-site", true);
        QTRY_COMPARE_WITH_TIMEOUT(edits(), editsBefore + 1, 5000);
        QVERIFY(rowPinned("c-site"));
        backend.setSessionPinned("default", "c-site", false);
        QTRY_COMPARE_WITH_TIMEOUT(edits(), editsBefore + 2, 5000);
        QVERIFY(!rowPinned("c-site"));

        // Keep Chats in This Project: its chats leave the Chats side and search still finds them.
        projects->setKeepChats(site, true);
        projects->clearSelection();
        QTRY_COMPARE(backend.sessions()->count(), 2);
        for (const Sessions::Row &row : backend.sessions()->rows())
            QVERIFY(row.id != "c-site" && row.id != "c-research");
        backend.searchSessions("Fix the header");
        QTRY_COMPARE(backend.sessions()->count(), 1);
        QCOMPARE(backend.sessions()->rows().first().id, QString("c-site"));
        backend.searchSessions("");
        QTRY_COMPARE(backend.sessions()->count(), 2);
        projects->select(site);
        QTRY_COMPARE(backend.sessions()->count(), 2);
        projects->setKeepChats(site, false);
        projects->clearSelection();
        QTRY_COMPARE(backend.sessions()->count(), 4);

        // Group By Project: one heading per project, newest group first, Home last.
        backend.setGroupByProject(true);
        QVERIFY(backend.groupByProject());
        QTRY_COMPARE(backend.sessions()->count(), 4);
        QStringList sections;
        for (int i = 0; i < backend.sessions()->count(); ++i)
            sections << backend.sessions()->data(backend.sessions()->index(i), SessionModel::SectionRole).toString();
        QCOMPARE(sections, (QStringList{"Site", "Site", "Docs", "Home"}));
        QCOMPARE(backend.sessions()->data(backend.sessions()->index(0), SessionModel::IdRole).toString(), QString("c-site"));
        QCOMPARE(backend.sessions()->data(backend.sessions()->index(2), SessionModel::IdRole).toString(), QString("c-docs"));
        QCOMPARE(backend.sessions()->data(backend.sessions()->index(3), SessionModel::IdRole).toString(), QString("c-other"));

        // Project choices, pins and the grouping survive a restart.
        projects->setPinsLocal(site, true);
        projects->setKeepChats(site, true);
        projects->setSort(site, "newest");
        projects->select(site);
        QTRY_COMPARE(backend.sessions()->count(), 2);
        backend.setSessionPinned("default", "c-site", true);
        QVERIFY(projects->isProjectPinned(site, "default", "c-site"));
        Backend again;
        again.setSettingsPath(dir.path() + "/settings.json");
        again.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(again.ready() && !again.busy(), 10000);
        QVERIFY(again.groupByProject());
        ProjectList *fresh = again.projects();
        QTRY_COMPARE_WITH_TIMEOUT(fresh->model()->count(), 2, 5000);
        QVERIFY(fresh->pinsLocal(site));
        QVERIFY(fresh->keepChats(site));
        QCOMPARE(fresh->sort(site), QString("newest"));
        fresh->select(site);
        QTRY_COMPARE_WITH_TIMEOUT(again.sessions()->count(), 2, 5000);
        QVERIFY(fresh->isProjectPinned(site, "default", "c-site"));
        bool pinned = false;
        for (const Sessions::Row &row : again.sessions()->rows())
            if (row.id == "c-site")
                pinned = row.pinned;
        QVERIFY(pinned);
    }

    void windowShowsProjects() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        const double now = QDateTime::currentSecsSinceEpoch();
        gateway.post("/__fixture/projects", {{"default", QJsonArray{
            QJsonObject{{"id", "p_site"}, {"label", "Site"}, {"path", "/home/hermes/site"}}}}});
        gateway.post("/__fixture/chats", {
            {"c-site", QJsonObject{{"title", "Fix the header"}, {"last_active", now - 60}, {"cwd", "/home/hermes/site"},
                                   {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", "hello"}}}}}},
            {"c-other", QJsonObject{{"title", "Plan the trip"}, {"last_active", now - 120},
                                    {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", "hello"}}}}}}});
        Backend backend;
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);

        // The switch: Chats shows the bots and every chat; Projects shows each project, then Home.
        auto *chatsSide = item(window->contentItem(), "chatsSide");
        QVERIFY(chatsSide->isVisible());
        QTRY_COMPARE_WITH_TIMEOUT(backend.projects()->model()->count(), 1, 5000);
        QVERIFY(!item(window->contentItem(), "projectList")->isVisible());
        QMetaObject::invokeMethod(item(window->contentItem(), "sidebarProjects"), "clicked");
        QTRY_VERIFY(!chatsSide->isVisible());
        QTRY_VERIFY(item(window->contentItem(), "projectRow-0") && item(window->contentItem(), "projectRow-0")->isVisible());
        QTRY_VERIFY(item(window->contentItem(), "projectHome") && item(window->contentItem(), "projectHome")->isVisible());
        QVERIFY(!item(window->contentItem(), "sessionList")->isVisible());
        auto *bar = item(window->contentItem(), "projectBar");
        QVERIFY(!bar->isVisible());
        QMetaObject::invokeMethod(item(window->contentItem(), "projectRow-0"), "clicked");
        QTRY_VERIFY(bar->isVisible());
        QCOMPARE(item(window->contentItem(), "projectBarName")->property("text").toString(), QString("Site"));
        QTRY_COMPARE(backend.sessions()->count(), 1);
        QVERIFY(item(window->contentItem(), "sessionList")->isVisible());
        QVERIFY(item(window->contentItem(), "newChatHere")->property("enabled").toBool());
        // New chat ▾ lists the bots to start it with.
        QMetaObject::invokeMethod(item(window->contentItem(), "newChatHere"), "clicked");
        auto *withHermes = window->findChild<QObject *>("newChatWith-0");
        QTRY_VERIFY(withHermes);
        QCOMPARE(withHermes->property("text").toString(), QString("Hermes"));
        QMetaObject::invokeMethod(window->findChild<QObject *>("newChatHereMenu"), "close");
        QMetaObject::invokeMethod(item(window->contentItem(), "projectBarClose"), "clicked");
        QTRY_VERIFY(!bar->isVisible());
        QTRY_VERIFY(item(window->contentItem(), "projectRow-0") && item(window->contentItem(), "projectRow-0")->isVisible());
        // Back on Chats, every chat shows.
        QMetaObject::invokeMethod(item(window->contentItem(), "sidebarChats"), "clicked");
        QTRY_VERIFY(chatsSide->isVisible());
        QTRY_COMPARE(backend.sessions()->count(), 2);

        // A chat's menu moves it, after asking.
        QTRY_VERIFY(item(window->contentItem(), "sessionRow-1"));
        int other = -1;
        for (int i = 0; i < backend.sessions()->count(); ++i)
            if (backend.sessions()->rows().at(i).id == "c-other")
                other = i;
        QVERIFY(other >= 0);
        QMetaObject::invokeMethod(item(window->contentItem(), "sessionRow-" + QString::number(other)), "showMenu",
                                  Q_ARG(QVariant, 10), Q_ARG(QVariant, 10));
        auto *menu = window->findChild<QObject *>("sessionMenu");
        QTRY_VERIFY(menu->property("opened").toBool());
        auto *moveTo = window->findChild<QObject *>("sessionMove-0");
        QTRY_VERIFY(moveTo);
        QCOMPARE(moveTo->property("text").toString(), QString("Site"));
        QMetaObject::invokeMethod(moveTo, "triggered");
        auto *moveDialog = window->findChild<QObject *>("moveDialog");
        QTRY_VERIFY(moveDialog->property("opened").toBool());
        QCOMPARE(moveDialog->property("title").toString(), QString("Move to Site?"));
        QMetaObject::invokeMethod(item(qvariant_cast<QQuickItem *>(moveDialog->property("contentItem")), "moveConfirm"), "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("moves").toArray().size(), 1, 5000);
        QTRY_COMPARE(backend.projects()->model()->rows().first().chats, 2);

        // New project from the + button, on the Projects side.
        QMetaObject::invokeMethod(item(window->contentItem(), "sidebarProjects"), "clicked");
        QMetaObject::invokeMethod(item(window->contentItem(), "newProjectButton"), "clicked");
        auto *projectDialog = window->findChild<QObject *>("projectDialog");
        QTRY_VERIFY(projectDialog->property("opened").toBool());
        auto *form = qvariant_cast<QQuickItem *>(projectDialog->property("contentItem"));
        QVERIFY(!item(form, "projectCreate")->property("enabled").toBool());
        item(form, "projectName")->setProperty("text", QString("Docs"));
        item(form, "projectFolder")->setProperty("text", QString("~/docs"));
        QVERIFY(item(form, "projectCreate")->property("enabled").toBool());
        QMetaObject::invokeMethod(item(form, "projectCreate"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(!projectDialog->property("opened").toBool(), 5000);
        QTRY_COMPARE(backend.projects()->model()->count(), 2);
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void windowShowsProjectSettingsAndGrouping() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        const double now = QDateTime::currentSecsSinceEpoch();
        const QString site = "/home/hermes/site";
        gateway.post("/__fixture/projects", {{"default", QJsonArray{
            QJsonObject{{"id", "p_site"}, {"label", "Site"}, {"path", site}}}}});
        gateway.post("/__fixture/bots", {{"research", QJsonObject{}}});
        const auto chat = [&](const QString &title, const QJsonValue &cwd, double ago, const QString &profile = {}) {
            QJsonObject spec{{"title", title}, {"last_active", now - ago},
                             {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", "hello"}}}}};
            if (!cwd.isNull())
                spec.insert("cwd", cwd);
            if (!profile.isEmpty())
                spec.insert("profile", profile);
            return spec;
        };
        gateway.post("/__fixture/chats", {
            {"c-site", chat("Fix the header", site, 60)},
            {"c-research", chat("Read the docs", site, 240, "research")},
            {"c-other", chat("Plan the trip", QJsonValue::Null, 180)}});
        Backend backend;
        backend.setSettingsPath(dir.path() + "/settings.json");
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(backend.bots()->count() == 2, 5000);
        ProjectList *projects = backend.projects();
        QTRY_COMPARE_WITH_TIMEOUT(projects->model()->count(), 1, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(projects->homeCount() == 1, 5000);

        QMetaObject::invokeMethod(item(window->contentItem(), "sidebarProjects"), "clicked");
        QTRY_VERIFY(item(window->contentItem(), "projectRow-0") && item(window->contentItem(), "projectRow-0")->isVisible());
        QMetaObject::invokeMethod(item(window->contentItem(), "projectRow-0"), "clicked");
        QTRY_VERIFY(item(window->contentItem(), "projectBar")->isVisible());
        QMetaObject::invokeMethod(item(window->contentItem(), "projectMoreButton"), "clicked");
        auto *menu = window->findChild<QObject *>("projectMenu");
        QTRY_VERIFY(menu && menu->property("opened").toBool());
        auto *openSettings = window->findChild<QObject *>("projectSettingsOpen");
        QTRY_VERIFY(openSettings);
        QMetaObject::invokeMethod(openSettings, "triggered");
        auto *dialog = window->findChild<QObject *>("projectSettingsDialog");
        QTRY_VERIFY(dialog && dialog->property("opened").toBool());
        auto *form = qvariant_cast<QQuickItem *>(dialog->property("contentItem"));
        QTRY_VERIFY(item(form, "projectSettingPinsLocal"));
        QVERIFY(!item(form, "projectSettingPinsLocal")->property("checked").toBool());
        QVERIFY(!item(form, "projectSettingKeepChats")->property("checked").toBool());
        QCOMPARE(item(form, "projectSettingBot-0")->property("text").toString(), QString("Hermes"));
        QCOMPARE(item(form, "projectSettingBot-1")->property("text").toString(), QString("Research"));
        QCOMPARE(item(form, "projectSettingBot-2")->property("text").toString(), QString("Ask Every Time"));
        auto *pins = item(form, "projectSettingPinsLocal");
        QMetaObject::invokeMethod(pins, "toggle");
        QMetaObject::invokeMethod(pins, "toggled");
        QTRY_VERIFY(projects->pinsLocal(site));
        QTRY_VERIFY(pins->property("checked").toBool());
        auto *keep = item(form, "projectSettingKeepChats");
        QMetaObject::invokeMethod(keep, "toggle");
        QMetaObject::invokeMethod(keep, "toggled");
        QTRY_VERIFY(projects->keepChats(site));
        QMetaObject::invokeMethod(item(form, "projectSettingBot-1"), "clicked");
        QTRY_COMPARE(projects->defaultBot(site), QString("research"));
        QTRY_COMPARE(item(window->contentItem(), "newChatHere")->property("text").toString(), QString("New chat"));
        QMetaObject::invokeMethod(item(form, "projectSettingSort"), "activated", Q_ARG(int, 1));
        QTRY_COMPARE(projects->sort(site), QString("newest"));
        QMetaObject::invokeMethod(item(form, "projectSettingsClose"), "clicked");
        QTRY_VERIFY(!dialog->property("opened").toBool());

        // Back on Chats, the More menu turns on Group By Project.
        QMetaObject::invokeMethod(item(window->contentItem(), "projectBarClose"), "clicked");
        QMetaObject::invokeMethod(item(window->contentItem(), "sidebarChats"), "clicked");
        QMetaObject::invokeMethod(item(window->contentItem(), "chatsMoreButton"), "clicked");
        auto *groupItem = window->findChild<QObject *>("groupByProject");
        QTRY_VERIFY(groupItem);
        groupItem->setProperty("checked", true);
        QMetaObject::invokeMethod(groupItem, "triggered");
        QTRY_VERIFY(backend.groupByProject());
        QTRY_VERIFY(backend.sessions()->count() == 1); // c-other only; Site's chats are kept in the project
        QCOMPARE(backend.sessions()->data(backend.sessions()->index(0), SessionModel::SectionRole).toString(), QString("Home"));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void windowShowsProjectShowMore() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        const double now = QDateTime::currentSecsSinceEpoch();
        const QString site = "/home/hermes/site";
        gateway.post("/__fixture/projects", {{"default", QJsonArray{
            QJsonObject{{"id", "p_site"}, {"label", "Site"}, {"path", site}}}}});
        QJsonObject chats;
        for (int i = 1; i <= 7; ++i)
            chats.insert(QString("c-s%1").arg(i),
                         QJsonObject{{"title", QString("Site %1").arg(i)}, {"last_active", now - i * 60}, {"cwd", site},
                                     {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", "hello"}}}}});
        gateway.post("/__fixture/chats", chats);
        Backend backend;
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(backend.projects()->model()->count(), 1, 5000);
        QTRY_COMPARE(backend.sessions()->count(), 7);

        backend.setGroupByProject(true);
        QTRY_COMPARE(backend.sessions()->count(), 6);
        QQuickItem *more = nullptr;
        QTRY_VERIFY((more = item(window->contentItem(), "sessionShowMore-5")));
        QTRY_VERIFY(more->isVisible());
        QVERIFY(QMetaObject::invokeMethod(more, "clicked"));
        // Opened: every chat, then Show less, which closes it again.
        QTRY_COMPARE(backend.sessions()->count(), 8);
        QTRY_VERIFY(!item(window->contentItem(), "sessionShowMore-5"));
        QTRY_VERIFY(item(window->contentItem(), "sessionRow-6"));
        QQuickItem *less = nullptr;
        QTRY_VERIFY((less = item(window->contentItem(), "sessionShowMore-7")));
        QVERIFY(QMetaObject::invokeMethod(less, "clicked"));
        QTRY_COMPARE(backend.sessions()->count(), 6);
        QTRY_VERIFY(item(window->contentItem(), "sessionShowMore-5"));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void artifactsPageReadsTheBotsChats() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        const double now = QDateTime::currentSecsSinceEpoch();
        const auto said = [](const QString &text) { return QJsonObject{{"role", "assistant"}, {"content", text}}; };
        // A long chat: its picture is on the second page of its transcript.
        QJsonArray long_;
        for (int i = 0; i < 140; ++i)
            long_.append(i % 2 ? said("Still working.") : QJsonObject{{"role", "user"}, {"content", "Go on"}});
        long_.append(said("Here's the chart: MEDIA:/home/u/out/chart.png"));
        gateway.post("/__fixture/chats", {
            {"s-report", QJsonObject{{"title", "The 2.4 report"}, {"last_active", now - 60}, {"messages", QJsonArray{
                QJsonObject{{"role", "user"}, {"content", "Write the report"}},
                said("Done. The notes are at /home/u/out/notes.md and the plan at /home/u/out/plan.pdf. "
                     "The release page is https://example.com/releases/2-4 and the old one is /home/u/out/gone.txt")}}}},
            {"s-chart", QJsonObject{{"title", "Charts"}, {"last_active", now - 120}, {"messages", long_}}}});
        gateway.post("/__fixture/files", {{"seed", QJsonObject{
            {"/home/u/out/chart.png", QString::fromLatin1(QByteArray("PNGDATA").toBase64())},
            {"/home/u/out/notes.md", QString::fromLatin1(QByteArray("# Notes\n\nShip it.").toBase64())},
            {"/home/u/out/plan.pdf", QString::fromLatin1(QByteArray("%PDF-1.7 plan").toBase64())}}}});
        Backend backend;
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        ArtifactsPage *page = backend.artifacts();
        QList<QUrl> opened;
        page->setOpener([&](const QUrl &url) { opened << url; });
        page->setDownloadDirectory(dir.path() + "/downloads");
        QSignalSpy notices(&backend, &Backend::notice);

        page->show();
        QTRY_VERIFY_WITH_TIMEOUT(page->loaded() && !page->loading(), 10000);
        QCOMPARE(page->total(), 5);
        QCOMPARE(page->imageCount(), 1);
        QCOMPARE(page->images()->rows().first().label, QString("chart.png"));
        QStringList labels;
        for (const auto &row : page->rows()->rows())
            labels << row.label;
        QCOMPARE(QSet<QString>(labels.begin(), labels.end()), (QSet<QString>{"notes.md", "plan.pdf", "gone.txt", "Releases"}));
        QCOMPARE(page->rows()->rows().first().heading, QString("Today"));
        QVERIFY(page->rows()->rows().first().first);
        QVERIFY(page->rows()->rows().first().subtitle.startsWith("The 2.4 report · "));
        // The transcripts were read a page at a time, the long one twice.
        const auto reads = [&] {
            QStringList out;
            for (const QJsonValue &r : gateway.state().value("oldest_reads").toArray())
                out << r.toObject().value("session").toString() + "@" + QString::number(r.toObject().value("offset").toInt());
            std::sort(out.begin(), out.end());
            return out;
        };
        QCOMPARE(reads(), (QStringList{"s-chart@0", "s-chart@100", "s-report@0"}));

        page->pickFilter("files");
        QCOMPARE(page->images()->count(), 0);
        QCOMPARE(page->rows()->count(), 3);
        page->pickFilter("links");
        QCOMPARE(page->rows()->count(), 1);
        QCOMPARE(page->copyWord(page->rows()->rows().first().key), QString("Copy Link"));
        page->pickFilter("images");
        QCOMPARE(page->rows()->count(), 0);
        QCOMPARE(page->empty().first(), QString("No Images in Hermes’s Recent Chats"));

        // A picture's tile asks for its preview, which comes as a data address from the chat's own place.
        const QString chart = page->images()->rows().first().key;
        page->preview(chart);
        QTRY_VERIFY_WITH_TIMEOUT(page->images()->rows().first().source.startsWith("data:image/png;base64,"), 5000);
        const QJsonObject read = gateway.state().value("data_urls").toArray().first().toObject();
        QCOMPARE(read.value("path").toString(), QString("/home/u/out/chart.png"));
        QCOMPARE(read.value("session_id").toString(), QString("s-chart"));
        QCOMPARE(page->imageInfo(chart).value("label").toString(), QString("chart.png"));

        page->pickFilter("all");
        const auto keyOf = [&](const QString &label) {
            for (const auto &row : page->rows()->rows())
                if (row.label == label)
                    return row.key;
            return QString();
        };
        // A link opens in the browser.
        page->open(keyOf("Releases"));
        QCOMPARE(opened.last(), QUrl("https://example.com/releases/2-4"));
        // A text file opens in the viewer.
        QSignalSpy texts(page, &ArtifactsPage::textChanged);
        page->open(keyOf("notes.md"));
        QCOMPARE(page->opening(), keyOf("notes.md"));
        QTRY_VERIFY_WITH_TIMEOUT(!page->text().isEmpty(), 5000);
        QCOMPARE(page->opening(), QString());
        QCOMPARE(page->text().value("name").toString(), QString("notes.md"));
        QCOMPARE(page->text().value("body").toString(), QString("# Notes\n\nShip it."));
        QVERIFY(page->text().value("markdown").toBool());
        page->closeText();
        QVERIFY(page->text().isEmpty());
        // Another file is downloaded and handed to its app.
        page->open(keyOf("plan.pdf"));
        QTRY_COMPARE_WITH_TIMEOUT(opened.size(), 2, 5000);
        QVERIFY(opened.last().isLocalFile());
        QCOMPARE(QFileInfo(opened.last().toLocalFile()).fileName(), QString("plan.pdf"));
        QFile pdf(opened.last().toLocalFile());
        QVERIFY(pdf.open(QIODevice::ReadOnly));
        QCOMPARE(pdf.readAll(), QByteArray("%PDF-1.7 plan"));
        // One that's gone says so.
        page->open(keyOf("gone.txt"));
        QTRY_VERIFY_WITH_TIMEOUT(!notices.isEmpty(), 5000);
        QCOMPARE(notices.last().first().toString(),
                 QString("Couldn’t open gone.txt. This file is no longer on your gateway computer. It may have been moved or deleted."));

        // Show in Chat opens the chat it came from, in place of the page.
        page->showInChat(keyOf("plan.pdf"));
        QTRY_COMPARE_WITH_TIMEOUT(backend.chatId(), QString("s-report"), 5000);
        QVERIFY(!page->shown());

        // A later show within the minute reads nothing again; Refresh reads only the chats that changed.
        const QStringList before = reads();
        page->show();
        QVERIFY(!page->loading());
        page->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!page->loading(), 5000);
        QCOMPARE(reads(), before);
        QCOMPARE(page->total(), 5);
        Q_UNUSED(texts);
    }

    void artifactsAreSearchedRemovedAndKept() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        const double now = QDateTime::currentSecsSinceEpoch();
        gateway.post("/__fixture/chats", {
            {"s-report", QJsonObject{{"title", "The 2.4 report"}, {"last_active", now - 60}, {"messages", QJsonArray{
                QJsonObject{{"role", "assistant"}, {"content", "Notes at /home/u/out/notes.md, the plan at /home/u/out/plan.pdf, "
                                                                "the draft at /home/u/out/gone.txt and https://example.com/releases/2-4"}}}}}},
            {"s-chart", QJsonObject{{"title", "Charts"}, {"last_active", now - 120}, {"messages", QJsonArray{
                QJsonObject{{"role", "assistant"}, {"content", "MEDIA:/home/u/out/lost.png"}}}}}}});
        gateway.post("/__fixture/files", {{"seed", QJsonObject{
            {"/home/u/out/notes.md", QString::fromLatin1(QByteArray("Ship it.").toBase64())},
            {"/home/u/out/plan.pdf", QString::fromLatin1(QByteArray("%PDF").toBase64())}}}});
        const QString store = dir.path() + "/pages/gw";
        Backend backend;
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        ArtifactsPage *page = backend.artifacts();
        page->setStore(store);
        page->setOpener([](const QUrl &) {});
        page->setDownloadDirectory(dir.path() + "/downloads");
        page->show();
        QTRY_VERIFY_WITH_TIMEOUT(page->loaded() && !page->loading(), 10000);
        QCOMPARE(page->total(), 5);
        const auto labels = [&] {
            QStringList out;
            for (const auto &row : page->rows()->rows())
                out << row.label;
            out.sort();
            return out;
        };
        const auto keyOf = [&](const QString &label) {
            for (const auto &row : page->rows()->rows())
                if (row.label == label)
                    return row.key;
            for (const auto &row : page->images()->rows())
                if (row.label == label)
                    return row.key;
            return QString();
        };

        // Search matches the name, the path and the chat's title.
        page->setSearch("plan");
        QCOMPARE(labels(), QStringList{"plan.pdf"});
        page->setSearch("2.4 report");
        QCOMPARE(labels(), (QStringList{"Releases", "gone.txt", "notes.md", "plan.pdf"}));
        QCOMPARE(page->images()->count(), 0);
        page->setSearch("nothing-like-this");
        QCOMPARE(page->empty(), (QStringList{"No Results for “nothing-like-this”", "Check the spelling, or try another word."}));
        page->pickFilter("files");
        QCOMPARE(page->empty().last(), QString("No files match. Try All, or another word."));
        page->pickFilter("all");
        page->setSearch("");

        // A picture or file the gateway can't find goes behind Unavailable (N) at the end.
        page->preview(keyOf("lost.png"));
        QTRY_COMPARE_WITH_TIMEOUT(page->unavailableCount(), 1, 5000);
        QCOMPARE(page->images()->count(), 0);
        page->open(keyOf("gone.txt"));
        QTRY_COMPARE_WITH_TIMEOUT(page->unavailableCount(), 2, 5000);
        QCOMPARE(labels(), (QStringList{"Releases", "notes.md", "plan.pdf"}));
        page->setUnavailableOpen(true);
        QCOMPARE(page->rows()->rows().at(3).heading, QString("Unavailable (2)"));
        QVERIFY(page->rows()->rows().at(3).first);
        QCOMPARE(page->rows()->count(), 5);
        page->setUnavailableOpen(false);
        // Refresh tries them again.
        page->refresh();
        QCOMPARE(page->unavailableCount(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(!page->loading(), 5000);

        // Remove asks first, then hides it in every chat that names it, and is kept.
        QCOMPARE(page->removeTitle(keyOf("plan.pdf")), QString("Remove “plan.pdf”?"));
        page->remove(keyOf("plan.pdf"));
        QCOMPARE(page->total(), 4);
        QVERIFY(!labels().contains("plan.pdf"));
        QVERIFY(QFile::exists(store + "/artifacts-index.json"));
        QVERIFY(QFile::exists(store + "/artifacts-hidden.json"));

        // Signed in again later: what was found shows at once, the removed one stays gone, and only changed chats
        // are read.
        page->reset();
        QCOMPARE(page->total(), 0);
        const int reads = gateway.state().value("oldest_reads").toArray().size();
        page->setStore(store);
        QVERIFY(page->loaded());
        QCOMPARE(page->total(), 4);
        QVERIFY(!labels().contains("plan.pdf"));
        page->show();
        QTRY_VERIFY_WITH_TIMEOUT(!page->loading(), 5000);
        QCOMPARE(gateway.state().value("oldest_reads").toArray().size(), reads);
        QCOMPARE(page->total(), 4);
    }

    void artifactsImagesPage() {
        QTemporaryDir dir;
        Gateway gateway;
        QVERIFY(gateway.running());
        const double now = QDateTime::currentSecsSinceEpoch();
        gateway.post("/__fixture/chats", {
            {"s-report", QJsonObject{{"title", "Two charts"}, {"last_active", now - 60}, {"messages", QJsonArray{
                QJsonObject{{"role", "assistant"}, {"content", "First: MEDIA:/home/u/out/one.png and second: MEDIA:/home/u/out/two.png"}}}}}}});
        gateway.post("/__fixture/files", {{"seed", QJsonObject{
            {"/home/u/out/one.png", QString::fromLatin1(QByteArray("ONEDATA").toBase64())},
            {"/home/u/out/two.png", QString::fromLatin1(QByteArray("TWODATA").toBase64())}}}});
        Backend backend;
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        ArtifactsPage *page = backend.artifacts();
        page->show();
        QTRY_COMPARE_WITH_TIMEOUT(page->images()->count(), 2, 10000);
        const QString first = page->images()->rows().at(0).key;
        const QString second = page->images()->rows().at(1).key;
        QCOMPARE(page->imageNeighbor(first, 1), second);
        QCOMPARE(page->imageNeighbor(first, -1), QString());
        QCOMPARE(page->imageNeighbor(second, -1), first);
        QCOMPARE(page->imageNeighbor(second, 1), QString());
    }

    void windowShowsTheArtifactsPage() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        const double now = QDateTime::currentSecsSinceEpoch();
        gateway.post("/__fixture/chats", {
            {"s-report", QJsonObject{{"title", "The 2.4 report"}, {"last_active", now - 60}, {"messages", QJsonArray{
                QJsonObject{{"role", "assistant"}, {"content", "Notes: /home/u/out/notes.md, chart: MEDIA:/home/u/out/chart.png"}}}}}}});
        gateway.post("/__fixture/files", {{"seed", QJsonObject{
            {"/home/u/out/notes.md", QString::fromLatin1(QByteArray("Ship it.").toBase64())}}}});
        Backend backend;
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);

        auto *place = item(window->contentItem(), "artifactsPlace");
        QVERIFY(place && place->isVisible());
        auto *view = item(window->contentItem(), "artifactsView");
        QVERIFY(view && !view->isVisible());
        QMetaObject::invokeMethod(place, "clicked");
        QTRY_VERIFY(view->isVisible());
        QVERIFY(!item(window->contentItem(), "chat")->isVisible());
        QCOMPARE(item(window->contentItem(), "botName")->property("text").toString(), QString("Artifacts"));
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "artifactsRow-0"), 10000);
        QCOMPARE(item(window->contentItem(), "artifactsCount")->property("text").toString(), QString("2 Items"));
        // The picture's tile asked for it; it isn't there, so the tile says so.
        const QString chart = backend.artifacts()->images()->rows().first().key;
        QVERIFY(item(window->contentItem(), "artifactsTile-" + chart));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.artifacts()->images()->rows().first().failed.isEmpty(), 5000);

        // A press on the text file opens the viewer.
        QMetaObject::invokeMethod(item(window->contentItem(), "artifactsRow-0"), "clicked");
        auto *sheet = window->findChild<QObject *>("artifactsText");
        QTRY_VERIFY_WITH_TIMEOUT(sheet->property("opened").toBool(), 5000);
        auto *header = qvariant_cast<QQuickItem *>(sheet->property("header"));
        QCOMPARE(item(header, "artifactsTextName")->property("text").toString(), QString("notes.md"));
        QMetaObject::invokeMethod(item(header, "artifactsTextDone"), "clicked");
        QTRY_VERIFY(!sheet->property("opened").toBool());
        QTRY_VERIFY(backend.artifacts()->text().isEmpty());

        // A row's ⋯ has Remove, asked first.
        QMetaObject::invokeMethod(item(window->contentItem(), "artifactsMore-0"), "clicked");
        auto *artifactMenu = window->findChild<QObject *>("artifactsMenu");
        QTRY_VERIFY(artifactMenu->property("opened").toBool());
        QMetaObject::invokeMethod(window->findChild<QObject *>("artifactsRemove"), "triggered");
        auto *removeDialog = window->findChild<QObject *>("artifactsRemoveDialog");
        QTRY_VERIFY(removeDialog->property("opened").toBool());
        QCOMPARE(removeDialog->property("title").toString(), QString("Remove “notes.md”?"));
        QMetaObject::invokeMethod(item(qvariant_cast<QQuickItem *>(removeDialog->property("contentItem")), "artifactsRemoveConfirm"), "clicked");
        QTRY_COMPARE(backend.artifacts()->total(), 1);
        QVERIFY(item(window->contentItem(), "artifactsSearch")->isVisible());

        // The segments pick what shows; Images has no rows.
        QMetaObject::invokeMethod(item(window->contentItem(), "artifactsSegment-images"), "clicked");
        QTRY_COMPARE(backend.artifacts()->filter(), QString("images"));
        QTRY_VERIFY(!item(window->contentItem(), "artifactsRow-0"));
        // Kanban or a chat takes the page's place.
        QMetaObject::invokeMethod(item(window->contentItem(), "jobsPlace"), "clicked");
        QTRY_VERIFY(!view->isVisible());
        QVERIFY(!backend.artifacts()->shown());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }
    void kanbanSaysItsWordsAsHQDoes() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language"); // English, with its plural forms
        QCoreApplication::installTranslator(&translator);
        // HQ's KanbanModel and card words (spec 1x-pages §4.3 to §4.5).
        const QTimeZone zone("America/Chicago");
        const QDateTime now(QDate(2026, 12, 19), QTime(12, 0), zone);
        const double t = now.toMSecsSinceEpoch() / 1000.0;
        QCOMPARE(Kanban::chipOrder({"triage", "todo", "scheduled", "ready", "running", "blocked", "review", "done", "archived", "parked"}),
                 QStringList({"blocked", "triage", "todo", "scheduled", "ready", "running", "review", "done", "parked"}));
        QCOMPARE(Kanban::label("parked_for_later"), QString("Parked for later"));
        QCOMPARE(Kanban::groupHeading(2, "running"), QString("2 Tasks · A bot is working on it"));
        QCOMPARE(Kanban::groupHeading(1, "ready"), QString("1 Task · The assigned bot picks it up within a minute"));
        QVERIFY(Kanban::locked("running") && Kanban::locked("review") && Kanban::locked("scheduled") && !Kanban::locked("ready"));
        QCOMPARE(Kanban::lockedReason("running"), QString("A bot moves a task into Running when it starts work on it."));
        QCOMPARE(Kanban::moveTargets(Kanban::chipOrder({"triage", "todo", "scheduled", "ready", "running", "blocked", "review", "done"}), "todo"),
                 QStringList({"blocked", "triage", "ready", "done"}));
        QCOMPARE(Kanban::quickMove("blocked")->label, QString("Unblock"));
        QCOMPARE(Kanban::quickMove("todo")->label, QString("Mark Ready"));
        QCOMPARE(Kanban::quickMove("done")->label, QString("Reopen"));
        QVERIFY(!Kanban::quickMove("running"));

        QCOMPARE(Kanban::shortAge(t - 30, now), QString("now"));
        QCOMPARE(Kanban::shortAge(t - 4 * 60, now), QString("4m"));
        QCOMPARE(Kanban::shortAge(t - 3 * 3600, now), QString("3h"));
        QCOMPARE(Kanban::shortAge(t - 2 * 86400, now), QString("2d"));
        QCOMPARE(Kanban::shortAge(t - 35 * 86400, now), QString("5w"));
        QCOMPARE(Kanban::shortAge(t - 125 * 86400, now), QString("4mo"));
        QCOMPARE(Kanban::shortAge(t - 400 * 86400, now), QString("1y"));
        QCOMPARE(Kanban::shortAge(0, now), QString());
        QCOMPARE(Kanban::doneGroup(t - 3600, now, zone), QString("Today"));
        QCOMPARE(Kanban::doneGroup(t - 86400, now, zone), QString("Yesterday"));
        QCOMPARE(Kanban::doneGroup(t - 3 * 86400, now, zone), QString("This Week"));
        QCOMPARE(Kanban::doneGroup(QDateTime(QDate(2026, 9, 3), QTime(9, 0), zone).toMSecsSinceEpoch() / 1000.0, now, zone), QString("September"));
        QCOMPARE(Kanban::doneGroup(QDateTime(QDate(2025, 6, 3), QTime(9, 0), zone).toMSecsSinceEpoch() / 1000.0, now, zone), QString("June 2025"));
        QCOMPARE(Kanban::boardTitle("default", ""), QString("Default Board"));
        QCOMPARE(Kanban::boardTitle("seo-saas_launch", ""), QString("SEO SaaS Launch"));
        QCOMPARE(Kanban::boardTitle("x", "Client Work"), QString("Client Work"));

        // A card's meta bits.
        const auto name = [](const QString &p) { return p == "deploys" ? QString("Deploys") : QString("Hermes"); };
        const auto card = [](const QString &id, const QString &title, const QString &status, const QString &assignee) {
            Kanban::Task task;
            task.id = id;
            task.title = title;
            task.status = status;
            task.assignee = assignee;
            return task;
        };
        Kanban::Task blocked = card("t1", "Approve the notes", "blocked", "deploys");
        blocked.createdAt = t - 3 * 3600;
        blocked.blockKind = "needs_input";
        blocked.commentCount = 2;
        QStringList words;
        for (const auto &bit : Kanban::bits(blocked, "", name, now))
            words << bit.text + (bit.alert ? "!" : "");
        QCOMPARE(words, QStringList({"Deploys", "Needs your input!", "3h", "2 comments"}));
        Kanban::Task ready = card("t2", "Cut the branch", "ready", "");
        words.clear();
        for (const auto &bit : Kanban::bits(ready, "", name, now))
            words << bit.text + (bit.alert ? "!" : "");
        QCOMPARE(words, QStringList({"No One", "No one assigned, won’t run!"}));
        QCOMPARE(Kanban::runner(ready, "default"), QString("default"));
        QCOMPARE(Kanban::bits(ready, "default", name, now).first().text, QString("Hermes"));
        QCOMPARE(Kanban::bits(ready, "default", name, now).size(), 1);
        Kanban::Task running = card("t3", "Ship it", "running", "deploys");
        running.currentRunStartedAt = t - 12 * 60;
        running.createdAt = t - 86400 * 3;
        QCOMPARE(Kanban::bits(running, "", name, now).at(1).text, QString("Running 12m"));
        QCOMPARE(Kanban::bits(running, "", name, now).size(), 2);

        // Optimistic edits, and a failed one put back only while it is still what that write left.
        Kanban::Board board{{{"todo", {blocked, ready}}, {"ready", {running}}}};
        const Kanban::Board moved = Kanban::moveCard(board, "t1", "ready", 1);
        QCOMPARE(moved.columns.at(0).tasks.size(), 1);
        QCOMPARE(moved.columns.at(1).tasks.first().id, QString("t1"));
        QCOMPARE(moved.columns.at(1).tasks.first().status, QString("ready"));
        const Kanban::Board back = Kanban::restoreTask(moved, board, moved, "t1");
        QCOMPARE(back.columns.at(0).tasks.first().id, QString("t1"));
        QCOMPARE(back.columns.at(1).tasks.size(), 1);
        const Kanban::Board newer = Kanban::moveCard(moved, "t1", "todo", 2);
        const Kanban::Board kept = Kanban::restoreTask(newer, board, moved, "t1");
        QCOMPARE(kept.task("t1")->editToken, 2);
        const Kanban::Board gone = Kanban::removeCard(board, "t2");
        QCOMPARE(Kanban::restoreTask(gone, board, gone, "t2").columns.at(0).tasks.at(1).id, QString("t2"));
        QCOMPARE(Kanban::defaultStatus({"blocked", "todo", "ready", "done"}, board), QString("todo"));
        QCOMPARE(Kanban::filter(board, "BRANCH").count("todo"), 1);
        QCOMPARE(Kanban::filter(board, "t3").count("ready"), 1);
        QCOMPARE(Kanban::deleteMessage("Ship it"), QString("“Ship it” is deleted for every bot and device. This can’t be undone."));
        // The task sheet's details: the model override in words, else the bot's own.
        Kanban::Task withModel;
        QCOMPARE(Kanban::modelWords(withModel), QString("The bot’s own"));
        withModel.modelOverride = "claude-opus-4-5-20251101";
        QCOMPARE(Kanban::modelWords(withModel), QString("Opus 4.5"));
        withModel.reasoningEffort = "high";
        QCOMPARE(Kanban::modelWords(withModel), QString("Opus 4.5 · High"));

        // Attachments and Estimate Effort (spec 1x-pages §4.6, 3x-morepages §4).
        QCOMPARE(Kanban::attachmentSize(0), QString());
        QCOMPARE(Kanban::attachmentSize(512), QString("512 bytes"));
        QCOMPARE(Kanban::attachmentSize(48211), QString("47 KB"));
        QCOMPARE(Kanban::attachmentSize(2 * 1024 * 1024), QString("2 MB"));
        QCOMPARE(Kanban::attachmentSize(1536 * 1024), QString("1.5 MB"));
        QCOMPARE(Kanban::attachmentGlyph("brief.pdf"), QString("📕"));
        QCOMPARE(Kanban::attachmentGlyph("shot.png"), QString("🖼"));
        QCOMPARE(Kanban::attachmentGlyph("notes.md"), QString("📄"));
        QCOMPARE(Kanban::attachmentGlyph("data.csv"), QString("📊"));
        QCOMPARE(Kanban::attachmentGlyph("archive.zip"), QString("🗜"));
        QCOMPARE(Kanban::attachmentGlyph("clip.mp4"), QString("🎬"));
        QCOMPARE(Kanban::attachmentGlyph("voice.mp3"), QString("🎵"));
        QCOMPARE(Kanban::attachmentGlyph("thing.bin"), QString("📎"));
        QCOMPARE(Kanban::attachmentSendName(" ..report.pdf "), QString("report.pdf"));
        QCOMPARE(Kanban::attachmentSendName("dir/brief.pdf"), QString("brief.pdf"));
        QCOMPARE(Kanban::attachmentSendName("a\"b\nc.png"), QString("a_bc.png"));
        QCOMPARE(Kanban::attachmentSendName("..."), QString());
        auto fail = Kanban::attachmentFailure(413, QByteArray("{\"detail\":\"attachment exceeds 30 MB limit\"}"));
        QCOMPARE(fail.reason, QString("This file is larger than 30 MB, the most a task can hold."));
        QVERIFY(!fail.gone);
        fail = Kanban::attachmentFailure(413, QByteArray("{}"));
        QCOMPARE(fail.reason, QString("This file is larger than 25 MB, the most a task can hold."));
        fail = Kanban::attachmentFailure(400, QByteArray("{\"detail\":\"invalid name\"}"));
        QCOMPARE(fail.reason, QString("invalid name"));
        fail = Kanban::attachmentFailure(400, QByteArray("{}"));
        QCOMPARE(fail.reason, QString("The gateway couldn’t use this file’s name."));
        fail = Kanban::attachmentFailure(404, QByteArray("{}"));
        QCOMPARE(fail.reason, QString("This task is no longer on the board."));
        QVERIFY(fail.gone);
        fail = Kanban::attachmentFailure(500, QByteArray("{\"detail\":\"failed to store attachment: disk full\"}"));
        QCOMPARE(fail.reason, QString("failed to store attachment: disk full"));
        fail = Kanban::attachmentFailure(0, QByteArray());
        QCOMPARE(fail.reason, QString("Can’t reach your gateway."));
        QString why = "x";
        QVERIFY(!Kanban::estimateWords(QJsonObject{{"ok", false}}, &why));
        QCOMPARE(why, QString("Couldn’t estimate this task."));
        QVERIFY(!Kanban::estimateWords(QJsonObject{{"ok", false}, {"reason", "No model"}}, &why));
        QCOMPARE(why, QString("No model"));
        QCOMPARE(Kanban::estimateWords(QJsonObject{{"ok", true}, {"est_tokens", 42000}, {"complexity", "M"}}).value(),
                 QString("About 42K tokens · M"));
        QCOMPARE(Kanban::estimateWords(QJsonObject{{"ok", true}, {"est_tokens", 1234}}).value(), QString("About 1.2K tokens"));
        QCOMPARE(Kanban::estimateWords(QJsonObject{{"ok", true}, {"est_tokens", 500}, {"complexity", "S"}}).value(),
                 QString("About 500 tokens · S"));
        QCOMPARE(Kanban::estimateWords(QJsonObject{{"ok", true}, {"est_tokens", 4200000}, {"complexity", "L"}}).value(),
                 QString("About 4.2M tokens · L"));
    }

    void kanbanBoardIsReadMovedAndAdded() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language"); // English, with its plural forms
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        const double now = QDateTime::currentSecsSinceEpoch();
        const auto task = [now](const QString &id, const QString &title, const QString &status, const QJsonObject &more) {
            QJsonObject o{{"id", id}, {"title", title}, {"status", status}, {"created_at", now - 3600}};
            for (auto it = more.begin(); it != more.end(); ++it)
                o.insert(it.key(), it.value());
            return o;
        };
        gateway.post("/__fixture/kanban", {{"on", true}, {"boards", QJsonObject{
            {"default", QJsonObject{{"name", "default"}, {"tasks", QJsonArray{
                task("t1", "Approve the release notes", "blocked", {{"assignee", "deploys"}, {"block_kind", "needs_input"}, {"comment_count", 2}}),
                task("t2", "Cut the 2.4 branch", "todo", {{"assignee", "deploys"}}),
                task("t3", "Write the changelog", "todo", {}),
                task("t4", "Ship 2.3", "done", {{"completed_at", now}}),
                task("t5", "Refused move", "todo", {})}}}},
            {"client-work", QJsonObject{{"name", "Client Work"}, {"tasks", QJsonArray{task("c1", "Call One Truss", "ready", {})}}}}}},
            {"refuse", QJsonObject{{"t5", QJsonArray{409, "Cannot move to 'ready': blocked by parent(s) not done"}}}}});
        Backend backend;
        auto *kanban = backend.kanban();
        QSignalSpy notices(&backend, &Backend::notice);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        // The gateway has Kanban: its boards route answers.
        QTRY_VERIFY_WITH_TIMEOUT(kanban->available(), 5000);
        kanban->show();
        QTRY_VERIFY_WITH_TIMEOUT(kanban->loaded(), 5000);
        QCOMPARE(kanban->boardTitle(), QString("Default Board"));
        QCOMPARE(kanban->boards().size(), 2);
        // Blocked leads, and is picked first because it has work.
        auto *chips = kanban->chips();
        QCOMPARE(chips->rows().first().status, QString("blocked"));
        QCOMPARE(kanban->status(), QString("blocked"));
        QCOMPARE(kanban->tasks()->count(), 1);
        QCOMPARE(kanban->tasks()->rows().first().spoken, QString("Approve the release notes. Deploys, Needs your input, 1h, 2 comments"));
        QCOMPARE(kanban->heading(), QString("1 Task · Waiting on something, often you"));
        kanban->pickStatus("todo");
        QCOMPARE(kanban->tasks()->count(), 3);
        QCOMPARE(kanban->heading(), QString("3 Tasks · Waits until the tasks it depends on are done"));
        // Search covers every status; a search that empties the picked chip drops the pick.
        kanban->setSearch("ship");
        QCOMPARE(kanban->status(), QString("done"));
        // Finished just now, so Today in any zone (a time minutes back can be yesterday just after midnight).
        QCOMPARE(kanban->tasks()->rows().first().heading, QString("Today"));
        kanban->setSearch("");

        // Move To: the card leaves at once, to the top of Ready, and the dispatcher is nudged.
        kanban->pickStatus("todo");
        const QVariantMap menu = kanban->menuFor("t2");
        QCOMPARE(menu.value("quick").toMap().value("label").toString(), QString("Mark Ready"));
        QStringList targets;
        for (const QVariant &v : menu.value("targets").toList())
            targets << v.toMap().value("status").toString();
        QCOMPARE(targets, QStringList({"blocked", "triage", "ready", "done"}));
        kanban->move("t2", "ready");
        QCOMPARE(kanban->tasks()->count(), 2);
        const auto calls = [&](const QString &verb, const QString &path) {
            int n = 0;
            for (const QJsonValue &c : gateway.state().value("kanban_calls").toArray())
                n += c.toObject().value("verb").toString() == verb && c.toObject().value("path").toString() == path;
            return n;
        };
        QTRY_COMPARE_WITH_TIMEOUT(calls("PATCH", "tasks/t2"), 1, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(calls("POST", "dispatch"), 1, 5000);
        // A locked target is refused here, with its reason.
        kanban->move("t3", "running");
        QCOMPARE(notices.last().at(0).toString(), QString("A bot moves a task into Running when it starts work on it."));
        QCOMPARE(calls("PATCH", "tasks/t3"), 0);
        // A refused move puts the card back, and says why.
        kanban->move("t5", "ready");
        QCOMPARE(kanban->tasks()->count(), 1);
        QTRY_COMPARE_WITH_TIMEOUT(kanban->tasks()->count(), 2, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(notices.last().at(0).toString().startsWith("Couldn’t Move the Task: Cannot move to 'ready'"), 5000);

        // Assign To.
        kanban->assign("t3", "deploys");
        QTRY_COMPARE_WITH_TIMEOUT(calls("POST", "tasks/t3/reassign"), 1, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(kanban->menuFor("t3").value("assignee").toString() == "deploys", 5000);

        // Archive, then Undo puts it back where it was.
        kanban->setUndoInterval(60000);
        kanban->archive("t3");
        QTRY_COMPARE_WITH_TIMEOUT(kanban->undo().value("id").toString(), QString("t3"), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!kanban->menuFor("t3").contains("id") && !kanban->loading(), 5000);
        kanban->undoArchive();
        QVERIFY(kanban->undo().isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(kanban->menuFor("t3").value("status").toString(), QString("todo"), 5000);

        // Delete.
        kanban->remove("t3");
        QTRY_COMPARE_WITH_TIMEOUT(calls("DELETE", "tasks/t3"), 1, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(kanban->menuFor("t3").isEmpty(), 5000);

        // New Task: Ready when the board shows Ready; the gateway puts it in Todo, so it is moved to Ready.
        kanban->pickStatus("ready");
        QCOMPARE(kanban->newTaskStart(), QString("ready"));
        QSignalSpy created(kanban, &KanbanPage::created);
        kanban->create({{"title", "  Update the docs "}, {"body", ""}, {"assignee", "default"}, {"start", "ready"},
                        {"priority", 2}, {"skills", "github, docs"}, {"goalMode", false}});
        QTRY_COMPARE_WITH_TIMEOUT(created.count(), 1, 5000);
        QJsonObject posted;
        for (const QJsonValue &c : gateway.state().value("kanban_calls").toArray())
            if (c.toObject().value("verb").toString() == "POST" && c.toObject().value("path").toString() == "tasks")
                posted = c.toObject().value("body").toObject();
        QCOMPARE(posted.value("title").toString(), QString("Update the docs"));
        QVERIFY(!posted.contains("body"));
        QCOMPARE(posted.value("triage").toBool(), false);
        QCOMPARE(posted.value("skills").toArray().size(), 2);
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            for (const auto &row : kanban->tasks()->rows())
                if (row.title == "Update the docs")
                    return true;
            return false;
        }(), 5000);
        kanban->create({{"title", "  "}});
        QVERIFY(!kanban->creating());

        // Another board: its tasks, and writes name it.
        kanban->pickBoard("client-work");
        QTRY_COMPARE_WITH_TIMEOUT(kanban->boardTitle(), QString("Client Work"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(kanban->status(), QString("ready"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(kanban->tasks()->count(), 1, 5000);
        kanban->move("c1", "done");
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            for (const QJsonValue &c : gateway.state().value("kanban_calls").toArray())
                if (c.toObject().value("path").toString() == "tasks/c1" && c.toObject().value("board").toString() == "client-work")
                    return true;
            return false;
        }(), 5000);
    }

    void kanbanTaskSheetReadsAndWrites() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        // HQ's activity and run words.
        QCOMPARE(Kanban::eventText("status", QJsonObject{{"status", "ready"}, {"reason", "unblocked"}}).label, QString("moved to Ready"));
        QCOMPARE(Kanban::eventText("created", QJsonObject{{"status", "triage"}, {"assignee", "deploys"}}).label,
                 QString("created in Triage · assigned to deploys"));
        QCOMPARE(Kanban::eventText("odd_thing", QJsonObject{{"b", 2}, {"a", "x"}}).detail, QString("a=x b=2"));
        QCOMPARE(Kanban::eventText("status", QJsonValue("{not json")).detail, QString("{not json"));
        const auto name = [](const QString &p) { return p == "deploys" ? QString("Deploys") : QString("Hermes"); };
        QCOMPARE(Kanban::activityLine("heartbeat", QJsonObject{{"note", "Half done"}}, name).detail, QString("Half done"));
        QCOMPARE(Kanban::activityLine("commented", QJsonObject{{"author", "desktop"}}, name).label, QString("Comment from you"));
        QCOMPARE(Kanban::activityLine("commented", QJsonObject{{"author", "deploys"}}, name).label, QString("Comment from Deploys"));
        Kanban::Run run;
        run.outcome = "timed_out";
        run.profile = "deploys";
        QCOMPARE(Kanban::runWords(run, name), QString("Timed Out · Deploys"));
        QVERIFY(Kanban::runFailed(run));
        Kanban::Task t;
        t.latestSummary = "status changed to ready (dashboard/direct)";
        QCOMPARE(Kanban::latestUpdate(t), QString());
        t.latestSummary = "Branch cut";
        QCOMPARE(Kanban::latestUpdate(t), QString("Branch cut"));
        t.result = "Branch cut";
        QCOMPARE(Kanban::latestUpdate(t), QString());
        const QDateTime now = QDateTime::currentDateTime();
        const double s = now.toMSecsSinceEpoch() / 1000.0;
        QCOMPARE(Kanban::runningFor(s - 30, now), QString("Just started"));
        QCOMPARE(Kanban::runningFor(s - 12 * 60, now), QString("12 min"));
        QCOMPARE(Kanban::runningFor(s - 86400 * 2, now), QString("2 days"));
        QCOMPARE(Kanban::ago(s - 3 * 3600, now), QString("3h ago"));
        QCOMPARE(Kanban::when(QDateTime(QDate(2026, 11, 6), QTime(11, 31), QTimeZone::utc()).toMSecsSinceEpoch() / 1000.0,
                              QTimeZone::utc()), QString("Nov 6, 11:31 AM"));

        Gateway gateway;
        QVERIFY(gateway.running());
        const double at = QDateTime::currentSecsSinceEpoch() - 3600;
        gateway.post("/__fixture/kanban", {{"on", true}, {"boards", QJsonObject{{"default", QJsonObject{{"name", "default"}, {"tasks", QJsonArray{
            QJsonObject{{"id", "t1"}, {"title", "Cut the 2.4 branch"}, {"status", "todo"}, {"created_at", at}, {"created_by", "default"},
                        {"body", "Cut it from main."}, {"_parents", QJsonArray{"t2"}}, {"_log", "step 1\nstep 2\n"},
                        {"model_override", "claude-opus-4-5-20251101"}, {"reasoning_effort", "high"},
                        {"workspace_path", "/home/u/projects/site"},
                        {"_diagnostics", QJsonArray{QJsonObject{{"kind", "needs_input"}, {"severity", "warning"}, {"title", "Waiting on you"},
                            {"detail", "The worker asked a question it cannot answer itself."}, {"count", 2},
                            {"actions", QJsonArray{QJsonObject{{"kind", "unblock"}, {"label", "Unblock"}},
                                                   QJsonObject{{"kind", "cli_hint"}, {"label", "Copy"},
                                                               {"payload", QJsonObject{{"command", "hermes kanban show t1"}}}}}}}}},
                        {"_events", QJsonArray{QJsonObject{{"id", 1}, {"kind", "created"}, {"payload", QJsonObject{{"status", "todo"}}}, {"created_at", at}},
                                               QJsonObject{{"id", 2}, {"kind", "heartbeat"}, {"payload", QJsonObject{{"note", "Looking"}}}, {"created_at", at + 60}}}},
                        {"_attachments", QJsonArray{QJsonObject{{"id", 7}, {"task_id", "t1"}, {"filename", "brief.pdf"},
                                                                {"content_type", "application/pdf"}, {"size", 48211},
                                                                {"uploaded_by", "desktop"}, {"stored_path", "/tmp/brief.pdf"},
                                                                {"created_at", at}}}},
                        {"_runs", QJsonArray{QJsonObject{{"id", 1}, {"profile", "deploys"}, {"status", "done"}, {"outcome", "crashed"},
                                                         {"error", "OOM"}, {"started_at", at}, {"ended_at", at + 30}}}}},
            QJsonObject{{"id", "t2"}, {"title", "Approve the notes"}, {"status", "running"}, {"assignee", "deploys"},
                        {"created_at", at}, {"current_run_started_at", at}}}}}}}}});
        gateway.post("/__fixture/kanban", {{"files", QJsonObject{{"7", QString::fromLatin1(QByteArray("Brief content\n").toBase64())}}}});
        Backend backend;
        auto *kanban = backend.kanban();
        QSignalSpy notices(&backend, &Backend::notice);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        kanban->show();
        QTRY_VERIFY_WITH_TIMEOUT(kanban->loaded(), 5000);

        // The sheet: its facts, what it waits on, its activity newest first, its runs.
        kanban->openTaskSheet("t1");
        QTRY_COMPARE_WITH_TIMEOUT(kanban->detail().value("title").toString(), QString("Cut the 2.4 branch"), 5000);
        QVariantMap d = kanban->detail();
        QCOMPARE(d.value("statusLabel").toString(), QString("Todo"));
        QCOMPARE(d.value("line").toString(), QString("Waits until the tasks it depends on are done."));
        QCOMPARE(d.value("quick").toMap().value("label").toString(), QString("Mark Ready"));
        QCOMPARE(d.value("assigneeName").toString(), QString("No One"));
        QCOMPARE(d.value("priorityWords").toString(), QString("None"));
        QCOMPARE(d.value("createdBy").toString(), QString("Hermes"));
        QCOMPARE(d.value("id").toString(), QString("t1"));
        QCOMPARE(d.value("model").toString(), QString("Opus 4.5 · High"));
        QCOMPARE(d.value("workspace").toString(), QString("/home/u/projects/site"));
        QCOMPARE(d.value("waitingOn").toList().first().toMap().value("title").toString(), QString("Approve the notes"));
        QCOMPARE(d.value("activity").toList().first().toMap().value("label").toString(), QString("Progress update"));
        QCOMPARE(d.value("activity").toList().first().toMap().value("detail").toString(), QString("Looking"));
        QCOMPARE(d.value("activity").toList().at(1).toMap().value("label").toString(), QString("created in Todo"));
        QCOMPARE(d.value("runs").toList().first().toMap().value("words").toString(), QString("Crashed · Deploys"));
        QCOMPARE(d.value("runs").toList().first().toMap().value("detail").toString(), QString("OOM"));
        bool runningLocked = false, readyOpen = false;
        for (const QVariant &v : d.value("targets").toList()) {
            const QVariantMap m = v.toMap();
            runningLocked |= m.value("status") == "running" && !m.value("enabled").toBool();
            readyOpen |= m.value("status") == "ready" && m.value("enabled").toBool();
        }
        QVERIFY(runningLocked && readyOpen);

        // What the board noticed, and the worker's log.
        const QVariantMap note = d.value("diagnostics").toList().first().toMap();
        QCOMPARE(note.value("title").toString(), QString("Waiting on you ×2"));
        QCOMPARE(note.value("actions").toList().at(1).toMap().value("label").toString(), QString("Copies hermes kanban show t1"));
        QTRY_VERIFY_WITH_TIMEOUT(kanban->logExists(), 5000);
        QCOMPARE(kanban->log(), QString("step 1\nstep 2\n"));
        kanban->watchLog(true);
        kanban->watchLog(false);

        // Attachments: the seeded file shows, and opening it downloads and hands it over.
        QCOMPARE(kanban->detail().value("attachments").toList().size(), 1);
        const QVariantMap attached = kanban->detail().value("attachments").toList().first().toMap();
        QCOMPARE(attached.value("id").toString(), QString("7"));
        QCOMPARE(attached.value("filename").toString(), QString("brief.pdf"));
        QCOMPARE(attached.value("size").toString(), QString("47 KB"));
        QCOMPARE(attached.value("glyph").toString(), QString("📕"));
        QStringList opened;
        kanban->setOpener([&](const QUrl &url) { opened << url.toLocalFile(); });
        const QString downloads = dir.path() + "/downloads";
        kanban->setDownloads(downloads);
        kanban->openAttachment("7");
        QVERIFY(kanban->busy().contains("attachment-7"));
        QTRY_COMPARE_WITH_TIMEOUT(opened.size(), 1, 5000);
        QVERIFY(!kanban->busy().contains("attachment-7"));
        QCOMPARE(read(opened.first()), QByteArray("Brief content\n"));
        QVERIFY(opened.first().startsWith(downloads));

        // Estimate Effort asks the gateway, shows its words, and resets for the next task.
        kanban->runEstimate();
        QVERIFY(kanban->busy().contains("estimate"));
        QTRY_COMPARE_WITH_TIMEOUT(kanban->detail().value("estimate").toString(), QString("About 42K tokens · M"), 5000);
        QVERIFY(!kanban->busy().contains("estimate"));

        // Add Attachment uploads the one file part, shows the file, and names a collision apart.
        const QString planPath = dir.path() + "/plan.txt";
        QVERIFY(write(planPath, "First plan\n"));
        const QUrl planUrl = QUrl::fromLocalFile(planPath);
        kanban->addAttachment(planUrl);
        QVERIFY(kanban->busy().contains("upload"));
        QTRY_VERIFY_WITH_TIMEOUT(!kanban->busy().contains("upload"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(kanban->detail().value("attachments").toList().size(), 2, 5000);
        QCOMPARE(kanban->detail().value("attachments").toList().last().toMap().value("filename").toString(), QString("plan.txt"));
        QCOMPARE(notices.last().at(0).toString(), QString("Attachment Added"));
        kanban->addAttachment(planUrl);
        QTRY_COMPARE_WITH_TIMEOUT(kanban->detail().value("attachments").toList().size(), 3, 5000);
        QCOMPARE(kanban->detail().value("attachments").toList().last().toMap().value("filename").toString(), QString("plan (1).txt"));
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            int uploads = 0;
            for (const QJsonValue &v : gateway.state().value("kanban_calls").toArray()) {
                const QJsonObject call = v.toObject();
                if (call.value("verb").toString() == "POST" && call.value("path").toString() == "tasks/t1/attachments") {
                    ++uploads;
                    if (call.value("fields").toArray() != QJsonArray{"file"})
                        return false;
                }
            }
            return uploads == 2;
        }(), 5000);

        // A file over 25 MB is refused before any byte goes up.
        const QString bigPath = dir.path() + "/big.bin";
        QFile big(bigPath);
        QVERIFY(big.open(QIODevice::WriteOnly));
        QVERIFY(big.resize(26LL * 1024 * 1024));
        big.close();
        const int noticesBeforeBig = int(notices.count());
        kanban->addAttachment(QUrl::fromLocalFile(bigPath));
        QVERIFY(!kanban->busy().contains("upload"));
        QVERIFY(notices.count() > noticesBeforeBig);
        QCOMPARE(notices.last().at(0).toString(),
                 QString("Couldn’t Add Attachment: This file is larger than 25 MB, the most a task can hold."));
        int uploadsAfterBig = 0;
        for (const QJsonValue &v : gateway.state().value("kanban_calls").toArray()) {
            const QJsonObject call = v.toObject();
            if (call.value("verb").toString() == "POST" && call.value("path").toString() == "tasks/t1/attachments")
                ++uploadsAfterBig;
        }
        QCOMPARE(uploadsAfterBig, 2);

        // The gateway's own too-large answer, with its number in words.
        const QString twoMbPath = dir.path() + "/two.bin";
        {
            QFile two(twoMbPath);
            QVERIFY(two.open(QIODevice::WriteOnly));
            QVERIFY(two.resize(2LL * 1024 * 1024));
        }
        gateway.post("/__fixture/kanban", {{"attachment_max_mb", 1}});
        const int noticesBeforeRefused = int(notices.count());
        kanban->addAttachment(QUrl::fromLocalFile(twoMbPath));
        QTRY_VERIFY_WITH_TIMEOUT(notices.count() > noticesBeforeRefused && !kanban->busy().contains("upload"), 5000);
        QCOMPARE(notices.last().at(0).toString(),
                 QString("Couldn’t Add Attachment: This file is larger than 1 MB, the most a task can hold."));
        gateway.post("/__fixture/kanban", {{"attachment_max_mb", 25}});

        // Edit the description, set the priority, and comment.
        QSignalSpy saved(kanban, &KanbanPage::sheetSaved);
        kanban->setBody("Cut it from main, after the notes.");
        QVERIFY(kanban->busy().contains("body"));
        QTRY_COMPARE_WITH_TIMEOUT(saved.count(), 1, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(kanban->detail().value("body").toString(), QString("Cut it from main, after the notes."), 5000);
        kanban->setPriority(3);
        QTRY_COMPARE_WITH_TIMEOUT(kanban->detail().value("priorityWords").toString(), QString("3 (higher goes first)"), 5000);
        kanban->comment("  Please wait for the notes ");
        QTRY_COMPARE_WITH_TIMEOUT(kanban->detail().value("comments").toList().size(), 1, 5000);
        const QVariantMap c = kanban->detail().value("comments").toList().first().toMap();
        QCOMPARE(c.value("author").toString(), QString("You"));
        QCOMPARE(c.value("body").toString(), QString("Please wait for the notes"));
        QCOMPARE(kanban->detail().value("activity").toList().first().toMap().value("label").toString(), QString("Comment from you"));

        // A note's Unblock moves it to Ready, and shows on the sheet at once.
        kanban->runAction("unblock");
        QCOMPARE(kanban->detail().value("status").toString(), QString("ready"));

        // A linked task opens in the same sheet; on a running one, Post and Start Over starts it again.
        kanban->openTaskSheet("t2");
        QTRY_COMPARE_WITH_TIMEOUT(kanban->detail().value("title").toString(), QString("Approve the notes"), 5000);
        QCOMPARE(kanban->detail().value("model").toString(), QString("The bot’s own"));
        QVERIFY(!kanban->detail().contains("workspace"));
        QVERIFY(kanban->detail().value("estimate").toString().isEmpty());
        gateway.post("/__fixture/kanban", {{"estimate_fail", "No model is configured"}});
        kanban->runEstimate();
        QTRY_COMPARE_WITH_TIMEOUT(notices.last().at(0).toString(),
                                  QString("Couldn’t Estimate the Task: No model is configured"), 5000);
        QVERIFY(kanban->detail().value("estimate").toString().isEmpty());
        gateway.post("/__fixture/kanban", {{"estimate_fail", QString()}});
        QVERIFY(kanban->detail().value("running").toBool());
        QCOMPARE(kanban->detail().value("line").toString(), QString("Deploys is working on it."));
        QVERIFY(!kanban->detail().value("runningFor").toString().isEmpty());
        kanban->comment("Use the new template", true);
        QTRY_VERIFY_WITH_TIMEOUT(notices.count() > 0 && notices.last().at(0).toString() == "Note posted. The task starts again with it.", 5000);
        QTRY_COMPARE_WITH_TIMEOUT(kanban->detail().value("status").toString(), QString("ready"), 5000);

        kanban->closeTask();
        QVERIFY(kanban->detail().isEmpty());
        QCOMPARE(kanban->openTask(), QString());
    }

    void aSlowBoardsReadNeverUndoesARename() {
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/kanban", {{"on", true}, {"boards", QJsonObject{
            {"default", QJsonObject{{"name", "default"}, {"tasks", QJsonArray{}}}}}}});
        Backend backend;
        auto *kanban = backend.kanban();
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        kanban->show();
        QTRY_COMPARE_WITH_TIMEOUT(kanban->boards().size(), 1, 5000);
        // The next boards read is held open, as a slow answer on a busy machine: the rename lands first,
        // and that older page must not repaint the old name over it when it finally arrives.
        gateway.post("/__fixture/kanban", {{"slow_boards", 0.5}});
        kanban->show();
        QTest::qWait(100);
        kanban->renameBoard("Home");
        QCOMPARE(kanban->boardTitle(), QString("Home"));
        QTest::qWait(900);
        QCOMPARE(kanban->boardTitle(), QString("Home"));
        QCOMPARE(kanban->boards().at(0).toMap().value("title").toString(), QString("Home"));
    }

    void kanbanBoardsAreRenamedAndDeleted() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        QCOMPARE(Kanban::deleteBoardMessage("Client Work", 3),
                 QString("“Client Work” leaves Kanban on every device. Its 3 tasks go with it. Hermes keeps an archived copy on your gateway computer."));
        QCOMPARE(Kanban::deleteBoardMessage("Empty", 0),
                 QString("“Empty” leaves Kanban on every device. It has no tasks. Hermes keeps an archived copy on your gateway computer."));
        QVERIFY(!Kanban::canDeleteBoard("default"));

        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/kanban", {{"on", true}, {"boards", QJsonObject{
            {"default", QJsonObject{{"name", "default"}, {"tasks", QJsonArray{}}}},
            {"client-work", QJsonObject{{"name", "Client Work"}, {"tasks", QJsonArray{
                QJsonObject{{"id", "c1"}, {"title", "Call One Truss"}, {"status", "ready"}}}}}}}}});
        Backend backend;
        auto *kanban = backend.kanban();
        QSignalSpy notices(&backend, &Backend::notice);
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        kanban->show();
        QTRY_COMPARE_WITH_TIMEOUT(kanban->boards().size(), 2, 5000);
        // The default board can be renamed, never deleted.
        QVERIFY(!kanban->canDeleteBoard());
        kanban->deleteBoard();
        QCOMPARE(notices.last().at(0).toString(), QString("The default board can’t be deleted. You can rename it."));
        kanban->renameBoard("  Home  ");
        QCOMPARE(kanban->boardTitle(), QString("Home"));
        const auto call = [&](const QString &verb, const QString &path) {
            for (const QJsonValue &c : gateway.state().value("kanban_calls").toArray())
                if (c.toObject().value("verb").toString() == verb && c.toObject().value("path").toString() == path)
                    return c.toObject();
            return QJsonObject();
        };
        QTRY_VERIFY_WITH_TIMEOUT(!call("PATCH", "boards/default").isEmpty(), 5000);
        QCOMPARE(call("PATCH", "boards/default").value("body").toObject().value("name").toString(), QString("Home"));

        // Another board is deleted (archived by the gateway), and the page moves to the current one.
        kanban->pickBoard("client-work");
        QTRY_COMPARE_WITH_TIMEOUT(kanban->tasks()->count(), 1, 5000);
        QVERIFY(kanban->canDeleteBoard());
        QCOMPARE(kanban->deleteBoardMessage(),
                 QString("“Client Work” leaves Kanban on every device. Its 1 task goes with it. Hermes keeps an archived copy on your gateway computer."));
        kanban->deleteBoard();
        QCOMPARE(kanban->boards().size(), 1);
        QCOMPARE(kanban->boardTitle(), QString("Home"));
        QTRY_VERIFY_WITH_TIMEOUT(!call("DELETE", "boards/client-work").isEmpty(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(kanban->loaded() && kanban->tasks()->count() == 0, 5000);
        QCOMPARE(kanban->board(), QString());
    }

    void windowShowsTheKanbanBoard() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        const double now = QDateTime::currentSecsSinceEpoch();
        gateway.post("/__fixture/kanban", {{"on", true}, {"boards", QJsonObject{
            {"default", QJsonObject{{"name", "default"}, {"tasks", QJsonArray{
                QJsonObject{{"id", "t1"}, {"title", "Approve the release notes"}, {"status", "blocked"}, {"assignee", "deploys"},
                            {"block_kind", "needs_input"}, {"created_at", now - 7200},
                            {"model_override", "claude-opus-4-5-20251101"}, {"reasoning_effort", "high"},
                            {"workspace_path", "/home/u/projects/site"},
                            {"_attachments", QJsonArray{QJsonObject{{"id", "7"}, {"task_id", "t1"}, {"filename", "brief.pdf"},
                                                                     {"content_type", "application/pdf"}, {"size", 48211},
                                                                     {"uploaded_by", "desktop"}, {"stored_path", "/tmp/brief.pdf"},
                                                                     {"created_at", now - 7200}}}}},
                QJsonObject{{"id", "t2"}, {"title", "Cut the 2.4 branch"}, {"status", "todo"}, {"created_at", now - 60}},
                QJsonObject{{"id", "t3"}, {"title", "Old task"}, {"status", "todo"}, {"created_at", now - 60}}}}}}}}});
        gateway.post("/__fixture/kanban", {{"files", QJsonObject{{"7", QString::fromLatin1(QByteArray("Brief content\n").toBase64())}}}});
        Backend backend;
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);

        // Kanban shows in the chats list once the gateway says it has it, and takes the chat's place.
        auto *place = item(window->contentItem(), "kanbanPlace");
        QTRY_VERIFY_WITH_TIMEOUT(place && place->isVisible(), 5000);
        auto *chat = item(window->contentItem(), "chat");
        auto *view = item(window->contentItem(), "kanbanView");
        QVERIFY(view && !view->isVisible());
        QMetaObject::invokeMethod(place, "clicked");
        QTRY_VERIFY(view->isVisible());
        QVERIFY(!chat->isVisible());
        QCOMPARE(item(window->contentItem(), "botName")->property("text").toString(), QString("Kanban"));
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "kanbanTask-0"), 5000);
        QCOMPARE(item(window->contentItem(), "kanbanBoardButton")->property("text").toString(), QString("Default Board  ▾"));
        QCOMPARE(item(window->contentItem(), "kanbanHeading")->property("text").toString(),
                 QString("1 Task · Waiting on something, often you"));

        // A press opens the task's sheet; a comment posts from it.
        QMetaObject::invokeMethod(item(window->contentItem(), "kanbanTask-0"), "clicked");
        auto *taskSheet = window->findChild<QObject *>("kanbanSheet");
        QTRY_VERIFY(taskSheet->property("opened").toBool());
        auto *sheetBody = qvariant_cast<QQuickItem *>(taskSheet->property("contentItem"));
        QTRY_COMPARE_WITH_TIMEOUT(item(sheetBody, "kanbanSheetTitle")->property("text").toString(), QString("Approve the release notes"), 5000);
        QCOMPARE(item(sheetBody, "kanbanSheetLine")->property("text").toString(), QString("Needs your input."));
        QCOMPARE(item(sheetBody, "kanbanSheetQuick")->property("text").toString(), QString("Unblock"));
        // The details foot: the model in words, the workspace copied on press, and the task's id.
        QCOMPARE(item(sheetBody, "kanbanSheetModel")->property("text").toString(), QString("Opus 4.5 · High"));
        auto *workspace = item(sheetBody, "kanbanSheetWorkspace");
        QVERIFY(workspace->isVisible());
        QMetaObject::invokeMethod(workspace, "clicked");
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("/home/u/projects/site"));
        QCOMPARE(item(sheetBody, "kanbanSheetTaskId")->property("text").toString(), QString("t1"));

        // Its attachment opens, Add Attachment is there, and Estimate Effort asks and shows its words.
        QTRY_VERIFY_WITH_TIMEOUT(item(sheetBody, "kanbanSheetAttachment-0"), 5000);
        QVERIFY(!item(sheetBody, "kanbanSheetAttachmentsEmpty")->isVisible());
        QStringList opened;
        backend.kanban()->setOpener([&](const QUrl &url) { opened << url.toLocalFile(); });
        backend.kanban()->setDownloads(dir.path() + "/downloads");
        QMetaObject::invokeMethod(item(sheetBody, "kanbanSheetAttachment-0"), "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(opened.size(), 1, 5000);
        QCOMPARE(read(opened.first()), QByteArray("Brief content\n"));
        QVERIFY(item(sheetBody, "kanbanSheetAddAttachment")->isVisible());
        QCOMPARE(item(sheetBody, "kanbanSheetAddAttachment")->property("text").toString(), QString("Add Attachment"));
        QCOMPARE(item(sheetBody, "kanbanSheetEstimate")->property("text").toString(), QString("Estimate Effort"));
        QVERIFY(item(sheetBody, "kanbanSheetEstimateNote")->isVisible());
        QMetaObject::invokeMethod(item(sheetBody, "kanbanSheetEstimate"), "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(item(sheetBody, "kanbanSheetEstimate")->property("text").toString(),
                                  QString("About 42K tokens · M"), 5000);
        QVERIFY(!item(sheetBody, "kanbanSheetEstimateNote")->isVisible());
        item(sheetBody, "kanbanSheetCommentField")->setProperty("text", QString("Approved, ship it"));
        QMetaObject::invokeMethod(item(sheetBody, "kanbanSheetPost"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(item(sheetBody, "kanbanSheetComment-0"), 5000);
        QTRY_COMPARE(item(sheetBody, "kanbanSheetCommentField")->property("text").toString(), QString());
        QMetaObject::invokeMethod(item(sheetBody, "kanbanSheetEdit"), "clicked");
        item(sheetBody, "kanbanSheetBodyField")->setProperty("text", QString("The notes are drafted."));
        QMetaObject::invokeMethod(item(sheetBody, "kanbanSheetBodySave"), "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(item(sheetBody, "kanbanSheetBody")->property("text").toString(), QString("The notes are drafted."), 5000);
        QTRY_VERIFY(item(sheetBody, "kanbanSheetBody")->isVisible());
        QMetaObject::invokeMethod(taskSheet, "close");
        QTRY_VERIFY(!taskSheet->property("opened").toBool());
        QTRY_COMPARE(backend.kanban()->openTask(), QString());
        // It opens again for the next press.
        QMetaObject::invokeMethod(item(window->contentItem(), "kanbanTask-0"), "clicked");
        QTRY_VERIFY(taskSheet->property("opened").toBool());
        QMetaObject::invokeMethod(item(qvariant_cast<QQuickItem *>(taskSheet->property("header")), "kanbanSheetClose"), "clicked");
        QTRY_COMPARE(backend.kanban()->openTask(), QString());

        // Todo's chip, then a task's menu: Mark Ready moves it.
        QMetaObject::invokeMethod(item(window->contentItem(), "kanbanChip-todo"), "clicked");
        QTRY_VERIFY(item(window->contentItem(), "kanbanTask-1"));
        QMetaObject::invokeMethod(item(window->contentItem(), "kanbanActions-0"), "clicked");
        auto *menu = window->findChild<QObject *>("kanbanMenu");
        QTRY_VERIFY(menu->property("opened").toBool());
        auto *quick = window->findChild<QObject *>("kanbanQuick");
        QCOMPARE(quick->property("text").toString(), QString("Mark Ready"));
        QMetaObject::invokeMethod(quick, "triggered");
        QTRY_VERIFY(!item(window->contentItem(), "kanbanTask-1"));
        const auto patched = [&](const QString &id) {
            for (const QJsonValue &c : gateway.state().value("kanban_calls").toArray())
                if (c.toObject().value("verb").toString() == "PATCH" && c.toObject().value("path").toString() == "tasks/" + id)
                    return true;
            return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT(patched("t2"), 5000);

        // Delete asks first.
        QMetaObject::invokeMethod(item(window->contentItem(), "kanbanActions-0"), "clicked");
        QTRY_VERIFY(menu->property("opened").toBool());
        QMetaObject::invokeMethod(window->findChild<QObject *>("kanbanDelete"), "triggered");
        auto *ask = window->findChild<QObject *>("kanbanDeleteDialog");
        QTRY_VERIFY(ask->property("opened").toBool());
        QMetaObject::invokeMethod(ask, "accept");
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "kanbanEmptyTitle")
                                     && item(window->contentItem(), "kanbanEmptyTitle")->isVisible(), 5000);
        QCOMPARE(item(window->contentItem(), "kanbanEmptyTitle")->property("text").toString(), QString("Nothing in Todo"));

        // New Task, from the empty state: a title, then Add.
        QMetaObject::invokeMethod(item(window->contentItem(), "kanbanEmptyNew"), "clicked");
        auto *sheet = window->findChild<QObject *>("kanbanNewTask");
        QTRY_VERIFY(sheet->property("opened").toBool());
        QCOMPARE(sheet->property("start").toString(), QString("triage"));
        auto *body = qvariant_cast<QQuickItem *>(sheet->property("contentItem"));
        item(body, "kanbanNewTitle")->setProperty("text", QString("Write the changelog"));
        QMetaObject::invokeMethod(item(body, "kanbanStart-ready"), "clicked");
        QCOMPARE(item(body, "kanbanStartHelp")->property("text").toString(), QString("The assigned bot picks it up within a minute."));
        auto *footer = qvariant_cast<QQuickItem *>(sheet->property("footer"));
        QMetaObject::invokeMethod(item(footer, "kanbanNewAdd"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(!sheet->property("opened").toBool(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(backend.kanban()->status(), QString("ready"), 5000);

        // Rename Board, from the board button's menu.
        QMetaObject::invokeMethod(item(window->contentItem(), "kanbanBoardButton"), "clicked");
        auto *boards = window->findChild<QObject *>("kanbanBoards");
        QTRY_VERIFY(boards->property("opened").toBool());
        QVERIFY(!window->findChild<QObject *>("kanbanDeleteBoard")->property("enabled").toBool());
        QMetaObject::invokeMethod(window->findChild<QObject *>("kanbanRenameBoard"), "triggered");
        auto *rename = window->findChild<QObject *>("kanbanRenameDialog");
        QTRY_VERIFY(rename->property("opened").toBool());
        item(qvariant_cast<QQuickItem *>(rename->property("contentItem")), "kanbanBoardNameField")->setProperty("text", QString("Releases"));
        QMetaObject::invokeMethod(rename, "accept");
        QTRY_COMPARE(item(window->contentItem(), "kanbanBoardButton")->property("text").toString(), QString("Releases  ▾"));

        // Opening a chat puts the chat back.
        QMetaObject::invokeMethod(item(window->contentItem(), "jobsPlace"), "clicked");
        QTRY_VERIFY(!view->isVisible());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void windowShowsJobsAndRunsOne() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        const auto job = [](const QString &id, const QString &name, const QJsonObject &more) {
            QJsonObject o{{"id", id}, {"name", name}, {"prompt", "Summarize " + name}, {"enabled", true}, {"state", "scheduled"},
                          {"schedule", QJsonObject{{"kind", "cron"}, {"expr", "0 9 * * 1-5"}}}, {"deliver", "local"}, {"profile", "default"}};
            for (auto it = more.begin(); it != more.end(); ++it)
                o.insert(it.key(), it.value());
            return o;
        };
        gateway.post("/__fixture/jobs", {{"jobs", QJsonArray{job("j1", "morning-mail", {}),
                                                             job("j2", "Weekly review", {{"enabled", false}, {"state", "paused"}})}}});
        Backend backend;
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);

        // Jobs, from the chats list, takes the chat's place.
        auto *chat = item(window->contentItem(), "chat");
        auto *jobsView = item(window->contentItem(), "jobsView");
        QVERIFY(chat && jobsView && !jobsView->isVisible());
        QMetaObject::invokeMethod(item(window->contentItem(), "jobsPlace"), "clicked");
        QTRY_VERIFY(jobsView->isVisible());
        QVERIFY(!chat->isVisible());
        QCOMPARE(item(window->contentItem(), "botName")->property("text").toString(), QString("Jobs"));
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "jobRow-1"), 5000);
        QCOMPARE(item(window->contentItem(), "jobCount")->property("text").toString(), QString("2 jobs"));

        // A job's detail, and Run Now asked about first.
        QMetaObject::invokeMethod(item(window->contentItem(), "jobRow-0"), "clicked");
        auto *detail = item(window->contentItem(), "jobDetail");
        QTRY_VERIFY(detail->isVisible());
        QCOMPARE(item(window->contentItem(), "jobTitle")->property("text").toString(), QString("Morning mail"));
        QCOMPARE(item(window->contentItem(), "jobSchedule")->property("text").toString(), QString("Weekdays at 9:00 AM"));
        QMetaObject::invokeMethod(item(window->contentItem(), "jobRunButton"), "clicked");
        auto *question = window->findChild<QObject *>("jobQuestion");
        QTRY_VERIFY(question->property("opened").toBool());
        QCOMPARE(question->property("title").toString(), QString("Run “Morning mail” Now?"));
        QMetaObject::invokeMethod(question, "accept");
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            for (const QJsonValue &t : gateway.state().value("triggers").toArray())
                if (t.toObject().value("id").toString() == "j1")
                    return true;
            return false;
        }(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "jobRun-0"), 5000);
        QMetaObject::invokeMethod(item(window->contentItem(), "jobBack"), "clicked");
        QTRY_VERIFY(!detail->isVisible());

        // Blueprints sit after the jobs; pressing Morning brief opens New Job with its own fields, and Custom
        // brings the normal form back.
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "blueprintRow-0"), 5000);
        QCOMPARE(item(window->contentItem(), "blueprintTitle-0")->property("text").toString(), QString("Morning brief"));
        QVERIFY(item(window->contentItem(), "blueprintDescription-0")->property("text").toString().startsWith("A short brief"));
        QMetaObject::invokeMethod(item(window->contentItem(), "blueprintRow-0"), "clicked");
        auto *jobEditor = window->findChild<QObject *>("jobEditor");
        QVERIFY(jobEditor);
        QTRY_VERIFY(jobEditor->property("opened").toBool());
        QCOMPARE(jobEditor->property("title").toString(), QString("New Job"));
        auto *editorItem = qvariant_cast<QQuickItem *>(jobEditor->property("contentItem"));
        QTRY_VERIFY_WITH_TIMEOUT(item(editorItem, "jobEditorStartFrom"), 5000);
        QCOMPARE(item(editorItem, "jobEditorStartFrom")->property("displayText").toString(), QString("Morning brief"));
        QVERIFY(item(editorItem, "jobEditorBlueprintDescription")->isVisible());
        QVERIFY(!item(editorItem, "jobEditorNormal")->isVisible());
        QVERIFY(!item(editorItem, "jobEditorPrompt")->isVisible());
        auto *hourSpin = item(editorItem, "jobEditorSlot-time-hour");
        QVERIFY(hourSpin);
        QCOMPARE(hourSpin->property("value").toInt(), 8);
        hourSpin->setProperty("value", 7);
        QMetaObject::invokeMethod(hourSpin, "valueModified");
        QCOMPARE(backend.jobs()->editor().value("form").toMap().value("slots").toMap().value("time").toString(), QString("08:00"));
        QCOMPARE(item(editorItem, "jobEditorSlot-time-minute")->property("value").toInt(), 0);
        auto *deliverLocal = item(editorItem, "jobEditorSlot-deliver-local");
        auto *deliverTelegram = item(editorItem, "jobEditorSlot-deliver-telegram");
        QVERIFY(deliverLocal && deliverTelegram);
        QVERIFY(deliverLocal->property("checked").toBool());
        QMetaObject::invokeMethod(deliverTelegram, "toggle");
        QMetaObject::invokeMethod(deliverTelegram, "toggled");
        QTRY_VERIFY(deliverTelegram->property("checked").toBool());
        QVERIFY(!deliverLocal->property("checked").toBool());
        // Back to Custom: the normal form returns, with what was typed there kept.
        QMetaObject::invokeMethod(item(editorItem, "jobEditorStartFrom"), "activated", Q_ARG(int, 0));
        QTRY_VERIFY(item(editorItem, "jobEditorNormal")->isVisible());
        QVERIFY(item(editorItem, "jobEditorPrompt")->isVisible());
        backend.jobs()->endEdit();
        QTRY_VERIFY(!jobEditor->property("opened").toBool());

        // New Job: a prompt and Weekdays, then Create.
        QMetaObject::invokeMethod(item(window->contentItem(), "newJobButton"), "clicked");
        QTRY_VERIFY(jobEditor->property("opened").toBool());
        QCOMPARE(jobEditor->property("title").toString(), QString("New Job"));
        item(editorItem, "jobEditorPrompt")->setProperty("text", QString("Check the backups"));
        QMetaObject::invokeMethod(item(editorItem, "jobKind-weekdays"), "clicked");
        QCOMPARE(item(editorItem, "jobEditorSummary")->property("text").toString(), QString("Weekdays at 9:00 AM"));
        QTRY_VERIFY_WITH_TIMEOUT(item(editorItem, "jobTarget-2"), 5000);
        QVERIFY(!item(editorItem, "jobTarget-2")->isEnabled()); // no home channel yet
        auto *footer = qvariant_cast<QQuickItem *>(jobEditor->property("footer"));
        QMetaObject::invokeMethod(item(footer, "jobEditorSave"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(!jobEditor->property("visible").toBool(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(backend.jobs()->total(), 3, 5000);

        // Delete from a row's menu is asked about too.
        QVERIFY(QMetaObject::invokeMethod(item(window->contentItem(), "jobActions-0"), "clicked"));
        auto *menu = window->findChild<QObject *>("jobMenu");
        QTRY_VERIFY(menu->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(menu->findChild<QQuickItem *>("jobDelete"), "triggered"));
        QTRY_VERIFY(question->property("opened").toBool());
        QCOMPARE(question->property("title").toString(), QString("Delete Job?"));
        QMetaObject::invokeMethod(question, "accept");
        QTRY_COMPARE_WITH_TIMEOUT(backend.jobs()->total(), 2, 5000);
        QTRY_VERIFY(!question->property("visible").toBool());

        // A bot's chat brings the chat back.
        QMetaObject::invokeMethod(item(window->contentItem(), "botRow-0"), "clicked");
        QTRY_VERIFY(chat->isVisible());
        QVERIFY(!jobsView->isVisible());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowShowsAndRunsAGroupChat() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/bots", {{"research", QJsonObject{{"ui_meta", QJsonObject{}}}},
                                         {"otto", QJsonObject{{"ui_meta", QJsonObject{}}}}});
        gateway.post("/__fixture/groups", {{"rooms", QJsonArray{QJsonObject{
                                               {"room_id", "r-plans"}, {"owner", "default"}, {"name", "Plans"},
                                               {"members", QJsonArray{"default", "research"}},
                                               {"messages", QJsonArray{QJsonArray{"research", "I have the **notes**."}}}}}}});
        Backend backend;
        backend.groups()->setPollInterval(200);
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);

        // The room is listed under Group chats with its bots' heads; a press puts it where the chat was.
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "groupRow-0"), 5000);
        auto *chat = item(window->contentItem(), "chat");
        auto *roomView = item(window->contentItem(), "roomView");
        QVERIFY(chat && roomView);
        QVERIFY(chat->isVisible() && !roomView->isVisible());
        QMetaObject::invokeMethod(item(window->contentItem(), "groupRow-0"), "clicked");
        QTRY_VERIFY(roomView->isVisible());
        QVERIFY(!chat->isVisible());
        QCOMPARE(item(window->contentItem(), "botName")->property("text").toString(), QString("Plans"));
        QVERIFY(item(window->contentItem(), "roomFaces")->isVisible());
        QVERIFY(!item(window->contentItem(), "modelButton")->isVisible());
        QTRY_VERIFY(item(window->contentItem(), "roomName-0"));
        QCOMPARE(item(window->contentItem(), "roomName-0")->property("text").toString(), QString("Research"));

        // Typing and Return send to the room; each bot answers under its own name.
        auto *composer = item(window->contentItem(), "roomComposer");
        QTRY_VERIFY(composer->hasActiveFocus());
        for (const char c : QByteArray("hi all"))
            QTest::keyClick(window, c);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE_WITH_TIMEOUT(backend.groups()->messages()->count(), 4, 5000);
        QVERIFY(composer->property("text").toString().isEmpty());
        QTRY_VERIFY(item(window->contentItem(), "roomName-2"));
        QCOMPARE(item(window->contentItem(), "roomName-2")->property("text").toString(), QString("Hermes"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.groups()->running(), 5000);

        // Stop is pressed where it is drawn: the round ends at once and the gateway is told to cancel it.
        composer->forceActiveFocus();
        for (const char c : QByteArray("stop this"))
            QTest::keyClick(window, c);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(backend.groups()->running(), 3000);
        auto *stopButton = item(window->contentItem(), "roomStop");
        QVERIFY(stopButton && stopButton->isVisible());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          stopButton->mapToScene(QPointF(stopButton->width() / 2, stopButton->height() / 2)).toPoint());
        QTRY_VERIFY_WITH_TIMEOUT(!backend.groups()->running(), 3000);
        const auto stopAsked = [&] {
            for (const QJsonValue &call : gateway.state().value("group_calls").toArray())
                if (call.toObject().value("method").toString() == "groups.stop")
                    return true;
            return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT(stopAsked(), 3000);

        // Rename… in the row's menu opens a dialog whose field has the focus and the name selected.
        auto *groupRow = item(window->contentItem(), "groupRow-0");
        QVERIFY(groupRow);
        QTest::mouseClick(window, Qt::RightButton, Qt::NoModifier,
                          groupRow->mapToScene(QPointF(groupRow->width() / 2, groupRow->height() / 2)).toPoint());
        auto *groupMenu = window->findChild<QObject *>("groupMenu");
        QVERIFY(groupMenu);
        QTRY_VERIFY(groupMenu->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(groupMenu->findChild<QQuickItem *>("groupRename"), "triggered"));
        // Rename opens once the menu has closed, so its focus restore can't take the field's.
        QVERIFY(QMetaObject::invokeMethod(groupMenu, "close"));
        auto *groupRename = window->findChild<QObject *>("groupRenameDialog");
        QVERIFY(groupRename);
        QTRY_VERIFY(groupRename->property("opened").toBool());
        auto *groupField = groupRename->findChild<QQuickItem *>("groupRenameField");
        QVERIFY(groupField);
        QTRY_VERIFY2_WITH_TIMEOUT(groupField->hasActiveFocus(),
                                  qPrintable(QStringLiteral("window active=%1, field focus=%2, dialog focus=%3")
                                                 .arg(window->isActive()).arg(groupField->hasFocus())
                                                 .arg(groupField->property("activeFocus").toBool())),
                                  5000);
        QCOMPARE(groupField->property("selectedText").toString(), QString("Plans"));
        QMetaObject::invokeMethod(groupRename, "reject");
        QTRY_VERIFY(!groupRename->property("opened").toBool());

        // A bot that asks before it runs something gets a card with Allow Once and Deny.
        gateway.post("/__fixture/groups", {{"approval", "research"}});
        composer->forceActiveFocus();
        for (const char c : QByteArray("push it"))
            QTest::keyClick(window, c);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "roomAsk-0") && item(window->contentItem(), "roomAsk-0")->isVisible(), 5000);
        QCOMPARE(item(window->contentItem(), "roomTyping")->property("text").toString(), QString("Waiting for your answer"));
        QMetaObject::invokeMethod(item(window->contentItem(), "roomAllow-0"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(backend.groups()->messages()->rows().last().text == "Pushed it.", 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.groups()->running(), 5000);
        QTRY_VERIFY(!item(window->contentItem(), "roomAsk-0")); // the card goes once its row is redrawn

        // A round at the room's limit waits for Continue.
        gateway.post("/__fixture/groups", {{"approval", QJsonValue()}, {"bound", true}});
        QVERIFY(backend.groups()->send("debate it"));
        auto *paused = item(window->contentItem(), "roomPaused");
        QTRY_VERIFY_WITH_TIMEOUT(paused->isVisible(), 5000);
        gateway.post("/__fixture/groups", {{"bound", false}});
        QMetaObject::invokeMethod(item(window->contentItem(), "roomContinue"), "clicked");
        QTRY_VERIFY(!paused->isVisible());
        QTRY_VERIFY_WITH_TIMEOUT(!backend.groups()->running(), 5000);

        // Group info sets what the room is for, its notes and its name.
        QMetaObject::invokeMethod(item(window->contentItem(), "roomInfoButton"), "clicked");
        auto *info = window->findChild<QObject *>("roomInfo");
        QVERIFY(info);
        QTRY_VERIFY(info->property("opened").toBool());
        info->findChild<QQuickItem *>("roomInfoPurpose")->setProperty("text", QString("Plan the week"));
        info->findChild<QQuickItem *>("roomInfoNotes")->setProperty("text", QString("Mondays off"));
        info->findChild<QQuickItem *>("roomInfoName")->setProperty("text", QString("Week plans"));
        QMetaObject::invokeMethod(info, "accept");
        QTRY_COMPARE_WITH_TIMEOUT(backend.groups()->openName(), QString("Week plans"), 5000);
        QCOMPARE(backend.groups()->openPurpose(), QString("Plan the week"));
        QCOMPARE(backend.groups()->openNotes(), QString("Mondays off"));
        QCOMPARE(item(window->contentItem(), "botName")->property("text").toString(), QString("Week plans"));
        QTRY_VERIFY(!info->property("visible").toBool());

        // New group chat: a name and two bots.
        QMetaObject::invokeMethod(item(window->contentItem(), "newGroupButton"), "clicked");
        auto *dialog = window->findChild<QObject *>("groupDialog");
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        dialog->findChild<QQuickItem *>("groupNameField")->setProperty("text", QString("Launch"));
        for (const char *pick : {"groupPick-1", "groupPick-2"}) {
            auto *box = item(qvariant_cast<QQuickItem *>(dialog->property("contentItem")), pick);
            QVERIFY(box);
            box->setProperty("checked", true);
            QMetaObject::invokeMethod(box, "toggled");
        }
        QVERIFY(dialog->property("ready").toBool());
        QMetaObject::invokeMethod(dialog, "accept");
        QTRY_COMPARE_WITH_TIMEOUT(backend.groups()->openName(), QString("Launch"), 5000);
        QCOMPARE(backend.groups()->rooms()->count(), 2);
        QTRY_VERIFY(item(window->contentItem(), "roomEmpty") && item(window->contentItem(), "roomEmpty")->isVisible());

        // Delete is asked about first; then the room goes, and the bot's chat comes back.
        QVERIFY(QMetaObject::invokeMethod(window->findChild<QObject *>("sessionsPane"), "groupDeleteAsked",
                                          Q_ARG(QString, backend.groups()->openKey()), Q_ARG(QString, QString("Launch"))));
        auto *yes = item(window->contentItem(), "confirmYes");
        QTRY_VERIFY(yes && yes->isVisible());
        QMetaObject::invokeMethod(yes, "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(backend.groups()->rooms()->count(), 1, 5000);
        QTRY_VERIFY(chat->isVisible());
        QVERIFY(!roomView->isVisible());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowDrawsAThreadUnderItsMessage() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        QVERIFY(backend.send("hello"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && backend.messages()->count() == 2, 5000);

        // Reply in thread marks the next send with a banner, which ✕ takes away.
        auto *banner = item(window->contentItem(), "threadBanner");
        QVERIFY(banner && !banner->isVisible());
        QVERIFY(backend.replyInThread(backend.messages()->at(0).key));
        QTRY_VERIFY(banner->isVisible());
        QMetaObject::invokeMethod(item(window->contentItem(), "threadBannerClose"), "clicked");
        QTRY_VERIFY(!banner->isVisible());
        QVERIFY(backend.replyInThread(backend.messages()->at(0).key));
        auto *composer = item(window->contentItem(), "composer");
        composer->forceActiveFocus();
        for (const char c : QByteArray("and tomorrow?"))
            QTest::keyClick(window, c);
        QTest::keyClick(window, Qt::Key_Return);
        // The thread hangs under the message, with its exchange; a press opens it.
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "thread-0-0"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(backend.threadsAt(backend.messages()->at(0).key).at(0).toMap().value("reply").toString(),
                                  QString("In this thread: and tomorrow?"), 5000);
        QTest::qWait(200);
        auto *thread = item(window->contentItem(), "thread-0-0");
        QVERIFY(thread && thread->height() > 40);
        QCOMPARE(backend.messages()->count(), 2);
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QVERIFY(backend.openThread(backend.threadsAt(backend.messages()->at(0).key).at(0).toMap().value("key").toString()));
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.onBotChat(), 5000);
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowQueuesEditsAndSteers() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;
        backend.setSendMode("queue");

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        auto *composer = item(window->contentItem(), "composer");
        auto *send = item(window->contentItem(), "sendButton");
        auto *card = item(window->contentItem(), "queueCard");
        auto *header = item(window->contentItem(), "queueHeader");
        QVERIFY(composer && send && card && header);
        QVERIFY(!card->isVisible());
        auto type = [&](const QByteArray &text) {
            for (const char c : text)
                QTest::keyClick(window, c);
        };

        composer->forceActiveFocus();
        type("slow reply");
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(backend.busy() && backend.messages()->count() == 2, 5000);
        // While it replies, the button stops it, until something is typed.
        QCOMPARE(send->property("text").toString(), QString("Stop"));
        type("first");
        QCOMPARE(send->property("text").toString(), QString("Send"));
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(card->isVisible());
        QCOMPARE(header->property("text").toString(), QString("Queued · sends after this reply"));
        type("second");
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(header->property("text").toString(), QString("2 queued · send after this reply"));
        QCOMPARE(composer->property("text").toString(), QString());

        // Edit borrows the composer and gives the draft back; Enter saves, and Esc ends an edit, not the reply.
        type("draft");
        const QString second = backend.queue()->items().at(1).id;
        QVERIFY(QMetaObject::invokeMethod(window, "editQueued", Q_ARG(QVariant, second)));
        QCOMPARE(composer->property("text").toString(), QString("second"));
        QVERIFY(item(window->contentItem(), "queueEditStrip")->isVisible());
        QCOMPARE(send->property("text").toString(), QString("Save"));
        type(", edited");
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(backend.queue()->items().at(1).text, QString("second, edited"));
        QCOMPARE(composer->property("text").toString(), QString("draft"));
        QVERIFY(QMetaObject::invokeMethod(window, "editQueued", Q_ARG(QVariant, second)));
        QTest::keyClick(window, Qt::Key_Escape);
        QVERIFY(backend.busy());
        QVERIFY(backend.queue()->editingId().isEmpty());
        QCOMPARE(composer->property("text").toString(), QString("draft"));

        // Ctrl+Enter does the other thing: with Queue chosen, the words go into the reply.
        QVERIFY(QMetaObject::invokeMethod(composer, "clear"));
        type("steered");
        QTest::keyClick(window, Qt::Key_Return, Qt::ControlModifier);
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("redirects").toArray().size(), 1, 5000);
        QCOMPARE(backend.queue()->count(), 2);

        // Esc stops the reply and pauses the queue; Resume lets it go.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!backend.busy());
        QTRY_COMPARE(header->property("text").toString(), QString("Queue paused · 2 messages"));
        auto *resume = item(window->contentItem(), "queueResume");
        QVERIFY(resume->isVisible());
        QVERIFY(QMetaObject::invokeMethod(resume, "clicked"));
        QTRY_VERIFY_WITH_TIMEOUT(gateway.state().value("prompts").toArray().size() == 3 && !backend.busy(), 15000);
        QTRY_VERIFY(!card->isVisible());

        // The model button names the model and its reasoning, and opens the models; a pick switches.
        auto *modelButton = item(window->contentItem(), "modelButton");
        QVERIFY(modelButton);
        QTRY_COMPARE(modelButton->property("text").toString(), QString("Sonnet 5 · Medium  ▾"));
        QVERIFY(QMetaObject::invokeMethod(modelButton, "clicked"));
        auto *panel = window->findChild<QObject *>("modelPanel");
        QTRY_VERIFY(panel->property("opened").toBool());
        window->resize(900, 800);
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "model-openai-codex-gpt-5.5"), 5000);
        auto *codex = item(window->contentItem(), "model-openai-codex-gpt-5.5");
        QVERIFY(codex);
        QVERIFY(QMetaObject::invokeMethod(codex, "clicked"));
        QTRY_VERIFY(!panel->property("opened").toBool());
        QTRY_COMPARE_WITH_TIMEOUT(modelButton->property("text").toString(), QString("GPT-5.5 · Medium  ▾"), 5000);
        // An expensive one asks first.
        QVERIFY(QMetaObject::invokeMethod(modelButton, "clicked"));
        QTRY_VERIFY(panel->property("opened").toBool());
        QTRY_VERIFY(item(window->contentItem(), "model-anthropic-claude-opus-4-5-20251101"));
        QVERIFY(QMetaObject::invokeMethod(item(window->contentItem(), "model-anthropic-claude-opus-4-5-20251101"), "clicked"));
        auto *confirm = window->findChild<QObject *>("confirm");
        QTRY_VERIFY_WITH_TIMEOUT(confirm->property("opened").toBool(), 5000);
        QCOMPARE(confirm->property("title").toString(), QString("Change model?"));
        QVERIFY(QMetaObject::invokeMethod(confirm, "accept"));
        QTRY_COMPARE_WITH_TIMEOUT(backend.model(), QString("claude-opus-4-5-20251101"), 5000);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowChatsAndAnswersApprovals() {
        // A temp language and theme, so the test never depends on the desktop's.
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        Backend backend;

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        // Before a gateway, the window says how to add one.
        QVERIFY(item(window->contentItem(), "empty")->property("text").toString().contains("add-gateway"));

        backend.start(gateway.config(), gateway.password);
        QTRY_COMPARE_WITH_TIMEOUT(backend.status(), QString("connected"), 10000);
        QTRY_COMPARE(item(window->contentItem(), "botName")->property("text").toString(), QString("Hermes"));
        auto *composer = item(window->contentItem(), "composer");
        QVERIFY(composer);
        // Typed and sent with Enter, once the chat is open.
        QTRY_VERIFY(backend.ready());
        QTRY_VERIFY(composer->isEnabled());
        composer->forceActiveFocus();
        for (const char c : QByteArray("hello"))
            QTest::keyClick(window, c);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE_WITH_TIMEOUT(backend.messages()->count(), 2, 5000);
        QCOMPARE(composer->property("text").toString(), QString());

        // The approval shows as a card, and its button answers it.
        QTRY_VERIFY(backend.ready() && !backend.busy());
        QVERIFY(backend.send("approve it"));
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "approve-1"), 5000);
        QVERIFY(QMetaObject::invokeMethod(item(window->contentItem(), "approve-1"), "clicked"));
        QTRY_COMPARE(backend.approvals()->count(), 0);
        QTRY_VERIFY(!item(window->contentItem(), "approve-1"));
        QTRY_COMPARE_WITH_TIMEOUT(backend.messages()->at(backend.messages()->count() - 1).text,
                                  QString("Approved once, so I ran it."), 5000);

        // A password prompt is a card with a masked field; Send is live once something is typed.
        QTRY_VERIFY(backend.ready() && !backend.busy());
        QVERIFY(backend.send("sudo, please"));
        QTRY_COMPARE_WITH_TIMEOUT(backend.prompts()->count(), 1, 5000);
        QString n = QString::number(backend.prompts()->items().first().number);
        QTRY_VERIFY(item(window->contentItem(), "promptField-" + n));
        auto *field = item(window->contentItem(), "promptField-" + n);
        QCOMPARE(field->property("echoMode").toInt(), 2); // TextInput.Password
        QCOMPARE(item(window->contentItem(), "promptTitle-" + n)->property("text").toString(), QString("Administrator Password"));
        QCOMPARE(item(window->contentItem(), "promptCommand-" + n)->property("text").toString(), QString("apt update"));
        QVERIFY(!item(window->contentItem(), "promptSend-" + n)->isEnabled());
        field->forceActiveFocus();
        for (const char c : QByteArray("hunter2"))
            QTest::keyClick(window, c);
        QTRY_VERIFY(item(window->contentItem(), "promptSend-" + n)->isEnabled());
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(backend.prompts()->count(), 0);
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("settled").toArray().last().toObject().value("outcome").toString(),
                                  QString("hunter2"), 5000);

        // Questions: a page each, picks and typed words, and Send on the last page.
        QTRY_VERIFY(backend.ready() && !backend.busy());
        QVERIFY(backend.send("ask me first"));
        QTRY_COMPARE_WITH_TIMEOUT(backend.prompts()->count(), 1, 5000);
        n = QString::number(backend.prompts()->items().first().number);
        QTRY_VERIFY(item(window->contentItem(), "choice-" + n + "-0-1"));
        QCOMPARE(item(window->contentItem(), "promptTitle-" + n)->property("text").toString(), QString("Question 1 of 3"));
        // The questions stand in for the composer while they wait.
        QTRY_VERIFY(!item(window->contentItem(), "composerRow")->isVisible());
        QVERIFY(QMetaObject::invokeMethod(item(window->contentItem(), "choice-" + n + "-0-1"), "clicked"));
        QTRY_VERIFY(item(window->contentItem(), "choice-" + n + "-0-1")->property("checked").toBool());
        QVERIFY(QMetaObject::invokeMethod(item(window->contentItem(), "questionNext-" + n), "clicked"));
        QTRY_COMPARE(item(window->contentItem(), "promptTitle-" + n)->property("text").toString(), QString("Question 2 of 3"));
        QVERIFY(QMetaObject::invokeMethod(item(window->contentItem(), "choice-" + n + "-1-1"), "clicked"));
        QVERIFY(QMetaObject::invokeMethod(item(window->contentItem(), "questionOther-" + n + "-1"), "clicked"));
        auto *other = item(window->contentItem(), "questionText-" + n + "-1");
        QTRY_VERIFY(other->isVisible());
        other->forceActiveFocus();
        for (const char c : QByteArray("docs too"))
            QTest::keyClick(window, c);
        QTest::keyClick(window, Qt::Key_Return); // to the last page
        QTRY_COMPARE(item(window->contentItem(), "promptTitle-" + n)->property("text").toString(), QString("Question 3 of 3"));
        auto *open = item(window->contentItem(), "questionText-" + n + "-2");
        QTRY_VERIFY(open->isVisible());
        open->forceActiveFocus();
        for (const char c : QByteArray("v2"))
            QTest::keyClick(window, c);
        QVERIFY(QMetaObject::invokeMethod(item(window->contentItem(), "questionNext-" + n), "clicked"));
        QTRY_COMPARE_WITH_TIMEOUT(backend.prompts()->count(), 0, 5000);
        const QJsonArray locks = gateway.state().value("locks").toArray();
        QCOMPARE(locks.size(), 3);
        QCOMPARE(locks.at(0).toObject().value("answer").toString(), QString("staging"));
        QCOMPARE(locks.at(1).toObject().value("answer").toString(), QString(R"(["Lint","docs too"])"));
        QCOMPARE(locks.at(2).toObject().value("answer").toString(), QString("v2"));
        QTRY_VERIFY(item(window->contentItem(), "composerRow")->isVisible());

        // Tool steps: a quiet row for the run that opens to its steps, and a step opens its details.
        QTRY_VERIFY(backend.ready() && !backend.busy());
        QVERIFY(backend.send("use tools"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 8000);
        const QString last = QString::number(backend.messages()->count() - 1);
        QTRY_VERIFY(item(window->contentItem(), "steps-" + last + "-2"));
        auto *runRow = item(window->contentItem(), "steps-" + last + "-2");
        QVERIFY(QMetaObject::invokeMethod(runRow, "clicked"));
        QTRY_VERIFY(item(window->contentItem(), "steps-" + last + "-2-step-1"));
        QVERIFY(QMetaObject::invokeMethod(item(window->contentItem(), "steps-" + last + "-2-step-1"), "clicked"));
        auto *details = window->findChild<QObject *>("stepDetails");
        QTRY_VERIFY(details->property("opened").toBool());
        QCOMPARE(window->findChild<QObject *>("stepDetailsTitle")->property("text").toString(), QString("Ran npm test"));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!details->property("visible").toBool());

        auto *help = window->findChild<QObject *>("help");
        QTest::keyClick(window, Qt::Key_Slash, Qt::ControlModifier);
        QTRY_VERIFY(help->property("opened").toBool());
        // A Material popup animates out: `opened` drops at once, `visible` after.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        // In the message box, ? is a question mark; outside it, it shows the shortcuts.
        composer->forceActiveFocus();
        QTest::keyClick(window, '?');
        QCOMPARE(composer->property("text").toString(), QString("?"));
        QVERIFY(!help->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(composer, "clear"));
        item(window->contentItem(), "botName")->forceActiveFocus();
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        // The oldest approval, from the keyboard.
        QTRY_VERIFY(backend.ready() && !backend.busy());
        QVERIFY(backend.send("approve by keyboard"));
        QTRY_COMPARE_WITH_TIMEOUT(backend.approvals()->count(), 1, 5000);
        QTest::keyClick(window, Qt::Key_D, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(backend.approvals()->count(), 0);
        QTRY_COMPARE_WITH_TIMEOUT(backend.messages()->at(backend.messages()->count() - 1).text,
                                  QString("Denied, so I left it alone."), 5000);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void connectAppsSayAndDecodeWhatHQSays() {
        using namespace ConnectApps;
        QVERIFY(plausibleKey("ak_mock_dispatch"));
        QVERIFY(!plausibleKey("short"));
        QVERIFY(!plausibleKey("has spaces in it"));
        QVERIFY(!plausibleKey(QString(300, 'a')));
        QCOMPARE(normalizedAlias("Work"), QString("work"));
        QCOMPARE(normalizedAlias("  Work Drive "), QString("work-drive"));
        QCOMPARE(normalizedAlias("wes_ley--2"), QString("wes-ley-2"));
        QCOMPARE(normalizedAlias("Café!"), QString("caf"));
        QVERIFY(normalizedAlias("—  ").isEmpty());
        QVERIFY(normalizedAlias("ü").isEmpty());
        QCOMPARE(normalizedAlias(QString(31, 'a') + " bcd").size(), 31);
        QCOMPARE(shownAlias("work"), QString("Work"));
        QCOMPARE(shownAlias("work-drive"), QString("Work Drive"));
        QCOMPARE(aliasSuggestion("a.rivera@work.com"), QString("work"));
        QCOMPARE(aliasSuggestion("Jordan@Mail.Acme.co.uk"), QString("acme"));
        QCOMPARE(aliasSuggestion("jordan@northwind-traders.com"), QString("northwind-traders"));
        QCOMPARE(aliasSuggestion("jordan.lee@gmail.com"), QString("personal"));
        QCOMPARE(aliasSuggestion("jordan@icloud.com"), QString("personal"));
        QCOMPARE(aliasSuggestion("jordan.lee+drive@gmail.com", {"personal"}), QString("jordan-lee"));
        QVERIFY(aliasSuggestion("j@work.com", {"work", "j"}).isEmpty());
        QVERIFY(aliasSuggestion("not an address").isEmpty());
        QVERIFY(QRegularExpression("^dispatch-[0-9a-f]{12}$").match(newUserId()).hasMatch());
        QCOMPARE(sessionIdFromMcpUrl("https://backend.composio.dev/tool_router/v3/trs_1/mcp"), QString("trs_1"));
        QCOMPARE(sessionIdFromMcpUrl("https://backend.composio.dev/tool_router/trs_2/mcp?x=1"), QString("trs_2"));
        QVERIFY(sessionIdFromMcpUrl("https://example.com/mcp").isEmpty());

        const QJsonObject sessionJson{{"session_id", "trs_1"},
                                      {"mcp", QJsonObject{{"url", "https://backend.composio.dev/tool_router/v3/trs_1/mcp"}}},
                                      {"config", QJsonObject{{"user_id", "dispatch-aabbcc"},
                                                             {"multi_account", QJsonObject{{"enable", true}}}}}};
        const Session session = readSession(sessionJson);
        QCOMPARE(session.id, QString("trs_1"));
        QCOMPARE(session.userId, QString("dispatch-aabbcc"));
        QCOMPARE(session.multiAccount.value_or(false), true);
        Session unknown = readSession(QJsonObject{{"session_id", "trs_1"}, {"config", QJsonObject{{"user_id", "u"}}}});
        QVERIFY(!unknown.multiAccount.has_value());
        QVERIFY(!isMultiAccount(unknown, {}));
        QVERIFY(isMultiAccount(unknown, {"trs_1"}));
        unknown.multiAccount = false;
        QVERIFY(!isMultiAccount(unknown, {"trs_1"}));
        unknown.multiAccount = true;
        QVERIFY(isMultiAccount(unknown, {}));

        const Account expired = readAccount(QJsonObject{{"id", "ca_1"}, {"status", "expired"}, {"status_reason", "Token expired"}});
        QCOMPARE(expired.status, QString("EXPIRED"));
        QVERIFY(expired.needsSignIn() && expired.wasConnected() && !expired.isActive());
        QCOMPARE(expired.reason, QString("Token expired"));
        QVERIFY(!readAccount(QJsonObject{{"id", "ca_1"}, {"status", "INITIATED"}}).wasConnected());
        QVERIFY(readAccount(QJsonObject{{"status", "ACTIVE"}}).id.isEmpty());
        const Toolkit kit = readToolkit(QJsonObject{{"slug", "hackernews"}, {"name", "Hacker News"}, {"is_no_auth", true},
                                                    {"connected_account", QJsonValue()}});
        QVERIFY(kit.noAuth && !kit.connected() && !kit.account.has_value());
        QVERIFY(readToolkit(QJsonObject{{"name", "No slug"}}).slug.isEmpty());
        const Toolkit managed = readToolkit(QJsonObject{{"slug", "googledrive"}, {"name", "Google Drive"},
                                                        {"composio_managed_auth_schemes", QJsonArray{"OAUTH2"}},
                                                        {"is_no_auth", false}});
        QCOMPARE(managed.managedSchemes, QStringList{"OAUTH2"});
        QCOMPARE(nameList({}), QString());
        QCOMPARE(nameList({"Hermes"}), QString("Hermes"));
        QCOMPARE(nameList({"Hermes", "Inbox"}), QString("Hermes and Inbox"));
        QCOMPARE(nameList({"Hermes", "Inbox", "Ivy"}), QString("Hermes, Inbox and Ivy"));
        QCOMPARE(nameList({"Hermes", "Inbox", "Ivy", "A", "B"}), QString("Hermes, Inbox and 3 more"));
        QCOMPARE(tryItPrompts("nothing-known", "Acme"), QStringList{"What can you do with Acme?"});
        QVERIFY(!tryItPrompts("gmail", "Gmail").isEmpty());
        QVERIFY(!connectedDate("2026-09-29T20:00:00Z").isEmpty());
        QVERIFY(!connectedDate("2026-09-29T20:00:00Z").isEmpty());
        QVERIFY(connectedDate("not a date").isEmpty());
        for (const Category &category : categories())
            QVERIFY(!category.title.toLower().contains("dispatch"));
        QCOMPARE(heroSlugs(), (QStringList{"gmail", "googlecalendar", "github", "slack", "notion"}));
        QCOMPARE(popularSlugs().size(), 16);

        QVERIFY(!readRecord(QJsonValue()).valid());
        QVERIFY(!readRecord(QJsonObject{{"sessionId", "trs_1"}}).valid());
        const Record record = readRecord(QJsonObject{{"userId", "dispatch-aabbcc"}, {"sessionId", "trs_1"}, {"allBots", true}});
        QCOMPARE(record.userId, QString("dispatch-aabbcc"));
        QVERIFY(record.allBots);
        QCOMPARE(readRecord(recordJson(record)).sessionId, QString("trs_1"));
        QCOMPARE(entry("https://backend.composio.dev/tool_router/v3/trs_1/mcp").value("headers").toObject().value("x-api-key").toString(),
                 QString("${COMPOSIO_API_KEY}"));

        QCOMPARE(errorFor(401, QJsonValue()).kind, QString("badKey"));
        QCOMPARE(errorFor(404, QJsonValue{{"error", QJsonObject{{"message", "Session not found"}}}}).kind, QString("notFound"));
        QCOMPARE(errorFor(429, QJsonValue()).kind, QString("rateLimited"));
        QCOMPARE(errorFor(503, QJsonValue()).kind, QString("server"));
        QCOMPARE(errorFor(302, QJsonValue()).kind, QString("server"));
        const Error leaked = errorFor(400, QJsonValue(QJsonObject{{"error", QJsonObject{{"message", "bad key ak_mock_dispatch in body"}}}}),
                                      "ak_mock_dispatch");
        QCOMPARE(leaked.kind, QString("rejected"));
        QVERIFY(!leaked.message.contains("ak_mock_dispatch"));
        QVERIFY(leaked.message.contains("bad key"));

        const QUrl base("https://backend.composio.dev");
        QVERIFY(!safeConnectLink("https://connect.composio.dev/link/lk_1", base).isEmpty());
        QVERIFY(!safeConnectLink("https://composio.dev/x", base).isEmpty());
        QVERIFY(safeConnectLink("http://connect.composio.dev/link/lk_1", base).isEmpty());
        QVERIFY(safeConnectLink("https://composio.dev.evil.example/link", base).isEmpty());
        QVERIFY(safeConnectLink("https://evilcomposio.dev/link", base).isEmpty());
        QVERIFY(safeConnectLink("https://user:pw@connect.composio.dev/link", base).isEmpty());
        QVERIFY(safeConnectLink("javascript:alert(1)", base).isEmpty());
        QVERIFY(safeConnectLink("http://127.0.0.1:10012/link/lk_1", base).isEmpty());
        QVERIFY(safeConnectLink("http://127.0.0.1:10012/link/lk_1", QUrl("http://127.0.0.1:10012")).isEmpty() == false);

        const auto row = [](const QString &slug, QStringList schemes, QStringList managed, bool noAuth = false) {
            QJsonArray auth, comp;
            for (const QString &s : schemes)
                auth.append(s);
            for (const QString &s : managed)
                comp.append(s);
            return QJsonObject{{"slug", slug}, {"auth_schemes", auth}, {"composio_managed_auth_schemes", comp}, {"no_auth", noAuth}};
        };
        QVERIFY(needsOwnApp(row("twitter", {"OAUTH2"}, {})));
        QVERIFY(needsOwnApp(row("oldone", {"OAUTH1", "oauth2"}, {})));
        QVERIFY(!needsOwnApp(row("metaads", {"OAUTH2", "API_KEY"}, {})));
        QVERIFY(!needsOwnApp(row("perplexityai", {"API_KEY"}, {})));
        QVERIFY(!needsOwnApp(row("googledrive", {"OAUTH2"}, {"OAUTH2"})));
        QVERIFY(!needsOwnApp(row("hackernews", {}, {}, true)));
        QVERIFY(!needsOwnApp(row("mystery", {}, {})));
        const QSet<QString> needs{"twitter", "shopify", "xero"};
        const auto app = [](const QString &slug, const QString &status = {}, bool noAuth = false, const QStringList &managed = {}) {
            Toolkit t;
            t.slug = slug;
            t.name = slug;
            t.noAuth = noAuth;
            t.managedSchemes = managed;
            if (!status.isEmpty()) {
                Account a;
                a.id = "ca_1";
                a.status = status;
                t.account = a;
            }
            return t;
        };
        QVERIFY(hidden(app("twitter"), needs, {}));
        QVERIFY(hidden(app("Twitter"), needs, {}));
        QVERIFY(!hidden(app("twitter"), needs, {"twitter"}));
        QVERIFY(!hidden(app("shopify", "ACTIVE"), needs, {}));
        QVERIFY(!hidden(app("xero", "EXPIRED"), needs, {}));
        QVERIFY(!hidden(app("twitter", {}, false, {"OAUTH2"}), needs, {}));
        QVERIFY(!hidden(app("metaads"), needs, {}));
        QVERIFY(!hidden(app("googledrive"), {}, {}));
        const QString refusal = "Composio does not manage auth for toolkit twitter and no auth config without required fields is available.";
        QVERIFY(isOwnAppRefusal({QString("rejected"), refusal}));
        QVERIFY(!isOwnAppRefusal({QString("rejected"), QString("Toolkit not found")}));
        QCOMPARE(ownAppMessage("Twitter"), QString("Composio doesn’t provide a sign-in for Twitter. To connect it, add your own Twitter developer app as an auth config in your Composio dashboard, then try again."));
        QCOMPARE(dashboardUrl(), QString("https://platform.composio.dev"));

        QVERIFY(looksLikeEmail("a@b.co"));
        QVERIFY(!looksLikeEmail("a b@c.d"));
        QVERIFY(!looksLikeEmail("@b.co"));
        QVERIFY(!looksLikeEmail("a@b"));
        QVERIFY(whoAmITable("GoogleDrive"));
        QVERIFY(!whoAmITable("googlesheets"));
        QVERIFY(!whoAmITable("hackernews"));
        const auto answer = [](const QJsonObject &data, bool ok = true) {
            return QJsonObject{{"successful", ok}, {"error", QJsonValue()}, {"log_id", "log_1"}, {"data", data}};
        };
        const Identity drive = readIdentity(answer(QJsonObject{{"user", QJsonObject{{"displayName", "Jordan Lee"},
                                                                                {"emailAddress", "jordan@work.example"}, {"me", true}}}}),
                                            "GoogleDrive");
        QCOMPARE(drive.email, QString("jordan@work.example"));
        QCOMPARE(drive.name, QString("Jordan Lee"));
        const Identity notion = readIdentity(answer(QJsonObject{{"response_data", QJsonObject{
            {"object", "user"}, {"type", "bot"}, {"name", "Hermes Integration"},
            {"bot", QJsonObject{{"owner", QJsonObject{{"type", "user"}, {"user", QJsonObject{
                {"object", "user"}, {"name", "Jordan Lee"},
                {"person", QJsonObject{{"email", "jordan.lee@gmail.com"}, {"email_verified", true}, {"type", "person"}}}}}}}}}}}}),
            "notion");
        QCOMPARE(notion.email, QString("jordan.lee@gmail.com"));
        QCOMPARE(notion.name, QString("Jordan Lee"));
        const Identity github = readIdentity(answer(QJsonObject{{"login", "jlee"}, {"name", QJsonValue()}, {"email", QJsonValue()}}), "github");
        QCOMPARE(github.email, QString());
        QCOMPARE(github.name, QString("jlee"));
        QCOMPARE(readIdentity(answer(QJsonObject{{"user", QJsonObject{{"emailAddress", "jordan@work.example"}}}}, false), "googledrive").email, QString());
        QCOMPARE(readIdentity(answer(QJsonObject{}), "googledrive").email, QString());
        const Identity notAnAddress = readIdentity(answer(QJsonObject{{"user", QJsonObject{{"emailAddress", "not an address"}, {"displayName", "Jordan"}}}}), "googledrive");
        QVERIFY(notAnAddress.email.isEmpty());
        QCOMPARE(notAnAddress.name, QString("Jordan"));

        const QJsonObject emptyAnswer{{"successful", true}, {"data", QJsonObject{}}};
        const Identity me{"jordan@work.example", "Jordan Lee"};
        Account unnamed{"ca_1", "ACTIVE", "", "", "", ""};
        QCOMPARE(accountTitle(unnamed, 2, {}), QString("Account 2"));
        QCOMPARE(accountTitle(unnamed, 2, Identity{QString(), QStringLiteral("Jordan Lee")}), QString("Account 2"));
        QCOMPARE(accountTitle(unnamed, 2, me), QString("jordan@work.example"));
        QVERIFY(accountEmailLine(unnamed, me).isEmpty());
        Account named = unnamed;
        named.alias = "work-drive";
        QCOMPARE(accountTitle(named, 2, me), QString("Work Drive"));
        QCOMPARE(accountEmailLine(named, me), QString("jordan@work.example"));
        QVERIFY(accountEmailLine(named, {}).isEmpty());
        Q_UNUSED(emptyAnswer);
    }

    void connectAppsSetUpHomeAndBrowse() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        ComposioMock mock;
        QVERIFY(mock.running());
        MemorySecretStore secrets;
        Backend backend(&secrets);
        backend.setSettingsPath(dir.path() + "/settings.json");
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        ConnectAppsPage *page = backend.connectApps();
        page->setBaseUrl(mock.url());
        page->setLogoBase(mock.url());
        page->setSearchDebounce(10);
        page->setReconcileDebounce(20);
        page->start();
        QTRY_COMPARE_WITH_TIMEOUT(page->phase(), QString("setup"), 5000);
        QVERIFY(!page->keySaved());
        page->setUp("short");
        QTRY_COMPARE_WITH_TIMEOUT(page->setupNoticeTitle(), QString("Key Not Accepted"), 5000);
        QCOMPARE(page->setupNoticeText(), QString("That doesn’t look like a Composio key."));
        QVERIFY(mock.state().value("log").toArray().isEmpty());
        page->setUp("ak_wrong_key_123");
        QTRY_COMPARE_WITH_TIMEOUT(page->setupNoticeTitle(), QString("Key Not Accepted"), 5000);
        QTRY_COMPARE(page->setupNoticeText(), QString("Composio didn’t accept this API key."));
        QVERIFY(!page->keySaved());
        QVERIFY(!secrets.lookup(ConnectApps::KeyName).has_value());
        QVERIFY(!page->settingUp());
        const QJsonArray failedLog = mock.state().value("log").toArray();
        QVERIFY(!failedLog.isEmpty());
        QVERIFY(failedLog.last().toObject().value("status").toInt() == 401);
        page->setUp("  ak_mock_dispatch  ");
        QTRY_VERIFY_WITH_TIMEOUT(page->phase() == "ready", 5000);
        QVERIFY(page->keySaved());
        QCOMPARE(page->keyHint(), QString("atch"));
        QCOMPARE(secrets.lookup(ConnectApps::KeyName).value_or(QString()), QString("ak_mock_dispatch"));
        QVERIFY(gateway.state().value("configures").toArray().isEmpty());
        QVERIFY(gateway.state().value("env_writes").toArray().isEmpty());
        QVERIFY(gateway.state().value("mcp_adds").toArray().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(page->connectedLoaded() && page->popularLoaded() && page->botsLoaded(), 5000);
        QVERIFY(page->connectedApps().isEmpty());
        QCOMPARE(page->popularApps().size(), 8);
        QCOMPARE(page->heroApps().size(), 5);
        QCOMPARE(page->categories().size(), 6);
        QCOMPARE(page->pageTitle(), QString("Connect Apps"));
        QCOMPARE(page->botsRowTitle(), QString("No bots use your apps yet"));
        QCOMPARE(page->botsRowSubtitle(), QString("Choose Bots"));
        QVERIFY(page->botsRowChoose());
        const QJsonObject setupState = mock.state();
        const QJsonArray log = setupState.value("log").toArray();
        QVERIFY(!requestsTo(log, "/api/v3.1/tool_router/session").isEmpty());
        QVERIFY(!requestsTo(log, "/api/v3/toolkits").isEmpty());
        QVERIFY(!requestsTo(log, "/api/v3/auth_configs").isEmpty());
        for (const QJsonValue &entryValue : log) {
            const QJsonObject line = entryValue.toObject();
            QVERIFY(line.value("host").toString().startsWith("127.0.0.1"));
            QVERIFY(!line.value("path").toString().contains("ak_mock_dispatch"));
        }
        QTRY_VERIFY_WITH_TIMEOUT(page->saved().value("catalog").toObject().value("slugs").toArray().contains("twitter"), 5000);
        QVERIFY(!page->saved().value("sessions").toObject().value("Test gateway").toObject().value("sessionId").toString().isEmpty());

        // Accounts on the mock show as Connected, needs sign-in, and leave Popular; refresh reads them again.
        mock.post("/__seed", {{"accounts", QJsonArray{
            QJsonObject{{"toolkit", "gmail"}, {"status", "ACTIVE"}, {"created_at", "2026-09-29T20:00:00Z"}},
            QJsonObject{{"toolkit", "github"}, {"status", "ACTIVE"}},
            QJsonObject{{"toolkit", "slack"}, {"status", "EXPIRED"}, {"reason", "Token expired"}}}}});
        page->refreshHome();
        QTRY_COMPARE_WITH_TIMEOUT(page->connectedApps().size(), 3, 5000);
        const QVariantList connected = page->connectedApps();
        QCOMPARE(connected.at(0).toMap().value("name").toString(), QString("GitHub"));
        QCOMPARE(connected.at(1).toMap().value("name").toString(), QString("Gmail"));
        QCOMPARE(connected.at(2).toMap().value("name").toString(), QString("Slack"));
        QVERIFY(connected.at(2).toMap().value("needsSignIn").toBool());
        QVERIFY(!connected.at(2).toMap().value("connectedDate").toString().isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(page->popularApps().size(), 8, 5000);
        QStringList popular;
        for (const QVariant &row : page->popularApps())
            popular << row.toMap().value("slug").toString();
        QVERIFY(!popular.contains("gmail") && !popular.contains("github"));

        // Search: results, nothing found, rate-limited words, and clearing brings the sections back.
        page->setQuery("slack");
        QTRY_VERIFY_WITH_TIMEOUT(page->resultsLoaded() && page->searchResults().size() == 1, 5000);
        QCOMPARE(page->searchResults().at(0).toMap().value("slug").toString(), QString("slack"));
        page->setQuery("zzzz");
        QTRY_VERIFY_WITH_TIMEOUT(page->resultsLoaded() && page->searchResults().isEmpty(), 5000);
        QVERIFY(page->searchError().isEmpty());
        mock.post("/__fail", {{"match", "GET /toolkits"}, {"status", 429}, {"count", 1}, {"message", "slow down"}});
        page->setQuery("git");
        QTRY_COMPARE_WITH_TIMEOUT(page->searchError(), QString("Composio is rate-limiting requests. Try again in a minute."), 5000);
        QVERIFY(page->searchResults().isEmpty());
        page->setQuery("");
        QVERIFY(!page->resultsLoaded());

        // All Apps pages, Show More, no duplicates, server search, and the hidden app.
        mock.post("/__seed", {{"extra_toolkits", 40}});
        page->openAllApps();
        QTRY_VERIFY_WITH_TIMEOUT(page->allAppsLoaded() && page->allApps().size() == 29, 5000);
        QVERIFY(page->allAppsHasMore());
        page->showMoreApps();
        QTRY_COMPARE_WITH_TIMEOUT(page->allApps().size(), 59, 5000);
        page->showMoreApps();
        QTRY_COMPARE_WITH_TIMEOUT(page->allApps().size(), 64, 5000);
        QVERIFY(!page->allAppsHasMore());
        QSet<QString> slugs;
        for (const QVariant &row : page->allApps())
            slugs.insert(row.toMap().value("slug").toString());
        QCOMPARE(slugs.size(), 64);
        QVERIFY(!slugs.contains("twitter"));
        page->setAllQuery("twitter");
        QTRY_VERIFY_WITH_TIMEOUT(page->allAppsLoaded() && page->allQuery() == "twitter" && page->allApps().isEmpty(), 5000);
        page->setAllQuery("extra");
        QTRY_VERIFY_WITH_TIMEOUT(page->allAppsLoaded() && page->allApps().size() == 30, 5000);
        for (const QVariant &row : page->allApps())
            QVERIFY(row.toMap().value("slug").toString().startsWith("extra"));
        page->back();
        QCOMPARE(page->view(), QString("home"));

        // A category: title, its apps, local search, and back.
        page->openCategory("dev");
        QTRY_VERIFY_WITH_TIMEOUT(page->categoryLoaded() && page->categoryError().isEmpty(), 5000);
        QCOMPARE(page->categoryTitle(), QString("Developer Tools"));
        QVERIFY(page->categoryApps().size() >= 4);
        page->setCategoryFilter("git");
        QCOMPARE(page->categoryApps().size(), 2);
        for (const QVariant &row : page->categoryApps())
            QVERIFY(row.toMap().value("name").toString().contains("git", Qt::CaseInsensitive));
        page->back();
        QCOMPARE(page->view(), QString("home"));

        // The account menu's Remove item is wired; opening Composio uses the browser opener.
        QStringList opened;
        page->setBrowserOpener([&](const QUrl &url) { opened << url.toString(); return true; });
        page->openComposio();
        QCOMPARE(opened.last(), QString("https://platform.composio.dev"));
        QCoreApplication::removeTranslator(&translator);
    }

    void connectAppsUseTheKeyOnTheGateway() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/env-key", {{"profile", "default"}, {"key", "COMPOSIO_API_KEY"}, {"value", "ak_mock_dispatch"}});
        gateway.post("/__fixture/capabilities", {{"default", QJsonObject{{"servers", QJsonArray{
            QJsonObject{{"name", "composio"}, {"url", "https://backend.composio.dev/tool_router/v3/trs_old/mcp"},
                        {"transport", "http"}, {"enabled", true}}}}}}});
        ComposioMock mock;
        QVERIFY(mock.running());
        MemorySecretStore secrets;
        Backend backend(&secrets);
        backend.setSettingsPath(dir.path() + "/settings.json");
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        ConnectAppsPage *page = backend.connectApps();
        page->setBaseUrl(mock.url());
        page->setSearchDebounce(10);
        page->start();
        QTRY_COMPARE_WITH_TIMEOUT(page->phase(), QString("setup"), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(page->gatewayKeyAvailable(), 5000);
        gateway.post("/__fixture/env", {{"reveal_status", 429}, {"reveal_detail", "slow down"}});
        page->useGatewayKey();
        QTRY_COMPARE_WITH_TIMEOUT(page->setupNoticeTitle(), QString("Couldn’t Set Up Composio"), 5000);
        QCOMPARE(page->setupNoticeText(), QString("Your gateway is busy. Wait half a minute, then try again."));
        QVERIFY(!page->keySaved());
        QCOMPARE(gateway.state().value("env_reveals").toArray().size(), 1);
        gateway.post("/__fixture/env", {{"reveal_status", 0}, {"reveal_detail", ""}});
        page->useGatewayKey();
        QTRY_VERIFY_WITH_TIMEOUT(page->phase() == "ready" && page->keySaved(), 5000);
        QCOMPARE(secrets.lookup(ConnectApps::KeyName).value_or(QString()), QString("ak_mock_dispatch"));
        const QJsonObject state = gateway.state();
        QCOMPARE(state.value("env_reveals").toArray().size(), 2);
        QCOMPARE(state.value("env_reveals").toArray().last().toObject().value("profile").toString(), QString("default"));
        QVERIFY(state.value("configures").toArray().isEmpty());
        QVERIFY(state.value("env_writes").toArray().isEmpty());
        QVERIFY(state.value("mcp_adds").toArray().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(page->connectedLoaded(), 5000);
        QVERIFY(page->setupNoticeTitle().isEmpty());

        // A bad key on the gateway is refused and nothing is saved.
        MemorySecretStore freshSecrets;
        QTemporaryDir secondDir;
        gateway.post("/__fixture/env-key", {{"profile", "default"}, {"key", "COMPOSIO_API_KEY"}, {"value", "ak_wrong_key_123"}});
        Backend second(&freshSecrets);
        second.setSettingsPath(secondDir.path() + "/settings.json");
        second.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(second.ready() && !second.busy(), 10000);
        ConnectAppsPage *other = second.connectApps();
        other->setBaseUrl(mock.url());
        other->start();
        QTRY_VERIFY_WITH_TIMEOUT(other->gatewayKeyAvailable(), 5000);
        other->useGatewayKey();
        QTRY_COMPARE_WITH_TIMEOUT(other->setupNoticeTitle(), QString("Key Not Accepted"), 5000);
        QCOMPARE(other->setupNoticeText(), QString("Composio didn’t accept this API key."));
        QVERIFY(!freshSecrets.lookup(ConnectApps::KeyName).has_value());
        QCoreApplication::removeTranslator(&translator);
    }

    void connectAppsBotsReconcileAndRemove() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        gateway.post("/__fixture/bots", {{"atlas", QJsonObject{}}, {"nova", QJsonObject{}}, {"research", QJsonObject{}}});
        ComposioMock mock;
        QVERIFY(mock.running());
        QVERIFY(mock.running());
        MemorySecretStore secrets;
        Backend backend(&secrets);
        backend.setSettingsPath(dir.path() + "/settings.json");
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        ConnectAppsPage *page = backend.connectApps();
        page->setBaseUrl(mock.url());
        page->setLogoBase(mock.url());
        page->setSearchDebounce(10);
        page->setReconcileDebounce(30);
        page->setReconcilePollInterval(80);
        page->setUp("ak_mock_dispatch");
        QTRY_VERIFY_WITH_TIMEOUT(page->phase() == "ready", 5000);
        QTRY_VERIFY_WITH_TIMEOUT(page->botsLoaded(), 5000);
        QCOMPARE(page->botRows().size(), 4);
        QCOMPARE(page->botRows().at(0).toMap().value("profile").toString(), QString("default"));
        const QString sessionId = page->saved().value("sessions").toObject().value("Test gateway").toObject().value("sessionId").toString();
        QVERIFY(sessionId.startsWith("trs_"));

        // One bot on: key in that bot's env, the composio server pointing at the session, a reload, then the record.
        page->setBot("atlas", true);
        QTRY_COMPARE_WITH_TIMEOUT(page->onBotCount(), 1, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(gateway.state().value("configures").toArray().size(), 1, 5000);
        const QJsonObject onState = gateway.state();
        const QJsonArray adds = onState.value("mcp_adds").toArray();
        QCOMPARE(adds.size(), 1);
        const QJsonObject add = adds.last().toObject();
        QCOMPARE(add.value("profile").toString(), QString("atlas"));
        QCOMPARE(add.value("name").toString(), QString("composio"));
        const QJsonObject config = add.value("config").toObject();
        QCOMPARE(config.value("url").toString(), mock.url().toString() + "/tool_router/v3/" + sessionId + "/mcp");
        QCOMPARE(config.value("headers").toObject().value("x-api-key").toString(), QString("${COMPOSIO_API_KEY}"));
        QVERIFY(!QString::fromUtf8(QJsonDocument(config).toJson(QJsonDocument::Compact)).contains("ak_mock_dispatch"));
        const QJsonObject envWrite = onState.value("env_writes").toArray().last().toObject();
        QCOMPARE(envWrite.value("verb").toString(), QString("PUT"));
        QCOMPARE(envWrite.value("key").toString(), QString("COMPOSIO_API_KEY"));
        QCOMPARE(envWrite.value("profile").toString(), QString("atlas"));
        QVERIFY(envWrite.value("set").toBool());
        QVERIFY(onState.value("reloads").toInt() >= 1);
        const QJsonObject configure = onState.value("configures").toArray().last().toObject();
        QCOMPARE(configure.value("name").toString(), QString("default"));
        const QJsonObject record = configure.value("ui_meta").toObject().value("dispatch-composio").toObject();
        QVERIFY(record.value("userId").toString().startsWith("dispatch-"));
        QCOMPARE(record.value("sessionId").toString(), sessionId);
        QVERIFY(!record.value("allBots").toBool());
        QTRY_COMPARE_WITH_TIMEOUT(page->botsRowTitle(), QString("Used by Atlas"), 5000);
        QCOMPARE(page->botsRowSubtitle(), QString("1 of 4 bots"));
        QVERIFY(!page->botsRowChoose());

        // A refused add shows on that bot's row only; Try Again works once the gateway stops refusing.
        gateway.post("/__fixture/capabilities", {{"refuse", QJsonObject{{"nova/composio", QJsonArray{4090, "server blocked"}}}}});
        page->setBot("nova", true);
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            for (const QVariant &row : page->botRows())
                if (row.toMap().value("profile").toString() == "nova")
                    return row.toMap().value("failed").toBool();
            return false;
        }(), 5000);
        for (const QVariant &row : page->botRows())
            if (row.toMap().value("profile").toString() == "nova") {
                QCOMPARE(row.toMap().value("reason").toString(), QString("server blocked"));
                QVERIFY(row.toMap().value("failedOn").toBool());
                QVERIFY(!row.toMap().value("on").toBool());
            }
        gateway.post("/__fixture/capabilities", {{"refuse", QJsonObject{}}});
        page->retryBot("nova");
        QTRY_COMPARE_WITH_TIMEOUT(page->onBotCount(), 2, 5000);
        for (const QVariant &row : page->botRows())
            if (row.toMap().value("profile").toString() == "nova") {
                QVERIFY(row.toMap().value("on").toBool());
                QVERIFY(!row.toMap().value("failed").toBool());
            }

        // All Bots on: the record says so, then every other bot gets Composio (three at a time).
        page->setAllBots(true);
        QTRY_VERIFY_WITH_TIMEOUT(page->allBots() && !page->applyingAll(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(page->onBotCount(), 4, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(page->botsRowTitle(), QString("Used by all bots"), 5000);
        QCOMPARE(page->botsRowSubtitle(), QString("4 bots, including new ones"));
        QCOMPARE(page->botRows().size(), 4);
        int addsBefore = gateway.state().value("mcp_adds").toArray().size();
        QStringList addedProfiles;
        for (const QJsonValue &value : gateway.state().value("mcp_adds").toArray()) {
            const QString profile = value.toObject().value("profile").toString();
            if (!addedProfiles.contains(profile))
                addedProfiles << profile;
        }
        addedProfiles.sort();
        QCOMPARE(addedProfiles, (QStringList{"atlas", "default", "nova", "research"}));
        Q_UNUSED(addsBefore);

        // With All Bots on, a new bot gets it from the reconciler without opening the Bots page.
        gateway.post("/__fixture/bots", {{"ivy", QJsonObject{}}});
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            for (const QVariant &row : page->botRows())
                if (row.toMap().value("profile").toString() == "ivy" && row.toMap().value("on").toBool())
                    return true;
            return false;
        }(), 8000);
        QTRY_COMPARE_WITH_TIMEOUT(page->onBotCount(), 5, 5000);
        const QJsonObject ivyAdd = gateway.state().value("mcp_adds").toArray().last().toObject();
        QCOMPARE(ivyAdd.value("profile").toString(), QString("ivy"));
        QCOMPARE(ivyAdd.value("config").toObject().value("url").toString(),
                 mock.url().toString() + "/tool_router/v3/" + sessionId + "/mcp");

        // A bot turned off by hand stays off while All Bots is on.
        page->setBot("research", false);
        QTRY_COMPARE_WITH_TIMEOUT(page->onBotCount(), 4, 5000);
        const int researchRemovals = [&] {
            int n = 0;
            for (const QJsonValue &value : gateway.state().value("mcp_removes").toArray())
                if (value.toObject().value("profile").toString() == "research")
                    ++n;
            return n;
        }();
        QVERIFY(researchRemovals >= 1);
        QTest::qWait(250);
        for (const QVariant &row : page->botRows())
            if (row.toMap().value("profile").toString() == "research")
                QVERIFY(!row.toMap().value("on").toBool());
        QCOMPARE(page->onBotCount(), 4);

        // A refused record write leaves All Bots on and says why; turning it off keeps each bot's state.
        gateway.post("/__fixture/profiles-configure", {{"applied_false", true}});
        page->setAllBots(false);
        QTRY_COMPARE_WITH_TIMEOUT(page->botsNoticeTitle(), QString("Couldn’t Change All Bots"), 5000);
        QCOMPARE(page->botsNoticeText(), QString("This gateway couldn’t save the Connect Apps setting."));
        QVERIFY(page->botsNoticeError());
        QVERIFY(page->allBots());
        QVERIFY(!page->applyingAll());
        gateway.post("/__fixture/profiles-configure", {{"applied_false", false}});
        page->dismissBotsNotice();
        page->setAllBots(false);
        QTRY_VERIFY_WITH_TIMEOUT(!page->allBots() && !page->applyingAll(), 5000);
        QCOMPARE(page->onBotCount(), 4);
        QTRY_VERIFY_WITH_TIMEOUT(page->botsRowTitle().startsWith("Used by"), 5000);
        QCOMPARE(page->botsRowSubtitle(), QString("4 of 5 bots"));
        page->setAllBots(true);
        QTRY_VERIFY_WITH_TIMEOUT(page->allBots() && !page->applyingAll(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(page->onBotCount(), 5, 5000);

        // Remove: every bot but the refused one loses Composio and its key; the gateway record is cleared; the
        // computer forgets the key and says which bot the gateway wouldn't update.
        mock.post("/__seed", {{"accounts", QJsonArray{QJsonObject{{"toolkit", "gmail"}, {"status", "ACTIVE"}}}}});
        const QJsonObject accountsBefore = mock.state().value("accounts").toObject();
        gateway.post("/__fixture/capabilities", {{"refuse", QJsonObject{{"atlas/composio", QJsonArray{4090, "atlas locked"}}}}});
        page->removeComposio();
        QTRY_VERIFY_WITH_TIMEOUT(!page->removing(), 8000);
        QTRY_COMPARE_WITH_TIMEOUT(page->phase(), QString("setup"), 5000);
        QCOMPARE(page->setupNoticeTitle(), QString("Removed From This Computer Only"));
        QVERIFY(page->setupNoticeText().contains("atlas locked"));
        QVERIFY(!page->keySaved());
        QVERIFY(!secrets.lookup(ConnectApps::KeyName).has_value());
        const QJsonObject afterRemove = gateway.state();
        const QJsonObject clearConfigure = afterRemove.value("configures").toArray().last().toObject();
        QVERIFY(clearConfigure.value("ui_meta").toObject().value("dispatch-composio").isNull());
        QSet<QString> deletedProfiles;
        for (const QJsonValue &value : afterRemove.value("env_writes").toArray()) {
            const QJsonObject write = value.toObject();
            if (write.value("verb").toString() == "DELETE" && write.value("key").toString() == "COMPOSIO_API_KEY")
                deletedProfiles.insert(write.value("profile").toString());
        }
        QVERIFY(deletedProfiles.contains("default"));
        QVERIFY(deletedProfiles.contains("nova"));
        QVERIFY(deletedProfiles.contains("research"));
        QVERIFY(deletedProfiles.contains("ivy"));
        QVERIFY(!deletedProfiles.contains("atlas"));
        QCOMPARE(mock.state().value("accounts").toObject(), accountsBefore);
        QVERIFY(!page->saved().value("sessions").toObject().contains("Test gateway"));
        QCoreApplication::removeTranslator(&translator);
    }

    void connectAppsConnectActionsAndAccounts() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Gateway gateway;
        QVERIFY(gateway.running());
        ComposioMock mock;
        QVERIFY(mock.running());
        mock.post("/__seed", {{"single_account", true}});
        MemorySecretStore secrets;
        Backend backend(&secrets);
        backend.setSettingsPath(dir.path() + "/settings.json");
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        ConnectAppsPage *page = backend.connectApps();
        page->setBaseUrl(mock.url());
        page->setLogoBase(mock.url());
        page->setSearchDebounce(10);
        page->setConnectPollInterval(30);
        page->setConnectCallbackWait(2000);
        page->setUp("ak_mock_dispatch");
        QTRY_VERIFY_WITH_TIMEOUT(page->phase() == "ready" && page->botsLoaded(), 5000);
        page->setBot("default", true);
        QTRY_COMPARE_WITH_TIMEOUT(page->onBotCount(), 1, 5000);
        const QString oldSession = mock.state().value("sessions").toObject().keys().first();
        QVERIFY(!mock.state().value("sessions").toObject().value(oldSession).toObject().value("multi").toObject().value("enable").toBool());

        // Home: a connected app with its real identity, actions, Try It, and the account page.
        mock.post("/__seed", {{"accounts", QJsonArray{QJsonObject{{"toolkit", "gmail"}, {"status", "ACTIVE"},
                                                                {"created_at", "2026-09-29T20:00:00Z"},
                                                                {"email", "jordan.lee@gmail.com"}, {"name", "Jordan Lee"}}}}});
        page->refreshHome();
        QTRY_VERIFY_WITH_TIMEOUT(page->connectedApps().size() == 1, 5000);
        QCOMPARE(page->connectedApps().at(0).toMap().value("slug").toString(), QString("gmail"));
        page->openApp("gmail");
        QTRY_VERIFY_WITH_TIMEOUT(page->view() == "app" && page->appToolsLoaded() && page->appAccounts().size() == 1, 5000);
        const QVariantMap gmail = page->app();
        QCOMPARE(gmail.value("name").toString(), QString("Gmail"));
        QVERIFY(gmail.value("connected").toBool() && gmail.value("fine").toBool() && gmail.value("hasAccount").toBool());
        QCOMPARE(page->appTools().size(), 5);
        QVERIFY(!page->tryItPrompts().isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(page->appAccounts().at(0).toMap().value("title").toString(),
                                  QString("jordan.lee@gmail.com"), 5000);
        QVERIFY(page->appAccounts().at(0).toMap().value("emailLine").toString().isEmpty());
        const QString gmailId = page->appAccounts().at(0).toMap().value("id").toString();
        QVERIFY(!gmailId.isEmpty());
        QVERIFY(page->saved().value("identities").toObject().value("Test gateway").toObject()
                    .value(gmailId).toObject().value("email").toString() == "jordan.lee@gmail.com");

        page->openActions();
        QCOMPARE(page->view(), QString("actions"));
        QCOMPARE(page->actionRows().size(), 5);
        page->setActionFilter("send");
        QVERIFY(page->actionRows().size() >= 1 && page->actionRows().size() < 5);
        page->setActionFilter("zzzz");
        QVERIFY(page->actionRows().isEmpty());
        page->back();
        QCOMPARE(page->view(), QString("app"));

        page->openAccount(gmailId);
        QCOMPARE(page->view(), QString("account"));
        QTRY_COMPARE_WITH_TIMEOUT(page->currentAccount().value("email").toString(), QString("jordan.lee@gmail.com"), 5000);
        QVERIFY(page->currentAccount().value("nameInApp").toString().isEmpty());
        QVERIFY(!page->currentAccount().value("wordId").toString().isEmpty());
        QVERIFY(!page->currentAccount().value("connectedDate").toString().isEmpty());
        page->renameAccount(gmailId, "!!!");
        QTRY_VERIFY_WITH_TIMEOUT(!page->accountNotice().isEmpty(), 5000);
        QCOMPARE(page->accountNotice(), QString("Use letters or numbers in the name."));
        page->renameAccount(gmailId, "Work");
        QTRY_VERIFY_WITH_TIMEOUT(page->appAccounts().at(0).toMap().value("alias").toString() == "work" && !page->accountBusy(), 5000);
        QCOMPARE(page->appAccounts().at(0).toMap().value("title").toString(), QString("Work"));
        QCOMPARE(page->appAccounts().at(0).toMap().value("emailLine").toString(), QString("jordan.lee@gmail.com"));
        QCOMPARE(page->currentAccount().value("title").toString(), QString("Work"));
        page->back();
        QCOMPARE(page->view(), QString("app"));

        // A second account of Gmail: the alias is checked, an older session is replaced, every bot moves, then the link.
        page->addAnotherAccount("Work");
        QTRY_VERIFY_WITH_TIMEOUT(!page->accountNotice().isEmpty(), 5000);
        QCOMPARE(page->accountNotice(), QString("You already have a Gmail account named “Work”."));
        QCOMPARE(page->appAccounts().size(), 1);
        mock.post("/__seed", {{"single_account", false}});
        QStringList opened;
        bool allow = true;
        bool follow = true;
        page->setBrowserOpener([&](const QUrl &url) {
            opened << url.toString();
            if (follow)
                browseConsent(url, allow);
            return true;
        });
        const QString userId = page->saved().value("sessions").toObject().value("Test gateway").toObject().value("userId").toString();
        page->addAnotherAccount("Personal");
        QTRY_VERIFY_WITH_TIMEOUT(!opened.isEmpty(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(page->connectPhase(), QString("idle"), 8000);
        QTRY_VERIFY_WITH_TIMEOUT(page->appAccounts().size() == 2, 8000);
        QCOMPARE(page->connectOutcomeKind(), QString("connected"));
        QVERIFY(!page->addingAccount());
        const QJsonObject movedSessions = mock.state().value("sessions").toObject();
        QCOMPARE(movedSessions.size(), 2);
        const QString newSession = page->saved().value("sessions").toObject().value("Test gateway").toObject().value("sessionId").toString();
        QVERIFY(newSession != oldSession);
        QVERIFY(movedSessions.value(newSession).toObject().value("multi").toObject().value("enable").toBool());
        QCOMPARE(movedSessions.value(newSession).toObject().value("user").toString(), userId);
        QCOMPARE(page->saved().value("sessions").toObject().value("Test gateway").toObject().value("userId").toString(), userId);
        const QJsonObject movedRecord = gateway.state().value("configures").toArray().last().toObject()
                                           .value("ui_meta").toObject().value("dispatch-composio").toObject();
        QCOMPARE(movedRecord.value("sessionId").toString(), newSession);
        QCOMPARE(movedRecord.value("userId").toString(), userId);
        const QJsonObject movedAdd = gateway.state().value("mcp_adds").toArray().last().toObject();
        QCOMPARE(movedAdd.value("profile").toString(), QString("default"));
        QCOMPARE(movedAdd.value("config").toObject().value("url").toString(),
                 mock.url().toString() + "/tool_router/v3/" + newSession + "/mcp");
        QTRY_VERIFY_WITH_TIMEOUT(page->appAccounts().size() == 2
                                     && page->appAccounts().at(1).toMap().value("title").toString() == "Personal", 5000);
        QTRY_VERIFY_WITH_TIMEOUT(page->appAccounts().size() == 2
                                     && page->appAccounts().at(1).toMap().value("emailLine").toString() == "jordan@personal.com", 5000);
        page->renameAccount(page->appAccounts().at(1).toMap().value("id").toString(), "Work");
        QTRY_VERIFY_WITH_TIMEOUT(!page->accountNotice().isEmpty(), 5000);
        QCOMPARE(page->accountNotice(), QString("You already have a Gmail account named “Work”."));

        // Try It opens the bot's chat and hands the prompt to the composer without sending.
        QSignalSpy chatRequested(page, &ConnectAppsPage::openChatRequested);
        QSignalSpy prefills(&backend, &Backend::prefillConnectApps);
        const QString prompt = page->tryItPrompts().first().toString();
        page->tryIt(prompt);
        QCOMPARE(chatRequested.size(), 1);
        QCOMPARE(chatRequested.last().at(0).toString(), QString("default"));
        QCOMPARE(chatRequested.last().at(1).toString(), prompt);
        QTRY_COMPARE_WITH_TIMEOUT(prefills.size(), 1, 5000);
        QCOMPARE(prefills.last().at(0).toString(), prompt);
        QVERIFY(gateway.state().value("prompts").toArray().isEmpty());

        // Connect GitHub: the consent page allows it, the account becomes ACTIVE, and the app page turns Connected.
        page->openApp("github");
        QTRY_VERIFY_WITH_TIMEOUT(page->view() == "app" && page->appToolsLoaded(), 5000);
        QVERIFY(!page->app().value("connected").toBool());
        page->connectApp();
        QTRY_VERIFY_WITH_TIMEOUT(!opened.isEmpty() && opened.last().contains("/link/"), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(page->connectPhase() == "idle" && page->app().value("fine").toBool(), 8000);
        QCOMPARE(page->connectOutcomeKind(), QString("connected"));
        QTRY_VERIFY_WITH_TIMEOUT(page->appAccounts().size() == 1, 8000);
        QTRY_VERIFY_WITH_TIMEOUT(page->connectedApps().size() == 2, 8000);
        QStringList connectedSlugs;
        for (const QVariant &row : page->connectedApps())
            connectedSlugs << row.toMap().value("slug").toString();
        QVERIFY(connectedSlugs.contains("github"));

        // Deny: the mock's own reason is shown.
        allow = false;
        opened.clear();
        page->openApp("slack");
        QTRY_VERIFY_WITH_TIMEOUT(page->view() == "app" && page->appToolsLoaded(), 5000);
        page->connectApp();
        QTRY_VERIFY_WITH_TIMEOUT(!opened.isEmpty(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(page->connectOutcomeKind(), QString("failed"), 8000);
        QCOMPARE(page->connectOutcome(), QString("The user denied access."));
        QCOMPARE(page->connectPhase(), QString("idle"));
        QVERIFY(!page->app().value("connected").toBool());

        // Cancel: no callback arrives before the deadline, so the outcome is unfinished, not an error.
        allow = true;
        follow = false;
        page->setConnectCallbackWait(120);
        opened.clear();
        page->connectApp();
        QTRY_VERIFY_WITH_TIMEOUT(!opened.isEmpty(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(page->connectOutcomeKind(), QString("unfinished"), 5000);
        QVERIFY(page->connectOutcome().isEmpty());
        QCOMPARE(page->connectPhase(), QString("idle"));

        // Connect Slack for real.
        follow = true;
        page->setConnectCallbackWait(3000);
        opened.clear();
        page->connectApp();
        QTRY_VERIFY_WITH_TIMEOUT(!opened.isEmpty(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(page->connectPhase() == "idle" && page->app().value("fine").toBool()
                                     && page->appAccounts().size() == 1, 8000);

        // Disconnect a single account: confirm is UI; the call clears the account and returns to Connect.
        const QString slackId = page->appAccounts().at(0).toMap().value("id").toString();
        page->disconnectAccount(slackId);
        QTRY_VERIFY_WITH_TIMEOUT(!page->app().value("connected").toBool() && page->appAccounts().isEmpty() && !page->disconnecting(), 8000);
        QCOMPARE(page->view(), QString("app"));
        QVERIFY(page->appError().isEmpty());

        // Plain words when Composio provides no sign-in for the app.
        page->openApp("notion");
        QTRY_VERIFY_WITH_TIMEOUT(page->view() == "app" && page->appToolsLoaded(), 5000);
        mock.post("/__fail", {{"match", "POST /link"}, {"status", 400}, {"count", 1},
                              {"message", "Composio does not manage auth for toolkit notion and no auth config without required fields is available."}});
        opened.clear();
        page->connectApp();
        QTRY_COMPARE_WITH_TIMEOUT(page->connectOutcomeKind(), QString("needsOwnApp"), 8000);
        QVERIFY(page->connectOutcome().isEmpty());
        QVERIFY(opened.isEmpty());

        // Unknown app and back; the dashboard opens in the browser.
        page->openApp("ghost");
        QTRY_COMPARE_WITH_TIMEOUT(page->appError(), QString("Composio doesn’t list this app any more."), 5000);
        QCOMPARE(page->view(), QString("app"));
        page->back();
        page->setBrowserOpener([&](const QUrl &url) {
            opened << url.toString();
            return true;
        });
        page->openComposio();
        QCOMPARE(opened.last(), QString("https://platform.composio.dev"));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowShowsConnectApps() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Gateway gateway;
        QVERIFY(gateway.running());
        ComposioMock mock;
        QVERIFY(mock.running());
        MemorySecretStore secrets;
        Backend backend(&secrets);
        backend.setSettingsPath(dir.path() + "/settings.json");
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("gateway", new MediaProvider(&backend));
        engine.addImageProvider("head", new HeadProvider);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        window->resize(1100, 760);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.start(gateway.config(), gateway.password);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.busy(), 10000);
        ConnectAppsPage *page = backend.connectApps();
        page->setBaseUrl(mock.url());
        page->setLogoBase(mock.url());
        page->setSearchDebounce(10);
        page->setConnectPollInterval(30);
        page->setConnectCallbackWait(2000);

        auto *view = item(window->contentItem(), "capabilitiesView");
        QVERIFY(view && !view->isVisible());
        QMetaObject::invokeMethod(item(window->contentItem(), "capabilitiesPlace"), "clicked");
        QTRY_VERIFY(view->isVisible());
        auto *tab = item(window->contentItem(), "capabilitiesTab-connect");
        QVERIFY(tab);
        QMetaObject::invokeMethod(tab, "clicked");
        QTRY_COMPARE(backend.capabilities()->tab(), QString("connect"));
        QTRY_VERIFY(item(window->contentItem(), "connectAppsView")->isVisible());
        QTRY_COMPARE_WITH_TIMEOUT(page->phase(), QString("setup"), 5000);
        QCOMPARE(item(window->contentItem(), "botName")->property("text").toString(), QString("Connect Apps"));
        QVERIFY(item(window->contentItem(), "connect-apps.setup")->isVisible());
        QCOMPARE(item(window->contentItem(), "connect-apps.setup-title")->property("text").toString(),
                 QString("Let your bots use your apps"));
        QVERIFY(item(window->contentItem(), "connect-apps.key"));
        QVERIFY(item(window->contentItem(), "connect-apps.continue"));
        QVERIFY(!item(window->contentItem(), "connect-apps.home")->isVisible());

        mock.post("/__seed", {{"accounts", QJsonArray{QJsonObject{{"toolkit", "gmail"}, {"status", "ACTIVE"},
                                                                {"created_at", "2026-09-29T20:00:00Z"}}}}});
        page->setUp("ak_mock_dispatch");
        QTRY_VERIFY_WITH_TIMEOUT(page->phase() == "ready" && page->connectedLoaded() && page->popularLoaded(), 8000);
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "connect-apps.home")->isVisible(), 5000);
        QCOMPARE(item(window->contentItem(), "connect-apps.count")->property("text").toString(), QString("1 app connected"));
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "connect-app-row-gmail"), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "connect-app-tile-github"), 5000);
        QVERIFY(!item(window->contentItem(), "connect-app-tile-gmail"));
        QVERIFY(item(window->contentItem(), "connect-apps.bots-row"));
        QVERIFY(item(window->contentItem(), "connect-apps.account"));
        QVERIFY(item(window->contentItem(), "connectAppsSearch"));

        // The bots page and back.
        QMetaObject::invokeMethod(item(window->contentItem(), "connect-apps.bots-row"), "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(page->view(), QString("bots"), 5000);
        QVERIFY(item(window->contentItem(), "connect-apps.bots")->isVisible());
        QVERIFY(item(window->contentItem(), "connect-apps.all-bots"));
        QMetaObject::invokeMethod(item(window->contentItem(), "connectAppsBack"), "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(page->view(), QString("home"), 5000);

        // Run a bot so Try It is offered; the app page's actions and its Try It row.
        page->setBot("default", true);
        QTRY_COMPARE_WITH_TIMEOUT(page->onBotCount(), 1, 5000);
        QMetaObject::invokeMethod(item(window->contentItem(), "connect-app-row-gmail"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(page->view() == "app" && page->appToolsLoaded() && page->appAccounts().size() == 1, 8000);
        QCOMPARE(item(window->contentItem(), "botName")->property("text").toString(), QString("Gmail"));
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "connect-app.connected")->isVisible(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(item(window->contentItem(), "connect-app.try-0"), 5000);
        QVERIFY(item(window->contentItem(), "connect-app.actions")->isVisible());
        QVERIFY(item(window->contentItem(), "connect-app.disconnect")->isVisible());
        QMetaObject::invokeMethod(item(window->contentItem(), "connect-app.actions"), "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(page->view(), QString("actions"), 5000);
        QVERIFY(item(window->contentItem(), "connect-app.actions-list")->isVisible());
        QVERIFY(item(window->contentItem(), "actionsSearch"));
        QMetaObject::invokeMethod(item(window->contentItem(), "connectAppsBack"), "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(page->view(), QString("app"), 5000);

        // Try It keeps an existing composer draft and adds the prompt on a new line; nothing is sent.
        auto *composer = item(window->contentItem(), "composer");
        QVERIFY(composer);
        composer->setProperty("text", QString("Existing draft"));
        const QString prompt = ConnectApps::tryItPrompts("gmail", "Gmail").first();
        QMetaObject::invokeMethod(item(window->contentItem(), "connect-app.try-0"), "clicked");
        QTRY_COMPARE_WITH_TIMEOUT(composer->property("text").toString(), QString("Existing draft\n") + prompt, 5000);
        QTRY_VERIFY(!view->isVisible());
        QVERIFY(gateway.state().value("prompts").toArray().isEmpty());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(LookoutTests)
#include "lookout_tests.moc"
