# Agent instructions

OpenForkMeasure is a Qt 6 / QML / C++17 sound-system measurement app (fork of
Open Sound Meter). Read [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) before
changing code; it is the authoritative source for the rules summarized here.

## Commands

```sh
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=/path/to/Qt
cmake --build build --parallel                                  # app
cmake --build build --target OpenForkMeasureTests --parallel    # all test executables
ctest --test-dir build --output-on-failure                      # or -R '^name$'
cmake --build build --target all_qmllint                        # must report 0 findings
scripts/qml-format-check.sh
scripts/check-qml-strings.sh
scripts/qml-report.sh --ratchet
```

Run the smallest relevant test first; build `OpenForkMeasureTests` before the
full CTest suite.

## Must follow

- **No warnings.** C++ builds clean under `-Wall -Wextra`; `all_qmllint` has
  `MaxWarnings=0`. Fix with supported APIs, never suppress.
- **Type QML you touch.** When editing a `.qml` file, type the parts you
  change: concrete property types instead of `var`, typed function
  parameters/returns, `required property` for delegates, id-qualified lookups.
  Reference: `qml/Plot/SpectrogramProperties.qml`. Do not add new
  `qmllint --compiler info` findings to a touched file. Use `locale: var` for
  SpinBox callbacks: Qt's locale value type is anonymous.
- **QML structure.** One static QML module per `qml/` subdirectory. Register
  C++ types with `QML_ELEMENT`/`QML_NAMED_ELEMENT` and list the header in the
  `OpenForkMeasureCore` QML module; services are typed singletons in
  `src/common/qmlservices.h`. Area-specific views use shared functional UI
  modules, not separate chart or generator implementations. No context
  properties, no `qmlRegisterType`.
- Numeric meter capabilities derive from the view's available chart types;
  do not mirror the Analysis/Measurements area toggle into meter state.
- **QML conventions.** Keep the Qt object-property order, `pragma
  ComponentBehavior: Bound`, explicit `required property` delegate inputs and
  typed lookups. Run both QML text/format gates. Add `FINAL` only where an
  intentional extension boundary is not required; the compiler ratchet is the
  accepted guard for unresolved Qt shadowing findings.
- **Report text** goes only through the Linguist catalogs in `translations/`
  (English source strings, `translate("report", "…")`; built-in profile texts
  are English in `catalog.json` and translated in `profile_<language>.ts`); no
  inline translations.
- **Shortcuts** are defined only in `src/common/shortcutregistry.cpp` and
  bound through `qml/AppActions.qml`. Prefer `QKeySequence::StandardKey`.
- **One pipeline.** Extend the existing acquisition, DSP, recording and
  report code; never add a parallel engine, capture path or duplicate
  implementation.
- **Shared structure.** Organize code by app-wide responsibility (`math`,
  `source`, `audio`, `storage`, `worker`, `assessment`, `report`, `workspace`,
  `app`), never as separate analyze and measurement engines. See the developer
  guide.
- **Calibration** uses `math::Calibration`; the pressure factor is applied to
  raw recorder samples exactly once.
- **Bit-exact optimization.** Performance changes keep results bit-identical
  (same operation order, no fast-math/FMA/approximations) and are verified
  bitwise against the previous implementation.
- **Frozen evidence.** Never rewrite recording or profile snapshots after the
  fact. Unrecorded preparations follow their sources; journal each update.
- **Deletion stays local.** Never expose deletion of measurements or archives
  to remote clients.
- **Data types and commands.** Inside the app, domain data is typed `Q_GADGET`
  structs; `QJsonObject` is only used at storage, worker and remote boundaries
  with one `fromJson`/`toJson` per struct; no `QVariantMap` in domain code;
  frozen evidence stays verbatim JSON. Workspace operations have exactly one
  implementation, `control::Commands`, used by the local UI and remote server.
- **No backward compatibility** for unreleased development formats; no
  migrations before the first release.
- **Vocabulary.** Use the terms of the vocabulary table in
  [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) (Input, Profile, Job, Point,
  Measurement, Recording, Workspace, Windows) in the UI, code, tests and docs;
  do not introduce a second name for one of them.
- **Scope** is correct, efficient software. Do not add hardware or IEC
  qualification claims.

## Safety in this workspace

- Tests use synthetic data and temporary workspaces. Never run deletion tests
  against real or copied user workspaces.
- A running instance of the app or its measurement worker may be stopped for
  development, but not while a recording is active.

## Documentation

Update docs with behavior changes: features in `README.md` (end users, keep
it compact), behavior in `docs/README.md`, build/CI in
`docs/BUILD_AND_PERFORMANCE.md`, tests in `tests/README.md`, conventions in
`docs/DEVELOPMENT.md` and this file.
