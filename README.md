# remarkable-sync-anything

Sync any file between your reMarkable tablets through reMarkable's own
cloud. For the Paper Pro and Paper Pro Move, on reMarkable OS 3.29.

## Features

- **Any file or folder** under `/home/root`: app data, scores, puzzles in
  progress, settings files, small notes.
- **Through reMarkable's cloud**: each file travels as a hidden PDF
  document that xochitl syncs like any other.
- **Conflicts** are shown, per file: keep this tablet's version or the
  cloud's.
- **Deletions** sync too, and a **trash** keeps for 30 days every file that
  syncing deleted or replaced.
- **An app** shows what's synced, conflicts, and the trash.

**Don't sync** secrets (files aren't encrypted in the cloud), files over
32 MB, files written constantly (logs, databases), or what belongs to one
tablet (device keys, caches).

## Install

You need a tablet in developer mode, with
[xovi](https://github.com/asivery/xovi),
[AppLoad](https://github.com/asivery/rm-appload) and qt-resource-rebuilder.
The easiest way to get them is
[Vellum](https://github.com/vellum-dev/vellum-cli): `vellum add appload`.

Then, from a PC, with the tablet connected over USB (or use its Wi-Fi
address instead of `10.11.99.1`):

```sh
curl -L https://github.com/cyprienruffino/remarkable-sync-anything/releases/latest/download/remarkable-sync-anything-aarch64.tar.gz | ssh root@10.11.99.1 'tar -xzf - -C /home/root/xovi/'
```

and restart xovi on the tablet with `~/xovi/start`. This restarts
xochitl, closing what's open. SSH asks for the tablet's password, shown in
Settings, on the *Copyrights and licenses* page.

- **Update**: run the same command, then restart xovi.
- **Uninstall**: `ssh root@10.11.99.1 rm -r /home/root/xovi/extensions.d/remarkable-sync-anything.so /home/root/xovi/exthome/appload/remarkable-sync-anything`,
  then restart xovi. Your files stay where they are.

### With reNix

If you use [reNix](https://github.com/cyprienruffino/reNix), it's built
in:

```nix
remarkable.syncAnything = {
  enable = true;
  paths = [ ".local/share/score/scores" ];   # relative to /home/root
};
```

After the switch that installs it, run `~/xovi/start`.

## Use

Declare the paths to sync **on each tablet** that should have them, in the
app (*Sync anything* in AppLoad), or in a JSON file in
`~/.config/remarkable-sync-anything/synced.d/`:

```json
{ "paths": [".local/share/score/scores", "notes/todo.txt"] }
```

Paths are relative to `/home/root`, and a folder syncs everything below
it. The app also lists what your other tablets sync, each with a *Sync
here too* button. Syncing runs while xovi runs.

## Caveats

- **Your other reMarkable apps show the files**: the desktop, mobile and
  web apps show a folder named `remarkable-sync-anything`. Don't delete or
  move what's in it: that deletes the files on your tablets (to their
  trash).
- **reMarkable's free cloud plan only syncs documents used in the last 50
  days.** A file unchanged for longer may not reach a new tablet.
- **OS updates may break it** until it's updated. Your files are never
  touched by a failing patch.

## More

- [docs/behaviour.md](docs/behaviour.md): conflicts, deletions, the trash,
  and every caveat in detail.
- [docs/envelopes.md](docs/envelopes.md): the PDF envelopes, and a tool to
  read them on a computer.
- [docs/development.md](docs/development.md): how it works, building.

## License

MIT
