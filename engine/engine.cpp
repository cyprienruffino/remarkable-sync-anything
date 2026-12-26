#include "engine.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QRegularExpression>
#include <QUrl>

namespace sync_anything {

namespace {

constexpr int DEBOUNCE_MS = 2000;
constexpr int PERIOD_MS = 10 * 60 * 1000;
constexpr int RETRY_MS = 10 * 1000;
// The glue's answers come within seconds; past this, they're given up on
constexpr int STUCK_MS = 2 * 60 * 1000;
// How long a just-uploaded version may be missing from the folder's listing
constexpr int LISTING_MS = 2 * 60 * 1000;
constexpr char STAMP[] = "yyyyMMdd-HHmmss";

// Paths never synced: xochitl's documents and this engine's own files
const QStringList INTERNAL = {
    ".local/share/remarkable",
    ".local/share/remarkable-sync-anything",
    ".local/state/remarkable-sync-anything",
    ".config/remarkable-sync-anything",
};
// Nor what belongs to one tablet: its keys, xochitl's settings (its cloud
// tokens), the Nix store, caches
const QStringList PER_DEVICE = {
    ".ssh",
    ".dropbear",
    ".config/remarkable",
    "nix",
    ".nix-profile",
    ".local/state/nix",
    ".local/state/home-manager",
    ".cache",
};

bool within(const QString &path, const QString &root)
{
    return path == root || path.startsWith(root + '/');
}

std::optional<QByteArray> readFile(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return std::nullopt;
    return f.readAll();
}

} // namespace

Config Config::resolved() const
{
    Config c = *this;
    if (c.declarations.isEmpty()) c.declarations = c.home + "/.config/remarkable-sync-anything/synced.d";
    if (c.stateDir.isEmpty()) c.stateDir = c.home + "/.local/state/remarkable-sync-anything";
    if (c.trashDir.isEmpty()) c.trashDir = c.home + "/.local/share/remarkable-sync-anything/trash";
    if (c.xochitlDir.isEmpty()) c.xochitlDir = c.home + "/.local/share/remarkable/xochitl";
    if (c.device.isEmpty()) {
        const auto name = readFile("/etc/hostname");
        c.device = name ? QString::fromUtf8(*name).trimmed() : QString("reMarkable");
    }
    return c;
}

Engine::Engine(const Config &config, QObject *parent)
    : QObject(parent), m_config(config.resolved())
{
    loadState();
    purgeTrash();
    // Nothing is being uploaded yet: what's in the outbox is left over
    QDir(m_config.stateDir + "/outbox").removeRecursively();
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(DEBOUNCE_MS);
    connect(&m_debounce, &QTimer::timeout, this, &Engine::reconcile);
    m_periodic.setInterval(PERIOD_MS);
    connect(&m_periodic, &QTimer::timeout, this, &Engine::reconcile);
    m_periodic.start();
    // The last messages, for the app
    connect(this, &Engine::message, this, [this](const QString &text) {
        m_log.prepend(QDateTime::currentDateTime().toString("HH:mm ") + text);
        while (m_log.size() > 50) m_log.removeLast();
        emit logChanged();
    });
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, &m_debounce, qOverload<>(&QTimer::start));
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, &m_debounce, qOverload<>(&QTimer::start));
}

bool Engine::busy() const
{
    return !m_uploads.isEmpty() || !m_removing.isEmpty();
}

QVariantList Engine::conflicts() const
{
    QVariantList out;
    QStringList paths = m_conflicts.keys();
    paths.sort();
    for (const QString &path : paths) {
        const Plan &p = m_conflicts[path];
        const PathInput &in = m_conflictInputs[path];
        out.append(QVariantMap{
            { "path", path },
            { "localSize", in.local ? in.local->size : 0 },
            { "localModified", QFileInfo(absolute(path)).lastModified().toMSecsSinceEpoch() },
            { "cloudSize", p.download->header.size },
            { "cloudDevice", p.download->header.device },
            { "cloudModified", p.download->header.modified },
        });
    }
    return out;
}

void Engine::setRemote(const QStringList &docIds)
{
    m_remote = docIds;
    m_remoteKnown = true;
    m_uploaded.clear();
    m_debounce.start();
}

void Engine::sync()
{
    m_debounce.stop();
    reconcile();
}

// The upload of a file URL, however the URL is spelled (xochitl's are encoded)
QHash<QString, Engine::Upload>::iterator Engine::findUpload(const QString &url)
{
    const QString file = QUrl(url).toLocalFile();
    for (auto it = m_uploads.begin(); it != m_uploads.end(); ++it)
        if (it->file == file) return it;
    return m_uploads.end();
}

void Engine::imported(const QString &docId, const QString &sourceUrl)
{
    const auto it = findUpload(sourceUrl);
    if (it == m_uploads.end()) return;
    const Upload up = *it;
    m_uploads.erase(it);
    QFile::remove(up.file);
    QDir().rmdir(QFileInfo(up.file).path());
    QElapsedTimer since;
    since.start();
    m_uploaded.insert(up.path, since);
    QJsonObject entry = m_files.value(up.path).toObject();
    entry["base"] = up.sha256;
    m_files[up.path] = entry;
    m_resolutions.remove(up.path);
    emit message(QString("Uploaded %1").arg(up.path));
    Q_UNUSED(docId);
    // The cloud has the new version: the old ones can go
    requestRemoval(up.removeDocs, up.save);
    flushRemovals();
    saveState();
    finishStep();
}

void Engine::importFailed(const QString &sourceUrl, const QString &reason)
{
    const auto it = findUpload(sourceUrl);
    if (it == m_uploads.end()) return;
    emit message(QString("Couldn't upload %1: %2").arg(it->path, reason));
    QFile::remove(it->file);
    QDir().rmdir(QFileInfo(it->file).path());
    m_uploads.erase(it);
    finishStep();
}

void Engine::removed(const QStringList &docIds)
{
    for (const QString &id : docIds) {
        m_removing.remove(id);
        m_headers.remove(id);
        m_remote.removeAll(id);
    }
    finishStep();
}

void Engine::resolve(const QString &path, bool keepLocal)
{
    const auto it = m_conflicts.find(path);
    if (it == m_conflicts.end()) return;
    const PathInput &in = m_conflictInputs[path];
    m_resolutions[path] = QJsonObject{
        { "local", in.local ? in.local->sha256 : QString() },
        { "cloud", it->download->header.sha256 },
        { "keepLocal", keepLocal },
    };
    m_conflicts.erase(it);
    m_conflictInputs.remove(path);
    saveState();
    emit conflictsChanged();
    sync();
}

QStringList Engine::folders() const
{
    QList<QPair<qint64, QString>> found;
    const QDir dir(m_config.xochitlDir);
    for (const QString &name : dir.entryList({ "*.metadata" }, QDir::Files)) {
        const auto data = readFile(dir.filePath(name));
        const QJsonObject m = data ? QJsonDocument::fromJson(*data).object() : QJsonObject();
        if (m.value("type") == "CollectionType" && m.value("visibleName") == FOLDER
            && m.value("parent").toString().isEmpty() && !m.value("deleted").toBool())
            found.append({ m.value("createdTime").toString().toLongLong(), name.chopped(9) });
    }
    std::sort(found.begin(), found.end());
    QStringList ids;
    for (const auto &f : found) ids.append(f.second);
    return ids;
}

void Engine::finishStep()
{
    emit busyChanged();
    if (!busy() && m_dirty) QTimer::singleShot(0, this, &Engine::reconcile);
}

void Engine::reconcile()
{
    // Never before the glue said what the cloud holds: an empty folder
    // would read as everything deleted there
    if (!m_remoteKnown) return;
    if (busy() && m_busySince.isValid() && m_busySince.elapsed() > STUCK_MS) {
        emit message("No answer from xochitl's library: retrying");
        for (const Upload &up : std::as_const(m_uploads)) QDir(QFileInfo(up.file).path()).removeRecursively();
        m_uploads.clear();
        m_removing.clear();
    }
    if (busy()) {
        m_dirty = true;
        return;
    }
    m_dirty = false;

    loadDeclarations();
    watch();
    bool waiting = false;
    const auto remote = readRemote(&waiting);
    if (waiting) {
        // A document whose PDF isn't downloaded yet could be any path's
        // new version: wait for it
        QTimer::singleShot(RETRY_MS, this, &Engine::reconcile);
        return;
    }
    const auto local = scanLocal();

    QSet<QString> paths;
    for (auto it = local.begin(); it != local.end(); ++it) paths.insert(it.key());
    for (auto it = remote.begin(); it != remote.end(); ++it) paths.insert(it.key());
    for (auto it = m_files.begin(); it != m_files.end(); ++it)
        if (it.value().toObject().contains("base") && covered(it.key())) paths.insert(it.key());
    paths.subtract(m_tooLarge);

    m_trashStamp = QDateTime::currentDateTime().toString(STAMP);
    const auto before = m_conflicts.keys();
    m_conflicts.clear();
    m_conflictInputs.clear();
    QStringList sorted(paths.begin(), paths.end());
    sorted.sort();
    for (const QString &path : sorted) {
        // Uploaded here, and the folder not listed since: the new envelope
        // isn't known yet, and the file would read as deleted in the cloud
        if (m_uploaded.contains(path)) {
            if (m_uploaded[path].elapsed() > LISTING_MS) m_uploaded.remove(path);
            else {
                QTimer::singleShot(DEBOUNCE_MS, this, &Engine::reconcile);
                continue;
            }
        }
        PathInput in;
        in.path = path;
        if (local.contains(path)) in.local = local[path];
        const QJsonObject entry = m_files.value(path).toObject();
        if (entry.contains("base")) in.base = entry["base"].toString();
        in.remotes = remote.value(path);
        if (m_resolutions.contains(path)) {
            const QJsonObject r = m_resolutions[path].toObject();
            in.resolution = Resolution{ r["local"].toString(), r["cloud"].toString(), r["keepLocal"].toBool() };
        }
        apply(in, plan(in));
    }
    flushRemovals();
    saveState();
    if (busy()) m_busySince.start();
    m_lastSync = QDateTime::currentMSecsSinceEpoch();
    emit logChanged();
    auto after = m_conflicts.keys();
    std::sort(after.begin(), after.end());
    auto was = before;
    std::sort(was.begin(), was.end());
    if (after != was) emit conflictsChanged();
    emit busyChanged();
}

void Engine::apply(const PathInput &in, const Plan &p)
{
    const QString &path = in.path;
    auto setBase = [&](const QString &sha) {
        QJsonObject entry = m_files.value(path).toObject();
        entry["base"] = sha;
        m_files[path] = entry;
    };
    if (p.action != Plan::Conflict) m_resolutions.remove(path);

    switch (p.action) {
    case Plan::InSync:
        setBase(p.newBase);
        requestRemoval(p.removeDocs, p.saveBeforeRemove);
        break;
    case Plan::Upload: {
        const auto data = readFile(absolute(path));
        if (!data) {
            emit message(QString("Couldn't read %1").arg(path));
            break;
        }
        Header h;
        h.path = path;
        h.parent = p.uploadParent;
        for (const QString &root : std::as_const(m_roots))
            if (within(path, root)) h.root = root;
        h.device = m_config.device;
        h.modified = QFileInfo(absolute(path)).lastModified().toMSecsSinceEpoch();
        const QByteArray pdf = encode(*data, h);
        const QString outbox = m_config.stateDir + "/outbox";
        QDir().mkpath(outbox);
        // xochitl names the document after the file: the path, readable
        const QString dir = QString("%1/%2").arg(outbox).arg(++m_counter);
        QDir().mkpath(dir);
        const QString file = dir + "/" + QString::fromUtf8(DOCUMENT_PREFIX)
            + QString(path).replace('/', QString::fromUtf8(" \u203a ")) + ".pdf";
        QSaveFile out(file);
        if (!out.open(QIODevice::WriteOnly) || out.write(pdf) != pdf.size() || !out.commit()) {
            emit message(QString("Couldn't write %1").arg(file));
            break;
        }
        const QString url = QUrl::fromLocalFile(file).toString();
        m_uploads.insert(url, Upload{ path, sha256(*data), file, p.removeDocs, p.saveBeforeRemove });
        emit importRequested(url);
        break;
    }
    case Plan::Download: {
        const auto pdf = readFile(m_config.xochitlDir + "/" + p.download->docId + ".pdf");
        QString error;
        const auto e = pdf ? decode(*pdf, &error) : std::nullopt;
        if (!e || e->header.path != path) {
            emit message(QString("Couldn't read the cloud's %1: %2").arg(path, pdf ? error : "no PDF"));
            break;
        }
        if (p.trashLocalFirst && in.local) trash(path);
        if (!writeLocal(path, e->file)) break;
        setBase(p.newBase);
        emit message(QString("Downloaded %1").arg(path));
        requestRemoval(p.removeDocs, p.saveBeforeRemove);
        break;
    }
    case Plan::RemoveRemote:
        requestRemoval(p.removeDocs, p.saveBeforeRemove);
        m_files.remove(path);
        emit message(QString("%1 was deleted here: deleting it in the cloud").arg(path));
        break;
    case Plan::TrashLocal:
        trash(path);
        m_files.remove(path);
        emit message(QString("%1 was deleted in the cloud: moved it to the trash").arg(path));
        break;
    case Plan::Forget:
        m_files.remove(path);
        break;
    case Plan::Conflict:
        m_conflicts.insert(path, p);
        m_conflictInputs.insert(path, in);
        break;
    }
}

void Engine::requestRemoval(const QList<QString> &docIds, const QList<RemoteEnvelope> &save)
{
    for (const RemoteEnvelope &r : save) {
        const auto pdf = readFile(m_config.xochitlDir + "/" + r.docId + ".pdf");
        const auto e = pdf ? decode(*pdf) : std::nullopt;
        if (!e) {
            // Not removed, then: nothing is lost unsaved
            emit message(QString("Couldn't save the cloud's version of %1: kept it").arg(r.header.path));
            return;
        }
        trash(e->header.path, &e->file);
    }
    for (const QString &id : docIds)
        if (!m_removing.contains(id)) m_toRemove.append(id);
}

void Engine::flushRemovals()
{
    if (m_toRemove.isEmpty()) return;
    const QStringList ids = m_toRemove;
    m_toRemove.clear();
    for (const QString &id : ids) m_removing.insert(id);
    emit removeRequested(ids);
}

void Engine::loadDeclarations()
{
    QStringList roots, user;
    const QDir dir(m_config.declarations);
    for (const QString &name : dir.entryList({ "*.json" }, QDir::Files | QDir::Readable, QDir::Name)) {
        const auto data = readFile(dir.filePath(name));
        const QJsonDocument doc = data ? QJsonDocument::fromJson(*data) : QJsonDocument();
        if (!doc.isObject()) {
            emit message(QString("Ignored %1: not a JSON object").arg(name));
            continue;
        }
        for (const QJsonValue &v : doc.object().value("paths").toArray()) {
            QString path = v.toString();
            while (path.endsWith('/')) path.chop(1);
            const QString error = validDeclaration(path);
            if (!error.isEmpty()) {
                emit message(QString("Ignored the path \"%1\" in %2: %3").arg(path, name, error));
                continue;
            }
            roots.append(path);
            if (name == "user.json") user.append(path);
        }
    }
    // Paths within others are covered by them
    roots.removeDuplicates();
    QStringList kept;
    for (const QString &r : roots)
        if (!std::any_of(roots.begin(), roots.end(), [&](const QString &o) { return o != r && within(r, o); }))
            kept.append(r);
    kept.sort();
    user.sort();
    if (kept != m_roots || user != m_userRoots) {
        m_roots = kept;
        m_userRoots = user;
        emit declaredChanged();
    }
}

bool Engine::covered(const QString &path) const
{
    return std::any_of(m_roots.begin(), m_roots.end(), [&](const QString &r) { return within(path, r); });
}

QHash<QString, LocalFile> Engine::scanLocal()
{
    QHash<QString, LocalFile> out;
    QStringList files;
    const QDir home(m_config.home);
    for (const QString &root : m_roots) {
        const QFileInfo info(absolute(root));
        if (info.isSymLink()) continue;
        if (info.isFile()) files.append(info.filePath());
        else if (info.isDir()) {
            QDirIterator it(info.filePath(), QDir::Files | QDir::Hidden | QDir::NoSymLinks, QDirIterator::Subdirectories);
            while (it.hasNext()) files.append(it.next());
        }
    }
    QSet<QString> tooLarge;
    for (const QString &file : files) {
        const QString path = home.relativeFilePath(file);
        if (!isSafePath(path)) continue;
        const QFileInfo info(file);
        if (info.size() > m_config.maxSize) {
            if (!m_tooLarge.contains(path))
                emit message(QString("Not syncing %1: larger than %2 MB").arg(path).arg(m_config.maxSize >> 20));
            tooLarge.insert(path);
            continue;
        }
        QJsonObject entry = m_files.value(path).toObject();
        const qint64 mtime = info.lastModified().toMSecsSinceEpoch();
        if (entry.value("size").toInteger(-1) != info.size() || entry.value("mtime").toInteger(-1) != mtime
            || entry.value("sha").toString().isEmpty()) {
            const auto data = readFile(file);
            if (!data) continue;
            entry["sha"] = sha256(*data);
            entry["size"] = info.size();
            entry["mtime"] = mtime;
            m_files[path] = entry;
        }
        out.insert(path, LocalFile{ entry["sha"].toString(), info.size() });
    }
    m_tooLarge = tooLarge;
    return out;
}

QHash<QString, QList<RemoteEnvelope>> Engine::readRemote(bool *waiting)
{
    QHash<QString, QList<RemoteEnvelope>> out;
    QStringList offered;
    for (const QString &id : m_remote) {
        if (m_removing.contains(id)) continue;
        if (!m_headers.contains(id)) {
            const auto pdf = readFile(m_config.xochitlDir + "/" + id + ".pdf");
            if (!pdf) {
                *waiting = true;
                continue;
            }
            QString error;
            m_headers.insert(id, readHeader(*pdf, &error));
            if (!m_headers[id]) emit message(QString("Ignored the document %1 in the folder: %2").arg(id, error));
        }
        const auto &h = m_headers[id];
        if (!h) continue;
        if (covered(h->path)) out[h->path].append(RemoteEnvelope{ id, *h });
        else {
            const QString offer = h->root.isEmpty() ? h->path : h->root;
            if (validDeclaration(offer).isEmpty()) offered.append(offer);
        }
    }
    offered.removeDuplicates();
    offered.sort();
    if (!*waiting && offered != m_offered) {
        m_offered = offered;
        emit offeredChanged();
    }
    return out;
}

bool Engine::writeLocal(const QString &path, const QByteArray &data)
{
    const QString file = absolute(path);
    QDir().mkpath(QFileInfo(file).path());
    QSaveFile out(file);
    if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size() || !out.commit()) {
        emit message(QString("Couldn't write %1").arg(path));
        return false;
    }
    const QFileInfo info(file);
    QJsonObject entry = m_files.value(path).toObject();
    entry["sha"] = sha256(data);
    entry["size"] = info.size();
    entry["mtime"] = info.lastModified().toMSecsSinceEpoch();
    m_files[path] = entry;
    return true;
}

void Engine::trash(const QString &path, const QByteArray *cloudData)
{
    const QString base = m_config.trashDir + "/" + m_trashStamp + "/" + path + (cloudData ? ".from-cloud" : "");
    QString dest = base;
    for (int i = 1; QFileInfo::exists(dest); ++i) dest = base + "." + QString::number(i);
    QDir().mkpath(QFileInfo(dest).path());
    bool ok;
    if (cloudData) {
        QSaveFile out(dest);
        ok = out.open(QIODevice::WriteOnly) && out.write(*cloudData) == cloudData->size() && out.commit();
    } else {
        ok = QFile::rename(absolute(path), dest);
    }
    if (!ok) emit message(QString("Couldn't move %1 to the trash").arg(path));
}

void Engine::purgeTrash()
{
    const QDateTime limit = QDateTime::currentDateTime().addDays(-m_config.trashDays);
    const QDir dir(m_config.trashDir);
    for (const QString &name : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        const QDateTime when = QDateTime::fromString(name, STAMP);
        if (when.isValid() && when < limit) QDir(dir.filePath(name)).removeRecursively();
    }
}

void Engine::watch()
{
    QStringList want;
    for (const QString &root : m_roots) {
        const QFileInfo info(absolute(root));
        if (info.isDir() && !info.isSymLink()) {
            // Folders, for files added or removed; files, for their changes
            want.append(info.filePath());
            QDirIterator it(info.filePath(), QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden | QDir::NoSymLinks,
                QDirIterator::Subdirectories);
            while (it.hasNext()) want.append(it.next());
        } else {
            // A file, or a path not there yet: its nearest existing folder
            if (info.isFile()) want.append(info.filePath());
            QString dir = info.path();
            while (!QFileInfo(dir).isDir() && dir.size() > m_config.home.size()) dir = QFileInfo(dir).path();
            want.append(dir);
        }
    }
    want.removeDuplicates();
    const QStringList have = m_watcher.files() + m_watcher.directories();
    QStringList drop, add;
    for (const QString &p : have) if (!want.contains(p)) drop.append(p);
    for (const QString &p : want) if (!have.contains(p)) add.append(p);
    if (!drop.isEmpty()) m_watcher.removePaths(drop);
    if (!add.isEmpty()) m_watcher.addPaths(add);
}

void Engine::loadState()
{
    const auto data = readFile(m_config.stateDir + "/state.json");
    const QJsonObject state = data ? QJsonDocument::fromJson(*data).object() : QJsonObject();
    m_files = state.value("files").toObject();
    m_resolutions = state.value("resolutions").toObject();
}

void Engine::saveState()
{
    QDir().mkpath(m_config.stateDir);
    QSaveFile out(m_config.stateDir + "/state.json");
    const QByteArray json = QJsonDocument(QJsonObject{
        { "version", 1 },
        { "files", m_files },
        { "resolutions", m_resolutions },
    }).toJson();
    if (!out.open(QIODevice::WriteOnly) || out.write(json) != json.size() || !out.commit())
        emit message("Couldn't save the state");
}

QString Engine::validDeclaration(const QString &path) const
{
    if (!isSafePath(path)) return "not a path below the home folder";
    if (std::any_of(INTERNAL.begin(), INTERNAL.end(), [&](const QString &i) { return within(path, i) || within(i, path); }))
        return "xochitl's documents and this app's own files can't be synced";
    if (std::any_of(PER_DEVICE.begin(), PER_DEVICE.end(), [&](const QString &i) { return within(path, i) || within(i, path); }))
        return "this tablet's own (keys, xochitl's settings, Nix's store, caches) can't be synced";
    return {};
}

QString Engine::writeUserDeclarations(const QStringList &paths)
{
    QDir().mkpath(m_config.declarations);
    QSaveFile out(m_config.declarations + "/user.json");
    const QByteArray json = QJsonDocument(QJsonObject{ { "paths", QJsonArray::fromStringList(paths) } }).toJson();
    if (!out.open(QIODevice::WriteOnly) || out.write(json) != json.size() || !out.commit())
        return "couldn't write " + out.fileName();
    loadDeclarations();
    watch();
    m_debounce.start();
    return {};
}

QString Engine::declare(const QString &path)
{
    QString p = path;
    while (p.endsWith('/')) p.chop(1);
    const QString error = validDeclaration(p);
    if (!error.isEmpty()) return error;
    loadDeclarations();
    if (covered(p)) return "already synced";
    QStringList paths = m_userRoots;
    paths.append(p);
    return writeUserDeclarations(paths);
}

QString Engine::undeclare(const QString &path)
{
    loadDeclarations();
    if (!m_userRoots.contains(path)) return "declared by the configuration, not here";
    QStringList paths = m_userRoots;
    paths.removeAll(path);
    return writeUserDeclarations(paths);
}

bool Engine::canDeclare(const QString &path) const
{
    return validDeclaration(path).isEmpty();
}

QVariantList Engine::listDirectory(const QString &path) const
{
    QVariantList out;
    if (!path.isEmpty() && !isSafePath(path)) return out;
    const QDir dir(path.isEmpty() ? m_config.home : absolute(path));
    for (const QFileInfo &info : dir.entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden | QDir::NoSymLinks,
             QDir::DirsFirst | QDir::Name | QDir::IgnoreCase)) {
        const QString rel = path.isEmpty() ? info.fileName() : path + "/" + info.fileName();
        // Refused paths aren't listed; folders holding one (.local, holding
        // xochitl's documents) are, to browse into, but can't be synced whole
        const auto inside = [&](const QStringList &refused) {
            return std::any_of(refused.begin(), refused.end(), [&](const QString &i) { return within(rel, i); });
        };
        if (inside(INTERNAL) || inside(PER_DEVICE)) continue;
        out.append(QVariantMap{ { "name", info.fileName() }, { "path", rel }, { "isDir", info.isDir() },
            { "syncable", validDeclaration(rel).isEmpty() } });
    }
    return out;
}

QVariantList Engine::trashEntries() const
{
    QVariantList out;
    const QDir trashDir(m_config.trashDir);
    QStringList stamps = trashDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::Reversed);
    for (const QString &stamp : stamps) {
        const QDateTime when = QDateTime::fromString(stamp, STAMP);
        const QDir dir(trashDir.filePath(stamp));
        QDirIterator it(dir.path(), QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString file = it.next();
            QString path = dir.relativeFilePath(file);
            const bool fromCloud = path.contains(".from-cloud");
            path.remove(QRegularExpression("\\.from-cloud(\\.\\d+)?$"));
            path.remove(QRegularExpression("\\.\\d+$"));
            out.append(QVariantMap{ { "file", file }, { "path", path }, { "when", when.toMSecsSinceEpoch() }, { "fromCloud", fromCloud } });
        }
    }
    return out;
}

QString Engine::restore(const QString &trashFile)
{
    const QString root = QFileInfo(m_config.trashDir).absoluteFilePath() + "/";
    const QString file = QFileInfo(trashFile).absoluteFilePath();
    if (!file.startsWith(root) || !QFileInfo(file).isFile()) return "not in the trash";
    QString path;
    for (const QVariant &v : trashEntries()) {
        const QVariantMap e = v.toMap();
        if (e["file"].toString() == file) path = e["path"].toString();
    }
    if (path.isEmpty() || !isSafePath(path)) return "not in the trash";
    m_trashStamp = QDateTime::currentDateTime().toString(STAMP);
    if (QFileInfo::exists(absolute(path))) trash(path);
    QDir().mkpath(QFileInfo(absolute(path)).path());
    if (!QFile::rename(file, absolute(path))) return "couldn't move it back";
    // Empty folders left in the trash go
    QDir dir = QFileInfo(file).dir();
    while (dir.absolutePath() + "/" != root && dir.isEmpty()) {
        const QString name = dir.dirName();
        dir.cdUp();
        dir.rmdir(name);
    }
    emit message(QString("Restored %1").arg(path));
    m_debounce.start();
    return {};
}

QString Engine::absolute(const QString &path) const
{
    return m_config.home + "/" + path;
}

} // namespace sync_anything
