## Problem

<!-- What does this change fix or add? Link the issue, if any. -->

## Solution

<!-- The chosen approach and anything reviewers should look at closely. -->

## Testing

<!-- Platforms and commands used, for example `./build.sh test` or `build.bat test`. -->

## Checklist

- [ ] Follows the [developer guide](https://github.com/speedy3wk/OpenForkMeasure/blob/main/docs/DEVELOPMENT.md) and [CONTRIBUTING](https://github.com/speedy3wk/OpenForkMeasure/blob/main/CONTRIBUTING)
- [ ] Tests added or updated for changed behavior; the test suite passes
- [ ] No compiler warnings; `cmake --build <build-dir> --target all_qmllint` reports no findings
- [ ] `scripts/qml-format-check.sh` and `scripts/check-qml-strings.sh` pass
- [ ] Documentation updated for behavior, build or test changes
- [ ] Performance changes keep results bit-identical
