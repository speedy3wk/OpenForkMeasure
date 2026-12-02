#!/usr/bin/env bash

set -euo pipefail

formatter="${QMLFORMAT:-qmlformat}"
settings="$(cd "$(dirname "$0")/.." && pwd)/.qmlformat.ini"
formatted="$(mktemp)"
trap 'rm -f "$formatted"' EXIT

failed=0
while IFS= read -r file; do
    "$formatter" --settings "$settings" "$file" > "$formatted"
    if ! cmp -s "$file" "$formatted"; then
        echo "QML is not formatted: $file"
        failed=1
    fi
done < <(find qml -name '*.qml' -type f -print | LC_ALL=C sort)

exit "$failed"
