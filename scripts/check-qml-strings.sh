#!/usr/bin/env bash

set -euo pipefail

untranslated="$(
    grep -rnE '^\s*(text|title|placeholderText|ToolTip\.text|Accessible\.name|Accessible\.description)\s*:\s*"[^"]*[A-Za-z]{2,}' \
        qml --include='*.qml' |
        grep -vE 'qsTr|qsTrId|"\\u' |
        grep -vE 'qml/Main.qml:[0-9]+:[[:space:]]*(title|text): "OpenForkMeasure"' |
        grep -vE 'qml/Source/StoredProperties.qml:[0-9]+:[[:space:]]*text: "(OpenForkMeasure|cal|txt|csv|frd|wav)"' |
        grep -vE 'qml/Source/WindowingProperties.qml:[0-9]+:[[:space:]]*text: "(FFT|LTW) [0-9]+"' || true
)"
concatenated="$(
    grep -rnE 'qsTr\([^)]*\)\s*\+|\+\s*qsTr\(' qml --include='*.qml' || true
)"

if [[ -n "$untranslated" || -n "$concatenated" ]]; then
    printf '%s\n' "$untranslated" "$concatenated" | sed '/^$/d'
    exit 1
fi
