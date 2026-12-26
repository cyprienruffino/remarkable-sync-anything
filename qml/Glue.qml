// The glue between the engine (SyncAnything) and xochitl's library: it
// tells the engine what the cloud folder holds, imports and removes
// envelopes when the engine asks, and shows conflicts in a banner.
//
// Calls taking lists of documents need xochitl's own id objects (a list of
// strings becomes an empty list): they come from the folders' childIds.
import QtQuick
import xofm.libs.library
import remarkable.syncanything 1.0

Item {
    id: glue

    // The folder new envelopes go to, and its id objects' documents
    property string folder: ""
    property var idObjects: ({})

    function log(text) {
        console.log("[remarkable-sync-anything] " + text)
    }

    // The cloud folders: those in xochitl's metadata (another tablet's
    // arrive by sync), and the one made here
    function folders() {
        const ids = SyncAnything.folders()
        if (folder !== "" && ids.indexOf(folder) < 0) ids.push(folder)
        return ids.filter(id => {
            const e = Library.entryForId(id)
            return e && e.type === 2 && !e.isTrashed && String(e.parentId) === ""
        })
    }

    function refresh() {
        if (!Library.isReady) return
        const docs = []
        const objects = {}
        const found = folders()
        for (const id of found) {
            const kids = Library.entryForId(id).childIds
            for (let i = 0; i < kids.length; i++) {
                const doc = String(kids[i])
                const e = Library.entryForId(doc)
                if (e && e.type === 1 && !e.isTrashed) {
                    docs.push(doc)
                    objects[doc] = kids[i]
                    // The library's views hide envelopes by this prefix
                    const name = String(e.visibleName)
                    if (!name.startsWith(SyncAnything.documentPrefix))
                        LibraryController.setVisibleName(doc, SyncAnything.documentPrefix + name)
                }
            }
        }
        idObjects = objects
        folder = found.length > 0 ? found[0] : ""
        SyncAnything.setRemote(docs)
    }

    function ensureFolder() {
        if (folder !== "") return true
        const id = String(LibraryController.createCollection(SyncAnything.folderName, ""))
        if (id.length < 30) {
            log("couldn't create the folder")
            return false
        }
        LibraryController.setVisibleName(id, SyncAnything.folderName)
        folder = id
        log("created the folder " + id)
        return true
    }

    Timer {
        id: refreshSoon
        interval: 1000
        onTriggered: glue.refresh()
    }

    Component.onCompleted: {
        log("loaded; declared: " + SyncAnything.declared.join(", "))
        refreshSoon.start()
    }

    Connections {
        target: Library
        function onReadyChanged() { refreshSoon.restart() }
        function onEntryAdded() { refreshSoon.restart() }
        function onEntriesDeleted() { refreshSoon.restart() }
        function onEntriesTrashed() { refreshSoon.restart() }
        function onEntriesRestored() { refreshSoon.restart() }
    }

    Connections {
        target: SyncAnything
        function onMessage(text) { glue.log(text) }
        function onImportRequested(url) {
            if (!glue.ensureFolder()) {
                SyncAnything.importFailed(url, "no folder")
                return
            }
            DocumentImporter.importFromUrls([url], glue.folder)
        }
        function onRemoveRequested(docIds) {
            const list = []
            for (const id of docIds)
                if (glue.idObjects[id] !== undefined) list.push(glue.idObjects[id])
            if (list.length > 0) LibraryController.moveEntriesToTrash(list)
            removal.lists.push({ list: list, ids: docIds })
            removal.start()
        }
        function onConflictsChanged() { banner.later = false }
    }

    // Removing is trashing, then deleting from the trash
    Timer {
        id: removal
        property var lists: []
        interval: 1000
        onTriggered: {
            const all = lists
            lists = []
            for (const r of all) {
                if (r.list.length > 0) LibraryController.deleteEntries(r.list)
                SyncAnything.removed(r.ids)
            }
        }
    }

    Connections {
        target: DocumentImporter
        // The engine picks its own imports out (others are the user's)
        function onImported(document, parent, url) {
            SyncAnything.imported("", String(url))
            // The folder's listing, with the new document in it
            glue.refresh()
        }
        function onFailed() {
            // Its arguments aren't known: any of them may be the URL
            for (let i = 0; i < arguments.length; i++)
                SyncAnything.importFailed(String(arguments[i]), "xochitl refused it")
        }
    }

    // Conflicts: the first one, with its two versions
    component Choice: Rectangle {
        property alias text: label.text
        signal clicked
        width: label.implicitWidth + 48
        height: 72
        radius: 8
        border.width: 2
        border.color: "black"
        Text {
            id: label
            anchors.centerIn: parent
            font.pixelSize: 26
        }
        MouseArea {
            anchors.fill: parent
            onClicked: parent.clicked()
        }
    }

    Rectangle {
        id: banner
        property bool later: false
        readonly property var conflicts: SyncAnything.conflicts
        readonly property var conflict: conflicts.length > 0 ? conflicts[0] : null
        visible: conflict !== null && !later
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 32; bottomMargin: 160 }
        height: column.implicitHeight + 48
        radius: 12
        color: "white"
        border.width: 3
        border.color: "black"

        function describe(size, when, device) {
            const kb = Math.max(1, Math.round(size / 1024))
            return kb + " kB, " + new Date(when).toLocaleString(Qt.locale(), Locale.ShortFormat) + (device ? ", from " + device : "")
        }

        // Taps on the banner stay on it
        MouseArea { anchors.fill: parent }

        Column {
            id: column
            anchors { left: parent.left; right: parent.right; top: parent.top; margins: 24 }
            spacing: 16

            Text {
                width: parent.width
                font.pixelSize: 28
                font.bold: true
                text: "Sync conflict" + (banner.conflicts.length > 1 ? " (1 of " + banner.conflicts.length + ")" : "")
            }
            Text {
                width: parent.width
                font.pixelSize: 26
                wrapMode: Text.WrapAnywhere
                text: banner.conflict ? banner.conflict.path : ""
            }
            Text {
                width: parent.width
                font.pixelSize: 24
                wrapMode: Text.Wrap
                text: banner.conflict
                    ? "This tablet's: " + banner.describe(banner.conflict.localSize, banner.conflict.localModified, "")
                      + "\nThe cloud's: " + banner.describe(banner.conflict.cloudSize, banner.conflict.cloudModified, banner.conflict.cloudDevice)
                      + "\nThe version not kept goes to the trash."
                    : ""
            }
            Row {
                spacing: 16
                Choice {
                    text: "Keep this tablet's"
                    onClicked: SyncAnything.resolve(banner.conflict.path, true)
                }
                Choice {
                    text: "Keep the cloud's"
                    onClicked: SyncAnything.resolve(banner.conflict.path, false)
                }
                Choice {
                    text: "Later"
                    onClicked: banner.later = true
                }
            }
        }
    }
}
