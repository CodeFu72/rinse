import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Makes or edits a saved task: a name and the steps it runs in order, each
// a tool or a find and replace.
Dialog {
    id: dialog
    objectName: "taskDialog"
    anchors.centerIn: Overlay.overlay
    width: Math.min(680, Overlay.overlay ? Overlay.overlay.width - 60 : 680)
    modal: true
    padding: 22
    title: index < 0 ? qsTr("New task") : qsTr("Edit task")
    Material.roundedScale: theme.radius
    background: Rectangle {
        color: theme.background
        border.color: theme.colors.selection || theme.accent
        radius: theme.radius
    }

    property bool rightToLeft: false
    property int index: -1
    property var steps: []
    property string problem: ""
    // The window's keys rest while this or its question is open.
    readonly property bool active: opened || confirm.opened
    signal said(string message)

    readonly property var toolLabels: {
        const labels = {}
        for (const tool of backend.tools)
            labels[tool.id] = tool.label
        return labels
    }

    function edit(taskIndex) {
        index = taskIndex
        const task = taskIndex >= 0 ? backend.tasks[taskIndex] : null
        nameField.text = task ? task.name : ""
        // A copy, so Cancel leaves the saved task as it was.
        steps = task ? JSON.parse(JSON.stringify(task.steps)) : []
        problem = ""
        open()
    }

    function changed() { steps = steps.slice() }

    function move(from, to) {
        if (to < 0 || to >= steps.length)
            return
        const step = steps.splice(from, 1)[0]
        steps.splice(to, 0, step)
        changed()
    }

    function save() {
        if (backend.saveTask(index, nameField.text, steps)) {
            said(qsTr("Saved “%1”").arg(nameField.text.trim()))
            close()
        } else {
            problem = qsTr("Give the task a name no other task has, and at least one step.")
        }
    }

    onOpened: nameField.forceActiveFocus()

    ColumnLayout {
        anchors.left: parent.left
        anchors.right: parent.right
        spacing: 10
        LayoutMirroring.enabled: dialog.rightToLeft
        LayoutMirroring.childrenInherit: true

        TextField {
            id: nameField
            objectName: "taskName"
            Layout.fillWidth: true
            placeholderText: qsTr("Name, like Web page → notes")
            Material.roundedScale: theme.radius
            onAccepted: dialog.save()
        }

        Label {
            text: qsTr("Steps run in order, top to bottom")
            opacity: 0.7
        }

        ScrollView {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(300, Math.max(60, stepColumn.implicitHeight))
            clip: true

            ColumnLayout {
                id: stepColumn
                width: parent.width
                spacing: 6

                Label {
                    visible: dialog.steps.length === 0
                    Layout.fillWidth: true
                    Layout.topMargin: 16
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("No steps yet. Add one below.")
                    opacity: 0.6
                }

                Repeater {
                    model: dialog.steps
                    delegate: RowLayout {
                        id: stepRow
                        required property var modelData
                        required property int index
                        Layout.fillWidth: true
                        spacing: 6

                        Label {
                            Layout.preferredWidth: 22
                            text: (stepRow.index + 1) + "."
                            color: theme.accent
                            font.bold: true
                        }

                        Label {
                            visible: stepRow.modelData.op !== "replace"
                            Layout.fillWidth: true
                            text: dialog.toolLabels[stepRow.modelData.op] || stepRow.modelData.op
                            elide: Text.ElideRight
                        }

                        // A find-and-replace step edits in place.
                        TextField {
                            visible: stepRow.modelData.op === "replace"
                            Layout.fillWidth: true
                            placeholderText: qsTr("Find")
                            text: stepRow.modelData.find || ""
                            Material.roundedScale: theme.radius
                            onTextEdited: dialog.steps[stepRow.index].find = text
                        }
                        TextField {
                            visible: stepRow.modelData.op === "replace"
                            Layout.fillWidth: true
                            placeholderText: qsTr("Replace with")
                            text: stepRow.modelData.replace || ""
                            Material.roundedScale: theme.radius
                            onTextEdited: dialog.steps[stepRow.index].replace = text
                        }
                        ToolButton {
                            visible: stepRow.modelData.op === "replace"
                            text: ".*"
                            checkable: true
                            checked: stepRow.modelData.regex === true
                            focusPolicy: Qt.NoFocus
                            onToggled: dialog.steps[stepRow.index].regex = checked
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Regular expression")
                        }
                        ToolButton {
                            visible: stepRow.modelData.op === "replace"
                            text: "Aa"
                            checkable: true
                            checked: stepRow.modelData["case"] === true
                            focusPolicy: Qt.NoFocus
                            onToggled: dialog.steps[stepRow.index]["case"] = checked
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Match case")
                        }

                        ToolButton {
                            text: "↑"
                            enabled: stepRow.index > 0
                            focusPolicy: Qt.NoFocus
                            onClicked: dialog.move(stepRow.index, stepRow.index - 1)
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Move up")
                        }
                        ToolButton {
                            text: "↓"
                            enabled: stepRow.index < dialog.steps.length - 1
                            focusPolicy: Qt.NoFocus
                            onClicked: dialog.move(stepRow.index, stepRow.index + 1)
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Move down")
                        }
                        ToolButton {
                            text: "✕"
                            focusPolicy: Qt.NoFocus
                            onClicked: {
                                dialog.steps.splice(stepRow.index, 1)
                                dialog.changed()
                            }
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Remove this step")
                        }
                    }
                }
            }
        }

        ComboBox {
            id: addStep
            objectName: "addStep"
            Layout.fillWidth: true
            Material.roundedScale: theme.radius
            textRole: "text"
            valueRole: "value"
            displayText: qsTr("Add a step…")
            model: [{ value: "replace", text: qsTr("Find and replace") }].concat(
                backend.tools.map(tool => ({ value: tool.id, text: tool.group + " · " + tool.label })))
            onActivated: {
                dialog.steps.push(currentValue === "replace"
                                  ? { op: "replace", find: "", replace: "", regex: false, "case": false, word: false }
                                  : { op: currentValue })
                dialog.changed()
            }
        }

        Label {
            visible: dialog.problem !== ""
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: dialog.problem
            color: theme.colors.red || "#e5534b"
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 6
            spacing: 8

            Button {
                visible: dialog.index >= 0
                text: qsTr("Delete")
                flat: true
                focusPolicy: Qt.NoFocus
                Material.foreground: theme.colors.red || "#e5534b"
                Material.roundedScale: theme.radius
                onClicked: confirm.open()
            }
            Item { Layout.fillWidth: true }
            Button {
                text: qsTr("Cancel")
                flat: true
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
                onClicked: dialog.close()
            }
            Button {
                id: saveButton
                objectName: "saveTask"
                text: qsTr("Save")
                highlighted: true
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
                onClicked: dialog.save()
                contentItem: Label {
                    text: saveButton.text
                    font: saveButton.font
                    color: theme.accentForeground
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }
        }
    }

    // Deleting asks first; Escape or Keep it loses nothing.
    Dialog {
        id: confirm
        anchors.centerIn: Overlay.overlay
        modal: true
        padding: 22
        title: qsTr("Delete “%1”?").arg(nameField.text.trim())
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection || theme.accent
            radius: theme.radius
        }

        ColumnLayout {
            implicitWidth: 360
            spacing: 16
            LayoutMirroring.enabled: dialog.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("The task is removed for good. The text in the window isn't touched.")
            }
            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Button {
                    text: qsTr("Keep it")
                    flat: true
                    Material.roundedScale: theme.radius
                    onClicked: confirm.close()
                }
                Button {
                    text: qsTr("Delete")
                    flat: true
                    Material.foreground: theme.colors.red || "#e5534b"
                    Material.roundedScale: theme.radius
                    onClicked: {
                        const name = nameField.text.trim()
                        backend.deleteTask(dialog.index)
                        confirm.close()
                        dialog.close()
                        dialog.said(qsTr("Deleted “%1”").arg(name))
                    }
                }
            }
        }
    }
}
