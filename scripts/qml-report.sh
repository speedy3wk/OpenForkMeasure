#!/usr/bin/env bash
# Produce a classified report of every QML lint and compiler finding.
#
# Runs the CI gate (`all_qmllint`) and the QML script compiler diagnostics
# (`qmllint --compiler info`) for every QML module, then sorts the findings
# into buckets that need action and buckets that are known noise. Also reports
# how much of the QML script actually compiled to C++.
#
# The report is written to a file (default: build/qml-report.md) so it never
# pollutes the tree. Nothing here fails the build; the CI gate is separate.
#
# Usage: scripts/qml-report.sh [output-file]
#
# Environment:
#   OFM_BUILD_DIR   build directory to inspect (default: build)
set -euo pipefail

repo="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build="${OFM_BUILD_DIR:-$repo/build}"
out="${1:-$build/qml-report.md}"

if [ ! -d "$build" ]; then
    echo "No build directory at $build." >&2
    echo "Configure and build first, for example:" >&2
    echo "  cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=/path/to/Qt" >&2
    echo "  cmake --build build --parallel" >&2
    exit 1
fi

if ! command -v qmllint >/dev/null 2>&1; then
    echo "qmllint not found in PATH." >&2
    exit 1
fi

mkdir -p "$(dirname "$out")"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

# ---------------------------------------------------------------------------
# Collect
# ---------------------------------------------------------------------------

# The CI gate. Its findings are the only ones that fail a build.
gate_log="$tmp/gate.log"
gate_status=0
if cmake --build "$build" --target all_qmllint >"$gate_log" 2>&1; then
    gate_status=0
else
    gate_status=$?
fi

# Compiler diagnostics, one run per module. The response files cannot be passed
# with `@` alongside the --Quick.* flags (they swallow the argument), so expand
# them into plain arguments.
compiler_log="$tmp/compiler.log"
: >"$compiler_log"
while IFS= read -r rsp; do
    # Read the response file into an argument list. `mapfile` is bash 4 only,
    # and macOS still ships bash 3.2.
    args=()
    while IFS= read -r arg; do
        args+=("$arg")
    done <"$rsp"
    qmllint --compiler info "${args[@]}" >>"$compiler_log" 2>&1 || true
done < <(find "$build" -name '*.rsp' -path '*qmllint*' \
    ! -name '*_json*' ! -name '*_module*' | sort)

# ---------------------------------------------------------------------------
# Classify
# ---------------------------------------------------------------------------

# Emit "severity<TAB>file<TAB>line<TAB>message" for every finding.
findings="$tmp/findings.tsv"
sed -nE 's#^(Info|Warning|Error): ([^:]+):([0-9]+):[0-9]+: (.*) \[compiler\]$#\1\t\2\t\3\t\4#p' \
    "$compiler_log" >"$findings"

# Bucket each finding. The rules encode what is worth acting on:
#   ignore  - cannot be fixed here, or is a false positive
#   types   - missing annotations, mechanical to add
#   qvariant- a QVariant property blocks compilation of everything downstream
#   other   - needs a look
classify() {
    case "$1" in
        *"can be shadowed"*)
            echo "ignore" ;;
        *"not implemented"*)
            echo "ignore" ;;
        # audio::DeviceInfo::Id is `using Id = QString`; the compiler cannot see
        # through the alias and reports a mismatch that does not exist.
        *"audio::DeviceInfo::Id"*)
            echo "ignore" ;;
        # Generator and remote::GeneratorRemote share no QML base type and
        # disagree on signal signatures, so the property is correctly untyped.
        *"Generator::currentGenerator"*)
            echo "ignore" ;;
        # Workspace data is QVariantMap by design: it crosses SQLite, worker IPC
        # and remote JSON, and typed structs would make every new field more
        # expensive to add. The findings are real but the refactor is not worth
        # it; see docs/DEVELOPMENT.md.
        *"Cannot load property"*"QVariant"*)
            echo "qvariant" ;;
        *"without type annotations"*|*"without return type annotation"*)
            echo "types" ;;
        *)
            echo "other" ;;
    esac
}

buckets="$tmp/buckets.tsv"
: >"$buckets"
while IFS=$'\t' read -r severity file line message; do
    [ -n "${message:-}" ] || continue
    printf '%s\t%s\t%s\t%s\t%s\n' \
        "$(classify "$message")" "$severity" "$file" "$line" "$message" >>"$buckets"
done <"$findings"

count_bucket() { awk -F'\t' -v b="$1" '$1==b' "$buckets" | wc -l | tr -d ' '; }

total="$(wc -l <"$buckets" | tr -d ' ')"
n_ignore="$(count_bucket ignore)"
n_types="$(count_bucket types)"
n_qvariant="$(count_bucket qvariant)"
n_other="$(count_bucket other)"
n_actionable=$((n_types + n_qvariant + n_other))

# ---------------------------------------------------------------------------
# AOT compilation statistics
# ---------------------------------------------------------------------------

aot_summary=""
aot_worst=""
if command -v python3 >/dev/null 2>&1; then
    aot_summary="$(
        find "$build" -name '*.aotstats' -print0 2>/dev/null |
            python3 -c '
import json, sys
from collections import Counter
res = Counter()
for path in sys.stdin.buffer.read().split(b"\0"):
    if not path:
        continue
    try:
        doc = json.load(open(path))
    except Exception:
        continue
    for module in doc.get("modules", []):
        for mf in module.get("moduleFiles", []):
            for entry in mf.get("entries", []):
                res[entry.get("codegenResult")] += 1
total = sum(res.values())
ok = res.get(0, 0)
if total:
    print(f"{ok}\t{total}\t{ok / total * 100:.1f}")
' 2>/dev/null || true
    )"
    aot_worst="$(
        find "$build" -name '*.aotstats' -print0 2>/dev/null |
            python3 -c '
import json, os, sys
rows = []
for path in sys.stdin.buffer.read().split(b"\0"):
    if not path:
        continue
    try:
        doc = json.load(open(path))
    except Exception:
        continue
    ok = total = 0
    for module in doc.get("modules", []):
        for mf in module.get("moduleFiles", []):
            for entry in mf.get("entries", []):
                total += 1
                if entry.get("codegenResult") == 0:
                    ok += 1
    if total:
        name = os.path.basename(path.decode()).replace("_qml.cpp.aotstats", "")
        rows.append((ok / total, ok, total, name))
for ratio, ok, total, name in sorted(rows)[:10]:
    print(f"{name}\t{ok}\t{total}\t{ratio * 100:.0f}")
' 2>/dev/null || true
    )"
fi

# ---------------------------------------------------------------------------
# Report
# ---------------------------------------------------------------------------

{
    echo "# QML lint and compiler report"
    echo
    echo "Generated by \`scripts/qml-report.sh\` from \`$build\`."
    echo
    echo "## CI gate"
    echo
    if [ "$gate_status" -eq 0 ]; then
        echo "\`all_qmllint\`: **pass** (no findings)."
    else
        echo "\`all_qmllint\`: **FAIL** — these findings fail the build."
        echo
        echo '```'
        grep -E '^(Info|Warning|Error):' "$gate_log" || true
        echo '```'
    fi
    echo
    echo "## Compiler diagnostics"
    echo
    echo "\`qmllint --compiler info\` reports $total finding(s). These do not fail"
    echo "the build; they show where the QML script compiler could not produce C++."
    echo
    echo "| Bucket | Count | Meaning |"
    echo "| --- | ---: | --- |"
    echo "| Actionable | $n_actionable | Worth fixing. |"
    echo "| — QVariant | $n_qvariant | A \`QVariant\` property blocks every binding that reads it. |"
    echo "| — Types | $n_types | Missing parameter or return annotations. |"
    echo "| — Other | $n_other | Needs a look. |"
    echo "| Ignore | $n_ignore | False positives and Qt limitations. |"
    echo
    if [ -n "$aot_summary" ]; then
        IFS=$'\t' read -r aot_ok aot_total aot_pct <<<"$aot_summary"
        echo "## Compilation coverage"
        echo
        echo "$aot_ok of $aot_total bindings and functions compiled to C++ (**$aot_pct%**)."
        echo "The rest run as bytecode or JIT-compiled code."
        echo
        if [ -n "$aot_worst" ]; then
            echo "Lowest coverage:"
            echo
            echo "| File | Compiled | Total | Coverage |"
            echo "| --- | ---: | ---: | ---: |"
            while IFS=$'\t' read -r name ok tot pct; do
                echo "| \`$name\` | $ok | $tot | $pct% |"
            done <<<"$aot_worst"
            echo
        fi
    fi
    echo "## Actionable findings by file"
    echo
    if [ "$n_actionable" -eq 0 ]; then
        echo "None."
    else
        echo "| File | QVariant | Types | Other | Total |"
        echo "| --- | ---: | ---: | ---: | ---: |"
        awk -F'\t' '
            $1 != "ignore" {
                file = $3
                total[file]++
                if ($1 == "qvariant") qvar[file]++
                else if ($1 == "types") types[file]++
                else other[file]++
            }
            END {
                for (file in total)
                    printf "%d\t%s\t%d\t%d\t%d\n",
                        total[file], file, qvar[file], types[file], other[file]
            }' "$buckets" |
            sort -t$'\t' -k1,1nr |
            while IFS=$'\t' read -r n file q t o; do
                echo "| \`${file#"$repo"/}\` | $q | $t | $o | $n |"
            done
    fi
    echo
    echo "## Ignored findings"
    echo
    echo "$n_ignore finding(s) are not actionable:"
    echo
    echo "- **Member can be shadowed** — the compiler warns about a hypothetical"
    echo "  derived type. This only matters in Static Mode, which needs the"
    echo "  commercial \`qmlsc\`; the open-source \`qmlcachegen\` cannot use it."
    echo "- **Instruction not implemented** — Qt's compiler does not implement the"
    echo "  bytecode operation. Fixing it means rewriting the JavaScript."
    echo
    echo "## Suggested order"
    echo
    echo "1. Files with the most QVariant findings: one typed property unlocks"
    echo "   every binding that reads it."
    echo "2. Hot paths (live meters, dashboards) before static dialogs."
    echo "3. Type annotations opportunistically, following the rule that a touched"
    echo "   file should not gain new findings."
} >"$out"

echo "Wrote $out"
echo "  CI gate: $([ "$gate_status" -eq 0 ] && echo pass || echo FAIL)"
echo "  compiler findings: $total ($n_actionable actionable, $n_ignore ignored)"
if [ -n "$aot_summary" ]; then
    IFS=$'\t' read -r aot_ok aot_total aot_pct <<<"$aot_summary"
    echo "  compiled to C++: $aot_ok/$aot_total ($aot_pct%)"
fi

exit 0
