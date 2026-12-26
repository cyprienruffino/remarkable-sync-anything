import QtQuick

Rectangle {
    id: button
    property alias text: label.text
    property bool selected: false
    signal clicked()

    width: label.implicitWidth + 56
    height: 80
    radius: 10
    border.width: 3
    border.color: enabled ? "black" : "#aaaaaa"
    color: selected ? "black" : area.pressed ? "#dddddd" : "white"

    Text {
        id: label
        anchors.centerIn: parent
        font.pixelSize: 28
        color: button.selected ? "white" : button.enabled ? "black" : "#aaaaaa"
    }

    MouseArea {
        id: area
        anchors.fill: parent
        enabled: button.enabled
        onClicked: button.clicked()
    }
}
