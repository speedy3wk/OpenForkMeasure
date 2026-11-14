#!/usr/bin/env bash
# Produce a classified report of every QML lint and compiler finding.
#
# Runs the CI gate (`all_qmllint`) and the QML script compiler diagnostics
# (`qmllint --compiler info`) for every QML module, then sorts the findings
# into review, dynamic-fallback and known-limitation buckets. Also reports
# how much of the QML script actually compiled to C++.
#
# The report is written to a file (default: build/qml-report.md) so it never
# pollutes the tree. The script exits unsuccessfully if the CI gate fails or
# diagnostics collection is incomplete; compiler fallback findings alone do
# not fail it.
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
compiler_errors="$tmp/compiler-errors.tsv"
: >"$compiler_errors"
compiler_run=0
while IFS= read -r rsp; do
    # The core response file has imports and resources but no QML source files.
    # Running qmllint on it only prints usage, which is not a compiler result.
    if ! grep -qE '\.qml$' "$rsp"; then
        continue
    fi

    # Read the response file into an argument list. `mapfile` is bash 4 only,
    # and macOS still ships bash 3.2.
    args=()
    while IFS= read -r arg; do
        args+=("$arg")
    done <"$rsp"
    compiler_run=$((compiler_run + 1))
    run_log="$tmp/compiler-$compiler_run.log"
    if qmllint --compiler info "${args[@]}" >"$run_log" 2>&1; then
        run_status=0
    else
        run_status=$?
    fi

    # qmllint may return nonzero when compiler findings are emitted. Those
    # findings are expected; usage output or a failed run with no findings is
    # a collection error, not an empty report.
    if grep -q '^Usage: qmllint' "$run_log" ||
            { [ "$run_status" -ne 0 ] && ! grep -qE '^(Info|Warning|Error): .* \[compiler\]$' "$run_log"; }; then
        printf '%s\t%s\t%s\n' "$rsp" "$run_status" "$compiler_run" >>"$compiler_errors"
    fi
    cat "$run_log" >>"$compiler_log"
done < <(find "$build" -name '*.rsp' -path '*qmllint*' \
    ! -name '*_json*' ! -name '*_module*' | sort)

# ---------------------------------------------------------------------------
# Classify
# ---------------------------------------------------------------------------

# Emit "severity<TAB>file<TAB>line<TAB>message" for every finding.
findings="$tmp/findings.tsv"
sed -nE \
    -e 's#^(Info|Warning|Error): ([^:]+):([0-9]+):[0-9]+: (.*) \[compiler\]$#\1\t\2\t\3\t\4#p' \
    -e 's#^(Info|Warning|Error): ([^:]+):: (.*) \[compiler\]$#\1\t\2\t-\t\3#p' \
    "$compiler_log" >"$findings"

# Bucket each finding. The rules encode what is worth acting on:
#   ignore  - cannot be fixed here, or is a false positive
#   types   - missing annotations, mechanical to add
#   dynamic - a QVariant property prevents native compilation; review in context
#   other   - needs a look
classify() {
    case "$1" in
        *"can be shadowed"*|*"shadowable base type"*)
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
        # A QVariant read or write is a compilation fallback, not by itself a
        # runtime defect or a request to replace dynamic model boundaries.
        *"QVariant"*)
            echo "dynamic" ;;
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
n_dynamic="$(count_bucket dynamic)"
n_other="$(count_bucket other)"
n_review=$((n_types + n_other))
n_unlocated="$(awk -F'\t' '$4 == "-" { n++ } END { print n + 0 }' "$buckets")"
n_compiler_errors="$(wc -l <"$compiler_errors" | tr -d ' ')"

# ---------------------------------------------------------------------------
# AOT compilation statistics
# ---------------------------------------------------------------------------

aot_summary=""
aot_worst=""
aot_error_log="$tmp/aot-errors.log"
: >"$aot_error_log"
aot_error=0
if command -v python3 >/dev/null 2>&1; then
    if ! aot_summary="$(
        find "$build" -name '*_qml.cpp.aotstats' -print0 |
            python3 -c '
import json, sys
from collections import Counter
res = Counter()
for path in sys.stdin.buffer.read().split(b"\0"):
    if not path:
        continue
    with open(path, encoding="utf-8") as stream:
        doc = json.load(stream)
    for module in doc.get("modules", []):
        for mf in module.get("moduleFiles", []):
            for entry in mf.get("entries", []):
                res[entry.get("codegenResult")] += 1
total = sum(res.values())
ok = res.get(0, 0)
if total:
    print(f"{ok}\t{total}\t{ok / total * 100:.1f}")
' 2>>"$aot_error_log"
    )"; then
        aot_error=1
    fi
    if ! aot_worst="$(
        find "$build" -name '*_qml.cpp.aotstats' -print0 |
            python3 -c '
import json, os, sys
rows = []
for path in sys.stdin.buffer.read().split(b"\0"):
    if not path:
        continue
    with open(path, encoding="utf-8") as stream:
        doc = json.load(stream)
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
' 2>>"$aot_error_log"
    )"; then
        aot_error=1
    fi
else
    aot_error=1
    echo "python3 not found; AOT statistics unavailable." >"$aot_error_log"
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
    echo "$n_unlocated finding(s) have no source coordinates and are still included."
    echo
    echo "| Bucket | Count | Meaning |"
    echo "| --- | ---: | --- |"
    echo "| Type annotations | $n_types | Review when touching the affected code. |"
    echo "| Other | $n_other | Inspect individually; not all findings are runtime defects. |"
    echo "| QVariant compiler fallback | $n_dynamic | Possible typing opportunity or intentional dynamic boundary; inspect individually. |"
    echo "| Known limitations | $n_ignore | Qt compiler limitations or known false positives. |"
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
        echo "This is compiler coverage, not a runtime-performance measurement."
    fi
    if [ "$aot_error" -ne 0 ]; then
        echo "AOT statistics could not be read:"
        echo
        echo '```'
        cat "$aot_error_log"
        echo '```'
    fi
    echo "## Findings to review by file"
    echo
    if [ "$n_review" -eq 0 ]; then
        echo "None."
    else
        echo "| File | Types | Other | Total |"
        echo "| --- | ---: | ---: | ---: |"
        awk -F'\t' '
            $1 == "types" || $1 == "other" {
                file = $3
                total[file]++
                if ($1 == "types") types[file]++
                else other[file]++
            }
            END {
                for (file in total)
                    printf "%d\t%s\t%d\t%d\n",
                        total[file], file, types[file], other[file]
            }' "$buckets" |
            sort -t$'\t' -k1,1nr |
            while IFS=$'\t' read -r n file t o; do
                echo "| \`${file#"$repo"/}\` | $t | $o | $n |"
            done
    fi
    echo
    echo "## QVariant compiler fallbacks"
    echo
    echo "$n_dynamic finding(s) reflect values whose types are not visible to the QML compiler."
    echo "Some are opportunities to add a concrete type; others cross dynamic workspace, model or"
    echo "remote-data boundaries. Decide case by case rather than typing everything to raise coverage."
    echo "These findings are counted separately from type annotations and other diagnostics."
    echo
    if [ "$n_dynamic" -gt 0 ]; then
        awk -F'\t' '$1 == "dynamic" { count[$3]++ }
            END { for (file in count) printf "%d\t%s\n", count[file], file }' "$buckets" |
            sort -t$'\t' -k1,1nr |
            while IFS=$'\t' read -r n file; do
                echo "- \`${file#"$repo"/}\`: $n"
            done
    fi
    echo
    echo "## Ignored findings"
    echo
    echo "$n_ignore finding(s) are not actionable:"
    echo
    echo "- **Shadowable member or base type** — the compiler cannot safely resolve"
    echo "  a lookup through a type that may be shadowed; QML keeps the dynamic lookup."
    echo "- **Instruction not implemented** — Qt's compiler does not implement the"
    echo "  bytecode operation. Fixing it means rewriting the JavaScript."
    echo
    echo "## Suggested order"
    echo
    echo "1. Inspect QVariant findings where the underlying type is stable and known."
    echo "2. Hot paths (live meters, dashboards) before static dialogs."
    echo "3. Prefer concrete types at stable boundaries; don't optimize the coverage"
    echo "   percentage at the cost of awkward adapters or weaker architecture."
    if [ "$gate_status" -ne 0 ] || [ "$n_compiler_errors" -gt 0 ]; then
        echo
        echo "## Collection errors"
        echo
        if [ "$gate_status" -ne 0 ]; then
            echo "\`all_qmllint\` failed:"
            echo
            echo '```'
            grep -E '^(Info|Warning|Error):' "$gate_log" || cat "$gate_log"
            echo '```'
            echo
        fi
        if [ "$n_compiler_errors" -gt 0 ]; then
            while IFS=$'\t' read -r rsp status run; do
                echo "\`$rsp\` did not produce usable compiler diagnostics (exit $status):"
                echo
                echo '```'
                cat "$tmp/compiler-$run.log"
                echo '```'
                echo
            done <"$compiler_errors"
        fi
    fi
} >"$out"

echo "Wrote $out"
echo "  CI gate: $([ "$gate_status" -eq 0 ] && echo pass || echo FAIL)"
echo "  compiler findings: $total ($n_review to review, $n_dynamic dynamic fallbacks, $n_ignore known limitations)"
if [ -n "$aot_summary" ]; then
    IFS=$'\t' read -r aot_ok aot_total aot_pct <<<"$aot_summary"
    echo "  compiled to C++: $aot_ok/$aot_total ($aot_pct%)"
fi

if [ "$gate_status" -ne 0 ] || [ "$n_compiler_errors" -gt 0 ] || [ "$aot_error" -ne 0 ]; then
    exit 1
fi
