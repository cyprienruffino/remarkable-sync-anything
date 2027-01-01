# Developing remarkable-sync-anything

## How it works

The extension (`xovi/`) registers the engine (`engine/`) as a QML singleton
in xochitl, and adds qmldiff patches (`xovi/sync.qmd`):

- a glue (`qml/Glue.qml`), loaded into xochitl's main view: it lists the
  cloud folder, imports and removes envelopes through xochitl's library,
  and shows the conflict banner;
- a filter (`qml/FilterModel.qml`) over the library's grid and list views,
  which hides the folder (by its name) and the envelopes (by their names'
  prefix) everywhere they're listed: folders, search, filters, moving.

For each path, the engine compares three versions: the local file's, the
cloud's, and the one both last agreed on (kept in
`~/.local/state/remarkable-sync-anything/state.json`), and uploads,
downloads, deletes or reports a conflict (`engine/planner.h`). Each
envelope's header names the version it replaced, so two tablets changing a
file concurrently show as two versions with the same parent.

## Building

The tests, on a computer:

```sh
cmake -S . -B build -DBUILD_TESTS=ON
cmake --build build
(cd build && ctest)
```

The extension and the app are built by `package.nix`, with reNix's
toolchain for the tablet's Qt.

