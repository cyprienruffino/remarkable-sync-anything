# How remarkable-sync-anything behaves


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

