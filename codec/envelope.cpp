#include "envelope.h"

#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QtEndian>

namespace sync_anything {

namespace {

// The catalogue's keys for the header and the file's stream: second-class
// names, which PDF readers ignore
constexpr char HEADER_KEY[] = "/SyncAnythingHeader";
constexpr char FILE_KEY[] = "/SyncAnythingFile";

void fail(QString *error, const QString &message)
{
    if (error) *error = message;
}

// A PDF literal string's contents: ASCII only, with \, ( and ) escaped
QByteArray literal(const QString &text)
{
    QByteArray out;
    for (QChar c : text) {
        const ushort u = c.unicode();
        if (u == '\\' || u == '(' || u == ')') out += '\\';
        out += (u >= 0x20 && u < 0x7f) ? char(u) : '?';
    }
    return out;
}

// A text string in UTF-16BE, as a hex string, for names that aren't ASCII
QByteArray utf16Hex(const QString &text)
{
    QByteArray bytes("\xfe\xff", 2);
    for (QChar c : text) {
        bytes += char(c.unicode() >> 8);
        bytes += char(c.unicode() & 0xff);
    }
    return "<" + bytes.toHex() + ">";
}

QByteArray deflate(const QByteArray &data)
{
    // qCompress is zlib's format (FlateDecode's) behind a 4-byte size
    return qCompress(data, 9).mid(4);
}

std::optional<QByteArray> inflate(const QByteArray &zlib, qint64 size)
{
    if (size < 0 || size > 0x7fffffff - 4) return std::nullopt;
    QByteArray prefixed(4, '\0');
    qToBigEndian<quint32>(quint32(size), prefixed.data());
    prefixed += zlib;
    QByteArray out = qUncompress(prefixed);
    if (out.size() != size) return std::nullopt;
    return out;
}

QJsonObject toJson(const Header &h)
{
    return QJsonObject{
        { "format", h.format },
        { "path", h.path },
        { "root", h.root },
        { "sha256", h.sha256 },
        { "size", h.size },
        { "parent", h.parent },
        { "device", h.device },
        { "modified", h.modified },
    };
}

bool isSha256(const QString &s)
{
    if (s.size() != 64) return false;
    for (QChar c : s)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    return true;
}

// The object writer: numbered objects, then the xref table and trailer
class Writer {
public:
    Writer() { out = "%PDF-1.7\n%\xe2\xe3\xcf\xd3\n"; }

    int reserve() { offsets.append(-1); return int(offsets.size()); }

    void object(int num, const QByteArray &body)
    {
        offsets[num - 1] = out.size();
        out += QByteArray::number(num) + " 0 obj\n" + body + "\nendobj\n";
    }

    void stream(int num, QByteArray dict, const QByteArray &data)
    {
        dict.chop(2); // ">>"
        object(num, dict + " /Length " + QByteArray::number(data.size()) + " >>\nstream\n" + data + "\nendstream");
    }

    QByteArray finish(int root)
    {
        const qsizetype xref = out.size();
        out += "xref\n0 " + QByteArray::number(offsets.size() + 1) + "\n0000000000 65535 f \n";
        for (qsizetype offset : offsets)
            out += QByteArray::number(offset).rightJustified(10, '0') + " 00000 n \n";
        out += "trailer\n<< /Size " + QByteArray::number(offsets.size() + 1) + " /Root "
            + QByteArray::number(root) + " 0 R >>\nstartxref\n" + QByteArray::number(xref) + "\n%%EOF\n";
        return out;
    }

private:
    QByteArray out;
    QList<qsizetype> offsets;
};

// The reader: objects found through the xref table, as this writer lays
// them out (one section, no object streams)
class Reader {
public:
    explicit Reader(const QByteArray &pdf) : pdf(pdf) {}

    bool parseXref(QString *error)
    {
        const qsizetype start = pdf.lastIndexOf("startxref");
        if (start < 0) return fail(error, "no startxref"), false;
        bool ok = false;
        const qsizetype xref = token(start + 9).toLongLong(&ok);
        if (!ok || xref < 0 || xref >= pdf.size() || !pdf.mid(xref, 4).startsWith("xref"))
            return fail(error, "no xref table"), false;
        qsizetype pos = xref + 4;
        const int first = token(pos, &pos).toInt();
        const int count = token(pos, &pos).toInt(&ok);
        if (!ok || first != 0 || count <= 0 || count > 1000) return fail(error, "unexpected xref section"), false;
        while (pos < pdf.size() && isSpace(pdf[pos])) ++pos;
        for (int i = 0; i < count; ++i) {
            const QByteArray entry = pdf.mid(pos + qsizetype(i) * 20, 20);
            if (entry.size() != 20) return fail(error, "truncated xref table"), false;
            offsets.append(entry[17] == 'n' ? entry.left(10).toLongLong() : -1);
        }
        const qsizetype trailer = pdf.indexOf("trailer", pos);
        if (trailer < 0) return fail(error, "no trailer"), false;
        root = reference(pdf.mid(trailer, start - trailer), "/Root");
        if (root <= 0) return fail(error, "no catalogue"), false;
        return true;
    }

    // The dictionary of object num, up to its stream or its end
    QByteArray dictionary(int num, qsizetype *streamStart = nullptr) const
    {
        if (num <= 0 || num >= offsets.size() || offsets[num] < 0) return {};
        const QByteArray head = QByteArray::number(num) + " 0 obj";
        const qsizetype at = offsets[num];
        if (pdf.mid(at, head.size()) != head) return {};
        const qsizetype end = pdf.indexOf("endobj", at);
        const qsizetype stream = pdf.indexOf("stream", at);
        const qsizetype stop = (stream >= 0 && (end < 0 || stream < end)) ? stream : end;
        if (stop < 0) return {};
        if (streamStart && stop == stream) {
            qsizetype data = stream + 6;
            if (pdf.mid(data, 2) == "\r\n") data += 2;
            else if (data < pdf.size() && pdf[data] == '\n') data += 1;
            *streamStart = data;
        }
        return pdf.mid(at + head.size(), stop - at - head.size());
    }

    // Object num's stream data, raw (still encoded)
    std::optional<QByteArray> streamData(int num, QByteArray *dict) const
    {
        qsizetype start = -1;
        *dict = dictionary(num, &start);
        if (start < 0) return std::nullopt;
        bool ok = false;
        const qint64 length = token(*dict, "/Length").toLongLong(&ok);
        if (!ok || length < 0 || start + length > pdf.size()) return std::nullopt;
        return pdf.mid(start, length);
    }

    static bool isSpace(char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\f' || c == '\0'; }

    // The token after key in dict (a number, or a name)
    static QByteArray token(const QByteArray &dict, const char *key)
    {
        qsizetype at = 0;
        const qsizetype len = qsizetype(qstrlen(key));
        while ((at = dict.indexOf(key, at)) >= 0) {
            at += len;
            if (at >= dict.size() || isSpace(dict[at])) return tokenAt(dict, at, nullptr);
        }
        return {};
    }

    // The object number of the reference "N 0 R" after key in dict
    static int reference(const QByteArray &dict, const char *key)
    {
        qsizetype at = dict.indexOf(key);
        while (at >= 0) {
            at += qsizetype(qstrlen(key));
            if (at < dict.size() && isSpace(dict[at])) {
                qsizetype pos = at;
                bool ok = false;
                const int num = tokenAt(dict, pos, &pos).toInt(&ok);
                if (ok && tokenAt(dict, pos, &pos) == "0" && tokenAt(dict, pos, &pos) == "R") return num;
                return -1;
            }
            at = dict.indexOf(key, at);
        }
        return -1;
    }

    int root = -1;

private:
    QByteArray token(qsizetype pos, qsizetype *next = nullptr) const { return tokenAt(pdf, pos, next); }

    static QByteArray tokenAt(const QByteArray &s, qsizetype pos, qsizetype *next)
    {
        while (pos < s.size() && isSpace(s[pos])) ++pos;
        qsizetype end = pos;
        if (end < s.size() && s[end] == '/') ++end;
        while (end < s.size() && !isSpace(s[end]) && !QByteArray("/<>[]()").contains(s[end])) ++end;
        if (next) *next = end;
        return s.mid(pos, end - pos);
    }

    const QByteArray &pdf;
    QList<qsizetype> offsets;
};

std::optional<Header> parseHeader(const QByteArray &json, QString *error)
{
    QJsonParseError parse;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &parse);
    if (!doc.isObject()) return fail(error, "header: " + parse.errorString()), std::nullopt;
    const QJsonObject o = doc.object();
    Header h;
    h.format = o.value("format").toInt(0);
    h.path = o.value("path").toString();
    h.sha256 = o.value("sha256").toString();
    h.size = o.value("size").toInteger(-1);
    h.parent = o.value("parent").toString();
    h.root = o.value("root").toString();
    h.device = o.value("device").toString();
    h.modified = o.value("modified").toInteger(0);
    if (h.format < 1) return fail(error, "header: no format"), std::nullopt;
    if (h.format > FORMAT)
        return fail(error, QString("envelope format %1: update remarkable-sync-anything").arg(h.format)), std::nullopt;
    if (!isSafePath(h.path)) return fail(error, "header: unsafe path \"" + h.path + "\""), std::nullopt;
    if (!h.root.isEmpty() && (!isSafePath(h.root) || (h.path != h.root && !h.path.startsWith(h.root + '/'))))
        return fail(error, "header: bad root \"" + h.root + "\""), std::nullopt;
    if (!isSha256(h.sha256) || h.size < 0 || (!h.parent.isEmpty() && !isSha256(h.parent)))
        return fail(error, "header: bad hash or size"), std::nullopt;
    return h;
}

// The header and the raw (deflated) file of an envelope
struct Parts {
    Header header;
    QByteArray deflated;
};

std::optional<Parts> parts(const QByteArray &pdf, bool withFile, QString *error)
{
    if (!pdf.startsWith("%PDF-")) return fail(error, "not a PDF"), std::nullopt;
    Reader reader(pdf);
    if (!reader.parseXref(error)) return std::nullopt;
    const QByteArray catalogue = reader.dictionary(reader.root);
    const int headerNum = Reader::reference(catalogue, HEADER_KEY);
    const int fileNum = Reader::reference(catalogue, FILE_KEY);
    if (headerNum <= 0 || fileNum <= 0) return fail(error, "not a remarkable-sync-anything envelope"), std::nullopt;
    QByteArray dict;
    const auto json = reader.streamData(headerNum, &dict);
    if (!json) return fail(error, "unreadable header"), std::nullopt;
    auto header = parseHeader(*json, error);
    if (!header) return std::nullopt;
    Parts result{ *header, {} };
    if (withFile) {
        const auto data = reader.streamData(fileNum, &dict);
        if (!data || Reader::token(dict, "/Filter") != "/FlateDecode") return fail(error, "unreadable file"), std::nullopt;
        result.deflated = *data;
    }
    return result;
}

} // namespace

QString sha256(const QByteArray &data)
{
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

bool isSafePath(const QString &path)
{
    if (path.isEmpty() || path.startsWith('/') || path.contains('\\') || path.contains(QChar(0))) return false;
    for (const QString &part : path.split('/'))
        if (part.isEmpty() || part == "." || part == "..") return false;
    return true;
}

QByteArray encode(const QByteArray &file, Header header)
{
    header.format = FORMAT;
    header.sha256 = sha256(file);
    header.size = file.size();
    const QString name = header.path.section('/', -1);

    Writer w;
    const int catalogue = w.reserve(), pages = w.reserve(), page = w.reserve(), content = w.reserve(),
              font = w.reserve(), filespec = w.reserve(), embedded = w.reserve(), head = w.reserve();

    const QList<QString> lines{
        "This document holds a file synced by remarkable-sync-anything:",
        header.path,
        "",
        "Don't open it to write in it, rename it, move it or delete it:",
        "the tablets syncing it would see a changed or deleted file.",
        "",
        QString("Version %1, from %2.").arg(header.sha256.left(12), header.device),
    };
    QByteArray text = "BT /F1 11 Tf 14 TL 50 780 Td\n";
    for (const QString &line : lines) text += "(" + literal(line) + ") Tj T*\n";
    text += "ET";

    w.object(catalogue, "<< /Type /Catalog /Pages " + QByteArray::number(pages) + " 0 R"
        " /Names << /EmbeddedFiles << /Names [(" + literal(name) + ") " + QByteArray::number(filespec) + " 0 R] >> >>"
        " /PageMode /UseAttachments " + HEADER_KEY + " " + QByteArray::number(head) + " 0 R "
        + FILE_KEY + " " + QByteArray::number(embedded) + " 0 R >>");
    w.object(pages, "<< /Type /Pages /Kids [" + QByteArray::number(page) + " 0 R] /Count 1 >>");
    w.object(page, "<< /Type /Page /Parent " + QByteArray::number(pages) + " 0 R /MediaBox [0 0 595 842]"
        " /Resources << /Font << /F1 " + QByteArray::number(font) + " 0 R >> >> /Contents "
        + QByteArray::number(content) + " 0 R >>");
    w.stream(content, "<< >>", text);
    w.object(font, "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>");
    w.object(filespec, "<< /Type /Filespec /F (" + literal(name) + ") /UF " + utf16Hex(name)
        + " /EF << /F " + QByteArray::number(embedded) + " 0 R >> >>");
    w.stream(embedded, "<< /Type /EmbeddedFile /Filter /FlateDecode /Params << /Size "
        + QByteArray::number(file.size()) + " /CheckSum <"
        + QCryptographicHash::hash(file, QCryptographicHash::Md5).toHex() + "> >> >>", deflate(file));
    w.stream(head, "<< /Type /SyncAnythingHeader >>",
        QJsonDocument(toJson(header)).toJson(QJsonDocument::Compact));
    return w.finish(catalogue);
}

std::optional<Header> readHeader(const QByteArray &pdf, QString *error)
{
    const auto p = parts(pdf, false, error);
    if (!p) return std::nullopt;
    return p->header;
}

std::optional<Envelope> decode(const QByteArray &pdf, QString *error)
{
    const auto p = parts(pdf, true, error);
    if (!p) return std::nullopt;
    auto file = inflate(p->deflated, p->header.size);
    if (!file) return fail(error, "the file doesn't inflate to its size"), std::nullopt;
    if (sha256(*file) != p->header.sha256) return fail(error, "the file doesn't match its hash"), std::nullopt;
    return Envelope{ p->header, *file };
}

} // namespace sync_anything
