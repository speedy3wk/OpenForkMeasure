#!/usr/bin/env bash
# Report compiler warnings from a build log as GitHub annotations and in the
# job summary. Warnings are hints only: this script never fails the job.
#
# Usage: scripts/ci-report-warnings.sh <build-log> <label>
set -u

log="${1:-}"
label="${2:-build}"
if [ -z "$log" ] || [ ! -f "$log" ]; then
    echo "No build log to scan for $label."
    exit 0
fi

workspace="${GITHUB_WORKSPACE:-$PWD}"
workspace="${workspace//\\//}"

# GCC/Clang:  path:line:col: warning: message [-Wflag]
# MSVC:       path(line[,col]): warning C1234: message
sep=$'\x1f'
warnings="$(
    tr -d '\r' < "$log" | sed 's#\\#/#g' | sed -nE \
        -e "s#^(.+):([0-9]+):([0-9]+): warning: (.*)\$#\\1${sep}\\2${sep}\\3${sep}\\4#p" \
        -e "s#^(.+)\\(([0-9]+)(,([0-9]+))?\\) ?: warning (C[0-9]+: .*)\$#\\1${sep}\\2${sep}\\4${sep}\\5#p" |
    sed -E "s#^${workspace}/##" | sort -u
)"

count=0
if [ -n "$warnings" ]; then
    count="$(printf '%s\n' "$warnings" | wc -l | tr -d ' ')"
fi

summary="${GITHUB_STEP_SUMMARY:-/dev/null}"
if [ "$count" -eq 0 ]; then
    echo "No compiler warnings in $label."
    echo "### $label: no compiler warnings" >> "$summary"
    exit 0
fi

echo "$count compiler warning(s) in $label (reported as hints, the build continues)."
{
    echo "### $label: $count compiler warning(s)"
    echo
    echo "Warnings do not fail the build, but the tree is meant to stay warning-free."
    echo
    echo '```'
} >> "$summary"

while IFS="$sep" read -r file line column message; do
    printf '%s:%s: %s\n' "$file" "$line" "$message" >> "$summary"
    message="${message//%/%25}"
    if [ -n "$column" ]; then
        echo "::warning file=${file},line=${line},col=${column},title=${label}::${message}"
    else
        echo "::warning file=${file},line=${line},title=${label}::${message}"
    fi
done <<< "$warnings"

echo '```' >> "$summary"
exit 0
