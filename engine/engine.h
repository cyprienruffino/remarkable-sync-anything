// The engine: keeps the declared files and the envelopes in the cloud
// folder in step, as the planner says.
//
// It runs in xochitl, and does the file work itself; the library's work
// (importing a PDF, removing documents, listing the cloud folder) is done
// by a QML glue around it, which holds xochitl's library objects:
//
//  - the glue calls setRemote() with the folder's documents whenever they
//    change;
//  - the engine emits importRequested() and removeRequested(), and the glue
//    answers with imported() / importFailed() and removed();
//  - conflicts are listed in `conflicts`, and the glue calls resolve().
#pragma once

#include "planner.h"

#include <QElapsedTimer>
#include <QFileSystemWatcher>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QVariantList>

namespace sync_anything {

struct Config {
    QString home = "/home/root";
    // Declarations: JSON files of the form {"paths": ["relative/path", ...]}
    QString declarations;
    QString stateDir;
    QString trashDir;
    // Where xochitl keeps the documents' files
    QString xochitlDir;
    QString device;
    // Larger files aren't synced
    qint64 maxSize = 32 << 20;
    // Trash entries older than this are deleted
    int trashDays = 30;

    // The paths below home, and the device's name, filled in where empty
    Config resolved() const;
};

class Engine : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList conflicts READ conflicts NOTIFY conflictsChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QStringList declared READ declared NOTIFY declaredChanged)
    Q_PROPERTY(QString folderName READ folderName CONSTANT)
    Q_PROPERTY(QString documentPrefix READ documentPrefix CONSTANT)
    Q_PROPERTY(QStringList userDeclared READ userDeclared NOTIFY declaredChanged)
    Q_PROPERTY(QStringList log READ log NOTIFY logChanged)
    Q_PROPERTY(QStringList offered READ offered NOTIFY offeredChanged)
    Q_PROPERTY(qint64 lastSync READ lastSync NOTIFY logChanged)

public:
    explicit Engine(const Config &config, QObject *parent = nullptr);

    // Each: {path, localSize, localModified (ms), cloudDevice, cloudModified (ms)}
    QVariantList conflicts() const;
    bool busy() const;
    QStringList declared() const { return m_roots; }
    QString folderName() const { return FOLDER; }
    QString documentPrefix() const { return QString::fromUtf8(DOCUMENT_PREFIX); }
    QStringList userDeclared() const { return m_userRoots; }
    QStringList log() const { return m_log; }
    // What other tablets sync and this one doesn't: their declared paths
    // (or, from envelopes without one, the files)
    QStringList offered() const { return m_offered; }
    qint64 lastSync() const { return m_lastSync; }

    // The glue's side
    Q_INVOKABLE void setRemote(const QStringList &docIds);
    Q_INVOKABLE void imported(const QString &docId, const QString &sourceUrl);
    Q_INVOKABLE void importFailed(const QString &sourceUrl, const QString &reason);
    Q_INVOKABLE void removed(const QStringList &docIds);
    Q_INVOKABLE void resolve(const QString &path, bool keepLocal);
    // Reconciles now (as soon as the work under way is done)
    Q_INVOKABLE void sync();
    // The cloud folders: folders named FOLDER at the library's root, from
    // xochitl's metadata, oldest first (two tablets may each have made one)
    Q_INVOKABLE QStringList folders() const;

    // The app's side. declare and undeclare change the user's declarations
    // (synced.d/user.json), and return an error, or "".
    Q_INVOKABLE QString declare(const QString &path);
    Q_INVOKABLE QString undeclare(const QString &path);
    // Whether path may be synced
    Q_INVOKABLE bool canDeclare(const QString &path) const;
    // A folder's entries, for picking paths: [{name, path, isDir, syncable}]
    Q_INVOKABLE QVariantList listDirectory(const QString &path) const;
    // The trash, newest first: [{file, path, when (ms), fromCloud}]
    Q_INVOKABLE QVariantList trashEntries() const;
    // Puts a trashed file back (the file there, if any, goes to the trash)
    Q_INVOKABLE QString restore(const QString &trashFile);

    static constexpr char FOLDER[] = "remarkable-sync-anything";
    // Envelopes' names start with it (xochitl's views hide them by it)
    static constexpr char DOCUMENT_PREFIX[] = "\u21c5 ";

signals:
    void importRequested(const QString &fileUrl);
    void removeRequested(const QStringList &docIds);
    void conflictsChanged();
    void busyChanged();
    void declaredChanged();
    void message(const QString &text);
    void logChanged();
    void offeredChanged();

private:
    struct Upload {
        QString path;
        QString sha256;
        QString file;
        QList<QString> removeDocs;
        QList<RemoteEnvelope> save;
    };

    void reconcile();
    QHash<QString, Upload>::iterator findUpload(const QString &url);
    void loadDeclarations();
    bool covered(const QString &path) const;
    QHash<QString, LocalFile> scanLocal();
    QHash<QString, QList<RemoteEnvelope>> readRemote(bool *waiting);
    void apply(const PathInput &input, const Plan &plan);
    bool writeLocal(const QString &path, const QByteArray &data);
    void trash(const QString &path, const QByteArray *cloudData = nullptr);
    void purgeTrash();
    void requestRemoval(const QList<QString> &docIds, const QList<RemoteEnvelope> &save);
    void flushRemovals();
    void watch();
    void finishStep();
    void loadState();
    void saveState();
    QString absolute(const QString &path) const;
    QString validDeclaration(const QString &path) const;
    QString writeUserDeclarations(const QStringList &paths);

    Config m_config;
    QStringList m_roots;
    QStringList m_userRoots;
    QStringList m_log;
    QStringList m_offered;
    qint64 m_lastSync = 0;
    QStringList m_remote;
    bool m_remoteKnown = false;
    // Envelope headers by document (a document's PDF never changes)
    QHash<QString, std::optional<Header>> m_headers;
    // The state: last synced versions, the local hash cache, resolutions
    QJsonObject m_files;
    QJsonObject m_resolutions;
    QHash<QString, Plan> m_conflicts;
    QHash<QString, PathInput> m_conflictInputs;
    QHash<QString, Upload> m_uploads; // by file URL
    QSet<QString> m_removing;
    QStringList m_toRemove;
    QSet<QString> m_tooLarge;
    // Paths just uploaded, until the folder's next listing (which has the
    // new envelope), with when
    QHash<QString, QElapsedTimer> m_uploaded;
    int m_counter = 0;
    bool m_dirty = false;
    QElapsedTimer m_busySince;
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
    QTimer m_periodic;
    QString m_trashStamp;
};

} // namespace sync_anything
