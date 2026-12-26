// The envelope: a synced file wrapped in a one-page PDF, which xochitl
// imports and its cloud syncs as any other document.
//
// The file is the PDF's attachment (a standard embedded file, which any PDF
// reader can save), and a JSON header next to it says what it is: its path
// below the home folder, its hash and size, and the version it replaced.
// The page tells whoever opens the document in another reMarkable app what
// it is, and not to change it.
//
// The reader only reads envelopes this writer made: it follows the
// catalogue's references, not a general PDF's structure, and checks the
// file against the header's hash.
#pragma once

#include <QByteArray>
#include <QString>

#include <optional>

namespace sync_anything {

struct Header {
    // The envelope format; readers refuse later ones
    int format = 1;
    // The file's path, relative to /home/root, with / separators
    QString path;
    // The file's SHA-256 (hex) and size
    QString sha256;
    qint64 size = 0;
    // The declared path the file was synced under (path itself, or a folder
    // holding it): other tablets offer to sync it too. Optional
    QString root;
    // The SHA-256 of the version this one replaced ("" for a new file):
    // two versions with the same parent are a conflict
    QString parent;
    // The device that wrote it, and when (ms since the epoch)
    QString device;
    qint64 modified = 0;
};

struct Envelope {
    Header header;
    QByteArray file;
};

constexpr int FORMAT = 1;

// The file's SHA-256, in hex
QString sha256(const QByteArray &data);

// Whether path is relative, with no empty, "." or ".." parts: envelopes
// with other paths are refused
bool isSafePath(const QString &path);

// A PDF carrying file. header's sha256 and size are filled in from file.
QByteArray encode(const QByteArray &file, Header header);

// The header alone, without inflating the file
std::optional<Header> readHeader(const QByteArray &pdf, QString *error = nullptr);

// The header and the file, checked against the header's hash and size
std::optional<Envelope> decode(const QByteArray &pdf, QString *error = nullptr);

} // namespace sync_anything
