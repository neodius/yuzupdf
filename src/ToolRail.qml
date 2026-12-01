import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import "Icons.js" as Icons

// The actions, down the left side. Each opens its options along the top;
// the chevron shows or hides their names.
Rectangle {
    id: rail
    property bool expanded: false
    color: "#151518"
    implicitWidth: expanded ? 184 : 48

    Behavior on implicitWidth { NumberAnimation { duration: 120; easing.type: Easing.OutCubic } }

    Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: "#26262b" }

    readonly property var actions: [
        { id: "select", label: qsTr("Select"), key: "V", icon: Icons.select, always: true },
        { id: "highlight", label: qsTr("Highlight"), key: "H", icon: Icons.highlight },
        { id: "note", label: qsTr("Note"), key: "N", icon: Icons.note },
        { id: "draw", label: qsTr("Draw"), key: "D", icon: Icons.draw },
        { id: "text", label: qsTr("Text"), key: "T", icon: Icons.text },
        { id: "sign", label: qsTr("Sign"), key: "S", icon: Icons.sign, always: true },
        { id: "pages", label: qsTr("Pages"), key: "P", icon: Icons.pages },
        { id: "edit", label: qsTr("Edit"), key: "E", icon: Icons.edit },
        { id: "view", label: qsTr("View"), key: "F", icon: Icons.view, always: true }
    ]

    ColumnLayout {
        anchors.fill: parent
        anchors.rightMargin: 1
        anchors.topMargin: 4
        spacing: 2

        RailButton {
            Layout.fillWidth: true
            iconPath: rail.expanded ? Icons.collapse : Icons.expand
            label: rail.expanded ? qsTr("Hide names") : qsTr("Show names")
            expanded: rail.expanded
            onClicked: rail.expanded = !rail.expanded
        }

        Rectangle { Layout.fillWidth: true; Layout.leftMargin: 10; Layout.rightMargin: 10; height: 1; color: "#26262b" }

        Repeater {
            model: rail.actions
            delegate: RailButton {
                required property var modelData
                Layout.fillWidth: true
                // Dynamic XFA pages are redrawn from the form, so
                // annotations and page changes wouldn't stay.
                visible: modelData.always === true || !win.dynamicXfa
                iconPath: modelData.icon
                label: modelData.label
                key: modelData.key
                expanded: rail.expanded
                selected: win.section === modelData.id
                onClicked: win.setSection(modelData.id)
            }
        }

        Item { Layout.fillHeight: true }
    }
}
