import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtMultimedia

ApplicationWindow {
    id: window
    readonly property var t: themeManager.colors
    property string currentPage: "Overview"
    property bool editing: false
    property bool galleryFull: false
    property bool wasMaximized: false
    function toggleFull() {
        if (galleryFull) {
            galleryFull = false
            if (wasMaximized) showMaximized()
            else showNormal()
        } else {
            wasMaximized = window.visibility === Window.Maximized
            galleryFull = true
            showFullScreen()
        }
    }

    property string pendingPage: ""
    function pageDirty() {
        if (currentPage === "Games") return gameSources.dirty
        if (currentPage === "Audio/System") return audioScroll.hasChanges
        if (currentPage === "Video") return mainScroll.videoProfileDraft !== app.videoProfileIndex || mainScroll.videoCodecDraft !== app.videoCodecIndex || mainScroll.videoFpsDraft !== app.videoFps || mainScroll.videoBitrateDraft !== app.videoBitrateMbps || mainScroll.videoEncoderDraft !== app.videoEncoderIndex || mainScroll.videoMonitorDraft !== app.videoMonitorIndex || mainScroll.videoResolutionDraft !== app.videoResolutionIndex || mainScroll.videoRateControlDraft !== app.videoRateControlIndex
        if (currentPage === "Replay/Buffer") return mainScroll.bufferDurationDraft !== app.replayConfiguredSeconds || mainScroll.bufferMemoryDraft !== app.replayMemoryLimitMiB
        if (currentPage === "Settings/Hotkeys") return instantHotkeyInput.text !== app.instantSaveHotkey || selectiveHotkeyInput.text !== app.selectiveSaveHotkey || markerKey.text !== app.markerHotkey
        if (currentPage === "Settings/App") return notificationText.text !== app.notificationMessage
        return false
    }
    function applyCurrentPage() {
        if (currentPage === "Games") return gameSources.apply()
        if (currentPage === "Audio/System") return app.applyAudioSettings(audioScroll.draftDevice, audioScroll.draftEnabled, audioScroll.draftVolume, audioScroll.draftBitrate, audioScroll.draftMicDevice, audioScroll.draftMicEnabled, app.microphoneVolume, audioScroll.draftMergeAudio, audioScroll.draftNoise, audioScroll.draftEcho)
        if (currentPage === "Video") return app.applyVideoSettings(mainScroll.videoFpsDraft, mainScroll.videoBitrateDraft, mainScroll.videoEncoderDraft, app.videoMonitorIds[mainScroll.videoMonitorDraft], mainScroll.videoResolutionDraft, mainScroll.videoRateControlDraft, mainScroll.videoCodecDraft, mainScroll.videoProfileDraft)
        if (currentPage === "Replay/Buffer") return app.applyReplayBufferSettings(mainScroll.bufferDurationDraft, mainScroll.bufferMemoryDraft)
        if (currentPage === "Settings/Hotkeys") return app.applyHotkeys(instantHotkeyInput.text, selectiveHotkeyInput.text, markerKey.text)
        if (currentPage === "Settings/App") return app.setNotificationSettings(notificationCorner.tokens[notificationCorner.currentIndex], notificationText.text, noticeDuration.checked, noticeFilename.checked, noticePath.checked, noticeReplace.checked)
        return true
    }
    function discardCurrentPage() {
        if (currentPage === "Games") gameSources.restore()
        if (currentPage === "Audio/System") { audioScroll.draftDevice = app.audioOutputIndex; audioScroll.draftEnabled = app.systemAudioEnabled; audioScroll.draftVolume = app.audioVolume; audioScroll.draftBitrate = app.audioBitrateKbps; audioScroll.draftMicDevice = app.audioInputIndex; audioScroll.draftMicEnabled = app.microphoneEnabled; audioScroll.draftMergeAudio = app.mergeAudio; audioScroll.draftNoise = app.noiseSuppression; audioScroll.draftEcho = app.echoCancellation }
        if (currentPage === "Video") { mainScroll.videoProfileDraft = app.videoProfileIndex; mainScroll.videoCodecDraft = app.videoCodecIndex; mainScroll.videoFpsDraft = app.videoFps; mainScroll.videoBitrateDraft = app.videoBitrateMbps; mainScroll.videoEncoderDraft = app.videoEncoderIndex; mainScroll.videoMonitorDraft = app.videoMonitorIndex; mainScroll.videoResolutionDraft = app.videoResolutionIndex; mainScroll.videoRateControlDraft = app.videoRateControlIndex }
        if (currentPage === "Replay/Buffer") { mainScroll.bufferDurationDraft = app.replayConfiguredSeconds; mainScroll.bufferMemoryDraft = app.replayMemoryLimitMiB }
        if (currentPage === "Settings/Hotkeys") { instantHotkeyInput.text = app.instantSaveHotkey; selectiveHotkeyInput.text = app.selectiveSaveHotkey; markerKey.text = app.markerHotkey }
        if (currentPage === "Settings/App") notificationText.text = app.notificationMessage
    }
    Dialog {
        id: unsavedDialog
        anchors.centerIn: parent
        modal: true
        closePolicy: Popup.CloseOnEscape
        width: Math.min(520, window.width - 40)
        padding: 24
        background: Rectangle { color: window.t.elevatedSurface; radius: 8; antialiasing: true; border.width: 1; border.color: window.t.borderColor }
        contentItem: ColumnLayout {
            spacing: 18
            Label { text: qsTr("Unsaved changes"); color: window.t.textPrimary; font.pixelSize: 18; font.weight: Font.DemiBold }
            RowLayout {
                Layout.fillWidth: true
                spacing: 16
                Label { text: "⚠"; color: "#d99800"; font.pixelSize: 32; Layout.alignment: Qt.AlignTop }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 10
                    Label { Layout.fillWidth: true; text: qsTr("Save changes before leaving this page?"); color: window.t.textPrimary; wrapMode: Text.Wrap }
                    Label { Layout.fillWidth: true; text: qsTr("If you don't save, changes on this page will be lost."); color: window.t.textSecondary; wrapMode: Text.Wrap }
                }
            }
            RowLayout {
                Layout.alignment: Qt.AlignHCenter
                spacing: 8
                ActionButton { text: qsTr("Save"); prominent: true; onClicked: { if (window.applyCurrentPage()) { unsavedDialog.close(); window.currentPage = window.pendingPage } else toast.show(qsTr("Could not save settings"), false) } }
                ActionButton { text: qsTr("Discard"); onClicked: { window.discardCurrentPage(); unsavedDialog.close(); window.currentPage = window.pendingPage } }
            }
        }
    }
    component ColorWheel: Canvas {
                implicitWidth: 280; implicitHeight: 280
                onPaint: {
                    const ctx = getContext("2d")
                    ctx.reset()
                    const cx = width / 2, cy = height / 2, outer = width / 2 - 2, inner = outer * 0.24
                    for (let ring = 0; ring < 8; ++ring) {
                        const r0 = inner + (outer - inner) * ring / 8
                        const r1 = inner + (outer - inner) * (ring + 1) / 8
                        for (let sector = 0; sector < 48; ++sector) {
                            const a0 = sector * 2 * Math.PI / 48, a1 = (sector + 1) * 2 * Math.PI / 48
                            ctx.beginPath(); ctx.arc(cx, cy, r1, a0, a1); ctx.arc(cx, cy, r0, a1, a0, true); ctx.closePath()
                            ctx.fillStyle = Qt.hsva(sector / 48, (ring + 1) / 8, 1 - ring * 0.025, 1)
                            ctx.fill()
                        }
                    }
                }
                MouseArea {
                    anchors.fill: parent
                    function select(x, y) {
                        const dx = x - width / 2, dy = y - height / 2
                        const radius = Math.sqrt(dx * dx + dy * dy), outer = width / 2 - 2, inner = outer * 0.24
                        if (radius < inner || radius > outer) return
                        const hue = (Math.atan2(dy, dx) / (2 * Math.PI) + 1) % 1
                        const ring = Math.min(7, Math.floor((radius - inner) / (outer - inner) * 8))
                        themeManager.accent = Qt.hsva(Math.floor(hue * 48) / 48, (ring + 1) / 8, 1 - ring * 0.025, 1).toString()
                    }
                    onPressed: function(mouse) { select(mouse.x, mouse.y) }
                    onPositionChanged: function(mouse) { if (pressed) select(mouse.x, mouse.y) }
                }
    }
    function requestPage(page) {
        if (page === currentPage) return
        if (pageDirty()) { pendingPage = page; unsavedDialog.open() } else currentPage = page
    }
    readonly property string installBlockReason: {
        if (exportBusy)
            return qsTr("Wait for saving, trimming or export to finish before installing.")
        if ((window.editing && app.library.editor.dirty) || app.library.sequence.dirty)
            return qsTr("Save your project or discard your edits before installing.")
        if (app.selectiveSaveSeconds > 0)
            return qsTr("Save the selected replay or close the duration menu first.")
        if (window.pageDirty()) return qsTr("Save or discard your settings changes before installing.")
        return ""
    }
    Binding { target: updater; property: "installBlocked"; value: !!window.installBlockReason }

    function showUpdates() {
        updateDialog.open()
        if (updater.state === "idle") updater.check()
    }

    Connections {
        target: updater
        function onUpdateAvailable(version) {
            if (window.active && !updateDialog.visible)
                toast.show(qsTr("DesktopReplay %1 is available").arg(version), true)
        }
        function onReadyToInstall(version) {
            if (window.active && !updateDialog.visible)
                toast.show(qsTr("Version %1 is ready to install").arg(version), true)
        }
    }

    Dialog {
        id: updateDialog
        objectName: "updateDialog"
        readonly property string phase: updater.state
        readonly property bool downloading: phase === "downloading"
        readonly property bool busy: downloading || phase === "checking" || phase === "verifying" || phase === "launching"
        readonly property bool failed: phase === "checkFailed" || phase === "downloadFailed"
        readonly property int percent: updater.size > 0 ? Math.floor(100 * updater.received / updater.size) : 0
        readonly property string statusText: {
            switch (phase) {
            case "checking": return qsTr("Checking GitHub for updates…")
            case "current": return qsTr("You have the latest version")
            case "available": return qsTr("DesktopReplay %1 is available").arg(updater.version)
            case "downloading": return qsTr("Downloading %1 · %2%").arg(updater.version).arg(percent)
            case "verifying": return qsTr("Verifying the installer (SHA-256)…")
            case "ready": return qsTr("Version %1 is ready to install").arg(updater.version)
            case "launching": return qsTr("Starting the installer…")
            case "checkFailed": return qsTr("Could not check for updates")
            case "downloadFailed": return qsTr("Update failed")
            default: return qsTr("Updates")
            }
        }
        readonly property string detail: {
            if (failed) {
                switch (updater.error) {
                case "disk": return qsTr("Could not read or write the installer. Check free disk space and try again.")
                case "metadata": return qsTr("GitHub returned invalid release information. Try again later.")
                case "integrity": return qsTr("The file size or SHA-256 did not match. The installer was discarded.")
                case "launch": return qsTr("Could not start the installer. Download it again or open GitHub.")
                default: return qsTr("Check your internet connection and try again. (%1)").arg(updater.error)
                }
            }
            if (phase === "available" && !updater.canDownload)
                return qsTr("The installer or its checksum is not available yet. We will check again in 15 minutes.")
            if (phase === "ready") {
                if (window.installBlockReason) return window.installBlockReason
                return qsTr("Installation will close DesktopReplay and clear the replay buffer. Save any clips you need first.")
            }
            if (phase === "available" || downloading) {
                const total = (updater.size / 1048576).toFixed(1)
                return downloading ? qsTr("%1 of %2 MiB").arg((updater.received / 1048576).toFixed(1)).arg(total)
                                   : qsTr("Windows installer · %1 MiB").arg(total)
            }
            return phase === "current" ? qsTr("DesktopReplay checks automatically every 6 hours.") : ""
        }
        anchors.centerIn: parent
        modal: true
        width: Math.min(496, window.width - 40)
        padding: 24
        closePolicy: Popup.CloseOnEscape
        background: Rectangle { radius: 10; color: window.t.elevatedSurface; border.color: window.t.borderColor }
        contentItem: ColumnLayout {
            spacing: 14
            RowLayout {
                Layout.fillWidth: true
                Label { text: qsTr("Updates"); color: window.t.textPrimary; font.pixelSize: 20; font.weight: Font.DemiBold }
                Item { Layout.fillWidth: true }
                Label { text: qsTr("Installed · %1").arg(app.version); color: window.t.textSecondary; font.pixelSize: 13 }
            }
            Label {
                Layout.fillWidth: true
                text: updateDialog.statusText
                color: updateDialog.failed ? window.t.errorColor : window.t.textPrimary
                font.weight: Font.DemiBold
                wrapMode: Text.Wrap
            }
            ProgressBar {
                Layout.fillWidth: true
                visible: updateDialog.busy
                indeterminate: visible && !updateDialog.downloading
                value: updater.size > 0 ? updater.received / updater.size : 0
                id: downloadBar
                objectName: "downloadBar"
                implicitHeight: 8
                background: Rectangle { radius: 4; color: window.t.textSecondary; opacity: 0.32 }
                contentItem: Item {
                    Rectangle {
                        objectName: "downloadFill"
                        height: parent.height
                        width: parent.width * (downloadBar.indeterminate ? 0.3 : downloadBar.visualPosition)
                        radius: 4
                        color: window.t.accentColor
                        x: downloadBar.indeterminate ? (parent.width - width) * phase : 0
                        property real phase: 0
                        SequentialAnimation on phase {
                            running: downloadBar.visible && downloadBar.indeterminate
                            loops: Animation.Infinite
                            NumberAnimation { to: 1; duration: 720 }
                            NumberAnimation { to: 0; duration: 720 }
                        }
                    }
                }
            }
            Label {
                Layout.fillWidth: true
                visible: text.length > 0
                text: updateDialog.detail
                wrapMode: Text.Wrap
                color: window.t.textSecondary
            }
            RowLayout {
                Layout.fillWidth: true
                ActionButton {
                    visible: !updateDialog.busy && updateDialog.phase !== "ready"
                    text: qsTr("GitHub")
                    onClicked: Qt.openUrlExternally("https://github.com/iammaivseee/DesktopReplay/releases/latest")
                }
                Item { Layout.fillWidth: true }
                ActionButton {
                    objectName: "hideUpdate"
                    text: updateDialog.downloading ? qsTr("Hide") : qsTr("Close")
                    onClicked: updateDialog.close()
                }
                ActionButton {
                    visible: updateDialog.downloading
                    text: qsTr("Cancel")
                    onClicked: updater.cancel()
                }
                ActionButton {
                    visible: !updateDialog.busy && updateDialog.phase !== "ready"
                    prominent: !updater.canDownload
                    text: qsTr("Check again")
                    onClicked: updater.check()
                }
                ActionButton {
                    visible: updater.canDownload && !updateDialog.busy && updateDialog.phase !== "ready"
                    prominent: true
                    text: qsTr("Download")
                    onClicked: updater.download()
                }
                ActionButton {
                    visible: updateDialog.phase === "ready"
                    objectName: "installUpdate"
                    enabled: !updater.installBlocked
                    prominent: true
                    text: qsTr("Close and install")
                    onClicked: updater.install()
                }
            }
        }
    }

    function requestSave(seconds) {
        if (!app.replayActive)
            return
        if (app.saveReplay(seconds))
            toast.show(qsTr("Saving replay…"), true)
    }

    width: 1000
    height: 720
    minimumWidth: 760
    minimumHeight: 540
    visible: !startInBackground
    readonly property bool exportBusy: app.replayPendingExports > 0 || app.library.progress >= 0
        || app.library.editor.progress >= 0 || app.library.sequence.progress >= 0
    readonly property bool unsavedWork: (window.editing && app.library.editor.dirty)
        || app.library.sequence.dirty || window.pageDirty() || app.selectiveSaveSeconds > 0
    property bool quitConfirmed: false
    function requestQuit() {
        if (!exportBusy && !unsavedWork) { quitConfirmed = true; Qt.quit(); return }
        window.showNormal()
        window.raise()
        window.requestActivate()
        confirmQuit.open()
    }
    Dialog {
        id: confirmQuit
        objectName: "confirmQuit"
        modal: true
        width: Math.min(440, window.width - 40)
        anchors.centerIn: parent
        title: qsTr("Quit DesktopReplay?")
        contentItem: ColumnLayout {
            Label {
                Layout.fillWidth: true
                color: window.t.textPrimary
                wrapMode: Text.Wrap
                text: window.exportBusy ? qsTr("Wait for the current export or cancel it before quitting.")
                    : qsTr("Unsaved work will be lost. Return to the app to save it first.")
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                ActionButton { text: qsTr("Back"); prominent: true; onClicked: confirmQuit.close() }
                ActionButton {
                    visible: !window.exportBusy
                    text: qsTr("Quit without saving")
                    onClicked: {
                        if (window.exportBusy) return
                        window.quitConfirmed = true
                        Qt.quit()
                    }
                }
            }
        }
    }
    onClosing: function(close) {
        if (quitConfirmed) return
        if (!trayAvailable && (exportBusy || unsavedWork)) {
            close.accepted = false
            requestQuit()
        } else if (trayAvailable) {
            close.accepted = false
            window.hide()
        }
    }
    title: qsTr("DesktopReplay")
    color: t.windowBackground

    // The Basic style ships a light palette. Mirroring the active theme into
    // the inherited palette keeps labels, popups and dialogs readable in both
    // light and dark modes.
    palette.window: t.windowBackground
    palette.windowText: t.textPrimary
    palette.base: t.controlBackground
    palette.alternateBase: t.surfaceBackground
    palette.text: t.textPrimary
    palette.button: t.controlBackground
    palette.buttonText: t.textPrimary
    palette.brightText: t.accentForeground
    palette.highlight: t.accentColor
    palette.highlightedText: t.accentForeground
    palette.toolTipBase: t.elevatedSurface
    palette.toolTipText: t.textPrimary
    palette.placeholderText: t.textDisabled
    palette.mid: t.borderColor
    palette.dark: t.controlPressedBackground
    palette.light: t.elevatedSurface
    palette.midlight: t.controlHoverBackground

    font.family: "Segoe UI Variable Text"
    font.pixelSize: 14

    // ---------------------------------------------------------------------
    // Reusable pieces. These are intentionally local to the foundation shell;
    // they move into ui/components when the full design system is built.
    // ---------------------------------------------------------------------
    function saveNotificationSettings() {
        if (!app.setNotificationSettings(notificationCorner.tokens[notificationCorner.currentIndex], notificationText.text, noticeDuration.checked, noticeFilename.checked, noticePath.checked, noticeReplace.checked))
            toast.show(qsTr("Could not save notification settings"), false)
    }

    component ThemedSwitch: Switch {
        id: toggle
        indicator: Rectangle {
            implicitWidth: 42; implicitHeight: 24; radius: 12
            color: toggle.checked ? window.t.accentColor : "#808080"
            Rectangle {
                width: 18; height: 18; radius: 9
                x: toggle.checked ? parent.width - width - 3 : 3
                anchors.verticalCenter: parent.verticalCenter
                color: "white"
            }
        }
    }

    component ThemedTextField: TextField {
        id: field
        color: window.t.textPrimary
        selectionColor: window.t.accentColor
        selectedTextColor: window.t.accentForeground
        background: Rectangle {
            color: window.t.controlBackground
            radius: 4
            border.width: 1
            border.color: field.activeFocus ? window.t.focusOutline : "#888888"
        }
    }

    component ThemedSpinBox: SpinBox {
        id: spin
        leftInset: 0; rightInset: 0; topInset: 0; bottomInset: 0
        implicitWidth: 150; implicitHeight: 40
        leftPadding: 34; rightPadding: 34
        contentItem: TextInput {
            text: spin.displayText
            color: window.t.textPrimary
            selectionColor: window.t.accentColor
            selectedTextColor: window.t.accentForeground
            horizontalAlignment: TextInput.AlignHCenter
            verticalAlignment: TextInput.AlignVCenter
            readOnly: !spin.editable
            validator: spin.validator
            inputMethodHints: spin.inputMethodHints
        }
        down.indicator: Item {
            x: 0; width: 34; height: spin.height
            Text { anchors.centerIn: parent; text: "−"; color: window.t.textPrimary; font.pixelSize: 20 }
        }
        up.indicator: Item {
            x: spin.width - width; width: 34; height: spin.height
            Text { anchors.centerIn: parent; text: "+"; color: window.t.textPrimary; font.pixelSize: 20 }
        }
        background: Rectangle {
            color: window.t.controlBackground
            radius: 4
            border.width: 1
            border.color: spin.activeFocus ? window.t.focusOutline : (themeManager.mode === "dark" ? "#707070" : "#999999")
        }
    }

    component ThemedSlider: Slider {
        id: slider
        implicitWidth: 180
        implicitHeight: 32
        background: Rectangle {
            x: slider.leftPadding + slider.handle.width / 2
            y: slider.topPadding + slider.availableHeight / 2 - height / 2
            width: Math.max(0, slider.availableWidth - slider.handle.width)
            height: 8
            radius: 4
            color: "#888888"
            Rectangle { width: slider.position * parent.width; height: parent.height; radius: 4; color: window.t.accentColor }
        }
        handle: Rectangle {
            x: slider.leftPadding + slider.visualPosition * (slider.availableWidth - width)
            y: slider.topPadding + slider.availableHeight / 2 - height / 2
            width: 18; height: 18; radius: 9
            color: window.t.accentColor
            border.width: 1
            border.color: window.t.focusOutline
        }
    }

    component PlayerButton: ToolButton {
        id: glyph
        required property string symbol
        required property string label
        property bool activated: false
        implicitWidth: 32
        implicitHeight: 32
        padding: 5
        Accessible.name: label
        ToolTip.visible: hovered || activeFocus
        ToolTip.delay: 450
        ToolTip.text: label
        opacity: enabled ? 1 : 0.4
        background: Rectangle {
            radius: 5
            color: glyph.pressed || glyph.activated ? window.t.controlPressedBackground
                : glyph.hovered ? window.t.controlHoverBackground : "transparent"
            border.color: glyph.activeFocus ? window.t.accentColor : "transparent"
        }
        contentItem: Canvas {
            property string shape: glyph.symbol
            property color ink: glyph.activated ? window.t.accentColor : window.t.textPrimary
            onShapeChanged: requestPaint()
            onInkChanged: requestPaint()
            onPaint: {
                const c = getContext("2d")
                c.reset()
                c.scale(width / 24, height / 24)
                c.lineWidth = 1.8; c.lineJoin = "round"; c.lineCap = "round"
                c.strokeStyle = ink; c.fillStyle = ink
                function line(a) {
                    c.beginPath(); c.moveTo(a[0], a[1])
                    for (let i=2; i<a.length; i+=2) c.lineTo(a[i],a[i+1])
                    c.stroke()
                }
                function circle(x,y,r) { c.beginPath(); c.arc(x,y,r,0,Math.PI*2); c.stroke() }
                switch (shape) {
                case "play": line([6,4,19,12,6,20,6,4]); c.fill(); break
                case "pause": c.fillRect(6,4,4,16); c.fillRect(14,4,4,16); break
                case "back15": case "forward15":
                    c.save()
                    if (shape === "forward15") { c.translate(24,0); c.scale(-1,1) }
                    c.beginPath(); c.arc(12,13,9,-2.14,3.8); c.stroke()
                    line([7,1,7,6,12,6]); c.restore()
                    c.font = "bold 10px Segoe UI"; c.textAlign = "center"; c.fillText("15",12,17); break
                case "prev": case "next":
                    if (shape === "prev") { c.translate(24,0); c.scale(-1,1) }
                    line([5,5,15,12,5,19,5,5]); line([18,5,18,19]); break
                case "mute": case "sound":
                    line([3,9,7,9,12,5,12,19,7,15,3,15,3,9])
                    if (shape === "mute") { line([16,9,22,15]); line([22,9,16,15]) }
                    else { for (const r of [5,9]) { c.beginPath(); c.arc(11,12,r,-0.75,0.75); c.stroke() } }
                    break
                case "full": case "small":
                    for (let i=0;i<4;i++) {
                        line(shape === "full" ? [4,10,4,4,10,4] : [4,10,10,10,10,4])
                        c.translate(24,0); c.rotate(Math.PI/2)
                    }
                    break
                case "in": case "out":
                    if (shape === "out") { c.translate(24,0); c.scale(-1,1) }
                    line([10,4,5,4,5,20,10,20]); line([20,12,9,12]); line([13,8,9,12,13,16]); break
                case "reset": case "undo": case "redo":
                    if (shape === "redo") { c.translate(24,0); c.scale(-1,1) }
                    c.beginPath(); c.arc(12,12,8,-2.8,shape === "reset" ? 2.45 : 1.56); c.stroke()
                    line([4,4,4,10,10,10]); break
                case "cut":
                    circle(6,6,3); circle(6,18,3); line([8,8,20,20]); line([8,16,20,4]); break
                case "edit":
                    line([4,4,4,20]); line([20,4,20,20]); line([4,8,20,8]); line([4,16,20,16]); line([12,4,12,20]); break
                case "delete":
                    line([3,6,21,6]); line([9,6,9,3,15,3,15,6]); line([6,6,7,20,17,20,18,6]); line([10,10,10,16]); line([14,10,14,16]); break
                case "plus": line([5,12,19,12]); line([12,5,12,19]); break
                case "minus": line([5,12,19,12]); break
                }
            }
        }
    }

    component ActionButton: Button {
        id: control
        property bool prominent: false
        implicitHeight: 32
        leftPadding: 12
        rightPadding: 12
        hoverEnabled: true
        font.family: window.font.family
        font.pixelSize: 13
        contentItem: Text {
            text: control.text
            font: control.font
            color: control.prominent ? window.t.accentForeground : window.t.textPrimary
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
        background: Rectangle {
            radius: 4
            color: control.prominent
                   ? (control.pressed ? Qt.darker(window.t.accentColor, 1.1)
                                      : control.hovered ? window.t.accentHoverColor : window.t.accentColor)
                   : (control.pressed ? window.t.controlPressedBackground
                                      : control.hovered ? window.t.controlHoverBackground
                                                        : window.t.controlBackground)
            border.width: 1
            border.color: control.activeFocus || control.prominent ? window.t.accentColor : "#888888"
            opacity: control.enabled ? 1 : 0.6
        }
        focusPolicy: Qt.StrongFocus
    }

    component ThemedComboBox: ComboBox {
        id: box
        property int resolutionMonitorIndex: -1
        implicitHeight: 32
        font.pixelSize: 13

        background: Rectangle {
            radius: 4
            color: box.hovered ? window.t.controlHoverBackground : window.t.controlBackground
            border.width: 1
            border.color: box.activeFocus ? window.t.focusOutline : window.t.borderColor
        }
        contentItem: Text {
            leftPadding: 10
            rightPadding: box.indicator.width + 8
            text: box.displayText
            color: window.t.textPrimary
            font: box.font
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
        indicator: Item {
            width: 10; height: 6
            x: box.width - width - 10
            y: box.topPadding + (box.availableHeight - height) / 2
            Repeater {
                model: 2
                Rectangle {
                    required property int index
                    x: index * 4; y: 2; width: 6; height: 1.5
                    rotation: index ? -45 : 45
                    color: window.t.textSecondary
                }
            }
        }
        popup: Popup {
            y: box.height + 4
            width: box.width
            implicitHeight: Math.min(contentItem.implicitHeight + 8, 240)
            padding: 4
            background: Rectangle {
                color: window.t.elevatedSurface
                radius: 4
                border.width: 1
                border.color: window.t.borderColor
            }
            contentItem: ListView {
                clip: true
                implicitHeight: contentHeight
                model: box.delegateModel
                currentIndex: box.highlightedIndex
                ScrollIndicator.vertical: ScrollIndicator {}
            }
        }
        delegate: ItemDelegate {
            width: box.width - 8
            text: modelData
            enabled: box.resolutionMonitorIndex < 0
                     || app.canUseVideoResolution(index, box.resolutionMonitorIndex)
            highlighted: false
            contentItem: Text {
                leftPadding: 8
                text: parent.text
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: parent.enabled ? window.t.textPrimary : window.t.textSecondary
                verticalAlignment: Text.AlignVCenter
            }
            background: Rectangle {
                radius: 3
                color: parent.highlighted ? window.t.controlPressedBackground
                                          : parent.hovered ? window.t.controlHoverBackground
                                                           : "transparent"
            }
        }
    }

    component SettingRow: Item {        id: row
        property string title
        property string value
        property string description
        default property alias content: host.data
        Layout.fillWidth: true
        implicitHeight: Math.max(56, textColumn.implicitHeight + 20)

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 4
            anchors.rightMargin: 4
            spacing: 16

            ColumnLayout {
                id: textColumn
                Layout.fillWidth: true
                spacing: 2
                Label {
                    Layout.fillWidth: true
                    text: row.title
                    color: window.t.textPrimary
                    font.pixelSize: 14
                    elide: Text.ElideRight
                }
                Label {
                    Layout.fillWidth: true
                    text: row.value.length > 0 ? row.value : row.description
                    visible: text.length > 0
                    color: window.t.textSecondary
                    font.pixelSize: 12
                    wrapMode: Text.Wrap
                    elide: row.value.length > 0 && row.description.length === 0 ? Text.ElideMiddle : Text.ElideNone
                }
            }

            Item {
                id: host
                Layout.alignment: Qt.AlignVCenter
                implicitWidth: childrenRect.width
                implicitHeight: childrenRect.height
            }
        }
    }

    component Panel: Rectangle {
        id: panel
        property string heading
        default property alias content: body.data
        Layout.fillWidth: true
        implicitHeight: layout.implicitHeight + 32
        radius: 8
        color: window.t.surfaceBackground
        border.width: 1
        border.color: window.t.borderColor

        ColumnLayout {
            id: layout
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 16
            spacing: 8

            Label {
                visible: panel.heading.length > 0
                text: panel.heading
                color: window.t.textPrimary
                font.pixelSize: 16
                font.weight: Font.DemiBold
            }
            Rectangle {
                visible: panel.heading.length > 0
                Layout.fillWidth: true
                Layout.topMargin: 4
                Layout.bottomMargin: 4
                height: 1
                color: window.t.dividerColor
            }
            ColumnLayout {
                id: body
                Layout.fillWidth: true
                spacing: 0
            }
        }
    }


    function durationLabel(seconds) {
        const minutes = Math.floor(seconds / 60)
        const rest = seconds % 60
        if (!minutes) return qsTr("%1 s").arg(rest)
        if (!rest) return qsTr("%1 min").arg(minutes)
        return qsTr("%1 min %2 s").arg(minutes).arg(rest)
    }

    component PresetEditor: ColumnLayout {
        id: editor
        Layout.fillWidth: true
        spacing: 10
        property bool compact: false
        property bool editing: false
        property int original: 0
        property string failure: ""
        readonly property int count: app.replayPresets.length
        readonly property int total: Number(minutes.text) * 60 + Number(seconds.text)
        readonly property bool inRange: total >= 1 && total <= 1800
                                          && (Number(minutes.text) === 0 || Number(seconds.text) < 60)
        readonly property bool duplicate: total !== original && app.replayPresets.indexOf(total) >= 0
        signal replaced(int oldValue, int newValue)

        function begin(value) {
            failure = ""
            original = value
            minutes.text = value ? String(Math.floor(value / 60)) : ""
            seconds.text = value ? String(value % 60) : ""
            editing = true
            minutes.forceActiveFocus()
            minutes.selectAll()
        }
        function cancel() {
            failure = ""
            editing = false
            original = 0
            minutes.text = ""
            seconds.text = ""
        }
        function persist(oldValue, newValue) {
            failure = app.changeReplayPreset(oldValue, newValue)
            if (failure.length) return
            cancel()
            replaced(oldValue, newValue)
            if (!oldValue) Qt.callLater(function() { cards.positionViewAtBeginning() })
        }
        function accept() {
            if (editing && inRange && !duplicate) persist(original, total)
        }
        onVisibleChanged: if (!visible && editing) cancel()

        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            Label {
                Layout.fillWidth: true
                color: window.t.textSecondary
                font.pixelSize: 13
                wrapMode: Text.Wrap
                text: editor.count >= app.replayPresetLimit
                      ? qsTr("Limit reached. Remove a duration to add another.")
                      : qsTr("Choose a duration with its number key.")
            }
            Label {
                text: editor.count + " / " + app.replayPresetLimit
                color: window.t.textSecondary
                font.weight: Font.DemiBold
            }
            ActionButton {
                objectName: "addDuration"
                text: qsTr("+ Add")
                visible: !editor.editing
                enabled: editor.count < app.replayPresetLimit
                prominent: true
                onClicked: editor.begin(0)
            }
        }

        Rectangle {
            visible: editor.editing
            Layout.fillWidth: true
            implicitHeight: entry.implicitHeight + 24
            color: window.t.controlBackground
            border.color: window.t.accentColor
            radius: 8
            ColumnLayout {
                id: entry
                anchors { left: parent.left; right: parent.right; top: parent.top; margins: 12 }
                spacing: 8
                Label {
                    text: editor.original ? qsTr("Edit duration") : qsTr("New duration")
                    font.weight: Font.DemiBold
                    color: window.t.textPrimary
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    ThemedTextField {
                        id: minutes
                        objectName: "durationMinutes"
                        Layout.preferredWidth: 62
                        implicitHeight: 34
                        horizontalAlignment: TextInput.AlignHCenter
                        placeholderText: "00"
                        placeholderTextColor: window.t.textSecondary
                        maximumLength: 2
                        validator: RegularExpressionValidator { regularExpression: /[0-9]{0,2}/ }
                        inputMethodHints: Qt.ImhDigitsOnly
                        Accessible.name: qsTr("Minutes")
                        onAccepted: editor.accept()
                        Keys.onEscapePressed: editor.cancel()
                    }
                    Label { text: qsTr("min"); color: window.t.textSecondary }
                    ThemedTextField {
                        id: seconds
                        objectName: "durationSeconds"
                        Layout.preferredWidth: 68
                        implicitHeight: 34
                        horizontalAlignment: TextInput.AlignHCenter
                        placeholderText: "00"
                        placeholderTextColor: window.t.textSecondary
                        maximumLength: 4
                        validator: RegularExpressionValidator { regularExpression: /[0-9]{0,4}/ }
                        inputMethodHints: Qt.ImhDigitsOnly
                        Accessible.name: qsTr("Seconds")
                        onAccepted: editor.accept()
                        Keys.onEscapePressed: editor.cancel()
                    }
                    Label { text: qsTr("sec"); color: window.t.textSecondary }
                    Item { Layout.fillWidth: true }
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: editor.duplicate || (editor.total > 0 && !editor.inRange)
                           ? window.t.warningColor : window.t.textSecondary
                    text: editor.duplicate ? qsTr("This duration is already in the list.")
                        : Number(minutes.text) > 0 && Number(seconds.text) >= 60
                        ? qsTr("Use 0–59 seconds with minutes.")
                        : qsTr("From 1 second to 30 minutes")
                }
                RowLayout {
                    Layout.fillWidth: true
                    Item { Layout.fillWidth: true }
                    ActionButton { text: qsTr("Cancel"); onClicked: editor.cancel() }
                    ActionButton {
                        objectName: "confirmDuration"
                        text: editor.original ? qsTr("Save") : qsTr("Add")
                        prominent: true
                        enabled: editor.inRange && !editor.duplicate
                        onClicked: editor.accept()
                    }
                }
            }
        }
        Label {
            visible: editor.failure.length > 0
            Layout.fillWidth: true
            color: window.t.errorColor
            wrapMode: Text.Wrap
            text: editor.failure
        }
        Label {
            visible: !editor.count && !editor.editing
            Layout.fillWidth: true
            verticalAlignment: Text.AlignVCenter
            horizontalAlignment: Text.AlignHCenter
            padding: 18
            color: window.t.textSecondary
            text: qsTr("Add your first duration")
        }
        ListView {
            id: cards
            objectName: "durationCards"
            visible: editor.count > 0
            Layout.fillWidth: true
            Layout.preferredHeight: Math.max(0, Math.min(editor.count, editor.compact ? (editor.editing ? 3 : 6) : 6) * 52 - 6)
            clip: true
            spacing: 6
            verticalLayoutDirection: ListView.BottomToTop
            boundsBehavior: Flickable.StopAtBounds
            interactive: contentHeight > height
            ScrollBar.vertical: ScrollBar { policy: cards.interactive ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff }
            model: Array.from(app.replayPresets).reverse()
            delegate: Rectangle {
                id: card
                required property int modelData
                required property int index
                readonly property int keyNumber: (editor.count - index) % 10
                width: cards.width - (cards.interactive ? 14 : 0)
                height: 46
                radius: 8
                color: window.t.controlBackground
                border.color: editor.original === modelData ? window.t.accentColor : window.t.borderColor
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 6
                    spacing: 12
                    Rectangle {
                        implicitWidth: 26
                        implicitHeight: 26
                        radius: 5
                        color: window.t.surfaceBackground
                        border.color: window.t.borderColor
                        Label {
                            anchors.centerIn: parent
                            text: card.keyNumber
                            font.pixelSize: 13
                            font.weight: Font.DemiBold
                            color: window.t.textSecondary
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        text: window.durationLabel(card.modelData)
                        color: window.t.textPrimary
                        font.pixelSize: 15
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                    }
                    ActionButton {
                        objectName: "editDuration_" + card.modelData
                        enabled: !editor.editing
                        text: qsTr("Edit")
                        onClicked: editor.begin(card.modelData)
                    }
                    Button {
                        id: remove
                        objectName: "removeDuration_" + card.modelData
                        padding: 6
                        implicitWidth: 34
                        implicitHeight: 34
                        hoverEnabled: true
                        enabled: !editor.editing
                        Accessible.name: qsTr("Remove %1").arg(window.durationLabel(card.modelData))
                        ToolTip.text: Accessible.name
                        ToolTip.visible: hovered
                        ToolTip.delay: 450
                        onClicked: editor.persist(card.modelData, 0)
                        background: Rectangle {
                            radius: 6
                            color: remove.hovered ? window.t.controlHoverBackground : "transparent"
                            border.color: remove.visualFocus ? window.t.focusOutline : "transparent"
                        }
                        contentItem: Item {
                            id: trash
                            readonly property color ink: !remove.enabled ? window.t.textDisabled :
                                                         remove.hovered ? window.t.errorColor : window.t.textSecondary
                            Item {
                                width: 16
                                height: 16
                                anchors.centerIn: parent
                                Rectangle { x: 5; y: 1; width: 6; height: 3; radius: 1; color: trash.ink }
                                Rectangle { x: 1; y: 3; width: 14; height: 2; radius: 1; color: trash.ink }
                                Rectangle {
                                    x: 3; y: 4; width: 10; height: 11
                                    radius: 2
                                    color: "transparent"
                                    border.color: trash.ink
                                    border.width: 1
                                }
                                Rectangle { x: 6; y: 7; width: 1; height: 5; color: trash.ink }
                                Rectangle { x: 9; y: 7; width: 1; height: 5; color: trash.ink }
                            }
                        }
                    }
                }
            }
        }
    }

    Shortcut {
        sequence: app.instantSaveHotkey
        context: Qt.WindowShortcut
        enabled: app.replayActive && !app.instantHotkeyActive
        onActivated: app.saveInstantReplay()
    }
    Shortcut {
        sequence: app.selectiveSaveHotkey
        context: Qt.WindowShortcut
        enabled: app.replayActive && !app.selectiveHotkeyActive
        onActivated: app.requestSelectiveSave()
    }

    Dialog {
        id: durationDialog
        objectName: "durationDialog"
        title: editPresets ? qsTr("Duration presets") : qsTr("Save a replay")
        modal: true
        parent: Overlay.overlay
        width: Math.min(480, window.width - 40)
        x: Math.round((parent.width - width) / 2)
        y: Math.round((parent.height - height) / 2)
        padding: 20
        property string mode: "preset"
        property real presetSeconds: 60
        property bool editPresets: false
        readonly property real selectedSeconds: mode === "entire" ? app.selectiveSaveSeconds
                                                : mode === "custom" ? Number(customSeconds.text) : presetSeconds
        readonly property bool validSelection: selectedSeconds > 0 && !menuPresets.editing
                                               && (mode !== "custom" || customSeconds.acceptableInput)
        onOpened: {
            editPresets = false
            includeMicrophone.checked = app.selectionHasMicrophone
            const selected = app.initialReplayDuration()
            presetSeconds = selected
            customSeconds.text = String(selected)
            mode = app.replayPresets.indexOf(selected) >= 0 ? "preset" : app.customDurationEnabled ? "custom" : "entire"
            selectionScroll.forceActiveFocus()
        }
        onClosed: app.cancelSelectiveSave()
        function saveSelection() {
            if (validSelection && app.saveSelectiveReplay(selectedSeconds, includeMicrophone.checked)) {
                toast.show(qsTr("Saving replay…"), true)
                close()
            }
        }
        function editingText() {
            let item = window.activeFocusItem
            while (item) {
                if (item instanceof TextInput || item instanceof TextEdit) return true
                item = item.parent
            }
            return false
        }
        Repeater {
            model: Math.min(app.replayPresetLimit, app.replayPresets.length)
            Item {
                required property int index
                Shortcut {
                    sequence: String((index + 1) % 10)
                    context: Qt.WindowShortcut
                    autoRepeat: false
                    enabled: durationDialog.visible && !durationDialog.editPresets && !durationDialog.editingText()
                    onActivated: {
                        durationDialog.presetSeconds = app.replayPresets[index]
                        durationDialog.mode = "preset"
                    }
                }
            }
        }
        background: Rectangle {
            color: window.t.surfaceBackground
            radius: 12
            border.color: window.t.borderColor
        }
        header: Label {
            text: durationDialog.title
            color: window.t.textPrimary
            font.pixelSize: 22
            font.weight: Font.DemiBold
            padding: 20
            bottomPadding: 4
        }
        contentItem: ScrollView {
            id: selectionScroll
            implicitHeight: Math.min(selectionContent.implicitHeight, window.height - 190)
            clip: true
            contentWidth: availableWidth
            focus: true
            ColumnLayout {
                id: selectionContent
                width: selectionScroll.availableWidth
                spacing: 14
                Label {
                    Layout.fillWidth: true
                    text: qsTr("%1 s available · end fixed at menu opening").arg(app.selectiveSaveSeconds.toFixed(1))
                    color: window.t.textSecondary
                    wrapMode: Text.Wrap
                }
                Label {
                    visible: app.replayPresets.length > 0 && !durationDialog.editPresets
                    text: qsTr("Quick durations")
                    color: window.t.textPrimary
                    font.weight: Font.DemiBold
                }
                Flow {
                    Layout.fillWidth: true
                    visible: app.replayPresets.length > 0 && !durationDialog.editPresets
                    Layout.preferredHeight: childrenRect.height
                    spacing: 8
                    Repeater {
                        model: app.replayPresets
                        ActionButton {
                            required property int modelData
                            required property int index
                            text: ((index + 1) % 10) + "  ·  " + window.durationLabel(modelData)
                            prominent: durationDialog.mode === "preset" && durationDialog.presetSeconds === modelData
                            onClicked: {
                                durationDialog.mode = "preset"
                                durationDialog.presetSeconds = modelData
                            }
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: app.customDurationEnabled && !durationDialog.editPresets
                    RadioButton {
                        text: qsTr("Custom")
                        checked: durationDialog.mode === "custom"
                        onClicked: { durationDialog.mode = "custom"; customSeconds.forceActiveFocus() }
                    }
                    ThemedTextField {
                        id: customSeconds
                        Layout.fillWidth: true
                        validator: IntValidator { bottom: 1; top: 1800 }
                        inputMethodHints: Qt.ImhDigitsOnly
                        selectByMouse: true
                        Accessible.name: qsTr("Custom duration in seconds")
                        onTextEdited: durationDialog.mode = "custom"
                        onActiveFocusChanged: if (activeFocus) durationDialog.mode = "custom"
                        Keys.onReturnPressed: durationDialog.saveSelection()
                        Keys.onEnterPressed: durationDialog.saveSelection()
                    }
                    Label { text: qsTr("seconds"); color: window.t.textSecondary }
                }
                ActionButton {
                    visible: app.markedSeconds > 0 && !durationDialog.editPresets
                    text: qsTr("Include last marker (%1 s)").arg(Math.min(app.markedSeconds, Math.ceil(app.selectiveSaveSeconds)))
                    onClicked: {
                        durationDialog.mode = "preset"
                        durationDialog.presetSeconds = Math.min(app.markedSeconds, Math.ceil(app.selectiveSaveSeconds))
                    }
                }
                RadioButton {
                    visible: app.entireBufferEnabled && !durationDialog.editPresets
                    text: qsTr("Entire available clip (%1 s)").arg(app.selectiveSaveSeconds.toFixed(1))
                    checked: durationDialog.mode === "entire"
                    onClicked: durationDialog.mode = "entire"
                }
                Label {
                    Layout.fillWidth: true
                    color: window.t.textSecondary
                    wrapMode: Text.Wrap
                    visible: !durationDialog.editPresets
                    text: !durationDialog.validSelection ? qsTr("Enter a whole number from 1 to 1800 seconds.")
                          : durationDialog.selectedSeconds > app.selectiveSaveSeconds
                          ? qsTr("The buffer is shorter. All %1 available seconds will be saved.").arg(app.selectiveSaveSeconds.toFixed(1))
                          : qsTr("The start may extend to the previous keyframe. Time spent in this menu is excluded.")
                }
                ActionButton {
                    visible: !durationDialog.editPresets
                    text: qsTr("Edit presets")
                    onClicked: durationDialog.editPresets = true
                }
                PresetEditor {
                    id: menuPresets
                    objectName: "menuPresets"
                    compact: true
                    visible: durationDialog.editPresets
                    onReplaced: function(previous, next) {
                        if (next > 0) {
                            durationDialog.mode = "preset"
                            durationDialog.presetSeconds = next
                        }
                    }
                }
                CheckBox {
                    id: includeMicrophone
                    visible: !durationDialog.editPresets
                    text: qsTr("Include microphone")
                    enabled: !app.selectionAudioMerged && app.selectionHasMicrophone
                    checked: true
                    contentItem: Text {
                        text: includeMicrophone.text
                        color: includeMicrophone.enabled ? window.t.textPrimary : window.t.textDisabled
                        leftPadding: includeMicrophone.indicator.width + includeMicrophone.spacing
                        verticalAlignment: Text.AlignVCenter
                    }
                }
                Label {
                    Layout.fillWidth: true
                    visible: app.selectionAudioMerged && !durationDialog.editPresets
                    text: qsTr("To save without the microphone, turn off audio merging.")
                    color: "#e87937"
                    wrapMode: Text.Wrap
                }
            }
        }
        footer: RowLayout {
            spacing: 8
            Item { Layout.fillWidth: true; implicitHeight: 44 }
            ActionButton {
                Layout.bottomMargin: 12
                visible: durationDialog.editPresets
                enabled: !menuPresets.editing
                text: qsTr("Done")
                prominent: true
                onClicked: {
                    durationDialog.editPresets = false
                    selectionScroll.forceActiveFocus()
                }
            }
            ActionButton { Layout.bottomMargin: 12; visible: !durationDialog.editPresets; text: qsTr("Cancel"); onClicked: durationDialog.reject() }
            ActionButton {
                id: saveSelectionButton
                Layout.bottomMargin: 12
                visible: !durationDialog.editPresets
                text: qsTr("Save clip")
                prominent: true
                enabled: durationDialog.validSelection
                onClicked: durationDialog.saveSelection()
            }
            Item { implicitWidth: 12 }
        }
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0
        Rectangle {
            visible: !window.editing && !window.galleryFull
            Layout.preferredWidth: 190
            Layout.fillHeight: true
            color: t.navigationBackground
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 16
                spacing: window.height < 630 ? 3 : 8
                Label {
                    text: "DesktopReplay"
                    color: t.textPrimary
                    font.pixelSize: 18
                    font.weight: Font.DemiBold
                    Layout.topMargin: 12
                    Layout.bottomMargin: 24
                }
                Repeater {
                    model: [
                        {id: "Overview", title: qsTr("Overview")},
                        {id: "Library", title: qsTr("Gallery")},
                        {id: "Video", title: qsTr("Video")},
                        {id: "Replay/Export", title: qsTr("Save replays")}, 
                        {id: "Replay/Buffer", title: qsTr("Replay buffer")},
                        {id: "Audio/System", title: qsTr("Audio")},
                        {id: "Settings/Hotkeys", title: qsTr("Hotkeys")},
                        {id: "Settings/App", title: qsTr("Settings")}
                    ]
                    ItemDelegate {
                        id: nav
                        required property var modelData
                        Layout.fillWidth: true
                        implicitHeight: window.height < 630 ? 35 : 42
                        text: modelData.title
                        highlighted: window.currentPage === modelData.id || (modelData.id === "Video" && window.currentPage === "Games")
                        contentItem: Text {
                            text: nav.text
                            color: window.t.textPrimary
                            font.pixelSize: 14
                            font.weight: nav.highlighted ? Font.DemiBold : Font.Normal
                            verticalAlignment: Text.AlignVCenter
                        }
                        background: Rectangle {
                            radius: 6
                            color: nav.highlighted ? window.t.controlPressedBackground
                                                  : nav.hovered ? window.t.controlHoverBackground : "transparent"
                            Rectangle {
                                visible: nav.highlighted
                                width: 3; height: 18; radius: 2
                                anchors.left: parent.left
                                anchors.verticalCenter: parent.verticalCenter
                                color: window.t.accentColor
                            }
                        }
                        onClicked: window.requestPage(modelData.id)
                    }
                }
                Item { Layout.fillHeight: true }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    id: recordingStatus
                    objectName: "recordingStatus"
                    property string warning: app.audioWarning
                    text: warning || (app.replayActive ? qsTr("●  Recording") : qsTr("●  Buffer inactive"))
                    color: warning ? t.errorColor : app.replayActive ? t.successColor : t.textSecondary
                    HoverHandler { enabled: !!recordingStatus.warning; cursorShape: Qt.PointingHandCursor }
                    TapHandler {
                        enabled: !!recordingStatus.warning
                        onTapped: window.requestPage("Audio/System")
                    }
                    font.pixelSize: 12
                }
                ActionButton {
                    Layout.fillWidth: true
                    prominent: updater.version.length > 0
                    text: updateDialog.downloading ? qsTr("Downloading · %1%").arg(updateDialog.percent)
                        : updater.state === "verifying" ? qsTr("Verifying…")
                        : updater.state === "ready" ? qsTr("Install %1").arg(updater.version)
                        : updateDialog.failed ? qsTr("Update failed")
                        : updater.version ? qsTr("Update to %1").arg(updater.version)
                        : updater.state === "checking" ? qsTr("Checking…")
                        : qsTr("Updates") + " · " + app.version
                    onClicked: window.showUpdates()
                }
            }
        }
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Loader {
                id: galleryLoader
                anchors.fill: parent
                anchors.margins: width < 670 ? 14 : 24
                readonly property bool showing: window.visible && window.visibility !== Window.Minimized
                active: window.currentPage === "Library" && (showing || window.editing)
                sourceComponent: ColumnLayout {
                    id: gallery
                    objectName: "galleryPage"
                    spacing: window.editing ? 5 : 12
                    readonly property var editor: app.library.editor
                    readonly property var sequence: app.library.sequence
                    function addClip() {
                        if (!selected || !sequence.append(selected.name, cutIn, cutOut >= player.duration ? 0 : cutOut)) {
                            report(false, qsTr("Cannot add clip"))
                            return
                        }
                        sequencePanel.index = sequence.items.length
                        sequencePanel.open()
                    }
                    Connections {
                        target: gallery.sequence
                        function onNotice(message, ok) {
                            sequencePanel.info = message
                            if (ok) app.library.refresh()
                        }
                    }
                    Dialog {
                        id: sequencePanel
                        objectName: "sequencePanel"
                        modal: true
                        parent: Overlay.overlay
                        anchors.centerIn: parent
                        width: Math.min(1030, window.width-24)
                        height: Math.min(580, window.height-24)
                        title: qsTr("Sequence") + (gallery.sequence.dirty ? " *" : "")
                        property int index: 0
                        property string info: ""
                        property real zoom: 1
                        readonly property var seq: gallery.sequence
                        readonly property var rows: seq.items
                        readonly property var row: rows[index] || null
                        readonly property bool ready: seq.progress < 0
                        function check(ok) { info = ok ? "" : qsTr("Check the selected clip or project.") }
                        function move(to) {
                            if (seq.move(index,to)) index=to
                        }
                        function dropItem() {
                            if (seq.remove(index)) index=Math.max(0,Math.min(index,rows.length-1))
                        }
                        function splitHere() {
                            if (seq.split(index, Math.round(positionSlider.value))) ++index
                        }
                        onRowChanged: if (row && positionSlider) positionSlider.value = row.in
                        onOpened: info = ""
                        Dialog {
                            id: clearSequence
                            title: qsTr("Discard changes and start a new sequence?")
                            modal: true
                            anchors.centerIn: parent
                            standardButtons: Dialog.Yes | Dialog.No
                            onAccepted: { sequencePanel.seq.clearProject(); sequencePanel.index=0 }
                        }
                        Shortcut {
                            sequence: "Delete"
                            enabled: sequencePanel.visible && sequencePanel.ready && !!sequencePanel.row
                                && !(window.activeFocusItem && window.activeFocusItem.inputMethodComposing !== undefined)
                            onActivated: sequencePanel.dropItem()
                        }
                        ColumnLayout {
                            anchors.fill: parent
                            spacing: 8
                            RowLayout {
                                Layout.fillWidth: true
                                enabled: sequencePanel.ready
                                ActionButton {
                                    text: qsTr("New")
                                    onClicked: {
                                        if (sequencePanel.seq.dirty) clearSequence.open()
                                        else { sequencePanel.seq.clearProject(); sequencePanel.index=0 }
                                    }
                                }
                                ActionButton {
                                    text: qsTr("Open sequence")
                                    enabled: !sequencePanel.seq.dirty
                                    onClicked: { sequencePanel.check(sequencePanel.seq.load()); sequencePanel.index=0 }
                                }
                                ActionButton {
                                    text: qsTr("Save sequence")
                                    enabled: sequencePanel.rows.length>0
                                    onClicked: sequencePanel.check(sequencePanel.seq.save())
                                }
                                PlayerButton { symbol: "undo"; label: qsTr("Undo"); enabled: sequencePanel.seq.canUndo; onClicked: {
                                    sequencePanel.seq.undo()
                                    sequencePanel.index = Math.max(0,Math.min(sequencePanel.index,sequencePanel.rows.length-1))
                                } }
                                Item { Layout.fillWidth: true }
                                ActionButton { text: qsTr("Back to gallery"); onClicked: sequencePanel.close() }
                            }
                            Label {
                                Layout.fillWidth: true
                                color: window.t.textSecondary
                                wrapMode: Text.Wrap
                                text: sequencePanel.rows.length ? sequencePanel.seq.summary
                                    : qsTr("Select a replay in the gallery and add it to the sequence.")
                            }
                            ListView {
                                id: sequenceStrip
                                Layout.fillWidth: true
                                Layout.preferredHeight: 100
                                orientation: ListView.Horizontal
                                model: sequencePanel.rows
                                enabled: sequencePanel.ready
                                clip: true
                                spacing: 4
                                boundsBehavior: Flickable.StopAtBounds
                                ScrollBar.horizontal: ScrollBar {}
                                delegate: Rectangle {
                                    required property int index
                                    required property var modelData
                                    width: Math.max(124,Math.min(500,sequenceStrip.width*(modelData.out-modelData.in) / Math.max(1,gallery.sequence.duration)*sequencePanel.zoom))
                                    height: 85
                                    color: index===sequencePanel.index ? window.t.controlPressedBackground : window.t.surfaceBackground
                                    border.color: modelData.missing ? window.t.errorColor : index===sequencePanel.index ? window.t.accentColor : window.t.borderColor
                                    radius: 5
                                    ColumnLayout {
                                        anchors.fill: parent; anchors.margins: 9
                                        Label { text: (index+1)+"  ·  "+gallery.clock(modelData.out-modelData.in); color: window.t.accentColor }
                                        Label { text: modelData.name; textFormat: Text.PlainText; Layout.fillWidth: true; elide: Text.ElideMiddle; color: window.t.textPrimary }
                                        Label { text: modelData.missing ? qsTr("Source missing") : modelData.width+" × "+modelData.height+"   "+modelData.fps+" FPS"; font.pixelSize: 11; color: window.t.textSecondary }
                                    }
                                    MouseArea {
                                        anchors.fill: parent
                                        acceptedButtons: Qt.LeftButton | Qt.MiddleButton
                                        preventStealing: true
                                        property real startX
                                        property real offset
                                        onPressed: function(e) {
                                            startX = mapToItem(sequenceStrip,e.x,0).x
                                            offset = sequenceStrip.contentX
                                            if (e.button===Qt.LeftButton) sequencePanel.index=index
                                        }
                                        onPositionChanged: function(e) {
                                            if (pressedButtons & Qt.MiddleButton) {
                                                const delta = mapToItem(sequenceStrip,e.x,0).x-startX
                                                sequenceStrip.contentX=Math.max(0,Math.min(sequenceStrip.contentWidth-sequenceStrip.width,offset-delta))
                                            }
                                        }
                                        onReleased: function(e) {
                                            if (e.button!==Qt.LeftButton) return
                                            const dest=sequenceStrip.indexAt(mapToItem(sequenceStrip.contentItem,e.x,0).x,25)
                                            if (dest>=0 && dest!==index) sequencePanel.move(dest)
                                        }
                                        onWheel: function(e) { sequencePanel.zoom=Math.max(0.5,Math.min(10,sequencePanel.zoom*Math.pow(1.25,e.angleDelta.y/120))); e.accepted=true }
                                    }
                                }
                            }
                            ColumnLayout {
                                visible: !!sequencePanel.row
                                enabled: sequencePanel.ready
                                Layout.fillWidth: true
                                RowLayout {
                                    ActionButton { text: "←"; enabled: sequencePanel.index>0; onClicked: sequencePanel.move(sequencePanel.index-1) }
                                    ActionButton { text: "→"; enabled: sequencePanel.index+1<sequencePanel.rows.length; onClicked: sequencePanel.move(sequencePanel.index+1) }
                                    PlayerButton { symbol: "delete"; label: qsTr("Delete fragment (Delete)"); onClicked: sequencePanel.dropItem() }
                                    Item { Layout.fillWidth: true }
                                    Label { text: gallery.clock(positionSlider.value); color: window.t.textPrimary }
                                    PlayerButton { symbol: "in"; label: qsTr("Set start"); onClicked: sequencePanel.check(gallery.sequence.trim(sequencePanel.index,Math.round(positionSlider.value),sequencePanel.row.out)) }
                                    PlayerButton { symbol: "cut"; label: qsTr("Split at cursor"); onClicked: sequencePanel.splitHere() }
                                    PlayerButton { symbol: "out"; label: qsTr("Set end"); onClicked: sequencePanel.check(gallery.sequence.trim(sequencePanel.index,sequencePanel.row.in,Math.round(positionSlider.value))) }
                                    ActionButton { text: qsTr("Reset"); onClicked: gallery.sequence.trim(sequencePanel.index,0,sequencePanel.row.duration) }
                                }
                                ThemedSlider {
                                    id: positionSlider
                                    Layout.fillWidth: true
                                    from: 0; to: sequencePanel.row ? sequencePanel.row.duration : 1
                                    value: sequencePanel.row ? sequencePanel.row.in : 0
                                    Accessible.name: qsTr("Clip position")
                                }
                                RowLayout {
                                    Label {
                                        text: sequencePanel.row ? gallery.clock(sequencePanel.row.in)+" — "+gallery.clock(sequencePanel.row.out) : ""
                                        color: window.t.textPrimary
                                    }
                                    ThemedComboBox {
                                        visible: sequencePanel.row && sequencePanel.row.markers.length>0
                                        model: sequencePanel.row ? sequencePanel.row.markers.map(ms => "⚑ "+gallery.clock(ms)) : []
                                        onActivated: function(i) { positionSlider.value=sequencePanel.row.markers[i] }
                                    }
                                    Item { Layout.fillWidth: true }
                                    ActionButton {
                                        visible: !!sequencePanel.row && sequencePanel.row.missing && !!gallery.selected
                                        text: qsTr("Link selected replay")
                                        onClicked: sequencePanel.check(gallery.sequence.relink(sequencePanel.index,gallery.selected.name))
                                    }
                                    ThemedComboBox {
                                        id: seqTrack
                                        visible: count>0
                                        model: sequencePanel.row ? sequencePanel.row.roles.map(x=> x==="Voice chat" ? qsTr("Voice chat") : x==="Microphone" ? qsTr("Microphone") : x==="Game" ? qsTr("Game audio") : x) : []
                                    }
                                    ThemedSpinBox {
                                        visible: seqTrack.count>0
                                        from: 0; to: 200; editable: true
                                        value: sequencePanel.row && seqTrack.currentIndex>=0 ? (sequencePanel.row.gains[seqTrack.currentIndex] ?? 100) : 100
                                        onValueModified: gallery.sequence.gain(sequencePanel.index,seqTrack.currentIndex,value)
                                        Accessible.name: qsTr("Volume (%)")
                                    }
                                }
                            }
                            Item { Layout.fillHeight: true }
                            Label {
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                color: window.t.textSecondary
                                textFormat: Text.PlainText
                                text: sequencePanel.info || (!sequencePanel.rows.length ? "" : sequencePanel.seq.copy
                                    ? qsTr("MKV · Compatible full clips will be copied without re-encoding.")
                                    : qsTr("MKV · Re-encode to the video settings of the first clip. Missing audio tracks will be filled with silence."))
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                ProgressBar { Layout.fillWidth: true; visible: !sequencePanel.ready; from:0; to:100; value: gallery.sequence.progress }
                                Label { visible: !sequencePanel.ready; color: window.t.textPrimary; text: gallery.sequence.progress+"%" }
                                ActionButton { visible: !sequencePanel.ready; text: qsTr("Cancel"); onClicked: gallery.sequence.cancel() }
                                Item { Layout.fillWidth: true; visible: sequencePanel.ready }
                                ActionButton {
                                    visible: sequencePanel.ready; prominent: true; text: qsTr("Export sequence")
                                    enabled: sequencePanel.rows.length>0 && !sequencePanel.rows.some(r => r.missing)
                                    onClicked: sequencePanel.check(gallery.sequence.render())
                                }
                            }
                        }
                    }

                    property string previewFile: ""
                    property bool preparing: false
                    property bool includeExport: false
                    property int resumeMs: 0
                    property bool resumePending: false
                    function renderEdit(preview,solo) {
                        player.pause()
                        feedback = ""
                        resumeMs = player.position
                        preparing = preview
                        if (preview) includeExport = false
                        if (!editor.render(preview,preview || exportMode.currentIndex === 1,!preview && exportType.currentIndex===1,solo)) {
                            preparing = false
                            if (!feedback) report(false,qsTr("Cannot start export. Refresh the recording."))
                        }
                    }
                    function returnToSource() {
                        player.pause()
                        resumePending = true
                        previewFile = ""
                        feedback = ""
                    }
                    Connections {
                        target: gallery.editor
                        function onRendered(file,isPreview,error) {
                            if (error) gallery.report(false,error)
                            else if (!isPreview) {
                                app.library.refresh()
                                const name = decodeURIComponent(file.toString().split("/").pop())
                                gallery.report(true,qsTr("Saved") + "   " + name)
                                if (gallery.includeExport) {
                                    if (gallery.sequence.append(name)) {
                                        sequencePanel.index = gallery.sequence.items.length
                                        sequencePanel.open()
                                    } else gallery.report(false,qsTr("Cannot add clip"))
                                }
                            } else if (gallery.preparing) {
                                gallery.showCover = false
                                gallery.previewFile = file.toString()
                            }
                            gallery.includeExport = false
                            gallery.preparing = false
                        }
                    }
                    Dialog {
                        id: exportDialog
                        onOpened: includeCopy.checked = false
                        objectName: "exportDialog"
                        modal: true
                        anchors.centerIn: parent
                        width: Math.min(gallery.width-20,420)
                        title: qsTr("Export a copy")
                        ColumnLayout {
                            width: parent.width
                            spacing: 10
                            Label {
                                text: gallery.clock(editor.length) + "   ·   " + qsTr("Approx. %1 MiB").arg(editor.estimate.toFixed(1))
                                color: window.t.textPrimary
                            }
                            CheckBox {
                                id: includeCopy
                                enabled: gallery.sequence.progress < 0
                                text: qsTr("Add exported copy to sequence")
                            }
                            ThemedComboBox { id: exportType; Layout.fillWidth: true; model: ["MP4","MKV"] }
                            ThemedComboBox {
                                id: exportMode
                                Layout.fillWidth: true
                                model: editor.names.length > 1 ? [qsTr("Separate tracks (%1)").arg(editor.names.length),qsTr("Mix to one track")]
                                       : [editor.names.length ? qsTr("One audio track") : qsTr("Video only")]
                                enabled: editor.names.length>1
                            }
                            Label {
                                Layout.fillWidth: true
                                text: (editor.length < editor.duration ? qsTr("Exact trim re-encodes video. Processing time depends on your CPU.") + " " : "") + qsTr("The estimate uses the original bitrate. The final size may differ.")
                                wrapMode: Text.Wrap
                                color: window.t.textSecondary
                            }
                            RowLayout {
                                Item { Layout.fillWidth: true }
                                ActionButton { text: qsTr("Cancel"); onClicked: exportDialog.close() }
                                ActionButton { text: qsTr("Export"); prominent: true; onClicked: { gallery.includeExport = includeCopy.checked; exportDialog.close(); gallery.renderEdit(false,-1) } }
                            }
                        }
                    }
                    RowLayout {
                        visible: window.editing && editor.progress >= 0
                        Layout.fillWidth: true
                        Label {
                            color: window.t.textPrimary
                            text: (gallery.preparing ? qsTr("Preparing preview") : qsTr("Exporting")) + "   " + editor.progress + "%"
                        }
                        ProgressBar {
                            Layout.fillWidth: true; from: 0; to: 100; value: editor.progress
                            background: Rectangle { implicitHeight: 6; radius: 3; color: "#84888d" }
                            contentItem: Item {
                                implicitHeight: 6
                                Rectangle { width: parent.width*Math.max(0,editor.progress)/100; height: parent.height; color: window.t.accentColor; radius: 3 }
                            }
                        }
                        ActionButton { text: qsTr("Cancel"); onClicked: { editor.cancel(); gallery.preparing = false } }
                    }
                    RowLayout {
                        visible: gallery.previewFile.length > 0 && !window.galleryFull
                        Layout.fillWidth: true
                        Label { Layout.fillWidth: true; text: qsTr("Edited preview"); color: window.t.textPrimary }
                        ActionButton { text: qsTr("Back to editing"); prominent: true; onClicked: gallery.returnToSource() }
                    }
                    function showGuide() {
                        if (!montage.item || !gallery.sourceEdit) return
                        player.pause()
                        guide.step = 0
                        guide.open()
                    }
                    Popup {
                        id: guide
                        objectName: "editorGuide"
                        parent: gallery
                        x: 0; y: 0; width: gallery.width; height: gallery.height
                        modal: true; dim: false; focus: true; padding: 0
                        closePolicy: Popup.CloseOnEscape
                        property int step: 0
                        readonly property var targetItem: !visible || !montage.item ? null :
                            [previewPane, montage.item.timeline, montage.item.toolbar, projectBar][step]
                        readonly property rect area: {
                            if (!targetItem) return Qt.rect(0,0,1,1)
                            const w = targetItem.width, h = targetItem.height
                            const pt = targetItem.mapToItem(gallery,0,0)
                            return Qt.rect(pt.x,pt.y,w,h)
                        }
                        onClosed: app.dismissEditorGuide()
                        background: Rectangle { color: "#55000000" }
                        contentItem: Item {
                            Rectangle {
                                x: guide.area.x-2; y: guide.area.y-2
                                width: guide.area.width+4; height: guide.area.height+4
                                border.width: 2; border.color: window.t.accentColor; radius: 8; color: "transparent"
                            }
                            Rectangle {
                                width: Math.min(390,guide.width-24); height: hints.implicitHeight+30
                                x: Math.max(8,Math.min(guide.width-width-8,guide.area.x+(guide.area.width-width)/2))
                                y: guide.area.y>height+14 ? guide.area.y-height-10 : Math.min(guide.height-height-8,guide.area.y+guide.area.height+10)
                                color: window.t.elevatedSurface; radius: 9
                                border.color: window.t.borderColor
                                ColumnLayout {
                                    id: hints
                                    anchors.fill: parent; anchors.margins: 15; spacing: 10
                                    Label {
                                        text: (guide.step+1)+" / 4    "+[qsTr("Playback"),qsTr("Timeline"),qsTr("Editing"),qsTr("Project and export")][guide.step]
                                        color: window.t.textPrimary; font.weight: Font.DemiBold; font.pixelSize: 16
                                    }
                                    Label {
                                        Layout.fillWidth: true; wrapMode: Text.Wrap
                                        color: window.t.textPrimary
                                        text: [qsTr("Space plays or pauses. The buttons next to Play jump 15 seconds. Adjust each track while listening."),
                                            qsTr("Zoom with the wheel. Hold the middle button and drag to pan. Click a clip or drag over part of a track."),
                                            qsTr("Split with the scissors. Delete cuts all tracks on the video row, silences an audio row or blanks video with Shift. Undo with Ctrl+Z."),
                                            qsTr("Save a project to continue later. Preview the finished edit and export a copy. Use ? to see this guide again.")][guide.step]
                                    }
                                    RowLayout {
                                        Layout.fillWidth: true
                                        ActionButton { text: qsTr("Skip"); visible: guide.step<3; onClicked: guide.close() }
                                        Item { Layout.fillWidth: true }
                                        ActionButton { text: qsTr("Back"); visible: guide.step>0; onClicked: --guide.step }
                                        ActionButton {
                                            objectName: "nextHint"
                                            text: guide.step===3 ? qsTr("Done") : qsTr("Next"); prominent: true
                                            onClicked: if (guide.step===3) guide.close(); else ++guide.step
                                        }
                                    }
                                }
                            }
                        }
                    }
                    Dialog {
                        id: recoverEdit
                        modal: true
                        anchors.centerIn: parent
                        title: qsTr("Recover unsaved changes?")
                        standardButtons: Dialog.Yes | Dialog.No
                        onAccepted: if (!editor.restoreDraft()) gallery.report(false,qsTr("Cannot open draft"))
                        onRejected: editor.discardDraft()
                    }
                    function startEditing() { beginEdit(false) }
                    function beginEdit(exact) {
                        player.pause()
                        feedback = ""
                        if (app.library.openEditor(selected.name,player.duration,player.audioTracks.length)) {
                            window.editing = true
                            if (editor.hasDraft()) recoverEdit.open()
                            else if (exact) {
                                if (editor.keepRange(cutIn, cutOut)) exportDialog.open()
                            } else if (app.needsEditorGuide()) Qt.callLater(gallery.showGuide)
                        }
                    }
                    function report(ok,msg) { success = ok; feedback = msg }
                    function project(save) {
                        const ok = save ? editor.save() : (editor.load() || (!editor.dirty && editor.locateProject()))
                        report(ok,save ? (ok ? qsTr("Project saved beside the recording") : qsTr("Cannot save the project"))
                                       : (ok ? qsTr("Project opened") : qsTr("No matching project for this recording")))
                        return ok
                    }
                    function finishEditing() {
                        if (editor.dirty) leaveEditor.open()
                        else exitEditor()
                    }
                    function exitEditor() {
                        window.editing = false
                        editor.close()
                        feedback = ""
                    }
                    Dialog {
                        id: leaveEditor
                        modal: true
                        anchors.centerIn: parent
                        title: qsTr("Save project before leaving?")
                        RowLayout {
                            ActionButton { text: qsTr("Save project"); prominent: true; onClicked: if (gallery.project(true)) { leaveEditor.close(); gallery.exitEditor() } }
                            ActionButton { text: qsTr("Discard"); onClicked: { editor.discardDraft(); leaveEditor.close(); gallery.exitEditor() } }
                            ActionButton { text: qsTr("Cancel"); onClicked: leaveEditor.close() }
                        }
                    }
                    property var selected: null
                    readonly property bool shortcuts: !!selected && !sequencePanel.visible && !recoverEdit.visible && !confirmQuit.visible && !(window.activeFocusItem && window.activeFocusItem.inputMethodComposing !== undefined) && !guide.visible && !exportDialog.visible && !leaveEditor.visible && !editClip.visible && !searchClips.activeFocus
                        && !(window.activeFocusItem instanceof TextInput) && !(window.activeFocusItem instanceof TextEdit)
                        && !updateDialog.visible && !unsavedDialog.visible && !durationDialog.visible
                    property real masterVolume: 0.6
                    property int listenTrack: -1
                    readonly property bool sourceEdit: window.editing && !previewFile
                    readonly property var editState: editor.state
                    function monitorGain(i, at) {
                        if (previewFile) return masterVolume
                        if (!sourceEdit) return listenTrack < 0 || listenTrack === i ? masterVolume : 0
                        const saved = editState
                        if (!saved.gains || saved.mutes[i] || hiddenAt(i,at)) return 0
                        const panel = montage.item
                        const gain = panel && panel.dragTrack === i ? panel.dragGain : saved.gains[i]
                        // Qt caps gain at unity. Leave 6 dB for the 200% setting while monitoring.
                        let env = 1
                        if (saved.fades) {
                            let time = at
                            for (const cut of saved.cuts) if (cut.target === -1 && cut.a < at) time -= Math.min(at,cut.b)-cut.a
                            if (saved.fades[0]) env *= Math.min(1,time/Math.min(editor.length,saved.fades[0]))
                            if (saved.fades[1]) env *= Math.min(1,(editor.length-time)/Math.min(editor.length,saved.fades[1]))
                        }
                        return masterVolume * (gain === undefined ? 100 : gain) * Math.max(0,env) / 200
                    }
                    function hiddenAt(lane,at) {
                        if (!sourceEdit) return false
                        const edits = editState.cuts || []
                        return edits.some(c => (c.target === lane || c.target === -1) && at >= c.a && at < c.b)
                    }
                    function skipRemoved() {
                        if (!sourceEdit || !player.playing) return
                        const point = player.position
                        for (const cut of editState.cuts || []) {
                            if (cut.target !== -1 || point < cut.a || point >= cut.b) continue
                            if (cut.b >= editor.duration) { player.pause(); gallery.seek(0) }
                            else gallery.seek(cut.b)
                            break
                        }
                    }
                    // The primary player owns video and track zero. Extra readers decode audio
                    // only, follow its clock and are destroyed when leaving the gallery.
                    Repeater {
                        id: followers
                        model: galleryLoader.showing && !gallery.previewFile && gallery.selected
                               ? Math.max(0, Math.min(8,player.audioTracks.length)-1) : 0
                        delegate: Item {
                            id: follower
                            objectName: "monitorReader"+stream
                            required property int index
                            readonly property int stream: index+1
                            property bool ready: false
                            visible: false
                            Layout.preferredHeight: 0
                            function sync(force) {
                                if (!ready) return
                                if (!player.playing && aux.playing) aux.pause()
                                if (force || Math.abs(aux.position-player.position)>80)
                                    aux.position = player.position
                                if (player.playing && !aux.playing && player.position < aux.duration) aux.play()
                            }
                            MediaPlayer {
                                id: aux
                                objectName: "monitorPlayer"+follower.stream
                                source: player.source
                                audioOutput: AudioOutput {
                                    objectName: "monitorOutput"+follower.stream
                                    muted: sound.muted || !follower.ready
                                    volume: gallery.monitorGain(follower.stream,player.position)
                                }
                                onSourceChanged: follower.ready = false
                                onMediaStatusChanged: {
                                    if (mediaStatus !== MediaPlayer.LoadedMedia || follower.ready) return
                                    activeVideoTrack = -1
                                    activeAudioTrack = follower.stream
                                    follower.ready = activeAudioTrack === follower.stream
                                    follower.sync(true)
                                }
                            }
                            Connections {
                                target: player
                                function onPlayingChanged() { follower.sync(true) }
                            }
                        }
                    }
                    function syncReaders(force) {
                        for (let i = 0; i < followers.count; ++i) {
                            const reader = followers.itemAt(i)
                            if (reader) reader.sync(force)
                        }
                    }
                    function togglePlay() { if (player.playing) player.pause(); else player.play() }
                    property bool seeking: false
                    function seek(ms) {
                        showCover = false
                        still = ""
                        loadingCover = false
                        if (!player.playing) holdFrame.restart()
                        app.library.cancelPoster()
                        if (player.playbackState === MediaPlayer.StoppedState) player.pause()
                        seeking = true
                        player.position = Math.max(0, Math.min(player.duration, Math.round(ms)))
                        seeking = false
                        // A paused seek has no drift timer. Move all ready readers now.
                        syncReaders(true)
                    }
                    function step(forward) {
                        player.pause()
                        app.library.stepFrame(selected.name, player.position, forward)
                    }
                    Shortcut { sequence: ","; enabled: gallery.shortcuts && !gallery.previewFile; onActivated: gallery.step(false) }
                    Shortcut { sequence: "."; enabled: gallery.shortcuts && !gallery.previewFile; onActivated: gallery.step(true) }
                    Shortcut { sequence: "Space"; enabled: gallery.shortcuts; onActivated: gallery.togglePlay() }
                    Shortcut { sequence: "Left"; enabled: gallery.shortcuts; onActivated: gallery.seek(player.position-5000) }
                    Shortcut { sequence: "Right"; enabled: gallery.shortcuts; onActivated: gallery.seek(player.position+5000) }
                    Shortcut { sequence: "Escape"; enabled: window.galleryFull; onActivated: window.toggleFull() }
                    readonly property bool busy: app.library.progress >= 0
                    readonly property bool compact: width < 680
                    property int anchorMs: 0
                    property int cutIn: 0
                    onCutInChanged: {
                        anchorMs = cutIn > 0 ? -1 : 0
                        if (selected && cutIn > 0) app.library.findAnchor(selected.name, cutIn)
                    }
                    property int cutOut: 0
                    property string feedback: ""
                    property bool success: true
                    function clock(ms) {
                        const secs = Math.floor(ms / 1000)
                        return Math.floor(secs / 60) + ":" + String(secs % 60).padStart(2, "0")
                            + "." + Math.floor(ms % 1000 / 100)
                    }
                    property bool showCover: false
                    property bool loadingCover: false
                    property string cover: ""
                    property string still: ""
                    Timer {
                        id: holdFrame
                        interval: 65
                        onTriggered: if (!player.playing && !gallery.showCover && galleryLoader.showing)
                            gallery.still = app.library.pausedFrame(player)
                    }
                    Connections {
                        target: preview.videoSink
                        enabled: !player.playing && !gallery.showCover && galleryLoader.showing
                        function onVideoFrameChanged() { holdFrame.restart() }
                    }
                    Component.onDestruction: {
                        app.library.cancelPoster()
                        if (window.editing) { editor.close(); window.editing = false }
                    }
                    function choose(clip) {
                        app.library.cancelPoster()
                        cover = ""
                        showCover = loadingCover = !!clip
                        player.stop()
                        listenTrack = -1
                        selected = null
                        cutIn = 0
                        cutOut = 0
                        feedback = ""
                        selected = clip
                        if (clip) app.library.poster(clip.name)
                    }
                    Component.onCompleted: app.library.refresh()
                    Connections {
                        target: app.library
                        function onAnchorFound(name, requested, start) {
                            if (gallery.selected && gallery.selected.name === name && gallery.cutIn === requested) gallery.anchorMs = start
                        }
                        function onFrameAt(name, at) { if (gallery.selected && gallery.selected.name === name) gallery.seek(at) }
                        function onPosterReady(name, data) {
                            if (!gallery.selected || gallery.selected.name !== name) return
                            gallery.loadingCover = false
                            gallery.cover = data
                        }
                        function onNotice(message, ok) {
                            gallery.feedback = message
                            gallery.success = ok
                        }
                        function onChanged() {
                            ++clips.generation
                            if (!window.editing && gallery.selected && !app.library.contains(gallery.selected.name))
                                gallery.choose(null)
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        visible: !window.editing && !window.galleryFull
                        Label { Layout.fillWidth: true; text: qsTr("Gallery"); color: window.t.textPrimary; font.pixelSize: 28; font.weight: Font.DemiBold }
                        ActionButton {
                            text: qsTr("Sequence") + (gallery.sequence.progress>=0 ? " · "+gallery.sequence.progress+"%" : gallery.sequence.items.length ? " · "+gallery.sequence.items.length : "")
                            onClicked: sequencePanel.open()
                        }
                        ActionButton { text: qsTr("Refresh"); onClicked: app.library.refresh() }
                        ActionButton { text: qsTr("Open folder"); onClicked: app.openOutputFolder() }
                    }
                    Label {
                        Layout.fillWidth: true
                        color: window.t.textSecondary
                        visible: !window.editing && !window.galleryFull
                        text: app.outputDirectory
                        textFormat: Text.PlainText
                        elide: Text.ElideMiddle
                    }
                    Label {
                        visible: gallery.feedback.length > 0
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        textFormat: Text.PlainText
                        text: gallery.feedback
                        color: gallery.success ? window.t.successColor : window.t.errorColor
                    }
                    RowLayout {
                        visible: gallery.busy
                        Layout.fillWidth: true
                        Label { text: qsTr("Saving copy · %1%").arg(app.library.progress); color: window.t.textPrimary }
                        ProgressBar { Layout.fillWidth: true; from: 0; to: 100; value: app.library.progress }
                        ActionButton { text: qsTr("Cancel"); onClicked: app.library.cancel() }
                    }
                    RowLayout {
                        Layout.fillHeight: true
                        Layout.fillWidth: true
                        spacing: window.editing || gallery.compact ? 10 : 18
                        ColumnLayout {
                            visible: !window.editing && !window.galleryFull
                            Layout.preferredWidth: Math.min(320, gallery.width * 0.32)
                            Layout.maximumWidth: Layout.preferredWidth
                            Layout.fillHeight: true
                            spacing: 10
                            ThemedTextField {
                                id: searchClips
                                onTextChanged: clips.limit = 100
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                placeholderText: qsTr("Search recordings")
                                selectByMouse: true
                            }
                            RowLayout {
                                CheckBox {
                                    id: starsOnly
                                    text: qsTr("Favorites")
                                    onToggled: clips.limit = 100
                                }
                                Item { Layout.fillWidth: true }
                                ActionButton {
                                    visible: !!gallery.selected
                                    text: clips.generation >= 0 && gallery.selected && app.library.favorite(gallery.selected.name) ? "★" : "☆"
                                    Accessible.name: qsTr("Favorites")
                                    onClicked: app.library.toggleFavorite(gallery.selected.name)
                                }
                            }
                            ListView {
                                id: clips
                                objectName: "galleryList"
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                clip: true
                                spacing: 4
                                boundsBehavior: Flickable.StopAtBounds
                                ScrollBar.vertical: ScrollBar {}
                                property int generation: 0
                                property int limit: 100
                                model: {
                                    const revision = generation
                                    return app.library.search(searchClips.text, starsOnly.checked, limit)
                                }
                                onContentYChanged: if (count === limit && contentY + height > contentHeight - 250) limit += 100
                                delegate: ItemDelegate {
                                    id: clipRow
                                    required property var modelData
                                    implicitHeight: 65
                                    width: clips.width - 8
                                    highlighted: !!gallery.selected && gallery.selected.name === modelData.name
                                    onClicked: gallery.choose(modelData)
                                    Accessible.name: modelData.name
                                    ToolTip.visible: hovered && titleText.truncated
                                    ToolTip.text: modelData.name
                                    background: Rectangle {
                                        radius: 6
                                        color: clipRow.highlighted ? window.t.controlPressedBackground
                                            : clipRow.hovered ? window.t.controlHoverBackground : window.t.surfaceBackground
                                        border.color: clipRow.highlighted ? window.t.accentColor : window.t.borderColor
                                    }
                                    contentItem: ColumnLayout {
                                        Label {
                                            id: titleText
                                            Layout.fillWidth: true
                                            Layout.minimumWidth: 0
                                            textFormat: Text.PlainText
                                            text: clipRow.modelData.name
                                            elide: Text.ElideMiddle
                                            font.weight: Font.DemiBold
                                            color: window.t.textPrimary
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            Layout.minimumWidth: 0
                                            text: clipRow.modelData.date + "  ·  " + clipRow.modelData.size
                                            font.pixelSize: gallery.compact ? 10 : 12
                                            elide: Text.ElideRight
                                            color: window.t.textSecondary
                                        }
                                    }
                                }
                                Label {
                                    anchors.centerIn: parent
                                    width: parent.width - 10
                                    visible: clips.count === 0
                                    horizontalAlignment: Text.AlignHCenter
                                    wrapMode: Text.Wrap
                                    text: searchClips.text ? qsTr("No matches") : qsTr("No recordings yet")
                                    color: window.t.textSecondary
                                }
                            }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            Layout.minimumWidth: 0
                            id: previewPane
                            spacing: gallery.height < 550 ? 5 : 10
                            Label {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                visible: !window.editing && !window.galleryFull
                                text: gallery.selected ? gallery.selected.name : qsTr("Preview")
                                textFormat: Text.PlainText
                                elide: Text.ElideMiddle
                                color: window.t.textPrimary
                                font.pixelSize: 16
                                font.weight: Font.DemiBold
                            }
                            MediaPlayer {
                                id: player
                                objectName: "clipPlayer"
                                source: galleryLoader.showing && gallery.selected ? (gallery.previewFile || gallery.selected.url) : ""
                                onMediaStatusChanged: {
                                    if (mediaStatus !== MediaPlayer.LoadedMedia) return
                                    if (gallery.previewFile) play()
                                    else if (gallery.resumePending) { gallery.resumePending = false; gallery.seek(gallery.resumeMs) }
                                }
                                onSourceChanged: gallery.still = ""
                                onPlaybackStateChanged: {
                                    if (playbackState === MediaPlayer.PausedState) holdFrame.restart()
                                    else gallery.still = ""
                                }
                                videoOutput: preview
                                audioOutput: AudioOutput { id: sound; objectName: "playerSound"; volume: gallery.monitorGain(0,player.position) }
                                onPositionChanged: {
                                    gallery.skipRemoved()
                                    if (playing && !gallery.seeking && followers.count) gallery.syncReaders(false)
                                }
                                onDurationChanged: if (duration > 0 && !gallery.cutOut) gallery.cutOut = duration
                                onPlayingChanged: if (playing) {
                                    gallery.showCover = false
                                    gallery.cover = ""
                                    app.library.cancelPoster()
                                }
                                onErrorOccurred: function(error, message) {
                                    if (gallery.selected) {
                                        gallery.success = false
                                        gallery.feedback = qsTr("Cannot play this recording.") + " " + message
                                    }
                                }
                            }
                            Rectangle {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                Layout.minimumHeight: 64
                                color: gallery.selected ? "#101012" : window.t.surfaceBackground
                                radius: 6
                                border.color: window.t.borderColor
                                TapHandler { enabled: !!gallery.selected; onDoubleTapped: window.toggleFull() }
                                VideoOutput { id: preview; anchors.fill: parent; anchors.margins: 1 }
                                Image {
                                    objectName: "posterImage"
                                    visible: gallery.showCover || (!player.playing && !!gallery.still)
                                    anchors.fill: parent; anchors.margins: 1
                                    fillMode: Image.PreserveAspectFit
                                    cache: false
                                    source: gallery.showCover ? gallery.cover : gallery.still
                                }
                                Rectangle {
                                    anchors.fill: parent
                                    visible: gallery.hiddenAt(-2,player.position)
                                    color: "black"
                                }
                                BusyIndicator { anchors.centerIn: parent; running: gallery.loadingCover && gallery.showCover }
                                Label {
                                    visible: gallery.showCover && !gallery.loadingCover && !gallery.cover
                                    anchors.centerIn: parent
                                    text: qsTr("Preview unavailable. Press Play.")
                                    color: "white"
                                }
                                Label {
                                    anchors.centerIn: parent
                                    width: parent.width - 30
                                    horizontalAlignment: Text.AlignHCenter
                                    wrapMode: Text.Wrap
                                    visible: !gallery.selected
                                    text: clips.count ? qsTr("Select a recording to preview or trim it.")
                                        : qsTr("Save a replay using %1. It will appear here.").arg(app.instantSaveHotkey)
                                    color: window.t.textSecondary
                                }
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                visible: !!gallery.selected
                                spacing: 6
                                ThemedSlider {
                                    id: playhead
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 20
                                    enabled: player.seekable
                                    from: 0; to: Math.max(1, player.duration)
                                    value: player.position
                                    onMoved: gallery.seek(value)
                                    Accessible.name: qsTr("Position")
                                }
                                Label {
                                    text: gallery.clock(player.position) + " / " + gallery.clock(player.duration)
                                    color: window.t.textSecondary
                                    font.pixelSize: gallery.compact ? 11 : 13
                                }
                            }
                            RowLayout {
                                visible: !!gallery.selected
                                Layout.fillWidth: true
                                spacing: 3
                                PlayerButton { objectName: "skipBack"; symbol: "back15"; label: qsTr("Back 15 seconds"); enabled: player.seekable; onClicked: gallery.seek(player.position-15000) }
                                PlayerButton {
                                    objectName: "playClip"
                                    symbol: player.playing ? "pause" : "play"
                                    activated: true
                                    label: player.playing ? qsTr("Pause") : qsTr("Play")
                                    enabled: player.hasVideo
                                    onClicked: gallery.togglePlay()
                                }
                                PlayerButton { objectName: "skipForward"; symbol: "forward15"; label: qsTr("Forward 15 seconds"); enabled: player.seekable; onClicked: gallery.seek(player.position+15000) }
                                Item { Layout.fillWidth: true }
                                PlayerButton {
                                    symbol: sound.muted || !gallery.masterVolume ? "mute" : "sound"
                                    label: sound.muted ? qsTr("Unmute") : qsTr("Mute")
                                    onClicked: { if (!gallery.masterVolume) gallery.masterVolume = 0.6; sound.muted = !sound.muted }
                                }
                                ThemedSlider {
                                    Layout.preferredWidth: gallery.compact ? 68 : 100
                                    from: 0; to: 1; value: gallery.masterVolume
                                    onMoved: { gallery.masterVolume = value; sound.muted = !value }
                                    Accessible.name: qsTr("Playback volume")
                                }
                                PlayerButton {
                                    symbol: window.galleryFull ? "small" : "full"
                                    label: window.galleryFull ? qsTr("Exit full screen") : qsTr("Full screen")
                                    onClicked: window.toggleFull()
                                }
                            }
                            RowLayout {
                                visible: !window.editing && !window.galleryFull && !!gallery.selected && player.duration > 0
                                Layout.fillWidth: true
                                spacing: 4
                                PlayerButton {
                                    symbol: "in"; label: qsTr("Set start")
                                    enabled: player.position < gallery.cutOut
                                    onClicked: gallery.cutIn = player.position
                                }
                                Label { text: gallery.clock(gallery.cutIn); color: window.t.textPrimary }
                                PlayerButton {
                                    symbol: "out"; label: qsTr("Set end")
                                    enabled: player.position > gallery.cutIn
                                    onClicked: gallery.cutOut = player.position
                                }
                                Label { text: gallery.clock(gallery.cutOut); color: window.t.textPrimary }
                                Label {
                                    visible: gallery.anchorMs >= 0 && gallery.width >= 680
                                    text: qsTr("Quick copy") + " · " + gallery.clock(Math.max(0, gallery.cutOut - gallery.anchorMs))
                                    color: window.t.textSecondary
                                }
                                Item { Layout.fillWidth: true }
                                PlayerButton {
                                    symbol: "reset"; label: qsTr("Reset")
                                    onClicked: { gallery.cutIn = 0; gallery.cutOut = player.duration }
                                }
                            }
                            Label {
                                visible: !window.editing && !window.galleryFull && !!gallery.selected && player.duration > 0 && gallery.height >= 550
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                wrapMode: Text.Wrap
                                text: qsTr("Mark the start and end at the playhead. Quick copies start at the preceding keyframe.")
                                color: window.t.textSecondary
                                font.pixelSize: 12
                            }
                            RowLayout {
                                visible: !window.editing && !window.galleryFull && !!gallery.selected && player.audioTracks.length > 1
                                Layout.fillWidth: true
                                Label { text: qsTr("Audio track"); color: window.t.textSecondary }
                                ThemedComboBox {
                                    Layout.fillWidth: true
                                    model: [qsTr("All tracks")].concat(Array.from(player.audioTracks, (track,i) => qsTr("Track %1").arg(i+1)))
                                    currentIndex: gallery.listenTrack+1
                                    onActivated: function(index) { gallery.listenTrack = index-1 }
                                }
                            }
                            Flow {
                                visible: !window.editing && !window.galleryFull && !!gallery.selected
                                Layout.fillWidth: true
                                Layout.preferredHeight: childrenRect.height
                                spacing: 6
                                enabled: !gallery.busy
                                ActionButton {
                                    prominent: true
                                    text: qsTr("Save copy")
                                    enabled: player.hasVideo && gallery.cutOut > gallery.cutIn
                                    onClicked: {
                                        player.pause()
                                        gallery.feedback = ""
                                        app.library.trim(gallery.selected.name, gallery.cutIn, gallery.cutOut)
                                    }
                                }
                                ActionButton {
                                    text: qsTr("Exact trim")
                                    enabled: player.hasVideo && gallery.cutOut > gallery.cutIn
                                    onClicked: gallery.beginEdit(true)
                                }
                                ActionButton {
                                    text: qsTr("Video editor")
                                    objectName: "openEditor"
                                    enabled: player.hasVideo && player.duration > 0
                                    onClicked: gallery.startEditing()
                                }
                                ActionButton { text: qsTr("+ Sequence"); enabled: player.hasVideo && gallery.sequence.progress<0; onClicked: gallery.addClip() }
                                ActionButton { text: qsTr("Rename"); onClicked: editClip.begin(false) }
                                ActionButton { text: qsTr("Delete"); onClicked: editClip.begin(true) }
                            }
                        }
                        Rectangle {
                            id: projectBar
                            visible: gallery.sourceEdit && !window.galleryFull
                            Layout.preferredWidth: gallery.width < 830 ? 184 : Math.min(290,gallery.width*0.25)
                            Layout.fillHeight: true
                            Layout.minimumHeight: 0
                            radius: 8
                            color: window.t.surfaceBackground
                            border.color: window.t.borderColor
                            ColumnLayout {
                                anchors.fill: parent; anchors.margins: gallery.height<600 ? 8 : 14
                                spacing: gallery.height<600 ? 4 : 8
                                RowLayout {
                                    Layout.fillWidth: true
                                    Label {
                                        text: qsTr("Video editor") + (editor.dirty ? " *" : "")
                                        font.pixelSize: 17; font.weight: Font.DemiBold
                                        color: window.t.textPrimary
                                        Layout.fillWidth: true
                                    }
                                    ActionButton {
                                        text: "?"; Layout.preferredWidth: 32
                                        Accessible.name: qsTr("Editor guide")
                                        onClicked: gallery.showGuide()
                                    }
                                }
                                Label {
                                    visible: projectBar.height >= 300
                                    text: gallery.selected ? gallery.selected.name : ""
                                    Layout.fillWidth: true; Layout.minimumWidth: 0
                                    textFormat: Text.PlainText; elide: Text.ElideMiddle
                                    font.pixelSize: 12; color: window.t.textSecondary
                                }
                                Label {
                                    visible: projectBar.height >= 260
                                    text: qsTr("Result") + "   " + gallery.clock(editor.length)
                                    color: window.t.textSecondary
                                }
                                Item { Layout.fillHeight: true }
                                ThemedComboBox {
                                    visible: editor.names.length > 0 && projectBar.height >= 320
                                    Layout.fillWidth: true
                                    model: [qsTr("No audio fades"), qsTr("Fade in · 1 s"), qsTr("Fade out · 1 s"), qsTr("Both fades · 1 s")]
                                    currentIndex: editor.state.fades ? (editor.state.fades[0] ? 1 : 0) + (editor.state.fades[1] ? 2 : 0) : 0
                                    onActivated: function(i) { editor.fades(i & 1 ? 1000 : 0, i & 2 ? 1000 : 0) }
                                }
                                ActionButton { text: qsTr("Open project"); Layout.fillWidth: true; onClicked: gallery.project(false) }
                                ActionButton { text: qsTr("Save project"); Layout.fillWidth: true; onClicked: gallery.project(true) }
                                ActionButton { text: qsTr("Preview"); Layout.fillWidth: true; onClicked: gallery.renderEdit(true,-1) }
                                ActionButton { text: qsTr("Export"); prominent: true; Layout.fillWidth: true; onClicked: exportDialog.open() }
                                ActionButton { text: qsTr("Gallery"); Layout.fillWidth: true; onClicked: gallery.finishEditing() }
                            }
                            enabled: editor.progress < 0
                        }
                    }
                    Loader {
                        id: montage
                        active: window.editing
                        enabled: editor.progress < 0
                        visible: active && !window.galleryFull && !gallery.previewFile
                        Layout.fillWidth: true
                        Layout.preferredHeight: item ? item.implicitHeight : 0
                        sourceComponent: ColumnLayout {
                            id: desk
                            objectName: "editorPanel"
                            property int dragTrack: -1
                            property int dragGain: 100
                            property int first: 0
                            property int last: 0
                            property int lane: -1
                            property real zoom: 1
                            readonly property var toolbar: cutTools
                            readonly property var timeline: lanes
                            readonly property int rowH: Math.min(130, Math.max(50, Math.floor((gallery.height*0.43-36)/Math.max(3,Math.min(rows,4)))))
                            readonly property int side: gallery.width < 850 ? 236 : 266
                            readonly property var dataModel: gallery.editState
                            readonly property int dur: Math.max(1, editor.duration)
                            readonly property int rows: editor.names.length + 1
                            readonly property int low: Math.min(first,last)
                            readonly property int high: Math.max(first,last)
                            function trackName(i) {
                                const n = editor.names[i]
                                return n === "Voice chat" ? qsTr("Voice chat") : n === "Game" ? qsTr("Game audio")
                                    : n === "Microphone" ? qsTr("Microphone") : n === "System audio" ? (gallery.width<850 ? qsTr("System") : qsTr("System audio"))
                                       : (!n || n === "SoundHandler" ? qsTr("Track %1").arg(i+1) : n)
                            }
                            function zoomBy(factor, x) {
                                const anchor = x === undefined ? lanes.width/2 : Math.max(0, Math.min(lanes.width,x))
                                const fraction = (lanes.contentX + anchor) / Math.max(1,lanes.contentWidth)
                                zoom = Math.max(1,Math.min(32,zoom*factor))
                                panTo(fraction*lanes.width*zoom-anchor)
                            }
                            function panTo(x) { lanes.contentX = Math.max(0,Math.min(lanes.width*(zoom-1),x)) }
                            function fragmentAt(ms) {
                                first = 0; last = dur
                                for (const point of dataModel.splits) {
                                    if (point <= ms) first = point
                                    else { last = point; break }
                                }
                                for (const cut of dataModel.cuts) {
                                    if (cut.target !== -1 && cut.target !== lane) continue
                                    if (ms >= cut.a && ms < cut.b) { first = last = 0; return }
                                    if (cut.b <= ms) first = Math.max(first,cut.b)
                                    if (cut.a > ms) last = Math.min(last,cut.a)
                                }
                            }
                            function removeRange() {
                                if (high <= low) return
                                if (editor.cut(lane,low,high)) { first = last = 0; gallery.feedback = "" }
                                else gallery.report(false, qsTr("Select a different range. Keep at least one frame."))
                            }
                            function divide() {
                                if (editor.split(player.position)) { first = last = 0; gallery.feedback = "" }
                            }
                            readonly property bool canRemove: high>low && (lane!==-1 || high-low<dur)
                            Shortcut {
                                sequence: "Delete"
                                enabled: montage.visible && montage.enabled && gallery.shortcuts && desk.canRemove
                                onActivated: desk.removeRange()
                            }
                            Shortcut { sequence: "Ctrl+Z"; enabled: montage.visible && montage.enabled && gallery.shortcuts && editor.canUndo; onActivated: editor.undo() }
                            Shortcut { sequence: "Ctrl+Y"; enabled: montage.visible && montage.enabled && gallery.shortcuts && editor.canRedo; onActivated: editor.redo() }
                            spacing: 7
                            RowLayout {
                                id: cutTools
                                objectName: "cutTools"
                                Layout.fillWidth: true
                                spacing: 5
                                PlayerButton { symbol: "undo"; label: qsTr("Undo"); enabled: editor.canUndo; onClicked: editor.undo() }
                                PlayerButton { symbol: "redo"; label: qsTr("Redo"); enabled: editor.canRedo; onClicked: editor.redo() }
                                Rectangle { width: 1; height: 20; color: window.t.borderColor }
                                PlayerButton { objectName: "splitHere"; symbol: "cut"; label: qsTr("Split at cursor"); onClicked: desk.divide() }
                                PlayerButton {
                                    objectName: "removeFragment"; symbol: "delete"
                                    label: qsTr("Delete fragment (Delete)")
                                    enabled: desk.canRemove; onClicked: desk.removeRange()
                                }
                                Label {
                                    Layout.fillWidth: true; Layout.minimumWidth: 0
                                    text: !desk.canRemove ? qsTr("Click a clip or drag across a track")
                                          : (desk.lane===-1 ? qsTr("Cut range") : desk.lane===-2 ? qsTr("Black out") : qsTr("Silence")) + "  ·  " + gallery.clock(desk.high-desk.low)
                                    color: window.t.textSecondary; elide: Text.ElideRight; font.pixelSize: 12
                                }
                                ThemedComboBox {
                                    visible: editor.markers.length > 0
                                    Layout.preferredWidth: visible ? 122 : 0
                                    model: editor.markers.map(ms => "⚑ " + gallery.clock(ms))
                                    Accessible.name: qsTr("Mark moment")
                                    onActivated: function(i) { gallery.seek(editor.markers[i]) }
                                }
                                PlayerButton { symbol: "minus"; label: qsTr("Zoom out"); enabled: desk.zoom>1; onClicked: desk.zoomBy(0.5) }
                                Label { text: Math.round(desk.zoom*100)+"%"; color: window.t.textSecondary; font.pixelSize: 12 }
                                PlayerButton { symbol: "plus"; label: qsTr("Zoom in"); enabled: desk.zoom<32; onClicked: desk.zoomBy(2) }
                            }
                            Item {
                                Layout.fillWidth: true
                                implicitHeight: 24 + Math.min(4,desk.rows)*desk.rowH + 10
                                clip: true
                                Column {
                                    y: -lanes.contentY
                                    width: desk.side-4
                                    Label {
                                        height: 24; width: parent.width
                                        color: window.t.textSecondary; font.pixelSize: 12
                                        text: qsTr("Source") + "   " + gallery.clock(desk.dur)
                                    }
                                    Rectangle {
                                        width: parent.width; height: desk.rowH-2; radius: 4
                                        color: window.t.surfaceBackground
                                        Label { anchors.centerIn: parent; text: qsTr("Video"); color: window.t.textPrimary }
                                    }
                                    Repeater {
                                        model: editor.names.length
                                        delegate: Item {
                                            id: track
                                            required property int index
                                            readonly property int level: desk.dataModel.gains[index]
                                            readonly property bool off: desk.dataModel.mutes[index]
                                            width: desk.side-6; height: desk.rowH
                                            RowLayout {
                                                anchors.fill: parent; spacing: 1
                                                Label {
                                                    Layout.fillWidth: true; Layout.minimumWidth: 12
                                                    text: desk.trackName(track.index); elide: Text.ElideRight
                                                    font.pixelSize: 12; color: window.t.textPrimary
                                                }
                                                PlayerButton {
                                                    symbol: track.off ? "mute" : "sound"; activated: track.off
                                                    label: track.off ? qsTr("Unmute") : qsTr("Mute")
                                                    Layout.preferredWidth: 26
                                                    onClicked: editor.audio(track.index,track.level,!track.off)
                                                }
                                                PlayerButton {
                                                    symbol: "play"; label: qsTr("Listen to this track only")
                                                    Layout.preferredWidth: 24
                                                    enabled: !track.off && track.level>0
                                                    onClicked: gallery.renderEdit(true,track.index)
                                                }
                                                ThemedSlider {
                                                    id: gain
                                                    Layout.preferredWidth: desk.side > 220 ? 74 : 52
                                                    Accessible.name: desk.trackName(track.index)
                                                    from: 0; to: 200; stepSize: 1; value: track.level
                                                    objectName: "trackVolume"+track.index
                                                    onPressedChanged: {
                                                        if (pressed) { desk.dragGain = value; desk.dragTrack = track.index }
                                                        else { editor.audio(track.index,Math.round(value),track.off); desk.dragTrack = -1 }
                                                    }
                                                    onMoved: {
                                                        if (pressed) desk.dragGain = Math.round(value)
                                                        else editor.audio(track.index,Math.round(value),track.off)
                                                    }
                                                }
                                                Label { text: Math.round(gain.value)+"%"; font.pixelSize: 11; color: window.t.textSecondary; Layout.preferredWidth: 32 }
                                            }
                                        }
                                    }
                                }
                                Flickable {
                                    id: lanes
                                    objectName: "editorLanes"
                                    anchors.fill: parent; anchors.leftMargin: desk.side
                                    clip: true
                                    contentWidth: width*desk.zoom
                                    contentHeight: 24 + desk.rows*desk.rowH + 10
                                    boundsBehavior: Flickable.StopAtBounds
                                    ScrollBar.horizontal: ScrollBar { policy: desk.zoom > 1 ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff }
                                    ScrollBar.vertical: ScrollBar {}
                                    Repeater {
                                        id: ticks
                                        model: Math.max(2,Math.floor(lanes.contentWidth/92))
                                        delegate: Label {
                                            required property int index
                                            x: index*lanes.contentWidth/ticks.count
                                            text: gallery.clock(index*desk.dur/ticks.count)
                                            font.pixelSize: 11; color: window.t.textSecondary
                                        }
                                    }
                                    Image {
                                        y: 24; height: desk.rowH-2; width: lanes.contentWidth
                                        source: editor.strip; cache: false
                                    }
                                    Repeater {
                                        model: editor.names.length
                                        delegate: Rectangle {
                                            id: waveform
                                            required property int index
                                            y: 24 + (index+1)*desk.rowH
                                            width: lanes.contentWidth; height: desk.rowH-2
                                            color: index%2 ? "#253f3d" : "#233952"
                                            radius: 3
                                            opacity: desk.dataModel.mutes[index] ? 0.4 : 1
                                            Canvas {
                                                anchors.fill: parent
                                                canvasSize: Qt.size(1024,48)
                                                canvasWindow: Qt.rect(0,0,1024,48)
                                                property real factor: (desk.dragTrack === waveform.index ? desk.dragGain : desk.dataModel.gains[waveform.index])/100
                                                onFactorChanged: requestPaint()
                                                property var peaks: editor.waves[waveform.index] || []
                                                onPeaksChanged: requestPaint()
                                                onPaint: {
                                                    const c = getContext("2d")
                                                    c.reset()
                                                    c.fillStyle = waveform.index%2 ? "#71debb" : "#83bdff"
                                                    for(let i=0;i<peaks.length;++i) {
                                                        const h = Math.max(1,Math.min(23,Math.round(peaks[i]*23*factor)))
                                                        c.fillRect(i,24-h,1,2*h)
                                                    }
                                                }
                                            }
                                        }
                                    }
                                    Repeater {
                                        model: desk.dataModel.cuts
                                        delegate: Rectangle {
                                            required property var modelData
                                            x: modelData.a/desk.dur*lanes.contentWidth
                                            width: (modelData.b-modelData.a)/desk.dur*lanes.contentWidth
                                            y: 24+Math.max(0,modelData.target+1)*desk.rowH
                                            height: (modelData.target===-1 ? desk.rows : 1)*desk.rowH-2
                                            color: modelData.target === -1 ? "#c474242b" : "#d5101012"
                                            border.color: "#f08d87"
                                        }
                                    }
                                    Repeater {
                                        model: desk.dataModel.splits
                                        delegate: Rectangle {
                                            required property int modelData
                                            x: modelData/desk.dur*lanes.contentWidth; y: 18; width: 2; height: desk.rows*desk.rowH+6
                                            color: "#ffd275"
                                        }
                                    }
                                    Rectangle {
                                        x: desk.low/desk.dur*lanes.contentWidth
                                        y: 24+Math.max(0,desk.lane+1)*desk.rowH
                                        width: (desk.high-desk.low)/desk.dur*lanes.contentWidth
                                        height: (desk.lane===-1 ? desk.rows : 1)*desk.rowH-2
                                        visible: desk.canRemove
                                        color: "#443a98ff"; border.color: "#62b9ff"
                                    }
                                    Rectangle {
                                        // Keep a contrasting edge over bright video, waveforms and dark lanes.
                                        x: Math.max(0, Math.min(lanes.contentWidth-width, player.position/desk.dur*lanes.contentWidth-2))
                                        width: 4; height: desk.rows*desk.rowH+24
                                        color: "#101820"
                                        Rectangle { anchors.horizontalCenter: parent.horizontalCenter; width: 2; height: parent.height; color: "#76d6ff" }
                                    }
                                    MouseArea {
                                        id: timelineMouse
                                        objectName: "timelineMouse"
                                        width: lanes.contentWidth; height: lanes.contentHeight-10
                                        preventStealing: true
                                        acceptedButtons: Qt.LeftButton | Qt.MiddleButton
                                        property real dragX: 0
                                        property real startOffset: 0
                                        property bool moving: false
                                        property bool dragged: false
                                        cursorShape: moving ? Qt.ClosedHandCursor : Qt.PointingHandCursor
                                        function ms(px) {
                                            const original = Math.max(0,Math.min(desk.dur,Math.round(px*desk.dur/width)))
                                            let best = original, distance = 7 * desk.dur / width
                                            for (const t of editor.markers) {
                                                const delta = Math.abs(t-original)
                                                if (delta < distance) { best = t; distance = delta }
                                            }
                                            const peaks = editor.waves[desk.lane] || []
                                            if (best === original && peaks.length && dragged) {
                                                const mid = Math.round(original*peaks.length/desk.dur)
                                                for (let j=Math.max(1,mid-6); j<Math.min(peaks.length-1,mid+7); ++j) {
                                                    const at = Math.round(j*desk.dur/peaks.length)
                                                    if (Math.abs(at-original)<distance && peaks[j]<peaks[j-1] && peaks[j]<=peaks[j+1]) {
                                                        distance = Math.abs(at-original); best = at
                                                    }
                                                }
                                            }
                                            return best
                                        }
                                        onWheel: function(e) {
                                            const d = e.angleDelta.y || e.pixelDelta.y
                                            if (d) desk.zoomBy(Math.pow(1.25,d/120),e.x-lanes.contentX)
                                            e.accepted = true
                                        }
                                        onPressed: function(e) {
                                            moving = e.button === Qt.MiddleButton
                                            startOffset = lanes.contentX
                                            dragX = e.x - startOffset
                                            dragged = false
                                            if (moving) return
                                            player.pause()
                                            gallery.seek(ms(e.x))
                                            desk.first = desk.last = ms(e.x)
                                            const row = Math.floor((e.y-24)/desk.rowH)
                                            desk.lane = row>0 ? row-1 : (row===0 && (e.modifiers & Qt.ShiftModifier)) ? -2 : -1
                                        }
                                        onPositionChanged: function(e) {
                                            if (!pressed) return
                                            const delta = e.x-lanes.contentX-dragX
                                            if (moving) { desk.panTo(startOffset-delta); return }
                                            if (Math.abs(delta)>3) dragged = true
                                            if (dragged) desk.last = ms(e.x)
                                        }
                                        onReleased: function(e) {
                                            if (!moving) {
                                                if (dragged) { desk.last = ms(e.x); gallery.seek(desk.last) }
                                                else if (e.y>=24) desk.fragmentAt(ms(e.x))
                                            }
                                            moving = false
                                        }
                                        onCanceled: moving = false
                                    }
                                }
                            }
                        }
                    }
                    Dialog {
                        id: editClip
                        modal: true
                        anchors.centerIn: parent
                        width: Math.min(gallery.width - 24, 450)
                        padding: 20
                        property bool remove: false
                        property string original
                        function begin(deleting) {
                            player.pause()
                            remove = deleting
                            original = gallery.selected.name
                            newName.text = gallery.selected.base
                            open()
                            if (!deleting) { newName.forceActiveFocus(); newName.selectAll() }
                        }
                        background: Rectangle { radius: 8; color: window.t.elevatedSurface; border.color: window.t.borderColor }
                        contentItem: ColumnLayout {
                            spacing: 16
                            Label {
                                Layout.fillWidth: true
                                textFormat: Text.PlainText
                                text: editClip.remove ? qsTr("Move %1 to the Recycle Bin?").arg(editClip.original)
                                    + (gallery.selected && gallery.selected.hasProject ? "\n"+qsTr("The project stays in this folder. Restore the video with its original name to reopen it.") : "")
                                    : qsTr("New name without extension")
                                color: window.t.textPrimary
                                wrapMode: Text.WrapAnywhere
                            }
                            ThemedTextField { id: newName; visible: !editClip.remove; Layout.fillWidth: true; maximumLength: 180 }
                            RowLayout {
                                Layout.alignment: Qt.AlignRight
                                ActionButton { text: qsTr("Cancel"); onClicked: editClip.close() }
                                ActionButton {
                                    enabled: editClip.remove || newName.text.trim().length > 0
                                    text: editClip.remove ? qsTr("Move to Recycle Bin") : qsTr("Rename")
                                    onClicked: {
                                        const name = editClip.original, base = newName.text, remove = editClip.remove
                                        editClip.close()
                                        gallery.choose(null)
                                        Qt.callLater(function() {
                                            if (remove) app.library.trashClip(name)
                                            else app.library.renameClip(name, base)
                                        })
                                    }
                                }
                            }
                        }
                    }
                }
            }
            ScrollView {
                id: mainScroll
                objectName: "settingsScroll"
                property int bufferDurationDraft: app.replayConfiguredSeconds
                property int bufferMemoryDraft: app.replayMemoryLimitMiB
                readonly property int audioTracks: app.systemAudioEnabled && app.microphoneEnabled && !app.mergeAudio
                    ? 2 : (app.systemAudioEnabled || app.microphoneEnabled ? 1 : 0)
                readonly property real mibPerSecond: (app.videoBitrateMbps * 1000000
                    + audioTracks * app.audioBitrateKbps * 1000) / 8388608
                readonly property int budgetMiB: app.recordingStats.limitMiB < app.replayMemoryLimitMiB
                    ? Math.min(bufferMemoryDraft, app.recordingStats.limitMiB) : bufferMemoryDraft
                property int videoProfileDraft: app.videoProfileIndex
                property int videoFpsDraft: app.videoFps
                property int videoBitrateDraft: app.videoBitrateMbps
                property int videoCodecDraft: app.videoCodecIndex
                property int videoEncoderDraft: app.videoEncoderIndex
                property int videoMonitorDraft: app.videoMonitorIndex
                property int videoResolutionDraft: app.videoResolutionIndex
                property int videoRateControlDraft: app.videoRateControlIndex
                onVisibleChanged: if (visible) {
                    bufferDurationDraft = app.replayConfiguredSeconds
                    bufferMemoryDraft = app.replayMemoryLimitMiB
                    videoProfileDraft = app.videoProfileIndex
                    videoFpsDraft = app.videoFps
                    videoBitrateDraft = app.videoBitrateMbps
                    videoCodecDraft = app.videoCodecIndex
                    videoEncoderDraft = app.videoEncoderIndex
                    videoMonitorDraft = app.videoMonitorIndex
                    videoResolutionDraft = app.videoResolutionIndex
                    videoRateControlDraft = app.videoRateControlIndex
                }
                anchors.fill: parent
                visible: window.currentPage !== "Library" && window.currentPage !== "Audio/System" && window.currentPage !== "Settings/Hotkeys"
                clip: true
                contentWidth: availableWidth
                ColumnLayout {
                    width: Math.min(800, mainScroll.availableWidth - 48)
                    x: 24; y: 24
                    spacing: 18
                    Label {
                        text: window.currentPage === "Overview" ? qsTr("Overview")
                              : window.currentPage === "Games" ? qsTr("Video")
                              : window.currentPage === "Video" ? qsTr("Video")
                              : window.currentPage === "Replay/Export" ? qsTr("Save replays")
                              : window.currentPage === "Replay/Buffer" ? qsTr("Replay buffer") : qsTr("Settings")
                        color: t.textPrimary
                        font.pixelSize: 28
                        font.weight: Font.DemiBold
                    }
                    Label {
                        Layout.fillWidth: true
                        text: window.currentPage === "Overview" ? qsTr("Your recent desktop activity, ready to save.")
                              : window.currentPage === "Games" ? qsTr("Choose what to capture and how each game is recorded.")
                              : window.currentPage === "Video" ? qsTr("Configure capture frame rate and encoding performance.")
                              : window.currentPage === "Replay/Export" ? qsTr("Choose clip lengths and find your saved recordings.")
                              : window.currentPage === "Replay/Buffer" ? qsTr("Set the in-memory history and its hard memory limit.")
                              : qsTr("Appearance, version and diagnostics.")
                        color: t.textSecondary
                        wrapMode: Text.Wrap
                    }
                    RowLayout {
                        visible: window.currentPage === "Video" || window.currentPage === "Games"
                        spacing: 6
                        ActionButton {
                            text: qsTr("Recording"); prominent: window.currentPage === "Video"
                            onClicked: window.requestPage("Video")
                        }
                        ActionButton {
                            objectName: "gamesTab"
                            text: qsTr("Games and applications"); prominent: window.currentPage === "Games"
                            onClicked: window.requestPage("Games")
                        }
                    }
                    Panel {
                        id: gameSources
                        visible: window.currentPage === "Games"
                        heading: qsTr("Video and sound")
                        property int video: 0
                        property int mode: 0
                        property int audio: 0
                        property int talk: 0
                        property int chat: 0
                        property int chatVolume: 100
                        readonly property bool dirty: video !== app.sources.window || mode !== app.sources.mode
                            || (mode !== 0 && audio !== app.sources.audio) || talk !== app.sources.talkKey
                            || (mode === 1 && (chat !== app.sources.chat || chatVolume !== app.sources.chatVolume))
                        readonly property bool ready: video >= 0 && (mode === 0 || audio > 0)
                            && (mode !== 1 || (chat >= 0 && chat !== audio))
                        function restore() {
                            video = app.sources.window
                            audio = app.sources.audio
                            chat = app.sources.chat
                            chatVolume = app.sources.chatVolume
                            mode = app.sources.mode
                            talk = app.sources.talkKey
                        }
                        function refresh() {
                            app.refreshWindows()
                            restore()
                            gameWindow.currentIndex = app.windowLabels.length ? 0 : -1
                        }
                        function apply() {
                            if (!ready) return false
                            const ok = app.applySources(video, mode, audio, talk, mode === 1 ? chat : 0, chatVolume)
                            if (ok) restore()
                            return ok
                        }
                        onVisibleChanged: if (visible) refresh()
                        SettingRow {
                            title: qsTr("Record")
                            description: qsTr("Select one window or use the monitor set in Video.")
                            ThemedComboBox {
                                objectName: "captureWindow"
                                width: Math.min(330, gameSources.width * 0.46)
                                model: [qsTr("Entire monitor")].concat(Array.from(app.windowLabels))
                                currentIndex: gameSources.video
                                displayText: currentIndex < 0 ? qsTr("Unavailable • %1").arg(app.sources.windowName) : currentText
                                onActivated: function(i) { gameSources.video = i }
                            }
                        }
                        SettingRow {
                            title: qsTr("Application sound")
                            description: !app.systemAudioEnabled ? qsTr("Turn on system audio in Audio first.")
                                : qsTr("Process audio includes child processes across output devices.")
                            ThemedComboBox {
                                objectName: "audioProcessMode"
                                width: Math.min(270, gameSources.width * 0.45)
                                model: [qsTr("Output device"), qsTr("Only this app"), qsTr("All except this app")]
                                currentIndex: gameSources.mode
                                onActivated: function(i) { gameSources.mode = i }
                            }
                        }
                        SettingRow {
                            visible: gameSources.mode > 0
                            title: gameSources.mode === 1 && gameSources.chat ? qsTr("Game audio") : qsTr("Audio application")
                            ThemedComboBox {
                                width: Math.min(330, gameSources.width * 0.46)
                                model: [qsTr("Choose an application")].concat(Array.from(app.windowLabels))
                                currentIndex: gameSources.audio
                                displayText: currentIndex < 0 ? qsTr("Unavailable • %1").arg(app.sources.audioName) : currentText
                                onActivated: function(i) { gameSources.audio = i }
                            }
                        }
                        SettingRow {
                            visible: gameSources.mode === 1
                            title: qsTr("Voice chat")
                            description: qsTr("Select a separate application. Disable audio merging in Audio to save separate tracks.")
                            ThemedComboBox {
                                objectName: "voiceChatSource"
                                width: Math.min(330, gameSources.width * 0.46)
                                model: [qsTr("Off")].concat(Array.from(app.windowLabels))
                                currentIndex: gameSources.chat
                                displayText: currentIndex < 0 ? qsTr("Unavailable • %1").arg(app.sources.chatName) : currentText
                                onActivated: function(i) { gameSources.chat = i }
                            }
                        }
                        SettingRow {
                            visible: gameSources.mode === 1 && gameSources.chat > 0
                            title: qsTr("Chat volume (%)")
                            ThemedSpinBox {
                                from: 0; to: 100; editable: true
                                value: gameSources.chatVolume
                                onValueModified: gameSources.chatVolume = value
                            }
                        }
                        SettingRow {
                            title: qsTr("Push-to-Talk")
                            description: app.microphoneEnabled ? qsTr("Hold the key to include your voice. The key is also sent to the game.")
                                : qsTr("Turn on the microphone in Audio to use this key.")
                            ThemedComboBox {
                                objectName: "talkKey"
                                width: Math.min(235, gameSources.width * 0.45)
                                model: [qsTr("Always open"), "V", "C", "F6", "F7", "F8", qsTr("Mouse 4"), qsTr("Mouse 5"), qsTr("Right Ctrl")]
                                currentIndex: gameSources.talk
                                onActivated: function(i) { gameSources.talk = i }
                            }
                        }
                        Label {
                            Layout.fillWidth: true
                            visible: gameSources.video !== 0 || gameSources.mode !== 0
                            color: window.t.textSecondary
                            wrapMode: Text.Wrap
                            text: gameSources.mode === 1 && gameSources.chat !== 0
                                ? qsTr("Choose independent game and voice chat applications. If one closes, its track goes silent. Select it again after restarting.")
                                : qsTr("Closing a selected source stops recording. If several windows match on startup, choose one again.")
                        }
                        Label {
                            Layout.fillWidth: true
                            visible: gameSources.dirty && app.replayActive && (gameSources.video !== app.sources.window
                                || gameSources.mode !== app.sources.mode || (gameSources.mode && gameSources.audio !== app.sources.audio)
                                || gameSources.chat !== app.sources.chat || gameSources.chatVolume !== app.sources.chatVolume)
                            color: window.t.warningColor
                            wrapMode: Text.Wrap
                            text: qsTr("Changing sources starts a new history. Save important clips first.")
                        }
                        RowLayout {
                            Layout.topMargin: 12
                            spacing: 10
                            ActionButton {
                                text: qsTr("Apply sources")
                                prominent: true
                                enabled: gameSources.ready && gameSources.dirty
                                onClicked: {
                                    const ok = gameSources.apply()
                                    toast.show(ok ? qsTr("Sources saved") : app.replayError || qsTr("Refresh the window list and try again."), ok)
                                }
                            }
                            ActionButton {
                                text: qsTr("Refresh windows")
                                onClicked: gameSources.refresh()
                                ToolTip.visible: hovered && gameSources.dirty
                                ToolTip.text: qsTr("Refresh discards pending source changes.")
                            }
                        }
                    }
                    Panel {
                        visible: window.currentPage === "Games"
                        heading: qsTr("Game profiles")
                        Label {
                            Layout.fillWidth: true
                            text: qsTr("Profiles override Video when the game is active. Switching profiles starts a new history. Alt-Tab keeps the profile until the game closes.")
                            wrapMode: Text.Wrap
                            color: window.t.textSecondary
                        }
                        ThemedComboBox {
                            id: gameWindow
                            objectName: "gameWindow"
                            Layout.fillWidth: true
                            Layout.topMargin: 12
                            model: app.windowLabels
                            displayText: currentIndex < 0 ? qsTr("Open a game and refresh the list") : currentText
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Layout.topMargin: 10
                            spacing: 12
                            ThemedComboBox {
                                id: gamePerf
                                Layout.fillWidth: true
                                model: [qsTr("Economy"), qsTr("Balanced"), qsTr("Adaptive")]
                                currentIndex: 2
                            }
                            ThemedComboBox {
                                id: gameFps
                                Layout.preferredWidth: 105
                                model: ["30 FPS", "45 FPS", "60 FPS"]
                                currentIndex: 2
                            }
                            ThemedSpinBox {
                                id: gameBitrate
                                from: 1; to: 200; value: app.videoBitrateMbps
                                editable: true
                                Accessible.name: qsTr("Bitrate")
                            }
                            Label { text: qsTr("Mbit/s"); color: window.t.textSecondary }
                            ActionButton {
                                text: qsTr("Save profile")
                                enabled: gameWindow.currentIndex >= 0
                                onClicked: {
                                    const ok = app.saveGame(gameWindow.currentIndex, [30,45,60][gameFps.currentIndex], gameBitrate.value, gamePerf.currentIndex)
                                    toast.show(ok ? qsTr("Profile saved") : qsTr("Refresh the window list and try again."), ok)
                                }
                            }
                        }
                        Repeater {
                            model: app.gameProfiles
                            delegate: SettingRow {
                                required property int index
                                required property var modelData
                                title: modelData.name
                                value: gamePerf.model[modelData.profile] + "  ·  " + modelData.fps + " FPS  ·  " + modelData.mbps + " " + qsTr("Mbit/s")
                                ActionButton {
                                    text: qsTr("Remove")
                                    onClicked: if (!app.removeGame(index)) toast.show(qsTr("Could not save settings"), false)
                                }
                            }
                        }
                    }
                    Panel {
                        visible: window.currentPage === "Overview"
                        heading: app.replayActive ? qsTr("Recording to memory") : qsTr("Replay buffer inactive")
                        SettingRow { visible: app.sources.window !== 0; title: qsTr("Window"); value: app.sources.windowName }
                        SettingRow { visible: app.replayActive && app.sources.game.length > 0; title: qsTr("Game profile"); value: app.sources.game + "  ·  " + app.sources.fps + " FPS  ·  " + app.sources.mbps + " " + qsTr("Mbit/s") }
                        SettingRow { visible: app.sources.talkKey > 0 && app.microphoneActive; title: qsTr("Push-to-Talk"); value: app.recordingStats.talking ? qsTr("Talking") : qsTr("Muted") }
                        SettingRow { title: qsTr("Available history"); value: app.replayBufferSeconds.toFixed(1) + qsTr(" seconds") }
                        SettingRow { title: qsTr("Memory used"); value: app.replayMemoryMiB.toFixed(1) + " MiB" }
                        SettingRow {
                            visible: app.sources.chat !== 0 && app.replayActive
                            title: qsTr("Game audio") + " / " + qsTr("Voice chat")
                            value: Math.round(app.recordingStats.gamePeak * 100) + "% / " + Math.round(app.recordingStats.chatPeak * 100) + "%"
                        }
                        SettingRow { title: qsTr("System audio"); value: app.audioActive ? app.audioDevice : qsTr("Not recording") }
                        SettingRow { title: qsTr("Microphone"); value: app.microphoneActive ? app.microphoneDevice : qsTr("Not recording") }
                        Label { Layout.fillWidth: true; visible: app.replayError.length > 0; text: app.replayError; color: t.errorColor; wrapMode: Text.Wrap }
                        SettingRow {
                            title: qsTr("Instant save duration (seconds)")
                            ThemedSpinBox { from: 1; to: 1800; editable: true; value: app.instantSaveSeconds; onValueModified: if (!app.setInstantSaveSeconds(value)) toast.show(qsTr("Could not save settings"), false) }
                        }
                        RowLayout {
                            Layout.topMargin: 12
                            ActionButton {
                                text: qsTr("Save %1").arg(window.durationLabel(app.instantSaveSeconds))
                                prominent: true
                                enabled: app.replayActive
                                onClicked: window.requestSave(app.instantSaveSeconds)
                            }
                            ActionButton { text: qsTr("Choose duration…"); enabled: app.replayActive; onClicked: app.requestSelectiveSave() }
                        }
                    }
                    Panel {
                        visible: window.currentPage === "Overview"
                        heading: qsTr("Capture status")
                        SettingRow { title: app.sources.window !== 0 ? qsTr("Window") : qsTr("Monitor"); value: app.captureMonitor }
                        SettingRow { title: qsTr("Resolution / encoder"); value: app.captureResolution + " / " + app.replayEncoder }
                        SettingRow { title: qsTr("Capture"); value: app.captureState + " · " + app.captureFps.toFixed(1) + " fps"; description: app.captureError }
                        SettingRow { title: qsTr("Export queue"); value: app.replayPendingExports ? qsTr("%1 pending").arg(app.replayPendingExports) : qsTr("No pending exports") }
                    }
                    Panel {
                        visible: window.currentPage === "Replay/Export"
                        heading: qsTr("Clip lengths")
                        SettingRow {
                            title: qsTr("Selective save")
                            description: qsTr("%1 opens a menu and fixes the clip end immediately.").arg(app.selectiveSaveHotkey)
                            ActionButton { text: qsTr("Choose duration…"); enabled: app.replayActive; onClicked: app.requestSelectiveSave() }
                        }
                        SettingRow { title: qsTr("Instant save"); value: window.durationLabel(app.instantSaveSeconds) + " · " + app.instantSaveHotkey }
                    }
                    Panel {
                        visible: window.currentPage === "Replay/Export"
                        heading: qsTr("Duration presets")
                        PresetEditor { objectName: "settingsPresets" }
                    }
                    Panel {
                        visible: window.currentPage === "Replay/Export"
                        heading: qsTr("Saved recordings")
                        SettingRow {
                            title: qsTr("File format")
                            ThemedComboBox {
                                model: ["MP4", "MKV"]
                                currentIndex: app.outputFormat
                                onActivated: function(index) {
                                    if (!app.setOutputFormat(index)) {
                                        currentIndex = app.outputFormat
                                        toast.show(qsTr("Could not save settings"), false)
                                    }
                                }
                            }
                        }
                        SettingRow {
                            title: qsTr("Destination")
                            value: app.outputDirectory
                            Row {
                                spacing: 6
                                ActionButton {
                                    text: qsTr("Change folder")
                                    enabled: !window.exportBusy && !app.library.sequence.dirty
                                    onClicked: if (!app.chooseRecordingDirectory())
                                        toast.show(qsTr("Cannot save to this folder. Check access and try again."), false)
                                }
                                ActionButton { text: qsTr("Open folder"); onClicked: app.openOutputFolder() }
                            }
                        }
                        SettingRow {
                            title: qsTr("Free space reserve (MiB)")
                            description: qsTr("Stop saving before the disk fills up. Existing recordings are kept.")
                            ThemedSpinBox {
                                objectName: "diskReserve"
                                from: 0; to: 1048576; stepSize: 256
                                editable: true
                                width: 165
                                value: app.reserveMiB
                                onValueModified: if (!app.setReserveMiB(value)) {
                                    value = app.reserveMiB
                                    toast.show(qsTr("Could not save settings"), false)
                                }
                            }
                        }
                        SettingRow { title: qsTr("Export queue"); value: app.replayPendingExports.toString() }
                    }
                    Panel {
                        visible: window.currentPage === "Video"
                        heading: qsTr("Capture and encoding")
                        SettingRow {
                            title: qsTr("Video capture")
                            description: qsTr("Stopping capture clears the replay buffer")
                            ThemedSwitch {
                                checked: app.replayActive
                                onClicked: if (!app.setRecordingEnabled(checked)) toast.show(qsTr("Could not change capture state"), false)
                            }
                        }
                        SettingRow {
                            title: qsTr("Monitor")
                            description: app.sources.window !== 0 ? qsTr("Manage this source in Video → Games and applications.") : qsTr("Changing the monitor restarts capture and clears replay history.")
                            enabled: app.sources.window === 0
                            ThemedComboBox {
                                model: app.videoMonitorNames
                                currentIndex: mainScroll.videoMonitorDraft
                                onActivated: function(index) { mainScroll.videoMonitorDraft = index }
                            }
                        }
                        SettingRow {
                            title: qsTr("Automatic setup")
                            description: app.videoCheck.running
                                ? qsTr("Testing the video encoder with synthetic frames…")
                                : app.videoCheck.failed ? qsTr("No stable mode found. Close demanding apps and try again.")
                                : qsTr("Briefly loads the GPU without recording your screen or sound. Test before starting a game.")
                            ActionButton {
                                objectName: "checkHardware"
                                text: app.videoCheck.running ? qsTr("Cancel") : qsTr("Test this PC")
                                onClicked: {
                                    if (app.videoCheck.running) app.cancelVideoCheck()
                                    else app.checkVideo(app.videoMonitorIds[mainScroll.videoMonitorDraft])
                                }
                            }
                        }
                        SettingRow {
                            property var result: app.videoCheck
                            visible: !!result.encoder && result.monitor === app.videoMonitorIds[mainScroll.videoMonitorDraft]
                            title: visible ? qsTr("%1×%2 · %3 FPS · %4 Mbps")
                                .arg(result.width).arg(result.height).arg(result.fps).arg(result.bitrate) : ""
                            description: visible ? qsTr("%1 · %2 fresh FPS in the test. Uses Auto, H.264 and Adaptive. Apply to restart capture.")
                                .arg(result.encoder).arg(result.measured) : ""
                            ActionButton {
                                objectName: "useRecommendation"
                                text: qsTr("Fill in settings")
                                onClicked: {
                                    const result = app.videoCheck
                                    if (!result.encoder || result.monitor !== app.videoMonitorIds[mainScroll.videoMonitorDraft]) return
                                    mainScroll.videoResolutionDraft = result.resolution
                                    mainScroll.videoProfileDraft = 2
                                    mainScroll.videoRateControlDraft = 0
                                    mainScroll.videoEncoderDraft = 0
                                    mainScroll.videoCodecDraft = 0
                                    mainScroll.videoFpsDraft = result.fps
                                    mainScroll.videoBitrateDraft = result.bitrate
                                    toast.show(qsTr("Check the settings and click Apply to save."), true)
                                }
                            }
                        }
                        SettingRow {
                            title: qsTr("Performance profile")
                            description: mainScroll.videoProfileDraft === 0
                                ? qsTr("Faster encoding on supported hardware. Fine details may be softer.")
                                : mainScroll.videoProfileDraft === 2
                                    ? qsTr("Reduces recording to 45, 30 or 20 FPS under sustained GPU load and recovers gradually.")
                                    : qsTr("Keeps the selected frame rate unless recording falls behind.")
                            ThemedComboBox {
                                objectName: "videoPerformanceProfile"
                                model: [qsTr("Economy"), qsTr("Balanced"), qsTr("Adaptive")]
                                currentIndex: mainScroll.videoProfileDraft
                                onActivated: function(index) { mainScroll.videoProfileDraft = index }
                            }
                        }
                        SettingRow {
                            title: qsTr("Frame rate")
                            description: qsTr("Changes restart capture and clear the current replay history.")
                            ThemedComboBox {
                                objectName: "videoFrameRate"
                                model: [30, 45, 60]
                                currentIndex: model.indexOf(mainScroll.videoFpsDraft)
                                onActivated: function(index) { mainScroll.videoFpsDraft = model[index] }
                            }
                        }
                        SettingRow {
                            title: qsTr("Video bitrate")
                            description: qsTr("Target bitrate used by the replay encoder.")
                            ThemedSpinBox {
                                id: bitrateSpin
                                from: 1; to: 200
                                editable: true
                                value: mainScroll.videoBitrateDraft
                                onValueModified: mainScroll.videoBitrateDraft = value
                                textFromValue: function(value) { return value + qsTr(" Mbps") }
                                valueFromText: function(text) { return Number(text.replace(/[^0-9-]/g, "")) }
                                contentItem: TextInput {
                                    color: window.t.textPrimary
                                    selectionColor: window.t.accentColor
                                    selectedTextColor: window.t.accentForeground
                                    text: bitrateSpin.displayText
                                    selectByMouse: true
                                    horizontalAlignment: TextInput.AlignHCenter
                                    verticalAlignment: TextInput.AlignVCenter
                                    onActiveFocusChanged: if (activeFocus) selectAll()
                                    onAccepted: {
                                        bitrateSpin.value = bitrateSpin.valueFromText(text, bitrateSpin.locale)
                                        mainScroll.videoBitrateDraft = bitrateSpin.value
                                    }
                                }
                            }
                        }
                        SettingRow {
                            title: qsTr("Resolution")
                            description: qsTr("Output size; non-native modes scale the captured image.")
                            ThemedComboBox {
                                resolutionMonitorIndex: mainScroll.videoMonitorDraft
                                model: app.videoResolutionNames
                                currentIndex: mainScroll.videoResolutionDraft
                                onActivated: function(index) { mainScroll.videoResolutionDraft = index }
                            }
                        }
                        SettingRow {
                            title: qsTr("Rate control")
                            description: qsTr("CBR keeps bitrate steady; VBR allows peaks; CQP targets constant quality.")
                            ThemedComboBox {
                                model: [qsTr("CBR"), qsTr("VBR"), qsTr("CQP")]
                                currentIndex: mainScroll.videoRateControlDraft
                                onActivated: function(index) { mainScroll.videoRateControlDraft = index }
                            }
                        }
                        SettingRow {
                            title: qsTr("Video codec")
                            description: qsTr("HEVC and AV1 need hardware support. Lower the bitrate to use less memory.")
                            ThemedComboBox {
                                width: 200
                                model: ["H.264", "HEVC (H.265)", "AV1"]
                                enabled: mainScroll.videoEncoderDraft !== 4
                                currentIndex: mainScroll.videoCodecDraft
                                onActivated: function(index) { mainScroll.videoCodecDraft = index }
                            }
                        }
                        SettingRow {
                            title: qsTr("Active capture path")
                            visible: app.replayActive
                            value: app.replayEncoder + " · " + [qsTr("Starting…"), "D3D11 → NV12", qsTr("NV12 via RAM"), qsTr("BGRA via CPU")][app.recordingStats.path]
                            description: app.recordingStats.path > 1 ? qsTr("Direct GPU transfer is unavailable for this adapter and encoder combination.") : ""
                        }
                        SettingRow {
                            title: qsTr("Encoder")
                            description: qsTr("Auto first tries the GPU connected to the selected monitor. If unavailable, it tries other encoders.")
                            ThemedComboBox {
                                width: 200
                                model: app.videoEncoderNames
                                currentIndex: mainScroll.videoEncoderDraft
                                onActivated: function(index) { mainScroll.videoEncoderDraft = index; if (index === 4) mainScroll.videoCodecDraft = 0 }
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            ActionButton {
                                objectName: "applyVideoSettings"
                                text: qsTr("Apply video settings")
                                prominent: true
                                enabled: mainScroll.videoProfileDraft !== app.videoProfileIndex
                                         || mainScroll.videoCodecDraft !== app.videoCodecIndex
                                         || mainScroll.videoMonitorDraft !== app.videoMonitorIndex
                                         || mainScroll.videoResolutionDraft !== app.videoResolutionIndex
                                         || mainScroll.videoRateControlDraft !== app.videoRateControlIndex
                                         || mainScroll.videoFpsDraft !== app.videoFps
                                         || mainScroll.videoBitrateDraft !== app.videoBitrateMbps
                                         || mainScroll.videoEncoderDraft !== app.videoEncoderIndex
                                onClicked: {
                                    if (app.applyVideoSettings(mainScroll.videoFpsDraft,
                                                              mainScroll.videoBitrateDraft,
                                                              mainScroll.videoEncoderDraft,
                                                              app.videoMonitorIds[mainScroll.videoMonitorDraft],
                                                              mainScroll.videoResolutionDraft,
                                                              mainScroll.videoRateControlDraft, mainScroll.videoCodecDraft, mainScroll.videoProfileDraft))
                                        toast.show(qsTr("Video settings applied; replay history restarted"), true)
                                    else
                                        toast.show(mainScroll.videoCodecDraft === 0 ? qsTr("Could not apply video settings") : qsTr("Could not start this codec. Try another encoder or H.264."), false)
                                }
                            }
                        }
                    }
                    Panel {
                        visible: window.currentPage === "Replay/Buffer"
                        heading: qsTr("Buffer limits")
                        SettingRow {
                            title: qsTr("Maximum history")
                            description: qsTr("The buffer holds encoded video and audio in memory.")
                            ThemedSpinBox {
                                id: durationSpin
                                from: 5
                                to: 1800
                                editable: true
                                value: mainScroll.bufferDurationDraft
                                onValueModified: mainScroll.bufferDurationDraft = value
                                textFromValue: function(value) { return value + qsTr(" s") }
                                valueFromText: function(text) { return Number(text.replace(/[^0-9-]/g, "")) }
                                contentItem: TextInput {
                                    color: window.t.textPrimary
                                    selectionColor: window.t.accentColor
                                    selectedTextColor: window.t.accentForeground
                                    text: durationSpin.displayText
                                    selectByMouse: true
                                    horizontalAlignment: TextInput.AlignHCenter
                                    verticalAlignment: TextInput.AlignVCenter
                                    onActiveFocusChanged: if (activeFocus) selectAll()
                                    onAccepted: {
                                        durationSpin.value = durationSpin.valueFromText(text, durationSpin.locale)
                                        mainScroll.bufferDurationDraft = durationSpin.value
                                    }
                                }
                            }
                        }
                        SettingRow {
                            title: qsTr("Memory limit")
                            description: qsTr("Maximum for the replay buffer. Windows memory pressure can temporarily reduce it.")
                            ThemedSpinBox {
                                id: memorySpin
                                from: 128
                                to: 32768
                                stepSize: 128
                                editable: true
                                value: mainScroll.bufferMemoryDraft
                                onValueModified: mainScroll.bufferMemoryDraft = value
                                textFromValue: function(value) { return value + qsTr(" MiB") }
                                valueFromText: function(text) { return Number(text.replace(/[^0-9-]/g, "")) }
                                contentItem: TextInput {
                                    color: window.t.textPrimary
                                    selectionColor: window.t.accentColor
                                    selectedTextColor: window.t.accentForeground
                                    text: memorySpin.displayText
                                    selectByMouse: true
                                    horizontalAlignment: TextInput.AlignHCenter
                                    verticalAlignment: TextInput.AlignVCenter
                                    onActiveFocusChanged: if (activeFocus) selectAll()
                                    onAccepted: {
                                        memorySpin.value = memorySpin.valueFromText(text, memorySpin.locale)
                                        mainScroll.bufferMemoryDraft = memorySpin.value
                                    }
                                }
                            }
                        }
                        SettingRow { title: qsTr("Currently buffered"); value: app.replayBufferSeconds.toFixed(1) + qsTr(" s") }
                        SettingRow { title: qsTr("Replay ring"); value: app.replayMemoryMiB.toFixed(1) + " / " + app.recordingStats.limitMiB + " MiB" }
                        SettingRow { title: qsTr("Held outside the ring by saves"); value: app.recordingStats.retainedMiB.toFixed(1) + " MiB" }
                        SettingRow { title: qsTr("Process private memory"); value: app.recordingStats.privateMiB > 0 ? app.recordingStats.privateMiB.toFixed(1) + " MiB" : "—" }
                        SettingRow { title: qsTr("Estimated size at target bitrate"); value: Math.ceil(mainScroll.mibPerSecond * mainScroll.bufferDurationDraft) + " MiB" }
                        SettingRow {
                            title: qsTr("Estimated history within limit")
                            objectName: "historyEstimate"
                            value: window.durationLabel(Math.floor(Math.min(mainScroll.bufferDurationDraft, mainScroll.budgetMiB / mainScroll.mibPerSecond)))
                        }
                        Label {
                            Layout.fillWidth: true
                            visible: app.recordingStats.limitMiB < app.replayMemoryLimitMiB
                            text: qsTr("Low available memory. Temporary limit of %1 MiB.").arg(app.recordingStats.limitMiB)
                            color: window.t.warningColor
                            wrapMode: Text.Wrap
                        }
                        Label {
                            Layout.fillWidth: true
                            visible: mainScroll.mibPerSecond * mainScroll.bufferDurationDraft > mainScroll.budgetMiB
                            text: qsTr("The configured memory limit may shorten the requested history at the current bitrate.")
                            color: window.t.warningColor
                            wrapMode: Text.Wrap
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Layout.topMargin: 12
                            spacing: 16
                            ActionButton {
                                text: qsTr("Apply buffer settings")
                                prominent: true
                                enabled: mainScroll.bufferDurationDraft !== app.replayConfiguredSeconds
                                         || mainScroll.bufferMemoryDraft !== app.replayMemoryLimitMiB
                                onClicked: {
                                    if (app.applyReplayBufferSettings(mainScroll.bufferDurationDraft, mainScroll.bufferMemoryDraft))
                                        toast.show(app.replayActive ? qsTr("Buffer updated without restarting") : qsTr("Buffer settings saved"), true)
                                    else
                                        toast.show(qsTr("Could not apply buffer settings"), false)
                                }
                            }
                            Label { Layout.fillWidth: true; text: qsTr("Recording continues. Lower limits only remove the oldest footage that no longer fits."); color: window.t.textSecondary; wrapMode: Text.Wrap }
                        }
                    }
                    Panel {
                        visible: window.currentPage === "Settings/App"
                        heading: qsTr("Appearance")
                        SettingRow {
                            title: qsTr("Language")
                            description: qsTr("Applied immediately")
                            ThemedComboBox {
                                width: 190
                                model: ["System / Системный", "English", "Русский"]
                                currentIndex: app.language === "russian" ? 2 : app.language === "english" ? 1 : 0
                                onActivated: app.setLanguage(["system", "english", "russian"][currentIndex])
                            }
                        }
                        SettingRow {
                            title: qsTr("Theme")
                            description: qsTr("Applied immediately")
                            RowLayout {
                                ActionButton { text: qsTr("Dark"); prominent: themeManager.mode === "dark"; onClicked: app.setTheme("dark") }
                                ActionButton { text: qsTr("Light"); prominent: themeManager.mode === "light"; onClicked: app.setTheme("light") }
                            }
                        }
                        SettingRow {
                            title: qsTr("Accent color")
                            description: qsTr("Applied immediately")
                            ActionButton { text: qsTr("Choose color"); onClicked: inlineColorWheel.visible = !inlineColorWheel.visible }
                        }
                        ColorWheel {
                            id: inlineColorWheel
                            visible: false
                            Layout.alignment: Qt.AlignRight
                            Layout.preferredWidth: 280
                            Layout.preferredHeight: 280
                        }
                        Flow {
                            Layout.fillWidth: true
                            spacing: 8
                            Repeater {
                                model: ["#e53935", "#fb8c00", "#fdd835", "#43a047", "#0078d4", "#4fc3f7", "#8e24aa", "#ec407a", "#6d4c41", "#9e9e9e", "#ffffff", "#202020"]
                                delegate: Button {
                                    required property string modelData
                                    width: 36; height: 36
                                    Accessible.name: qsTr("Accent color") + " " + modelData
                                    onClicked: themeManager.accent = modelData
                                    background: Rectangle {
                                        radius: 6; antialiasing: true; color: modelData
                                        border.width: themeManager.accent === modelData ? 3 : 1
                                        border.color: themeManager.accent === modelData ? window.t.textPrimary : window.t.borderColor
                                    }
                                }
                            }
                        }
                    }
                    Panel {
                        visible: window.currentPage === "Settings/App"
                        heading: qsTr("Notifications")
                        SettingRow {
                            title: qsTr("Position")
                            ThemedComboBox {
                                id: notificationCorner
                                property var tokens: ["topRight", "topLeft", "bottomRight", "bottomLeft"]
                                model: [qsTr("Top right"), qsTr("Top left"), qsTr("Bottom right"), qsTr("Bottom left")]
                                currentIndex: Math.max(0, tokens.indexOf(app.notificationPosition))
                            }
                        }
                        SettingRow {
                            title: qsTr("Duration")
                            ThemedSwitch { id: noticeDuration; checked: app.notificationShowDuration; onClicked: window.saveNotificationSettings() }
                        }
                        SettingRow {
                            title: qsTr("Filename")
                            ThemedSwitch { id: noticeFilename; checked: app.notificationShowFilename; onClicked: window.saveNotificationSettings() }
                        }
                        SettingRow {
                            title: qsTr("Path")
                            ThemedSwitch { id: noticePath; checked: app.notificationShowPath; onClicked: window.saveNotificationSettings() }
                        }
                        SettingRow {
                            title: qsTr("Replace default message")
                            ThemedSwitch { id: noticeReplace; checked: app.notificationReplaceDefault; enabled: notificationText.length > 0; onClicked: window.saveNotificationSettings() }
                        }
                        Label { text: qsTr("Custom text"); color: t.textPrimary }
                        RowLayout {
                            Layout.fillWidth: true
                            ThemedTextField { id: notificationText; text: app.notificationMessage; maximumLength: 120; Layout.fillWidth: true; Layout.minimumWidth: 0 }
                            Label { text: notificationText.length + " / 120"; color: t.textSecondary }
                        }
                        ActionButton {
                            text: qsTr("Save notification settings")
                            onClicked: {
                                if (app.setNotificationSettings(notificationCorner.tokens[notificationCorner.currentIndex], notificationText.text, noticeDuration.checked, noticeFilename.checked, noticePath.checked, noticeReplace.checked))
                                    toast.show(qsTr("Notification settings saved"), true)
                                else toast.show(qsTr("Could not save notification settings"), false)
                            }
                        }
                    }
                    Panel {
                        visible: window.currentPage === "Settings/App"
                        heading: qsTr("About")
                        SettingRow {
                            title: "DesktopReplay"
                            value: app.version + " · " + app.buildType
                            ActionButton { text: qsTr("Updates"); onClicked: window.showUpdates() }
                        }
                        SettingRow { title: qsTr("Qt runtime"); value: app.qtVersion }
                    }
                    Panel {
                        visible: window.currentPage === "Settings/App"
                        heading: qsTr("Recording performance")
                        Label {
                            objectName: "recordingSummary"
                            Layout.fillWidth: true; wrapMode: Text.Wrap
                            color: window.t.textPrimary; text: app.recordingSummary
                        }
                        SettingRow {
                            title: qsTr("Replay memory")
                            value: app.replayMemoryMiB.toFixed(1) + " / " + app.recordingStats.limitMiB + " MiB"
                        }
                        SettingRow {
                            title: qsTr("System audio")
                            value: !app.systemAudioEnabled ? qsTr("Off") : app.audioActive ? qsTr("Active") : qsTr("Not recording")
                        }
                        SettingRow {
                            title: qsTr("Microphone")
                            value: !app.microphoneEnabled ? qsTr("Off") : !app.microphoneActive ? qsTr("Not recording")
                                : app.sources.talkKey > 0 && !app.recordingStats.talking ? qsTr("Muted") : qsTr("Active")
                        }
                        SettingRow {
                            title: qsTr("Anonymous report")
                            description: qsTr("Only counters and recording status. No paths or device names.")
                            ActionButton {
                                objectName: "copyDiagnostics"
                                text: qsTr("Copy report")
                                onClicked: { app.copyDiagnostics(); toast.show(qsTr("Report copied"), true) }
                            }
                        }
                        SettingRow { title: qsTr("Global / active profile"); value: app.videoFps + " / " + (app.replayActive ? app.recordingStats.activeFps + " FPS" : "—") }
                        SettingRow { title: qsTr("New frames / repeats"); value: app.replayActive ? app.recordingStats.fresh.toFixed(1) + " / " + app.recordingStats.repeated.toFixed(1) + " FPS" : "—" }
                        SettingRow { title: qsTr("Encoding speed"); value: app.replayActive ? app.recordingStats.encoded.toFixed(1) + " FPS" : "—" }
                        SettingRow { title: qsTr("Recording limit"); value: !app.replayActive ? "—" : app.recordingStats.idle ? qsTr("Idle") : app.recordingStats.target + " FPS" }
                        SettingRow { title: qsTr("Display GPU (3D)"); visible: app.recordingStats.total >= 0; value: app.recordingStats.total.toFixed(1) + " %" }
                        SettingRow { title: qsTr("Other apps on display GPU (3D)"); visible: app.recordingStats.load >= 0; value: app.recordingStats.load.toFixed(1) + " %" }
                        SettingRow { title: qsTr("GPU queue full"); value: String(app.recordingStats.busy) }
                        SettingRow { title: qsTr("Frames replaced before encoding"); value: String(app.recordingStats.superseded) }
                        SettingRow { title: qsTr("Encoder restarts"); value: String(app.recordingStats.restarts) }
                        Label { Layout.fillWidth: true; color: window.t.textSecondary; wrapMode: Text.Wrap; text: qsTr("Recording pauses when Windows locks and starts a new history on unlock.") }
                    }
                    Panel {
                        visible: window.currentPage === "Settings/App"
                        heading: qsTr("Diagnostics")
                        SettingRow { title: qsTr("Settings"); value: app.settingsPath; ActionButton { text: qsTr("Open folder"); onClicked: app.openSettingsFolder() } }
                        SettingRow { title: qsTr("Logs"); value: app.logPath; ActionButton { text: qsTr("Open folder"); onClicked: app.openLogFolder() } }
                        Label { Layout.fillWidth: true; visible: app.startupWarnings.length > 0; text: app.startupWarnings.join("\n"); wrapMode: Text.Wrap; color: t.warningColor }
                    }
                    Label { visible: window.currentPage === "Settings/App"; text: "© iammaivseee • HABIT"; color: t.textSecondary }
                    Item { implicitHeight: 24 }
                }
            }
            ScrollView {
                id: audioScroll
                objectName: "audioScroll"
                readonly property bool canTest: visible && window.visible && window.visibility !== Window.Minimized
                readonly property bool testing: ["opening","live","probe"].indexOf(app.micTestState) >= 0
                onCanTestChanged: if (!canTest && app.micTestState) app.endMicrophoneTest()
                onDraftMicDeviceChanged: if (app.micTestState) app.endMicrophoneTest()
                anchors.fill: parent
                visible: window.currentPage === "Audio/System"
                clip: true
                ScrollBar.vertical.policy: ScrollBar.AsNeeded
                contentHeight: audioContent.implicitHeight + 56

                property bool draftEnabled: app.systemAudioEnabled
                property int draftDevice: app.audioOutputIndex
                property int draftVolume: app.audioVolume
                property int draftBitrate: app.audioBitrateKbps
                property bool draftMicEnabled: app.microphoneEnabled
                property int draftMicDevice: app.audioInputIndex
                property bool draftNoise: app.noiseSuppression
                property bool draftEcho: app.echoCancellation
                property bool draftMergeAudio: app.mergeAudio
                readonly property bool hasChanges: restartNeeded
                readonly property bool restartNeeded: draftNoise !== app.noiseSuppression || draftEcho !== app.echoCancellation || draftMergeAudio !== app.mergeAudio || draftMicEnabled !== app.microphoneEnabled
                                          || draftMicDevice !== app.audioInputIndex
                                          || draftEnabled !== app.systemAudioEnabled
                                          || draftDevice !== app.audioOutputIndex
                                          || draftVolume !== app.audioVolume
                                          || draftBitrate !== app.audioBitrateKbps

                ColumnLayout {
                    id: audioContent
                    width: Math.min(760, audioScroll.availableWidth - 64)
                    x: 32
                    y: 28
                    spacing: 20

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 4
                        Label {
                            text: qsTr("Audio")
                            color: t.textPrimary
                            font.family: "Segoe UI Variable Display"
                            font.pixelSize: 28
                            font.weight: Font.DemiBold
                        }
                        Label {
                            Layout.fillWidth: true
                            text: qsTr("Choose desktop sound and microphone audio for your replays")
                            color: t.textSecondary
                            font.pixelSize: 13
                            wrapMode: Text.Wrap
                        }
                    }

                    ActionButton {
                        objectName: "refreshAudioDevices"
                        text: qsTr("Refresh devices")
                        enabled: !audioScroll.hasChanges && !audioScroll.testing
                        onClicked: {
                            app.refreshAudioDevices()
                            audioScroll.draftDevice = app.audioOutputIndex
                            audioScroll.draftMicDevice = app.audioInputIndex
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: !!recordingStatus.warning
                        text: recordingStatus.warning + " " + qsTr("Reconnect the device. DesktopReplay retries unavailable audio devices automatically.")
                        color: t.errorColor
                        wrapMode: Text.Wrap
                    }
                    ActionButton {
                        text: qsTr("Apply")
                        prominent: true
                        enabled: audioScroll.hasChanges
                        onClicked: {
                            const ok = window.applyCurrentPage()
                            toast.show(ok ? qsTr("Audio settings applied; check capture status above") : qsTr("Could not apply audio settings; see diagnostics"), ok)
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: audioScroll.hasChanges
                        text: qsTr("Applying restarts the replay buffer and discards footage buffered so far")
                        color: t.textSecondary
                        wrapMode: Text.Wrap
                    }
                    Panel {
                        heading: qsTr("System audio")

                        SettingRow {
                            title: qsTr("Status")
                            description: app.audioActive
                                         ? qsTr("Capturing: %1").arg(app.audioDevice)
                                         : qsTr("Audio capture is not running")
                        }
                        SettingRow {
                            title: qsTr("Enabled")
                            description: qsTr("Include desktop audio in saved replays")
                            ThemedSwitch {
                                checked: audioScroll.draftEnabled
                                onClicked: audioScroll.draftEnabled = checked
                            }
                        }
                        SettingRow {
                            title: qsTr("Output device")
                            description: app.sources.mode ? qsTr("Manage this source in Video → Games and applications.") : qsTr("System default is resolved when capture starts")
                            enabled: app.sources.mode === 0
                            ThemedComboBox {
                                width: 300
                                model: app.audioOutputNames
                                currentIndex: audioScroll.draftDevice
                                onActivated: function(index) { audioScroll.draftDevice = index }
                            }
                        }
                        SettingRow {
                            title: qsTr("Volume")
                            description: qsTr("Gain applied before encoding")
                            RowLayout {
                                spacing: 10
                                ThemedSlider {
                                    id: audioVolumeSlider
                                    Layout.preferredWidth: 180
                                    Layout.minimumWidth: 180
                                    Layout.maximumWidth: 180
                                    from: 0
                                    to: 100
                                    stepSize: 5
                                    value: audioScroll.draftVolume
                                    onValueChanged: audioScroll.draftVolume = Math.round(value)
                                }
                                Label {
                                    Layout.preferredWidth: 55; Layout.minimumWidth: 55; Layout.maximumWidth: 55
                                    text: audioScroll.draftVolume + qsTr(" %")
                                    color: t.textPrimary
                                    font.pixelSize: 13
                                }
                            }
                        }
                        SettingRow {
                            title: qsTr("Bitrate")
                            description: qsTr("AAC-LC, 48 kHz, stereo")
                            ThemedComboBox {
                                width: 120
                                model: [128, 160, 192, 256]
                                currentIndex: {
                                    const index = model.indexOf(audioScroll.draftBitrate)
                                    return index >= 0 ? index : 2
                                }
                                onActivated: function(index) { audioScroll.draftBitrate = Number(currentText) }
                            }
                        }
                    }

                    Panel {
                        heading: qsTr("Microphone")
                        SettingRow {
                            title: qsTr("Noise suppression")
                            description: qsTr("Reduce background noise from the microphone")
                            ThemedSwitch { checked: audioScroll.draftNoise; onClicked: audioScroll.draftNoise = checked }
                        }
                        SettingRow {
                            title: qsTr("Echo cancellation")
                            description: qsTr("Reduce speaker sound picked up by the microphone; requires system audio capture")
                            ThemedSwitch { checked: audioScroll.draftEcho; onClicked: audioScroll.draftEcho = checked }
                        }
                        SettingRow {
                            title: qsTr("Merge audio")
                            description: qsTr("Combine system sound and microphone in one track")
                            ThemedSwitch { checked: audioScroll.draftMergeAudio; onClicked: audioScroll.draftMergeAudio = checked }
                        }
                        SettingRow {
                            title: qsTr("Status")
                            description: app.microphoneActive ? qsTr("Capturing: %1").arg(app.microphoneDevice)
                                : app.microphoneEnabled
                                  ? qsTr("Not capturing. %1").arg(app.microphoneDevice)
                                  : qsTr("Microphone is off")
                        }
                        SettingRow {
                            title: qsTr("Enabled")
                            description: qsTr("Capture microphone audio for replays")
                            ThemedSwitch {
                                checked: audioScroll.draftMicEnabled
                                onClicked: audioScroll.draftMicEnabled = checked
                            }
                        }
                        SettingRow {
                            title: qsTr("Input device")
                            description: qsTr("System default is resolved when capture starts")
                            ThemedComboBox {
                                width: 300
                                model: app.audioInputNames
                                currentIndex: audioScroll.draftMicDevice
                                onActivated: function(index) { audioScroll.draftMicDevice = index }
                            }
                        }
                        SettingRow {
                            title: qsTr("Volume")
                            description: qsTr("Applies immediately to new audio. 200% adds up to 6 dB without clearing replay history.")
                            RowLayout {
                                spacing: 10
                                ThemedSlider {
                                    Layout.preferredWidth: 180; Layout.minimumWidth: 180; Layout.maximumWidth: 180
                                    id: recordingMicVolume
                                    objectName: "recordingMicVolume"
                                    from: 0; to: app.maxMicrophoneVolume; stepSize: 5
                                    snapMode: Slider.SnapAlways
                                    Accessible.name: qsTr("Microphone volume")
                                    value: app.microphoneVolume
                                    function applyGain(save) {
                                        if (!app.setRecordingGain(Math.round(value), save)) {
                                            value = app.microphoneVolume
                                            toast.show(qsTr("Cannot save microphone volume"), false)
                                        }
                                    }
                                    onMoved: applyGain(!pressed)
                                    onPressedChanged: if (!pressed) applyGain(true)
                                }
                                Label { Layout.preferredWidth: 55; Layout.minimumWidth: 55; Layout.maximumWidth: 55; text: Math.round(recordingMicVolume.value) + qsTr(" %"); color: t.textPrimary }
                            }
                        }
                        SettingRow {
                            title: qsTr("Input level")
                            description: app.micTestState === "opening" ? qsTr("Connecting…")
                                : app.micTestState === "failed" ? qsTr("Input unavailable. Check the device and microphone permissions.")
                                : audioScroll.testing && app.sources.talkKey > 0
                                ? qsTr("Hold %1 to talk.").arg([ "", "V", "C", "F6", "F7", "F8", qsTr("Mouse 4"), qsTr("Mouse 5"), qsTr("Right Ctrl") ][app.sources.talkKey])
                                : audioScroll.testing ? qsTr("Speak now. The test stops after 15 seconds.")
                                : qsTr("Speak into the microphone to check the signal while recording is active")
                            ProgressBar {
                                id: micMeter
                                objectName: "microphoneMeter"
                                Accessible.name: qsTr("Input level")
                                width: 245; from: 0; to: 1; value: app.microphoneLevel
                                background: Rectangle { implicitWidth: 245; implicitHeight: 10; radius: 5; color: window.t.controlBackground; border.color: window.t.borderColor }
                                contentItem: Item {
                                    implicitHeight: 10
                                    Rectangle {
                                        width: parent.width * micMeter.visualPosition
                                        height: parent.height
                                        radius: 5
                                        color: micMeter.value >= 0.95 ? window.t.warningColor : window.t.accentColor
                                    }
                                }
                            }
                        }
                        SettingRow {
                            visible: app.micTestAvailable
                            title: qsTr("Microphone test")
                            description: app.micTestState === "live" ? qsTr("Showing the current recording level.")
                                : qsTr("Checks the selected input and gain without saving audio. Push-to-Talk applies.")
                            ActionButton {
                                objectName: "testMicrophone"
                                enabled: audioScroll.canTest && app.micTestState !== "closing"
                                text: audioScroll.testing ? qsTr("Stop test") : qsTr("Test microphone")
                                onClicked: {
                                    if (audioScroll.testing) app.endMicrophoneTest()
                                    else if (!app.testMicrophone(audioScroll.draftMicDevice))
                                        toast.show(qsTr("Cannot start microphone test"), false)
                                }
                            }
                        }
                    }


                }
            }

            ScrollView {
                id: hotkeyScroll
                anchors.fill: parent
                visible: window.currentPage === "Settings/Hotkeys"
                clip: true

                ColumnLayout {
                    width: Math.min(760, hotkeyScroll.availableWidth - 64)
                    x: 32
                    y: 28
                    spacing: 20
                    Label {
                        text: qsTr("Global hotkeys")
                        color: t.textPrimary
                        font.pixelSize: 28
                        font.weight: Font.DemiBold
                    }
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Enter a combination such as Ctrl+Shift+F10. Shortcuts work while another application is focused.")
                        color: t.textSecondary
                        wrapMode: Text.Wrap
                    }
                    Panel {
                        heading: qsTr("Save shortcuts")
                        SettingRow {
                            title: qsTr("Instant save")
                            description: qsTr("Save the configured replay duration")
                            ThemedTextField {
                                id: instantHotkeyInput
                                width: 220
                                text: app.instantSaveHotkey
                                selectByMouse: true
                                Accessible.name: qsTr("Instant save shortcut")
                            }
                        }
                        SettingRow {
                            title: qsTr("Mark moment")
                            description: qsTr("Optional shortcut. Marks stay in the buffer until you save the replay or the buffer rolls over.")
                            ThemedTextField {
                                id: markerKey
                                width: 220
                                text: app.markerHotkey
                                selectByMouse: true
                                Accessible.name: qsTr("Mark moment")
                            }
                        }
                        SettingRow {
                            title: qsTr("Selective save")
                            description: qsTr("Open the clip duration chooser")
                            ThemedTextField {
                                id: selectiveHotkeyInput
                                width: 220
                                text: app.selectiveSaveHotkey
                                selectByMouse: true
                                Accessible.name: qsTr("Selective save shortcut")
                            }
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        text: app.hotkeyStatus
                        color: t.textSecondary
                        wrapMode: Text.Wrap
                    }
                    RowLayout {
                        ActionButton {
                            text: qsTr("Apply")
                            prominent: true
                            onClicked: {
                                if (app.applyHotkeys(instantHotkeyInput.text, selectiveHotkeyInput.text, markerKey.text)) {
                                    instantHotkeyInput.text = app.instantSaveHotkey
                                    selectiveHotkeyInput.text = app.selectiveSaveHotkey; markerKey.text = app.markerHotkey
                                    toast.show(qsTr("Global shortcuts saved"), true)
                                }
                            }
                        }
                        ActionButton {
                            text: qsTr("Reset fields")
                            onClicked: {
                                instantHotkeyInput.text = app.instantSaveHotkey
                                selectiveHotkeyInput.text = app.selectiveSaveHotkey; markerKey.text = app.markerHotkey
                            }
                        }
                    }
                }
            }


        }
    }

    // Save feedback. Every save attempt reports through Application, so the
    // same toast confirms hotkey, button and dialog saves.
    Rectangle {
        id: toast
        property string message
        property bool success: true
        x: app.notificationPosition.indexOf("Left") >= 0 ? 20 : parent.width - width - 20
        y: app.notificationPosition.indexOf("top") >= 0 ? 20 : parent.height - height - 20
        width: Math.min(460, Math.max(260, toastText.implicitWidth + 32))
        height: toastText.implicitHeight + 24
        radius: 6
        color: window.t.elevatedSurface
        border.width: 1
        border.color: toast.success ? window.t.successColor : window.t.errorColor
        opacity: 0
        visible: opacity > 0
        z: 100

        Behavior on opacity { NumberAnimation { duration: 150 } }

        function show(text, ok) {
            if (!app.notificationsVisualEnabled)
                return
            toast.message = text
            toast.success = ok
            toast.opacity = 1
            toastTimer.restart()
        }

        Text {
            id: toastText
            anchors.centerIn: parent
            width: parent.width - 24
            text: toast.message
            color: window.t.textPrimary
            font.pixelSize: 13
            wrapMode: Text.Wrap
        }

        Timer {
            id: toastTimer
            interval: Math.max(500, app.notificationDurationMs)
            onTriggered: toast.opacity = 0
        }
    }

    Window {
        id: saveNotification
        objectName: "saveNotification"
        property bool audioNotice: false
        transientParent: null
        flags: Qt.Tool | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.WindowDoesNotAcceptFocus | Qt.WindowTransparentForInput
        color: "transparent"
        width: 360
        height: noticeText.implicitHeight + 32
        x: screen.virtualX + (app.notificationPosition.indexOf("Left") >= 0 ? 20 : screen.width - width - 20)
        y: screen.virtualY + (app.notificationPosition.indexOf("top") >= 0 ? 20 : screen.height - height - 20)
        property string message: ""
        property bool success: true

        function showResult(text, ok, audio = false) {
            if (!app.notificationsVisualEnabled && ok) return
            audioNotice = audio
            message = text
            success = ok
            const targetScreen = app.recordingScreen()
            if (targetScreen) screen = targetScreen
            visible = true
            app.excludeWindowFromCapture(saveNotification)
            noticeTimer.restart()
        }
        Rectangle {
            anchors.fill: parent
            radius: 6
            color: window.t.elevatedSurface
            border.width: 1
            border.color: saveNotification.success ? window.t.successColor : window.t.errorColor
            Text {
                id: noticeText
                anchors.centerIn: parent
                width: parent.width - 32
                text: saveNotification.message
                color: window.t.textPrimary
                font.pixelSize: 13
                wrapMode: Text.Wrap
            }
        }
        Timer {
            id: noticeTimer
            interval: Math.max(500, app.notificationDurationMs)
            onTriggered: saveNotification.visible = false
        }
    }

    Connections {
        target: recordingStatus
        function onWarningChanged() {
            if (recordingStatus.warning && app.notificationsVisualEnabled)
                saveNotification.showResult(recordingStatus.warning, false, true)
            else if (saveNotification.audioNotice)
                saveNotification.visible = false
        }
    }

    Connections {
        target: app

        function onMarkerNotice(ok) {
            saveNotification.showResult(ok ? qsTr("Moment marked in memory. Save a replay to keep it.") : qsTr("No frames to mark yet."), ok)
        }
        function onReplaySaveFinished(success, message, path) {
            if (success && galleryLoader.active) app.library.refresh()
            saveNotification.showResult(message, success)
            app.playNotificationSound(success)
        }

        function onSelectiveSaveRequested() {
            if (!window.visible) {
                window.showNormal()
                window.raise()
                window.requestActivate()
            }
            durationDialog.open()
        }
        function onReplayPresetsChanged() {
            if (durationDialog.mode !== "preset"
                    || app.replayPresets.indexOf(durationDialog.presetSeconds) >= 0) return
            if (app.replayPresets.length) durationDialog.presetSeconds = app.replayPresets[0]
            else durationDialog.mode = app.customDurationEnabled ? "custom" : "entire"
        }
        function onSelectiveSaveClosed() {
            if (durationDialog.opened)
                durationDialog.close()
        }
    }
}
