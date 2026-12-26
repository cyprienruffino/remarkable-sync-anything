# remarkable-sync-anything

Syncs any file between reMarkable tablets through reMarkable's own cloud.

Each synced file travels as a PDF document, an *envelope*, that xochitl
imports and syncs like any other document. A [xovi](https://github.com/asivery/xovi)
extension watches the files you declare, keeps the envelopes in step with
them, and hides the envelopes from the tablet's library. An AppLoad app
shows what's synced, conflicts, and a trash of what syncing replaced or
deleted.

For the reMarkable Paper Pro family, on reMarkable OS 3.29.

## What it's for

App data shared by your tablets: scores, puzzles in progress, settings
files, small notes. Files of a few kilobytes to a few megabytes, written now
and then.

**Don't sync:**

- **Secrets.** Envelopes aren't encrypted: whoever can read your reMarkable
  cloud can read them, reMarkable included. The tablet's SSH keys,
  xochitl's settings (which hold the tablet's cloud tokens) and the Nix
  store are refused.
- **Large files.** Files over 32 MB aren't synced. Each version is uploaded
  whole.
- **Files written constantly**, such as logs, databases, or files an app
  keeps open and rewrites. Every write is a new version to upload, and two
  tablets writing at once make conflicts.
- **What belongs to one tablet**: device keys, caches, per-device settings.

## How it behaves

- **Paths are the same on every tablet**, relative to `/home/root`. Declare
  a path on each tablet that should have it. A tablet ignores envelopes for
  paths it doesn't declare; its app lists what the other tablets sync, each
  with a *Sync here too* button.
- **A folder syncs every file below it**, recursively. Empty folders,
  symbolic links, permissions and modification times aren't synced:
  received files are written with default permissions.
- **Changes sync as fast as xochitl's own sync.** A changed file is noticed
  within seconds; when it reaches the other tablets is up to xochitl.
- **Sync runs only while xovi runs.** Changes made meanwhile are noticed at
  the next start: files are compared by hash, not by time.
- **Conflicts are per file.** When two tablets change a file before either
  has the other's version, the second one shows a banner, also listed in the
  app: keep this tablet's version, or the cloud's. The version not kept goes
  to the trash. Files are never merged.
- **A deletion syncs too.** A file deleted on one tablet moves to the trash
  on the others. A file deleted on one tablet but changed on another comes
  back: changes win over deletions.
- **The trash** keeps for 30 days every file that syncing deleted or
  replaced, and the cloud's version when you keep yours in a conflict. The
  app restores them. It's in `~/.local/share/remarkable-sync-anything/trash`.
- **Undeclaring a path deletes nothing**: the files stay on the tablet, and
  their envelopes in the cloud.

## Caveats

- **The folder is visible in reMarkable's other apps.** The desktop, mobile
  and web apps show a folder named `remarkable-sync-anything`, holding a
  document per synced file, named `⇅` and its path. Don't delete them or
  move them out of the folder: either deletes the file on the tablets (to
  their trash). Opening or renaming one is harmless; its page says what it
  is.
- **reMarkable's free cloud plan only syncs documents used in the last 50
  days.** A file left unchanged longer may no longer reach a tablet that
  doesn't have it yet. Connect has no such limit.
- **OS updates may break it until it's updated.** The extension patches
  xochitl's interface, which changes between OS versions. After an update,
  the folder may show in the library, or syncing may stop; your files are
  never touched by a failing patch. It supports the current OS version only.
- **The cloud counts envelopes as documents**: each synced file is one, and
  older versions are deleted once the new one is uploaded.
- **Deleting the folder in another app deletes everything it syncs** on the
  tablets, to their trash.

## Envelopes

An envelope is a one-page PDF:

- the file is the PDF's attachment, which any PDF reader can save;
- a JSON header next to it gives its path, the declared path it was synced
  under, its SHA-256 and size, the version it replaced, the device that
  wrote it and when;
- the page says what the document is.

`codec/` reads and writes them (C++, QtCore). The reader only accepts
envelopes this writer made, checks the file against the header's hash, and
refuses absolute paths and paths with `..`. On a computer, `envelope`
(`tools/`) reads and writes them:

```sh
envelope header ENVELOPE.pdf            # the header
envelope extract ENVELOPE.pdf OUT       # the file
envelope wrap FILE PATH OUT.pdf [PARENT_SHA256 [DEVICE]]
```

## Declaring paths

Paths to sync are listed in JSON files in
`~/.config/remarkable-sync-anything/synced.d/`, each of the form:

```json
{ "paths": [".local/share/score/scores", "notes/todo.txt"] }
```

Apps declare their data by adding a file there, named after them. The app's
own additions go to `user.json`. The engine reads them at each sync.

With [reNix](https://github.com/cyprienruffino/reNix):

```nix
remarkable.syncAnything = {
  enable = true;
  paths = [ ".local/share/score/scores" ];
};
```

This installs the extension and the app, and declares the paths. reNix
needs xovi with qt-resource-rebuilder and AppLoad. After the switch, run
`~/xovi/start`.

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

## License

MIT
