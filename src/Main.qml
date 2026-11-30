import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 760
    height: 560
    minimumWidth: 480
    minimumHeight: 320
    visible: true
    title: note.heading === "" ? "Scratch" : note.heading
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    property bool leaving: false
    readonly property string staySource: qsTr("&Stay")
    readonly property string quitSource: qsTr("&Quit anyway")

    // The letter after & in a translated label, so Alt and the bare key follow
    // the language instead of a fixed English letter.
    function accessKey(source) {
        const mark = source.indexOf("&")
        if (mark < 0 || mark + 1 >= source.length || source.charAt(mark + 1) === "&")
            return ""
        return source.charAt(mark + 1)
    }

    // A theme's muted color is often too close to the background for a label.
    // Mix the foreground toward the background so the footer still reads.
    function secondaryInk(foreground, background) {
        const keep = 0.86
        return Qt.rgba(foreground.r * keep + background.r * (1 - keep),
                       foreground.g * keep + background.g * (1 - keep),
                       foreground.b * keep + background.b * (1 - keep), 1)
    }

    function toggleHelp() {
        if (help.opened)
            help.close()
        else
            help.open()
    }

    // Quitting throws away only text that never reached the disk. Escape, and
    // closing the question, stay: that is the answer that loses nothing.
    function requestQuit() {
        if (leaving)
            return
        if (backend.kept(backend.documentText(note.textDocument))) {
            leaving = true
            close()
        } else if (!quitDialog.opened) {
            quitDialog.open()
        }
    }

    onClosing: function (close) {
        if (leaving || backend.kept(backend.documentText(note.textDocument)))
            return
        close.accepted = false
        if (!quitDialog.opened)
            quitDialog.open()
    }

    // A note is typed into, so bare keys belong to the text. Shortcuts are
    // chords, and the help is on F1 and Ctrl+? rather than ?.
    Shortcut { sequence: "F1"; enabled: !quitDialog.opened; onActivated: win.toggleHelp() }
    Shortcut { sequence: "Ctrl+?"; enabled: !quitDialog.opened; onActivated: win.toggleHelp() }
    Shortcut { sequence: "Ctrl+/"; enabled: !quitDialog.opened; onActivated: win.toggleHelp() }
    Shortcut { sequence: "Ctrl+Q"; onActivated: win.requestQuit() }
    Shortcut { sequence: "Ctrl+W"; onActivated: win.requestQuit() }
    Shortcut {
        sequences: [win.accessKey(win.staySource), "Alt+" + win.accessKey(win.staySource)]
        enabled: quitDialog.opened && win.accessKey(win.staySource) !== ""
        onActivated: stayButton.clicked()
    }
    Shortcut {
        sequences: [win.accessKey(win.quitSource), "Alt+" + win.accessKey(win.quitSource)]
        enabled: quitDialog.opened && win.accessKey(win.quitSource) !== ""
        onActivated: quitAnywayButton.clicked()
    }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true

                TextArea {
                    id: note
                    objectName: "note"
                    anchors.fill: parent
                    focus: true
                    selectByMouse: true
                    wrapMode: TextArea.Wrap
                    padding: 28
                    leftPadding: 32
                    rightPadding: 32
                    topPadding: 28
                    bottomPadding: 16
                    color: theme.foreground
                    font.pixelSize: theme.textSize + 8
                    Material.roundedScale: theme.radius

                // False until the loaded note is in the field, so building the
                // empty field cannot be saved over the file.
                property bool ready: false
                readonly property string heading: {
                    const lines = text.split("\n")
                    for (let i = 0; i < lines.length; ++i) {
                        const trimmed = lines[i].trim()
                        if (trimmed.length > 0)
                            return trimmed.length > 60 ? trimmed.substring(0, 59) + "…" : trimmed
                    }
                    return ""
                }

                background: Rectangle { color: "transparent" }

                onTextChanged: if (ready)
                    backend.saveDocument(textDocument)

                function show(value) {
                    if (backend.documentText(textDocument) === value)
                        return
                    const pos = cursorPosition
                    ready = false
                    text = value
                    cursorPosition = Math.min(pos, length)
                    ready = true
                }

                Component.onCompleted: {
                    text = backend.text
                    cursorPosition = length
                    backend.editorReady()
                    ready = true
                    forceActiveFocus()
                }

                Connections {
                    target: backend
                    function onTextChanged() { note.show(backend.text) }
                }
            }

            // Material floats placeholderText as a label and leaves it up over
            // the note, so the empty state is a hint of its own, only while
            // there is nothing written. Disabled, so a click lands in the
            // field underneath.
            Label {
                objectName: "hint"
                enabled: false
                visible: note.length === 0
                width: note.width - note.leftPadding - note.rightPadding
                wrapMode: Text.Wrap
                x: win.rightToLeft ? note.rightPadding : note.leftPadding
                y: note.topPadding
                text: qsTr("Jot something down")
                color: win.secondaryInk(theme.foreground, theme.background)
                font: note.font
                horizontalAlignment: Text.AlignLeft
            }
        }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                color: theme.colors.selection
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 32
                Layout.rightMargin: 32
                Layout.topMargin: 8
                Layout.bottomMargin: 10
                spacing: 2

                RowLayout {
                    Layout.fillWidth: true

                    Label {
                        objectName: "words"
                        text: {
                            const language = translator.language
                            const count = note.text.split(/\s+/).filter(function (word) { return word.length > 0 }).length
                            return qsTr("%Ln words", "", count)
                        }
                        color: win.secondaryInk(theme.foreground, theme.background)
                        font.pixelSize: theme.textSize
                    }
                    Item { Layout.fillWidth: true }
                    Label {
                        objectName: "status"
                        text: {
                            const language = translator.language
                            if (backend.problem === "save")
                                return qsTr("Could not save the note.")
                            if (backend.problem === "read")
                                return qsTr("Could not read the note.")
                            if (backend.problem === "text")
                                return qsTr("The note is not valid text.")
                            return qsTr("Saved")
                        }
                        color: backend.problem === "" ? win.secondaryInk(theme.foreground, theme.background) : theme.colors.red
                        font.pixelSize: theme.textSize
                    }
                }

                Label {
                    objectName: "detail"
                    Layout.fillWidth: true
                    visible: text !== ""
                    wrapMode: Text.Wrap
                    text: backend.detail
                    color: theme.colors.red
                    font.pixelSize: Math.max(theme.textSize - 1, 11)
                }
            }
        }
    }

    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24
        onClosed: note.forceActiveFocus()
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }

        ColumnLayout {
            implicitWidth: 420
            spacing: 10
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                text: qsTr("Shortcuts")
                font.bold: true
                font.pixelSize: theme.textSize + 4
            }

            Repeater {
                model: [
                    { keys: "F1, Ctrl+?", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Ctrl+W", action: qsTr("Close") },
                    { keys: "Ctrl+Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 16

                    Label {
                        Layout.preferredWidth: 132
                        text: modelData.keys
                        color: theme.accent
                        font.bold: true
                        font.pixelSize: theme.textSize
                    }
                    Label {
                        text: modelData.action
                        font.pixelSize: theme.textSize
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                    }
                }
            }

            Label {
                Layout.fillWidth: true
                Layout.topMargin: 8
                wrapMode: Text.Wrap
                text: qsTr("The note saves itself.")
                color: win.secondaryInk(theme.foreground, theme.background)
                font.pixelSize: theme.textSize
            }
        }
    }

    Dialog {
        id: quitDialog
        objectName: "quitDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        title: qsTr("The note was not saved")
        padding: 24
        Material.roundedScale: theme.radius
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        onOpened: stayButton.forceActiveFocus()
        onClosed: if (!win.leaving)
            note.forceActiveFocus()
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }

        ColumnLayout {
            implicitWidth: 400
            spacing: 16
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("Quitting now loses what you just wrote. The note on disk was left as it was.")
            }

            RowLayout {
                Layout.alignment: Qt.AlignRight
                spacing: 8
                LayoutMirroring.enabled: win.rightToLeft
                LayoutMirroring.childrenInherit: true

                Button {
                    id: stayButton
                    objectName: "stayButton"
                    text: win.staySource.replace(/&([^&])/, "$1")
                    highlighted: true
                    leftPadding: 16
                    rightPadding: 16
                    Material.roundedScale: theme.radius
                    onClicked: quitDialog.close()
                    // A popup does not inherit the window's Material fill, so the
                    // safe action draws its own accent instead of a blank caption.
                    background: Rectangle {
                        implicitWidth: 88
                        implicitHeight: 36
                        radius: Math.min(4, theme.radius)
                        color: theme.accent
                        border.width: stayButton.activeFocus ? 2 : 0
                        border.color: theme.accentForeground
                    }
                    contentItem: Label {
                        text: win.staySource.replace(/&([^&])/, "<u>$1</u>")
                        textFormat: Text.StyledText
                        font: stayButton.font
                        color: theme.accentForeground
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }

                Button {
                    id: quitAnywayButton
                    objectName: "quitAnywayButton"
                    text: win.quitSource.replace(/&([^&])/, "$1")
                    leftPadding: 16
                    rightPadding: 16
                    Material.roundedScale: theme.radius
                    onClicked: {
                        win.leaving = true
                        win.close()
                    }
                    background: Rectangle {
                        implicitWidth: 88
                        implicitHeight: 36
                        radius: Math.min(4, theme.radius)
                        color: quitAnywayButton.down ? theme.colors.selection : "transparent"
                        border.color: quitAnywayButton.activeFocus ? theme.foreground : theme.colors.selection
                        border.width: 1
                    }
                    contentItem: Label {
                        text: win.quitSource.replace(/&([^&])/, "<u>$1</u>")
                        textFormat: Text.StyledText
                        font: quitAnywayButton.font
                        color: theme.foreground
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }
    }
}
