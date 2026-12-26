// envelope: reads and writes remarkable-sync-anything's envelopes on a
// computer.
//
//   envelope header ENVELOPE.pdf            prints the header (JSON)
//   envelope extract ENVELOPE.pdf OUT       writes the synced file to OUT
//   envelope wrap FILE PATH OUT.pdf [PARENT_SHA256 [DEVICE]]
//       wraps FILE as the synced path PATH (relative to /home/root); a
//       tablet takes it for a new version of PATH if PARENT_SHA256 is the
//       version it has
#include "envelope.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>

#include <cstdio>

using namespace sync_anything;

static int usage()
{
    std::fprintf(stderr, "usage: envelope header ENVELOPE.pdf\n"
                         "       envelope extract ENVELOPE.pdf OUT\n"
                         "       envelope wrap FILE PATH OUT.pdf [PARENT_SHA256 [DEVICE]]\n");
    return 2;
}

static bool readAll(const char *name, QByteArray *out)
{
    QFile f(QString::fromLocal8Bit(name));
    if (!f.open(QIODevice::ReadOnly)) {
        std::fprintf(stderr, "can't read %s\n", name);
        return false;
    }
    *out = f.readAll();
    return true;
}

static bool writeAll(const char *name, const QByteArray &data)
{
    QFile f(QString::fromLocal8Bit(name));
    if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size()) {
        std::fprintf(stderr, "can't write %s\n", name);
        return false;
    }
    return true;
}

int main(int argc, char **argv)
{
    if (argc < 3) return usage();
    const QByteArray command = argv[1];
    QByteArray in;
    QString error;
    if (command == "header" && argc == 3) {
        if (!readAll(argv[2], &in)) return 1;
        const auto h = readHeader(in, &error);
        if (!h) return std::fprintf(stderr, "%s\n", qPrintable(error)), 1;
        const QJsonObject o{ { "format", h->format }, { "path", h->path }, { "root", h->root }, { "sha256", h->sha256 }, { "size", h->size },
            { "parent", h->parent }, { "device", h->device }, { "modified", h->modified } };
        std::printf("%s", QJsonDocument(o).toJson().constData());
        return 0;
    }
    if (command == "extract" && argc == 4) {
        if (!readAll(argv[2], &in)) return 1;
        const auto e = decode(in, &error);
        if (!e) return std::fprintf(stderr, "%s\n", qPrintable(error)), 1;
        return writeAll(argv[3], e->file) ? 0 : 1;
    }
    if (command == "wrap" && argc >= 5 && argc <= 7) {
        if (!readAll(argv[2], &in)) return 1;
        Header h;
        h.path = QString::fromLocal8Bit(argv[3]);
        if (!isSafePath(h.path)) return std::fprintf(stderr, "PATH must be relative, without . or ..\n"), 1;
        h.parent = argc >= 6 ? QString::fromLatin1(argv[5]) : QString();
        h.device = argc >= 7 ? QString::fromLocal8Bit(argv[6]) : QString("computer");
        h.modified = QFileInfo(QString::fromLocal8Bit(argv[2])).lastModified().toMSecsSinceEpoch();
        return writeAll(argv[4], encode(in, h)) ? 0 : 1;
    }
    return usage();
}
