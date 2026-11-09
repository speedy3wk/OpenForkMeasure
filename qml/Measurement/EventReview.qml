pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../Design" as Design

Item {
    id: review
    objectName: "eventReview"
    property var session: null
    property var remoteHost: null
    property var workspaceBackend: null
    property var worker: null
    property var player: null
    property string pointId: ""
    property bool active: false
    property string contextKey: ""
    property string selectionSessionId: ""
    property bool audioEnabled: false
    property bool clipsLoaded: false
    property var clips: []
    property int clipOffset: 0
    property int clipTotal: 0
    property string inspectionId: ""
    property string inspectionKind: ""
    property string inspectionClipId: ""
    property string inspectionContext: ""
    property bool pendingVerification: false
    property string selectedClipId: ""
    property var verifiedClip: null
    property var selectedClips: []
    property var annotations: []
    property int annotationOffset: 0
    property bool moreAnnotations: false
    property string contextError: ""
    property string clipError: ""
    property string annotationError: ""
    property string noteMessage: ""
    property var outputDevices: []
    readonly property int pageSize: 50
    readonly property string error: [contextError, clipError, annotationError]
        .filter(function(message) { return message.length > 0; }).join("\n")
    readonly property var point: session ? (session.points || []).find(function(p) {
        return p.id === review.pointId;
    }) || (session.points || [])[0] || null : null
    readonly property var selectedClip: clips.find(function(clip) { return clip.id === review.selectedClipId; }) || null
    readonly property bool localRecording: !!session && !remoteHost &&
        (session.state === "recording-requested" || session.state === "recorded")
    readonly property bool playerBusy: !!player && ["preparing", "playing", "stopping"].includes(player.state)
    readonly property var outputChannels: {
        if (outputChoice.currentIndex < 0 || outputChoice.currentIndex >= outputDevices.length)
            return [];
        const channels = outputDevices[outputChoice.currentIndex].channels;
        const result = [];
        for (let i = 0; i < channels.length; ++i)
            result.push(channels[i]);
        return result;
    }
    readonly property string markerCoverage: !localRecording ? "" : error ?
        qsTr("Event or note markers may be incomplete: %1").arg(error) :
        qsTr("Markers show the loaded event and note pages only. Open Events to browse all pages.")
    readonly property var markers: {
        const result = [];
        for (const clip of clips) {
            const seconds = positionSeconds(clip.triggerSample, clip.sampleRate);
            if (seconds !== null)
                result.push({id: clip.id, kind: "clip", seconds: seconds});
        }
        for (const note of annotations) {
            const seconds = positionSeconds(note.sampleFrame, note.sampleRate);
            if (point && note.pointId === point.id && seconds !== null)
                result.push({id: note.id, kind: "annotation", seconds: seconds});
        }
        return result;
    }

    signal pointChosen(string pointId)
    signal reportRequested(var clips)

    function positionSeconds(frameText, rate) {
        const frame = Number(frameText);
        const sampleRate = Number(rate);
        return typeof frameText === "string" && Number.isSafeInteger(frame) && frame >= 0 &&
            Number.isFinite(sampleRate) && sampleRate > 0 ? frame / sampleRate : null;
    }
    function positionText(frame, rate) {
        const seconds = positionSeconds(frame, rate);
        if (seconds === null)
            return qsTr("Sample frame %1").arg(frame);
        const whole = Math.floor(seconds);
        return qsTr("%1:%2 · sample frame %3")
            .arg(Math.floor(whole / 60)).arg(String(whole % 60).padStart(2, "0")).arg(frame);
    }
    function currentContextKey() {
        return (session ? session.id : "") + "|" + (session ? session.state : "") + "|" +
            (point ? point.id : "") + "|" + (!!remoteHost);
    }
    function syncContext() {
        const id = session ? session.id : "";
        if (id !== selectionSessionId) {
            selectionSessionId = id;
            selectedClips = [];
        }
        const key = currentContextKey();
        if (key === contextKey) {
            if (active && localRecording && audioEnabled && !clipsLoaded && !inspectionId)
                loadClips(clipOffset);
            return;
        }
        contextKey = key;
        inspectionId = "";
        pendingVerification = false;
        selectedClipId = "";
        verifiedClip = null;
        clips = [];
        clipsLoaded = false;
        clipOffset = 0;
        clipTotal = 0;
        annotations = [];
        annotationOffset = 0;
        moreAnnotations = false;
        contextError = "";
        clipError = "";
        annotationError = "";
        noteMessage = "";
        audioEnabled = false;
        noteFrame.text = "";
        noteAuthor.text = session ? session.operatorName || "" : "";
        noteCategory.text = "";
        noteText.text = "";
        resetOutputs();
        if (!localRecording || !point || !workspaceBackend)
            return;
        const request = workspaceBackend.recordingRequest(id);
        if (!request.sessionId) {
            contextError = workspaceBackend.lastError || qsTr("The recording request is unavailable.");
            return;
        }
        audioEnabled = !!request.eventAudio && request.eventAudio.enabled === true;
        loadAnnotations(0);
        if (active && audioEnabled)
            loadClips(0);
    }
    function loadClips(offset) {
        if (!localRecording || !point || !audioEnabled || inspectionId)
            return;
        clipError = "";
        inspectionKind = "list";
        inspectionContext = currentContextKey();
        inspectionId = workspaceBackend.inspectEventAudioAsync(session.id, point.id, "", offset, pageSize);
        if (!inspectionId)
            clipError = workspaceBackend.lastError || qsTr("Event inspection could not be started.");
    }
    function loadAnnotations(offset) {
        if (!localRecording || !workspaceBackend)
            return;
        const result = workspaceBackend.operatorAnnotations(session.id, offset, pageSize);
        if (result.error) {
            annotationError = result.error;
            annotations = [];
            moreAnnotations = false;
            return;
        }
        annotationError = "";
        annotationOffset = offset;
        annotations = result.annotations || [];
        moreAnnotations = result.hasMore === true;
    }
    function selectClip(id) {
        selectedClipId = id;
        verifiedClip = null;
        noteMessage = "";
        resetOutputs();
        if (!selectedClip)
            return;
        noteFrame.text = selectedClip.triggerSample;
        Qt.callLater(function() {
            if (selectedDetails.visible) {
                const y = selectedDetails.mapToItem(scroll.contentItem, 0, 0).y;
                scroll.contentItem.contentY = Math.max(0, Math.min(y,
                    scroll.contentItem.contentHeight - scroll.availableHeight));
            }
        });
        if (selectedClip.audioCreated && ["complete", "partial"].includes(selectedClip.state)) {
            if (inspectionId)
                pendingVerification = true;
            else
                inspectSelected();
        }
    }
    function inspectSelected() {
        if (!selectedClip || !localRecording || inspectionId)
            return;
        clipError = "";
        pendingVerification = false;
        inspectionKind = "clip";
        inspectionClipId = selectedClip.id;
        inspectionContext = currentContextKey();
        inspectionId = workspaceBackend.inspectEventAudioAsync(session.id, point.id, selectedClip.id, 0, pageSize);
        if (!inspectionId)
            clipError = workspaceBackend.lastError || qsTr("The selected clip could not be verified.");
    }
    function isSelected(pointId, clipId) {
        return selectedClips.some(function(item) { return item.pointId === pointId && item.clipId === clipId; });
    }
    function setSelected(pointId, clipId, selected) {
        const next = selectedClips.filter(function(item) { return item.pointId !== pointId || item.clipId !== clipId; });
        if (selected && next.length >= 4096) {
            clipError = qsTr("At most 4096 clips can be selected for one export.");
            return;
        }
        if (selected)
            next.push({pointId: pointId, clipId: clipId});
        selectedClips = next;
    }
    function resetOutputs() {
        outputDevices = player ? player.outputDevices() : [];
        outputChoice.currentIndex = -1;
        firstChannel.currentIndex = -1;
        secondChannel.currentIndex = 0;
        headphones.checked = false;
    }
    function currentFrame() {
        if (!localRecording || !point)
            return "";
        if (session.state === "recorded") {
            const evidence = session.recordingEvidence || {};
            const recorded = (evidence.points || []).find(function(p) { return p.id === point.id; });
            if (!recorded)
                return "";
            const count = Number(recorded.sampleCount), missing = Number(recorded.missingSamples);
            return Number.isSafeInteger(count) && count >= 0 && Number.isSafeInteger(missing) && missing >= 0 &&
                Number.isSafeInteger(count + missing) ? String(count + missing) : "";
        }
        const recording = worker ? worker.recordingFor(session.id) : null;
        const updated = recording && recording.lastUpdateUtc ? Date.parse(recording.lastUpdateUtc) : NaN;
        if (!recording || recording.fresh !== true || !Number.isFinite(updated) ||
            Date.now() - updated >= 5000)
            return "";
        const current = (recording.points || []).find(function(p) { return p.id === point.id; });
        return current ? current.committedFrames || "" : "";
    }
    function saveNote() {
        noteMessage = "";
        if (workspaceBackend.recordOperatorAnnotation(session.id, point.id, noteFrame.text.trim(),
                noteAuthor.text, noteCategory.text, noteText.text)) {
            noteMessage = qsTr("Operator note saved.");
            noteCategory.text = "";
            noteText.text = "";
        } else {
            noteMessage = workspaceBackend.lastError || qsTr("The operator note could not be saved.");
        }
    }
    function pointName(id) {
        const match = session ? (session.points || []).find(function(p) { return p.id === id; }) : null;
        return match ? match.snapshot.name : id;
    }
    function triggerText(clip) {
        return (clip.triggerReferences || []).map(function(ref) {
            const metric = workspaceBackend && workspaceBackend.metricCatalog ?
                workspaceBackend.metricCatalog.find(function(entry) { return entry.id === ref.metric; }) : null;
            return qsTr("%1 · observed %2 · limit %3 %4%5%6")
                .arg(metric ? metric.label : ref.metric).arg(ref.correctedDb).arg(ref.limitDb)
                .arg(metric ? metric.unit : "dB")
                .arg(ref.decisionWithinAudio ? "" : qsTr(" · decision outside this clip"))
                .arg(ref.clockUncertain ? qsTr(" · timing uncertain") : "");
        }).join("\n");
    }

    onSessionChanged: Qt.callLater(syncContext)
    onPointIdChanged: Qt.callLater(syncContext)
    onRemoteHostChanged: Qt.callLater(syncContext)
    onActiveChanged: if (active) Qt.callLater(syncContext)
    onPlayerChanged: Qt.callLater(resetOutputs)
    Component.onCompleted: Qt.callLater(syncContext)
    Connections {
        target: review.workspaceBackend
        ignoreUnknownSignals: true
        function onEventAudioInspectionFinished(id, result) {
            if (id !== review.inspectionId || review.inspectionContext !== review.currentContextKey())
                return;
            const kind = review.inspectionKind;
            const clipId = review.inspectionClipId;
            review.inspectionId = "";
            if (result.error) {
                if (kind === "list") {
                    review.clips = [];
                    review.clipsLoaded = false;
                    review.clipTotal = 0;
                    review.verifiedClip = null;
                }
                if (kind === "list" || clipId === review.selectedClipId) {
                    review.clipError = result.error;
                    review.pendingVerification = false;
                } else if (review.pendingVerification) {
                    review.inspectSelected();
                }
                return;
            }
            if (kind === "list") {
                review.clips = result.clips || [];
                review.clipOffset = result.offset;
                review.clipTotal = result.total;
                review.clipsLoaded = true;
                if (!review.selectedClip)
                    review.verifiedClip = null;
                else if (review.verifiedClip &&
                         review.verifiedClip.metadataSha256 !== review.selectedClip.metadataSha256)
                    review.verifiedClip = null;
            } else if (clipId === review.selectedClipId) {
                review.verifiedClip = result.clip || null;
                if (!review.verifiedClip || review.verifiedClip.integrity !== "verified" ||
                        !review.selectedClip ||
                        review.verifiedClip.metadataSha256 !== review.selectedClip.metadataSha256) {
                    review.verifiedClip = null;
                    review.clipError = qsTr("The clip could not be verified or changed. Refresh and retry.");
                }
            }
            if (review.pendingVerification)
                review.inspectSelected();
        }
        function onOperatorAnnotationsChanged(sessionId) {
            if (review.session && sessionId === review.session.id)
                review.loadAnnotations(review.annotationOffset);
        }
    }
    Connections {
        target: review.player
        ignoreUnknownSignals: true
        function onOutputDevicesChanged() { review.resetOutputs(); }
    }
    Timer {
        interval: 10000
        repeat: true
        running: review.active && review.localRecording && review.audioEnabled &&
                 review.session.state === "recording-requested"
        onTriggered: if (!review.inspectionId && review.clipOffset === 0) review.loadClips(0)
    }

    ScrollView {
        id: scroll
        anchors.fill: parent
        clip: true
        contentWidth: availableWidth
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
        ColumnLayout {
            width: scroll.availableWidth
            spacing: 12
            Design.Label {
                Layout.fillWidth: true
                font.pixelSize: 20
                font.bold: true
                text: qsTr("Events & operator notes")
            }
            Design.Label {
                objectName: "eventReviewBoundary"
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                color: Design.Theme.secondary
                text: review.remoteHost ? qsTr("Event audio and notes are reviewed locally on the measurement host.") :
                    qsTr("Event clips are context around a threshold decision. They do not establish its cause.")
            }
            Design.Label {
                Layout.fillWidth: true
                visible: !review.session
                text: qsTr("Select a measurement to review events.")
                wrapMode: Text.WordWrap
            }
            Design.ComboBox {
                objectName: "eventPointSelector"
                Layout.fillWidth: true
                visible: !!review.session && (review.session.points || []).length > 1
                model: review.session ? (review.session.points || []).map(function(p) {
                    return {id: p.id, name: p.snapshot.name};
                }) : []
                textRole: "name"
                currentIndex: model.findIndex(function(p) { return review.point && p.id === review.point.id; })
                Accessible.name: qsTr("Event measurement point")
                onActivated: function(index) { review.pointChosen(model[index].id); }
            }
            Design.Label {
                Layout.fillWidth: true
                visible: !!review.point
                text: review.point ? review.point.snapshot.name : ""
                font.bold: true
            }
            Design.Label {
                objectName: "eventReviewError"
                Layout.fillWidth: true
                visible: review.error.length > 0
                text: review.error
                color: Design.Theme.danger
                wrapMode: Text.WordWrap
                Accessible.role: Accessible.AlertMessage
            }
            Design.Label {
                Layout.fillWidth: true
                visible: !review.remoteHost && !!review.session && !review.localRecording
                text: qsTr("Events and notes are available after a recording has been requested.")
                wrapMode: Text.WordWrap
            }
            Design.Label {
                objectName: "eventAudioStatus"
                Layout.fillWidth: true
                visible: review.localRecording
                text: review.contextError ? qsTr("Event-audio status is unavailable.") :
                    !review.audioEnabled ? qsTr("Event audio was not enabled for this recording.") :
                    review.inspectionId ? qsTr("Inspecting event evidence…") :
                    review.clipsLoaded ? qsTr("%1 event clips · page %2").arg(review.clipTotal)
                        .arg(Math.floor(review.clipOffset / review.pageSize) + 1) : qsTr("Event evidence not yet inspected.")
                wrapMode: Text.WordWrap
                color: Design.Theme.secondary
            }
            RowLayout {
                Layout.fillWidth: true
                visible: review.localRecording && review.audioEnabled
                Design.Button {
                    objectName: "refreshEventClips"
                    text: qsTr("Refresh events")
                    enabled: !review.inspectionId
                    onClicked: review.loadClips(review.clipOffset)
                }
                Design.Button {
                    text: qsTr("Previous")
                    enabled: !review.inspectionId && review.clipOffset > 0
                    onClicked: review.loadClips(Math.max(0, review.clipOffset - review.pageSize))
                }
                Design.Button {
                    text: qsTr("Next")
                    enabled: !review.inspectionId && review.clipOffset + review.clips.length < review.clipTotal
                    onClicked: review.loadClips(review.clipOffset + review.pageSize)
                }
            }
            Repeater {
                model: review.clips
                delegate: Design.Frame {
                    id: eventCard
                    required property var modelData
                    objectName: "eventClip_" + modelData.id
                    Layout.fillWidth: true
                    padding: 12
                    ColumnLayout {
                        width: parent.width
                        Design.Label {
                            Layout.fillWidth: true
                            font.bold: true
                            wrapMode: Text.WordWrap
                            text: review.positionText(eventCard.modelData.triggerSample, eventCard.modelData.sampleRate)
                        }
                        Design.Label {
                            objectName: "eventClipIntegrity_" + eventCard.modelData.id
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            color: Design.Theme.secondary
                            text: qsTr("Clip: %1 · audio integrity: %2%3")
                                .arg(eventCard.modelData.state)
                                .arg(review.verifiedClip && review.verifiedClip.id === eventCard.modelData.id ?
                                     review.verifiedClip.integrity : eventCard.modelData.integrity)
                                .arg(eventCard.modelData.linkProblem ? " · " + eventCard.modelData.linkProblem : "")
                        }
                        Design.Label {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            text: review.triggerText(eventCard.modelData)
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Design.Button {
                                objectName: "inspectEvent_" + eventCard.modelData.id
                                text: qsTr("Inspect")
                                Accessible.name: qsTr("Inspect event at %1")
                                    .arg(review.positionText(eventCard.modelData.triggerSample, eventCard.modelData.sampleRate))
                                enabled: !review.inspectionId
                                onClicked: review.selectClip(eventCard.modelData.id)
                            }
                            Design.CheckBox {
                                objectName: "exportEvent_" + eventCard.modelData.id
                                Layout.fillWidth: true
                                visible: !!review.session && review.session.state === "recorded"
                                enabled: eventCard.modelData.audioCreated &&
                                    ["complete", "partial"].includes(eventCard.modelData.state) &&
                                    (review.isSelected(review.point.id, eventCard.modelData.id) ||
                                     review.selectedClips.length < 4096)
                                checked: !!review.point && review.isSelected(review.point.id, eventCard.modelData.id)
                                text: qsTr("Select for export")
                                Accessible.name: qsTr("Select event at %1 for export")
                                    .arg(review.positionText(eventCard.modelData.triggerSample, eventCard.modelData.sampleRate))
                                onClicked: review.setSelected(review.point.id, eventCard.modelData.id, checked)
                            }
                        }
                    }
                }
            }
            Design.Button {
                objectName: "exportSelectedEventAudio"
                visible: review.localRecording && review.session.state === "recorded" && review.selectedClips.length > 0
                text: qsTr("Export report with %1 selected clips…").arg(review.selectedClips.length)
                onClicked: review.reportRequested(review.selectedClips)
            }
            ColumnLayout {
                id: selectedDetails
                Layout.fillWidth: true
                visible: !!review.selectedClip
                spacing: 8
                Design.Label { text: qsTr("Selected event"); font.bold: true; font.pixelSize: 17 }
                Design.Label {
                    objectName: "selectedEventDetails"
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: review.selectedClip ?
                        qsTr("%1\nPre-roll: %2 s · clipped: %3 · invalid: %4%5")
                            .arg(review.positionText(review.selectedClip.triggerSample, review.selectedClip.sampleRate))
                            .arg((Number(review.selectedClip.actualPreRollFrames) / Number(review.selectedClip.sampleRate)).toFixed(1))
                            .arg(review.selectedClip.clippedSamples).arg(review.selectedClip.invalidSamples)
                            .arg(review.selectedClip.clockUncertain ? qsTr(" · timing uncertain") : "") : ""
                }
                Design.Label {
                    objectName: "eventAudioIntegrity"
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: review.verifiedClip ? qsTr("Audio verified for review") :
                        review.inspectionId ? qsTr("Verifying audio…") :
                        qsTr("Audio is not verified or is still being written.")
                    color: Design.Theme.secondary
                }
                Design.Button {
                    text: qsTr("Retry audio verification")
                    visible: !review.verifiedClip && !!review.selectedClip &&
                             review.selectedClip.audioCreated && ["complete", "partial"].includes(review.selectedClip.state)
                    enabled: !review.inspectionId
                    onClicked: review.inspectSelected()
                }
                Design.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: qsTr("For playback, explicitly select a headphone output and channels. Output names do not prove physical isolation.")
                    color: Design.Theme.secondary
                }
                Design.ComboBox {
                    id: outputChoice
                    objectName: "eventAudioOutput"
                    Layout.fillWidth: true
                    model: review.outputDevices
                    textRole: "name"
                    currentIndex: -1
                    displayText: currentIndex < 0 ? qsTr("Choose headphone output") : currentText
                    Accessible.name: qsTr("Headphone output")
                    onActivated: {
                        firstChannel.currentIndex = -1;
                        secondChannel.currentIndex = 0;
                        headphones.checked = false;
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    Design.ComboBox {
                        id: firstChannel
                        objectName: "eventAudioFirstChannel"
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        model: review.outputChannels
                        currentIndex: -1
                        displayText: currentIndex < 0 ? qsTr("Choose channel") : currentText
                        Accessible.name: qsTr("First headphone channel")
                        onActivated: headphones.checked = false
                    }
                    Design.ComboBox {
                        id: secondChannel
                        objectName: "eventAudioSecondChannel"
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        model: [qsTr("No second channel")].concat(review.outputChannels)
                        Accessible.name: qsTr("Second headphone channel")
                        onActivated: headphones.checked = false
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    Design.Label { text: qsTr("Playback level (dB)"); Layout.fillWidth: true }
                    SpinBox {
                        id: volume
                        objectName: "eventAudioVolume"
                        from: -60
                        to: 0
                        value: -24
                        editable: true
                        Accessible.name: qsTr("Playback level in dB")
                    }
                }
                Design.CheckBox {
                    id: headphones
                    objectName: "confirmEventHeadphones"
                    Layout.fillWidth: true
                    text: qsTr("I have verified that the selected output and channels feed headphones, not a PA.")
                    contentItem: Design.Label {
                        text: headphones.text
                        wrapMode: Text.WordWrap
                        leftPadding: headphones.indicator.width + headphones.spacing
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    Design.Button {
                        objectName: "playEventAudio"
                        text: qsTr("Play verified clip")
                        enabled: !!review.player && !review.playerBusy && !!review.verifiedClip &&
                            outputChoice.currentIndex >= 0 && firstChannel.currentIndex >= 0 &&
                            (secondChannel.currentIndex === 0 || secondChannel.currentIndex - 1 !== firstChannel.currentIndex) &&
                            headphones.checked
                        onClicked: {
                            const channels = [firstChannel.currentIndex];
                            if (secondChannel.currentIndex > 0)
                                channels.push(secondChannel.currentIndex - 1);
                            review.player.play(review.session.id, review.point.id, review.selectedClip.id,
                                review.outputDevices[outputChoice.currentIndex].id, channels, volume.value, true);
                        }
                    }
                    Design.Button {
                        objectName: "stopEventAudio"
                        text: qsTr("Stop audio")
                        enabled: review.playerBusy
                        onClicked: review.player.stop()
                    }
                }
                Design.Label {
                    objectName: "eventPlaybackStatus"
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    visible: !!review.player && (review.playerBusy || review.player.lastError.length > 0)
                    text: review.player ? review.player.lastError || qsTr("Playback: %1").arg(review.player.state) : ""
                    color: review.player && review.player.lastError ? Design.Theme.danger : Design.Theme.secondary
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                visible: review.localRecording && !!review.point
                spacing: 8
                Design.Label { text: qsTr("Add operator note"); font.bold: true; font.pixelSize: 17 }
                Design.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: qsTr("This is an operator assessment, separate from measured evidence.")
                    color: Design.Theme.secondary
                }
                Design.TextField {
                    id: noteFrame
                    objectName: "eventNoteFrame"
                    Layout.fillWidth: true
                    placeholderText: qsTr("Source sample frame")
                    Accessible.name: placeholderText
                    inputMethodHints: Qt.ImhDigitsOnly
                }
                Design.Button {
                    text: qsTr("Use latest committed position")
                    onClicked: {
                        const frame = review.currentFrame();
                        if (frame)
                            noteFrame.text = frame;
                        else
                            review.noteMessage = qsTr("The current committed position is unavailable or unconfirmed.");
                    }
                }
                Design.TextField {
                    id: noteAuthor
                    objectName: "eventNoteAuthor"
                    Layout.fillWidth: true
                    maximumLength: 200
                    placeholderText: qsTr("Operator")
                    Accessible.name: placeholderText
                }
                Design.TextField {
                    id: noteCategory
                    objectName: "eventNoteCategory"
                    Layout.fillWidth: true
                    maximumLength: 100
                    placeholderText: qsTr("Category (optional)")
                    Accessible.name: placeholderText
                }
                TextArea {
                    id: noteText
                    objectName: "eventNoteText"
                    Layout.fillWidth: true
                    Layout.preferredHeight: 90
                    wrapMode: TextEdit.Wrap
                    placeholderText: qsTr("Operator note (optional)")
                    Accessible.name: placeholderText
                }
                Design.Label {
                    objectName: "eventNoteMessage"
                    Layout.fillWidth: true
                    visible: review.noteMessage.length > 0
                    text: review.noteMessage
                    wrapMode: Text.WordWrap
                }
                Design.Button {
                    objectName: "saveEventNote"
                    text: qsTr("Save operator note")
                    enabled: noteAuthor.text.trim().length > 0 && /^(0|[1-9]\d*)$/.test(noteFrame.text.trim()) &&
                        (noteCategory.text.trim().length > 0 || noteText.text.trim().length > 0) &&
                        noteText.text.trim().length <= 4096
                    onClicked: review.saveNote()
                }
            }
            Design.Label {
                visible: review.localRecording
                text: qsTr("Operator notes")
                font.bold: true
                font.pixelSize: 17
            }
            Repeater {
                model: review.annotations
                delegate: Design.Frame {
                    id: note
                    required property var modelData
                    Layout.fillWidth: true
                    padding: 12
                    ColumnLayout {
                        width: parent.width
                        Design.Label {
                            Layout.fillWidth: true
                            font.bold: true
                            wrapMode: Text.WordWrap
                            text: qsTr("Operator assessment · %1 · %2")
                                .arg(review.pointName(note.modelData.pointId))
                                .arg(review.positionText(note.modelData.sampleFrame, note.modelData.sampleRate))
                        }
                        Design.Label {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            text: [note.modelData.author, note.modelData.category, note.modelData.text]
                                .filter(function(value) { return !!value; }).join(" · ")
                        }
                    }
                }
            }
            RowLayout {
                visible: review.localRecording && (review.annotationOffset > 0 || review.moreAnnotations)
                Design.Button {
                    text: qsTr("Previous notes")
                    enabled: review.annotationOffset > 0
                    onClicked: review.loadAnnotations(Math.max(0, review.annotationOffset - review.pageSize))
                }
                Design.Button {
                    text: qsTr("More notes")
                    enabled: review.moreAnnotations
                    onClicked: review.loadAnnotations(review.annotationOffset + review.pageSize)
                }
            }
        }
    }
}
