#!/usr/bin/env bash
set -euo pipefail

repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
mode="${1:---check}"
formatter="${CLANG_FORMAT:-clang-format}"

case "$mode" in
    --check|--fix) ;;
    *) echo "Usage: scripts/clang-format.sh [--check|--fix]" >&2; exit 2 ;;
esac

if resolved="$(command -v "$formatter" 2>/dev/null)"; then
    formatter="$resolved"
else
    formatter="$(xcrun --find clang-format 2>/dev/null || true)"
fi
if [[ -z "$formatter" || ! -x "$formatter" ]]; then
    echo "Error: clang-format was not found. Set CLANG_FORMAT to its path." >&2
    exit 1
fi

version="$("$formatter" --version)"
if [[ "$version" =~ clang-format[[:space:]]+version[[:space:]]+([0-9]+)\. ]]; then
    major="${BASH_REMATCH[1]}"
    if ((major < 21)); then
        echo "Error: clang-format 21 or newer is required; found: $version" >&2
        exit 1
    fi
else
    echo "Error: could not parse clang-format version: $version" >&2
    exit 1
fi

list_files() {
    git -C "$repo" ls-files -z |
        while IFS= read -r -d '' file; do
            case "$file" in
                *.c|*.cc|*.cpp|*.cxx|*.h|*.hh|*.hpp|*.hxx|*.m|*.mm)
                    printf '%s\0' "$file"
                    ;;
            esac
        done
}

if [[ "$mode" == "--fix" ]]; then
    list_files | (cd "$repo" && xargs -0 "$formatter" -i)
else
    list_files | (cd "$repo" && xargs -0 "$formatter" --dry-run --Werror)
fi
