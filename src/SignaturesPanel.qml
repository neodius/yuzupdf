import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Every signature field, with what its verification says in plain words.
Rectangle {
    color: "#151518"

    Rectangle { anchors.left: parent.left; width: 1; height: parent.height; color: "#26262b" }

    function verdict(s) {
        if (!s.signed) return { color: "#7a7a82", title: qsTr("Not signed"), detail: qsTr("Empty signature field.") }
        const after = s.coversDocument ? "" : " " + qsTr("The document was changed after this signature; the signed version is intact.")
        if (s.status === "valid" && s.certificate === "trusted")
            return { color: "#4caf50", title: qsTr("Valid signature"), detail: qsTr("The signer's certificate is trusted.") + after }
        if (s.status === "valid" && (s.certificate === "unknown-issuer" || s.certificate === "untrusted-issuer"))
            return { color: "#ffb300", title: qsTr("Signature intact, signer not verified"),
                     detail: qsTr("The document hasn't changed since it was signed, but this computer doesn't trust the certificate's issuer (%1). For CAC signatures, install the DoD root certificates.").arg(s.issuer) + after }
        if (s.status === "valid" && s.certificate === "expired")
            return { color: "#ffb300", title: qsTr("Signature intact, certificate expired"), detail: qsTr("The signer's certificate was outside its validity period at signing time.") + after }
        if (s.status === "valid" && s.certificate === "revoked")
            return { color: "#ef5350", title: qsTr("Certificate revoked"), detail: qsTr("The signer's certificate has been revoked.") }
        if (s.status === "valid")
            return { color: "#ffb300", title: qsTr("Signature intact"), detail: qsTr("The signer's certificate could not be checked.") + after }
        if (s.status === "modified")
            return { color: "#ef5350", title: qsTr("Invalid: document altered"), detail: qsTr("The signed content was changed after signing.") }
        return { color: "#ef5350", title: qsTr("Invalid signature"), detail: qsTr("The signature could not be verified (%1).").arg(s.status) }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 14
        spacing: 10

        Label {
            text: qsTr("Signatures")
            font.pixelSize: 16
            font.weight: Font.DemiBold
        }

        Button {
            visible: backend.hasSignedSignatures
            flat: true
            text: qsTr("Clear all signatures…")
            onClicked: clearSignaturesDialog.open()
        }

        Label {
            visible: backend.signatures.length === 0
            text: qsTr("No signatures yet. Press Space to sign.")
            color: "#9a9aa2"
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }

        ListView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 8
            model: backend.signatures
            delegate: Rectangle {
                id: card
                required property var modelData
                readonly property var v: verdict(modelData)
                width: ListView.view.width
                height: body.implicitHeight + 20
                radius: Math.min(8, theme.radius)
                color: hover.hovered ? "#202026" : "#1b1b20"
                HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    onClicked: function (mouse) {
                        if (mouse.button === Qt.RightButton) {
                            signatureMenu.openFor(modelData)
                            return
                        }
                        view.showRect(modelData.page, modelData.rect)
                        if (!modelData.signed) signDialog.openFor({ field: modelData.name, page: modelData.page })
                    }
                }
                ColumnLayout {
                    id: body
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 10
                    spacing: 3
                    RowLayout {
                        spacing: 8
                        Rectangle { width: 10; height: 10; radius: 5; color: card.v.color }
                        Label { text: card.v.title; font.weight: Font.DemiBold; Layout.fillWidth: true; wrapMode: Text.Wrap }
                    }
                    Label {
                        visible: modelData.signed === true
                        text: modelData.signer || ""
                        font.pixelSize: 13
                    }
                    Label {
                        visible: modelData.signed === true
                        property string lang: translator.language
                        text: modelData.signed ? new Date(modelData.timestamp * 1000).toLocaleString(Qt.locale(), Locale.ShortFormat) : ""
                        color: "#9a9aa2"
                        font.pixelSize: 12
                    }
                    Label {
                        visible: (modelData.reason || "").length > 0
                        text: qsTr("Reason: %1").arg(modelData.reason)
                        color: "#9a9aa2"
                        font.pixelSize: 12
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                    Label {
                        text: card.v.detail
                        color: "#b8b8c0"
                        font.pixelSize: 12
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                    Label {
                        text: qsTr("%1 · page %2").arg(modelData.name).arg(modelData.page + 1)
                        color: "#6a6a72"
                        font.pixelSize: 11
                    }
                }
            }
        }
    }
}
