# remarkable-sync-anything

Syncs any file between reMarkable tablets through reMarkable's own cloud,
by wrapping it in a PDF document that xochitl imports and syncs.

Work in progress: only the envelope codec exists so far.

## The envelope

A synced file travels as a one-page PDF:

- the file is the PDF's attachment, which any PDF reader can save;
- a JSON header next to it gives its path below `/home/root`, its SHA-256
  and size, the version it replaced, and the device that wrote it;
- the page says what the document is, for whoever opens it in another
  reMarkable app.

`codec/` reads and writes envelopes (C++, QtCore). The reader only accepts
envelopes this writer made, checks the file against the header's hash, and
refuses absolute paths and paths with `..`.

## Building the tests

```sh
cmake -S . -B build -DBUILD_TESTS=ON
cmake --build build
build/envelope_test
```

## License

MIT
