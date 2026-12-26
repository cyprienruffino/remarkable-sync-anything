// The planner's tests: one per rule, and the multi-envelope cases.
#include "planner.h"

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

static QString h(char c) { return QString(64, QChar(c)); }

static RemoteEnvelope env(const QString &doc, char sha, qint64 modified = 1, char parent = 0)
{
    RemoteEnvelope r;
    r.docId = doc;
    r.header.path = "f";
    r.header.sha256 = h(sha);
    r.header.parent = parent ? h(parent) : QString();
    r.header.modified = modified;
    return r;
}

static PathInput in(char local, char base, QList<RemoteEnvelope> remotes)
{
    PathInput i;
    i.path = "f";
    if (local) i.local = LocalFile{ h(local), 1 };
    if (base) i.base = h(base);
    i.remotes = remotes;
    return i;
}

static bool removes(const Plan &p, QList<QString> docs)
{
    QList<QString> a = p.removeDocs, b = docs;
    std::sort(a.begin(), a.end());
    std::sort(b.begin(), b.end());
    return a == b;
}

static bool saves(const Plan &p, QList<QString> docs)
{
    QList<QString> a, b = docs;
    for (const auto &r : p.saveBeforeRemove) a.append(r.docId);
    std::sort(a.begin(), a.end());
    std::sort(b.begin(), b.end());
    return a == b;
}

int main()
{
    // In sync, first sync of identical files included
    {
        Plan p = plan(in('a', 'a', { env("d1", 'a') }));
        CHECK(p.action == Plan::InSync && p.newBase == h('a') && p.removeDocs.isEmpty());
        p = plan(in('a', 0, { env("d1", 'a') }));
        CHECK(p.action == Plan::InSync && p.newBase == h('a'));
        // duplicates of the same version are removed, the newest kept
        p = plan(in('a', 'a', { env("d1", 'a', 1), env("d2", 'a', 5) }));
        CHECK(p.action == Plan::InSync && removes(p, { "d1" }) && p.saveBeforeRemove.isEmpty());
    }
    // New on one side
    {
        Plan p = plan(in('a', 0, {}));
        CHECK(p.action == Plan::Upload && p.uploadParent.isEmpty() && p.removeDocs.isEmpty());
        p = plan(in(0, 0, { env("d1", 'a') }));
        CHECK(p.action == Plan::Download && p.download->docId == "d1" && p.newBase == h('a') && !p.trashLocalFirst);
    }
    // Changed on one side
    {
        Plan p = plan(in('b', 'a', { env("d1", 'a') }));
        CHECK(p.action == Plan::Upload && p.uploadParent == h('a') && removes(p, { "d1" }) && p.saveBeforeRemove.isEmpty());
        p = plan(in('a', 'a', { env("d2", 'b', 2, 'a') }));
        CHECK(p.action == Plan::Download && p.download->docId == "d2" && !p.trashLocalFirst);
        // the writer's removal of the old envelope hasn't synced yet
        p = plan(in('a', 'a', { env("d1", 'a', 1), env("d2", 'b', 2, 'a') }));
        CHECK(p.action == Plan::Download && p.download->docId == "d2" && removes(p, { "d1" }) && p.saveBeforeRemove.isEmpty());
        // our own upload, before its old envelope was removed
        p = plan(in('b', 'a', { env("d1", 'a', 1), env("d2", 'b', 2, 'a') }));
        CHECK(p.action == Plan::InSync && p.newBase == h('b') && removes(p, { "d1" }));
    }
    // Deleted on one side
    {
        Plan p = plan(in(0, 'a', { env("d1", 'a') }));
        CHECK(p.action == Plan::RemoveRemote && removes(p, { "d1" }) && p.saveBeforeRemove.isEmpty());
        p = plan(in('a', 'a', {}));
        CHECK(p.action == Plan::TrashLocal);
        p = plan(in(0, 'a', {}));
        CHECK(p.action == Plan::Forget);
        p = plan(in(0, 0, {}));
        CHECK(p.action == Plan::Forget);
    }
    // Deleted on one side, changed on the other: the change wins
    {
        Plan p = plan(in('b', 'a', {}));
        CHECK(p.action == Plan::Upload && p.uploadParent.isEmpty());
        p = plan(in(0, 'a', { env("d2", 'b', 2, 'a') }));
        CHECK(p.action == Plan::Download && p.download->docId == "d2");
    }
    // Both changed: a conflict, also on a differing first sync
    {
        Plan p = plan(in('b', 'a', { env("d2", 'c', 2, 'a') }));
        CHECK(p.action == Plan::Conflict && p.download->docId == "d2" && p.removeDocs.isEmpty());
        p = plan(in('b', 0, { env("d2", 'c') }));
        CHECK(p.action == Plan::Conflict && p.download->docId == "d2");
    }
    // Resolutions, for those two versions only
    {
        PathInput i = in('b', 'a', { env("d2", 'c', 2, 'a') });
        i.resolution = Resolution{ h('b'), h('c'), true };
        Plan p = plan(i);
        // keep local: upload, and the cloud's version goes to the trash
        CHECK(p.action == Plan::Upload && p.uploadParent == h('c') && removes(p, { "d2" }) && saves(p, { "d2" }));
        i.resolution->keepLocal = false;
        p = plan(i);
        CHECK(p.action == Plan::Download && p.download->docId == "d2" && p.trashLocalFirst && p.removeDocs.isEmpty());
        // a resolution for other versions doesn't apply
        i.resolution = Resolution{ h('b'), h('d'), true };
        CHECK(plan(i).action == Plan::Conflict);
    }
    // Two tablets changed it concurrently, both uploaded
    {
        // we wrote b (local b), the other tablet c: a conflict with c
        Plan p = plan(in('b', 'a', { env("d1", 'a', 1), env("d2", 'b', 2, 'a'), env("d3", 'c', 3, 'a') }));
        CHECK(p.action == Plan::Conflict && p.download->docId == "d3");
        p = plan(in('b', 'a', { env("d2", 'b', 3, 'a'), env("d3", 'c', 2, 'a') }));
        CHECK(p.action == Plan::Conflict && p.download->docId == "d3");
        // unchanged here, two cloud versions: still the user's choice, the
        // version not picked saved to the trash
        PathInput i = in('a', 'a', { env("d2", 'b', 2, 'a'), env("d3", 'c', 3, 'a') });
        p = plan(i);
        CHECK(p.action == Plan::Conflict && p.download->docId == "d3");
        i.resolution = Resolution{ h('a'), h('c'), false };
        p = plan(i);
        CHECK(p.action == Plan::Download && p.download->docId == "d3" && removes(p, { "d2" }) && saves(p, { "d2" }));
        // deleted here meanwhile: the newest cloud version comes back, the
        // other one kept in the trash
        p = plan(in(0, 'a', { env("d2", 'b', 2, 'a'), env("d3", 'c', 3, 'a') }));
        CHECK(p.action == Plan::Download && p.download->docId == "d3" && saves(p, { "d2" }));
    }

    std::printf(failures ? "%d failure(s)\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
