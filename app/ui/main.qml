// Sync anything: what's synced (and adding or removing it), conflicts, the
// trash, and the last things done. It talks to the engine the xovi
// extension runs in xochitl (SyncAnything), as the extension's glue does.
import QtQuick
import remarkable.syncanything 1.0

Rectangle {
    id: root
    anchors.fill: parent
    color: "white"

    property string tab: "synced"
    // Browsing for a path to add ("" is the home folder), or not
    property bool browsing: false
    property string folder: ""
    property var entries: []
    property var trash: []
    property string error: ""

    function browse(path) {
        folder = path
        entries = SyncAnything.listDirectory(path)
        browsing = true
    }
    function declare(path) {
        error = SyncAnything.declare(path)
        if (error === "") browsing = false
    }
    function when(ms) {
        return new Date(ms).toLocaleString(Qt.locale(), Locale.ShortFormat)
    }
    function size(bytes) {
        return bytes < 1024 ? bytes + " B" : Math.round(bytes / 1024) + " kB"
    }

    onTabChanged: {
        error = ""
        if (tab === "trash") trash = SyncAnything.trashEntries()
    }

    Column {
        id: header
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 40 }
        spacing: 24

        Text {
            text: "Sync anything"
            font.pixelSize: 48
            font.bold: true
        }
        Text {
            width: parent.width
            wrapMode: Text.Wrap
            font.pixelSize: 26
            text: (SyncAnything.busy ? "Syncing…" : SyncAnything.lastSync > 0 ? "Last checked " + root.when(SyncAnything.lastSync) : "Not checked yet")
                + (SyncAnything.conflicts.length > 0 ? " · " + SyncAnything.conflicts.length + " conflict(s)" : "")
        }
        Row {
            spacing: 12
            Button { text: "Synced"; selected: root.tab === "synced"; onClicked: root.tab = "synced" }
            Button {
                text: "Conflicts" + (SyncAnything.conflicts.length > 0 ? " (" + SyncAnything.conflicts.length + ")" : "")
                selected: root.tab === "conflicts"
                onClicked: root.tab = "conflicts"
            }
            Button { text: "Trash"; selected: root.tab === "trash"; onClicked: root.tab = "trash" }
            Button { text: "Activity"; selected: root.tab === "activity"; onClicked: root.tab = "activity" }
        }
        Text {
            visible: root.error !== ""
            width: parent.width
            wrapMode: Text.Wrap
            font.pixelSize: 26
            font.bold: true
            text: root.error
        }
    }

    Item {
        anchors { left: parent.left; right: parent.right; top: header.bottom; bottom: parent.bottom; margins: 40 }

        // What's synced
        Column {
            visible: root.tab === "synced" && !root.browsing
            anchors.fill: parent
            spacing: 20

            Row {
                spacing: 12
                Button { text: "Add a folder or file"; onClicked: root.browse("") }
                Button { text: "Sync now"; onClicked: SyncAnything.sync() }
            }
            Text {
                visible: SyncAnything.declared.length === 0
                width: parent.width
                wrapMode: Text.Wrap
                font.pixelSize: 26
                text: "Nothing is synced yet. Add a folder or a file below the home folder (/home/root), on each tablet that should have it."
            }
            // What other tablets sync and this one doesn't
            Column {
                visible: SyncAnything.offered.length > 0
                width: parent.width
                spacing: 12
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    font.pixelSize: 26
                    font.bold: true
                    text: "Synced by other tablets"
                }
                Repeater {
                    model: SyncAnything.offered
                    delegate: Rectangle {
                        required property string modelData
                        width: parent.width
                        height: 100
                        border.width: 2
                        radius: 10
                        Text {
                            anchors { left: parent.left; right: here.left; verticalCenter: parent.verticalCenter; margins: 20 }
                            elide: Text.ElideMiddle
                            font.pixelSize: 28
                            text: modelData
                        }
                        Button {
                            id: here
                            anchors { right: parent.right; verticalCenter: parent.verticalCenter; margins: 10 }
                            text: "Sync here too"
                            onClicked: root.error = SyncAnything.declare(parent.modelData)
                        }
                    }
                }
                Text {
                    font.pixelSize: 26
                    font.bold: true
                    text: "Synced here"
                }
            }
            ListView {
                width: parent.width
                height: parent.height - y
                clip: true
                spacing: 12
                model: SyncAnything.declared
                delegate: Rectangle {
                    required property string modelData
                    readonly property bool mine: SyncAnything.userDeclared.indexOf(modelData) >= 0
                    width: ListView.view.width
                    height: 100
                    border.width: 2
                    radius: 10
                    Text {
                        anchors { left: parent.left; right: action.left; verticalCenter: parent.verticalCenter; margins: 20 }
                        elide: Text.ElideMiddle
                        font.pixelSize: 28
                        text: modelData
                    }
                    Button {
                        id: action
                        visible: parent.mine
                        anchors { right: parent.right; verticalCenter: parent.verticalCenter; margins: 10 }
                        text: "Stop syncing"
                        onClicked: root.error = SyncAnything.undeclare(parent.modelData)
                    }
                    Text {
                        visible: !parent.mine
                        anchors { right: parent.right; verticalCenter: parent.verticalCenter; margins: 20 }
                        font.pixelSize: 22
                        font.italic: true
                        text: "from the configuration"
                    }
                }
            }
        }

        // Picking a path to add
        Column {
            visible: root.tab === "synced" && root.browsing
            anchors.fill: parent
            spacing: 20

            Text {
                width: parent.width
                wrapMode: Text.WrapAnywhere
                font.pixelSize: 28
                text: "/home/root/" + root.folder
            }
            Row {
                spacing: 12
                Button {
                    text: "Up"
                    enabled: root.folder !== ""
                    onClicked: root.browse(root.folder.indexOf("/") < 0 ? "" : root.folder.substring(0, root.folder.lastIndexOf("/")))
                }
                Button {
                    text: "Sync this folder"
                    enabled: root.folder !== "" && SyncAnything.canDeclare(root.folder)
                    onClicked: root.declare(root.folder)
                }
                Button { text: "Cancel"; onClicked: root.browsing = false }
            }
            ListView {
                width: parent.width
                height: parent.height - y
                clip: true
                spacing: 8
                model: root.entries
                delegate: Rectangle {
                    required property var modelData
                    width: ListView.view.width
                    height: 84
                    border.width: modelData.isDir ? 2 : 1
                    radius: 8
                    Text {
                        anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; margins: 20 }
                        elide: Text.ElideMiddle
                        font.pixelSize: 28
                        text: (modelData.isDir ? "▸ " : "") + modelData.name
                            + (modelData.isDir ? "" : modelData.syncable ? "   (tap to sync this file)" : "")
                    }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: parent.modelData.isDir ? root.browse(parent.modelData.path) : root.declare(parent.modelData.path)
                    }
                }
            }
        }

        // Conflicts
        ListView {
            visible: root.tab === "conflicts"
            anchors.fill: parent
            clip: true
            spacing: 16
            model: SyncAnything.conflicts
            header: Text {
                visible: SyncAnything.conflicts.length === 0
                height: visible ? implicitHeight : 0
                font.pixelSize: 26
                text: "No conflicts."
            }
            delegate: Rectangle {
                required property var modelData
                width: ListView.view.width
                height: conflictColumn.implicitHeight + 40
                border.width: 2
                radius: 10
                Column {
                    id: conflictColumn
                    anchors { left: parent.left; right: parent.right; top: parent.top; margins: 20 }
                    spacing: 12
                    Text {
                        width: parent.width
                        wrapMode: Text.WrapAnywhere
                        font.pixelSize: 28
                        font.bold: true
                        text: modelData.path
                    }
                    Text {
                        width: parent.width
                        wrapMode: Text.Wrap
                        font.pixelSize: 24
                        text: "This tablet's: " + root.size(modelData.localSize) + ", " + root.when(modelData.localModified)
                            + "\nThe cloud's: " + root.size(modelData.cloudSize) + ", " + root.when(modelData.cloudModified) + ", from " + modelData.cloudDevice
                            + "\nThe version not kept goes to the trash."
                    }
                    Row {
                        spacing: 12
                        Button { text: "Keep this tablet's"; onClicked: SyncAnything.resolve(modelData.path, true) }
                        Button { text: "Keep the cloud's"; onClicked: SyncAnything.resolve(modelData.path, false) }
                    }
                }
            }
        }

        // The trash
        ListView {
            visible: root.tab === "trash"
            anchors.fill: parent
            clip: true
            spacing: 12
            model: root.trash
            header: Text {
                width: ListView.view.width
                wrapMode: Text.Wrap
                height: implicitHeight + 20
                font.pixelSize: 24
                text: root.trash.length === 0 ? "The trash is empty." : "Files deleted or replaced by syncing, kept 30 days."
            }
            delegate: Rectangle {
                required property var modelData
                width: ListView.view.width
                height: 110
                border.width: 2
                radius: 10
                Column {
                    anchors { left: parent.left; right: restoreButton.left; verticalCenter: parent.verticalCenter; margins: 20 }
                    spacing: 6
                    Text {
                        width: parent.width
                        elide: Text.ElideMiddle
                        font.pixelSize: 26
                        text: modelData.path
                    }
                    Text {
                        font.pixelSize: 22
                        text: root.when(modelData.when) + (modelData.fromCloud ? " · the cloud's version" : " · this tablet's version")
                    }
                }
                Button {
                    id: restoreButton
                    anchors { right: parent.right; verticalCenter: parent.verticalCenter; margins: 10 }
                    text: "Restore"
                    onClicked: {
                        root.error = SyncAnything.restore(parent.modelData.file)
                        root.trash = SyncAnything.trashEntries()
                    }
                }
            }
        }

        // The last things done
        ListView {
            visible: root.tab === "activity"
            anchors.fill: parent
            clip: true
            spacing: 8
            model: SyncAnything.log
            header: Text {
                visible: SyncAnything.log.length === 0
                height: visible ? implicitHeight : 0
                font.pixelSize: 26
                text: "Nothing yet since xochitl started."
            }
            delegate: Text {
                required property string modelData
                width: ListView.view.width
                wrapMode: Text.Wrap
                font.pixelSize: 24
                text: modelData
            }
        }
    }
}
