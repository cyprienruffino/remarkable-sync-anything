// The codec's tests: round trips, damaged and foreign PDFs, unsafe headers.
// With an argument, also writes a sample envelope there (for checks with
// other PDF readers).
#include "envelope.h"

#include <QFile>
#include <QRandomGenerator>

#include <cstdio>

using namespace sync_anything;

static int failures = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                      \
        }                                                                    \
    } while (0)

static QByteArray randomBytes(qsizetype n)
{
    QByteArray b(n, '\0');
    for (qsizetype i = 0; i < n; ++i) b[i] = char(QRandomGenerator::global()->bounded(256));
    return b;
}

static Header sample(const QString &path)
{
    Header h;
    h.path = path;
    h.device = "test-device";
    h.modified = 1798309432566;
    return h;
}

static void roundTrip(const QByteArray &file, const QString &path)
{
    const QByteArray pdf = encode(file, sample(path));
    QString error;
    const auto e = decode(pdf, &error);
    CHECK(e.has_value());
    if (!e) { std::fprintf(stderr, "  %s\n", qPrintable(error)); return; }
    CHECK(e->file == file);
    CHECK(e->header.path == path);
    CHECK(e->header.sha256 == sha256(file));
    CHECK(e->header.size == file.size());
    CHECK(e->header.device == "test-device");
    CHECK(e->header.modified == 1798309432566);
    CHECK(e->header.parent.isEmpty());
    const auto h = readHeader(pdf);
    CHECK(h && h->sha256 == e->header.sha256);
}

int main(int argc, char **argv)
{
    // Round trips: empty, text, binary, compressible, large; odd names
    roundTrip({}, "empty");
    roundTrip("hello\n", ".local/share/rescore/scores/bach.json");
    roundTrip(randomBytes(200000), "a/b/random.bin");
    roundTrip(QByteArray(5 << 20, 'x'), "big");
    roundTrip(randomBytes(3000), QString::fromUtf8("partitions/Für Elise (op. 59) é.pdf"));

    // A parent is kept, and the header's hash and size come from the file
    {
        Header h = sample("f");
        h.parent = sha256("old");
        h.sha256 = sha256("wrong");
        h.size = 99;
        const auto e = decode(encode("new", h));
        CHECK(e && e->header.parent == sha256("old") && e->header.sha256 == sha256("new") && e->header.size == 3);
    }

    // The root: kept; refused when unsafe or not holding the path
    {
        Header h = sample("a/b/c.txt");
        h.root = "a/b";
        auto e = decode(encode("x", h));
        CHECK(e && e->header.root == "a/b");
        for (const char *bad : { "../a", "a/bb", "x", "/a" }) {
            h.root = bad;
            CHECK(!decode(encode("x", h)));
        }
        h.root = "a/b/c.txt";
        CHECK(decode(encode("x", h)).has_value());
    }

    // Unsafe paths: encoded (the writer trusts its caller), refused on reading
    for (const char *path : { "", "/etc/passwd", "../x", "a/../../x", "a//b", "./a", "a/.", "a\\b" }) {
        QString error;
        CHECK(!decode(encode("x", sample(path)), &error));
        CHECK(error.contains("unsafe path"));
    }
    CHECK(isSafePath(".config/x") && isSafePath("a..b/c..") && !isSafePath("a/"));

    // A changed byte in the file: refused, whether it breaks zlib or not
    {
        const QByteArray file = randomBytes(10000);
        QByteArray pdf = encode(file, sample("f"));
        const qsizetype at = pdf.indexOf("stream\n", pdf.indexOf("/EmbeddedFile")) + 7 + 5000;
        pdf[at] = char(pdf[at] ^ 0x01);
        CHECK(!decode(pdf));
        CHECK(readHeader(pdf).has_value()); // the header alone is still readable
    }
    // A header that lies about the hash
    {
        QByteArray pdf = encode("abc", sample("f"));
        const QByteArray real = sha256("abc").toLatin1();
        QByteArray fake = real;
        fake[0] = fake[0] == '0' ? '1' : '0';
        pdf.replace(real, fake);
        QString error;
        CHECK(!decode(pdf, &error) && error.contains("hash"));
    }
    // A later format
    {
        QByteArray pdf = encode("abc", sample("f"));
        pdf.replace("\"format\":1", "\"format\":9");
        QString error;
        CHECK(!decode(pdf, &error) && error.contains("update"));
    }
    // Truncated, foreign and empty input
    {
        const QByteArray pdf = encode(randomBytes(1000), sample("f"));
        for (qsizetype n : { qsizetype(0), qsizetype(10), pdf.size() / 2, pdf.size() - 30 }) CHECK(!decode(pdf.left(n)));
        CHECK(!decode("%PDF-1.4\n1 0 obj << /Type /Catalog >> endobj\ntrailer << /Root 1 0 R >>\nstartxref\n9\n%%EOF"));
        CHECK(!decode("not a pdf"));
        QString error;
        QFile own(QString::fromUtf8(__FILE__));
        CHECK(own.open(QIODevice::ReadOnly) && !decode(own.readAll(), &error));
    }

    if (argc > 1) {
        QFile out(QString::fromLocal8Bit(argv[1]));
        if (out.open(QIODevice::WriteOnly)) out.write(encode(QByteArray("sample payload\n").repeated(1000), sample("dir/sample.txt")));
    }

    std::printf(failures ? "%d failure(s)\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
