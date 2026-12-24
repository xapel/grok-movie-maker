import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 1100
    height: 760
    minimumWidth: 860
    minimumHeight: 560
    visible: true
    title: "Grok Movie Maker"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property bool typing: (promptField.activeFocus || nameField.activeFocus || keyField.activeFocus || silenceSeconds.activeFocus)
    readonly property bool dialogUp: newProjectDialog.opened || confirmDialog.opened || keyDialog.opened || quitDialog.opened || silenceDialog.opened

    function money(amount) {
        return Number(amount).toLocaleString(Qt.locale(), "f", 2)
    }

    function choiceTitle(id) {
        if (id === "extend")
            return backend.hasPrior ? qsTr("Extend the last 2 seconds") : qsTr("Start from a clip of 2 to 15 seconds")
        if (id === "image-1.5")
            return qsTr("Image to video, Grok Imagine 1.5")
        if (id === "span")
            return backend.hasPrior ? qsTr("Start on the last frame, end on a still") : qsTr("Start on one still and end on another")
        if (id === "image-lite")
            return qsTr("Image to video, Grok Imagine 1.5 lite")
        return qsTr("Image to video, Grok Imagine")
    }

    function reasonText(reason) {
        if (reason === "need-start")
            return qsTr("Choose a starting still first.")
        if (reason === "need-end")
            return qsTr("Choose an ending still first.")
        if (reason === "range")
            return qsTr("Extension adds 2 to 10 seconds.")
        if (reason === "short")
            return qsTr("The movie needs at least 2 seconds before it can be extended.")
        return ""
    }

    Shortcut { sequence: "F1"; enabled: !win.typing; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Ctrl+?"; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Ctrl+Q"; onActivated: backend.busy ? quitDialog.open() : Qt.quit() }
    Shortcut { sequence: "Ctrl+N"; enabled: !win.typing && !win.dialogUp && !backend.busy; onActivated: newProjectDialog.open() }
    Shortcut { sequence: "Ctrl+O"; enabled: !win.typing && !win.dialogUp && !backend.busy; onActivated: backend.openProject() }
    Shortcut { sequence: "Ctrl+E"; enabled: !win.typing && !win.dialogUp && backend.hasProject; onActivated: backend.exportMovie() }
    Shortcut { sequence: "Ctrl+M"; enabled: !win.typing && !win.dialogUp && backend.hasProject && !backend.busy; onActivated: backend.pickSoundtrack() }
    Shortcut {
        sequence: "Ctrl+G"
        enabled: !win.typing && !win.dialogUp && backend.hasProject && !backend.busy
        onActivated: {
            silenceDialog.afterIndex = soundtrackList.selectedPart
            silenceDialog.open()
        }
    }
    Shortcut { sequence: "Ctrl+K"; enabled: !win.typing && !win.dialogUp; onActivated: keyDialog.open() }
    Shortcut { sequence: "Ctrl+P"; enabled: !win.typing && !win.dialogUp && backend.hasProject; onActivated: backend.play() }
    Shortcut {
        sequence: "Space"
        enabled: !win.typing && !win.dialogUp && playerLoader.item !== null
        onActivated: playerLoader.item.toggle()
    }
    Shortcut { sequence: "Ctrl+Z"; enabled: !win.typing && !win.dialogUp; onActivated: backend.undo() }
    Shortcut { sequence: "Ctrl+Shift+Z"; enabled: !win.typing && !win.dialogUp; onActivated: backend.redo() }
    Shortcut { sequence: "Ctrl+1"; enabled: !win.typing && !win.dialogUp && backend.hasProject; onActivated: backend.choose("extend") }
    Shortcut { sequence: "Ctrl+2"; enabled: !win.typing && !win.dialogUp && backend.hasProject; onActivated: backend.choose("image-1.5") }
    Shortcut { sequence: "Ctrl+3"; enabled: !win.typing && !win.dialogUp && backend.hasProject; onActivated: backend.choose("image-lite") }
    Shortcut { sequence: "Ctrl+4"; enabled: !win.typing && !win.dialogUp && backend.hasProject; onActivated: backend.choose("image") }
    Shortcut { sequence: "Ctrl+5"; enabled: !win.typing && !win.dialogUp && backend.hasProject; onActivated: backend.choose("span") }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.centerIn: parent
            spacing: 16
            visible: !backend.hasProject

            Label {
                objectName: "emptyState"
                text: qsTr("Start a movie. The resolution stays fixed, and the first still or clip sets the frame.")
                wrapMode: Text.Wrap
                Layout.maximumWidth: 520
                horizontalAlignment: Text.AlignHCenter
            }
            Button {
                id: newProjectButton
                objectName: "newProjectButton"
                Layout.alignment: Qt.AlignHCenter
                text: qsTr("New project")
                highlighted: true
                Material.roundedScale: theme.radius
                onClicked: newProjectDialog.open()
                contentItem: Label {
                    text: newProjectButton.text
                    font: newProjectButton.font
                    color: theme.accentForeground
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }
        }

        RowLayout {
            anchors.fill: parent
            spacing: 0
            visible: backend.hasProject

            Rectangle {
                Layout.preferredWidth: 320
                Layout.fillHeight: true
                color: theme.colors.lighter_background || theme.background

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 16
                    spacing: 8

                    Label {
                        Layout.fillWidth: true
                        text: backend.projectName
                        font.pixelSize: 22
                        elide: Text.ElideRight
                    }
                    Label {
                        objectName: "projectFacts"
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: theme.colors.muted || theme.foreground
                        text: {
                            var language = translator.language
                            var facts = backend.resolution
                            if (backend.frameWidth > 0)
                                facts += " · " + backend.frameWidth + "×" + backend.frameHeight
                            facts += "\n" + qsTr("%L1 seconds so far").arg(backend.durationSeconds.toLocaleString(Qt.locale(), "f", 1))
                            return facts
                        }
                    }
                    Label {
                        text: qsTr("Soundtrack")
                        font.bold: true
                    }
                    Label {
                        objectName: "soundtrackSummary"
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: {
                            var language = translator.language
                            return backend.soundtrackParts.length === 0
                                   ? qsTr("No soundtrack")
                                   : qsTr("Soundtrack, %L1 s").arg(backend.soundtrackSeconds.toLocaleString(Qt.locale(), "f", 1))
                        }
                    }
                    ListView {
                        id: soundtrackList
                        objectName: "soundtrack"
                        property int selectedPart: -1
                        Layout.fillWidth: true
                        Layout.preferredHeight: count === 0 ? 0 : Math.min(120, count * 36)
                        clip: true
                        model: backend.soundtrackParts
                        onCountChanged: selectedPart = -1
                        delegate: Rectangle {
                            required property var modelData
                            required property int index
                            width: ListView.view.width
                            height: 32
                            radius: Math.min(4, theme.radius)
                            color: soundtrackList.selectedPart === index ? (theme.colors.selection || "transparent") : "transparent"

                            Label {
                                anchors.fill: parent
                                anchors.leftMargin: 8
                                anchors.rightMargin: 8
                                verticalAlignment: Text.AlignVCenter
                                elide: Text.ElideRight
                                text: {
                                    var language = translator.language
                                    var seconds = Number(modelData.seconds).toLocaleString(Qt.locale(), "f", 1)
                                    return modelData.silence
                                           ? qsTr("Silence, %L1 s").arg(seconds)
                                           : qsTr("%1, %L2 s").arg(modelData.name).arg(seconds)
                                }
                            }
                            MouseArea {
                                anchors.fill: parent
                                preventStealing: true
                                onClicked: soundtrackList.selectedPart = soundtrackList.selectedPart === index ? -1 : index
                            }
                        }
                    }
                    RowLayout {
                        spacing: 8
                        Button {
                            text: qsTr("Add clip")
                            enabled: !backend.busy
                            Material.roundedScale: theme.radius
                            onClicked: backend.pickSoundtrack()
                        }
                        Button {
                            text: qsTr("Silence")
                            enabled: !backend.busy
                            Material.roundedScale: theme.radius
                            onClicked: {
                                silenceDialog.afterIndex = soundtrackList.selectedPart
                                silenceDialog.open()
                            }
                        }
                        Item { Layout.fillWidth: true }
                    }
                    RowLayout {
                        spacing: 8
                        visible: soundtrackList.selectedPart >= 0 || backend.soundtrackParts.length > 0
                        Button {
                            text: qsTr("Remove")
                            visible: soundtrackList.selectedPart >= 0
                            enabled: !backend.busy
                            Material.roundedScale: theme.radius
                            onClicked: backend.removeSoundtrackPart(soundtrackList.selectedPart)
                        }
                        Button {
                            text: qsTr("Clear")
                            visible: backend.soundtrackParts.length > 0
                            enabled: !backend.busy
                            Material.roundedScale: theme.radius
                            onClicked: backend.clearSoundtrack()
                        }
                        Item { Layout.fillWidth: true }
                    }

                    RowLayout {
                        spacing: 8
                        Label { text: qsTr("Segments"); font.bold: true }
                        Item { Layout.fillWidth: true }
                        // Back to a new segment at the end, fields at their defaults.
                        Button {
                            objectName: "addSegment"
                            text: qsTr("Add")
                            enabled: !backend.busy
                            Material.roundedScale: theme.radius
                            onClicked: {
                                backend.newSegment()
                                promptField.forceActiveFocus()
                            }
                        }
                    }
                    ListView {
                        objectName: "segments"
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        spacing: 6
                        model: backend.segments
                        // Clicking a segment fills the fields from it, to make it again.
                        delegate: Rectangle {
                            required property var modelData
                            required property int index
                            readonly property bool selected: backend.selectedSegment === index
                            width: ListView.view.width
                            height: 64
                            radius: Math.min(4, theme.radius)
                            color: theme.colors.selection || "transparent"
                            border.width: selected ? 2 : 0
                            border.color: theme.accent

                            MouseArea {
                                anchors.fill: parent
                                enabled: !backend.busy
                                onClicked: backend.selectSegment(index)
                            }

                            ColumnLayout {
                                anchors.fill: parent
                                anchors.margins: 8
                                Label {
                                    Layout.fillWidth: true
                                    text: modelData.prompt
                                    elide: Text.ElideRight
                                }
                                Label {
                                    Layout.fillWidth: true
                                    color: theme.colors.muted || theme.foreground
                                    text: {
                                        var language = translator.language
                                        var cost = modelData.actualUsd >= 0 ? modelData.actualUsd : modelData.estimateUsd
                                        return modelData.model + " · " + qsTr("$%1").arg(win.money(cost))
                                    }
                                }
                            }
                        }
                    }
                    Label {
                        visible: backend.segments.length === 0
                        text: qsTr("No segments yet")
                        color: theme.colors.muted || theme.foreground
                    }
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 10

                Flickable {
                    id: editorFlick
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.margins: 20
                    clip: true
                    contentWidth: width
                    contentHeight: editor.implicitHeight
                    boundsBehavior: Flickable.StopAtBounds

                    ColumnLayout {
                        id: editor
                        width: editorFlick.width
                        spacing: 10

                        // The movie so far, resting on its last frame. Ctrl+P
                        // plays it from the start and Space pauses or resumes.
                        Loader {
                            id: playerLoader
                            objectName: "playerLoader"
                            Layout.fillWidth: true
                            Layout.preferredHeight: active ? 240 : 0
                            active: backend.lastFrameUrl !== ""
                            visible: active
                            sourceComponent: PlayerPane {
                                source: backend.previewUrl
                                revision: backend.previewRevision
                                poster: backend.lastFrameUrl
                            }
                        }

                        // The ScrollView keeps a long prompt inside the box. Its
                        // scroll bar stays in view while there is more to scroll
                        // to; Material would otherwise show it only on hover.
                        ScrollView {
                            id: promptScroll
                            objectName: "promptScroll"
                            Layout.fillWidth: true
                            Layout.preferredHeight: 80
                            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                            ScrollBar.vertical.policy: contentHeight > height ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
                            // Keep the bar inside the outline, below the floating label.
                            ScrollBar.vertical.topPadding: 14
                            ScrollBar.vertical.bottomPadding: 6
                            ScrollBar.vertical.rightPadding: 4

                            // Qt scrolls to the cursor before the text has grown
                            // by the new line, so typing past the last line left
                            // it out of view. Scroll again once it has settled.
                            function followCursor() {
                                const flick = promptScroll.contentItem
                                const cursor = promptField.cursorRectangle
                                const top = Math.max(0, cursor.y - promptField.topPadding)
                                const bottom = Math.min(flick.contentHeight, cursor.y + cursor.height + promptField.bottomPadding)
                                if (flick.contentY > top)
                                    flick.contentY = top
                                else if (flick.contentY + flick.height < bottom)
                                    flick.contentY = bottom - flick.height
                            }
                            Connections {
                                target: promptScroll.contentItem
                                function onContentHeightChanged() {
                                    if (promptField.activeFocus)
                                        Qt.callLater(promptScroll.followCursor)
                                }
                            }

                            TextArea {
                                id: promptField
                                objectName: "promptField"
                                onCursorRectangleChanged: Qt.callLater(promptScroll.followCursor)
                                rightPadding: 24
                                wrapMode: TextArea.Wrap
                                placeholderText: qsTr("What happens next")
                                text: backend.prompt
                                onTextChanged: backend.prompt = text
                                Material.roundedScale: theme.radius
                            }
                        }

                        RowLayout {
                            Label { text: qsTr("Seconds to add") }
                            SpinBox {
                                id: secondsBox
                                objectName: "seconds"
                                from: 1
                                to: 15
                                value: backend.addedSeconds
                                editable: true
                                Material.roundedScale: theme.radius
                                onValueModified: backend.addedSeconds = value
                            }
                            CheckBox {
                                objectName: "dropAudio"
                                text: qsTr("Drop the audio Grok returns")
                                checked: backend.dropAudio
                                onToggled: backend.dropAudio = checked
                                Material.roundedScale: theme.radius
                            }
                            Item { Layout.fillWidth: true }
                        }

                        // The stills the segment is made from. The starting one
                        // is the last frame ahead of the segment once there is
                        // movie ahead of it; the ending one is always a choice.
                        RowLayout {
                            objectName: "stills"
                            Layout.fillWidth: true
                            spacing: 12
                            Repeater {
                                model: 2
                                delegate: ColumnLayout {
                                    id: stillTile
                                    required property int index
                                    readonly property bool ending: index === 1
                                    readonly property string url: ending ? backend.endStillUrl : backend.startStillUrl
                                    readonly property bool fixed: !ending && backend.startStillFixed
                                    Layout.fillWidth: true
                                    Layout.preferredWidth: 1
                                    spacing: 4
                                    Label {
                                        text: stillTile.ending ? qsTr("Ending still") : qsTr("Starting still")
                                        color: theme.colors.muted || theme.foreground
                                    }
                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 120
                                        radius: theme.radius
                                        color: "transparent"
                                        border.color: theme.colors.selection || theme.foreground
                                        Image {
                                            objectName: stillTile.ending ? "endStill" : "startStill"
                                            anchors.fill: parent
                                            anchors.margins: 2
                                            fillMode: Image.PreserveAspectFit
                                            source: stillTile.url
                                            visible: stillTile.url !== ""
                                        }
                                        Label {
                                            anchors.centerIn: parent
                                            width: parent.width - 16
                                            wrapMode: Text.Wrap
                                            horizontalAlignment: Text.AlignHCenter
                                            visible: stillTile.url === ""
                                            color: theme.colors.muted || theme.foreground
                                            text: stillTile.ending ? qsTr("Optional. Needed to end on a still.") : qsTr("Not chosen yet")
                                        }
                                    }
                                    RowLayout {
                                        Layout.fillWidth: true
                                        Layout.minimumHeight: 40
                                        spacing: 8
                                        Label {
                                            Layout.fillWidth: true
                                            visible: stillTile.fixed
                                            wrapMode: Text.Wrap
                                            color: theme.colors.muted || theme.foreground
                                            text: qsTr("The last frame before this segment")
                                        }
                                        Button {
                                            objectName: stillTile.ending ? "chooseEndStill" : "chooseStartStill"
                                            visible: !stillTile.fixed
                                            text: qsTr("Choose")
                                            enabled: !backend.busy
                                            Material.roundedScale: theme.radius
                                            onClicked: stillTile.ending ? backend.pickEndStill() : backend.pickStartStill()
                                        }
                                        Button {
                                            visible: !stillTile.fixed && stillTile.url !== ""
                                            text: qsTr("Clear")
                                            flat: true
                                            enabled: !backend.busy
                                            Material.roundedScale: theme.radius
                                            onClicked: stillTile.ending ? backend.clearEndStill() : backend.clearStartStill()
                                        }
                                        Item { Layout.fillWidth: true; visible: !stillTile.fixed }
                                    }
                                }
                            }
                        }

                        ColumnLayout {
                            objectName: "choices"
                            Layout.fillWidth: true
                            spacing: 8
                            Repeater {
                                model: backend.choices
                                delegate: Button {
                                    id: choiceButton
                                    required property var modelData
                                    Layout.fillWidth: true
                                    highlighted: modelData.available && (backend.choiceId !== "" ? modelData.id === backend.choiceId : modelData.id === "image-1.5")
                                    // Greyed out until it can be used: the line under
                                    // its name says what it is waiting for.
                                    enabled: !backend.busy && modelData.available
                                    opacity: modelData.available ? 1 : 0.45
                                    Material.roundedScale: theme.radius
                                    onClicked: backend.pickChoice(modelData.id)
                                    contentItem: ColumnLayout {
                                        id: choiceText
                                        spacing: 2
                                        Label {
                                            Layout.fillWidth: true
                                            wrapMode: Text.Wrap
                                            text: win.choiceTitle(modelData.id) + "  ·  " + modelData.model
                                            color: choiceButton.highlighted ? theme.accentForeground : theme.foreground
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            wrapMode: Text.Wrap
                                            color: choiceButton.highlighted ? theme.accentForeground : (theme.colors.muted || theme.foreground)
                                            text: {
                                                var language = translator.language
                                                if (!modelData.available)
                                                    return win.reasonText(modelData.reason)
                                                var line = qsTr("Estimate $%1").arg(win.money(modelData.estimateUsd))
                                                if (modelData.scales)
                                                    line += " · " + qsTr("Fitted up to the project frame")
                                                return line
                                            }
                                        }
                                    }
                                    background: Rectangle {
                                        implicitHeight: Math.max(64, choiceText.implicitHeight + 16)
                                        radius: theme.radius
                                        color: choiceButton.highlighted ? theme.accent : (choiceButton.hovered ? (theme.colors.selection || theme.background) : "transparent")
                                        border.color: theme.colors.selection || theme.foreground
                                    }
                                }
                            }
                        }
                    }
                }

                // Pinned under the fields: what is going on, and the button
                // that starts a new segment or makes the selected one again.
                RowLayout {
                    Layout.fillWidth: true
                    Layout.leftMargin: 20
                    Layout.rightMargin: 20
                    Layout.bottomMargin: 16
                    spacing: 12
                    Label {
                        objectName: "status"
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: backend.error !== "" ? (theme.colors.red || theme.foreground) : (theme.colors.muted || theme.foreground)
                        text: backend.error !== "" ? backend.error : (backend.ffmpegMissing ? qsTr("ffmpeg is not installed.") : (backend.previewBuilding ? qsTr("Updating the preview…") : backend.status))
                    }
                    Button {
                        id: goButton
                        objectName: "goButton"
                        text: backend.selectedSegment >= 0 ? qsTr("Regenerate") : qsTr("Generate")
                        highlighted: true
                        enabled: !backend.busy
                        Material.roundedScale: theme.radius
                        onClicked: backend.generate()
                        contentItem: Label {
                            text: goButton.text
                            font: goButton.font
                            color: theme.accentForeground
                            opacity: goButton.enabled ? 1 : 0.5
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                        // Material's own highlight does not follow the theme's accent.
                        background: Rectangle {
                            implicitWidth: 132
                            implicitHeight: 44
                            radius: theme.radius
                            color: theme.accent
                            opacity: goButton.enabled ? (goButton.down ? 0.8 : 1) : 0.5
                        }
                    }
                }
            }
        }
    }

    Dialog {
        id: newProjectDialog
        objectName: "newProjectDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: qsTr("New project")
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        standardButtons: Dialog.Cancel
        onOpened: nameField.forceActiveFocus()

        ColumnLayout {
            implicitWidth: 360
            spacing: 12
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                text: qsTr("Project name")
                color: theme.colors.muted || theme.foreground
            }
            TextField {
                id: nameField
                objectName: "nameField"
                Layout.fillWidth: true
                Material.roundedScale: theme.radius
                onAccepted: createButton.clicked()
            }
            RowLayout {
                Button {
                    text: "480p"
                    checkable: true
                    checked: newProjectDialog.resolution === "480p"
                    Material.roundedScale: theme.radius
                    onClicked: newProjectDialog.resolution = "480p"
                }
                Button {
                    text: "720p"
                    checkable: true
                    checked: newProjectDialog.resolution === "720p"
                    Material.roundedScale: theme.radius
                    onClicked: newProjectDialog.resolution = "720p"
                }
                Button {
                    text: "1080p"
                    checkable: true
                    checked: newProjectDialog.resolution === "1080p"
                    Material.roundedScale: theme.radius
                    onClicked: newProjectDialog.resolution = "1080p"
                }
            }
            Button {
                id: createButton
                text: qsTr("Create")
                highlighted: true
                Material.roundedScale: theme.radius
                Layout.alignment: Qt.AlignRight
                onClicked: {
                    if (backend.createProject(nameField.text, newProjectDialog.resolution)) {
                        nameField.text = ""
                        newProjectDialog.close()
                    }
                }
                contentItem: Label {
                    text: createButton.text
                    font: createButton.font
                    color: theme.accentForeground
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }
        }

        property string resolution: "720p"
    }

    Dialog {
        id: confirmDialog
        objectName: "confirmDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        title: backend.selectedSegment >= 0 ? qsTr("Regenerate this segment") : qsTr("Generate this segment")
        width: Math.min(560, Math.max(360, Overlay.overlay.width - 48))
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        // Popup is not an Item, so it has no states. The column's own implicit
        // height does not depend on the dialog, so this binding stays put.
        Binding {
            target: confirmDialog
            property: "height"
            when: backend.confirmSpan
            value: Math.min(win.height - 48,
                            Math.max(360, confirmColumn.implicitHeight
                                     + confirmDialog.implicitHeaderHeight
                                     + confirmDialog.implicitFooterHeight
                                     + confirmDialog.topPadding
                                     + confirmDialog.bottomPadding
                                     + confirmDialog.spacing * 2))
        }
        // DialogButtonBox clears highlighted on an action button, which leaves
        // the accent label on a dark background. These are ordinary buttons.
        footer: RowLayout {
            spacing: 8
            Item { Layout.fillWidth: true }
            Button {
                text: qsTr("Cancel")
                flat: true
                Material.roundedScale: theme.radius
                onClicked: confirmDialog.reject()
            }
            Button {
                id: generateButton
                objectName: "generateButton"
                text: backend.selectedSegment >= 0 ? qsTr("Regenerate") : qsTr("Generate")
                highlighted: true
                Material.roundedScale: theme.radius
                onClicked: backend.acceptConfirm()
                contentItem: Label {
                    text: generateButton.text
                    font: generateButton.font
                    color: theme.accentForeground
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }
        }
        onRejected: backend.dismissConfirm()
        onClosed: if (backend.confirmOpen) backend.dismissConfirm()

        Connections {
            target: backend
            function onConfirmChanged() {
                if (backend.confirmOpen && !confirmDialog.opened)
                    confirmDialog.open()
                else if (!backend.confirmOpen && confirmDialog.opened)
                    confirmDialog.close()
            }
        }

        // A ColumnLayout in this dialog is given a short height and then ignores
        // fillWidth, so the stills overlap. A plain column keeps the widths we set.
        Column {
            id: confirmColumn
            width: confirmDialog.availableWidth
            spacing: 12
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                width: confirmColumn.width
                wrapMode: Text.Wrap
                text: {
                    var language = translator.language
                    return qsTr("%1 for %L2 seconds. Estimate $%3.")
                        .arg(backend.confirmModel)
                        .arg(backend.confirmSeconds)
                        .arg(win.money(backend.confirmUsd))
                }
            }
            Label {
                objectName: "redoNote"
                width: confirmColumn.width
                wrapMode: Text.Wrap
                visible: backend.selectedSegment >= 0
                text: {
                    var language = translator.language
                    var line = qsTr("This replaces segment %L1.").arg(backend.selectedSegment + 1)
                    if (backend.redoHasFollowers)
                        line += " " + qsTr("The segments after it stay as they are, so the picture may jump where they meet.")
                    return line
                }
            }
            Label {
                width: confirmColumn.width
                wrapMode: Text.Wrap
                visible: backend.confirmPast > 0
                color: theme.colors.yellow || theme.foreground
                text: {
                    var language = translator.language
                    return qsTr("The video will run %L1 seconds past the soundtrack.")
                        .arg(backend.confirmPast.toLocaleString(Qt.locale(), "f", 1))
                }
            }
            Label {
                width: confirmColumn.width
                wrapMode: Text.Wrap
                visible: backend.confirmSpan
                font.bold: true
                text: backend.hasPrior
                      ? qsTr("Start on the last frame, end on a still")
                      : qsTr("Start on one still and end on another")
            }
            Row {
                id: spanFrames
                width: confirmColumn.width
                height: backend.confirmSpan ? 168 : 0
                visible: backend.confirmSpan
                spacing: 12
                layoutDirection: win.rightToLeft ? Qt.RightToLeft : Qt.LeftToRight
                Column {
                    width: Math.max(0, (spanFrames.width - spanFrames.spacing) / 2)
                    spacing: 4
                    Label {
                        text: qsTr("Start")
                        color: theme.colors.muted || theme.foreground
                    }
                    Item {
                        objectName: "spanStart"
                        width: parent.width
                        height: 140
                        Image {
                            objectName: "spanStartImage"
                            anchors.fill: parent
                            fillMode: Image.PreserveAspectFit
                            horizontalAlignment: Image.AlignHCenter
                            verticalAlignment: Image.AlignVCenter
                            cache: false
                            source: backend.startFrameUrl
                        }
                    }
                }
                Column {
                    width: Math.max(0, (spanFrames.width - spanFrames.spacing) / 2)
                    spacing: 4
                    Label {
                        text: qsTr("End")
                        color: theme.colors.muted || theme.foreground
                    }
                    Item {
                        objectName: "spanEnd"
                        width: parent.width
                        height: 140
                        Image {
                            objectName: "spanEndImage"
                            anchors.fill: parent
                            fillMode: Image.PreserveAspectFit
                            horizontalAlignment: Image.AlignHCenter
                            verticalAlignment: Image.AlignVCenter
                            cache: false
                            source: backend.endFrameUrl
                        }
                    }
                }
            }
            Label {
                width: confirmColumn.width
                wrapMode: Text.Wrap
                visible: backend.confirmSpan
                text: backend.durationSeconds > 0.05
                      ? qsTr("The clip starts on the current frame and ends on the still you chose.")
                      : qsTr("The clip starts on the first still and ends on the second.")
            }
            Label {
                width: confirmColumn.width
                wrapMode: Text.Wrap
                visible: backend.confirmScales
                text: qsTr("This model renders at a lower resolution. The app fits it to the project frame.")
            }
        }
    }

    Dialog {
        id: keyDialog
        objectName: "keyDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: qsTr("API key")
        Material.roundedScale: theme.radius
        focus: true
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        standardButtons: Dialog.Cancel
        onOpened: keyField.forceActiveFocus()

        ColumnLayout {
            implicitWidth: 420
            spacing: 12
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("Paste an xAI API key. It stays on this machine, outside the project.")
            }
            Label {
                text: qsTr("API key")
                color: theme.colors.muted || theme.foreground
            }
            TextField {
                id: keyField
                objectName: "keyField"
                Layout.fillWidth: true
                echoMode: TextInput.Password
                Material.roundedScale: theme.radius
                onAccepted: saveKey.clicked()
            }
            Button {
                id: saveKey
                text: qsTr("Save key")
                highlighted: true
                Material.roundedScale: theme.radius
                Layout.alignment: Qt.AlignRight
                onClicked: {
                    if (backend.setApiKey(keyField.text)) {
                        keyField.text = ""
                        keyDialog.close()
                    }
                }
                contentItem: Label {
                    text: saveKey.text
                    font: saveKey.font
                    color: theme.accentForeground
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }
        }
    }

    Dialog {
        id: silenceDialog
        objectName: "silenceDialog"
        property int afterIndex: -1
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        title: qsTr("Add silence")
        Material.roundedScale: theme.radius
        standardButtons: Dialog.Cancel
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }

        ColumnLayout {
            implicitWidth: 420
            spacing: 12
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                text: qsTr("Seconds of silence")
                color: theme.colors.muted || theme.foreground
            }
            SpinBox {
                id: silenceSeconds
                objectName: "silenceSeconds"
                from: 1
                to: 60
                value: 1
                editable: true
                Material.roundedScale: theme.radius
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("The gap is placed after the selected clip, or at the end when none is selected.")
            }
            Button {
                id: addSilenceButton
                text: qsTr("Add silence")
                highlighted: true
                Material.roundedScale: theme.radius
                Layout.alignment: Qt.AlignRight
                onClicked: {
                    backend.addSilence(silenceDialog.afterIndex, silenceSeconds.value)
                    silenceDialog.close()
                }
                contentItem: Label {
                    text: addSilenceButton.text
                    font: addSilenceButton.font
                    color: theme.accentForeground
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }
        }
    }

    Dialog {
        id: quitDialog
        objectName: "quitDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        title: qsTr("A clip is still being made")
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }
        standardButtons: Dialog.Cancel | Dialog.Ok
        onAccepted: Qt.quit()

        Label {
            text: qsTr("Quit anyway? The segment in progress will be lost.")
        }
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
            border.color: theme.colors.selection
            radius: theme.radius
        }

        ColumnLayout {
            implicitWidth: 520
            spacing: 8
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Repeater {
                model: [
                    { keys: "Ctrl+N", action: qsTr("New project") },
                    { keys: "Ctrl+O", action: qsTr("Open a project") },
                    { keys: "Ctrl+1", action: qsTr("Extend the last 2 seconds") },
                    { keys: "Ctrl+2", action: qsTr("Image to video, Grok Imagine 1.5") },
                    { keys: "Ctrl+3", action: qsTr("Image to video, Grok Imagine 1.5 lite") },
                    { keys: "Ctrl+4", action: qsTr("Image to video, Grok Imagine") },
                    { keys: "Ctrl+5", action: qsTr("Start on one still and end on another") },
                    { keys: "Ctrl+E", action: qsTr("Export") },
                    { keys: "Ctrl+M", action: qsTr("Add a soundtrack clip") },
                    { keys: "Ctrl+G", action: qsTr("Add silence") },
                    { keys: "Ctrl+K", action: qsTr("API key") },
                    { keys: "Ctrl+P", action: qsTr("Play the movie with its soundtrack") },
                    { keys: "Space", action: qsTr("Pause or resume the movie") },
                    { keys: "Ctrl+Z", action: qsTr("Undo the last segment") },
                    { keys: "Ctrl+Shift+Z", action: qsTr("Redo") },
                    { keys: "F1", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Ctrl+Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 24
                    Label {
                        Layout.preferredWidth: 130
                        text: modelData.keys
                        color: theme.accent
                        font.bold: true
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: modelData.action
                    }
                }
            }
        }
    }
}
