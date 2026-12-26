// The engine's tests: tablets sharing a fake cloud, each with an engine and
// a fake glue that answers later, as xochitl's library does.
#include "engine.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QMap>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
#include <QUuid>

#include <cstdio>
#include <memory>

using namespace sync_anything;

static int failures = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                      \
        }                                                                    \
    } while (0)

static QMap<QString, QByteArray> cloud; // the folder's documents

static void write(const QString &file, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(file).path());
    QFile f(file);
    if (f.open(QIODevice::WriteOnly)) f.write(data);
}

static QByteArray read(const QString &file)
{
    QFile f(file);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("<missing>");
}

struct Tablet {
    QTemporaryDir dir;
    QString home, xochitl;
    QStringList docs;
    std::unique_ptr<Engine> engine;
    QStringList messages;

    explicit Tablet(const QString &name, QStringList declared = { ".local/share/app" })
    {
        home = dir.path() + "/home";
        xochitl = home + "/.local/share/remarkable/xochitl";
        QDir().mkpath(xochitl);
        QString json = "{\"paths\": [";
        for (int i = 0; i < declared.size(); ++i) json += (i ? ",\"" : "\"") + declared[i] + "\"";
        if (!declared.isEmpty()) write(home + "/.config/remarkable-sync-anything/synced.d/test.json", (json + "]}").toUtf8());
        Config c;
        c.home = home;
        c.device = name;
        c.maxSize = 1 << 20;
        engine = std::make_unique<Engine>(c);
        Engine *e = engine.get();
        QObject::connect(e, &Engine::message, [this](const QString &m) { messages.append(m); });
        QObject::connect(e, &Engine::importRequested, e, [this, e](const QString &url) {
            QTimer::singleShot(0, e, [this, e, url] {
                const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
                const QByteArray pdf = read(QUrl(url).toLocalFile());
                write(xochitl + "/" + id + ".pdf", pdf);
                cloud.insert(id, pdf);
                docs.append(id);
                e->imported(id, QUrl(url).toString(QUrl::FullyEncoded));
                e->setRemote(docs);
            });
        });
        QObject::connect(e, &Engine::removeRequested, e, [this, e](const QStringList &ids) {
            QTimer::singleShot(0, e, [this, e, ids] {
                for (const QString &id : ids) {
                    QFile::remove(xochitl + "/" + id + ".pdf");
                    cloud.remove(id);
                    docs.removeAll(id);
                }
                e->removed(ids);
            });
        });
    }

    QString file(const QString &path) const { return home + "/" + path; }

    // The cloud's documents come down (or go), as xochitl's sync does
    void pull()
    {
        for (const QString &id : docs)
            if (!cloud.contains(id)) QFile::remove(xochitl + "/" + id + ".pdf");
        docs = cloud.keys();
        for (const QString &id : docs) write(xochitl + "/" + id + ".pdf", cloud[id]);
        engine->setRemote(docs);
    }

    // Reconciles, and lets the glue's answers in until it's idle
    void sync()
    {
        engine->sync();
        QElapsedTimer t;
        t.start();
        do QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        while ((engine->busy() || t.elapsed() < 30) && t.elapsed() < 5000);
    }

    int trashed(const QString &suffix) const
    {
        int n = 0;
        QDirIterator it(home + "/.local/share/remarkable-sync-anything/trash", QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
        while (it.hasNext())
            if (it.next().endsWith(suffix)) ++n;
        return n;
    }
};

static const QString X = ".local/share/app/x.txt";
static const QString Y = ".local/share/app/sub/y.txt";

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    // Nothing happens before the glue says what the cloud holds
    {
        Tablet a("a");
        write(a.file(X), "one");
        a.sync();
        CHECK(cloud.isEmpty());
    }

    Tablet a("a"), b("b"), c("c", {});

    // A new file goes up, and comes down on the other tablet
    write(a.file(X), "one");
    a.pull();
    a.sync();
    CHECK(cloud.size() == 1);
    b.pull();
    b.sync();
    CHECK(read(b.file(X)) == "one");
    CHECK(cloud.size() == 1);
    // a tablet declaring nothing writes nothing
    c.pull();
    c.sync();
    CHECK(!QFile::exists(c.file(X)));

    // A change replaces the envelope; the other tablet follows
    write(a.file(X), "two");
    a.pull();
    a.sync();
    CHECK(cloud.size() == 1);
    b.pull();
    b.sync();
    CHECK(read(b.file(X)) == "two");
    CHECK(b.trashed("x.txt") == 0); // unchanged locally: nothing to save

    // Files in subfolders, created on the receiving side
    write(b.file(Y), "why");
    b.pull();
    b.sync();
    a.pull();
    a.sync();
    CHECK(read(a.file(Y)) == "why");
    CHECK(cloud.size() == 2);

    // A deletion goes up; the other tablet moves its copy to the trash
    QFile::remove(b.file(Y));
    b.pull();
    b.sync();
    CHECK(cloud.size() == 1);
    a.pull();
    a.sync();
    CHECK(!QFile::exists(a.file(Y)));
    CHECK(a.trashed("y.txt") == 1);

    // Both change it: a conflict on the second, until resolved
    write(a.file(X), "a's");
    write(b.file(X), "b's");
    a.pull();
    a.sync();
    b.pull();
    b.sync();
    CHECK(b.engine->conflicts().size() == 1);
    CHECK(read(b.file(X)) == "b's");
    // still a conflict on the next round
    b.sync();
    CHECK(b.engine->conflicts().size() == 1);
    CHECK(b.engine->conflicts().value(0).toMap().value("cloudDevice") == "a");
    // keep local: b's goes up, a's is kept in b's trash
    b.engine->resolve(X, true);
    b.sync();
    CHECK(b.engine->conflicts().isEmpty());
    CHECK(cloud.size() == 1);
    CHECK(b.trashed("x.txt.from-cloud") == 1);
    a.pull();
    a.sync();
    CHECK(read(a.file(X)) == "b's");

    // Keep the cloud's: the local version goes to the trash
    write(a.file(X), "a again");
    write(b.file(X), "b again");
    a.pull();
    a.sync();
    b.pull();
    b.sync();
    CHECK(b.engine->conflicts().size() == 1);
    const int before = b.trashed("x.txt");
    b.engine->resolve(X, false);
    b.sync();
    CHECK(read(b.file(X)) == "a again");
    CHECK(b.trashed("x.txt") == before + 1);
    CHECK(cloud.size() == 1);

    // A first sync with identical files collapses; differing ones conflict
    {
        Tablet d("d");
        write(d.file(X), "a again");
        write(d.file(".local/share/app/z.txt"), "only d");
        d.pull();
        d.sync();
        CHECK(d.engine->conflicts().isEmpty());
        CHECK(cloud.size() == 2);
        Tablet e("e");
        write(e.file(X), "different");
        e.pull();
        e.sync();
        CHECK(e.engine->conflicts().size() == 1);
        CHECK(read(e.file(".local/share/app/z.txt")) == "only d");
    }

    // Too large: not synced, and not taken for deleted
    write(a.file(".local/share/app/big"), QByteArray(2 << 20, 'b'));
    a.pull();
    a.sync();
    CHECK(cloud.size() == 2);
    CHECK(a.messages.join("\n").contains("larger than"));

    // Internal and unsafe declarations are refused
    {
        Tablet f("f", { ".local/share/remarkable", "../etc", ".config/remarkable-sync-anything/x", "ok" });
        f.pull();
        f.sync();
        CHECK(f.engine->declared() == QStringList{ "ok" });
    }

    // A PDF not downloaded yet: the engine waits, and deletes nothing
    {
        Tablet g("g");
        g.pull();
        g.sync();
        CHECK(read(g.file(X)) == "a again");
        g.docs.append("not-downloaded");
        g.engine->setRemote(g.docs);
        QFile::remove(g.xochitl + "/" + cloud.firstKey() + ".pdf");
        g.engine->setRemote(g.docs);
        g.sync();
        CHECK(QFile::exists(g.file(X)));
        CHECK(g.trashed("x.txt") == 0);
    }

    // A changed file is noticed by itself, without a sync() call
    {
        Tablet w("w");
        const QString W = ".local/share/app/watched.txt";
        write(w.file(W), "first");
        w.pull();
        w.sync();
        const int n = cloud.size();
        write(w.file(W), "changed, and watched");
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < 4000) QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        bool found = false;
        for (const QByteArray &pdf : std::as_const(cloud)) {
            const auto e = decode(pdf);
            if (e && e->file == "changed, and watched") found = true;
        }
        CHECK(found);
        CHECK(cloud.size() == n);
        if (!found) std::fprintf(stderr, "  messages: %s\n", qPrintable(w.messages.join(" | ")));
    }

    // The cloud folders, from xochitl's metadata, oldest first
    {
        Tablet h("h");
        auto meta = [&](const QString &id, const QString &json) { write(h.xochitl + "/" + id + ".metadata", json.toUtf8()); };
        meta("new", R"({"type": "CollectionType", "visibleName": "remarkable-sync-anything", "parent": "", "createdTime": "200"})");
        meta("old", R"({"type": "CollectionType", "visibleName": "remarkable-sync-anything", "parent": "", "createdTime": "100"})");
        meta("nested", R"({"type": "CollectionType", "visibleName": "remarkable-sync-anything", "parent": "old", "createdTime": "1"})");
        meta("trashed", R"({"type": "CollectionType", "visibleName": "remarkable-sync-anything", "parent": "trash", "createdTime": "1"})");
        meta("doc", R"({"type": "DocumentType", "visibleName": "remarkable-sync-anything", "parent": "", "createdTime": "1"})");
        CHECK(h.engine->folders() == (QStringList{ "old", "new" }));
    }

    std::printf(failures ? "%d failure(s)\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
