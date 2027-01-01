# Envelopes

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

