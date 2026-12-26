#include "planner.h"

#include <QSet>

#include <algorithm>

namespace sync_anything {

namespace {

// The newest envelope of each version, newest first
QList<RemoteEnvelope> versions(const QList<RemoteEnvelope> &remotes)
{
    QList<RemoteEnvelope> out;
    for (const RemoteEnvelope &r : remotes) {
        auto same = std::find_if(out.begin(), out.end(),
            [&](const RemoteEnvelope &o) { return o.header.sha256 == r.header.sha256; });
        if (same == out.end()) out.append(r);
        else if (r.header.modified > same->header.modified) *same = r;
    }
    std::stable_sort(out.begin(), out.end(), [](const RemoteEnvelope &a, const RemoteEnvelope &b) {
        return a.header.modified > b.header.modified;
    });
    return out;
}

// Removes every envelope but `keep`, saving the versions nothing else keeps
void removeOthers(Plan &p, const PathInput &in, const QString &keepDoc, const QSet<QString> &kept)
{
    QSet<QString> saved;
    for (const RemoteEnvelope &r : in.remotes) {
        if (r.docId == keepDoc) continue;
        p.removeDocs.append(r.docId);
        const QString &sha = r.header.sha256;
        if (!kept.contains(sha) && !saved.contains(sha)) {
            saved.insert(sha);
            p.saveBeforeRemove.append(r);
        }
    }
}

} // namespace

Plan plan(const PathInput &in)
{
    Plan p;
    const QString L = in.local ? in.local->sha256 : QString();
    const QString B = in.base.value_or(QString());

    // The cloud's version: the one that differs from the base, if any
    const QList<RemoteEnvelope> all = versions(in.remotes);
    QList<RemoteEnvelope> changed;
    std::optional<RemoteEnvelope> atBase;
    for (const RemoteEnvelope &r : all) {
        if (in.base && r.header.sha256 == B) atBase = r;
        else changed.append(r);
    }
    std::optional<RemoteEnvelope> R;
    // Two versions changed in the cloud concurrently: the user decides
    bool concurrent = false;
    if (changed.size() == 1) R = changed.first();
    else if (changed.isEmpty()) R = atBase;
    else {
        concurrent = true;
        auto other = std::find_if(changed.begin(), changed.end(),
            [&](const RemoteEnvelope &r) { return r.header.sha256 != L; });
        R = *other;
    }
    const QString Rsha = R ? R->header.sha256 : QString();

    QSet<QString> kept;
    if (!L.isEmpty()) kept.insert(L);
    if (in.base) kept.insert(B);

    auto upload = [&](const QString &parent) {
        p.action = Plan::Upload;
        p.uploadParent = parent;
        removeOthers(p, in, QString(), kept);
    };
    auto download = [&](bool trashFirst) {
        p.action = Plan::Download;
        p.download = R;
        p.trashLocalFirst = trashFirst;
        p.newBase = Rsha;
        kept.insert(Rsha);
        removeOthers(p, in, R->docId, kept);
    };

    if (in.local && R && L == Rsha && !concurrent) {
        p.action = Plan::InSync;
        p.newBase = L;
        kept.insert(Rsha);
        removeOthers(p, in, R->docId, kept);
    } else if (!in.local && !R) {
        p.action = Plan::Forget;
    } else if (in.local && !R) {
        // New here, or deleted in the cloud: deleted and unchanged here
        // goes to the trash, else (re)uploaded
        if (in.base && L == B) p.action = Plan::TrashLocal;
        else upload(QString());
    } else if (!in.local && R) {
        // New in the cloud, or deleted here: deleted and unchanged in the
        // cloud is removed there, else (re)downloaded
        if (in.base && Rsha == B && !concurrent) {
            p.action = Plan::RemoveRemote;
            removeOthers(p, in, QString(), kept);
        } else download(false);
    } else if (!concurrent && in.base && Rsha == B) {
        upload(B);
    } else if (!concurrent && in.base && L == B) {
        download(false);
    } else if (in.resolution && in.resolution->localSha == L && in.resolution->cloudSha == Rsha) {
        if (in.resolution->keepLocal) upload(Rsha);
        else download(true);
    } else {
        p.action = Plan::Conflict;
        p.download = R;
    }
    return p;
}

} // namespace sync_anything
