// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Connect Apps (HQ's spec 3x-capabilities §10): Composio, with the owner's own key. Setup and connecting never write
// to the gateway; only the Bots page gives a bot the composio server and its key.
Item {
    id: page
    objectName: "connectAppsView"
    readonly property var c: backend.connectApps
    property string setupKeyText: ""
    property string aliasMode: "add"
    property string aliasAccountId: ""
    property string disconnectTargetId: ""
    property string disconnectTargetName: ""
    property bool disconnectSeveral: false
    property string rowMenuAccountId: ""
    property string rowMenuTitle: ""
    property string lastPhase: ""

    function joinNames(names) {
        if (names.length === 0)
            return ""
        if (names.length === 1)
            return names[0]
        if (names.length === 2)
            return names[0] + " " + qsTr("and") + " " + names[1]
        if (names.length === 3)
            return names[0] + ", " + names[1] + " " + qsTr("and") + " " + names[2]
        return names[0] + ", " + names[1] + " " + qsTr("and %1 more").arg(names.length - 2)
    }
    function onBotNames() {
        var names = []
        var rows = page.c.onBots
        for (var i = 0; i < rows.length; ++i)
            names.push(rows[i].name)
        return page.joinNames(names)
    }
    function askAlias(mode, account) {
        page.aliasMode = mode
        page.aliasAccountId = account ? account.id : ""
        if (mode === "add") {
            aliasDialog.title = qsTr("Add Another %1 Account").arg(page.c.app.name || "")
            aliasDialog.body = qsTr("Give it a short name, like “work”. Your bots use the name to pick the account.")
            aliasDialog.actionWord = qsTr("Continue")
            aliasField.text = ""
        } else {
            var unnamed = !account || account.alias.length === 0
            aliasDialog.title = unnamed ? qsTr("Name This Account") : qsTr("Rename %1").arg(account.title || "")
            aliasDialog.body = qsTr("A short name, like “work”. Your bots use the name to pick the account.")
            aliasDialog.actionWord = qsTr("Save")
            aliasField.text = page.c.aliasSuggestionFor(page.aliasAccountId)
        }
        aliasField.selectAll()
        aliasDialog.open()
        aliasField.forceActiveFocus()
    }
    function askDisconnect(account, several) {
        page.disconnectTargetId = account.id
        page.disconnectTargetName = account.title || ""
        page.disconnectSeveral = several
        var appName = page.c.app.name || ""
        var heading = several ? qsTr("Disconnect “%1”?").arg(page.disconnectTargetName)
                              : (page.c.view === "account" ? qsTr("Disconnect %1?").arg(appName)
                                                           : qsTr("Disconnect %1?").arg(appName))
        disconnectDialog.title = heading
        disconnectDialog.body = qsTr("Your bots lose access to this %1 account. You can connect it again anytime.").arg(appName)
        disconnectDialog.open()
    }

    Connections {
        target: page.c
        function onChanged() {
            if (page.c.phase !== page.lastPhase) {
                page.lastPhase = page.c.phase
                if (page.c.phase === "setup")
                    page.setupKeyText = ""
            }
        }
    }

    component AppLogo: Item {
        id: logoRoot
        property string slug: ""
        property string name: ""
        property string source: ""
        property real side: 34
        width: side
        height: side
        Rectangle {
            anchors.fill: parent
            radius: logoRoot.side * 0.24
            color: theme.colors.selection
            visible: logoImage.status !== Image.Ready
            Label {
                anchors.centerIn: parent
                text: (logoRoot.name.length > 0 ? logoRoot.name : logoRoot.slug).substring(0, 1).toUpperCase()
                color: theme.foreground
                font.pixelSize: logoRoot.side * 0.45
                font.bold: true
            }
        }
        Image {
            id: logoImage
            anchors.fill: parent
            anchors.margins: logoRoot.side * 0.1
            fillMode: Image.PreserveAspectFit
            source: logoRoot.source
            asynchronous: true
        }
    }

    component NoticeBox: Rectangle {
        id: noticeRoot
        property string heading: ""
        property string body: ""
        property bool isError: false
        visible: noticeRoot.heading.length > 0 || noticeRoot.body.length > 0
        Layout.fillWidth: true
        Layout.leftMargin: 16
        Layout.rightMargin: 16
        Layout.topMargin: 4
        color: theme.colors.selection
        radius: theme.radius
        implicitHeight: noticeColumn.implicitHeight + 16
        ColumnLayout {
            id: noticeColumn
            anchors.fill: parent
            anchors.margins: 8
            spacing: 4
            Label {
                visible: noticeRoot.heading.length > 0
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: noticeRoot.heading
                font.bold: true
            }
            Label {
                visible: noticeRoot.body.length > 0
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: noticeRoot.body
                color: noticeRoot.isError ? theme.colors.red : theme.colors.muted
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 12
            Layout.topMargin: 8
            spacing: 8
            Button {
                objectName: "connectAppsBack"
                visible: page.c.phase === "ready" && page.c.view !== "home"
                flat: true
                font.capitalization: Font.MixedCase
                text: "‹  " + qsTr("Back")
                Accessible.name: qsTr("Back")
                onClicked: page.c.back()
            }
            Label {
                objectName: "connectAppsTitle"
                Layout.fillWidth: true
                text: page.c.pageTitle
                font.pixelSize: 18
                font.bold: true
                elide: Text.ElideRight
            }
            Button {
                id: accountButton
                objectName: "connect-apps.account"
                visible: page.c.phase === "ready" && page.c.view === "home"
                flat: true
                focusPolicy: Qt.NoFocus
                text: "⋯"
                Accessible.name: qsTr("Composio account")
                onClicked: accountMenu.popup(accountButton, accountButton.width - accountMenu.implicitWidth, accountButton.height)
            }
        }

        // Loading.
        ColumnLayout {
            objectName: "connectAppsLoading"
            visible: page.c.phase === "loading" || page.c.phase.length === 0
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: 40
            spacing: 12
            BusyIndicator {
                Layout.alignment: Qt.AlignHCenter
                running: visible
            }
            Label {
                Layout.alignment: Qt.AlignHCenter
                text: qsTr("Loading…")
                color: theme.colors.muted
            }
        }

        // Failed.
        ColumnLayout {
            objectName: "connectAppsFailed"
            visible: page.c.phase === "failed"
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: 40
            Layout.maximumWidth: 460
            spacing: 8
            Label {
                Layout.alignment: Qt.AlignHCenter
                text: qsTr("Couldn’t Load Composio")
                font.bold: true
            }
            Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                color: theme.colors.red
                text: page.c.error
            }
            Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                color: theme.colors.muted
                text: qsTr("Check your connection, then try again.")
            }
            Button {
                objectName: "connectAppsRetry"
                Layout.alignment: Qt.AlignHCenter
                font.capitalization: Font.MixedCase
                text: qsTr("Try Again")
                onClicked: page.c.retry()
            }
        }

        // Setup: the owner's own Composio key. Never writes to the gateway.
        ScrollView {
            id: setupScroll
            objectName: "connect-apps.setup"
            visible: page.c.phase === "setup"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            ColumnLayout {
                width: Math.max(1, setupScroll.availableWidth)
                spacing: 10

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.topMargin: 16
                    Layout.leftMargin: 24
                    Layout.rightMargin: 24
                    spacing: 10
                    RowLayout {
                        Layout.alignment: Qt.AlignHCenter
                        spacing: 10
                        Repeater {
                            model: page.c.heroApps
                            delegate: AppLogo {
                                side: 48
                                slug: modelData.slug
                                name: modelData.name
                                source: modelData.logoUrl
                            }
                        }
                    }
                    Label {
                        objectName: "connect-apps.setup-title"
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        text: qsTr("Let your bots use your apps")
                        font.pixelSize: 20
                        font.bold: true
                        wrapMode: Text.Wrap
                    }
                    Label {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        color: theme.colors.muted
                        text: qsTr("Connect Gmail, Calendar, GitHub and hundreds more through your own free Composio account. Then choose which bots can use them.")
                    }
                }

                NoticeBox {
                    objectName: "connect-apps.notice"
                    heading: page.c.setupNoticeTitle
                    body: page.c.setupNoticeText
                    isError: page.c.setupNoticeError
                }

                Button {
                    objectName: "connect-apps.use-gateway-key"
                    visible: page.c.gatewayKeyAvailable
                    Layout.fillWidth: true
                    Layout.leftMargin: 24
                    Layout.rightMargin: 24
                    highlighted: true
                    font.capitalization: Font.MixedCase
                    text: page.c.settingUp ? qsTr("Setting Up…") : qsTr("Use the Key on Your Gateway")
                    enabled: !page.c.settingUp
                    onClicked: page.c.useGatewayKey()
                }
                Label {
                    visible: page.c.gatewayKeyAvailable
                    Layout.fillWidth: true
                    Layout.leftMargin: 24
                    Layout.rightMargin: 24
                    wrapMode: Text.Wrap
                    color: theme.colors.muted
                    font.pixelSize: 12
                    text: qsTr("Your gateway already has a Composio key. To use a different one, follow the steps below.")
                }

                Label {
                    Layout.leftMargin: 24
                    text: qsTr("Paste it here")
                    color: theme.colors.muted
                    font.pixelSize: 12
                }
                RowLayout {
                    Layout.fillWidth: true
                    Layout.leftMargin: 24
                    Layout.rightMargin: 24
                    spacing: 8
                    TextField {
                        id: keyField
                        objectName: "connect-apps.key"
                        Layout.fillWidth: true
                        enabled: !page.c.settingUp
                        echoMode: TextInput.Password
                        selectByMouse: true
                        placeholderText: qsTr("Composio API key")
                        text: page.setupKeyText
                        onTextEdited: page.setupKeyText = text
                        onAccepted: if (!page.c.settingUp && page.setupKeyText.trim().length > 0) page.c.setUp(page.setupKeyText)
                    }
                    Button {
                        objectName: "connect-apps.paste"
                        enabled: !page.c.settingUp
                        flat: true
                        font.capitalization: Font.MixedCase
                        text: qsTr("Paste")
                        onClicked: {
                            keyField.paste()
                            var pasted = keyField.text.trim()
                            if (pasted.length === 0) {
                                if (keyField.text.length > 0)
                                    page.c.showPasteNotice("failed")
                                else
                                    page.c.showPasteNotice("empty")
                                page.setupKeyText = ""
                            } else {
                                page.setupKeyText = pasted
                            }
                        }
                    }
                }
                Button {
                    objectName: "connect-apps.continue"
                    Layout.leftMargin: 24
                    Layout.rightMargin: 24
                    highlighted: true
                    font.capitalization: Font.MixedCase
                    text: page.c.settingUp ? qsTr("Checking…") : qsTr("Continue")
                    enabled: !page.c.settingUp && page.setupKeyText.trim().length > 0
                    onClicked: page.c.setUp(page.setupKeyText)
                }
                Label {
                    Layout.fillWidth: true
                    Layout.leftMargin: 24
                    Layout.rightMargin: 24
                    wrapMode: Text.Wrap
                    color: theme.colors.muted
                    font.pixelSize: 12
                    text: qsTr("Your key stays in this computer’s keyring. Nothing changes on your gateway until you turn on a bot.")
                }
                RowLayout {
                    Layout.fillWidth: true
                    Layout.leftMargin: 24
                    Layout.rightMargin: 24
                    Layout.bottomMargin: 16
                    spacing: 12
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        Label { text: qsTr("Get a free Composio key"); font.bold: true }
                        Label {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            color: theme.colors.muted
                            font.pixelSize: 12
                            text: qsTr("Sign up, then copy a key from Settings › API Keys.")
                        }
                    }
                    Button {
                        objectName: "connect-apps.open-composio"
                        flat: true
                        font.capitalization: Font.MixedCase
                        text: qsTr("Open")
                        onClicked: page.c.openComposio()
                    }
                }
            }
        }

        // Home.
        ScrollView {
            id: homeScroll
            objectName: "connect-apps.home"
            visible: page.c.phase === "ready" && page.c.view === "home"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            ColumnLayout {
                width: Math.max(1, homeScroll.availableWidth)
                spacing: 8

                TextField {
                    objectName: "connectAppsSearch"
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.topMargin: 4
                    selectByMouse: true
                    placeholderText: qsTr("Search apps")
                    text: page.c.query
                    onTextEdited: page.c.query = text
                }

                ColumnLayout {
                    visible: page.c.query.trim().length === 0
                    Layout.fillWidth: true
                    spacing: 8

                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: 16
                        Layout.rightMargin: 16
                        Layout.topMargin: 8
                        spacing: 4
                        Label {
                            visible: !page.c.connectedLoaded
                            text: qsTr("Loading…")
                            color: theme.colors.muted
                        }
                        Label {
                            visible: page.c.connectedLoaded && page.c.connectedApps.length === 0
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            text: qsTr("Connect your first app")
                            font.pixelSize: 18
                            font.bold: true
                        }
                        Label {
                            visible: page.c.connectedLoaded && page.c.connectedApps.length === 0
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            color: theme.colors.muted
                            text: qsTr("Tap an app below to sign in to it. Then choose which bots can use it.")
                        }
                        RowLayout {
                            visible: page.c.connectedLoaded && page.c.connectedApps.length > 0
                            spacing: 10
                            Row {
                                spacing: 4
                                Repeater {
                                    model: page.c.connectedApps.slice(0, 3)
                                    delegate: AppLogo {
                                        side: 34
                                        slug: modelData.slug
                                        name: modelData.name
                                        source: modelData.logoUrl
                                    }
                                }
                            }
                            Label {
                                objectName: "connect-apps.count"
                                text: page.c.connectedApps.length === 1 ? qsTr("1 app connected")
                                      : qsTr("%1 apps connected").arg(page.c.connectedApps.length)
                                font.bold: true
                            }
                        }
                    }

                    ItemDelegate {
                        objectName: "connect-apps.bots-row"
                        Layout.fillWidth: true
                        Layout.leftMargin: 8
                        Layout.rightMargin: 8
                        hoverEnabled: false
                        onClicked: page.c.openBots()
                        contentItem: RowLayout {
                            spacing: 12
                            Item {
                                width: 34
                                height: 34
                                Rectangle {
                                    anchors.fill: parent
                                    radius: 17
                                    color: theme.colors.selection
                                    visible: page.c.onBots.length === 0
                                    Label {
                                        anchors.centerIn: parent
                                        text: "+"
                                        color: theme.accent
                                        font.bold: true
                                    }
                                }
                                Row {
                                    visible: page.c.onBots.length > 0
                                    spacing: -4
                                    Repeater {
                                        model: page.c.onBots.slice(0, 3)
                                        delegate: Image {
                                            width: 30
                                            height: 30
                                            sourceSize: Qt.size(60, 60)
                                            source: modelData.head + (theme.light ? "" : "&dark=1")
                                        }
                                    }
                                }
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2
                                Label {
                                    Layout.fillWidth: true
                                    wrapMode: Text.Wrap
                                    text: page.c.botsRowTitle
                                    font.bold: true
                                }
                                Label {
                                    visible: page.c.botsRowSubtitle.length > 0
                                    Layout.fillWidth: true
                                    wrapMode: Text.Wrap
                                    text: page.c.botsRowSubtitle
                                    color: page.c.botsRowChoose ? theme.accent : theme.colors.muted
                                    font.pixelSize: 12
                                }
                            }
                            Label { text: "›"; color: theme.colors.muted }
                        }
                    }

                    NoticeBox {
                        objectName: "connect-apps.connectedError"
                        visible: page.c.connectedError.length > 0
                        heading: page.c.connectedError.length > 0 ? qsTr("Couldn’t Load Your Apps") : ""
                        body: page.c.connectedError
                        isError: true
                    }
                    Button {
                        visible: page.c.connectedError.length > 0
                        Layout.leftMargin: 16
                        flat: true
                        font.capitalization: Font.MixedCase
                        text: qsTr("Try Again")
                        onClicked: page.c.refreshHome()
                    }

                    Label {
                        visible: page.c.connectedLoaded && page.c.connectedApps.length > 0
                        Layout.leftMargin: 16
                        Layout.topMargin: 8
                        text: qsTr("Connected")
                        color: theme.colors.muted
                        font.pixelSize: 12
                    }
                    Repeater {
                        model: page.c.connectedLoaded ? page.c.connectedApps : []
                        delegate: ItemDelegate {
                            Layout.fillWidth: true
                            Layout.leftMargin: 8
                            Layout.rightMargin: 8
                            hoverEnabled: false
                            objectName: "connect-app-row-" + modelData.slug
                            onClicked: page.c.openApp(modelData.slug)
                            contentItem: RowLayout {
                                spacing: 12
                                AppLogo {
                                    side: 34
                                    slug: modelData.slug
                                    name: modelData.name
                                    source: modelData.logoUrl
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Label { Layout.fillWidth: true; elide: Text.ElideRight; text: modelData.name; font.bold: true }
                                    Label {
                                        Layout.fillWidth: true
                                        elide: Text.ElideRight
                                        font.pixelSize: 12
                                        color: modelData.needsSignIn ? theme.colors.orange : theme.colors.muted
                                        text: modelData.needsSignIn ? qsTr("Needs a new sign-in")
                                            : (modelData.connectedDate.length > 0 ? qsTr("Connected %1").arg(modelData.connectedDate) : qsTr("Connected"))
                                    }
                                }
                                Label { text: "›"; color: theme.colors.muted }
                            }
                        }
                    }

                    Label {
                        Layout.leftMargin: 16
                        Layout.topMargin: 8
                        text: qsTr("Popular")
                        color: theme.colors.muted
                        font.pixelSize: 12
                    }
                    GridLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: 12
                        Layout.rightMargin: 12
                        columns: 4
                        columnSpacing: 8
                        rowSpacing: 8
                        visible: page.c.popularLoaded
                        Repeater {
                            model: page.c.popularApps
                            delegate: ItemDelegate {
                                Layout.fillWidth: true
                                hoverEnabled: false
                                objectName: "connect-app-tile-" + modelData.slug
                                onClicked: page.c.openApp(modelData.slug)
                                contentItem: ColumnLayout {
                                    spacing: 4
                                    AppLogo {
                                        Layout.alignment: Qt.AlignHCenter
                                        side: 44
                                        slug: modelData.slug
                                        name: modelData.name
                                        source: modelData.logoUrl
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        horizontalAlignment: Text.AlignHCenter
                                        wrapMode: Text.Wrap
                                        maximumLineCount: 2
                                        elide: Text.ElideRight
                                        font.pixelSize: 11
                                        text: modelData.name
                                    }
                                }
                            }
                        }
                    }
                    ColumnLayout {
                        visible: page.c.popularLoaded && page.c.popularApps.length === 0
                        Layout.leftMargin: 16
                        Layout.rightMargin: 16
                        spacing: 2
                        Label { text: qsTr("You’ve connected every popular app") }
                        Label { text: qsTr("Find more under Browse."); color: theme.colors.muted; font.pixelSize: 12 }
                    }
                    Label {
                        visible: !page.c.popularLoaded
                        Layout.leftMargin: 16
                        text: qsTr("Loading…")
                        color: theme.colors.muted
                    }

                    Label {
                        Layout.leftMargin: 16
                        Layout.topMargin: 8
                        text: qsTr("Browse")
                        color: theme.colors.muted
                        font.pixelSize: 12
                    }
                    Repeater {
                        model: page.c.categories
                        delegate: ItemDelegate {
                            Layout.fillWidth: true
                            Layout.leftMargin: 8
                            Layout.rightMargin: 8
                            hoverEnabled: false
                            objectName: "connect-category-" + modelData.id
                            onClicked: page.c.openCategory(modelData.id)
                            contentItem: RowLayout {
                                spacing: 12
                                Rectangle {
                                    width: 29
                                    height: 29
                                    radius: 8
                                    color: modelData.color
                                    Label {
                                        anchors.centerIn: parent
                                        text: modelData.glyph
                                        color: "#ffffff"
                                        font.bold: true
                                    }
                                }
                                Label { Layout.fillWidth: true; text: modelData.title }
                                Label { text: "›"; color: theme.colors.muted }
                            }
                        }
                    }
                    ItemDelegate {
                        objectName: "connect-apps.all"
                        Layout.fillWidth: true
                        Layout.leftMargin: 8
                        Layout.rightMargin: 8
                        Layout.bottomMargin: 12
                        hoverEnabled: false
                        onClicked: page.c.openAllApps()
                        contentItem: RowLayout {
                            spacing: 12
                            Rectangle {
                                width: 29
                                height: 29
                                radius: 8
                                color: "#636366"
                                Label { anchors.centerIn: parent; text: "▦"; color: "#ffffff"; font.bold: true }
                            }
                            Label { Layout.fillWidth: true; text: qsTr("All Apps") }
                            Label { text: "›"; color: theme.colors.muted }
                        }
                    }
                }

                // Search results replace the sections while the field has words.
                ColumnLayout {
                    visible: page.c.query.trim().length > 0
                    Layout.fillWidth: true
                    spacing: 8
                    Label {
                        Layout.leftMargin: 16
                        Layout.topMargin: 8
                        text: qsTr("Results")
                        color: theme.colors.muted
                        font.pixelSize: 12
                    }
                    NoticeBox {
                        visible: page.c.searchError.length > 0
                        heading: page.c.searchError.length > 0 ? qsTr("Couldn’t Search") : ""
                        body: page.c.searchError
                        isError: true
                    }
                    Label {
                        visible: !page.c.resultsLoaded && page.c.searchError.length === 0
                        Layout.leftMargin: 16
                        text: qsTr("Loading…")
                        color: theme.colors.muted
                    }
                    Label {
                        visible: page.c.resultsLoaded && page.c.searchError.length === 0 && page.c.searchResults.length === 0
                        Layout.leftMargin: 16
                        Layout.topMargin: 12
                        text: qsTr("No Results for “%1”").arg(page.c.query.trim())
                        color: theme.colors.muted
                    }
                    Repeater {
                        model: page.c.searchResults
                        delegate: ItemDelegate {
                            Layout.fillWidth: true
                            Layout.leftMargin: 8
                            Layout.rightMargin: 8
                            hoverEnabled: false
                            objectName: "connect-app-row-" + modelData.slug
                            onClicked: page.c.openApp(modelData.slug)
                            contentItem: RowLayout {
                                spacing: 12
                                AppLogo {
                                    side: 34
                                    slug: modelData.slug
                                    name: modelData.name
                                    source: modelData.logoUrl
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Label { Layout.fillWidth: true; elide: Text.ElideRight; text: modelData.name; font.bold: true }
                                    Label {
                                        Layout.fillWidth: true
                                        elide: Text.ElideRight
                                        font.pixelSize: 12
                                        color: modelData.needsSignIn ? theme.colors.orange : theme.colors.muted
                                        text: modelData.needsSignIn ? qsTr("Needs a new sign-in")
                                            : (modelData.description.length > 0 ? modelData.description : "")
                                    }
                                }
                                Label {
                                    visible: modelData.connected && !modelData.needsSignIn
                                    text: qsTr("Connected")
                                    color: theme.colors.muted
                                    font.pixelSize: 12
                                }
                                Label { text: "›"; color: theme.colors.muted }
                            }
                        }
                    }
                }
            }
        }

        // Bots.
        ScrollView {
            id: botsScroll
            objectName: "connect-apps.bots"
            visible: page.c.phase === "ready" && page.c.view === "bots"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            ColumnLayout {
                width: Math.max(1, botsScroll.availableWidth)
                spacing: 8

                NoticeBox {
                    objectName: "connect-apps.bots-notice"
                    heading: page.c.botsNoticeTitle
                    body: page.c.botsNoticeText
                    isError: page.c.botsNoticeError
                }

                RowLayout {
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.topMargin: 8
                    spacing: 12
                    Rectangle {
                        width: 29
                        height: 29
                        radius: 8
                        color: theme.accent
                        Label { anchors.centerIn: parent; text: "⚇"; color: theme.accentForeground; font.bold: true }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        Label { text: qsTr("All Bots"); font.bold: true }
                        Label { text: qsTr("Includes bots you create later"); color: theme.colors.muted; font.pixelSize: 12 }
                    }
                    BusyIndicator {
                        visible: page.c.applyingAll
                        running: visible
                        implicitWidth: 24
                        implicitHeight: 24
                    }
                    Switch {
                        objectName: "connect-apps.all-bots"
                        visible: !page.c.applyingAll
                        checked: page.c.allBots
                        enabled: page.c.botsLoaded && !page.c.applyingAll && (page.c.connectPhase.length === 0 || page.c.connectPhase === "idle")
                        Accessible.name: qsTr("All bots can use your apps")
                        onToggled: {
                            const want = checked
                            checked = Qt.binding(() => page.c.allBots)
                            page.c.setAllBots(want)
                        }
                    }
                }
                Label {
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    wrapMode: Text.Wrap
                    color: theme.colors.muted
                    font.pixelSize: 12
                    text: page.c.allBots
                          ? qsTr("Every bot can use your apps. When you add a bot, Lookout gives it your apps too; a bot made on another computer gets them the next time Lookout opens.")
                          : qsTr("Or choose bots one by one. A bot that’s on can use every app you connect.")
                }

                Label {
                    Layout.leftMargin: 16
                    Layout.topMargin: 8
                    text: page.c.botRows.length === 1 ? qsTr("1 bot") : qsTr("%1 bots").arg(page.c.botRows.length)
                    color: theme.colors.muted
                    font.pixelSize: 12
                }
                Label {
                    visible: !page.c.botsLoaded
                    Layout.leftMargin: 16
                    text: qsTr("Loading…")
                    color: theme.colors.muted
                }
                Repeater {
                    model: page.c.botsLoaded ? page.c.botRows : []
                    delegate: RowLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: 16
                        Layout.rightMargin: 16
                        Layout.topMargin: 4
                        Layout.bottomMargin: 4
                        spacing: 12
                        Image {
                            width: 32
                            height: 32
                            sourceSize: Qt.size(64, 64)
                            source: modelData.head + (theme.light ? "" : "&dark=1")
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 4
                            Label { Layout.fillWidth: true; elide: Text.ElideRight; text: modelData.name; font.bold: true }
                            Label {
                                visible: modelData.failed
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                color: theme.colors.red
                                font.pixelSize: 11
                                text: modelData.failed
                                      ? qsTr("Couldn’t turn %1: %2").arg(modelData.failedOn ? qsTr("on") : qsTr("off"), modelData.reason)
                                      : ""
                            }
                            Button {
                                visible: modelData.failed
                                flat: true
                                font.capitalization: Font.MixedCase
                                text: qsTr("Try Again")
                                objectName: "connect-bot-retry-" + modelData.profile
                                onClicked: page.c.retryBot(modelData.profile)
                            }
                        }
                        BusyIndicator {
                            visible: modelData.busy
                            running: visible
                            implicitWidth: 22
                            implicitHeight: 22
                        }
                        Label {
                            visible: !modelData.busy && page.c.allBots && modelData.on
                            text: "✓"
                            color: theme.accent
                            font.bold: true
                        }
                        Switch {
                            objectName: "connect-bot-switch-" + modelData.profile
                            visible: !modelData.busy && !(page.c.allBots && modelData.on)
                            checked: modelData.on
                            enabled: modelData.loaded && !modelData.busy && !modelData.failed
                            Accessible.name: qsTr("%1 can use your apps").arg(modelData.name)
                            onToggled: {
                                const want = checked
                                checked = Qt.binding(() => modelData.on)
                                page.c.setBot(modelData.profile, want)
                            }
                        }
                    }
                }
                Label {
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.bottomMargin: 16
                    wrapMode: Text.Wrap
                    color: theme.colors.muted
                    font.pixelSize: 12
                    text: qsTr("Turning a bot on adds Composio to it on your gateway. Turning it off takes Composio away again; your connected apps stay.")
                }
            }
        }

        // An app's page.
        ScrollView {
            id: appScroll
            objectName: "connect-app.page"
            visible: page.c.phase === "ready" && page.c.view === "app"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            ColumnLayout {
                width: Math.max(1, appScroll.availableWidth)
                spacing: 8

                NoticeBox {
                    visible: page.c.appError.length > 0
                    heading: page.c.appError.length > 0 ? qsTr("Couldn’t Load This App") : ""
                    body: page.c.appError
                    isError: true
                }

                ColumnLayout {
                    visible: page.c.appError.length === 0
                    Layout.fillWidth: true
                    spacing: 8

                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.topMargin: 10
                        Layout.leftMargin: 24
                        Layout.rightMargin: 24
                        spacing: 6
                        Item {
                            Layout.alignment: Qt.AlignHCenter
                            width: 88
                            height: 88
                            AppLogo {
                                anchors.fill: parent
                                side: 88
                                slug: page.c.app.slug || ""
                                name: page.c.app.name || ""
                                source: page.c.app.logoUrl || ""
                            }
                            Label {
                                visible: page.c.app.fine === true
                                anchors.right: parent.right
                                anchors.bottom: parent.bottom
                                text: "✓"
                                color: theme.colors.green
                                font.bold: true
                                font.pixelSize: 18
                            }
                            Label {
                                visible: page.c.app.needsSignIn === true
                                anchors.right: parent.right
                                anchors.bottom: parent.bottom
                                text: "!"
                                color: theme.colors.orange
                                font.bold: true
                                font.pixelSize: 18
                            }
                        }
                        Label {
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.Wrap
                            text: page.c.app.name || ""
                            font.pixelSize: 20
                            font.bold: true
                        }
                        Label {
                            objectName: "connect-app.connected"
                            visible: page.c.app.fine === true
                            Layout.alignment: Qt.AlignHCenter
                            text: qsTr("Connected")
                            color: theme.colors.green
                            font.bold: true
                        }
                        Label {
                            visible: page.c.app.fine === true
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.Wrap
                            color: theme.colors.muted
                            font.pixelSize: 12
                            text: page.c.allBots ? qsTr("All your bots can use it now.")
                                  : page.c.onBots.length === 0 ? qsTr("No bots use your apps yet.")
                                  : qsTr("%1 can use it now.").arg(page.onBotNames())
                        }
                        Label {
                            visible: page.c.app.needsSignIn === true
                            Layout.alignment: Qt.AlignHCenter
                            text: qsTr("Needs a new sign-in")
                            color: theme.colors.orange
                            font.bold: true
                        }
                        Label {
                            visible: page.c.app.needsSignIn === true
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.Wrap
                            color: theme.colors.muted
                            font.pixelSize: 12
                            text: (page.c.app.accountReason || "").length > 0 ? (page.c.app.accountReason || "")
                                  : qsTr("Your bots can’t use %1 until you sign in again.").arg(page.c.app.name || "")
                        }
                        Label {
                            visible: page.c.app.connected !== true && page.c.app.needsSignIn !== true
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.Wrap
                            color: theme.colors.muted
                            font.pixelSize: 12
                            text: page.c.app.description || ""
                        }
                    }

                    // Connect / sign in again.
                    ColumnLayout {
                        visible: page.c.app.fine !== true
                        Layout.fillWidth: true
                        Layout.leftMargin: 16
                        Layout.rightMargin: 16
                        spacing: 6
                        Label {
                            visible: page.c.app.noAuth === true
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            color: theme.colors.muted
                            text: qsTr("No sign-in needed. Bots that use your apps can use %1 already.").arg(page.c.app.name || "")
                        }
                        Button {
                            objectName: "connect-app.connect"
                            visible: page.c.app.noAuth !== true
                            Layout.fillWidth: true
                            highlighted: true
                            font.capitalization: Font.MixedCase
                            enabled: page.c.connectPhase === "idle" || page.c.connectPhase.length === 0
                            text: page.c.connectLabel.length > 0 ? page.c.connectLabel
                                  : (page.c.app.needsSignIn === true ? qsTr("Sign In to %1 Again").arg(page.c.app.name || "")
                                                                     : qsTr("Connect %1").arg(page.c.app.name || ""))
                            onClicked: page.c.connectApp()
                        }
                        Label {
                            objectName: "connect-app.outcome"
                            visible: page.c.connectAdding !== true && page.c.connectOutcomeKind === "failed"
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            color: theme.colors.red
                            text: page.c.connectOutcome
                        }
                        Label {
                            objectName: "connect-app.unfinished"
                            visible: page.c.connectAdding !== true && page.c.connectOutcomeKind === "unfinished"
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            text: qsTr("Sign-in not finished. Tap Connect to try again.")
                        }
                        ColumnLayout {
                            id: ownAppNotice
                            objectName: "connect-app.outcome"
                            visible: page.c.connectAdding !== true && page.c.connectOutcomeKind === "needsOwnApp"
                            Layout.fillWidth: true
                            spacing: 4
                            Label {
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                color: theme.colors.red
                                text: qsTr("Composio doesn’t provide a sign-in for %1. To connect it, add your own %1 developer app as an auth config in your Composio dashboard, then try again.").arg(page.c.app.name || "")
                            }
                            Button {
                                objectName: "connect-app.open-dashboard"
                                flat: true
                                font.capitalization: Font.MixedCase
                                text: qsTr("Open Composio Dashboard")
                                onClicked: page.c.openComposio()
                            }
                        }
                        Label {
                            visible: page.c.app.noAuth !== true && page.c.connectOutcomeKind.length === 0
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            color: theme.colors.muted
                            font.pixelSize: 11
                            text: qsTr("You sign in to %1 in a secure browser window. Composio keeps the sign-in; Lookout never sees your password.").arg(page.c.app.name || "")
                        }
                    }

                    // Try It.
                    Label {
                        visible: page.c.app.fine === true && page.c.onBots.length > 0
                        Layout.leftMargin: 16
                        Layout.topMargin: 6
                        text: qsTr("Try It")
                        color: theme.colors.muted
                        font.pixelSize: 12
                    }
                    Repeater {
                        model: page.c.app.fine === true && page.c.onBots.length > 0 ? page.c.tryItPrompts : []
                        delegate: ItemDelegate {
                            Layout.fillWidth: true
                            Layout.leftMargin: 8
                            Layout.rightMargin: 8
                            hoverEnabled: false
                            objectName: "connect-app.try-" + index
                            onClicked: page.c.tryIt(modelData)
                            contentItem: RowLayout {
                                spacing: 12
                                Label {
                                    Layout.fillWidth: true
                                    wrapMode: Text.Wrap
                                    text: "“" + modelData + "”"
                                }
                                Label {
                                    text: qsTr("Ask %1").arg(page.c.onBots.length > 0 ? page.c.onBots[0].name : "")
                                    color: theme.accent
                                    font.pixelSize: 12
                                }
                            }
                        }
                    }

                    // What Your Bots Can Do.
                    Label {
                        Layout.leftMargin: 16
                        Layout.topMargin: 6
                        text: qsTr("What Your Bots Can Do")
                        color: theme.colors.muted
                        font.pixelSize: 12
                    }
                    Label {
                        visible: !page.c.appToolsLoaded
                        Layout.leftMargin: 16
                        text: qsTr("Loading…")
                        color: theme.colors.muted
                    }
                    Label {
                        visible: page.c.appToolsLoaded && page.c.appTools.length === 0
                        Layout.leftMargin: 16
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: theme.colors.muted
                        text: qsTr("Composio lists no actions for this app yet")
                    }
                    Repeater {
                        model: page.c.appToolsLoaded ? page.c.appTools.slice(0, 3) : []
                        delegate: RowLayout {
                            Layout.fillWidth: true
                            Layout.leftMargin: 16
                            Layout.rightMargin: 16
                            spacing: 8
                            Label { text: "✓"; color: theme.colors.green }
                            Label { Layout.fillWidth: true; elide: Text.ElideRight; text: modelData.name }
                        }
                    }
                    ItemDelegate {
                        objectName: "connect-app.actions"
                        visible: page.c.appToolsLoaded && page.c.appTools.length > 3
                        Layout.fillWidth: true
                        Layout.leftMargin: 8
                        Layout.rightMargin: 8
                        hoverEnabled: false
                        onClicked: page.c.openActions()
                        contentItem: RowLayout {
                            spacing: 8
                            Label { Layout.fillWidth: true; text: qsTr("See All Actions") }
                            Label { text: String(page.c.appTools.length); color: theme.colors.muted }
                            Label { text: "›"; color: theme.colors.muted }
                        }
                    }

                    // Bots That Will Use It.
                    ColumnLayout {
                        visible: page.c.app.fine !== true
                        Layout.fillWidth: true
                        spacing: 4
                        Label {
                            Layout.leftMargin: 16
                            Layout.topMargin: 6
                            text: qsTr("Bots That Will Use It")
                            color: theme.colors.muted
                            font.pixelSize: 12
                        }
                        Label {
                            visible: !page.c.botsLoaded
                            Layout.leftMargin: 16
                            text: qsTr("Loading…")
                            color: theme.colors.muted
                        }
                        ItemDelegate {
                            visible: page.c.botsLoaded && page.c.onBots.length === 0
                            Layout.fillWidth: true
                            Layout.leftMargin: 8
                            Layout.rightMargin: 8
                            hoverEnabled: false
                            onClicked: page.c.openBots()
                            contentItem: ColumnLayout {
                                spacing: 2
                                Label { Layout.fillWidth: true; wrapMode: Text.Wrap; text: qsTr("No Bots Use Your Apps Yet"); font.bold: true }
                                Label { text: qsTr("Choose Bots"); color: theme.accent; font.pixelSize: 12 }
                            }
                        }
                        Repeater {
                            model: page.c.botsLoaded ? page.c.onBots : []
                            delegate: RowLayout {
                                Layout.fillWidth: true
                                Layout.leftMargin: 16
                                Layout.rightMargin: 16
                                spacing: 12
                                Image {
                                    width: 28
                                    height: 28
                                    sourceSize: Qt.size(56, 56)
                                    source: modelData.head + (theme.light ? "" : "&dark=1")
                                }
                                Label { Layout.fillWidth: true; elide: Text.ElideRight; text: modelData.name }
                            }
                        }
                        Label {
                            visible: page.c.onBots.length > 0
                            Layout.fillWidth: true
                            Layout.leftMargin: 16
                            Layout.rightMargin: 16
                            wrapMode: Text.Wrap
                            color: theme.colors.muted
                            font.pixelSize: 11
                            text: qsTr("These are the bots you turned on. Change them under Bots on the Connect Apps page.")
                        }
                    }

                    // Accounts.
                    ColumnLayout {
                        id: accountsSection
                        visible: page.c.app.connected === true
                        Layout.fillWidth: true
                        spacing: 4
                        property var accountList: page.c.appAccounts.length > 0 ? page.c.appAccounts
                                                  : (page.c.app.hasAccount ? [{
                                                        id: page.c.app.accountId,
                                                        number: 1,
                                                        title: page.c.app.needsSignIn ? qsTr("Needs a new sign-in") : qsTr("Account 1"),
                                                        emailLine: "",
                                                        needsSignIn: page.c.app.needsSignIn,
                                                        connectedDate: page.c.app.createdAt ? "" : ""
                                                    }] : [])
                        Label {
                            Layout.leftMargin: 16
                            Layout.topMargin: 6
                            text: accountsSection.accountList.length === 1 ? qsTr("Account") : qsTr("Accounts")
                            color: theme.colors.muted
                            font.pixelSize: 12
                        }
                        Repeater {
                            model: accountsSection.accountList
                            delegate: ItemDelegate {
                                Layout.fillWidth: true
                                Layout.leftMargin: 8
                                Layout.rightMargin: 8
                                hoverEnabled: false
                                objectName: "connect-app.account-" + modelData.number
                                onClicked: page.c.openAccount(modelData.id)
                                contentItem: RowLayout {
                                    spacing: 8
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 2
                                        Label {
                                            Layout.fillWidth: true
                                            elide: Text.ElideMiddle
                                            text: modelData.title
                                            font.bold: true
                                        }
                                        Label {
                                            visible: (modelData.emailLine || "").length > 0
                                            Layout.fillWidth: true
                                            elide: Text.ElideMiddle
                                            color: theme.colors.muted
                                            font.pixelSize: 12
                                            text: modelData.emailLine || ""
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            color: modelData.needsSignIn ? theme.colors.orange : theme.colors.muted
                                            font.pixelSize: 12
                                            text: modelData.needsSignIn ? qsTr("Needs a new sign-in")
                                                  : (modelData.connectedDate.length > 0 ? qsTr("Connected %1").arg(modelData.connectedDate) : qsTr("Connected"))
                                        }
                                    }
                                    Button {
                                        objectName: "connect-app.account-menu-" + modelData.number
                                        flat: true
                                        focusPolicy: Qt.NoFocus
                                        text: "⋯"
                                        Accessible.name: qsTr("%1 Options").arg(modelData.title)
                                        onClicked: {
                                            page.rowMenuAccountId = modelData.id
                                            page.rowMenuTitle = modelData.title
                                            accountRowMenu.popup(this, this.width - accountRowMenu.implicitWidth, this.height)
                                        }
                                    }
                                    Label { text: "›"; color: theme.colors.muted }
                                }
                            }
                        }
                        Button {
                            objectName: "connect-app.add-account"
                            visible: page.c.app.noAuth !== true
                            Layout.leftMargin: 16
                            flat: true
                            font.capitalization: Font.MixedCase
                            enabled: (page.c.connectPhase === "idle" || page.c.connectPhase.length === 0) && !page.c.accountBusy
                            text: page.c.connectAdding && page.c.connectLabel.length > 0 ? page.c.connectLabel : qsTr("Add Another Account")
                            onClicked: page.askAlias("add", null)
                        }
                        Label {
                            objectName: "connect-app.account-notice"
                            visible: page.c.accountNotice.length > 0
                            Layout.fillWidth: true
                            Layout.leftMargin: 16
                            Layout.rightMargin: 16
                            wrapMode: Text.Wrap
                            color: theme.colors.red
                            font.pixelSize: 11
                            text: page.c.accountNotice
                        }
                        Label {
                            objectName: "connect-app.add-outcome"
                            visible: page.c.accountNotice.length === 0 && page.c.connectAdding === true && page.c.connectOutcomeKind === "failed"
                            Layout.fillWidth: true
                            Layout.leftMargin: 16
                            Layout.rightMargin: 16
                            wrapMode: Text.Wrap
                            color: theme.colors.red
                            font.pixelSize: 11
                            text: page.c.connectOutcome
                        }
                        ColumnLayout {
                            visible: page.c.accountNotice.length === 0 && page.c.connectAdding === true && page.c.connectOutcomeKind === "needsOwnApp"
                            Layout.fillWidth: true
                            spacing: 2
                            Label {
                                Layout.fillWidth: true
                                Layout.leftMargin: 16
                                Layout.rightMargin: 16
                                wrapMode: Text.Wrap
                                color: theme.colors.red
                                font.pixelSize: 11
                                text: qsTr("Composio doesn’t provide a sign-in for %1. To connect it, add your own %1 developer app as an auth config in your Composio dashboard, then try again.").arg(page.c.app.name || "")
                            }
                            Button {
                                Layout.leftMargin: 16
                                flat: true
                                font.capitalization: Font.MixedCase
                                text: qsTr("Open Composio Dashboard")
                                onClicked: page.c.openComposio()
                            }
                        }
                        Label {
                            visible: page.c.accountNotice.length === 0 && page.c.connectAdding === true && page.c.connectOutcomeKind === "unfinished"
                            Layout.fillWidth: true
                            Layout.leftMargin: 16
                            Layout.rightMargin: 16
                            color: theme.colors.muted
                            font.pixelSize: 11
                            text: qsTr("Sign-in not finished. Tap Add Another Account to try again.")
                        }
                        Label {
                            visible: page.c.accountNotice.length === 0
                                && !(page.c.connectAdding === true && page.c.connectOutcomeKind.length > 0)
                            Layout.fillWidth: true
                            Layout.leftMargin: 16
                            Layout.rightMargin: 16
                            Layout.bottomMargin: 8
                            wrapMode: Text.Wrap
                            color: theme.colors.muted
                            font.pixelSize: 11
                            text: accountsSection.accountList.length > 1 ? qsTr("Your bots pick an account by its name.")
                                  : (page.c.app.noAuth !== true ? qsTr("Add a second %1 account, like a work one, under its own name.").arg(page.c.app.name || "") : "")
                        }
                        ItemDelegate {
                            objectName: "connect-app.disconnect"
                            visible: accountsSection.accountList.length === 1
                            Layout.fillWidth: true
                            Layout.leftMargin: 8
                            Layout.rightMargin: 8
                            hoverEnabled: false
                            enabled: !page.c.disconnecting
                            onClicked: if (accountsSection.accountList.length === 1)
                                page.askDisconnect(accountsSection.accountList[0], false)
                            contentItem: ColumnLayout {
                                spacing: 2
                                Label {
                                    text: page.c.disconnecting ? qsTr("Disconnecting…")
                                                               : qsTr("Disconnect %1").arg(page.c.app.name || "")
                                    color: theme.colors.red
                                    font.bold: true
                                }
                                Label {
                                    Layout.fillWidth: true
                                    wrapMode: Text.Wrap
                                    color: theme.colors.muted
                                    font.pixelSize: 11
                                    text: page.c.accountNotice.length > 0 ? page.c.accountNotice
                                          : qsTr("Your bots lose access to this account. You can connect it again anytime.")
                                }
                            }
                        }
                        Label {
                            visible: accountsSection.accountList.length !== 1 && page.c.accountNotice.length === 0
                            Layout.fillWidth: true
                            Layout.leftMargin: 16
                            Layout.rightMargin: 16
                            Layout.bottomMargin: 8
                            color: theme.colors.muted
                            font.pixelSize: 11
                            text: ""
                        }
                    }
                }
            }
        }

        // Category.
        ScrollView {
            id: categoryScroll
            objectName: "connect-category-page"
            visible: page.c.phase === "ready" && page.c.view === "category"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            ColumnLayout {
                width: Math.max(1, categoryScroll.availableWidth)
                spacing: 8
                TextField {
                    objectName: "categorySearch"
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.topMargin: 4
                    selectByMouse: true
                    placeholderText: qsTr("Search %1").arg(page.c.categoryTitle)
                    text: page.c.categoryFilter
                    onTextEdited: page.c.categoryFilter = text
                }
                NoticeBox {
                    visible: page.c.categoryError.length > 0
                    heading: page.c.categoryError.length > 0 ? qsTr("Couldn’t Load Apps") : ""
                    body: page.c.categoryError
                    isError: true
                }
                Button {
                    visible: page.c.categoryError.length > 0
                    Layout.leftMargin: 16
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Try Again")
                    onClicked: page.c.retryCategory()
                }
                Label {
                    visible: !page.c.categoryLoaded && page.c.categoryError.length === 0
                    Layout.leftMargin: 16
                    text: qsTr("Loading…")
                    color: theme.colors.muted
                }
                Label {
                    visible: page.c.categoryLoaded && page.c.categoryError.length === 0 && page.c.categoryApps.length === 0
                    Layout.leftMargin: 16
                    Layout.topMargin: 12
                    color: theme.colors.muted
                    text: page.c.categoryFilter.trim().length === 0 ? qsTr("No Apps")
                          : qsTr("No Results for “%1”").arg(page.c.categoryFilter.trim())
                }
                Repeater {
                    model: page.c.categoryLoaded && page.c.categoryError.length === 0 ? page.c.categoryApps : []
                    delegate: ItemDelegate {
                        Layout.fillWidth: true
                        Layout.leftMargin: 8
                        Layout.rightMargin: 8
                        hoverEnabled: false
                        objectName: "connect-app-row-" + modelData.slug
                        onClicked: page.c.openApp(modelData.slug)
                        contentItem: RowLayout {
                            spacing: 12
                            AppLogo {
                                side: 34
                                slug: modelData.slug
                                name: modelData.name
                                source: modelData.logoUrl
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2
                                Label { Layout.fillWidth: true; elide: Text.ElideRight; text: modelData.name; font.bold: true }
                                Label {
                                    Layout.fillWidth: true
                                    elide: Text.ElideRight
                                    font.pixelSize: 12
                                    color: modelData.needsSignIn ? theme.colors.orange : theme.colors.muted
                                    text: modelData.needsSignIn ? qsTr("Needs a new sign-in")
                                          : (modelData.description.length > 0 ? modelData.description : "")
                                }
                            }
                            Label {
                                visible: modelData.connected && !modelData.needsSignIn
                                text: qsTr("Connected")
                                color: theme.colors.muted
                                font.pixelSize: 12
                            }
                            Label { text: "›"; color: theme.colors.muted }
                        }
                    }
                }
                Label {
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.bottomMargin: 16
                    wrapMode: Text.Wrap
                    color: theme.colors.muted
                    font.pixelSize: 11
                    text: qsTr("Tap an app to see what your bots can do with it, then connect it.")
                }
            }
        }

        // All Apps.
        ScrollView {
            id: allScroll
            objectName: "connect-apps.all-list"
            visible: page.c.phase === "ready" && page.c.view === "all"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            ColumnLayout {
                width: Math.max(1, allScroll.availableWidth)
                spacing: 8
                TextField {
                    objectName: "allAppsSearch"
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.topMargin: 4
                    selectByMouse: true
                    placeholderText: qsTr("Search apps")
                    text: page.c.allQuery
                    onTextEdited: page.c.allQuery = text
                }
                NoticeBox {
                    visible: page.c.allAppsError.length > 0
                    heading: page.c.allAppsError.length > 0 ? qsTr("Couldn’t Load Apps") : ""
                    body: page.c.allAppsError
                    isError: true
                }
                Button {
                    visible: page.c.allAppsError.length > 0
                    Layout.leftMargin: 16
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Try Again")
                    onClicked: page.c.retryAllApps()
                }
                Label {
                    visible: !page.c.allAppsLoaded && page.c.allAppsError.length === 0
                    Layout.leftMargin: 16
                    text: qsTr("Loading…")
                    color: theme.colors.muted
                }
                Label {
                    visible: page.c.allAppsLoaded && page.c.allAppsError.length === 0 && page.c.allApps.length === 0
                    Layout.leftMargin: 16
                    Layout.topMargin: 12
                    color: theme.colors.muted
                    text: page.c.allQuery.trim().length === 0 ? qsTr("No Apps")
                          : qsTr("No Results for “%1”").arg(page.c.allQuery.trim())
                }
                Repeater {
                    model: page.c.allAppsLoaded ? page.c.allApps : []
                    delegate: ItemDelegate {
                        Layout.fillWidth: true
                        Layout.leftMargin: 8
                        Layout.rightMargin: 8
                        hoverEnabled: false
                        objectName: "connect-app-row-" + modelData.slug
                        onClicked: page.c.openApp(modelData.slug)
                        contentItem: RowLayout {
                            spacing: 12
                            AppLogo {
                                side: 34
                                slug: modelData.slug
                                name: modelData.name
                                source: modelData.logoUrl
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2
                                Label { Layout.fillWidth: true; elide: Text.ElideRight; text: modelData.name; font.bold: true }
                                Label {
                                    Layout.fillWidth: true
                                    elide: Text.ElideRight
                                    font.pixelSize: 12
                                    color: modelData.needsSignIn ? theme.colors.orange : theme.colors.muted
                                    text: modelData.needsSignIn ? qsTr("Needs a new sign-in")
                                          : (modelData.description.length > 0 ? modelData.description : "")
                                }
                            }
                            Label {
                                visible: modelData.connected && !modelData.needsSignIn
                                text: qsTr("Connected")
                                color: theme.colors.muted
                                font.pixelSize: 12
                            }
                            Label { text: "›"; color: theme.colors.muted }
                        }
                    }
                }
                RowLayout {
                    visible: page.c.allAppsLoadingMore
                    Layout.leftMargin: 16
                    Layout.bottomMargin: 12
                    spacing: 10
                    BusyIndicator { running: visible; implicitWidth: 20; implicitHeight: 20 }
                    Label { text: qsTr("Loading More"); color: theme.colors.muted }
                }
                Button {
                    objectName: "connect-apps.show-more"
                    visible: !page.c.allAppsLoadingMore && page.c.allAppsHasMore
                    Layout.leftMargin: 16
                    Layout.bottomMargin: 12
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Show More")
                    onClicked: page.c.showMoreApps()
                }
            }
        }

        // An app's actions.
        ScrollView {
            id: actionsScroll
            objectName: "connect-app.actions-list"
            visible: page.c.phase === "ready" && page.c.view === "actions"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            ColumnLayout {
                width: Math.max(1, actionsScroll.availableWidth)
                spacing: 8
                TextField {
                    objectName: "actionsSearch"
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.topMargin: 4
                    selectByMouse: true
                    placeholderText: qsTr("Search Actions")
                    text: page.c.actionFilter
                    onTextEdited: page.c.actionFilter = text
                }
                Label {
                    visible: page.c.actionRows.length === 0 && page.c.actionFilter.trim().length > 0
                    Layout.leftMargin: 16
                    Layout.topMargin: 8
                    color: theme.colors.muted
                    text: qsTr("No Results for “%1”").arg(page.c.actionFilter.trim())
                }
                Repeater {
                    model: page.c.actionRows
                    delegate: ColumnLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: 16
                        Layout.rightMargin: 16
                        Layout.topMargin: 6
                        spacing: 2
                        Label { Layout.fillWidth: true; text: modelData.name; font.bold: true }
                        Label {
                            visible: modelData.description.length > 0
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            color: theme.colors.muted
                            font.pixelSize: 12
                            text: modelData.description
                        }
                    }
                }
            }
        }

        // One account's page.
        ScrollView {
            id: accountScroll
            objectName: "connect-account.page"
            visible: page.c.phase === "ready" && page.c.view === "account"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            ColumnLayout {
                width: Math.max(1, accountScroll.availableWidth)
                spacing: 8
                Label {
                    visible: page.c.currentAccount.gone === true
                    Layout.leftMargin: 16
                    Layout.topMargin: 16
                    color: theme.colors.muted
                    text: qsTr("This account is no longer connected.")
                }
                ColumnLayout {
                    visible: page.c.currentAccount.gone !== true
                    Layout.fillWidth: true
                    spacing: 8
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.topMargin: 12
                        Layout.leftMargin: 24
                        Layout.rightMargin: 24
                        spacing: 6
                        AppLogo {
                            Layout.alignment: Qt.AlignHCenter
                            side: 64
                            slug: page.c.app.slug || ""
                            name: page.c.app.name || ""
                            source: page.c.currentAccount.logoUrl || page.c.app.logoUrl || ""
                        }
                        Label {
                            objectName: "connect-account.title"
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.Wrap
                            text: page.c.currentAccount.title || ""
                            font.pixelSize: 18
                            font.bold: true
                        }
                        Label {
                            visible: page.c.currentAccount.needsSignIn === true
                            Layout.alignment: Qt.AlignHCenter
                            text: qsTr("Needs a new sign-in")
                            color: theme.colors.orange
                            font.bold: true
                        }
                        Label {
                            visible: page.c.currentAccount.needsSignIn === true && (page.c.currentAccount.reason || "").length > 0
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.Wrap
                            color: theme.colors.muted
                            font.pixelSize: 12
                            text: page.c.currentAccount.reason || ""
                        }
                        Label {
                            visible: page.c.currentAccount.needsSignIn !== true
                            Layout.alignment: Qt.AlignHCenter
                            text: page.c.currentAccount.statusLabel || ""
                            color: page.c.currentAccount.active === true ? theme.colors.green : theme.colors.muted
                            font.bold: page.c.currentAccount.active === true
                        }
                    }
                    ColumnLayout {
                        visible: page.c.currentAccount.needsSignIn === true && page.c.app.noAuth !== true
                        Layout.fillWidth: true
                        Layout.leftMargin: 16
                        Layout.rightMargin: 16
                        spacing: 4
                        Button {
                            objectName: "connect-account.sign-in"
                            Layout.fillWidth: true
                            highlighted: true
                            font.capitalization: Font.MixedCase
                            enabled: (page.c.connectPhase === "idle" || page.c.connectPhase.length === 0) && !page.c.accountBusy
                            text: page.c.connectLabel.length > 0 ? page.c.connectLabel : qsTr("Sign In Again")
                            onClicked: page.c.connectApp()
                        }
                        Label {
                            visible: page.c.connectOutcomeKind === "failed"
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            color: theme.colors.red
                            font.pixelSize: 11
                            text: page.c.connectOutcome
                        }
                        Label {
                            visible: page.c.connectOutcomeKind === "needsOwnApp"
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            color: theme.colors.red
                            font.pixelSize: 11
                            text: qsTr("Composio doesn’t provide a sign-in for %1. To connect it, add your own %1 developer app as an auth config in your Composio dashboard, then try again.").arg(page.c.app.name || "")
                        }
                        Label {
                            visible: page.c.connectOutcomeKind.length === 0
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            color: theme.colors.muted
                            font.pixelSize: 11
                            text: qsTr("You sign in to %1 again in a secure browser window.").arg(page.c.app.name || "")
                        }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: 16
                        Layout.rightMargin: 16
                        spacing: 4
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2
                                Label { text: qsTr("Name"); color: theme.colors.muted; font.pixelSize: 11 }
                                Label {
                                    Layout.fillWidth: true
                                    wrapMode: Text.Wrap
                                    color: (page.c.currentAccount.alias || "").length === 0 ? theme.colors.muted : theme.foreground
                                    text: (page.c.currentAccount.alias || "").length > 0 ? page.c.currentAccount.shownAlias : qsTr("Not Named")
                                }
                            }
                            BusyIndicator {
                                visible: page.c.accountBusy && page.c.busyAccountId === page.c.currentAccount.id
                                running: visible
                                implicitWidth: 20
                                implicitHeight: 20
                            }
                            Button {
                                objectName: "connect-account.rename"
                                visible: !(page.c.accountBusy && page.c.busyAccountId === page.c.currentAccount.id)
                                flat: true
                                font.capitalization: Font.MixedCase
                                text: (page.c.currentAccount.alias || "").length === 0 ? qsTr("Name This Account…") : qsTr("Rename…")
                                onClicked: page.askAlias("rename", page.c.currentAccount)
                            }
                        }
                        ColumnLayout {
                            visible: (page.c.currentAccount.email || "").length > 0
                            spacing: 2
                            Label { text: qsTr("Email"); color: theme.colors.muted; font.pixelSize: 11 }
                            Label {
                                objectName: "connect-account.email"
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                text: page.c.currentAccount.email || ""
                            }
                        }
                        ColumnLayout {
                            visible: (page.c.currentAccount.nameInApp || "").length > 0
                            spacing: 2
                            Label { text: qsTr("Name in %1").arg(page.c.app.name || ""); color: theme.colors.muted; font.pixelSize: 11 }
                            Label {
                                objectName: "connect-account.person"
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                text: page.c.currentAccount.nameInApp || ""
                            }
                        }
                        ColumnLayout {
                            visible: (page.c.currentAccount.connectedDate || "").length > 0
                            spacing: 2
                            Label { text: qsTr("Connected"); color: theme.colors.muted; font.pixelSize: 11 }
                            Label {
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                text: page.c.currentAccount.connectedDate || ""
                            }
                        }
                        Label {
                            objectName: "connect-account.notice"
                            visible: page.c.accountNotice.length > 0
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            color: theme.colors.red
                            font.pixelSize: 11
                            text: page.c.accountNotice
                        }
                        Label {
                            visible: page.c.accountNotice.length === 0
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            color: theme.colors.muted
                            font.pixelSize: 11
                            text: qsTr("Your bots pick an account by its name.")
                        }
                        Label {
                            objectName: "connect-account.code"
                            visible: (page.c.currentAccount.wordId || "").length > 0
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            color: theme.colors.muted
                            font.pixelSize: 10
                            text: qsTr("Composio code: %1").arg(page.c.currentAccount.wordId || "")
                        }
                        ItemDelegate {
                            objectName: "connect-account.disconnect"
                            Layout.fillWidth: true
                            Layout.leftMargin: -8
                            Layout.rightMargin: -8
                            hoverEnabled: false
                            enabled: !page.c.disconnecting && !page.c.accountBusy
                            onClicked: page.askDisconnect(page.c.currentAccount, page.c.appAccounts.length > 1)
                            contentItem: ColumnLayout {
                                spacing: 2
                                Label {
                                    text: page.c.disconnecting ? qsTr("Disconnecting…") : qsTr("Disconnect This Account")
                                    color: theme.colors.red
                                    font.bold: true
                                }
                                Label {
                                    Layout.fillWidth: true
                                    wrapMode: Text.Wrap
                                    color: theme.colors.muted
                                    font.pixelSize: 11
                                    text: qsTr("Your bots lose access to this %1 account. You can connect it again anytime.").arg(page.c.app.name || "")
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    Menu {
        id: accountMenu
        objectName: "connectAppAccountMenu"
        MenuItem {
            text: page.c.keyHint.length > 0 ? qsTr("Composio Key · •••• %1").arg(page.c.keyHint)
                                            : qsTr("Composio Key Saved")
            enabled: false
        }
        MenuItem {
            objectName: "connectAppsOpenComposio"
            text: qsTr("Open Composio")
            onTriggered: page.c.openComposio()
        }
        MenuSeparator {}
        MenuItem {
            objectName: "connectAppsRemove"
            text: qsTr("Remove Composio")
            onTriggered: removeDialog.open()
        }
    }

    Menu {
        id: accountRowMenu
        objectName: "connectAppAccountRowMenu"
        MenuItem {
            text: page.c.appAccounts.length > 0 && page.rowMenuTitle.length > 0
                  ? qsTr("Rename…") : qsTr("Name This Account…")
            onTriggered: {
                var list = page.c.appAccounts
                for (var i = 0; i < list.length; ++i)
                    if (list[i].id === page.rowMenuAccountId)
                        page.askAlias("rename", list[i])
            }
        }
        MenuItem {
            visible: page.c.appAccounts.length > 1
            text: qsTr("Disconnect")
            onTriggered: {
                var list = page.c.appAccounts
                for (var i = 0; i < list.length; ++i)
                    if (list[i].id === page.rowMenuAccountId)
                        page.askDisconnect(list[i], true)
            }
        }
    }

    Dialog {
        id: aliasDialog
        objectName: "connectAliasDialog"
        property string body: ""
        property string actionWord: qsTr("Save")
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 420
        modal: true
        title: qsTr("Name This Account")
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 10
            Label {
                Layout.preferredWidth: 360
                wrapMode: Text.Wrap
                color: theme.colors.muted
                text: aliasDialog.body
            }
            TextField {
                id: aliasField
                objectName: "connect-app.alias"
                Layout.fillWidth: true
                selectByMouse: true
                placeholderText: qsTr("work")
                onAccepted: aliasDialog.accept()
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button {
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Cancel")
                    onClicked: aliasDialog.reject()
                }
                Button {
                    objectName: "connect-app.aliasSave"
                    font.capitalization: Font.MixedCase
                    text: aliasDialog.actionWord
                    enabled: aliasField.text.trim().length > 0
                    onClicked: aliasDialog.accept()
                }
            }
        }
        onAccepted: {
            if (page.aliasMode === "add")
                page.c.addAnotherAccount(aliasField.text)
            else
                page.c.renameAccount(page.aliasAccountId, aliasField.text)
        }
    }

    Dialog {
        id: disconnectDialog
        objectName: "connectDisconnectDialog"
        property string body: ""
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 420
        modal: true
        title: qsTr("Disconnect?")
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 12
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: disconnectDialog.body
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button {
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Cancel")
                    onClicked: disconnectDialog.reject()
                }
                Button {
                    objectName: "connectDisconnectConfirm"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Disconnect")
                    palette.buttonText: theme.colors.red
                    onClicked: disconnectDialog.accept()
                }
            }
        }
        onAccepted: page.c.disconnectAccount(page.disconnectTargetId)
    }

    Dialog {
        id: removeDialog
        objectName: "removeComposioDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 440
        modal: true
        title: qsTr("Remove Composio?")
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 12
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("Your bots lose these apps, and this computer forgets the key. Connected accounts stay in your Composio project.")
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button {
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Cancel")
                    onClicked: removeDialog.reject()
                }
                Button {
                    objectName: "removeComposioConfirm"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Remove")
                    palette.buttonText: theme.colors.red
                    onClicked: removeDialog.accept()
                }
            }
        }
        onAccepted: page.c.removeComposio()
    }
}
