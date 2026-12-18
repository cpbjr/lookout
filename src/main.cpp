// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
//
// `lookout`                 opens the window (or brings the running one forward)
// `lookout --background`    stays connected with no window, for approvals while you work
// `lookout approve N`       answers approval N with "once"; `lookout deny N` refuses it
// `lookout status [--json]` the connection and what's waiting
// `lookout add-gateway NAME URL USERNAME` saves a gateway; the password comes on stdin and goes to the keyring

#include <QCoreApplication>
#include <QGuiApplication>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeySequence>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTextStream>
#include <QTimer>
#include <QUrl>
#include <memory>

#include <termios.h>
#include <unistd.h>

#include "backend.h"
#include "controlserver.h"
#include "notifier.h"
#include "secretstore.h"
#include "theme.h"
#include "translator.h"

namespace {

const char *Version = "0.1.0";

QTextStream &out() {
    static QTextStream stream(stdout);
    return stream;
}

QTextStream &err() {
    static QTextStream stream(stderr);
    return stream;
}

int usage(int code) {
    (code ? err() : out())
        << "Usage: lookout [open | --background | approve N | deny N | status [--json] |\n"
           "               add-gateway NAME URL USERNAME | --help | --version]\n"
           "\n"
           "  open           open the window, or bring the running one forward (the default)\n"
           "  --background   stay connected with no window; approvals arrive as notifications\n"
           "  approve N      run approval N once     deny N   refuse it\n"
           "  status         the gateway connection and the approvals waiting\n"
           "  add-gateway    save a gateway; type its password on stdin, it goes to the keyring\n"
        << Qt::flush;
    return code;
}

// One line from stdin, without echo when it's a terminal.
QString readSecret() {
    const bool terminal = ::isatty(STDIN_FILENO);
    termios saved{};
    if (terminal) {
        err() << "Password: " << Qt::flush;
        ::tcgetattr(STDIN_FILENO, &saved);
        termios quiet = saved;
        quiet.c_lflag &= ~tcflag_t(ECHO);
        ::tcsetattr(STDIN_FILENO, TCSANOW, &quiet);
    }
    QTextStream in(stdin);
    const QString line = in.readLine();
    if (terminal) {
        ::tcsetattr(STDIN_FILENO, TCSANOW, &saved);
        err() << "\n" << Qt::flush;
    }
    return line;
}

int addGateway(const QStringList &args) {
    if (args.size() != 5)
        return usage(2);
    GatewayConfig config{args[2], QUrl(args[3]), args[4]};
    if (!config.url.isValid() || (config.url.scheme() != "http" && config.url.scheme() != "https")) {
        err() << "lookout: the URL must start with http:// or https://\n";
        return 2;
    }
    if (config.url.scheme() == "http" && config.url.host() != "127.0.0.1" && config.url.host() != "localhost")
        err() << "lookout: warning: " << config.url.host() << " is plain http, so the password crosses the network unencrypted\n";
    const QString password = readSecret();
    if (password.isEmpty()) {
        err() << "lookout: no password given, nothing saved\n";
        return 2;
    }
    KeyringSecretStore keyring;
    QString error;
    if (!keyring.store(config.name, password, &error)) {
        err() << "lookout: the keyring refused the password: " << error << "\n";
        return 1;
    }
    QList<GatewayConfig> gateways = Backend::readGateways(Backend::configPath(), &error);
    gateways.removeIf([&](const GatewayConfig &g) { return g.name == config.name; });
    gateways.prepend(config);
    if (!Backend::writeGateways(Backend::configPath(), gateways, &error)) {
        err() << "lookout: can't write " << Backend::configPath() << ": " << error << "\n";
        return 1;
    }
    out() << "Saved " << config.name << ". The password is in your keyring, not on disk.\n" << Qt::flush;
    return 0;
}

int ask(const QJsonObject &request, bool json) {
    QString error;
    const auto answer = ControlServer::ask(ControlServer::defaultPath(), request, 3000, &error);
    if (!answer) {
        err() << "lookout: Lookout isn't running (start it with `lookout --background`)\n";
        return 3;
    }
    if (json) {
        out() << QJsonDocument(*answer).toJson(QJsonDocument::Compact) << "\n" << Qt::flush;
        return answer->value("ok").toBool() ? 0 : 1;
    }
    if (!answer->value("ok").toBool()) {
        err() << "lookout: " << answer->value("error").toString() << "\n";
        return 1;
    }
    if (request.value("command").toString() == "status") {
        out() << answer->value("gateway").toString() << ": " << answer->value("status").toString() << "\n";
        if (const QString why = answer->value("error").toString(); !why.isEmpty())
            out() << "  " << why << "\n";
        for (const QJsonValue &value : answer->value("approvals").toArray()) {
            const QJsonObject approval = value.toObject();
            out() << "  " << approval.value("number").toInt() << ": " << approval.value("command").toString() << "\n";
        }
        out() << Qt::flush;
    }
    return 0;
}

int cli(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);
    app.setApplicationName("lookout");
    const QStringList args = app.arguments();
    const QString command = args.value(1);
    if (command == "--help" || command == "-h" || command == "help")
        return usage(0);
    if (command == "--version") {
        out() << "lookout " << Version << "\n" << Qt::flush;
        return 0;
    }
    if (command == "add-gateway")
        return addGateway(args);
    if (command == "status")
        return ask({{"command", "status"}}, args.value(2) == "--json");
    if (command == "approve" || command == "deny") {
        bool number = false;
        const int n = args.value(2).toInt(&number);
        if (!number || n < 1 || args.size() != 3)
            return usage(2);
        return ask({{"command", command}, {"number", n}}, false);
    }
    return usage(2);
}

} // namespace

int main(int argc, char *argv[]) {
    const QString command = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QString();
    const bool background = command == "--background";
    if (!command.isEmpty() && command != "open" && !background)
        return cli(argc, argv);

    QGuiApplication app(argc, argv);
    // A Lookout already running gets the window instead.
    if (!background && ControlServer::ask(ControlServer::defaultPath(), {{"command", "open"}}, 500))
        return 0;
    app.setApplicationName("lookout");
    app.setApplicationVersion(Version);
    // Matches the window to lookout.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon.
    app.setDesktopFileName("lookout");
    app.setWindowIcon(QIcon::fromTheme("lookout", QIcon(":/lookout.svg")));
    app.setQuitOnLastWindowClosed(!background);
    QQuickStyle::setStyle("Material");

    Translator translator;
    app.installTranslator(&translator);
    Theme theme;
    KeyringSecretStore keyring;
    Notifier notifier(QCoreApplication::applicationFilePath());
    Backend backend(&keyring, &notifier);
    backend.setCachePath(Backend::cachePath());

    ControlServer control([&backend](const QJsonObject &request) { return backend.control(request); });
    QString error;
    if (!control.listen(ControlServer::defaultPath(), &error))
        err() << "lookout: no control socket (" << error << "), so notification buttons and `lookout approve` won't reach this window\n"
              << Qt::flush;

    const QList<GatewayConfig> gateways = Backend::readGateways(Backend::configPath(), &error);
    if (!gateways.isEmpty())
        backend.start(gateways.first());

    std::unique_ptr<QQmlApplicationEngine> engine;
    auto window = [&engine]() -> QQuickWindow * {
        return engine && !engine->rootObjects().isEmpty() ? qobject_cast<QQuickWindow *>(engine->rootObjects().constFirst()) : nullptr;
    };
    auto open = [&]() {
        if (!engine) {
            engine = std::make_unique<QQmlApplicationEngine>();
            QObject::connect(&translator, &Translator::changed, engine.get(), &QQmlEngine::retranslate);
            engine->rootContext()->setContextProperty("translator", &translator);
            engine->rootContext()->setContextProperty("theme", &theme);
            engine->rootContext()->setContextProperty("backend", &backend);
            engine->load(QUrl("qrc:/Main.qml"));
        }
        if (QQuickWindow *w = window()) {
            w->show();
            w->raise();
            w->requestActivate();
        }
    };
    QObject::connect(&backend, &Backend::openRequested, &app, open);

    if (!background) {
        open();
        if (!window())
            return 1;
    }

    // `omarchy agent look app` runs the app offscreen with these set, to see
    // the window without a display: size it to OMARCHY_LOOK_SIZE when given,
    // press the keys in OMARCHY_LOOK_KEYS through the window's Shortcuts,
    // save it once it has settled, and quit.
    if (const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"); !shot.isEmpty() && window()) {
        const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
        if (size.size() == 2)
            window()->resize(size[0].toInt(), size[1].toInt());
        const QStringList keys = qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < keys.size(); ++i) {
            QTimer::singleShot(800 + i * 300, &app, [&window, key = QKeySequence(keys[i])] {
                for (QObject *shortcut : window()->findChildren<QObject *>()) {
                    if (qstrcmp(shortcut->metaObject()->className(), "QQuickShortcut") == 0
                        && shortcut->property("enabled").toBool()
                        && QKeySequence(shortcut->property("sequence").toString()) == key) {
                        QMetaObject::invokeMethod(shortcut, "activated");
                        break;
                    }
                }
            });
        }
        const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS") ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS") : 1500;
        QTimer::singleShot(800 + keys.size() * 300 + delay, &app, [&window, shot] {
            window()->grabWindow().save(shot);
            QCoreApplication::quit();
        });
    }

    return app.exec();
}
