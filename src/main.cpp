// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
//
// `lookout`                 opens the window (or brings the running one forward)
// `lookout --background`    stays connected with no window, for approvals while you work
// `lookout approve N`       answers approval N with "once"; `lookout deny N` refuses it
// `lookout status [--json]` the connection and what's waiting
// `lookout add-gateway NAME URL USERNAME` saves a gateway; the password comes on stdin and goes to the keyring
// `lookout add-gateway NAME URL --nous`    saves one that signs in with Nous, in your browser
// `lookout sign-in NAME`    signs a saved gateway in again: a new password, or Nous in the browser
// `lookout gateways`        the saved gateways, the one in use marked
// `lookout use NAME`        moves to another saved gateway
// `lookout remove-gateway NAME` forgets a gateway and takes its password out of the keyring

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFileInfo>
#include <QSocketNotifier>
#include <QProcess>
#include <QGuiApplication>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeySequence>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTextStream>
#include <QTimer>
#include <QUrl>
#include <algorithm>
#include <memory>
#include <optional>

#include <csignal>
#include <sys/socket.h>
#include <termios.h>
#include <unistd.h>

#include "backend.h"
#include "headprovider.h"
#include "mediaprovider.h"
#include "controlserver.h"
#include "nous.h"
#include "notifier.h"
#include "secretstore.h"
#include "setup.h"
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
           "               add-gateway NAME URL (USERNAME | --nous) | sign-in NAME | gateways | use NAME |\n"
           "               remove-gateway NAME | setup [--yes] | teardown [--yes] |\n"
           "               --help | --version]\n"
           "\n"
           "  open           open the window, or bring the running one forward (the default)\n"
           "  --background   stay connected with no window; approvals arrive as notifications\n"
           "  approve N      run approval N once     deny N   refuse it\n"
           "  status         the gateway connection and the approvals waiting\n"
           "  add-gateway    save a gateway; type its password on stdin, it goes to the keyring,\n"
           "                 or with --nous, sign in with Nous in your browser\n"
           "  sign-in        sign a saved gateway in again\n"
           "  gateways       list the saved gateways; * marks the one in use\n"
           "  use            move to another saved gateway\n"
           "  remove-gateway forget a gateway and take its password out of the keyring\n"
           "  setup          add the SUPER+SHIFT+L keybind and the bar widget, and start Lookout at\n"
           "                 login; each change is shown and asked about first (--yes makes them all)\n"
           "  teardown       take back what setup added\n"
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

// Tells a running Lookout something; nothing when none is running.
std::optional<QJsonObject> tellRunning(const QJsonObject &request) {
    return ControlServer::ask(ControlServer::defaultPath(), request, 3000);
}

// Sign in with Nous: the browser goes to the gateway, then Nous, and comes back to a listener on this
// computer. Nothing when it didn't work, after saying why.
std::optional<NousTokens> signInWithNous(const QUrl &url) {
    NousSignIn signIn;
    std::optional<NousTokens> result;
    QEventLoop loop;
    QObject::connect(&signIn, &NousSignIn::openBrowser, [](const QUrl &authorize) {
        out() << "Opening your browser to sign in with Nous. If it doesn't open, go to:\n  "
              << authorize.toString(QUrl::FullyEncoded) << "\n" << Qt::flush;
        QProcess::startDetached("xdg-open", {authorize.toString(QUrl::FullyEncoded)});
    });
    QObject::connect(&signIn, &NousSignIn::finished, [&](const NousTokens &tokens) {
        result = tokens;
        loop.quit();
    });
    QObject::connect(&signIn, &NousSignIn::failed, [&](const QString &code, const QString &message) {
        err() << "lookout: Sign in with Nous didn't finish (" << code << "): " << message << "\n";
        loop.quit();
    });
    signIn.start(url);
    loop.exec();
    return result;
}

bool validUrl(const QUrl &url) {
    if (!url.isValid() || (url.scheme() != "http" && url.scheme() != "https") || url.host().isEmpty()) {
        err() << "lookout: the URL must start with http:// or https://\n";
        return false;
    }
    if (url.scheme() == "http" && url.host() != "127.0.0.1" && url.host() != "localhost")
        err() << "lookout: warning: " << url.host() << " is plain http, so your sign-in crosses the network unencrypted\n";
    return true;
}

// The secret a gateway signs in with, asked for now: a password on stdin, or Nous in the browser.
std::optional<QString> askSecret(GatewayConfig &config) {
    if (config.kind == "nous") {
        const auto tokens = signInWithNous(config.url);
        if (!tokens)
            return std::nullopt;
        config.username = "nous:" + tokens->userId;
        return QString::fromUtf8(tokens->toJson());
    }
    const QString password = readSecret();
    if (password.isEmpty()) {
        err() << "lookout: no password given, nothing saved\n";
        return std::nullopt;
    }
    return password;
}

int addGateway(const QStringList &args) {
    if (args.size() != 5)
        return usage(2);
    GatewayConfig config{args[2], QUrl(args[3]), args[4]};
    if (args[4] == "--nous") {
        config.kind = "nous";
        config.username.clear();
    }
    if (!validUrl(config.url))
        return 2;
    const std::optional<QString> secret = askSecret(config);
    if (!secret)
        return config.kind == "nous" ? 1 : 2;
    KeyringSecretStore keyring;
    QString error;
    if (!keyring.store(config.name, *secret, &error)) {
        err() << "lookout: the keyring refused it: " << error << "\n";
        return 1;
    }
    QList<GatewayConfig> gateways = Backend::readGateways(Backend::configPath(), &error);
    gateways.removeIf([&](const GatewayConfig &g) { return g.name == config.name; });
    gateways.prepend(config);
    if (!Backend::writeGateways(Backend::configPath(), gateways, &error)) {
        err() << "lookout: can't write " << Backend::configPath() << ": " << error << "\n";
        return 1;
    }
    out() << "Saved " << config.name << (config.kind == "nous" ? ". The Nous sign-in" : ". The password")
          << " is in your keyring, not on disk.\n" << Qt::flush;
    tellRunning({{"command", "reload"}});
    tellRunning({{"command", "restart"}, {"name", config.name}}); // when it was saved before, with an older sign-in
    return 0;
}

int signInAgain(const QStringList &args) {
    if (args.size() != 3)
        return usage(2);
    QString error;
    QList<GatewayConfig> gateways = Backend::readGateways(Backend::configPath(), &error);
    const auto found = std::find_if(gateways.begin(), gateways.end(), [&](const GatewayConfig &g) { return g.name == args[2]; });
    if (found == gateways.end()) {
        err() << "lookout: no gateway is saved as " << args[2] << "\n";
        return 1;
    }
    const std::optional<QString> secret = askSecret(*found);
    if (!secret)
        return 1;
    KeyringSecretStore keyring;
    if (!keyring.store(found->name, *secret, &error)) {
        err() << "lookout: the keyring refused it: " << error << "\n";
        return 1;
    }
    if (!Backend::writeGateways(Backend::configPath(), gateways, &error)) {
        err() << "lookout: can't write " << Backend::configPath() << ": " << error << "\n";
        return 1;
    }
    tellRunning({{"command", "restart"}, {"name", found->name}});
    out() << "Signed in to " << found->name << " again.\n" << Qt::flush;
    return 0;
}

int listGateways() {
    QString error;
    const QList<GatewayConfig> gateways = Backend::readGateways(Backend::configPath(), &error);
    if (!error.isEmpty()) {
        err() << "lookout: " << error << "\n";
        return 1;
    }
    if (gateways.isEmpty()) {
        out() << "No gateways saved. Add one with `lookout add-gateway NAME URL USERNAME`.\n" << Qt::flush;
        return 0;
    }
    for (int i = 0; i < gateways.size(); ++i)
        out() << (i == 0 ? "* " : "  ") << gateways[i].name << "  " << gateways[i].url.toString() << "  "
              << gateways[i].username << "\n";
    out() << Qt::flush;
    return 0;
}

int useGateway(const QStringList &args) {
    if (args.size() != 3)
        return usage(2);
    const QString name = args[2];
    // A running Lookout moves its chat over and remembers the choice itself.
    if (const auto answer = tellRunning({{"command", "use"}, {"name", name}})) {
        if (!answer->value("ok").toBool()) {
            err() << "lookout: " << answer->value("error").toString() << "\n";
            return 1;
        }
        out() << "Using " << name << ".\n" << Qt::flush;
        return 0;
    }
    QString error;
    QList<GatewayConfig> gateways = Backend::readGateways(Backend::configPath(), &error);
    const auto found = std::find_if(gateways.begin(), gateways.end(), [&](const GatewayConfig &g) { return g.name == name; });
    if (found == gateways.end()) {
        err() << "lookout: no gateway is saved as " << name << "\n";
        return 1;
    }
    const GatewayConfig config = *found;
    gateways.erase(found);
    gateways.prepend(config);
    if (!Backend::writeGateways(Backend::configPath(), gateways, &error)) {
        err() << "lookout: can't write " << Backend::configPath() << ": " << error << "\n";
        return 1;
    }
    out() << "Lookout will use " << name << " when it starts.\n" << Qt::flush;
    return 0;
}

int removeGateway(const QStringList &args) {
    if (args.size() != 3)
        return usage(2);
    const QString name = args[2];
    QString error;
    QList<GatewayConfig> gateways = Backend::readGateways(Backend::configPath(), &error);
    if (gateways.removeIf([&](const GatewayConfig &g) { return g.name == name; }) == 0) {
        err() << "lookout: no gateway is saved as " << name << "\n";
        return 1;
    }
    if (!Backend::writeGateways(Backend::configPath(), gateways, &error)) {
        err() << "lookout: can't write " << Backend::configPath() << ": " << error << "\n";
        return 1;
    }
    KeyringSecretStore keyring;
    if (!keyring.remove(name, &error) && !error.isEmpty())
        err() << "lookout: warning: the keyring kept the password: " << error << "\n";
    tellRunning({{"command", "reload"}});
    out() << "Removed " << name << ".\n" << Qt::flush;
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
            out() << "  " << approval.value("number").toInt() << ": " << approval.value("command").toString();
            // An approval from a watched gateway says which one asked.
            if (const QString from = approval.value("gateway").toString(); from != answer->value("gateway").toString())
                out() << "  (" << from << ")";
            out() << "\n";
        }
        out() << Qt::flush;
    }
    return 0;
}

int setUp(bool teardown, bool yes) {
    Setup::Environment environment;
    environment.config = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    environment.pluginSource = QDir(QCoreApplication::applicationDirPath()
                                    + QStringLiteral("/../share/lookout/omarchy-plugin/lookout.bar")).absolutePath();
    environment.run = [](const QString &program, const QStringList &arguments) {
        QProcess process;
        process.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        process.setStandardOutputFile(QProcess::nullDevice());
        process.start(program, arguments);
        if (!process.waitForStarted() || !process.waitForFinished(120000))
            return -1;
        return process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1;
    };
    environment.has = [](const QString &program) { return !QStandardPaths::findExecutable(program).isEmpty(); };
    QStringList notes;
    const QList<Setup::Step> steps = teardown ? Setup::teardownSteps(environment, &notes)
                                              : Setup::setupSteps(environment, &notes);
    if (!yes && !steps.isEmpty() && !::isatty(STDIN_FILENO)) {
        err() << "lookout: " << (teardown ? "teardown" : "setup")
              << " asks before each change; pass --yes to make them all\n" << Qt::flush;
        return 2;
    }
    if (steps.isEmpty())
        out() << "Nothing to change.\n";
    int failed = 0;
    QTextStream in(stdin);
    for (const Setup::Step &step : steps) {
        out() << step.what << "\n" << Qt::flush;
        if (!yes) {
            out() << "  Do this? [y/N] " << Qt::flush;
            const QString answer = in.readLine().trimmed().toLower();
            if (answer != QLatin1String("y") && answer != QLatin1String("yes")) {
                out() << "  Left as it is.\n" << Qt::flush;
                continue;
            }
        }
        QString error;
        if (step.apply(&error)) {
            out() << "  Done.\n" << Qt::flush;
        } else {
            err() << "  lookout: " << error << "\n" << Qt::flush;
            ++failed;
        }
    }
    for (const QString &note : std::as_const(notes))
        out() << note << "\n";
    out() << Qt::flush;
    return failed ? 1 : 0;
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
    if (command == "gateways")
        return listGateways();
    if (command == "sign-in")
        return signInAgain(args);
    if (command == "use")
        return useGateway(args);
    if (command == "remove-gateway")
        return removeGateway(args);
    if (command == "status")
        return ask({{"command", "status"}}, args.value(2) == "--json");
    if (command == "setup" || command == "teardown") {
        if (args.size() > 3 || (args.size() == 3 && args[2] != "--yes"))
            return usage(2);
        return setUp(command == "teardown", args.size() == 3);
    }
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
    // systemd stops the service with SIGTERM: Lookout quits as if closed, so the bar is told and the
    // control socket goes. The handler only writes a byte; the event loop does the rest.
    static int quitPipe[2] = {-1, -1};
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, quitPipe) == 0) {
        struct sigaction action {};
        action.sa_handler = [](int) {
            const char byte = 1;
            [[maybe_unused]] const ssize_t written = ::write(quitPipe[0], &byte, 1);
        };
        sigemptyset(&action.sa_mask);
        action.sa_flags = SA_RESTART;
        ::sigaction(SIGTERM, &action, nullptr);
        ::sigaction(SIGINT, &action, nullptr);
        auto *quitting = new QSocketNotifier(quitPipe[1], QSocketNotifier::Read, &app);
        QObject::connect(quitting, &QSocketNotifier::activated, &app, &QCoreApplication::quit);
    }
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
    backend.setSettingsPath(Backend::settingsPath());
    // Replies and failures come as notifications while you're not looking at the window.
    backend.setAttentive(!background);
    QObject::connect(&app, &QGuiApplication::applicationStateChanged, &backend,
                     [&backend](Qt::ApplicationState state) { backend.setAttentive(state == Qt::ApplicationActive); });
    backend.setGatewaysPath(Backend::configPath());

    ControlServer control([&backend](const QJsonObject &request) { return backend.control(request); });
    QString error;
    if (!control.listen(ControlServer::defaultPath(), &error))
        err() << "lookout: no control socket (" << error << "), so notification buttons and `lookout approve` won't reach this window\n"
              << Qt::flush;

    error.clear();
    const QList<GatewayConfig> gateways = Backend::readGateways(Backend::configPath(), &error);
    if (!error.isEmpty())
        err() << "lookout: " << error << "\n" << Qt::flush;
    if (!gateways.isEmpty())
        backend.start(gateways.first());
    // The other saved gateways stay connected too, so their approvals reach you as well.
    backend.setWatchOthers(true);
    // What the bar widget shows, next to the control socket.
    backend.setBarPath(QFileInfo(ControlServer::defaultPath()).absolutePath() + QStringLiteral("/bar.json"));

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
            engine->addImageProvider(QStringLiteral("gateway"), new MediaProvider(&backend));
            engine->addImageProvider(QStringLiteral("head"), new HeadProvider);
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
