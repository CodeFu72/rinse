import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The offline AI's work beside the original: it writes into the After pane
// as the model answers, and nothing changes in the text until "Use this".
Dialog {
    id: review
    objectName: "aiReview"
    anchors.centerIn: Overlay.overlay
    width: Math.min(1100, Overlay.overlay ? Overlay.overlay.width - 60 : 900)
    height: Math.min(720, Overlay.overlay ? Overlay.overlay.height - 60 : 600)
    modal: true
    padding: 20
    Material.roundedScale: theme.radius
    background: Rectangle {
        color: theme.background
        border.color: theme.colors.selection || theme.accent
        radius: theme.radius
    }

    property bool rightToLeft: false
    property string toolId: ""
    property string label: ""
    property string before: ""
    property int start: 0
    property int end: 0
    readonly property color warning: theme.colors.red || "#e5534b"
    signal said(string message)

    // Rewrites the selection, or everything when nothing is selected.
    function begin(id, name, selectionStart, selectionEnd) {
        let s = Math.min(selectionStart, selectionEnd)
        let e = Math.max(selectionStart, selectionEnd)
        if (s === e) {
            s = 0
            e = backend.textRange(0, 2147483647).length
        }
        const text = backend.textRange(s, e)
        if (text.trim() === "") {
            said(qsTr("Nothing to rewrite yet"))
            return
        }
        toolId = id
        label = name
        before = text
        start = s
        end = e
        open()
        ai.refreshModels()
        ai.start(id, text)
    }

    function use() {
        backend.replaceText(start, end, ai.output)
        close()
        said(qsTr("%1: done. Ctrl+Z undoes it").arg(label))
    }

    onClosed: if (ai.busy) ai.stop()

    ColumnLayout {
        anchors.fill: parent
        spacing: 12
        LayoutMirroring.enabled: review.rightToLeft
        LayoutMirroring.childrenInherit: true

        RowLayout {
            Layout.fillWidth: true
            spacing: 10

            Label {
                text: review.label
                font.pixelSize: 20
                font.bold: true
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Runs on this computer; nothing leaves it.")
                opacity: 0.6
                elide: Text.ElideRight
            }
            Label {
                text: qsTr("Model")
                opacity: 0.7
            }
            ComboBox {
                objectName: "aiModel"
                Layout.preferredWidth: 220
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
                // The chosen model shows even when it isn't installed, so the
                // box and the error never disagree.
                model: ai.models.indexOf(ai.model) >= 0 ? ai.models : [ai.model].concat(ai.models)
                currentIndex: Math.max(0, model.indexOf(ai.model))
                onActivated: ai.model = currentText
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 14

            // A fixed count, so streaming text updates the panes in place
            // instead of rebuilding them (and their scroll) on every piece.
            Repeater {
                model: 2
                delegate: ColumnLayout {
                    id: pane
                    required property int index
                    readonly property var modelData: index === 0 ? { title: qsTr("Before"), body: review.before }
                                                                 : { title: qsTr("After"), body: ai.output }
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredWidth: 1
                    spacing: 6

                    Label {
                        text: pane.modelData.title
                        color: theme.accent
                        font.bold: true
                        font.capitalization: Font.AllUppercase
                        font.pixelSize: 11
                        font.letterSpacing: 0.8
                    }
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        color: Qt.darker(theme.background, theme.light ? 1.04 : 1.25)
                        radius: Math.min(6, theme.radius)

                        ScrollView {
                            anchors.fill: parent
                            TextArea {
                                readOnly: true
                                selectByMouse: true
                                wrapMode: TextEdit.Wrap
                                textFormat: TextEdit.PlainText
                                text: pane.modelData.body
                                background: null
                                padding: 14
                            }
                        }
                    }
                }
            }
        }

        Label {
            objectName: "aiStatus"
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: ai.error !== "" ? ai.error : ai.status
            color: ai.error !== "" ? review.warning : theme.foreground
            opacity: ai.error !== "" ? 1 : 0.75
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            BusyIndicator {
                visible: ai.busy
                running: ai.busy
                Layout.preferredHeight: 32
                Layout.preferredWidth: 32
            }
            Item { Layout.fillWidth: true }
            Button {
                visible: ai.busy
                text: qsTr("Stop")
                flat: true
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
                onClicked: ai.stop()
            }
            Button {
                visible: !ai.busy
                text: qsTr("Try again")
                flat: true
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
                onClicked: ai.start(review.toolId, review.before)
            }
            Button {
                text: qsTr("Cancel")
                flat: true
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
                onClicked: review.close()
            }
            Button {
                id: useButton
                objectName: "useAi"
                text: qsTr("Use this")
                highlighted: true
                enabled: ai.done && ai.output !== ""
                focusPolicy: Qt.NoFocus
                Material.roundedScale: theme.radius
                onClicked: review.use()
                contentItem: Label {
                    text: useButton.text
                    font: useButton.font
                    color: useButton.enabled ? theme.accentForeground : theme.foreground
                    opacity: useButton.enabled ? 1 : 0.38
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }
        }
    }
}
