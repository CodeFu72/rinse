import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1040
    height: 700
    minimumWidth: 720
    minimumHeight: 460
    visible: true
    title: "Rinse"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property color panel: theme.colors.lighter_background || Qt.darker(theme.background, theme.light ? 1.04 : 1.25)
    // Softer text, from the foreground, so it reads on every theme.
    readonly property color muted: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.62)
    readonly property color warning: theme.colors.red || "#e5534b"
    property bool findOpen: false
    property bool replaceOpen: false
    property string status: ""
    // The window's own keys rest while a dialog has the keyboard.
    readonly property bool dialogOpen: taskDialog.active || aiDialog.opened || help.opened
    // Undo and paste belong to whichever field is being typed in.
    readonly property bool inField: findField.activeFocus || replaceField.activeFocus || toolFilter.activeFocus

    // The marks follow the theme: hidden characters in its red, matches in its accent.
    Binding { target: backend; property: "hiddenColor"; value: Qt.alpha(win.warning, 0.5) }
    Binding { target: backend; property: "matchColor"; value: Qt.alpha(theme.accent, 0.38) }

    Component.onCompleted: {
        backend.attach(editor.textDocument)
        editor.forceActiveFocus()
    }

    function say(message) {
        status = message
        statusTimer.restart()
    }

    function runTool(id, label) {
        const hiddenBefore = backend.hidden
        // Noted first: the edit collapses the editor's selection.
        const hadSelection = editor.selectionStart !== editor.selectionEnd
        const result = backend.applyTool(id, editor.selectionStart, editor.selectionEnd)
        if (result.error) {
            say(result.error)
            return
        }
        if (!result.changed) {
            say(qsTr("%1: nothing to change").arg(label))
            return
        }
        if (hadSelection)
            editor.select(result.start, result.end)
        const removed = hiddenBefore - backend.hidden
        say(removed > 0 ? qsTr("%1: %Ln hidden characters removed", "", removed).arg(label)
                        : qsTr("%1: done. Ctrl+Z undoes it").arg(label))
    }

    // A sidebar row: a tool, a saved task, or an AI helper.
    function runRow(row) {
        if (row.kind === "task")
            runTask(row.index, row.label)
        else if (row.kind === "ai")
            aiDialog.begin(row.id, row.label, editor.selectionStart, editor.selectionEnd)
        else if (row.kind === "tool")
            runTool(row.id, row.label)
    }

    function runTask(index, label) {
        const hadSelection = editor.selectionStart !== editor.selectionEnd
        const result = backend.applyTask(index, editor.selectionStart, editor.selectionEnd)
        if (result.error)
            say(result.error)
        else if (!result.changed)
            say(qsTr("%1: nothing to change").arg(label))
        else {
            if (hadSelection)
                editor.select(result.start, result.end)
            say(qsTr("%1: done. Ctrl+Z undoes it").arg(label))
        }
    }

    readonly property var toolLabels: {
        const labels = {}
        for (const tool of backend.tools)
            labels[tool.id] = tool.label
        return labels
    }

    function stepLabel(step) {
        return step.op === "replace" ? qsTr("Replace “%1” with “%2”").arg(step.find || "").arg(step.replace || "")
                                     : (toolLabels[step.op] || step.op)
    }

    function describeSteps(steps) {
        return (steps || []).map(stepLabel).join(" → ")
    }

    function smartClean() { runTool("smart_clean", qsTr("Smart Clean")) }
    function compact() { runTool("compact", qsTr("Clean & Compact")) }

    function paste() {
        const end = backend.paste(editor.selectionStart, editor.selectionEnd)
        if (end < 0) {
            say(qsTr("The clipboard has no text"))
            return
        }
        editor.cursorPosition = end
        editor.forceActiveFocus()
    }

    function copyAll() {
        say(backend.copyAll() ? qsTr("Copied all the text") : qsTr("Nothing to copy yet"))
    }

    function openFind(withReplace) {
        findOpen = true
        replaceOpen = withReplace
        // From the document itself: selectedText turns non-breaking spaces into spaces.
        const picked = backend.textRange(editor.selectionStart, editor.selectionEnd)
        if (picked !== "" && picked.indexOf("\n") < 0)
            findField.text = picked
        backend.findText = findField.text
        findField.forceActiveFocus()
        findField.selectAll()
    }

    function closeFind() {
        findOpen = false
        backend.findText = ""
        editor.forceActiveFocus()
    }

    function findNext(backwards) {
        const match = backend.nextMatch(backwards ? editor.selectionStart : editor.selectionEnd, backwards)
        if (match.start !== undefined)
            editor.select(match.start, match.end)
    }

    function replaceNext() {
        if (backend.replaceOne(editor.selectionStart, editor.selectionEnd, replaceField.text) > 0)
            say(qsTr("Replaced one"))
        findNext(false)
    }

    function replaceEvery() {
        const count = backend.replaceAll(replaceField.text)
        say(count > 0 ? qsTr("Replaced %Ln", "", count) : qsTr("Nothing to replace"))
    }

    // Rinse is a text editor, so its keys all carry Ctrl and never take a
    // letter away from typing.
    Shortcut { sequence: "Ctrl+Return"; enabled: !win.dialogOpen; onActivated: win.smartClean() }
    Shortcut { sequence: "Ctrl+Shift+Return"; enabled: !win.dialogOpen; onActivated: win.compact() }
    Shortcut { sequence: "Ctrl+Shift+V"; enabled: !win.dialogOpen && !win.inField; onActivated: win.paste() }
    Shortcut { sequence: "Ctrl+Shift+C"; enabled: !win.dialogOpen; onActivated: win.copyAll() }
    Shortcut { sequence: "Ctrl+F"; enabled: !win.dialogOpen; onActivated: win.openFind(false) }
    Shortcut { sequence: "Ctrl+H"; enabled: !win.dialogOpen; onActivated: win.openFind(true) }
    Shortcut { sequence: "Ctrl+Shift+H"; enabled: !win.dialogOpen; onActivated: backend.showHidden = !backend.showHidden }
    Shortcut { sequence: "Ctrl+K"; enabled: !win.dialogOpen; onActivated: { toolFilter.forceActiveFocus(); toolFilter.selectAll() } }
    Shortcut { sequence: "Ctrl+Shift+N"; enabled: !win.dialogOpen; onActivated: taskDialog.edit(-1) }
    Shortcut {
        sequence: "Ctrl+Shift+G"
        enabled: !win.dialogOpen
        onActivated: aiDialog.begin("ai_grammar", qsTr("Fix grammar & spelling"), editor.selectionStart, editor.selectionEnd)
    }
    Shortcut { sequence: "F3"; enabled: win.findOpen; onActivated: win.findNext(false) }
    Shortcut { sequence: "Shift+F3"; enabled: win.findOpen; onActivated: win.findNext(true) }
    Shortcut { sequence: "F1"; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Ctrl+?"; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Ctrl+Q"; onActivated: Qt.quit() }
    Shortcut { sequence: "Ctrl+W"; onActivated: win.close() }
    // The editor undoes on its own while it has the keyboard; these reach it
    // from the sidebar or the find bar too.
    Shortcut { sequences: [StandardKey.Undo]; enabled: !win.dialogOpen && !win.inField; onActivated: editor.undo() }
    Shortcut { sequences: [StandardKey.Redo, "Ctrl+Shift+Z"]; enabled: !win.dialogOpen && !win.inField; onActivated: editor.redo() }

    Timer { id: statusTimer; interval: 4500; onTriggered: win.status = "" }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // ---------- toolbar: the main action, the quote setting, the clipboard ----------
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 60
                color: win.panel

                RowLayout {
                    id: toolbar
                    anchors.fill: parent
                    anchors.leftMargin: 14
                    anchors.rightMargin: 14
                    spacing: 8
                    // Measured from the controls' own sizes, which don't depend
                    // on whether the caption shows, so this can't loop.
                    readonly property bool tight: {
                        let need = quotesLabel.implicitWidth + 10 + spacing * (children.length - 1)
                        for (const child of children)
                            if (child !== quotesLabel)
                                need += child.Layout.preferredWidth > 0 ? child.Layout.preferredWidth : child.implicitWidth
                        return need > width
                    }

                    Button {
                        id: cleanButton
                        objectName: "cleanButton"
                        text: qsTr("✨ Smart Clean")
                        highlighted: true
                        focusPolicy: Qt.NoFocus
                        Material.roundedScale: theme.radius
                        onClicked: win.smartClean()
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: qsTr("Hidden characters, odd spaces, quotes, trailing spaces and extra blank lines (Ctrl+Enter)")
                        contentItem: Label {
                            text: cleanButton.text
                            font: cleanButton.font
                            color: theme.accentForeground
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                    }

                    Button {
                        text: qsTr("Compact")
                        flat: true
                        focusPolicy: Qt.NoFocus
                        Material.roundedScale: theme.radius
                        onClicked: win.compact()
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: qsTr("Smart Clean, then rejoin wrapped lines and drop blank lines (Ctrl+Shift+Enter)")
                    }

                    // In longer languages the window can run short of room:
                    // this label and the buttons on the right give way first,
                    // shortening with … rather than being cut off.
                    Label {
                        id: quotesLabel
                        visible: !toolbar.tight
                        Layout.leftMargin: 10
                        Layout.minimumWidth: 0
                        Layout.preferredWidth: implicitWidth
                        text: qsTr("Quotes")
                        color: win.muted
                        elide: Text.ElideRight
                    }

                    ComboBox {
                        id: quotes
                        objectName: "quotes"
                        Layout.preferredWidth: Math.min(260, Math.max(140, implicitContentWidth + 60))
                        focusPolicy: Qt.NoFocus
                        Material.roundedScale: theme.radius
                        textRole: "text"
                        valueRole: "value"
                        model: [
                            { value: "straight", text: qsTr("Straight \" '") },
                            { value: "curly", text: qsTr("Curly “ ”") },
                            { value: "keep", text: qsTr("Leave as is") }
                        ]
                        currentIndex: ["straight", "curly", "keep"].indexOf(backend.quoteMode)
                        onActivated: backend.quoteMode = currentValue
                    }

                    Item { Layout.fillWidth: true }

                    ToolButton {
                        Layout.minimumWidth: 56
                        Layout.preferredWidth: implicitWidth
                        text: qsTr("Paste")
                        focusPolicy: Qt.NoFocus
                        onClicked: win.paste()
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: qsTr("Paste at the cursor (Ctrl+V or Ctrl+Shift+V)")
                    }
                    ToolButton {
                        Layout.minimumWidth: 56
                        Layout.preferredWidth: implicitWidth
                        text: qsTr("Copy all")
                        focusPolicy: Qt.NoFocus
                        enabled: !backend.empty
                        onClicked: win.copyAll()
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: qsTr("Copy all the text (Ctrl+Shift+C)")
                    }
                    ToolButton {
                        objectName: "showHidden"
                        Layout.minimumWidth: 56
                        Layout.preferredWidth: implicitWidth
                        text: qsTr("Show hidden")
                        checkable: true
                        checked: backend.showHidden
                        focusPolicy: Qt.NoFocus
                        // On reads as on: the accent, and underlined.
                        Material.foreground: checked ? theme.accent : theme.foreground
                        font.underline: checked
                        onToggled: backend.showHidden = checked
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: qsTr("Mark hidden characters and odd spaces (Ctrl+Shift+H)")
                    }
                    ToolButton {
                        Layout.minimumWidth: 56
                        Layout.preferredWidth: implicitWidth
                        text: qsTr("Find")
                        focusPolicy: Qt.NoFocus
                        onClicked: win.openFind(false)
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: qsTr("Find and replace (Ctrl+F, Ctrl+H)")
                    }
                }
            }

            // ---------- the tools beside the text ----------
            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0

                Rectangle {
                    Layout.preferredWidth: 250
                    Layout.fillHeight: true
                    color: win.panel

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 10
                        anchors.topMargin: 4
                        spacing: 6

                        TextField {
                            id: toolFilter
                            objectName: "toolFilter"
                            Layout.fillWidth: true
                            placeholderText: qsTr("Find a tool (Ctrl+K)")
                            Material.roundedScale: theme.radius
                            // Enter runs the first tool or task that matches.
                            onAccepted: {
                                for (const row of toolList.model)
                                    if (row.kind !== "header") {
                                        win.runRow(row)
                                        break
                                    }
                            }
                            Keys.onEscapePressed: {
                                text = ""
                                editor.forceActiveFocus()
                            }
                        }

                        ListView {
                            id: toolList
                            objectName: "toolList"
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            clip: true
                            boundsBehavior: Flickable.StopAtBounds
                            ScrollBar.vertical: ScrollBar {}
                            // Saved tasks first, then the offline AI, then the
                            // tools by group, each group under a heading row,
                            // narrowed to what the filter matches.
                            model: {
                                const query = toolFilter.text.trim().toLowerCase()
                                const matches = (...texts) => query === "" || texts.some(t => t.toLowerCase().indexOf(query) >= 0)
                                const rows = []
                                const taskGroup = qsTr("My tasks")
                                const tasks = []
                                backend.tasks.forEach((task, index) => {
                                    if (matches(task.name, taskGroup))
                                        tasks.push({ kind: "task", index: index, id: "", label: task.name,
                                                     hint: win.describeSteps(task.steps) })
                                })
                                if (query === "" || tasks.length > 0)
                                    rows.push({ kind: "header", label: taskGroup, id: "", hint: "", add: true })
                                rows.push(...tasks)
                                const aiGroup = qsTr("AI · offline")
                                const helpers = ai.tools.filter(t => matches(t.label, t.hint, aiGroup))
                                if (helpers.length > 0)
                                    rows.push({ kind: "header", label: aiGroup, id: "", hint: "" })
                                for (const t of helpers)
                                    rows.push({ kind: "ai", id: t.id, label: t.label, hint: t.hint })
                                let group = ""
                                for (const tool of backend.tools) {
                                    if (!matches(tool.label, tool.hint, tool.group))
                                        continue
                                    if (tool.group !== group) {
                                        group = tool.group
                                        rows.push({ kind: "header", label: group, id: "", hint: "" })
                                    }
                                    rows.push({ kind: "tool", label: tool.label, id: tool.id, hint: tool.hint })
                                }
                                return rows
                            }
                            delegate: Item {
                                id: row
                                required property var modelData
                                readonly property bool header: modelData.kind === "header"
                                width: ListView.view.width
                                height: header ? 30 : 32

                                RowLayout {
                                    visible: row.header
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.leftMargin: 8
                                    anchors.bottom: parent.bottom
                                    spacing: 4

                                    Label {
                                        Layout.fillWidth: true
                                        Layout.bottomMargin: 4
                                        text: row.modelData.label
                                        color: theme.accent
                                        font.pixelSize: 11
                                        font.bold: true
                                        font.capitalization: Font.AllUppercase
                                        font.letterSpacing: 0.8
                                        elide: Text.ElideRight
                                    }
                                    ToolButton {
                                        objectName: "newTask"
                                        visible: row.modelData.add === true
                                        Layout.preferredHeight: 28
                                        Layout.preferredWidth: 28
                                        padding: 0
                                        text: "+"
                                        focusPolicy: Qt.NoFocus
                                        onClicked: taskDialog.edit(-1)
                                        ToolTip.visible: hovered
                                        ToolTip.text: qsTr("New task: chain tools into one click")
                                    }
                                }

                                Rectangle {
                                    visible: !row.header
                                    anchors.fill: parent
                                    radius: Math.min(4, theme.radius)
                                    color: hover.hovered ? Qt.alpha(theme.accent, 0.2) : "transparent"

                                    RowLayout {
                                        anchors.fill: parent
                                        anchors.leftMargin: 8
                                        anchors.rightMargin: 2
                                        spacing: 4

                                        Label {
                                            Layout.fillWidth: true
                                            text: row.modelData.label
                                            elide: Text.ElideRight
                                        }
                                        ToolButton {
                                            visible: row.modelData.kind === "task" && hover.hovered
                                            Layout.preferredHeight: 28
                                            Layout.preferredWidth: 28
                                            padding: 0
                                            text: "✎"
                                            focusPolicy: Qt.NoFocus
                                            onClicked: taskDialog.edit(row.modelData.index)
                                            ToolTip.visible: hovered
                                            ToolTip.text: qsTr("Edit task")
                                        }
                                    }

                                    HoverHandler { id: hover }
                                    TapHandler { onTapped: win.runRow(row.modelData) }
                                    ToolTip.visible: hover.hovered && row.modelData.hint !== ""
                                    ToolTip.delay: 500
                                    ToolTip.text: row.modelData.hint
                                }
                            }
                        }

                        Label {
                            Layout.fillWidth: true
                            visible: toolList.count === 0
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.Wrap
                            text: qsTr("No tool matches “%1”").arg(toolFilter.text)
                            color: win.muted
                        }

                    }
                }

                // The text.
                Item {
                    Layout.fillWidth: true
                    Layout.fillHeight: true

                    ScrollView {
                        id: scroller
                        anchors.fill: parent

                        TextArea {
                            id: editor
                            objectName: "editor"
                            textFormat: TextEdit.PlainText
                            wrapMode: TextEdit.Wrap
                            selectByMouse: true
                            persistentSelection: true
                            font.family: "monospace"
                            font.pixelSize: 15
                            leftPadding: 24
                            rightPadding: 24
                            topPadding: 20
                            bottomPadding: 20
                            background: null
                            // Pasting goes through Rinse, so a Windows line
                            // ending arrives as one line break, not two.
                            Keys.onPressed: (event) => {
                                if (event.matches(StandardKey.Paste)) {
                                    win.paste()
                                    event.accepted = true
                                }
                            }
                        }
                    }

                    // The empty state says what to do, never a blank page.
                    Column {
                        anchors.centerIn: parent
                        width: parent.width - 48
                        visible: backend.empty
                        spacing: 10

                        Label {
                            width: parent.width
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.Wrap
                            text: qsTr("Paste, rinse, copy.")
                            font.pixelSize: 26
                            color: win.muted
                        }
                        Label {
                            width: parent.width
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.Wrap
                            text: qsTr("Ctrl+V to paste · Ctrl+Enter to clean · Ctrl+Shift+C to copy it all")
                            color: win.muted
                        }
                    }
                }
            }

            // ---------- find and replace ----------
            Rectangle {
                objectName: "findBar"
                Layout.fillWidth: true
                Layout.preferredHeight: findColumn.implicitHeight + 16
                visible: win.findOpen
                color: win.panel

                ColumnLayout {
                    id: findColumn
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: 14
                    anchors.rightMargin: 14
                    spacing: 4

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6

                        TextField {
                            id: findField
                            objectName: "findField"
                            Layout.fillWidth: true
                            placeholderText: qsTr("Find")
                            Material.roundedScale: theme.radius
                            onTextChanged: backend.findText = text
                            Keys.onReturnPressed: (event) => win.findNext(event.modifiers & Qt.ShiftModifier)
                            Keys.onEnterPressed: (event) => win.findNext(event.modifiers & Qt.ShiftModifier)
                            Keys.onEscapePressed: win.closeFind()
                        }
                        ToolButton {
                            text: "Aa"
                            checkable: true
                            checked: backend.findCase
                            focusPolicy: Qt.NoFocus
                            onToggled: backend.findCase = checked
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Match case")
                        }
                        ToolButton {
                            text: "W"
                            checkable: true
                            checked: backend.findWord
                            focusPolicy: Qt.NoFocus
                            onToggled: backend.findWord = checked
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Whole words")
                        }
                        ToolButton {
                            text: ".*"
                            checkable: true
                            checked: backend.findRegex
                            focusPolicy: Qt.NoFocus
                            onToggled: backend.findRegex = checked
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Regular expression")
                        }
                        Label {
                            objectName: "matchCount"
                            Layout.preferredWidth: 150
                            elide: Text.ElideRight
                            text: backend.findError !== "" ? backend.findError
                                : findField.text === "" ? "" : qsTr("%Ln matches", "", backend.matchCount)
                            color: backend.findError !== "" ? win.warning : win.muted
                        }
                        ToolButton {
                            text: "↑"
                            focusPolicy: Qt.NoFocus
                            enabled: backend.matchCount > 0
                            onClicked: win.findNext(true)
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Previous (Shift+F3)")
                        }
                        ToolButton {
                            text: "↓"
                            focusPolicy: Qt.NoFocus
                            enabled: backend.matchCount > 0
                            onClicked: win.findNext(false)
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Next (F3)")
                        }
                        ToolButton {
                            text: win.replaceOpen ? qsTr("Hide replace") : qsTr("Replace…")
                            focusPolicy: Qt.NoFocus
                            onClicked: win.replaceOpen = !win.replaceOpen
                        }
                        ToolButton {
                            text: "✕"
                            focusPolicy: Qt.NoFocus
                            onClicked: win.closeFind()
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Close (Escape)")
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        visible: win.replaceOpen
                        spacing: 6

                        TextField {
                            id: replaceField
                            objectName: "replaceField"
                            Layout.fillWidth: true
                            placeholderText: backend.findRegex ? qsTr("Replace with ($1 for a group)") : qsTr("Replace with")
                            Material.roundedScale: theme.radius
                            Keys.onReturnPressed: win.replaceNext()
                            Keys.onEnterPressed: win.replaceNext()
                            Keys.onEscapePressed: win.closeFind()
                        }
                        Button {
                            text: qsTr("Replace")
                            flat: true
                            focusPolicy: Qt.NoFocus
                            enabled: backend.matchCount > 0
                            Material.roundedScale: theme.radius
                            onClicked: win.replaceNext()
                        }
                        Button {
                            objectName: "replaceAll"
                            text: qsTr("Replace all")
                            flat: true
                            focusPolicy: Qt.NoFocus
                            enabled: backend.matchCount > 0
                            Material.roundedScale: theme.radius
                            onClicked: win.replaceEvery()
                        }
                    }
                }
            }

            // ---------- status line ----------
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 32
                color: win.panel

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 14
                    anchors.rightMargin: 14
                    spacing: 18

                    Label {
                        objectName: "counts"
                        text: qsTr("%Ln words", "", backend.words) + "  ·  "
                              + qsTr("%Ln characters", "", backend.characters) + "  ·  "
                              + qsTr("%Ln lines", "", backend.lines)
                        color: win.muted
                    }
                    Label {
                        objectName: "hiddenCount"
                        visible: backend.hidden > 0
                        text: qsTr("%Ln hidden characters", "", backend.hidden)
                        color: win.warning
                        font.bold: true
                        TapHandler { onTapped: backend.showHidden = !backend.showHidden }
                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                    }
                    Label {
                        objectName: "status"
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignRight
                        elide: Text.ElideLeft
                        text: win.status
                    }
                    Label {
                        visible: win.status === "" && win.width > 1100
                        text: qsTr("Select text first to change only that part · F1 for keys")
                        color: win.muted
                        elide: Text.ElideRight
                    }
                }
            }
        }
    }

    Connections {
        target: backend
        function onProblem(message) { win.say(message) }
    }

    TaskDialog {
        id: taskDialog
        rightToLeft: win.rightToLeft
        onSaid: (message) => win.say(message)
    }

    AiReview {
        id: aiDialog
        rightToLeft: win.rightToLeft
        onSaid: (message) => win.say(message)
    }

    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection || theme.accent
            radius: theme.radius
        }

        ColumnLayout {
            spacing: 8
            // A popup is not an Item and doesn't inherit the window's
            // mirroring, so its content opts in.
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                text: qsTr("Keys")
                font.pixelSize: 20
                font.bold: true
                Layout.bottomMargin: 6
            }

            Repeater {
                model: [
                    { keys: "Ctrl+Enter", action: qsTr("Smart Clean") },
                    { keys: "Ctrl+Shift+Enter", action: qsTr("Clean & Compact") },
                    { keys: "Ctrl+V", action: qsTr("Paste at the cursor") },
                    { keys: "Ctrl+Shift+C", action: qsTr("Copy all the text") },
                    { keys: "Ctrl+Shift+H", action: qsTr("Show or hide hidden characters") },
                    { keys: "Ctrl+K", action: qsTr("Find a tool; Enter runs it") },
                    { keys: "Ctrl+Shift+N", action: qsTr("New task") },
                    { keys: "Ctrl+Shift+G", action: qsTr("Fix grammar with the offline AI") },
                    { keys: "Ctrl+F", action: qsTr("Find") },
                    { keys: "Ctrl+H", action: qsTr("Find and replace") },
                    { keys: "F3 / Shift+F3", action: qsTr("Next or previous match") },
                    { keys: "Ctrl+Z", action: qsTr("Undo") },
                    { keys: "Ctrl+Shift+Z", action: qsTr("Redo") },
                    { keys: "F1", action: qsTr("Show or hide the keys") },
                    { keys: "Ctrl+Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 24

                    Label {
                        Layout.preferredWidth: 140
                        text: modelData.keys
                        color: theme.accent
                        font.bold: true
                    }
                    Label { text: modelData.action }
                }
            }
        }
    }
}
