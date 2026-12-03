pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenForkMeasure
import OpenForkMeasure as Core
import OpenForkMeasure.Design as Design

Item {
    id: review

    property var measurement: null
    // The backend interface: Host in the app, a double in tests.
    property var backend: null
    readonly property var workspaceBackend: backend
    readonly property bool remote: !!backend && backend.remote === true
    property var player: null
    property string measurementPointId: ""
    property bool active: false
    property string contextKey: ""
    property string selectionMeasurementId: ""
    property bool audioEnabled: false
    property bool clipsLoaded: false
    property var clips: []
    property int clipOffset: 0
    property int clipTotal: 0
    property string inspectionId: ""
    property string inspectionKind: ""
    property string inspectionClipId: ""
    property string inspectionContext: ""
    property string recordingRequestId: ""
    property string clippingRequestId: ""
    property string clippingContext: ""
    property bool clippingPendingRetry: false
    property string annotationRequestId: ""
    property string noteRequestId: ""
    property bool pendingVerification: false
    property string selectedClipId: ""
    property var verifiedClip: null
    property var selectedClips: []
    property var annotations: []
    property var clippingEvents: []
    property int noteSampleRate: 0
    property int annotationOffset: 0
    property bool moreAnnotations: false
    property string contextError: ""
    property string clipError: ""
    property string annotationError: ""
    property string noteMessage: ""
    property var outputDevices: []
    readonly property int pageSize: 50
    readonly property string error: [contextError, clipError, annotationError].filter(function (message) {
        return message.length > 0;
    }).join("\n")
    readonly property var point: measurement ? (measurement.points || []).find(function (p) {
        return p.id === review.measurementPointId;
    }) || (measurement.points || [])[0] || null : null
    readonly property var selectedClip: clips.find(function (clip) {
        return clip.id === review.selectedClipId;
    }) || null
    readonly property bool hasMeasurement: measurement !== null
    readonly property bool hasSelectedClip: selectedClip !== null
    readonly property bool hasPoint: point !== null
    readonly property bool localRecording: !!measurement && !remote && (StateHelpers.measurement(measurement.state) === Core.MeasurementState.RecordingRequested || StateHelpers.measurement(measurement.state) === Core.MeasurementState.Recorded)
    // A running recording needs the worker's confirmation; otherwise the position lookups behind the
    // polls fail and put an error on the page every few seconds. Recorded measurements read their
    // frozen evidence, and backends without a recording list always poll.
    readonly property bool recordingConfirmed: {
        if (!backend || !measurement || StateHelpers.measurement(measurement.state) !== Core.MeasurementState.RecordingRequested)
            return true;
        const recordings = backend.recordings;
        const entry = typeof recordings.forMeasurement === "function" ? recordings.forMeasurement(measurement.id) : recordings[measurement.id];
        const recording = entry || ({
                valid: false
            });
        return recording.valid !== false && recording.fresh === true && StateHelpers.recordingConfirmed(recording.state);
    }
    readonly property bool playerBusy: !!player && (player.state === Core.EventAudioPlayerState.Preparing || player.state === Core.EventAudioPlayerState.Playing || player.state === Core.EventAudioPlayerState.Stopping)
    readonly property var outputChannels: {
        if (outputChoice.currentIndex < 0 || outputChoice.currentIndex >= outputDevices.length)
            return [];
        const channels = outputDevices[outputChoice.currentIndex].channels;
        const result = [];
        for (let i = 0; i < channels.length; ++i)
            result.push(channels[i]);
        return result;
    }
    readonly property string markerCoverage: !localRecording ? "" : error ? qsTr("Event or note markers may be incomplete: %1").arg(error) : qsTr("Markers show the loaded event and note pages only. Open Events to browse all pages.")
    readonly property var markers: {
        const result = [];
        for (const clip of clips) {
            const seconds = positionSeconds(clip.triggerSample, clip.sampleRate);
            if (seconds !== null)
                result.push({
                    id: clip.id,
                    kind: "clip",
                    seconds: seconds
                });
        }
        for (const clipping of clippingEvents)
            result.push({
                id: "clipping-" + clipping.startFrame,
                kind: "clipping",
                seconds: clipping.startSeconds
            });
        for (const note of annotations) {
            const seconds = positionSeconds(note.sampleFrame, note.sampleRate);
            if (point && note.measurementPointId === point.id && seconds !== null)
                result.push({
                    id: note.id,
                    kind: "annotation",
                    seconds: seconds
                });
        }
        return result;
    }

    signal eventAudioExportRequested(var clips)

    function positionSeconds(frameText, rate) {
        const frame = Number(frameText);
        const sampleRate = Number(rate);
        return typeof frameText === "string" && Number.isSafeInteger(frame) && frame >= 0 && Number.isFinite(sampleRate) && sampleRate > 0 ? frame / sampleRate : null;
    }

    function positionText(frame, rate) {
        const seconds = positionSeconds(frame, rate);
        return seconds === null ? qsTr("Unknown position") : clockText(seconds);
    }

    function clockText(seconds) {
        const whole = Math.floor(seconds);
        const minutes = String(Math.floor(whole / 60) % 60);
        const clock = (whole >= 3600 ? Math.floor(whole / 3600) + ":" + minutes.padStart(2, "0") : minutes) + ":" + String(whole % 60).padStart(2, "0");
        return clock;
    }

    function clipStateText(state) {
        switch (state) {
        case "complete":
            return qsTr("Complete clip");
        case "partial":
            return qsTr("Partial clip");
        case "writing":
            return qsTr("Still recording");
        case "failed":
            return qsTr("Clip failed");
        default:
            return state || "";
        }
    }

    function integrityText(integrity) {
        switch (integrity) {
        case "verified":
            return qsTr("Audio verified");
        case "unverified":
            return qsTr("Audio not verified yet");
        case "missing":
            return qsTr("Audio missing");
        case "writing":
        case "complete":
        case "partial":
        case "failed":
            return "";
        default:
            return integrity || "";
        }
    }

    function currentContextKey() {
        return (measurement ? measurement.id : "") + "|" + (measurement ? measurement.state : "") + "|" + (point ? point.id : "") + "|" + remote;
    }

    function syncContext() {
        const id = measurement ? measurement.id : "";
        if (id !== selectionMeasurementId) {
            selectionMeasurementId = id;
            selectedClips = [];
        }
        const key = currentContextKey();
        if (key === contextKey && !contextError) {
            if (active && localRecording && audioEnabled && recordingConfirmed && !clipsLoaded && !inspectionId)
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
        recordingRequestId = "";
        clippingEvents = [];
        clippingRequestId = "";
        clippingContext = "";
        clippingPendingRetry = false;
        noteSampleRate = 0;
        noteFrame.text = "";
        noteAuthor.text = measurement ? measurement.operatorName || "" : "";
        noteCategory.text = "";
        noteText.text = "";
        resetOutputs();
        if (!localRecording || !point || !workspaceBackend)
            return;
        recordingRequestId = workspaceBackend.call("recordingRequest", {
            measurementId: id
        });
    }

    function loadClips(offset) {
        if (!localRecording || !point || !audioEnabled || inspectionId)
            return;
        clipError = "";
        inspectionKind = "list";
        inspectionContext = currentContextKey();
        inspectionId = workspaceBackend.inspectEventAudioAsync(measurement.id, point.id, "", offset, pageSize);
        if (!inspectionId)
            clipError = workspaceBackend.lastError || qsTr("Event inspection could not be started.");
    }

    function loadClipping() {
        if (!localRecording || !point || !workspaceBackend || clippingRequestId)
            return;
        clippingContext = currentContextKey();
        clippingRequestId = workspaceBackend.clippingEventsAsync(measurement.id, point.id);
        clippingPendingRetry = !clippingRequestId;
    }

    // Parses m:ss or h:mm:ss into a source frame; empty means "now".
    function noteFrameText() {
        const text = noteFrame.text.trim();
        if (!text.length)
            return "";
        const match = /^(?:(\d+):([0-5]\d)|(\d+)):([0-5]\d)$/.exec(text);
        if (!match || noteSampleRate <= 0)
            return null;
        const seconds = match[3] !== undefined ? Number(match[3]) * 60 + Number(match[4]) : Number(match[1]) * 3600 + Number(match[2]) * 60 + Number(match[4]);
        return String(Math.round(seconds * noteSampleRate));
    }

    function loadAnnotations(offset) {
        if (!localRecording || !workspaceBackend || annotationRequestId)
            return;
        annotationOffset = offset;
        annotationRequestId = workspaceBackend.call("operatorAnnotations", {
            measurementId: measurement.id,
            offset: offset,
            limit: pageSize
        });
    }

    function selectClip(id) {
        selectedClipId = id;
        verifiedClip = null;
        noteMessage = "";
        if (!selectedClip)
            return;
        const triggerSeconds = positionSeconds(selectedClip.triggerSample, selectedClip.sampleRate);
        noteFrame.text = triggerSeconds === null ? "" : clockText(triggerSeconds);
        Qt.callLater(function () {
            if (selectedDetails.visible && !eventGrid.sideBySide) {
                scroll.contentItem.positionViewAtChild(selectedDetails, Flickable.Contain, Qt.point(0, 0));
            }
        });
        if (selectedClip.audioCreated && ["complete", "partial"].indexOf(selectedClip.state) >= 0) {
            if (inspectionId)
                pendingVerification = true;
            else
                inspectSelected();
        }
    }

    function toggleClip(id) {
        if (selectedClipId !== id) {
            selectClip(id);
            return;
        }
        selectedClipId = "";
        verifiedClip = null;
        pendingVerification = false;
        noteMessage = "";
    }

    function inspectSelected() {
        if (!selectedClip || !localRecording || inspectionId)
            return;
        clipError = "";
        pendingVerification = false;
        inspectionKind = "clip";
        inspectionClipId = selectedClip.id;
        inspectionContext = currentContextKey();
        inspectionId = workspaceBackend.inspectEventAudioAsync(measurement.id, point.id, selectedClip.id, 0, pageSize);
        if (!inspectionId)
            clipError = workspaceBackend.lastError || qsTr("The selected clip could not be verified.");
    }

    function isSelected(measurementPointId, clipId) {
        return selectedClips.some(function (item) {
            return item.measurementPointId === measurementPointId && item.clipId === clipId;
        });
    }

    function setSelected(measurementPointId, clipId, selected) {
        const next = selectedClips.filter(function (item) {
            return item.measurementPointId !== measurementPointId || item.clipId !== clipId;
        });
        if (selected && next.length >= 4096) {
            clipError = qsTr("At most 4096 clips can be selected for one export.");
            return;
        }
        if (selected)
            next.push({
                measurementPointId: measurementPointId,
                clipId: clipId
            });
        selectedClips = next;
    }

    function resetOutputs() {
        outputDevices = player ? player.outputDevices() : [];
        outputChoice.currentIndex = -1;
        firstChannel.currentIndex = -1;
        secondChannel.currentIndex = 0;
        headphones.checked = false;
    }

    function saveNote() {
        noteMessage = "";
        const frame = noteFrameText();
        if (frame === null) {
            noteMessage = qsTr("Enter the position as m:ss or h:mm:ss, or leave it empty for now.");
            return;
        }
        noteRequestId = workspaceBackend.call("recordOperatorAnnotation", {
            measurementId: measurement.id,
            measurementPointId: point.id,
            sampleFrame: frame,
            author: noteAuthor.text,
            category: noteCategory.text,
            text: noteText.text
        });
    }

    function triggerText(clip) {
        return (clip.triggerReferences || []).map(function (ref) {
            const metric = workspaceBackend && workspaceBackend.metricCatalog ? workspaceBackend.metricCatalog.find(function (entry) {
                return entry.id === ref.metric;
            }) : null;
            const observed = Number(ref.correctedDb);
            return qsTr("%1 %2 %4 · limit %3%5%6").arg(metric ? metric.label : qsTr("Level"), Number.isFinite(observed) ? Formatter.number(observed, 1) : "--", ref.limitDb, metric ? metric.unit : "dB", ref.decisionWithinAudio ? "" : qsTr(" · decision outside this clip"), ref.clockUncertain ? qsTr(" · timing uncertain") : "");
        }).join("\n");
    }

    objectName: "eventReview"

    onMeasurementChanged: Qt.callLater(syncContext)
    onMeasurementPointIdChanged: Qt.callLater(syncContext)
    onBackendChanged: Qt.callLater(syncContext)
    onActiveChanged: if (active)
        Qt.callLater(syncContext)
    onRecordingConfirmedChanged: if (recordingConfirmed && active && localRecording && audioEnabled && !clipsLoaded)
        Qt.callLater(loadClips, 0)
    onPlayerChanged: Qt.callLater(resetOutputs)
    // Defer initial synchronization until all referenced services and delegates exist.
    Component.onCompleted: Qt.callLater(syncContext)

    Connections {
        function onClippingEventsFinished(requestId: string, result: var): void {
            if (requestId === review.clippingRequestId) {
                review.clippingRequestId = "";
                if (review.clippingContext === review.currentContextKey() && !result.error)
                    review.clippingEvents = result.events || [];
            } else if (review.clippingPendingRetry) {
                review.clippingPendingRetry = false;
                review.loadClipping();
            }
        }

        function onCommandFinished(requestId: string, operation: string, state: string, error: string, result: var): void {
            const completed = StateHelpers.command(state) === Core.CommandState.Completed;
            if (requestId === review.recordingRequestId) {
                review.recordingRequestId = "";
                if (!completed || !(result || {}).measurementId) {
                    review.contextError = error || qsTr("The recording request is unavailable.");
                    return;
                }
                review.audioEnabled = !!result.eventAudio && result.eventAudio.enabled === true;
                const requested = (result.points || []).find(function (candidate): bool {
                    return candidate.id === review.point.id;
                });
                review.noteSampleRate = requested ? Number(requested.sampleRate) || 0 : 0;
                review.loadClipping();
                review.loadAnnotations(0);
                if (review.active && review.audioEnabled && review.recordingConfirmed)
                    review.loadClips(0);
            } else if (requestId === review.annotationRequestId) {
                review.annotationRequestId = "";
                if (!completed) {
                    review.annotationError = error || qsTr("Operator annotations are unavailable.");
                    review.annotations = [];
                    review.moreAnnotations = false;
                    return;
                }
                review.annotationError = "";
                review.annotations = (result || {}).annotations || [];
                review.moreAnnotations = (result || {}).hasMore === true;
            } else if (requestId === review.noteRequestId) {
                review.noteRequestId = "";
                if (!completed) {
                    review.noteMessage = error || qsTr("The operator note could not be saved.");
                    return;
                }
                review.noteMessage = qsTr("Operator note saved.");
                if (review.active && typeof noteFrame !== "undefined") {
                    noteFrame.text = "";
                    if (typeof noteCategory !== "undefined")
                        noteCategory.text = "";
                    if (typeof noteText !== "undefined")
                        noteText.text = "";
                }
            }
        }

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
                else if (review.verifiedClip && review.verifiedClip.metadataSha256 !== review.selectedClip.metadataSha256)
                    review.verifiedClip = null;
            } else if (clipId === review.selectedClipId) {
                review.verifiedClip = result.clip || null;
                if (!review.verifiedClip || review.verifiedClip.integrity !== "verified" || !review.selectedClip || review.verifiedClip.metadataSha256 !== review.selectedClip.metadataSha256) {
                    review.verifiedClip = null;
                    review.clipError = qsTr("The clip could not be verified or changed. Refresh and retry.");
                }
            }
            if (review.pendingVerification)
                review.inspectSelected();
        }

        function onRecordingsChanged(): void {
            if (review.contextError || !review.clipsLoaded || !review.recordingConfirmed)
                Qt.callLater(review.syncContext);
        }

        function onOperatorAnnotationsChanged(measurementId) {
            if (review.measurement && measurementId === review.measurement.id)
                review.loadAnnotations(review.annotationOffset);
        }

        target: review.workspaceBackend
        ignoreUnknownSignals: true
    }

    Connections {
        function onOutputDevicesChanged() {
            review.resetOutputs();
        }

        target: review.player
        ignoreUnknownSignals: true
    }

    Timer {
        interval: 10000
        repeat: true
        running: review.active && review.localRecording && review.audioEnabled && review.recordingConfirmed && StateHelpers.measurement(review.measurement.state) === Core.MeasurementState.RecordingRequested

        onTriggered: if (!review.inspectionId && review.clipOffset === 0)
            review.loadClips(0)
    }

    Timer {
        interval: 5000
        repeat: true
        running: review.active && review.localRecording && review.recordingConfirmed && StateHelpers.measurement(review.measurement.state) === Core.MeasurementState.RecordingRequested

        onTriggered: review.loadClipping()
    }

    Design.ScrollView {
        id: scroll

        anchors.fill: parent
        anchors.margins: 16
        clip: true
        contentWidth: availableWidth
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

        ColumnLayout {
            width: scroll.availableWidth
            spacing: 12

            Design.Label {
                objectName: "eventReviewError"
                Layout.fillWidth: true
                visible: review.error.length > 0
                text: review.error
                color: Design.Theme.danger
                wrapMode: Text.WordWrap
                Accessible.role: Accessible.AlertMessage
            }

            GridLayout {
                id: eventGrid

                readonly property bool sideBySide: scroll.availableWidth >= 880

                Layout.fillWidth: true
                columns: sideBySide ? 2 : 1
                columnSpacing: 16
                rowSpacing: 12
                uniformCellWidths: true

                Design.Label {
                    objectName: "eventReviewBoundary"
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignTop
                    Layout.row: 0
                    Layout.column: 0
                    wrapMode: Text.WordWrap
                    color: Design.Theme.secondary
                    text: review.remote ? qsTr("Event audio and notes are reviewed locally on the measurement computer.") : !review.measurement ? qsTr("Select a measurement to review events.") : !review.localRecording ? qsTr("Events and notes are available once recording has started.") : qsTr("Event clips are the audio around a limit decision.")
                }

                Design.Label {
                    objectName: "eventSelectionHint"
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignTop
                    Layout.row: eventGrid.sideBySide ? 0 : 1
                    Layout.column: eventGrid.sideBySide ? 1 : 0
                    visible: review.localRecording && review.audioEnabled && review.clips.length > 0 && !review.selectedClip
                    wrapMode: Text.WordWrap
                    color: Design.Theme.secondary
                    text: qsTr("Select an event to verify its audio and play it on headphones.")
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignTop
                    Layout.row: eventGrid.sideBySide ? 1 : 2
                    Layout.column: 0
                    spacing: 12

                    Design.SectionHeader {
                        id: eventsHeader

                        visible: review.localRecording
                        text: qsTr("Events")

                        Design.Label {
                            objectName: "eventAudioStatus"
                            color: Design.Theme.secondary
                            font.pointSize: Design.Theme.fontSizeBody
                            text: review.contextError ? qsTr("Status unavailable") : !review.audioEnabled ? qsTr("Event audio off") : review.inspectionId ? qsTr("Checking…") : !review.clipsLoaded ? qsTr("Not loaded") : review.clipTotal === 1 ? qsTr("1 event") : review.clipTotal > review.pageSize ? qsTr("%1–%2 of %3 events").arg(review.clipOffset + 1, review.clipOffset + review.clips.length, review.clipTotal) : qsTr("%1 events").arg(review.clipTotal)
                        }

                        Design.ToolButton {
                            text: "\u2039"
                            visible: review.clipTotal > review.pageSize
                            enabled: !review.inspectionId && review.clipOffset > 0
                            Accessible.name: qsTr("Previous events")

                            onClicked: review.loadClips(Math.max(0, review.clipOffset - review.pageSize))
                        }

                        Design.ToolButton {
                            text: "\u203A"
                            visible: review.clipTotal > review.pageSize
                            enabled: !review.inspectionId && review.clipOffset + review.clips.length < review.clipTotal
                            Accessible.name: qsTr("Next events")

                            onClicked: review.loadClips(review.clipOffset + review.pageSize)
                        }

                        Design.ToolButton {
                            objectName: "refreshEventClips"
                            text: qsTr("Refresh")
                            visible: review.audioEnabled
                            enabled: !review.inspectionId

                            onClicked: review.loadClips(review.clipOffset)
                        }
                    }

                    Design.Card {
                        visible: review.localRecording && review.audioEnabled

                        Design.Label {
                            Layout.fillWidth: true
                            Layout.topMargin: 10
                            Layout.bottomMargin: 10
                            visible: review.clipsLoaded && review.clips.length === 0
                            text: qsTr("No limit events so far.")
                            color: Design.Theme.secondary
                        }

                        Repeater {
                            model: review.clips

                            delegate: ColumnLayout {
                                id: eventCard

                                required property var modelData
                                required property int index
                                readonly property bool selected: review.selectedClipId === modelData.id

                                objectName: "eventClip_" + modelData.id
                                Layout.fillWidth: true
                                spacing: 0

                                Design.Divider {
                                    visible: eventCard.index > 0
                                }

                                RowLayout {
                                    Layout.fillWidth: true
                                    Layout.topMargin: 8
                                    Layout.bottomMargin: 8
                                    spacing: 12

                                    Design.CheckBox {
                                        objectName: "exportEvent_" + eventCard.modelData.id
                                        visible: review.hasMeasurement && StateHelpers.measurement(review.measurement.state) === Core.MeasurementState.Recorded
                                        enabled: eventCard.modelData.audioCreated && ["complete", "partial"].indexOf(eventCard.modelData.state) >= 0 && (review.isSelected(review.point.id, eventCard.modelData.id) || review.selectedClips.length < 4096)
                                        checked: !!review.point && review.isSelected(review.point.id, eventCard.modelData.id)
                                        Accessible.name: qsTr("Select event at %1 for export").arg(review.positionText(eventCard.modelData.triggerSample, eventCard.modelData.sampleRate))

                                        onClicked: review.setSelected(review.point.id, eventCard.modelData.id, checked)
                                    }

                                    Design.Label {
                                        Layout.alignment: Qt.AlignTop
                                        Layout.preferredWidth: 56
                                        font.weight: Font.DemiBold
                                        font.features: Design.Theme.tabularFigures
                                        text: review.positionText(eventCard.modelData.triggerSample, eventCard.modelData.sampleRate)
                                    }

                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 2

                                        Design.Label {
                                            Layout.fillWidth: true
                                            wrapMode: Text.WordWrap
                                            text: review.triggerText(eventCard.modelData)
                                        }

                                        Design.Label {
                                            objectName: "eventClipIntegrity_" + eventCard.modelData.id
                                            Layout.fillWidth: true
                                            wrapMode: Text.WordWrap
                                            color: Design.Theme.secondary
                                            font.pointSize: Design.Theme.fontSizeBody
                                            text: [review.clipStateText(eventCard.modelData.state), review.integrityText(review.verifiedClip && review.verifiedClip.id === eventCard.modelData.id ? review.verifiedClip.integrity : eventCard.modelData.integrity), eventCard.modelData.linkProblem || ""].filter(function (part) {
                                                return part.length > 0;
                                            }).join(" · ")
                                        }
                                    }

                                    Design.Button {
                                        objectName: "inspectEvent_" + eventCard.modelData.id
                                        text: eventCard.selected ? qsTr("Selected") : qsTr("Inspect")
                                        highlighted: eventCard.selected
                                        Accessible.name: qsTr("Inspect event at %1").arg(review.positionText(eventCard.modelData.triggerSample, eventCard.modelData.sampleRate))
                                        enabled: !review.inspectionId || eventCard.selected

                                        onClicked: review.toggleClip(eventCard.modelData.id)
                                    }
                                }
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 12
                        visible: review.localRecording && StateHelpers.measurement(review.measurement.state) === Core.MeasurementState.Recorded && review.selectedClips.length > 0

                        Design.Label {
                            Layout.fillWidth: true
                            text: review.selectedClips.length === 1 ? qsTr("1 clip selected for export") : qsTr("%1 clips selected for export").arg(review.selectedClips.length)
                            color: Design.Theme.secondary
                            wrapMode: Text.WordWrap
                        }

                        Design.Button {
                            objectName: "exportSelectedEventAudio"
                            highlighted: true
                            text: qsTr("Export Event Audio…")

                            onClicked: review.eventAudioExportRequested(review.selectedClips)
                        }
                    }

                    Design.SectionHeader {
                        Layout.topMargin: 4
                        visible: review.localRecording && review.clippingEvents.length > 0
                        text: qsTr("Clipping")
                    }

                    Design.Card {
                        objectName: "clippingEvents"
                        visible: review.localRecording && review.clippingEvents.length > 0

                        Design.Label {
                            Layout.fillWidth: true
                            Layout.topMargin: 10
                            wrapMode: Text.WordWrap
                            color: Design.Theme.secondary
                            font.pointSize: Design.Theme.fontSizeBody
                            text: qsTr("The input was overloaded at these times. Levels that include them are lower bounds.")
                        }

                        Repeater {
                            model: review.clippingEvents

                            delegate: ColumnLayout {
                                id: clipping

                                required property var modelData
                                required property int index

                                Layout.fillWidth: true
                                spacing: 0

                                Design.Divider {
                                    visible: clipping.index > 0
                                }

                                Design.SettingRow {
                                    readonly property real duration: clipping.modelData.endSeconds - clipping.modelData.startSeconds

                                    objectName: "clippingEvent_" + clipping.index
                                    label: duration < 1.5 ? review.clockText(clipping.modelData.startSeconds) : qsTr("%1 – %2").arg(review.clockText(clipping.modelData.startSeconds)).arg(review.clockText(clipping.modelData.endSeconds))
                                    value: Number(clipping.modelData.clippedSamples) === 1 ? qsTr("1 clipped sample") : qsTr("%1 clipped samples").arg(clipping.modelData.clippedSamples)
                                }
                            }
                        }
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignTop
                    Layout.row: eventGrid.sideBySide ? 1 : 3
                    Layout.column: eventGrid.sideBySide ? 1 : 0
                    spacing: 12

                    ColumnLayout {
                        id: selectedDetails

                        Layout.fillWidth: true
                        visible: review.hasSelectedClip
                        spacing: 8

                        Design.SectionHeader {
                            // Same height as the list header so both columns start on one line.
                            Layout.preferredHeight: eventsHeader.implicitHeight
                            text: review.selectedClip ? qsTr("Event at %1").arg(review.positionText(review.selectedClip.triggerSample, review.selectedClip.sampleRate)) : ""
                        }

                        Design.Card {
                            Design.SettingRow {
                                label: qsTr("Audio")
                                value: review.verifiedClip ? qsTr("Verified · ready to play") : review.inspectionId ? qsTr("Verifying…") : qsTr("Not verified or still being written")
                                valueObjectName: "eventAudioIntegrity"

                                Design.Button {
                                    text: qsTr("Verify Again")
                                    visible: !review.verifiedClip && review.hasSelectedClip && review.selectedClip.audioCreated && ["complete", "partial"].indexOf(review.selectedClip.state) >= 0
                                    enabled: !review.inspectionId

                                    onClicked: review.inspectSelected()
                                }
                            }

                            Design.Divider {
                            }

                            Design.SettingRow {
                                label: qsTr("Clip")
                                valueObjectName: "selectedEventDetails"
                                value: !review.selectedClip ? "" : [qsTr("%1 s before the event").arg(Formatter.number(Number(review.selectedClip.actualPreRollFrames) / Number(review.selectedClip.sampleRate), 1)), Number(review.selectedClip.clippedSamples) > 0 ? qsTr("%1 clipped samples").arg(review.selectedClip.clippedSamples) : qsTr("no clipping"), Number(review.selectedClip.invalidSamples) > 0 ? qsTr("%1 invalid samples").arg(review.selectedClip.invalidSamples) : "", review.selectedClip.clockUncertain ? qsTr("timing uncertain") : "", qsTr("sample %1").arg(review.selectedClip.triggerSample)].filter(function (part) {
                                    return part.length > 0;
                                }).join(" · ")
                            }
                        }

                        Design.SectionHeader {
                            text: qsTr("Headphone playback")
                        }

                        Design.Card {
                            Design.SettingRow {
                                label: qsTr("Output")

                                Design.ComboBox {
                                    id: outputChoice

                                    objectName: "eventAudioOutput"
                                    Layout.preferredWidth: Math.min(260, scroll.availableWidth / 2)
                                    model: review.outputDevices
                                    textRole: "name"
                                    currentIndex: -1
                                    displayText: currentIndex < 0 ? qsTr("Choose…") : currentText
                                    Accessible.name: qsTr("Headphone output")

                                    onActivated: {
                                        firstChannel.currentIndex = -1;
                                        secondChannel.currentIndex = 0;
                                        headphones.checked = false;
                                    }
                                }
                            }

                            Design.Divider {
                            }

                            Design.SettingRow {
                                label: qsTr("Channels")

                                Design.ComboBox {
                                    id: firstChannel

                                    objectName: "eventAudioFirstChannel"
                                    Layout.preferredWidth: Math.min(130, scroll.availableWidth / 4)
                                    model: review.outputChannels
                                    currentIndex: -1
                                    displayText: currentIndex < 0 ? qsTr("Left…") : currentText
                                    Accessible.name: qsTr("First headphone channel")

                                    onActivated: headphones.checked = false
                                }

                                Design.ComboBox {
                                    id: secondChannel

                                    objectName: "eventAudioSecondChannel"
                                    Layout.preferredWidth: Math.min(130, scroll.availableWidth / 4)
                                    model: [qsTr("None")].concat(review.outputChannels)
                                    Accessible.name: qsTr("Second headphone channel")

                                    onActivated: headphones.checked = false
                                }
                            }

                            Design.Divider {
                            }

                            Design.SettingRow {
                                label: qsTr("Level")
                                value: qsTr("dB relative to full scale")

                                Design.SpinBox {
                                    id: volume

                                    objectName: "eventAudioVolume"
                                    from: -60
                                    to: 0
                                    value: -24
                                    editable: true
                                    Accessible.name: qsTr("Playback level in dB")
                                }
                            }

                            Design.Divider {
                            }

                            Design.CheckBox {
                                id: headphones

                                objectName: "confirmEventHeadphones"
                                Layout.fillWidth: true
                                Layout.topMargin: 4
                                Layout.bottomMargin: 4
                                text: qsTr("This output feeds headphones, not the PA.")

                                contentItem: Design.Label {
                                    text: headphones.text
                                    wrapMode: Text.WordWrap
                                    leftPadding: headphones.indicator.width + headphones.spacing
                                    verticalAlignment: Text.AlignVCenter
                                }
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8

                            Design.Label {
                                objectName: "eventPlaybackStatus"
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                text: !review.player ? "" : review.player.lastError ? review.player.lastError : review.player.state === Core.EventAudioPlayerState.Playing ? qsTr("Playing") : review.player.state === Core.EventAudioPlayerState.Preparing ? qsTr("Preparing…") : review.player.state === Core.EventAudioPlayerState.Stopping ? qsTr("Stopping…") : outputChoice.currentIndex < 0 ? qsTr("Choose the headphone output.") : firstChannel.currentIndex < 0 ? qsTr("Choose the output channel.") : secondChannel.currentIndex > 0 && secondChannel.currentIndex - 1 === firstChannel.currentIndex ? qsTr("Choose two different channels, or None for the second.") : !headphones.checked ? qsTr("Confirm that this output feeds headphones, not the PA.") : qsTr("Output names do not prove physical isolation.")
                                color: review.player && review.player.lastError ? Design.Theme.danger : Design.Theme.secondary
                                font.pointSize: Design.Theme.fontSizeBody
                            }

                            Design.Button {
                                objectName: "stopEventAudio"
                                text: qsTr("Stop")
                                visible: review.playerBusy

                                onClicked: review.player.stop()
                            }

                            Design.Button {
                                objectName: "playEventAudio"
                                text: qsTr("Play")
                                highlighted: true
                                enabled: !!review.player && !review.playerBusy && !!review.verifiedClip && outputChoice.currentIndex >= 0 && firstChannel.currentIndex >= 0 && (secondChannel.currentIndex === 0 || secondChannel.currentIndex - 1 !== firstChannel.currentIndex) && headphones.checked

                                onClicked: {
                                    const channels = [firstChannel.currentIndex];
                                    if (secondChannel.currentIndex > 0)
                                        channels.push(secondChannel.currentIndex - 1);
                                    review.player.play(review.measurement.id, review.point.id, review.selectedClip.id, review.outputDevices[outputChoice.currentIndex].id, channels, volume.value, true);
                                }
                            }
                        }
                    }
                }
            }

            Design.SectionHeader {
                Layout.topMargin: 4
                visible: review.localRecording
                text: qsTr("Operator notes")

                Design.ToolButton {
                    text: "\u2039"
                    visible: review.annotationOffset > 0 || review.moreAnnotations
                    enabled: review.annotationOffset > 0
                    Accessible.name: qsTr("Previous notes")

                    onClicked: review.loadAnnotations(Math.max(0, review.annotationOffset - review.pageSize))
                }

                Design.ToolButton {
                    text: "\u203A"
                    visible: review.annotationOffset > 0 || review.moreAnnotations
                    enabled: review.moreAnnotations
                    Accessible.name: qsTr("More notes")

                    onClicked: review.loadAnnotations(review.annotationOffset + review.pageSize)
                }
            }

            Design.Card {
                visible: review.localRecording && review.annotations.length > 0

                Repeater {
                    model: review.annotations

                    delegate: ColumnLayout {
                        id: note

                        required property var modelData
                        required property int index

                        Layout.fillWidth: true
                        spacing: 0

                        Design.Divider {
                            visible: note.index > 0
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            Layout.topMargin: 8
                            Layout.bottomMargin: 8
                            spacing: 12

                            Design.Label {
                                Layout.alignment: Qt.AlignTop
                                Layout.preferredWidth: 56
                                font.weight: Font.DemiBold
                                font.features: Design.Theme.tabularFigures
                                text: review.positionText(note.modelData.sampleFrame, note.modelData.sampleRate)
                            }

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2

                                Design.Label {
                                    Layout.fillWidth: true
                                    wrapMode: Text.WordWrap
                                    text: [note.modelData.category, note.modelData.text].filter(function (value) {
                                        return !!value;
                                    }).join(" · ")
                                }

                                Design.Label {
                                    Layout.fillWidth: true
                                    wrapMode: Text.WordWrap
                                    color: Design.Theme.secondary
                                    font.pointSize: Design.Theme.fontSizeBody
                                    text: [review.measurement.pointName(note.modelData.measurementPointId), note.modelData.author].filter(function (value) {
                                        return !!value;
                                    }).join(" · ")
                                }
                            }
                        }
                    }
                }
            }

            Design.Card {
                visible: review.localRecording && review.hasPoint
                verticalPadding: 10
                spacing: 8

                Design.Label {
                    Layout.fillWidth: true
                    text: qsTr("Add a note")
                    font.weight: Font.DemiBold
                }

                Design.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: qsTr("Notes are your assessment and are kept separate from the measured values.")
                    color: Design.Theme.secondary
                    font.pointSize: Design.Theme.fontSizeBody
                }

                Design.TextArea {
                    id: noteText

                    objectName: "eventNoteText"
                    Layout.fillWidth: true
                    Layout.preferredHeight: 64
                    wrapMode: TextEdit.Wrap
                    placeholderText: qsTr("What did you observe?")
                    Accessible.name: qsTr("Note")
                }

                Flow {
                    readonly property real fieldWidth: Math.max(120, (width - 3 * spacing) / 3)

                    Layout.fillWidth: true
                    spacing: 8

                    Design.TextField {
                        id: noteFrame

                        objectName: "eventNoteFrame"
                        width: parent.fieldWidth
                        placeholderText: review.measurement && StateHelpers.measurement(review.measurement.state) === Core.MeasurementState.Recorded ? qsTr("Position · end of recording") : qsTr("Position · now")
                        Accessible.name: qsTr("Position in the recording")
                        Accessible.description: qsTr("Enter m:ss or h:mm:ss. Leave empty for the current position.")
                        inputMethodHints: Qt.ImhPreferNumbers
                    }

                    Design.TextField {
                        id: noteAuthor

                        objectName: "eventNoteAuthor"
                        width: parent.fieldWidth
                        maximumLength: 200
                        placeholderText: qsTr("Operator")
                        Accessible.name: placeholderText
                    }

                    Design.TextField {
                        id: noteCategory

                        objectName: "eventNoteCategory"
                        width: parent.fieldWidth
                        maximumLength: 100
                        placeholderText: qsTr("Category (optional)")
                        Accessible.name: placeholderText
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    Design.Label {
                        objectName: "eventNoteMessage"
                        Layout.fillWidth: true
                        text: review.noteMessage
                        wrapMode: Text.WordWrap
                        color: Design.Theme.secondary
                    }

                    Design.Button {
                        objectName: "eventNoteNow"
                        text: qsTr("Use Now")
                        visible: noteFrame.text.length > 0
                        Accessible.name: qsTr("Use the current position")

                        onClicked: noteFrame.text = ""
                    }

                    Design.Button {
                        objectName: "saveEventNote"
                        text: qsTr("Add Note")
                        highlighted: true
                        enabled: noteAuthor.text.trim().length > 0 && review.noteFrameText() !== null && (noteCategory.text.trim().length > 0 || noteText.text.trim().length > 0) && noteText.text.trim().length <= 4096

                        onClicked: review.saveNote()
                    }
                }
            }
        }
    }
}
