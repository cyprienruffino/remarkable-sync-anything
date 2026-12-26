// A library view's model without the cloud folder (by its name) or, with
// `documents`, without its envelopes (by their names' prefix): xochitl's
// grid and list views use it in place of their EntitySortedListModels
// (xovi/sync.qmd).
import QtQml
import QtQml.Models
import remarkable.syncanything 1.0

SortFilterProxyModel {
    id: proxy

    // The view's own model
    property var source
    property bool documents: false

    model: source
    filters: [
        FunctionFilter {
            component RoleData: QtObject {
                property string name
            }
            function filter(data: RoleData): bool {
                return proxy.documents ? !data.name.startsWith(SyncAnything.documentPrefix)
                                       : data.name !== SyncAnything.folderName
            }
        }
    ]

    // As EntitySortedListModel's (ExplorerView scrolls to an entry with it)
    function getProxyIndex(id) {
        const row = source.getProxyIndex(id)
        return row < 0 ? -1 : mapFromSource(source.index(row, 0)).row
    }
}
