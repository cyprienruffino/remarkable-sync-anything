// The planner: what to do with one synced path, given the local file, the
// envelopes in the cloud folder, and the version both last agreed on.
//
// It is a pure function: the engine gathers its inputs and carries its
// plan out. The rules, with L the local file's hash, R the cloud's and B
// the last synced one:
//
//  - L = R: in sync.
//  - Only L changed (R = B, or no R and no B): upload L.
//  - Only R changed (L = B, or no L and no B): download R.
//  - L deleted, R = B: delete the envelope. R deleted, L = B: move the
//    local file to the trash.
//  - A deletion on one side and a change on the other: the change wins
//    (nothing is lost).
//  - Both changed: a conflict, until the user picks a side.
//
// Envelopes besides the kept one are removed; those holding a version
// that nothing else keeps (neither L, nor B, nor the kept one) are saved
// to the local trash first.
#pragma once

#include "envelope.h"

#include <QList>
#include <QString>

#include <optional>

namespace sync_anything {

struct LocalFile {
    QString sha256;
    qint64 size = 0;
};

struct RemoteEnvelope {
    QString docId;
    Header header;
};

// A choice the user made for a conflict, for these two versions only
struct Resolution {
    QString localSha;
    QString cloudSha;
    bool keepLocal = false;
};

struct PathInput {
    QString path;
    std::optional<LocalFile> local;
    std::optional<QString> base;
    QList<RemoteEnvelope> remotes;
    std::optional<Resolution> resolution;
};

struct Plan {
    enum Action {
        InSync,       // nothing to transfer; base becomes newBase
        Upload,       // envelope the local file, with parent uploadParent
        Download,     // write `download`'s file locally
        RemoveRemote, // the local file was deleted: remove all envelopes
        TrashLocal,   // the cloud deleted it: move the local file to the trash
        Forget,       // gone on both sides: forget the base
        Conflict,     // ask the user: local, or `download`
    } action = InSync;

    // InSync: the new base. Upload: the envelope's parent.
    QString newBase;
    QString uploadParent;
    // Download and Conflict: the cloud version
    std::optional<RemoteEnvelope> download;
    // Download: the local file differs from the base, so it goes to the
    // trash before it is overwritten
    bool trashLocalFirst = false;
    // Envelopes to remove once the action is done, and those of them to
    // save to the trash first
    QList<QString> removeDocs;
    QList<RemoteEnvelope> saveBeforeRemove;
};

Plan plan(const PathInput &input);

} // namespace sync_anything
