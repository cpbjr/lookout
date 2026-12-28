// Lookout: HQ for Hermes agents, as a native Omarchy app.
// Copyright (C) 2026 The Lookout authors. Licensed under the GNU GPL v3 or later; see LICENSE.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The Capabilities page (HQ's spec 3x-capabilities): one bot's skills, tools, connectors and plugins, each with a
// switch. A switch shows its new state at once; if the gateway refuses, it goes back and a notice says why.
Item {
    id: page
    objectName: "capabilitiesView"
    readonly property var caps: backend.capabilities
    readonly property bool hasOfficialSection: page.caps.tab === "skills"
        && (page.caps.availableSkills.count > 0 || page.caps.installing || page.caps.installNoticeTitle.length > 0)
    property var pluginSettingsDraft: ({})
    property int pluginSettingsVersion: -1
    property string pluginSettingsError: ""

    function setPluginSetting(key, value) {
        var draft = Object.assign({}, pluginSettingsDraft)
        draft[key] = value
        pluginSettingsDraft = draft
        pluginSettingsError = ""
    }
    function reseedPluginSettings() {
        var draft = {}
        var fields = page.caps.pluginSettings
        for (var i = 0; i < fields.length; ++i)
            draft[fields[i].key] = fields[i].initial
        pluginSettingsDraft = draft
        pluginSettingsVersion = page.caps.pluginSettingsVersion
        pluginSettingsError = ""
    }
    function pluginSettingsDirty() {
        var fields = page.caps.pluginSettings
        for (var i = 0; i < fields.length; ++i) {
            var field = fields[i]
            var raw = pluginSettingsDraft[field.key]
            if (raw === undefined)
                raw = ""
            if (field.type === "secret") {
                if (raw.length > 0)
                    return true
            } else if (raw !== field.initial) {
                return true
            }
        }
        return false
    }
    function savePluginSettings() {
        pluginSettingsError = page.caps.savePluginSettings(pluginSettingsDraft)
    }

    ListModel { id: connectorAddHeaderModel }
    ListModel { id: connectorAddArgModel }
    ListModel { id: connectorAddEnvModel }

    function clearConnectorAddRows() {
        connectorAddHeaderModel.clear()
        connectorAddArgModel.clear()
        connectorAddEnvModel.clear()
    }
    function syncConnectorAddHeaders() {
        var rows = []
        for (var i = 0; i < connectorAddHeaderModel.count; ++i) {
            var r = connectorAddHeaderModel.get(i)
            rows.push({ "key": r.fieldKey, "value": r.fieldValue })
        }
        page.caps.setConnectorAddHeaders(rows)
    }
    function syncConnectorAddArgs() {
        var rows = []
        for (var i = 0; i < connectorAddArgModel.count; ++i)
            rows.push(connectorAddArgModel.get(i).fieldValue)
        page.caps.setConnectorAddArgs(rows)
    }
    function syncConnectorAddEnv() {
        var rows = []
        for (var i = 0; i < connectorAddEnvModel.count; ++i) {
            var r = connectorAddEnvModel.get(i)
            rows.push({ "key": r.fieldKey, "value": r.fieldValue })
        }
        page.caps.setConnectorAddEnv(rows)
    }
    function requestCloseConnectorAdd() {
        if (page.caps.connectorAddDirty)
            connectorAddDiscardDialog.open()
        else
            page.caps.closeConnectorAdd()
    }

    Connections {
        target: page.caps
        function onChanged() {
            if (page.caps.pluginSettingsVersion !== page.pluginSettingsVersion)
                page.reseedPluginSettings()
        }
    }

    ColumnLayout {
        id: mainColumn
        visible: !page.caps.skillOpen && !page.caps.pluginOpen && !page.caps.pluginInstallOpen && !page.caps.connectorOpen
            && !page.caps.connectorAddOpen && !page.caps.connectorAdvancedOpen && !page.caps.connectorLogsOpen
        anchors.fill: parent
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 8
            Label {
                text: qsTr("Bot")
                color: theme.colors.muted
            }
            ComboBox {
                id: botPicker
                objectName: "capabilitiesBot"
                Layout.preferredWidth: 200
                model: backend.bots
                textRole: "name"
                valueRole: "profile"
                Component.onCompleted: currentIndex = indexOfValue(page.caps.bot)
                Connections {
                    target: page.caps
                    function onChanged() {
                        const at = botPicker.indexOfValue(page.caps.bot)
                        if (at >= 0 && at !== botPicker.currentIndex)
                            botPicker.currentIndex = at
                    }
                }
                onActivated: page.caps.pickBot(currentValue)
            }
            TextField {
                objectName: "capabilitiesSearch"
                Layout.fillWidth: true
                Layout.leftMargin: 8
                placeholderText: page.caps.tab === "skills" ? qsTr("Search Skills")
                               : page.caps.tab === "tools" ? qsTr("Search Tools")
                               : page.caps.tab === "connectors" ? qsTr("Search Connectors") : qsTr("Search Plugins")
                selectByMouse: true
                text: page.caps.search
                onTextEdited: page.caps.search = text
            }
            Button {
                objectName: "capabilitiesRefresh"
                flat: true
                focusPolicy: Qt.NoFocus
                text: "⟳"
                enabled: backend.status === "connected" && !page.caps.loading
                Accessible.name: qsTr("Refresh")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Refresh")
                onClicked: page.caps.refresh()
            }
        }

        // Skills · Tools · Connectors · Plugins.
        Row {
            objectName: "capabilitiesTabs"
            Layout.leftMargin: 16
            spacing: 8
            Repeater {
                model: [
                    { key: "skills", label: qsTr("Skills") },
                    { key: "tools", label: qsTr("Tools") },
                    { key: "connectors", label: qsTr("Connectors") },
                    { key: "plugins", label: qsTr("Plugins") }
                ]
                delegate: AbstractButton {
                    id: tabButton
                    required property var modelData
                    readonly property bool selected: page.caps.tab === modelData.key
                    objectName: "capabilitiesTab-" + modelData.key
                    height: 32
                    leftPadding: 14
                    rightPadding: 14
                    Accessible.name: modelData.label
                    onClicked: page.caps.pickTab(modelData.key)
                    background: Rectangle {
                        radius: height / 2
                        color: tabButton.selected ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.16) : theme.colors.selection
                    }
                    contentItem: Label {
                        text: tabButton.modelData.label
                        color: tabButton.selected ? theme.accent : theme.foreground
                        font.bold: tabButton.selected
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }

        // The result of the last Install from Git on the Plugins tab, until refreshed or dismissed.
        Rectangle {
            objectName: "pluginNotice"
            visible: page.caps.tab === "plugins" && page.caps.pluginNoticeTitle.length > 0
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.topMargin: 4
            color: theme.colors.selection
            radius: theme.radius
            implicitHeight: pluginNoticeColumn.implicitHeight + 16
            ColumnLayout {
                id: pluginNoticeColumn
                anchors.fill: parent
                anchors.margins: 8
                spacing: 4
                RowLayout {
                    spacing: 8
                    Label {
                        objectName: "pluginNoticeTitle"
                        Layout.fillWidth: true
                        text: page.caps.pluginNoticeTitle
                        font.bold: true
                        elide: Text.ElideRight
                    }
                    Button {
                        objectName: "pluginNoticeDismiss"
                        flat: true
                        text: "×"
                        Accessible.name: qsTr("Dismiss")
                        onClicked: page.caps.dismissPluginNotice()
                    }
                }
                Label {
                    objectName: "pluginNoticeText"
                    Layout.fillWidth: true
                    visible: text.length > 0
                    wrapMode: Text.Wrap
                    color: theme.colors.muted
                    text: page.caps.pluginNoticeText
                }
                Button {
                    objectName: "pluginNoticeSetup"
                    visible: page.caps.pluginNoticeSetupKey.length > 0
                    font.capitalization: Font.MixedCase
                    text: qsTr("Set It Up")
                    onClicked: {
                        const setupKey = page.caps.pluginNoticeSetupKey
                        page.caps.dismissPluginNotice()
                        page.caps.openPlugin(setupKey)
                    }
                }
            }
        }
        // A connector was just saved: the list keeps a short notice until dismissed or refreshed.
        Rectangle {
            objectName: "connectorNotice"
            visible: page.caps.tab === "connectors" && page.caps.connectorNoticeText.length > 0
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.topMargin: 4
            color: theme.colors.selection
            radius: theme.radius
            implicitHeight: connectorNoticeRow.implicitHeight + 12
            RowLayout {
                id: connectorNoticeRow
                anchors.fill: parent
                anchors.margins: 8
                spacing: 8
                Label {
                    objectName: "connectorNoticeText"
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: page.caps.connectorNoticeText
                }
                Button {
                    objectName: "connectorNoticeDismiss"
                    flat: true
                    text: "×"
                    Accessible.name: qsTr("Dismiss")
                    onClicked: page.caps.dismissConnectorNotice()
                }
            }
        }
        BusyIndicator {
            objectName: "capabilitiesLoading"
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: 40
            visible: page.caps.loading && list.count === 0
            running: visible
        }
        ColumnLayout {
            objectName: "capabilitiesError"
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: 40
            visible: !page.caps.loading && list.count === 0 && page.caps.error.length > 0
            Label {
                Layout.alignment: Qt.AlignHCenter
                font.bold: true
                text: page.caps.tab === "skills" ? qsTr("Skills failed to load")
                    : page.caps.tab === "tools" ? qsTr("Tools failed to load")
                    : page.caps.tab === "connectors" ? qsTr("Connectors failed to load") : qsTr("Plugins failed to load")
            }
            Label {
                Layout.alignment: Qt.AlignHCenter
                Layout.maximumWidth: 460
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                color: theme.colors.muted
                text: page.caps.error
            }
            Button {
                objectName: "capabilitiesTryAgain"
                Layout.alignment: Qt.AlignHCenter
                font.capitalization: Font.MixedCase
                text: qsTr("Try Again")
                onClicked: page.caps.refresh()
            }
        }
        Label {
            objectName: "capabilitiesEmpty"
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: 40
            visible: !page.caps.loading && list.count === 0 && page.caps.error.length === 0 && !page.hasOfficialSection
            color: theme.colors.muted
            text: page.caps.emptyText
        }
        Label {
            objectName: "connectorEmptyFooter"
            Layout.alignment: Qt.AlignHCenter
            visible: !page.caps.loading && list.count === 0 && page.caps.error.length === 0
                && !page.hasOfficialSection && page.caps.tab === "connectors"
            color: theme.colors.muted
            font.pixelSize: 12
            text: page.caps.footer
        }

        ListView {
            id: list
            objectName: "capabilitiesList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: count > 0 || page.hasOfficialSection
            clip: true
            model: page.caps.items
            ScrollBar.vertical: ScrollBar {}
            header: Label {
                objectName: "installedSkillsHeading"
                visible: page.caps.tab === "skills" && list.count > 0
                width: list.width
                leftPadding: 16
                topPadding: 8
                text: qsTr("Installed")
                color: theme.colors.muted
                font.pixelSize: 12
            }
            footer: ColumnLayout {
                width: list.width
                spacing: 0

                // An official skill just installed: green check, the words, taken away after a moment or on press.
                ItemDelegate {
                    objectName: "skillInstallNotice"
                    visible: page.caps.tab === "skills" && page.caps.installNoticeTitle.length > 0
                    Layout.fillWidth: true
                    topPadding: 10
                    bottomPadding: 10
                    hoverEnabled: false
                    onClicked: page.caps.dismissInstallNotice()
                    contentItem: RowLayout {
                        spacing: 10
                        Label {
                            text: "✓"
                            color: theme.colors.green
                            font.bold: true
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Label {
                                Layout.fillWidth: true
                                text: page.caps.installNoticeTitle
                                font.bold: true
                                elide: Text.ElideRight
                            }
                            Label {
                                Layout.fillWidth: true
                                text: page.caps.installNoticeText
                                color: theme.colors.muted
                                wrapMode: Text.Wrap
                            }
                        }
                    }
                }

                Label {
                    objectName: "officialSkillsHeading"
                    visible: page.caps.tab === "skills" && (page.caps.availableSkills.count > 0 || page.caps.installing)
                    Layout.leftMargin: 16
                    Layout.topMargin: 12
                    text: qsTr("Available from Hermes")
                    color: theme.colors.muted
                    font.pixelSize: 12
                }

                // The install under way, first under Available from Hermes.
                RowLayout {
                    objectName: "skillInstallProgress"
                    visible: page.caps.tab === "skills" && page.caps.installing
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.topMargin: 10
                    Layout.bottomMargin: 10
                    spacing: 12
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        Label {
                            Layout.fillWidth: true
                            text: qsTr("Installing %1…").arg(page.caps.installingSkill)
                            font.bold: true
                            elide: Text.ElideRight
                        }
                        Label {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            color: theme.colors.muted
                            text: qsTr("For %1. This can take a minute.").arg(page.caps.botName)
                        }
                    }
                    BusyIndicator { running: visible }
                }

                Repeater {
                    model: page.caps.availableSkills
                    delegate: ItemDelegate {
                        id: officialRow
                        required property int index
                        required property string key
                        required property string title
                        required property string description
                        required property string meta
                        objectName: "officialSkillRow-" + index
                        Layout.fillWidth: true
                        topPadding: 10
                        bottomPadding: 10
                        hoverEnabled: false
                        contentItem: RowLayout {
                            spacing: 16
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2
                                Label {
                                    Layout.fillWidth: true
                                    text: officialRow.title
                                    font.bold: true
                                    elide: Text.ElideRight
                                }
                                Label {
                                    Layout.fillWidth: true
                                    visible: officialRow.description.length > 0
                                    text: officialRow.description
                                    color: theme.colors.muted
                                    wrapMode: Text.Wrap
                                    maximumLineCount: 2
                                    elide: Text.ElideRight
                                }
                                Label {
                                    visible: officialRow.meta.length > 0
                                    text: officialRow.meta
                                    color: theme.colors.muted
                                    font.pixelSize: 12
                                }
                            }
                            BusyIndicator {
                                objectName: "officialSkillBusy-" + officialRow.index
                                visible: page.caps.installing && page.caps.installingSkill === officialRow.title
                                running: visible
                            }
                            Button {
                                objectName: "skillGet-" + officialRow.index
                                visible: !(page.caps.installing && page.caps.installingSkill === officialRow.title)
                                flat: true
                                font.capitalization: Font.MixedCase
                                text: qsTr("Get")
                                enabled: !page.caps.installing && backend.status === "connected"
                                onClicked: {
                                    installDialog.skillIdentifier = officialRow.key
                                    installDialog.skillName = officialRow.title
                                    installDialog.open()
                                }
                            }
                        }
                    }
                }

                Label {
                    width: parent.width
                    leftPadding: 16
                    topPadding: 12
                    bottomPadding: 12
                    text: page.caps.footer
                    color: theme.colors.muted
                    font.pixelSize: 12
                }
            }
            delegate: ItemDelegate {
                id: row
                required property int index
                required property string key
                required property string title
                required property string description
                required property string meta
                required property string warn
                required property bool on
                required property bool canToggle
                required property string why
                required property bool busy
                objectName: "capabilityRow-" + index
                width: list.width
                onClicked: {
                    if (page.caps.tab === "skills")
                        page.caps.openSkill(row.key)
                    else if (page.caps.tab === "plugins")
                        page.caps.openPlugin(row.key)
                    else if (page.caps.tab === "connectors")
                        page.caps.openConnector(row.key)
                }
                topPadding: 10
                bottomPadding: 10
                hoverEnabled: false
                Accessible.name: title + (on ? ", " + qsTr("on") : ", " + qsTr("off"))
                contentItem: RowLayout {
                    spacing: 16
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        Label {
                            Layout.fillWidth: true
                            text: row.title
                            font.bold: true
                            elide: Text.ElideRight
                        }
                        Label {
                            Layout.fillWidth: true
                            visible: row.description.length > 0
                            text: row.description
                            color: theme.colors.muted
                            wrapMode: Text.Wrap
                            maximumLineCount: 2
                            elide: Text.ElideRight
                        }
                        RowLayout {
                            spacing: 6
                            visible: row.meta.length > 0 || row.warn.length > 0 || row.why.length > 0
                            Label {
                                visible: row.meta.length > 0
                                text: row.meta
                                color: theme.colors.muted
                                font.pixelSize: 12
                            }
                            Label {
                                visible: row.warn.length > 0
                                text: (row.meta.length > 0 ? "· " : "") + row.warn
                                color: theme.colors.orange
                                font.pixelSize: 12
                            }
                            Label {
                                visible: row.why.length > 0
                                text: row.why
                                color: theme.colors.muted
                                font.pixelSize: 12
                            }
                        }
                    }
                    Switch {
                        objectName: "capabilitySwitch-" + row.index
                        visible: row.canToggle
                        enabled: !row.busy && backend.status === "connected"
                        checked: row.on
                        Accessible.name: row.title
                        onToggled: {
                            const want = checked
                            checked = Qt.binding(() => row.on)
                            page.caps.toggle(row.key, want)
                        }
                    }
                }
            }
        }
        Button {
            objectName: "pluginInstallFromGit"
            visible: page.caps.tab === "plugins" && !page.caps.loading && page.caps.error.length === 0
            Layout.leftMargin: 8
            Layout.bottomMargin: 4
            flat: true
            font.capitalization: Font.MixedCase
            text: "+  " + qsTr("Install from Git")
            onClicked: page.caps.openPluginInstall()
        }
        Button {
            objectName: "connectorAdd"
            visible: page.caps.tab === "connectors" && !page.caps.loading && page.caps.error.length === 0
            Layout.leftMargin: 8
            Layout.bottomMargin: 4
            flat: true
            font.capitalization: Font.MixedCase
            text: "+  " + (page.caps.items.count > 0 ? qsTr("Add Your Own…") : qsTr("Add Your Own"))
            onClicked: {
                page.clearConnectorAddRows()
                page.caps.openConnectorAdd()
            }
        }
    }
    // ---- A skill's page: its SKILL.md body, its switch, and Uninstall for a hub skill.
    ColumnLayout {
        objectName: "skillPage"
        visible: page.caps.skillOpen
        anchors.fill: parent
        spacing: 8

        Button {
            objectName: "skillBack"
            Layout.leftMargin: 8
            Layout.topMargin: 8
            flat: true
            font.capitalization: Font.MixedCase
            text: "‹  " + qsTr("Skills")
            onClicked: page.caps.closeSkill()
        }
        Label {
            objectName: "skillTitle"
            Layout.leftMargin: 16
            text: page.caps.skillName
            font.pixelSize: 18
            font.bold: true
        }
        RowLayout {
            visible: page.caps.skillState === "shown"
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Label { text: qsTr("Turned On"); Layout.fillWidth: true }
            Switch {
                objectName: "skillSwitch"
                checked: page.caps.skillOn
                enabled: backend.status === "connected"
                Accessible.name: qsTr("Turned On")
                onToggled: {
                    const want = checked
                    checked = Qt.binding(() => page.caps.skillOn)
                    page.caps.toggle(page.caps.skillName, want)
                }
            }
        }
        Label {
            objectName: "skillLoading"
            visible: page.caps.skillState === "loading"
            Layout.leftMargin: 16
            text: qsTr("Loading skill…")
            color: theme.colors.muted
        }
        Label {
            objectName: "skillError"
            visible: page.caps.skillState === "failed"
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.red
            text: qsTr("Couldn’t load this skill") + (page.caps.skillError.length > 0 ? "\n" + page.caps.skillError : "")
        }
        Button {
            objectName: "skillRetry"
            visible: page.caps.skillState === "failed"
            Layout.leftMargin: 8
            flat: true
            font.capitalization: Font.MixedCase
            text: qsTr("Try Again")
            onClicked: page.caps.retrySkill()
        }
        ScrollView {
            visible: page.caps.skillState === "shown"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            TextArea {
                objectName: "skillContent"
                readOnly: true
                selectByMouse: true
                wrapMode: TextEdit.Wrap
                textFormat: TextEdit.MarkdownText
                text: page.caps.skillContent
                background: null
            }
        }
        Label {
            objectName: "skillUninstallError"
            visible: page.caps.skillUninstallError.length > 0
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.red
            text: visible ? qsTr("Couldn’t Uninstall %1: %2").arg(page.caps.skillName).arg(page.caps.skillUninstallError) : ""
        }
        Button {
            objectName: "skillUninstall"
            visible: page.caps.skillCanUninstall && page.caps.skillState === "shown"
            Layout.leftMargin: 8
            Layout.bottomMargin: 8
            flat: true
            font.capitalization: Font.MixedCase
            text: page.caps.skillUninstalling ? qsTr("Uninstalling…") : qsTr("Uninstall")
            enabled: !page.caps.skillUninstalling && backend.status === "connected"
            palette.buttonText: theme.colors.red
            onClicked: uninstallDialog.open()
        }
    }

    Dialog {
        id: installDialog
        objectName: "skillInstallDialog"
        property string skillIdentifier: ""
        property string skillName: ""
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 420
        modal: true
        title: qsTr("Install %1 for %2?").arg(skillName).arg(page.caps.botName)
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 12
            Label {
                objectName: "skillInstallDialogMessage"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("%1 can use it in new chats. The gateway downloads it and checks it before it is installed.")
                    .arg(page.caps.botName)
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                spacing: 8
                Button {
                    objectName: "skillInstallCancel"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Cancel")
                    onClicked: installDialog.close()
                }
                Button {
                    objectName: "skillInstallYes"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Install")
                    onClicked: {
                        installDialog.close()
                        page.caps.installSkill(installDialog.skillIdentifier, installDialog.skillName)
                    }
                }
            }
        }
    }

    Dialog {
        id: uninstallDialog
        objectName: "skillUninstallDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 400
        modal: true
        title: qsTr("Uninstall %1?").arg(page.caps.skillName)
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: RowLayout {
            spacing: 8
            Button {
                flat: true
                font.capitalization: Font.MixedCase
                text: qsTr("Cancel")
                onClicked: uninstallDialog.close()
            }
            Button {
                objectName: "skillUninstallYes"
                font.capitalization: Font.MixedCase
                text: qsTr("Uninstall")
                palette.buttonText: theme.colors.red
                onClicked: {
                    uninstallDialog.close()
                    page.caps.uninstallSkill()
                }
            }
        }
    }

    // ---- A plugin's page: its facts, its switch, Update (with consent) and Uninstall for git or hand-installed ones.
    ColumnLayout {
        objectName: "pluginPage"
        visible: page.caps.pluginOpen
        anchors.fill: parent
        spacing: 8

        Button {
            objectName: "pluginBack"
            Layout.leftMargin: 8
            Layout.topMargin: 8
            flat: true
            font.capitalization: Font.MixedCase
            text: "‹  " + qsTr("Plugins")
            onClicked: page.caps.closePlugin()
        }
        Label {
            objectName: "pluginTitle"
            Layout.leftMargin: 16
            text: page.caps.pluginName
            font.pixelSize: 18
            font.bold: true
        }
        Label {
            objectName: "pluginDescription"
            visible: text.length > 0
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.muted
            text: page.caps.pluginDescription
        }
        Label {
            objectName: "pluginVersion"
            visible: page.caps.pluginVersion.length > 0
            Layout.leftMargin: 16
            text: qsTr("Version %1").arg(page.caps.pluginVersion)
            color: theme.colors.muted
            font.pixelSize: 12
        }
        Label {
            objectName: "pluginSource"
            visible: page.caps.pluginSource.length > 0
            Layout.leftMargin: 16
            text: page.caps.pluginSource
            color: theme.colors.muted
            font.pixelSize: 12
        }
        RowLayout {
            visible: page.caps.pluginCanToggle
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.topMargin: 8
            Label {
                text: qsTr("On for %1").arg(page.caps.botName)
                Layout.fillWidth: true
            }
            Switch {
                objectName: "pluginSwitch"
                checked: page.caps.pluginOn
                enabled: !page.caps.pluginUpdating && !page.caps.pluginRemoving && backend.status === "connected"
                Accessible.name: qsTr("On for %1").arg(page.caps.botName)
                onToggled: {
                    const want = checked
                    checked = Qt.binding(() => page.caps.pluginOn)
                    page.caps.toggle(page.caps.pluginKey, want)
                }
            }
        }
        Label {
            objectName: "pluginWhy"
            visible: page.caps.pluginWhy.length > 0
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.muted
            font.pixelSize: 12
            text: page.caps.pluginWhy
        }
        Button {
            objectName: "pluginUpdate"
            visible: page.caps.pluginUpdateAvailable
            Layout.leftMargin: 16
            font.capitalization: Font.MixedCase
            text: page.caps.pluginUpdating ? qsTr("Updating…")
                : page.caps.pluginUpdateTo.length > 0 ? qsTr("Update to %1").arg(page.caps.pluginUpdateTo) : qsTr("Update")
            enabled: !page.caps.pluginUpdating && !page.caps.pluginRemoving && backend.status === "connected"
            onClicked: page.caps.updatePlugin()
        }
        Button {
            objectName: "pluginUninstall"
            visible: page.caps.pluginCanUninstall
            Layout.leftMargin: 8
            flat: true
            font.capitalization: Font.MixedCase
            text: page.caps.pluginRemoving ? qsTr("Uninstalling…") : qsTr("Uninstall")
            enabled: !page.caps.pluginUpdating && !page.caps.pluginRemoving && backend.status === "connected"
            palette.buttonText: theme.colors.red
            onClicked: pluginUninstallDialog.open()
        }
        ScrollView {
            id: pluginSettingsScroll
            objectName: "pluginSettings"
            visible: page.caps.pluginSettings.length > 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: 8
            clip: true
            ColumnLayout {
                width: pluginSettingsScroll.availableWidth
                spacing: 10
                Label {
                    Layout.leftMargin: 16
                    text: qsTr("Settings")
                    font.bold: true
                }
                Label {
                    objectName: "pluginSettingsLegacy"
                    visible: !page.caps.pluginCanToggle
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: theme.colors.muted
                    font.pixelSize: 12
                    text: qsTr("Update Hermes on your computer to change these here.")
                }
                Repeater {
                    model: page.caps.pluginSettings
                    delegate: ColumnLayout {
                        id: settingRow
                        required property var modelData
                        required property int index
                        readonly property string fieldKey: modelData.key
                        readonly property string fieldType: modelData.type
                        readonly property bool editable: page.caps.pluginCanToggle && !modelData.disabled && !page.caps.pluginSavingSettings
                        Layout.fillWidth: true
                        Layout.leftMargin: 16
                        Layout.rightMargin: 16
                        spacing: 2
                        Label {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            text: modelData.label + (modelData.required ? "" : " " + qsTr("(optional)"))
                        }
                        Label {
                            visible: modelData.description.length > 0
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            color: theme.colors.muted
                            font.pixelSize: 12
                            text: modelData.description
                        }
                        TextField {
                            objectName: settingRow.fieldType === "string" || settingRow.fieldType === "number"
                                       || settingRow.fieldType === "secret" || settingRow.fieldType === "unknown"
                                       ? "pluginSetting-" + settingRow.fieldKey : ""
                            visible: objectName.length > 0
                            Layout.fillWidth: true
                            enabled: settingRow.editable
                            selectByMouse: true
                            echoMode: settingRow.fieldType === "secret" ? TextInput.Password : TextInput.Normal
                            placeholderText: settingRow.fieldType === "secret" && modelData.hasValue ? "•••••••• (set)" : ""
                            text: page.pluginSettingsDraft[settingRow.fieldKey] ?? ""
                            onTextEdited: page.setPluginSetting(settingRow.fieldKey, text)
                        }
                        Switch {
                            objectName: settingRow.fieldType === "boolean" ? "pluginSetting-" + settingRow.fieldKey : ""
                            visible: objectName.length > 0
                            enabled: settingRow.editable
                            checked: (page.pluginSettingsDraft[settingRow.fieldKey] ?? "false") === "true"
                            onToggled: page.setPluginSetting(settingRow.fieldKey, checked ? "true" : "false")
                        }
                        ComboBox {
                            objectName: settingRow.fieldType === "enum" ? "pluginSetting-" + settingRow.fieldKey : ""
                            visible: objectName.length > 0
                            enabled: settingRow.editable
                            Layout.fillWidth: true
                            model: modelData.choices
                            currentIndex: Math.max(0, modelData.choices.indexOf(page.pluginSettingsDraft[settingRow.fieldKey] ?? ""))
                            onActivated: page.setPluginSetting(settingRow.fieldKey, currentText)
                        }
                        ScrollView {
                            visible: settingRow.fieldType === "json"
                            Layout.fillWidth: true
                            implicitHeight: 90
                            clip: true
                            TextArea {
                                objectName: settingRow.fieldType === "json" ? "pluginSetting-" + settingRow.fieldKey : ""
                                enabled: settingRow.editable
                                wrapMode: TextEdit.Wrap
                                textFormat: TextEdit.PlainText
                                font.family: "monospace"
                                text: page.pluginSettingsDraft[settingRow.fieldKey] ?? ""
                                onTextChanged: if (activeFocus) page.setPluginSetting(settingRow.fieldKey, text)
                            }
                        }
                        Label {
                            visible: settingRow.fieldType === "secret" && modelData.env.length > 0
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            color: theme.colors.muted
                            font.pixelSize: 12
                            text: qsTr("Saved as a secret on the computer running Hermes. Leave blank to keep the current value.")
                        }
                        Label {
                            visible: (settingRow.fieldType === "secret" && modelData.env.length === 0) || settingRow.fieldType === "unknown"
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            color: theme.colors.muted
                            font.pixelSize: 12
                            text: qsTr("Set this one in Hermes on your computer.")
                        }
                    }
                }
                Label {
                    objectName: "pluginSettingsError"
                    visible: page.pluginSettingsError.length > 0
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: theme.colors.red
                    text: page.pluginSettingsError
                }
                Button {
                    objectName: "pluginSettingsSave"
                    visible: page.caps.pluginCanToggle
                    Layout.leftMargin: 16
                    Layout.bottomMargin: 8
                    font.capitalization: Font.MixedCase
                    text: page.caps.pluginSavingSettings ? qsTr("Saving…") : qsTr("Save Settings")
                    enabled: !page.caps.pluginSavingSettings && page.pluginSettingsDirty()
                    onClicked: page.savePluginSettings()
                }
            }
        }
        Item {
            Layout.fillHeight: true
            visible: page.caps.pluginSettings.length === 0
        }
    }

    Dialog {
        id: pluginUpdateDialog
        objectName: "pluginUpdateDialog"
        visible: page.caps.pluginUpdateConfirm.length > 0
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 460
        modal: true
        closePolicy: Popup.NoAutoClose
        title: page.caps.pluginUpdateConfirmTitle
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 12
            Label {
                objectName: "pluginUpdateConfirmMessage"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: page.caps.pluginUpdateConfirm
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                spacing: 8
                Button {
                    objectName: "pluginUpdateCancel"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Cancel")
                    onClicked: page.caps.cancelPluginUpdate()
                }
                Button {
                    objectName: "pluginUpdateApply"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Apply Update")
                    onClicked: page.caps.confirmPluginUpdate()
                }
            }
        }
    }

    Dialog {
        id: pluginUninstallDialog
        objectName: "pluginUninstallDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 420
        modal: true
        title: qsTr("Uninstall %1?").arg(page.caps.pluginName)
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 12
            Label {
                objectName: "pluginUninstallMessage"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("This deletes the plugin’s files from %1 on your gateway. You can install it again later.").arg(page.caps.botName)
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                spacing: 8
                Button {
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Cancel")
                    onClicked: pluginUninstallDialog.close()
                }
                Button {
                    objectName: "pluginUninstallYes"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Uninstall")
                    palette.buttonText: theme.colors.red
                    onClicked: {
                        pluginUninstallDialog.close()
                        page.caps.uninstallPlugin()
                    }
                }
            }
        }
    }

    // ---- Install a plugin from Git.
    ColumnLayout {
        objectName: "pluginInstallPage"
        visible: page.caps.pluginInstallOpen
        anchors.fill: parent
        spacing: 8

        Button {
            objectName: "pluginInstallBack"
            Layout.leftMargin: 8
            Layout.topMargin: 8
            flat: true
            font.capitalization: Font.MixedCase
            text: "‹  " + qsTr("Plugins")
            onClicked: page.caps.closePluginInstall()
        }
        Label {
            objectName: "pluginInstallTitle"
            Layout.leftMargin: 16
            text: qsTr("Install Plugin")
            font.pixelSize: 18
            font.bold: true
        }
        Label {
            objectName: "pluginInstallIntro"
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.muted
            text: qsTr("Install only from sources you trust. A plugin is code that runs on the computer running Hermes.")
        }
        ScrollView {
            id: pluginInstallScroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            ColumnLayout {
                width: pluginInstallScroll.availableWidth
                spacing: 8
                Label {
                    Layout.leftMargin: 16
                    Layout.topMargin: 8
                    text: qsTr("Repository")
                    font.bold: true
                }
                TextField {
                    objectName: "pluginInstallRepo"
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    enabled: !page.caps.pluginInstallBusy
                    placeholderText: "https://github.com/owner/repo"
                    selectByMouse: true
                    text: page.caps.pluginInstallRepo
                    onTextEdited: page.caps.pluginInstallRepo = text
                }
                Label {
                    objectName: "pluginInstallRepoError"
                    visible: page.caps.pluginInstallRepoError.length > 0
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: theme.colors.red
                    font.pixelSize: 12
                    text: page.caps.pluginInstallRepoError
                }
                Label {
                    objectName: "pluginInstallWarning"
                    visible: page.caps.pluginInstallWarning.length > 0
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: theme.colors.orange
                    font.pixelSize: 12
                    text: page.caps.pluginInstallWarning
                }
                Label {
                    Layout.leftMargin: 16
                    Layout.topMargin: 8
                    text: qsTr("Options")
                    font.bold: true
                }
                RowLayout {
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.fillWidth: true
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Turn On After Installing")
                    }
                    Switch {
                        objectName: "pluginInstallEnable"
                        checked: page.caps.pluginInstallEnable
                        enabled: !page.caps.pluginInstallBusy
                        onToggled: page.caps.pluginInstallEnable = checked
                    }
                }
                RowLayout {
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.fillWidth: true
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Replace If Already Installed")
                    }
                    Switch {
                        objectName: "pluginInstallForce"
                        checked: page.caps.pluginInstallForce
                        enabled: !page.caps.pluginInstallBusy
                        onToggled: page.caps.pluginInstallForce = checked
                    }
                }
                Label {
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: qsTr("Pin to Commit (Optional)")
                    font.bold: true
                }
                TextField {
                    objectName: "pluginInstallRef"
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    enabled: !page.caps.pluginInstallBusy
                    placeholderText: qsTr("Full 40-character commit SHA")
                    selectByMouse: true
                    text: page.caps.pluginInstallRef
                    onTextEdited: page.caps.pluginInstallRef = text
                }
                Label {
                    objectName: "pluginInstallPinError"
                    visible: page.caps.pluginInstallPinError.length > 0
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: theme.colors.red
                    font.pixelSize: 12
                    text: page.caps.pluginInstallPinError
                }
                Label {
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: theme.colors.muted
                    font.pixelSize: 12
                    text: qsTr("Everyone installing this SHA gets the same code; the plugin then refuses updates until re-pinned. Leave empty for the latest commit.")
                }
                Label {
                    objectName: "pluginInstallAlready"
                    visible: page.caps.pluginInstallAlready.length > 0
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: theme.colors.red
                    font.pixelSize: 12
                    text: page.caps.pluginInstallAlready
                }
                Label {
                    objectName: "pluginInstallFooter"
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.topMargin: 8
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: theme.colors.muted
                    font.pixelSize: 12
                    text: qsTr("Installs for %1. Changes apply to new chats.").arg(page.caps.botName)
                }
                RowLayout {
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.topMargin: 8
                    spacing: 8
                    Button {
                        objectName: "pluginInstallGo"
                        font.capitalization: Font.MixedCase
                        text: page.caps.pluginInstallBusy ? qsTr("Installing…") : qsTr("Install")
                        enabled: page.caps.pluginInstallCanGo
                        onClicked: pluginInstallConfirm.open()
                    }
                    BusyIndicator {
                        objectName: "pluginInstallBusy"
                        visible: page.caps.pluginInstallBusy
                        running: visible
                    }
                }
            }
        }
    }

    Dialog {
        id: pluginInstallConfirm
        objectName: "pluginInstallConfirm"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 440
        modal: true
        title: qsTr("Install This Plugin?")
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 12
            Label {
                objectName: "pluginInstallConfirmMessage"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("Hermes will download %1 and run its code on the computer running Hermes for %2.")
                    .arg(page.caps.pluginInstallRepo.trim()).arg(page.caps.botName)
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                spacing: 8
                Button {
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Cancel")
                    onClicked: pluginInstallConfirm.close()
                }
                Button {
                    objectName: "pluginInstallConfirmYes"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Install")
                    onClicked: {
                        pluginInstallConfirm.close()
                        page.caps.startPluginInstall()
                    }
                }
            }
        }
    }

    // ---- A connector's page: its status in words and why, its switch, Try Again/Check Now and Remove.
    ColumnLayout {
        objectName: "connectorPage"
        visible: page.caps.connectorOpen && !page.caps.connectorAddOpen
            && !page.caps.connectorAdvancedOpen && !page.caps.connectorLogsOpen
        anchors.fill: parent
        spacing: 8

        Button {
            objectName: "connectorBack"
            Layout.leftMargin: 8
            Layout.topMargin: 8
            flat: true
            font.capitalization: Font.MixedCase
            text: "‹  " + qsTr("Connectors")
            onClicked: page.caps.closeConnector()
        }
        Label {
            objectName: "connectorTitle"
            Layout.leftMargin: 16
            text: page.caps.connectorName
            font.pixelSize: 18
            font.bold: true
        }
        Label {
            objectName: "connectorDescription"
            visible: text.length > 0
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.muted
            text: page.caps.connectorDescription
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.topMargin: 8
            spacing: 10
            Rectangle {
                width: 10
                height: 10
                radius: 5
                color: page.caps.connectorState === "ok" ? theme.colors.green
                    : page.caps.connectorState === "error" ? theme.colors.red
                    : (page.caps.connectorState === "needs-auth" || page.caps.connectorState === "probing") ? theme.colors.orange
                    : theme.colors.muted
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Label {
                    objectName: "connectorStatus"
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: page.caps.connectorStatusWords
                    font.bold: true
                }
                Label {
                    objectName: "connectorStatusDetail"
                    visible: text.length > 0
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: theme.colors.muted
                    font.pixelSize: 12
                    text: page.caps.connectorStatusDetail
                }
            }
            Button {
                objectName: "connectorCheck"
                visible: page.caps.connectorState === "error" || page.caps.connectorState === "unknown"
                flat: true
                font.capitalization: Font.MixedCase
                text: page.caps.connectorChecking ? qsTr("Checking…")
                    : page.caps.connectorState === "unknown" ? qsTr("Check Now") : qsTr("Try Again")
                enabled: !page.caps.connectorChecking && !page.caps.connectorRemoving
                    && !page.caps.connectorSigningIn && backend.status === "connected"
                onClicked: page.caps.testConnector()
            }
            Button {
                objectName: "connectorSignIn"
                visible: page.caps.connectorCanSignIn
                flat: true
                font.capitalization: Font.MixedCase
                text: page.caps.connectorSigningIn ? qsTr("Signing in…") : qsTr("Sign In")
                enabled: !page.caps.connectorSigningIn && !page.caps.connectorChecking
                    && !page.caps.connectorRemoving && backend.status === "connected"
                onClicked: page.caps.signInConnector()
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.topMargin: 4
            Label {
                Layout.fillWidth: true
                text: qsTr("On for %1").arg(page.caps.botName)
            }
            Switch {
                objectName: "connectorSwitch"
                checked: page.caps.connectorOn
                enabled: !page.caps.connectorChecking && !page.caps.connectorRemoving
                    && !page.caps.connectorSigningIn && backend.status === "connected"
                Accessible.name: qsTr("On for %1").arg(page.caps.botName)
                onToggled: {
                    const want = checked
                    checked = Qt.binding(() => page.caps.connectorOn)
                    page.caps.toggle(page.caps.connectorKey, want)
                }
            }
        }
        ItemDelegate {
            objectName: "connectorAdvanced"
            Layout.fillWidth: true
            Layout.leftMargin: 8
            Layout.rightMargin: 8
            onClicked: page.caps.openConnectorAdvanced()
            contentItem: RowLayout {
                spacing: 8
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Label {
                        text: qsTr("Advanced")
                        font.bold: true
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: theme.colors.muted
                        font.pixelSize: 12
                        text: qsTr("The configuration and logs")
                    }
                }
                Label {
                    text: "›"
                    color: theme.colors.muted
                }
            }
        }
        Label {
            objectName: "connectorPluginNote"
            visible: page.caps.connectorPlugin.length > 0
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.muted
            font.pixelSize: 12
            text: qsTr("Provided by the %1 plugin.").arg(page.caps.connectorPlugin)
        }
        Button {
            objectName: "connectorOpenPlugins"
            visible: page.caps.connectorPlugin.length > 0
            Layout.leftMargin: 8
            flat: true
            font.capitalization: Font.MixedCase
            text: qsTr("Open Plugins")
            onClicked: page.caps.pickTab("plugins")
        }
        Button {
            objectName: "connectorRemove"
            visible: page.caps.connectorCanRemove || page.caps.connectorRemoving
            Layout.leftMargin: 8
            Layout.bottomMargin: 8
            flat: true
            font.capitalization: Font.MixedCase
            text: page.caps.connectorRemoving ? qsTr("Removing…") : qsTr("Remove %1").arg(page.caps.connectorName)
            enabled: !page.caps.connectorChecking && !page.caps.connectorRemoving && backend.status === "connected"
            palette.buttonText: theme.colors.red
            onClicked: connectorRemoveDialog.open()
        }
        Item { Layout.fillHeight: true }
    }

    Dialog {
        id: connectorRemoveDialog
        objectName: "connectorRemoveDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 420
        modal: true
        title: qsTr("Remove %1?").arg(page.caps.connectorName)
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 12
            Label {
                objectName: "connectorRemoveMessage"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("%1 stops using it. Nothing else is deleted from the computer running Hermes.").arg(page.caps.botName)
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                spacing: 8
                Button {
                    objectName: "connectorRemoveCancel"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Cancel")
                    onClicked: connectorRemoveDialog.close()
                }
                Button {
                    objectName: "connectorRemoveYes"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Remove")
                    palette.buttonText: theme.colors.red
                    onClicked: {
                        connectorRemoveDialog.close()
                        page.caps.removeConnector()
                    }
                }
            }
        }
    }

    // ---- Add a Connector: the draft form from HQ's spec 3x-capabilities §5.2.
    ColumnLayout {
        objectName: "connectorAddPage"
        visible: page.caps.connectorAddOpen
        anchors.fill: parent
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 8
            Layout.rightMargin: 8
            Layout.topMargin: 8
            Button {
                objectName: "connectorAddBack"
                flat: true
                enabled: !page.caps.connectorAddBusy
                font.capitalization: Font.MixedCase
                text: "‹  " + qsTr("Connectors")
                onClicked: page.requestCloseConnectorAdd()
            }
            Label {
                objectName: "connectorAddTitle"
                Layout.fillWidth: true
                text: qsTr("Add a Connector")
                font.pixelSize: 18
                font.bold: true
            }
        }
        ScrollView {
            id: connectorAddScroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            ColumnLayout {
                width: connectorAddScroll.availableWidth
                spacing: 8

                Label {
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: theme.colors.muted
                    text: qsTr("Add an MCP server to the selected profile on your gateway.")
                }

                Label {
                    Layout.leftMargin: 16
                    Layout.topMargin: 8
                    text: qsTr("Name")
                    font.bold: true
                }
                TextField {
                    objectName: "connectorAddName"
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    enabled: !page.caps.connectorAddBusy
                    selectByMouse: true
                    inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                    text: page.caps.connectorAddName
                    onTextEdited: page.caps.connectorAddName = text
                }
                Label {
                    objectName: "connectorAddNameError"
                    visible: page.caps.connectorAddNameError.length > 0
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: theme.colors.red
                    font.pixelSize: 12
                    text: page.caps.connectorAddNameError
                }

                Label {
                    Layout.leftMargin: 16
                    Layout.topMargin: 8
                    text: qsTr("Type")
                    font.bold: true
                }
                RowLayout {
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    spacing: 8
                    Button {
                        objectName: "connectorAddTypeWeb"
                        enabled: !page.caps.connectorAddBusy
                        checkable: true
                        checked: page.caps.connectorAddType === "web"
                        font.capitalization: Font.MixedCase
                        text: qsTr("Web Address")
                        onClicked: page.caps.connectorAddType = "web"
                    }
                    Button {
                        objectName: "connectorAddTypeCommand"
                        enabled: !page.caps.connectorAddBusy
                        checkable: true
                        checked: page.caps.connectorAddType === "command"
                        font.capitalization: Font.MixedCase
                        text: qsTr("Command")
                        onClicked: page.caps.connectorAddType = "command"
                    }
                }
                Label {
                    objectName: "connectorAddTypeNote"
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: theme.colors.muted
                    font.pixelSize: 12
                    text: page.caps.connectorAddType === "web"
                        ? qsTr("A service on the internet.")
                        : qsTr("A program on the computer running Hermes.")
                }

                // ---- Web Address
                Label {
                    visible: page.caps.connectorAddType === "web"
                    Layout.leftMargin: 16
                    Layout.topMargin: 8
                    text: qsTr("URL")
                    font.bold: true
                }
                TextField {
                    objectName: "connectorAddUrl"
                    visible: page.caps.connectorAddType === "web"
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    enabled: !page.caps.connectorAddBusy
                    selectByMouse: true
                    placeholderText: "https://example.com/mcp"
                    text: page.caps.connectorAddUrl
                    onTextEdited: page.caps.connectorAddUrl = text
                }
                Label {
                    visible: page.caps.connectorAddType === "web"
                    Layout.leftMargin: 16
                    Layout.topMargin: 4
                    text: qsTr("Sign-In")
                    font.bold: true
                }
                ComboBox {
                    objectName: "connectorAddAuth"
                    visible: page.caps.connectorAddType === "web"
                    Layout.leftMargin: 16
                    Layout.preferredWidth: 220
                    enabled: !page.caps.connectorAddBusy
                    model: [qsTr("None"), qsTr("OAuth"), qsTr("Bearer Token")]
                    currentIndex: page.caps.connectorAddAuth === "oauth" ? 1
                        : page.caps.connectorAddAuth === "bearer" ? 2 : 0
                    onActivated: page.caps.connectorAddAuth = currentIndex === 1 ? "oauth"
                        : currentIndex === 2 ? "bearer" : "none"
                }
                Label {
                    visible: page.caps.connectorAddType === "web" && page.caps.connectorAddAuth === "bearer"
                    Layout.leftMargin: 16
                    Layout.topMargin: 4
                    text: qsTr("Token")
                    font.bold: true
                }
                RowLayout {
                    visible: page.caps.connectorAddType === "web" && page.caps.connectorAddAuth === "bearer"
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    spacing: 8
                    TextField {
                        id: connectorAddTokenField
                        objectName: "connectorAddToken"
                        Layout.fillWidth: true
                        enabled: !page.caps.connectorAddBusy
                        selectByMouse: true
                        echoMode: TextInput.Password
                        text: page.caps.connectorAddToken
                        onTextEdited: page.caps.connectorAddToken = text
                    }
                    Button {
                        objectName: "connectorAddTokenPaste"
                        enabled: !page.caps.connectorAddBusy
                        flat: true
                        font.capitalization: Font.MixedCase
                        text: qsTr("Paste")
                        onClicked: {
                            connectorAddTokenField.paste()
                            page.caps.connectorAddToken = connectorAddTokenField.text
                        }
                    }
                }
                Label {
                    visible: page.caps.connectorAddType === "web"
                    Layout.leftMargin: 16
                    Layout.topMargin: 8
                    text: qsTr("Headers")
                    font.bold: true
                }
                ColumnLayout {
                    visible: page.caps.connectorAddType === "web"
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    spacing: 6
                    Repeater {
                        model: connectorAddHeaderModel
                        delegate: RowLayout {
                            id: headerRow
                            required property int index
                            required property string fieldKey
                            required property string fieldValue
                            Layout.fillWidth: true
                            spacing: 6
                            TextField {
                                objectName: "connectorAddHeaderKey-" + headerRow.index
                                Layout.preferredWidth: 170
                                enabled: !page.caps.connectorAddBusy
                                selectByMouse: true
                                placeholderText: qsTr("KEY")
                                text: headerRow.fieldKey
                                onTextEdited: {
                                    connectorAddHeaderModel.setProperty(headerRow.index, "fieldKey", text)
                                    page.syncConnectorAddHeaders()
                                }
                            }
                            TextField {
                                objectName: "connectorAddHeaderValue-" + headerRow.index
                                Layout.fillWidth: true
                                enabled: !page.caps.connectorAddBusy
                                selectByMouse: true
                                echoMode: page.caps.mcpSecretKeyFor(headerRow.fieldKey) ? TextInput.Password : TextInput.Normal
                                text: headerRow.fieldValue
                                onTextEdited: {
                                    connectorAddHeaderModel.setProperty(headerRow.index, "fieldValue", text)
                                    page.syncConnectorAddHeaders()
                                }
                            }
                            Button {
                                objectName: "connectorAddHeaderRemove-" + headerRow.index
                                enabled: !page.caps.connectorAddBusy
                                flat: true
                                text: "×"
                                Accessible.name: qsTr("Remove")
                                onClicked: {
                                    connectorAddHeaderModel.remove(headerRow.index)
                                    page.syncConnectorAddHeaders()
                                }
                            }
                        }
                    }
                    Button {
                        objectName: "connectorAddHeaderAdd"
                        enabled: !page.caps.connectorAddBusy
                        flat: true
                        font.capitalization: Font.MixedCase
                        text: "+  " + qsTr("Add Header")
                        onClicked: {
                            connectorAddHeaderModel.append({ "fieldKey": "", "fieldValue": "" })
                            page.syncConnectorAddHeaders()
                        }
                    }
                }

                // ---- Command
                Label {
                    visible: page.caps.connectorAddType === "command"
                    Layout.leftMargin: 16
                    Layout.topMargin: 8
                    text: qsTr("Command")
                    font.bold: true
                }
                TextField {
                    objectName: "connectorAddCommand"
                    visible: page.caps.connectorAddType === "command"
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    enabled: !page.caps.connectorAddBusy
                    selectByMouse: true
                    text: page.caps.connectorAddCommand
                    onTextEdited: page.caps.connectorAddCommand = text
                }
                Label {
                    visible: page.caps.connectorAddType === "command"
                    Layout.leftMargin: 16
                    Layout.topMargin: 8
                    text: qsTr("Arguments")
                    font.bold: true
                }
                ColumnLayout {
                    visible: page.caps.connectorAddType === "command"
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    spacing: 6
                    Repeater {
                        model: connectorAddArgModel
                        delegate: RowLayout {
                            id: argRow
                            required property int index
                            required property string fieldValue
                            Layout.fillWidth: true
                            spacing: 6
                            TextField {
                                objectName: "connectorAddArg-" + argRow.index
                                Layout.fillWidth: true
                                enabled: !page.caps.connectorAddBusy
                                selectByMouse: true
                                text: argRow.fieldValue
                                onTextEdited: {
                                    connectorAddArgModel.setProperty(argRow.index, "fieldValue", text)
                                    page.syncConnectorAddArgs()
                                }
                            }
                            Button {
                                objectName: "connectorAddArgRemove-" + argRow.index
                                enabled: !page.caps.connectorAddBusy
                                flat: true
                                text: "×"
                                Accessible.name: qsTr("Remove")
                                onClicked: {
                                    connectorAddArgModel.remove(argRow.index)
                                    page.syncConnectorAddArgs()
                                }
                            }
                        }
                    }
                    Button {
                        objectName: "connectorAddArgAdd"
                        enabled: !page.caps.connectorAddBusy
                        flat: true
                        font.capitalization: Font.MixedCase
                        text: "+  " + qsTr("Add Argument")
                        onClicked: {
                            connectorAddArgModel.append({ "fieldValue": "" })
                            page.syncConnectorAddArgs()
                        }
                    }
                }
                Label {
                    visible: page.caps.connectorAddType === "command"
                    Layout.leftMargin: 16
                    Layout.topMargin: 8
                    text: qsTr("Environment Variables")
                    font.bold: true
                }
                ColumnLayout {
                    visible: page.caps.connectorAddType === "command"
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    spacing: 6
                    Repeater {
                        model: connectorAddEnvModel
                        delegate: RowLayout {
                            id: envRow
                            required property int index
                            required property string fieldKey
                            required property string fieldValue
                            Layout.fillWidth: true
                            spacing: 6
                            TextField {
                                objectName: "connectorAddEnvKey-" + envRow.index
                                Layout.preferredWidth: 170
                                enabled: !page.caps.connectorAddBusy
                                selectByMouse: true
                                placeholderText: qsTr("KEY")
                                text: envRow.fieldKey
                                onTextEdited: {
                                    connectorAddEnvModel.setProperty(envRow.index, "fieldKey", text)
                                    page.syncConnectorAddEnv()
                                }
                            }
                            TextField {
                                objectName: "connectorAddEnvValue-" + envRow.index
                                Layout.fillWidth: true
                                enabled: !page.caps.connectorAddBusy
                                selectByMouse: true
                                echoMode: page.caps.mcpSecretKeyFor(envRow.fieldKey) ? TextInput.Password : TextInput.Normal
                                text: envRow.fieldValue
                                onTextEdited: {
                                    connectorAddEnvModel.setProperty(envRow.index, "fieldValue", text)
                                    page.syncConnectorAddEnv()
                                }
                            }
                            Button {
                                objectName: "connectorAddEnvRemove-" + envRow.index
                                enabled: !page.caps.connectorAddBusy
                                flat: true
                                text: "×"
                                Accessible.name: qsTr("Remove")
                                onClicked: {
                                    connectorAddEnvModel.remove(envRow.index)
                                    page.syncConnectorAddEnv()
                                }
                            }
                        }
                    }
                    Button {
                        objectName: "connectorAddEnvAdd"
                        enabled: !page.caps.connectorAddBusy
                        flat: true
                        font.capitalization: Font.MixedCase
                        text: "+  " + qsTr("Add Environment Variable")
                        onClicked: {
                            connectorAddEnvModel.append({ "fieldKey": "", "fieldValue": "" })
                            page.syncConnectorAddEnv()
                        }
                    }
                }
                Label {
                    visible: page.caps.connectorAddType === "command"
                    Layout.leftMargin: 16
                    Layout.topMargin: 8
                    text: qsTr("Working Directory")
                    font.bold: true
                }
                TextField {
                    objectName: "connectorAddCwd"
                    visible: page.caps.connectorAddType === "command"
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    enabled: !page.caps.connectorAddBusy
                    selectByMouse: true
                    text: page.caps.connectorAddCwd
                    onTextEdited: page.caps.connectorAddCwd = text
                }
                Label {
                    visible: page.caps.connectorAddType === "command"
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: theme.colors.muted
                    font.pixelSize: 12
                    text: qsTr("(optional)")
                }

                RowLayout {
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.topMargin: 12
                    Layout.bottomMargin: 16
                    spacing: 8
                    Button {
                        objectName: "connectorAddCancel"
                        enabled: !page.caps.connectorAddBusy
                        flat: true
                        font.capitalization: Font.MixedCase
                        text: qsTr("Cancel")
                        onClicked: page.requestCloseConnectorAdd()
                    }
                    Item { Layout.fillWidth: true }
                    Button {
                        objectName: "connectorAddSubmit"
                        font.capitalization: Font.MixedCase
                        text: page.caps.connectorAddBusy ? qsTr("Adding…") : qsTr("Add")
                        enabled: page.caps.connectorAddCanGo
                        onClicked: page.caps.submitConnectorAdd()
                    }
                    BusyIndicator {
                        objectName: "connectorAddBusy"
                        visible: page.caps.connectorAddBusy
                        running: visible
                    }
                }
            }
        }
    }

    Dialog {
        id: connectorAddDiscardDialog
        objectName: "connectorAddDiscardDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 400
        modal: true
        title: qsTr("Discard this connector?")
        background: Rectangle { color: theme.background; border.color: theme.colors.selection; radius: theme.radius }
        contentItem: ColumnLayout {
            spacing: 12
            RowLayout {
                Layout.alignment: Qt.AlignRight
                spacing: 8
                Button {
                    objectName: "connectorAddKeepEditing"
                    flat: true
                    font.capitalization: Font.MixedCase
                    text: qsTr("Keep Editing")
                    onClicked: connectorAddDiscardDialog.close()
                }
                Button {
                    objectName: "connectorAddDiscardYes"
                    font.capitalization: Font.MixedCase
                    text: qsTr("Discard")
                    palette.buttonText: theme.colors.red
                    onClicked: {
                        connectorAddDiscardDialog.close()
                        page.caps.closeConnectorAdd()
                    }
                }
            }
        }
    }

    // ---- A connector's Advanced page: read-only configuration with credentials hidden, and logs.
    ColumnLayout {
        objectName: "connectorAdvancedPage"
        visible: page.caps.connectorAdvancedOpen && !page.caps.connectorLogsOpen
        anchors.fill: parent
        spacing: 8

        Button {
            objectName: "connectorAdvancedBack"
            Layout.leftMargin: 8
            Layout.topMargin: 8
            flat: true
            font.capitalization: Font.MixedCase
            text: "‹  " + page.caps.connectorName
            onClicked: page.caps.closeConnectorAdvanced()
        }
        Label {
            objectName: "connectorAdvancedTitle"
            Layout.leftMargin: 16
            text: qsTr("Advanced")
            font.pixelSize: 18
            font.bold: true
        }
        ScrollView {
            id: connectorAdvancedScroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            ColumnLayout {
                width: connectorAdvancedScroll.availableWidth
                spacing: 8
                Label {
                    Layout.leftMargin: 16
                    Layout.topMargin: 8
                    text: qsTr("Configuration")
                    font.bold: true
                }
                BusyIndicator {
                    objectName: "connectorAdvancedLoading"
                    Layout.alignment: Qt.AlignHCenter
                    visible: page.caps.connectorConfigState === "loading"
                    running: visible
                }
                ColumnLayout {
                    visible: page.caps.connectorConfigState === "failed"
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    spacing: 6
                    Label {
                        objectName: "connectorAdvancedError"
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: qsTr("Couldn’t load the configuration.")
                    }
                    Button {
                        objectName: "connectorAdvancedTryAgain"
                        font.capitalization: Font.MixedCase
                        text: qsTr("Try Again")
                        onClicked: page.caps.retryConnectorConfig()
                    }
                }
                Label {
                    objectName: "connectorAdvancedMissing"
                    visible: page.caps.connectorConfigState === "missing"
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: theme.colors.muted
                    text: page.caps.connectorConfigMissing
                }
                ScrollView {
                    objectName: "connectorConfigScroll"
                    visible: page.caps.connectorConfigState === "shown"
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    implicitHeight: 240
                    clip: true
                    ScrollBar.horizontal: ScrollBar {}
                    TextArea {
                        objectName: "connectorConfigText"
                        readOnly: true
                        selectByMouse: true
                        textFormat: TextEdit.PlainText
                        font.family: "monospace"
                        wrapMode: TextEdit.NoWrap
                        text: page.caps.connectorConfigText
                    }
                }
                RowLayout {
                    visible: page.caps.connectorConfigState === "shown"
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.fillWidth: true
                    Button {
                        objectName: "connectorConfigCopy"
                        flat: true
                        font.capitalization: Font.MixedCase
                        text: qsTr("Copy")
                        onClicked: page.caps.copyConnectorConfig()
                    }
                }
                Label {
                    objectName: "connectorAdvancedFooter"
                    visible: page.caps.connectorConfigState === "shown"
                    Layout.leftMargin: 16
                    Layout.rightMargin: 16
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: theme.colors.muted
                    font.pixelSize: 12
                    text: qsTr("Read-only on Lookout, with keys, tokens and passwords hidden. Edit this connector’s configuration on your gateway computer.")
                }
                ItemDelegate {
                    objectName: "connectorLogsRow"
                    Layout.fillWidth: true
                    Layout.leftMargin: 8
                    Layout.rightMargin: 8
                    onClicked: page.caps.openConnectorLogs()
                    contentItem: RowLayout {
                        spacing: 8
                        Label {
                            Layout.fillWidth: true
                            text: qsTr("Logs")
                            font.bold: true
                        }
                        Label {
                            text: "›"
                            color: theme.colors.muted
                        }
                    }
                }
            }
        }
    }

    // ---- Connector logs, masked, newest at the bottom.
    ColumnLayout {
        objectName: "connectorLogsPage"
        visible: page.caps.connectorLogsOpen
        anchors.fill: parent
        spacing: 8

        Button {
            objectName: "connectorLogsBack"
            Layout.leftMargin: 8
            Layout.topMargin: 8
            flat: true
            font.capitalization: Font.MixedCase
            text: "‹  " + qsTr("Advanced")
            onClicked: page.caps.closeConnectorLogs()
        }
        Label {
            objectName: "connectorLogsTitle"
            Layout.leftMargin: 16
            text: qsTr("Logs")
            font.pixelSize: 18
            font.bold: true
        }
        BusyIndicator {
            objectName: "connectorLogsLoading"
            Layout.alignment: Qt.AlignHCenter
            visible: page.caps.connectorLogsState === "loading" && page.caps.connectorLogsLines.length === 0
            running: visible
        }
        Label {
            objectName: "connectorLogsUnsupported"
            visible: page.caps.connectorLogsState === "unsupported"
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.muted
            text: qsTr("This gateway doesn’t keep logs for connectors.")
        }
        ColumnLayout {
            visible: page.caps.connectorLogsState === "failed"
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            spacing: 6
            Label {
                objectName: "connectorLogsError"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("Couldn’t load the logs.")
            }
            Button {
                objectName: "connectorLogsTryAgain"
                font.capitalization: Font.MixedCase
                text: qsTr("Try Again")
                onClicked: page.caps.retryConnectorLogs()
            }
        }
        Label {
            objectName: "connectorLogsEmpty"
            visible: page.caps.connectorLogsState === "shown" && page.caps.connectorLogsLines.length === 0
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: theme.colors.muted
            text: qsTr("No output yet.")
        }
        ListView {
            id: connectorLogsList
            objectName: "connectorLogsList"
            visible: page.caps.connectorLogsLines.length > 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 2
            model: page.caps.connectorLogsLines
            ScrollBar.vertical: ScrollBar {}
            property bool follow: true
            onMovementEnded: follow = atYEnd
            onCountChanged: if (follow) Qt.callLater(positionViewAtEnd)
            delegate: Text {
                required property string modelData
                width: connectorLogsList.width
                leftPadding: 16
                rightPadding: 16
                text: modelData
                textFormat: TextEdit.PlainText
                wrapMode: Text.WrapAnywhere
                color: theme.foreground
                font.family: "monospace"
                font.pixelSize: 12
            }
        }
        Label {
            objectName: "connectorLogsStale"
            visible: page.caps.connectorLogsState === "shown" && page.caps.connectorLogsStale
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.fillWidth: true
            color: theme.colors.muted
            font.pixelSize: 12
            text: qsTr("Not updating. Trying again…")
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.bottomMargin: 8
            spacing: 8
            Button {
                objectName: "connectorLogsCopy"
                visible: page.caps.connectorLogsLines.length > 0
                flat: true
                font.capitalization: Font.MixedCase
                text: qsTr("Copy")
                onClicked: page.caps.copyConnectorLogs()
            }
            Item { Layout.fillWidth: true }
            Button {
                objectName: "connectorLogsLatest"
                visible: page.caps.connectorLogsLines.length > 0 && !connectorLogsList.atYEnd
                font.capitalization: Font.MixedCase
                text: qsTr("Latest")
                onClicked: {
                    connectorLogsList.follow = true
                    connectorLogsList.positionViewAtEnd()
                }
            }
        }
    }

}
