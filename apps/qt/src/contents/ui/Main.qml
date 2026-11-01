import QtQuick 2.15
import QtQuick.Controls 2.15
import QtQuick.Layouts 1.15
import org.kde.kirigami 2.19 as Kirigami
import Lumencode 1.0

Kirigami.ApplicationWindow {
    id: root

    title: "LumenCode"
    width: Kirigami.Units.gridUnit * 60
    height: Kirigami.Units.gridUnit * 34
    visible: true

    color: "#10141b"
    pageStack.globalToolBar.style: Kirigami.ApplicationHeaderStyle.None

    ProjectController {
        id: project
    }

    property var fileModel: project.fileSystemModel
    property string draftRootPath: project.rootPath
    property bool projectLoaded: false
    property int compactMargin: Math.max(2, Math.round(Kirigami.Units.largeSpacing * 0.35))
    property int compactSpacing: Math.max(4, Math.round(Kirigami.Units.smallSpacing * 0.7))
    property int compactRowSpacing: Math.max(3, Math.round(Kirigami.Units.smallSpacing * 0.5))
    property int compactFontSize: Math.max(9, Kirigami.Theme.defaultFont.pointSize - 1)
    property int compactSmallFontSize: Math.max(8, compactFontSize - 1)
    property int treeIndentStep: Math.max(Kirigami.Units.smallSpacing * 2, Math.round(Kirigami.Units.gridUnit * 0.8))
    property int treeDisclosureWidth: Math.round(Kirigami.Units.gridUnit * 1.1)
    property bool hasSelectionPath: !!project.selectedPath
    property bool hasDetailPaneContent: !!project.selectedSymbol.name
                                         || !!project.selectedSymbol.detail
                                         || (project.selectedSymbolMembers || []).length > 0
                                         || (project.selectedSymbol.calls || []).length > 0
                                         || (project.selectedSymbol.calledBy || []).length > 0
                                         || (project.selectedFileData.dependencies || []).length > 0
                                         || (project.selectedFileData.routes || []).length > 0
                                         || (project.selectedFileData.relatedFiles || []).length > 0
                                         || (project.selectedFileData.quickLinks || []).length > 0
                                         || (!!project.selectedFileData.packageSummary
                                             && (!!project.selectedFileData.packageSummary.name
                                                 || (project.selectedFileData.packageSummary.dependencies || []).length > 0))
                                         || (!!project.selectedFileData.cssSummary
                                             && (((project.selectedFileData.cssSummary.usedClasses || []).length > 0)
                                                 || ((project.selectedFileData.cssSummary.availableClasses || []).length > 0)))
    property bool hasCurrentFile: !!project.selectedSnippet.path
                                  && (project.selectedFileData.language || "") !== "folder"
                                  && project.selectedSnippet.kind !== "folder"

    function iconForFileType(fileType, isDir) {
        if (isDir) {
            return "folder";
        }
        if (fileType === "php") {
            return "code-context";
        }
        if (fileType === "html") {
            return "text-html";
        }
        if (fileType === "qml") {
            return "text-x-script";
        }
        if (fileType === "css") {
            return "format-text-code";
        }
        if (fileType === "react") {
            return "code-function";
        }
        if (fileType === "package") {
            return "package-x-generic";
        }
        if (fileType === "json") {
            return "application-json";
        }
        return "text-x-script";
    }

    function diagnosticColor(severity) {
        if (severity === "warning") {
            return "#f7a072";
        }
        if (severity === "error") {
            return "#bf616a";
        }
        return Kirigami.Theme.disabledTextColor;
    }

    // Visual treatment of degraded data.
    readonly property color warningColor: "#f7a072"
    readonly property color damageColor: "#bf616a"
    readonly property var sqlRelationVerbs: ({
        "references": true, "referenced by": true, "reads": true, "read by": true,
        "writes": true, "written by": true, "executes": true, "executed by": true,
        "fires on": true, "trigger": true, "indexes": true, "indexed by": true,
        "calls": true, "called by": true
    })

    // SQL relations carry a verb (reads / writes / references ...); other languages just call.
    function relationLabel(entry) {
        if ((project.selectedFileData.language || "") !== "sql" || !entry || !entry.detail) {
            return ""
        }
        return sqlRelationVerbs[entry.detail] ? entry.detail : ""
    }

    // A link, dependency or class that resolves nowhere.
    function isBrokenEntry(entry) {
        return !!entry && (entry.exists === false || String(entry.type || "").indexOf("missing") >= 0)
    }

    // "damaged": a repaired syntax error lies inside the symbol; "uncertain": reduced confidence.
    function symbolHealth(symbol) {
        if (!symbol) {
            return "ok"
        }
        var damaged = project.selectedFileData.analysisDamagedLines || []
        var first = symbol.line || 0
        var last = symbol.endLine || first
        for (var i = 0; i < damaged.length; ++i) {
            if (damaged[i] >= first && damaged[i] <= last) {
                return "damaged"
            }
        }
        if (symbol.confidence && symbol.confidence !== "high") {
            return "uncertain"
        }
        return "ok"
    }

    function symbolHealthTip(symbol) {
        var health = symbolHealth(symbol)
        if (health === "damaged") {
            return "A syntax error lies inside this symbol; LumenCode repaired around it, so its members may be incomplete."
        }
        if (health === "uncertain") {
            return "Lower confidence (" + symbol.confidence + "): recovered by the heuristic parser."
        }
        return ""
    }

    component EntryButton: Button {
        property bool broken: false
        icon.name: broken ? "dialog-warning-symbolic" : ""
        icon.color: root.warningColor
        palette.buttonText: broken ? root.warningColor : Kirigami.Theme.textColor
    }

    component HealthMark: Label {
        property var symbol: null
        readonly property string health: root.symbolHealth(symbol)
        visible: health !== "ok"
        text: "\u26A0"
        color: health === "damaged" ? root.damageColor : root.warningColor
        font.pointSize: root.compactSmallFontSize
        HoverHandler {
            id: healthHover
        }
        ToolTip.visible: healthHover.hovered && health !== "ok"
        ToolTip.text: root.symbolHealthTip(symbol)
    }

    function snippetRelativePath(path) {
        if (!path) {
            return "";
        }
        if (!project.rootPath || path.indexOf(project.rootPath) !== 0) {
            return path;
        }

        var relative = path.slice(project.rootPath.length);
        if (!relative || relative.length === 0) {
            return "/";
        }
        if (relative.charAt(0) !== "/") {
            relative = "/" + relative;
        }
        return relative;
    }

    // Requirements are dependencies rather than source-language symbols, but
    // they are still useful line-addressable navigation items. Keep this UI
    // projection here so the analysis model keeps that semantic distinction.
    function requirementsNavigationItems() {
        var items = project.selectedFileData.dependencies || []
        return items.filter(function(item) {
            return item.type === "requirement" || item.type === "include"
        })
    }

    // In a requirements file, the middle-pane item is the active detail
    // context. With no such selection, retain the useful file-wide overview.
    function requirementsDetailItems() {
        var selected = project.selectedSymbol || {}
        if ((project.selectedFileData.language || "") === "requirements"
                && (selected.type === "requirement" || selected.type === "include")) {
            return [selected]
        }
        return project.selectedFileData.dependencies || []
    }

    function hasRequirementsDetailSelection() {
        var selected = project.selectedSymbol || {}
        return (project.selectedFileData.language || "") === "requirements"
                && (selected.type === "requirement" || selected.type === "include")
    }

    function openProject(path) {
        if (!path || path === "") {
            return;
        }
        draftRootPath = path
        project.setRootPath(path)
        projectLoaded = true
        pageStack.clear()
        pageStack.push(explorerPageComponent)
    }

    function goToPicker() {
        projectLoaded = false
        pageStack.clear()
        pageStack.push(pickerPageComponent)
    }

    Component {
        id: pickerPageComponent

        Kirigami.Page {
            title: "Open Project"

            ColumnLayout {
                anchors.centerIn: parent
                width: Math.min(parent.width - Kirigami.Units.gridUnit * 4, Kirigami.Units.gridUnit * 24)
                spacing: root.compactSpacing

                Kirigami.Heading {
                    Layout.fillWidth: true
                    text: "LumenCode"
                    level: 1
                    horizontalAlignment: Text.AlignHCenter
                }

                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    horizontalAlignment: Text.AlignHCenter
                    color: Kirigami.Theme.disabledTextColor
                    font.pointSize: root.compactFontSize
                    text: "Choose a project folder to open the structural explorer."
                }

                TextField {
                    Layout.fillWidth: true
                    font.pointSize: root.compactFontSize
                    text: root.draftRootPath
                    placeholderText: "/path/to/project"
                    onTextChanged: root.draftRootPath = text
                }

                RowLayout {
                    Layout.alignment: Qt.AlignHCenter
                    spacing: root.compactSpacing

                    Button {
                        text: "Browse Folder"
                        font.pointSize: root.compactFontSize
                        onClicked: {
                            var path = project.pickFolder()
                            if (path && path.length > 0) {
                                root.openProject(path)
                            }
                        }
                    }

                    Button {
                        text: "Open"
                        font.pointSize: root.compactFontSize
                        enabled: root.draftRootPath.length > 0
                        onClicked: root.openProject(root.draftRootPath)
                    }
                }

            }
        }
    }

    Component {
        id: explorerPageComponent

        Kirigami.Page {
            title: "Explorer"

            Dialog {
                id: settingsDialog
                modal: true
                x: Math.round((root.width - width) / 2)
                y: Math.round((root.height - height) / 2)
                width: Math.min(root.width - Kirigami.Units.gridUnit * 6, Kirigami.Units.gridUnit * 24)
                title: "Settings"
                standardButtons: Dialog.Ok | Dialog.Cancel

                onOpened: editorCommandField.text = project.preferredEditor || ""
                onAccepted: project.preferredEditor = editorCommandField.text

                contentItem: ColumnLayout {
                    spacing: root.compactSpacing

                    Label {
                        Layout.fillWidth: true
                        text: "Preferred text editor command"
                        font.bold: true
                        font.pointSize: root.compactFontSize
                    }

                    TextField {
                        id: editorCommandField
                        Layout.fillWidth: true
                        placeholderText: "kate %f"
                        font.pointSize: root.compactFontSize
                    }

                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        color: Kirigami.Theme.disabledTextColor
                        font.pointSize: root.compactSmallFontSize
                        text: "Leave blank to use the system default. Use %f to insert the current file path."
                    }
                }
            }

            SplitView {
                anchors.fill: parent
                anchors.margins: root.compactMargin
                orientation: Qt.Vertical

                SplitView {
                    SplitView.fillWidth: true
                    SplitView.fillHeight: true
                    SplitView.preferredHeight: root.height * 0.58
                    orientation: Qt.Horizontal

                    RowLayout {
                        SplitView.fillHeight: true
                        SplitView.preferredWidth: root.width * 0.32
                        SplitView.minimumWidth: Kirigami.Units.gridUnit * 12
                        spacing: root.compactRowSpacing

                        Item {
                            Layout.fillHeight: true
                            Layout.preferredWidth: Kirigami.Units.gridUnit * 2
                            Layout.maximumWidth: Kirigami.Units.gridUnit * 2.4

                            ColumnLayout {
                                anchors.fill: parent
                                spacing: root.compactRowSpacing

                                ToolButton {
                                    Layout.alignment: Qt.AlignHCenter | Qt.AlignTop
                                    icon.name: "go-home"
                                    display: AbstractButton.IconOnly
                                    font.pointSize: root.compactSmallFontSize
                                    ToolTip.visible: hovered
                                    ToolTip.text: "Choose another project"
                                    onClicked: root.goToPicker()
                                }

                                ToolButton {
                                    Layout.alignment: Qt.AlignHCenter | Qt.AlignTop
                                    icon.name: "folder"
                                    display: AbstractButton.IconOnly
                                    font.pointSize: root.compactSmallFontSize
                                    enabled: root.hasSelectionPath
                                    ToolTip.visible: hovered
                                    ToolTip.text: "Reveal current file in file manager"
                                    onClicked: project.openCurrentInFolder()
                                }

                                ToolButton {
                                    Layout.alignment: Qt.AlignHCenter | Qt.AlignTop
                                    icon.name: "document-edit"
                                    display: AbstractButton.IconOnly
                                    font.pointSize: root.compactSmallFontSize
                                    enabled: root.hasCurrentFile
                                    ToolTip.visible: hovered
                                    ToolTip.text: "Open current file in editor"
                                    onClicked: project.openCurrentInEditor()
                                }

                                ToolButton {
                                    Layout.alignment: Qt.AlignHCenter | Qt.AlignTop
                                    icon.name: "settings-configure"
                                    display: AbstractButton.IconOnly
                                    font.pointSize: root.compactSmallFontSize
                                    enabled: true
                                    ToolTip.visible: hovered
                                    ToolTip.text: "Settings"
                                    onClicked: settingsDialog.open()
                                }

                                Item {
                                    Layout.fillHeight: true
                                }
                            }
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            spacing: root.compactRowSpacing

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: root.compactRowSpacing

                                ToolButton {
                                    icon.name: "go-previous"
                                    display: AbstractButton.IconOnly
                                    enabled: project.canGoBack
                                    ToolTip.visible: hovered
                                    ToolTip.text: "Back"
                                    onClicked: project.goBack()
                                }

                                ToolButton {
                                    icon.name: "go-next"
                                    display: AbstractButton.IconOnly
                                    enabled: project.canGoForward
                                    ToolTip.visible: hovered
                                    ToolTip.text: "Forward"
                                    onClicked: project.goForward()
                                }

                                Item { Layout.fillWidth: true }
                            }

                            TextField {
                                id: searchField
                                objectName: "searchField"
                                Layout.fillWidth: true
                                font.pointSize: root.compactSmallFontSize
                                selectByMouse: true
                                rightPadding: searchCloseButton.width + root.compactSpacing
                                enabled: project.indexStatus.state === "ready"
                                placeholderText: {
                                    var state = project.indexStatus.state
                                    return state === "ready" ? "Search symbols and files  (Ctrl+F)"
                                         : state === "building" ? "Search (index is building...)"
                                         : "Search needs the project index"
                                }
                                onTextChanged: searchDebounce.restart()
                                Keys.onEscapePressed: { text = ""; explorerList.forceActiveFocus() }
                                Keys.onReturnPressed: {
                                    if (searchResults.count > 0) {
                                        searchResults.open(searchResults.model[0])
                                    }
                                }
                                Keys.onDownPressed: searchResults.forceActiveFocus()

                                Shortcut {
                                    sequence: "Ctrl+F"
                                    onActivated: { searchField.forceActiveFocus(); searchField.selectAll() }
                                }

                                ToolButton {
                                    id: searchCloseButton
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    anchors.rightMargin: root.compactMargin
                                    icon.name: "window-close"
                                    display: AbstractButton.IconOnly
                                    visible: searchField.text.length > 0
                                    enabled: visible
                                    ToolTip.visible: hovered
                                    ToolTip.text: "Close search (Esc)"
                                    onClicked: {
                                        searchField.text = ""
                                        explorerList.forceActiveFocus()
                                    }
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                visible: searchField.text.trim().length > 0
                                spacing: root.compactRowSpacing

                                Repeater {
                                    model: [
                                        { "label": "All", "kinds": "" },
                                        { "label": "Files", "kinds": "file" },
                                        { "label": "Functions", "kinds": "function,method,constructor" },
                                        { "label": "Types", "kinds": "class,struct,interface,enum,type,trait,module,namespace,table,view" }
                                    ]

                                    delegate: ToolButton {
                                        required property var modelData
                                        text: modelData.label
                                        checkable: true
                                        checked: searchScope.kinds === modelData.kinds
                                        font.pointSize: root.compactSmallFontSize
                                        padding: 2
                                        onClicked: {
                                            searchScope.kinds = checked ? modelData.kinds : ""
                                            searchDebounce.restart()
                                        }
                                    }
                                }

                                Item {
                                    Layout.fillWidth: true
                                }
                            }

                            QtObject {
                                id: searchScope
                                property string kinds: ""
                            }

                            Timer {
                                id: searchDebounce
                                interval: 120
                                onTriggered: searchResults.model = searchField.text.trim().length > 0
                                    ? project.search(searchField.text, searchScope.kinds, 80)
                                    : []
                            }

                            Connections {
                                target: project
                                function onIndexStatusChanged() { searchDebounce.restart() }
                            }

                            Rectangle {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                visible: searchField.text.trim().length > 0
                                radius: Math.round(Kirigami.Units.smallSpacing * 0.8)
                                color: "#141b24"
                                border.width: 1
                                border.color: "#243041"

                                ListView {
                                    id: searchResults
                                    objectName: "searchResults"
                                    anchors.fill: parent
                                    anchors.margins: 1
                                    clip: true
                                    model: []
                                    currentIndex: -1
                                    keyNavigationEnabled: true

                                    function open(result) {
                                        project.openSearchResult(result)
                                    }

                                    Keys.onReturnPressed: if (currentIndex >= 0) open(model[currentIndex])
                                    Keys.onEscapePressed: { searchField.text = ""; explorerList.forceActiveFocus() }

                                    Label {
                                        anchors.centerIn: parent
                                        visible: searchResults.count === 0
                                        color: Kirigami.Theme.disabledTextColor
                                        font.pointSize: root.compactSmallFontSize
                                        text: "No matches"
                                    }

                                    delegate: ItemDelegate {
                                        required property var modelData
                                        required property int index
                                        width: ListView.view.width
                                        highlighted: ListView.isCurrentItem
                                        padding: 0
                                        implicitHeight: Kirigami.Units.gridUnit * 1.5

                                        contentItem: RowLayout {
                                            spacing: root.compactRowSpacing

                                            Label {
                                                Layout.preferredWidth: Kirigami.Units.gridUnit * 4
                                                text: modelData.kind
                                                elide: Text.ElideRight
                                                color: Kirigami.Theme.highlightColor
                                                font.pointSize: root.compactSmallFontSize
                                            }

                                            Label {
                                                Layout.fillWidth: true
                                                text: modelData.name
                                                elide: Text.ElideMiddle
                                                font.pointSize: root.compactFontSize
                                            }

                                            Label {
                                                Layout.maximumWidth: parent.width * 0.45
                                                text: modelData.kind === "file" ? modelData.path : modelData.path + ":" + modelData.line
                                                elide: Text.ElideLeft
                                                color: Kirigami.Theme.disabledTextColor
                                                font.pointSize: root.compactSmallFontSize
                                            }
                                        }

                                        onClicked: {
                                            searchResults.currentIndex = index
                                            searchResults.open(modelData)
                                        }
                                    }
                                }
                            }

                        Kirigami.AbstractCard {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            visible: searchField.text.trim().length === 0

                            contentItem: ListView {
                                id: explorerList
                                clip: true
                                model: fileModel ? fileModel.visibleEntries : []
                                property real preservedContentY: 0
                                property bool restorePending: false

                                function requestScrollRestore() {
                                    preservedContentY = contentY
                                    restorePending = true
                                }

                                function restoreScrollPosition() {
                                    if (!restorePending) {
                                        return
                                    }

                                    var maxY = Math.max(0, contentHeight - height)
                                    contentY = Math.max(0, Math.min(preservedContentY, maxY))
                                    restorePending = false
                                }

                                onModelChanged: {
                                    if (restorePending) {
                                        Qt.callLater(restoreScrollPosition)
                                    }
                                }

                                onContentHeightChanged: {
                                    if (restorePending) {
                                        Qt.callLater(restoreScrollPosition)
                                    }
                                }

                                Connections {
                                    target: fileModel ? fileModel : null

                                    function onVisibleEntriesChanged() {
                                        if (explorerList.restorePending) {
                                            Qt.callLater(explorerList.restoreScrollPosition)
                                        }
                                    }
                                }

                                delegate: ItemDelegate {
                                    required property var modelData
                                    width: ListView.view.width
                                    highlighted: modelData.path === project.selectedPath
                                    padding: 0
                                    topPadding: 0
                                    bottomPadding: 0
                                    leftPadding: 0
                                    rightPadding: 0
                                    implicitHeight: Math.max(Kirigami.Units.gridUnit * 0.95,
                                                             contentItem.implicitHeight + root.compactRowSpacing)

                                    contentItem: RowLayout {
                                        spacing: root.compactRowSpacing

                                        Item {
                                            Layout.preferredWidth: modelData.depth * root.treeIndentStep
                                            Layout.fillHeight: true
                                        }

                                        ToolButton {
                                            visible: modelData.isDir && modelData.hasChildren
                                            text: modelData.expanded ? "-" : "+"
                                            font.pointSize: root.compactSmallFontSize
                                            padding: 0
                                            implicitWidth: root.treeDisclosureWidth
                                            implicitHeight: Kirigami.Units.gridUnit * 0.9
                                            Layout.preferredWidth: root.treeDisclosureWidth
                                            onClicked: {
                                                explorerList.requestScrollRestore()
                                                fileModel.toggleExpanded(modelData.path)
                                            }
                                        }

                                        Item {
                                            visible: !modelData.isDir || !modelData.hasChildren
                                            Layout.preferredWidth: root.treeDisclosureWidth
                                            Layout.fillHeight: true
                                        }

                                        Kirigami.Icon {
                                            source: root.iconForFileType(modelData.fileType, modelData.isDir)
                                            implicitWidth: Kirigami.Units.iconSizes.small
                                            implicitHeight: Kirigami.Units.iconSizes.small
                                        }

                                        Label {
                                            Layout.fillWidth: true
                                            text: modelData.name
                                            elide: Text.ElideMiddle
                                            font.pointSize: root.compactFontSize
                                            verticalAlignment: Text.AlignVCenter
                                        }
                                    }

                                    onClicked: {
                                        project.selectPath(modelData.path)
                                        if (modelData.isDir) {
                                            explorerList.requestScrollRestore()
                                            fileModel.toggleExpanded(modelData.path)
                                        }
                                    }
                                }
                            }
                        }
                        }
                    }

                    Kirigami.AbstractCard {
                        SplitView.fillHeight: true
                        SplitView.preferredWidth: root.width * 0.34
                        SplitView.minimumWidth: Kirigami.Units.gridUnit * 10

                        contentItem: ColumnLayout {
                            spacing: root.compactSpacing

                            RowLayout {
                                Layout.fillWidth: true

                                Kirigami.Heading {
                                    text: (project.selectedFileData.language || "") === "requirements"
                                          ? "Requirements"
                                          : "Overview"
                                    level: 2
                                }

                                Item {
                                    Layout.fillWidth: true
                                }

                                BusyIndicator {
                                    visible: project.analysisInProgress
                                    running: visible
                                    implicitWidth: Kirigami.Units.iconSizes.smallMedium
                                    implicitHeight: Kirigami.Units.iconSizes.smallMedium
                                }
                            }

                            Label {
                                text: project.selectedFileData.fileName || "No selection"
                                font.bold: true
                                elide: Text.ElideMiddle
                                font.pointSize: root.compactFontSize
                            }

                            Label {
                                text: project.selectedFileData.summary || "Select a file to inspect its structure."
                                color: Kirigami.Theme.disabledTextColor
                                wrapMode: Text.WordWrap
                                font.pointSize: root.compactSmallFontSize
                            }

                            Label {
                                visible: project.analysisInProgress
                                text: "Analysis in progress. Symbols and relationships will appear when ready."
                                color: Kirigami.Theme.disabledTextColor
                                wrapMode: Text.WordWrap
                                font.pointSize: root.compactSmallFontSize
                            }

                            Repeater {
                                model: project.selectedFileData.analysisNotices || []

                                delegate: Label {
                                    required property var modelData
                                    Layout.fillWidth: true
                                    wrapMode: Text.WordWrap
                                    color: root.diagnosticColor(modelData.severity)
                                    font.pointSize: root.compactSmallFontSize
                                    text: (modelData.severity ? modelData.severity.toUpperCase() + ": " : "")
                                          + (modelData.message || "")
                                }
                            }

                            Label {
                                visible: project.selectedFileData.path
                                text: project.selectedRelativePath || ""
                                color: Kirigami.Theme.disabledTextColor
                                elide: Text.ElideMiddle
                                font.pointSize: root.compactSmallFontSize
                            }

                            ListView {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                visible: (project.selectedFileData.language || "") !== "requirements"
                                clip: true
                                spacing: root.compactSpacing
                                model: project.selectedFileData.symbols || []

                                delegate: Kirigami.AbstractCard {
                                    required property var modelData
                                    width: ListView.view.width
                                    onClicked: project.selectSymbolByData(modelData)
                                    hoverEnabled: true

                                    contentItem: ColumnLayout {
                                        spacing: root.compactRowSpacing

                                        Rectangle {
                                            Layout.fillWidth: true
                                            radius: Math.round(Kirigami.Units.smallSpacing * 0.8)
                                            color: parentCard.hovered ? "#1a2330" : "transparent"
                                            border.width: 1
                                            border.color: parentCard.hovered ? Kirigami.Theme.highlightColor : "#243041"

                                            implicitHeight: parentRow.implicitHeight + Kirigami.Units.smallSpacing

                                            RowLayout {
                                                id: parentRow
                                                anchors.fill: parent
                                                anchors.leftMargin: Kirigami.Units.smallSpacing
                                                anchors.rightMargin: Kirigami.Units.smallSpacing
                                                spacing: root.compactRowSpacing

                                                HealthMark {
                                                    symbol: modelData
                                                }

                                                Label {
                                                    text: modelData.kind
                                                    color: Kirigami.Theme.highlightColor
                                                    font.pointSize: root.compactSmallFontSize
                                                }

                                                Label {
                                                    Layout.fillWidth: true
                                                    text: modelData.name
                                                    font.bold: true
                                                    elide: Text.ElideMiddle
                                                    font.pointSize: root.compactFontSize
                                                }

                                                Label {
                                                    text: "L" + modelData.line
                                                    color: Kirigami.Theme.disabledTextColor
                                                    font.pointSize: root.compactSmallFontSize
                                                }

                                                Label {
                                                    text: ">"
                                                    color: Kirigami.Theme.disabledTextColor
                                                    font.pointSize: root.compactFontSize
                                                    opacity: parentCard.hovered ? 1.0 : 0.7
                                                }
                                            }
                                        }

                                    }

                                    id: parentCard
                                }
                            }

                            ListView {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                visible: (project.selectedFileData.language || "") === "requirements"
                                clip: true
                                spacing: root.compactSpacing
                                model: root.requirementsNavigationItems()

                                delegate: Kirigami.AbstractCard {
                                    required property var modelData
                                    width: ListView.view.width
                                    onClicked: project.selectSymbolByData(modelData)
                                    hoverEnabled: true

                                    contentItem: ColumnLayout {
                                        spacing: root.compactRowSpacing

                                        Rectangle {
                                            Layout.fillWidth: true
                                            radius: Math.round(Kirigami.Units.smallSpacing * 0.8)
                                            color: requirementCard.hovered ? "#1a2330" : "transparent"
                                            border.width: 1
                                            border.color: requirementCard.hovered ? Kirigami.Theme.highlightColor : "#243041"
                                            implicitHeight: requirementRow.implicitHeight + Kirigami.Units.smallSpacing

                                            RowLayout {
                                                id: requirementRow
                                                anchors.fill: parent
                                                anchors.leftMargin: Kirigami.Units.smallSpacing
                                                anchors.rightMargin: Kirigami.Units.smallSpacing
                                                spacing: root.compactRowSpacing

                                                Label {
                                                    text: modelData.type === "include" ? "include" : "requirement"
                                                    color: Kirigami.Theme.highlightColor
                                                    font.pointSize: root.compactSmallFontSize
                                                }

                                                Label {
                                                    Layout.fillWidth: true
                                                    text: modelData.label || modelData.target || "requirement"
                                                    font.bold: true
                                                    elide: Text.ElideMiddle
                                                    font.pointSize: root.compactFontSize
                                                }

                                                Label {
                                                    visible: !!modelData.usedByCount
                                                    text: modelData.usedByCount + " import" + (modelData.usedByCount === 1 ? "" : "s")
                                                    color: Kirigami.Theme.disabledTextColor
                                                    font.pointSize: root.compactSmallFontSize
                                                }

                                                Label {
                                                    text: "L" + modelData.line
                                                    color: Kirigami.Theme.disabledTextColor
                                                    font.pointSize: root.compactSmallFontSize
                                                }

                                                Label {
                                                    text: ">"
                                                    color: Kirigami.Theme.disabledTextColor
                                                    font.pointSize: root.compactFontSize
                                                    opacity: requirementCard.hovered ? 1.0 : 0.7
                                                }
                                            }
                                        }

                                        Label {
                                            visible: !!modelData.sourcePath
                                                     && modelData.sourcePath !== project.selectedFileData.path
                                            Layout.fillWidth: true
                                            text: root.snippetRelativePath(modelData.sourcePath)
                                            color: Kirigami.Theme.disabledTextColor
                                            elide: Text.ElideMiddle
                                            font.pointSize: root.compactSmallFontSize
                                        }
                                    }

                                    id: requirementCard
                                }
                            }
                        }
                    }

                    Kirigami.AbstractCard {
                        SplitView.fillHeight: true
                        SplitView.preferredWidth: root.width * 0.34
                        SplitView.minimumWidth: Kirigami.Units.gridUnit * 10

                        contentItem: ScrollView {
                            id: detailScroll
                            clip: true
                            contentWidth: detailScroll.availableWidth
                            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

                            ColumnLayout {
                                width: detailScroll.availableWidth
                                spacing: root.compactSpacing

                                Kirigami.Heading {
                                    text: "Detail"
                                    level: 2
                                }

                                Text {
                                    visible: !root.hasDetailPaneContent
                                    width: detailScroll.availableWidth
                                    Layout.fillWidth: true
                                    wrapMode: Text.WordWrap
                                    textFormat: Text.PlainText
                                    color: Kirigami.Theme.disabledTextColor
                                    font: Kirigami.Theme.smallFont
                                    text: "Select a symbol, dependency, route, or related file to inspect it here."
                                }

                                Label {
                                    visible: !!project.selectedSymbol.name
                                    text: project.selectedSymbol.kind ? project.selectedSymbol.kind + ": " + project.selectedSymbol.name : ""
                                    font.bold: true
                                    wrapMode: Text.WordWrap
                                    font.pointSize: root.compactFontSize
                                }

                                Label {
                                    visible: !!project.selectedSymbol.detail
                                    text: project.selectedSymbol.detail || ""
                                    color: Kirigami.Theme.disabledTextColor
                                    wrapMode: Text.WordWrap
                                    font.pointSize: root.compactSmallFontSize
                                }

                                Repeater {
                                    model: project.selectedSymbolMembers || []

                                    delegate: Button {
                                        required property var modelData
                                        width: parent.width
                                        text: (modelData.kind || "symbol")
                                              + ": " + (modelData.name || "")
                                              + (modelData.line ? " (L" + modelData.line + ")" : "")
                                        font.pointSize: root.compactSmallFontSize
                                        onClicked: {
                                            project.selectSymbolByData(modelData)
                                        }
                                    }
                                }

                                Kirigami.Separator {
                                    visible: (project.selectedSymbol.calls || []).length > 0
                                    Layout.fillWidth: true
                                }

                                Kirigami.Heading {
                                    visible: (project.selectedSymbol.calls || []).length > 0
                                    text: "Calls"
                                    level: 3
                                }

                                Repeater {
                                    model: project.selectedSymbol.calls || []

                                    delegate: EntryButton {
                                        required property var modelData
                                        width: parent.width
                                        text: (root.relationLabel(modelData) ? root.relationLabel(modelData) + "  " : "")
                                              + (modelData.kind || "symbol") + ": "
                                              + (modelData.name || "")
                                              + (modelData.line ? " (L" + modelData.line + ")" : "")
                                        font.pointSize: root.compactSmallFontSize
                                        enabled: !!modelData.snippet || !!modelData.path
                                        onClicked: {
                                            project.selectSymbolByData({
                                                "kind": modelData.kind || "symbol",
                                                "name": modelData.name || "",
                                                "path": modelData.path || "",
                                                "language": modelData.language || "",
                                                "sourcePath": modelData.path || "",
                                                "sourceLanguage": modelData.language || "",
                                                "line": modelData.line || 0,
                                                "snippet": modelData.snippet || "",
                                                "snippetKind": modelData.snippetKind || "",
                                                "diagnosticsMode": modelData.diagnosticsMode || "",
                                                "detail": modelData.detail || "call"
                                            })
                                        }
                                    }
                                }

                                Kirigami.Separator {
                                    visible: (project.selectedSymbol.calledBy || []).length > 0
                                    Layout.fillWidth: true
                                }

                                Kirigami.Heading {
                                    visible: (project.selectedSymbol.calledBy || []).length > 0
                                    text: "Called By"
                                    level: 3
                                }

                                Repeater {
                                    model: project.selectedSymbol.calledBy || []

                                    delegate: EntryButton {
                                        required property var modelData
                                        width: parent.width
                                        text: (root.relationLabel(modelData) ? root.relationLabel(modelData) + "  " : "")
                                              + (modelData.kind || "symbol") + ": "
                                              + (modelData.name || "")
                                              + (modelData.line ? " (L" + modelData.line + ")" : "")
                                        font.pointSize: root.compactSmallFontSize
                                        enabled: !!modelData.snippet || !!modelData.path
                                        onClicked: {
                                            project.selectSymbolByData({
                                                "kind": modelData.kind || "symbol",
                                                "name": modelData.name || "",
                                                "path": modelData.path || "",
                                                "language": modelData.language || "",
                                                "sourcePath": modelData.path || "",
                                                "sourceLanguage": modelData.language || "",
                                                "line": modelData.line || 0,
                                                "snippet": modelData.snippet || "",
                                                "snippetKind": modelData.snippetKind || "",
                                                "diagnosticsMode": modelData.diagnosticsMode || "",
                                                "detail": modelData.detail || "caller"
                                            })
                                        }
                                    }
                                }

                                Kirigami.Separator {
                                    visible: (project.selectedSymbol.parameters || []).length > 0
                                             || (project.selectedSymbol.returns || []).length > 0
                                    Layout.fillWidth: true
                                }

                                Kirigami.Heading {
                                    visible: (project.selectedSymbol.parameters || []).length > 0
                                    text: "Parameters"
                                    level: 3
                                }

                                Repeater {
                                    model: project.selectedSymbol.parameters || []

                                    delegate: Label {
                                        required property var modelData
                                        Layout.fillWidth: true
                                        wrapMode: Text.WordWrap
                                        font.pointSize: root.compactSmallFontSize
                                        color: Kirigami.Theme.disabledTextColor
                                        text: (modelData.name || "")
                                              + ((modelData.type || "") ? ": " + modelData.type : "")
                                    }
                                }

                                Kirigami.Heading {
                                    visible: (project.selectedSymbol.returns || []).length > 0
                                    text: "Returns"
                                    level: 3
                                }

                                Repeater {
                                    model: project.selectedSymbol.returns || []

                                    delegate: Label {
                                        required property var modelData
                                        Layout.fillWidth: true
                                        wrapMode: Text.WordWrap
                                        font.pointSize: root.compactSmallFontSize
                                        color: Kirigami.Theme.disabledTextColor
                                        text: modelData.text || ""
                                    }
                                }

                                Kirigami.Separator {
                                    visible: root.requirementsDetailItems().length > 0
                                    Layout.fillWidth: true
                                }

                                Kirigami.Heading {
                                    visible: root.requirementsDetailItems().length > 0
                                    text: root.hasRequirementsDetailSelection() ? "Selected requirement" : "Dependencies"
                                    level: 3
                                }

                                Repeater {
                                    model: root.requirementsDetailItems()

                                    delegate: EntryButton {
                                        required property var modelData
                                        broken: root.isBrokenEntry(modelData)
                                        width: parent.width
                                        text: modelData.type + ": " + modelData.label + (modelData.line ? " (L" + modelData.line + ")" : "")
                                              + (modelData.usedByCount ? " · " + modelData.usedByCount + " project import" + (modelData.usedByCount === 1 ? "" : "s") : "")
                                        font.pointSize: root.compactSmallFontSize
                                        enabled: !!modelData.snippet || (!!modelData.path && modelData.exists)
                                        onClicked: {
                                            if (modelData.snippet) {
                                                project.selectSymbolByData({
                                                    "kind": "dependency",
                                                    "type": modelData.type || "",
                                                    "name": modelData.label || modelData.target || "",
                                                    "sourcePath": modelData.sourcePath || project.selectedFileData.path || "",
                                                    "sourceLanguage": modelData.sourceLanguage || project.selectedFileData.language || "",
                                                    "line": modelData.line || 0,
                                                    "snippet": modelData.snippet || "",
                                                    "snippetKind": modelData.snippetKind || "",
                                                    "diagnosticsMode": modelData.diagnosticsMode || "",
                                                    "skipDiagnostics": modelData.skipDiagnostics || false,
                                                    "detail": modelData.detail || (modelData.type ? modelData.type + " dependency" : "dependency")
                                                })
                                            } else if (modelData.path && modelData.exists) {
                                                project.selectPath(modelData.path)
                                            }
                                        }
                                    }
                                }

                                Repeater {
                                    model: root.requirementsDetailItems()

                                    delegate: ColumnLayout {
                                        required property var modelData
                                        visible: (modelData.usedBy || []).length > 0
                                        width: parent.width

                                        Kirigami.Separator {
                                            Layout.fillWidth: true
                                        }

                                        Label {
                                            text: "Python imports matching " + (modelData.label || modelData.target || "requirement")
                                            color: Kirigami.Theme.disabledTextColor
                                            font.pointSize: root.compactSmallFontSize
                                        }

                                        Repeater {
                                            model: modelData.usedBy || []
                                            delegate: EntryButton {
                                                required property var modelData
                                                width: parent.width
                                                text: (modelData.label || modelData.name || "Python file")
                                                      + (modelData.line ? " (L" + modelData.line + ")" : "")
                                                font.pointSize: root.compactSmallFontSize
                                                onClicked: project.selectSymbolByData(modelData)
                                            }
                                        }
                                    }
                                }

                                Label {
                                    visible: root.hasRequirementsDetailSelection()
                                             && project.selectedSymbol.type === "requirement"
                                             && (project.selectedSymbol.usedBy || []).length === 0
                                    Layout.fillWidth: true
                                    wrapMode: Text.WordWrap
                                    text: "No direct Python import of "
                                          + (project.selectedSymbol.label || project.selectedSymbol.target || "this requirement")
                                          + " was found in this project. It may still be a build, optional, dynamic, or transitive dependency."
                                    color: Kirigami.Theme.disabledTextColor
                                    font.pointSize: root.compactSmallFontSize
                                }

                                Kirigami.Separator {
                                    visible: (project.selectedFileData.routes || []).length > 0
                                    Layout.fillWidth: true
                                }

                                Kirigami.Heading {
                                    visible: (project.selectedFileData.routes || []).length > 0
                                    text: "Routes"
                                    level: 3
                                }

                                Repeater {
                                    model: project.selectedFileData.routes || []

                                    delegate: Button {
                                        required property var modelData
                                        width: parent.width
                                        text: (modelData.method || "ROUTE") + " "
                                              + (modelData.path || "")
                                              + (modelData.line ? " (L" + modelData.line + ")" : "")
                                        font.pointSize: root.compactSmallFontSize
                                        onClicked: {
                                            project.selectSymbolByData({
                                                "kind": "route",
                                                "name": modelData.label || ((modelData.method || "ROUTE") + " " + (modelData.path || "")),
                                                "sourcePath": project.selectedFileData.path || "",
                                                "sourceLanguage": project.selectedFileData.language || "",
                                                "line": modelData.line || 0,
                                                "snippet": modelData.snippet || "",
                                                "snippetKind": modelData.snippetKind || "",
                                                "diagnosticsMode": modelData.diagnosticsMode || "",
                                                "skipDiagnostics": modelData.skipDiagnostics || false,
                                                "detail": modelData.detail || "route"
                                            })
                                        }
                                    }
                                }

                                Kirigami.Separator {
                                    visible: (project.selectedFileData.relatedFiles || []).length > 0
                                    Layout.fillWidth: true
                                }

                                Kirigami.Heading {
                                    visible: (project.selectedFileData.relatedFiles || []).length > 0
                                    text: "Related Files"
                                    level: 3
                                }

                                Repeater {
                                    model: project.selectedFileData.relatedFiles || []

                                    delegate: EntryButton {
                                        required property var modelData
                                        broken: root.isBrokenEntry(modelData)
                                        width: parent.width
                                        text: modelData.type + ": " + modelData.label
                                        font.pointSize: root.compactSmallFontSize
                                        onClicked: {
                                            if (modelData.path && modelData.exists) {
                                                project.selectPath(modelData.path)
                                            }
                                        }
                                    }
                                }

                                Kirigami.Separator {
                                    visible: !!project.selectedFileData.packageSummary
                                             && (!!project.selectedFileData.packageSummary.name
                                                 || (project.selectedFileData.packageSummary.dependencies || []).length > 0)
                                    Layout.fillWidth: true
                                }

                                Kirigami.Heading {
                                    visible: !!project.selectedFileData.packageSummary
                                             && (!!project.selectedFileData.packageSummary.name
                                                 || (project.selectedFileData.packageSummary.dependencies || []).length > 0)
                                    text: "Package"
                                    level: 3
                                }

                                Label {
                                    visible: !!project.selectedFileData.packageSummary && !!project.selectedFileData.packageSummary.name
                                    text: (project.selectedFileData.packageSummary.name || "")
                                          + (project.selectedFileData.packageSummary.version ? "@" + project.selectedFileData.packageSummary.version : "")
                                    Layout.fillWidth: true
                                    wrapMode: Text.WordWrap
                                    font.pointSize: root.compactFontSize
                                }

                                Label {
                                    visible: !!project.selectedFileData.packageSummary && !!project.selectedFileData.packageSummary.main
                                    text: "Main: " + ((project.selectedFileData.packageSummary && project.selectedFileData.packageSummary.main)
                                                      ? project.selectedFileData.packageSummary.main : "")
                                    Layout.fillWidth: true
                                    color: Kirigami.Theme.disabledTextColor
                                    wrapMode: Text.WordWrap
                                    font.pointSize: root.compactSmallFontSize
                                }

                                Label {
                                    visible: !!project.selectedFileData.packageSummary
                                             && (project.selectedFileData.packageSummary.dependencies || []).length > 0
                                    text: "Dependencies: "
                                          + ((project.selectedFileData.packageSummary && project.selectedFileData.packageSummary.dependencies)
                                             ? project.selectedFileData.packageSummary.dependencies.length : 0)
                                    color: Kirigami.Theme.disabledTextColor
                                    font.pointSize: root.compactSmallFontSize
                                }

                                Repeater {
                                    model: project.selectedFileData.packageSummary && project.selectedFileData.packageSummary.scripts
                                           ? Object.keys(project.selectedFileData.packageSummary.scripts)
                                           : []

                                    delegate: ColumnLayout {
                                        required property string modelData
                                        width: parent.width

                                        Label {
                                            text: "script: " + modelData
                                            color: Kirigami.Theme.highlightColor
                                            font.pointSize: root.compactSmallFontSize
                                        }

                                        Label {
                                            Layout.fillWidth: true
                                            text: (project.selectedFileData.packageSummary
                                                   && project.selectedFileData.packageSummary.scripts
                                                   && project.selectedFileData.packageSummary.scripts[modelData])
                                                  ? project.selectedFileData.packageSummary.scripts[modelData]
                                                  : ""
                                            wrapMode: Text.WordWrap
                                            color: Kirigami.Theme.disabledTextColor
                                            font.pointSize: root.compactSmallFontSize
                                        }
                                    }
                                }

                                Kirigami.Separator {
                                    visible: (project.selectedFileData.quickLinks || []).length > 0
                                    Layout.fillWidth: true
                                }

                                Kirigami.Heading {
                                    visible: (project.selectedFileData.quickLinks || []).length > 0
                                    text: "Quick Links"
                                    level: 3
                                }

                                Repeater {
                                    model: project.selectedFileData.quickLinks || []

                                    delegate: EntryButton {
                                        required property var modelData
                                        broken: root.isBrokenEntry(modelData)
                                        width: parent.width
                                        text: modelData.type + ": " + modelData.label + (modelData.exists ? "" : " (missing)")
                                        font.pointSize: root.compactSmallFontSize
                                        onClicked: {
                                            project.selectSymbolByData({
                                                "kind": "quick-link",
                                                "name": modelData.label || modelData.target || "",
                                                "sourcePath": project.selectedFileData.path || "",
                                                "sourceLanguage": project.selectedFileData.language || "",
                                                "line": modelData.line || 0,
                                                "snippet": modelData.snippet || "",
                                                "detail": modelData.detail || (modelData.exists ? "linked asset" : "missing linked asset")
                                            })
                                        }
                                    }
                                }

                                Kirigami.Separator {
                                    visible: !!project.selectedFileData.cssSummary
                                               && ((project.selectedFileData.cssSummary.usedClasses || []).length > 0
                                                   || (project.selectedFileData.cssSummary.availableClasses || []).length > 0)
                                    Layout.fillWidth: true
                                }

                                Kirigami.Heading {
                                    visible: !!project.selectedFileData.cssSummary
                                             && (project.selectedFileData.cssSummary.usedClasses || []).length > 0
                                    text: "CSS Classes"
                                    level: 3
                                }

                                Label {
                                    visible: !!project.selectedFileData.cssSummary
                                             && (project.selectedFileData.cssSummary.matchedClasses || []).length > 0
                                    Layout.fillWidth: true
                                    font.pointSize: root.compactSmallFontSize
                                    text: "Matched"
                                }

                                Repeater {
                                    model: project.selectedFileData.cssSummary
                                           ? (project.selectedFileData.cssSummary.matchedClasses || [])
                                           : []

                                    delegate: ColumnLayout {
                                        required property var modelData
                                        width: parent.width
                                        spacing: 1

                                        Button {
                                            Layout.fillWidth: true
                                            text: modelData.name + (modelData.line ? " (L" + modelData.line + ")" : "")
                                            font.pointSize: root.compactSmallFontSize
                                            onClicked: project.selectSymbolByData({
                                                "kind": modelData.kind || "class",
                                                "name": modelData.name || "",
                                                "path": modelData.path || "",
                                                "language": modelData.language || "css",
                                                "line": modelData.line || 0,
                                                "snippet": modelData.snippet || "",
                                                "detail": "CSS class"
                                            })
                                        }

                                        Label {
                                            Layout.fillWidth: true
                                            text: modelData.snippet || ""
                                            color: Kirigami.Theme.disabledTextColor
                                            elide: Text.ElideRight
                                            font.family: "monospace"
                                            font.pointSize: root.compactSmallFontSize
                                        }
                                    }
                                }

                                Label {
                                    visible: !!project.selectedFileData.cssSummary
                                             && (project.selectedFileData.cssSummary.missingClasses || []).length > 0
                                    Layout.fillWidth: true
                                    color: "#f7a072"
                                    font.pointSize: root.compactSmallFontSize
                                    text: "Missing"
                                }

                                Repeater {
                                    model: project.selectedFileData.cssSummary
                                           ? (project.selectedFileData.cssSummary.missingClasses || [])
                                           : []

                                    delegate: ColumnLayout {
                                        required property var modelData
                                        width: parent.width
                                        spacing: 1

                                        EntryButton {
                                            Layout.fillWidth: true
                                            broken: true
                                            text: modelData.name
                                            font.pointSize: root.compactSmallFontSize
                                            onClicked: project.selectSymbolByData({
                                                "kind": modelData.kind || "class",
                                                "name": modelData.name || "",
                                                "path": modelData.path || "",
                                                "language": modelData.language || "css",
                                                "line": modelData.line || 0,
                                                "snippet": modelData.snippet || "",
                                                "detail": modelData.language === "html"
                                                          ? "HTML class usage"
                                                          : "Missing CSS class"
                                            })
                                        }

                                        Label {
                                            Layout.fillWidth: true
                                            text: modelData.snippet || ""
                                            color: Kirigami.Theme.disabledTextColor
                                            elide: Text.ElideRight
                                            font.family: "monospace"
                                            font.pointSize: root.compactSmallFontSize
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                Kirigami.AbstractCard {
                    SplitView.fillWidth: true
                    SplitView.preferredHeight: root.height * 0.22
                    SplitView.minimumHeight: Kirigami.Units.gridUnit * 6

                    contentItem: ColumnLayout {
                        spacing: root.compactSpacing

                        FontMetrics {
                            id: codeMetrics
                            font.family: "monospace"
                            font.pointSize: root.compactSmallFontSize
                        }

                        RowLayout {
                            Layout.fillWidth: true

                            Kirigami.Heading {
                                text: "Source"
                                level: 2
                            }

                            Label {
                                Layout.fillWidth: true
                                text: project.selectedSnippet.path
                                      ? root.snippetRelativePath(project.selectedSnippet.path)
                                        + (project.selectedSnippet.name
                                           ? "  " + ((project.selectedSnippet.kind || "snippet") + ": " + project.selectedSnippet.name)
                                           : "")
                                      : "No snippet selected"
                                color: Kirigami.Theme.disabledTextColor
                                elide: Text.ElideMiddle
                                horizontalAlignment: Text.AlignRight
                                font.pointSize: root.compactSmallFontSize
                            }

                            Label {
                                visible: !!project.selectedSnippet.detail
                                text: project.selectedSnippet.detail || ""
                                color: Kirigami.Theme.disabledTextColor
                                elide: Text.ElideRight
                                font.pointSize: root.compactSmallFontSize
                            }

                            Label {
                                visible: !!project.selectedSnippet.isTruncated
                                text: "preview"
                                color: "#f7a072"
                                font.pointSize: root.compactSmallFontSize
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            visible: !!project.selectedSnippet.path

                            Item {
                                Layout.fillWidth: true
                            }

                            Label {
                                visible: !!project.selectedSnippet.line
                                text: "L" + project.selectedSnippet.line
                                color: Kirigami.Theme.highlightColor
                                font.pointSize: root.compactSmallFontSize
                            }

                            Label {
                                visible: !!project.selectedSnippet.language
                                text: project.selectedSnippet.language
                                color: Kirigami.Theme.disabledTextColor
                                font.pointSize: root.compactSmallFontSize
                            }
                        }

                        Label {
                            Layout.fillWidth: true
                            visible: (project.selectedSnippet.damagedLines || []).length > 0
                            wrapMode: Text.WordWrap
                            color: root.damageColor
                            font.pointSize: root.compactSmallFontSize
                            text: "\u26A0 Syntax problem at line(s) " + (project.selectedSnippet.damagedLines || []).join(", ")
                                  + " in this snippet. LumenCode repaired around it, so treat the analysis here as approximate."
                        }

                        Repeater {
                            model: project.selectedSnippet.diagnostics || []

                            delegate: Label {
                                required property var modelData
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                color: root.diagnosticColor(modelData.severity)
                                font.pointSize: root.compactSmallFontSize
                                text: (modelData.severity ? modelData.severity.toUpperCase() + ": " : "")
                                      + modelData.message
                                      + (modelData.line ? " (L" + modelData.line
                                                         + (modelData.column ? ", C" + modelData.column : "")
                                                         + ")" : "")
                            }
                        }

                        ScrollView {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            clip: true

                            TextEdit {
                                readOnly: true
                                selectByMouse: true
                                persistentSelection: true
                                textFormat: TextEdit.RichText
                                text: project.selectedSnippet.displayHtml || ""
                                color: "#d8dee9"
                                selectionColor: Kirigami.Theme.highlightColor
                                selectedTextColor: "#10141b"
                                wrapMode: TextEdit.NoWrap
                                font.family: "monospace"
                                font.pointSize: root.compactSmallFontSize
                                tabStopDistance: codeMetrics.averageCharacterWidth * 2
                            }
                        }
                    }
                }
            }
        }
    }

    Component.onCompleted: {
        draftRootPath = project.lastOpenedPath() || project.rootPath
        if (typeof cliInitialPath !== "undefined" && cliInitialPath !== "") {
            root.openProject(cliInitialPath)
            if (typeof cliInitialFile !== "undefined" && cliInitialFile !== "") {
                project.selectPath(cliInitialFile)
            }
        } else if (project.restoreLastOpenedPath()) {
            projectLoaded = true
            pageStack.clear()
            pageStack.push(explorerPageComponent)
        } else {
            goToPicker()
        }
    }
}
