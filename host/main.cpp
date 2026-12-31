// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
#include "hostserver.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QStandardPaths>

#include <cstdio>

// lookout-host: Bots on this computer (docs/own-bots.md). Lookout starts it; it answers on 127.0.0.1 only.
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("lookout-host"));
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Bots on this computer, for Lookout."));
    parser.addHelpOption();
    parser.addOption({QStringLiteral("data"), QStringLiteral("The folder its chats and settings live in."), QStringLiteral("folder"),
                      QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/lookout/host")});
    parser.addOption({QStringLiteral("port"), QStringLiteral("The port on 127.0.0.1 (0: one that is free)."), QStringLiteral("port"), QString::number(HostServer::Port)});
    parser.process(app);
    HostServer server(parser.value(QStringLiteral("data")));
    QString error;
    if (!server.start(quint16(parser.value(QStringLiteral("port")).toUInt()), &error)) {
        std::fprintf(stderr, "lookout-host: %s\n", qPrintable(error));
        return 1;
    }
    QObject::connect(&server, &HostServer::quitAsked, &app, &QCoreApplication::quit);
    std::printf("%u\n", unsigned(server.port()));
    std::fflush(stdout);
    return app.exec();
}
