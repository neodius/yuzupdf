import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Pick the card's certificate, give a reason, enter the PIN, sign.
AppDialog {
    id: dialog
    width: Math.min(520, parent.width - 32)
    modal: true
    closePolicy: backend.busy ? Popup.NoAutoClose : Popup.CloseOnEscape
    // A dynamic form's fields go by their SOM path; the last part reads better.
    title: target && target.field ? qsTr("Sign “%1”").arg(win.dynamicXfa ? target.field.split(".").pop().replace(/\[\d+\]$/, "")
                                                                       : target.field)
                                  : target && target.invisible ? qsTr("Sign document")
                                  : qsTr("Sign page %1").arg(target ? target.page + 1 : 1)

    property var target: null
    property string error: ""
    property bool badPin: false

    function openFor(t) {
        target = t
        error = ""
        badPin = false
        pin.text = ""
        backend.refreshCard()
        open()
    }

    function fail(message, wrongPin) {
        error = message
        badPin = wrongPin
        pin.text = ""
        pin.forceActiveFocus()
    }

    function submit() {
        if (!canSign) return
        error = ""
        const params = {
            certificate: certificate.currentIndex,
            pin: pin.text,
            reason: reason.editText,
            location: location.text,
            look: dialog.showsLook ? win.signLook : "standard"
        }
        if (target.field) params.field = target.field
        else { params.page = target.page; params.rect = target.rect }
        settings.reason = reason.editText
        settings.certificate = backend.certificates[certificate.currentIndex].nickname
        settings.signLocation = location.text
        backend.sign(params)
    }

    // The certificate signed with last time, while it's still on the card;
    // otherwise YuzuPDF's pick.
    function rememberedIndex() {
        const list = backend.certificates
        for (let i = 0; i < list.length; ++i)
            if (list[i].nickname === settings.certificate) return i
        return backend.preferredCertificate
    }

    readonly property bool haveCertificates: backend.certificates.length > 0
    // Dynamic forms are signed without a box, so they have no look.
    readonly property bool showsLook: target !== null && target.invisible !== true
    readonly property bool lookOk: !showsLook || win.signLook === "standard" || win.lookReady(win.signLook)
    readonly property bool canSign: haveCertificates && certificate.currentIndex >= 0 && pin.text.length >= 4 && !backend.busy && lookOk

    Settings {
        id: settings
        category: "signing"
        property string reason: ""
        property string certificate: ""   // the nickname last signed with
        property string signLocation: ""
    }

    onOpened: {
        reason.editText = settings.reason
        location.text = settings.signLocation
        pin.forceActiveFocus()
    }

    // Inserting the card while the dialog is open is picked up.
    Timer {
        interval: 2000
        repeat: true
        running: dialog.visible && !backend.busy
        onTriggered: backend.refreshCard()
    }

    Connections {
        target: backend
        function onCardChanged() {
            if (certificate.currentIndex < 0 || certificate.currentIndex >= backend.certificates.length)
                certificate.currentIndex = dialog.rememberedIndex()
        }
    }

    readonly property string cardText: {
        const state = backend.cardState
        if (haveCertificates) {
            const c = backend.certificates[Math.max(0, certificate.currentIndex)]
            return backend.cardReader.length > 0 ? qsTr("%1 in %2").arg(c.commonName).arg(backend.cardReader) : c.commonName
        }
        if (state === "") return qsTr("Looking for your card…")
        if (state === "no-tool") return qsTr("OpenSC isn't installed. Install OpenSC, pcsc-lite, and the CCID driver from your distribution's packages.")
        if (state === "no-service") return qsTr("The smart card service isn't running. Start it with: sudo systemctl enable --now pcscd.socket")
        if (state === "no-reader") return qsTr("Connect your smart card reader.")
        if (state === "no-card") return qsTr("Insert your CAC or PIV card into %1.").arg(backend.cardReader)
        return qsTr("The card in %1 has no certificate that can sign.").arg(backend.cardReader)
    }

    ColumnLayout {
        width: parent.width
        spacing: 12

        Label {
            visible: dialog.target !== null && dialog.target.invisible === true
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: "#b8b8c0"
            text: qsTr("This is a dynamic XFA form, which Acrobat redraws from the form itself, so the signature is added to the document without a stamp on the page. It shows in every reader's signature list.")
        }

        RowLayout {
            spacing: 10
            Rectangle {
                width: 10; height: 10; radius: 5
                color: dialog.haveCertificates ? "#4caf50" : (backend.cardState === "no-card" || backend.cardState === "" ? "#ffb300" : "#ef5350")
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: dialog.cardText
            }
            BusyIndicator {
                Layout.preferredWidth: 22
                Layout.preferredHeight: 22
                running: backend.cardChecking && !dialog.haveCertificates
                visible: running
            }
        }

        ComboBox {
            id: certificate
            Layout.fillWidth: true
            visible: dialog.haveCertificates
            model: backend.certificates
            displayText: currentIndex >= 0 && currentIndex < backend.certificates.length
                         ? describe(backend.certificates[currentIndex]) : ""
            function describe(c) {
                // The issuer tells the ID and email certificates apart.
                return (c.purpose.length > 0 ? c.purpose : c.commonName)
                        + (c.issuer.length > 0 ? " · " + c.issuer : "")
                        + (c.expired ? " — " + qsTr("expired") : "")
            }
            delegate: ItemDelegate {
                required property var modelData
                required property int index
                width: certificate.width
                contentItem: Column {
                    Label { text: certificate.describe(modelData); font.weight: Font.Medium }
                    Label {
                        text: qsTr("%1 · issued by %2 · valid until %3").arg(modelData.commonName).arg(modelData.issuer)
                              .arg(modelData.validTo.toLocaleDateString(Qt.locale(), Locale.ShortFormat))
                        property string lang: translator.language
                        font.pixelSize: 11
                        color: "#9a9aa2"
                    }
                }
                highlighted: certificate.highlightedIndex === index
            }
        }

        Label {
            visible: dialog.haveCertificates && certificate.currentIndex >= 0 && backend.certificates[certificate.currentIndex].expired
            text: qsTr("This certificate has expired. Signatures made with it won't verify.")
            color: "#ff8a80"
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }

        ComboBox {
            id: reason
            Layout.fillWidth: true
            editable: true
            model: [qsTr("I am the author of this document"), qsTr("I have reviewed this document"),
                    qsTr("I approve this document"), qsTr("I agree to the terms defined by the placement of my signature")]
            Component.onCompleted: currentIndex = -1
            Label {
                text: qsTr("Reason (optional)")
                visible: reason.editText.length === 0 && !reason.activeFocus
                color: "#7a7a82"
                anchors.verticalCenter: parent.verticalCenter
                x: 14
            }
        }

        TextField {
            id: location
            Layout.fillWidth: true
            placeholderText: qsTr("Location (optional)")
        }

        RowLayout {
            Layout.fillWidth: true
            visible: dialog.showsLook
            spacing: 8
            Label { text: qsTr("Look"); color: "#9a9aa2" }
            ComboBox {
                id: lookChoice
                Layout.preferredWidth: 150
                readonly property var looks: ["standard", "typed", "drawn", "image"]
                model: [qsTr("Standard"), qsTr("Typed"), qsTr("Drawn"), qsTr("Image")]
                currentIndex: Math.max(0, looks.indexOf(win.signLook))
                onActivated: function (i) {
                    win.setSignLook(looks[i])
                    currentIndex = Qt.binding(() => Math.max(0, looks.indexOf(win.signLook)))
                }
            }
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 40
                radius: Math.min(4, theme.radius)
                color: "white"
                Image {
                    anchors.fill: parent
                    anchors.margins: 4
                    fillMode: Image.PreserveAspectFit
                    visible: win.signLook !== "standard" && win.lookReady(win.signLook)
                    cache: false
                    source: visible ? "image://signature/%1/%2".arg(win.signLook).arg(backend.looks.revision) : ""
                }
                Label {
                    anchors.centerIn: parent
                    visible: win.signLook === "standard" || !win.lookReady(win.signLook)
                    color: "#55555c"
                    font.pixelSize: 11
                    text: win.signLook === "standard" ? qsTr("Your name and the signing details") : qsTr("Not set up yet")
                }
            }
            Button {
                text: qsTr("Set up…")
                flat: true
                visible: win.signLook !== "standard"
                onClicked: lookSetup.openFor(win.signLook)
            }
        }

        TextField {
            id: pin
            Layout.fillWidth: true
            enabled: dialog.haveCertificates && !backend.busy
            echoMode: TextInput.Password
            inputMethodHints: Qt.ImhDigitsOnly | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
            maximumLength: 8 // PIV PINs are 4 to 8 digits
            placeholderText: qsTr("Card PIN")
            onAccepted: dialog.submit()
        }

        Label {
            visible: dialog.error.length > 0
            text: dialog.error
            color: "#ff8a80"
            font.weight: dialog.badPin ? Font.DemiBold : Font.Normal
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }

        RowLayout {
            visible: backend.busy
            BusyIndicator { Layout.preferredWidth: 28; Layout.preferredHeight: 28; running: backend.busy }
            Label { text: qsTr("Signing with your card… keep it inserted.") }
        }
    }

    footer: DialogButtonBox {
        Button {
            text: qsTr("Cancel")
            flat: true
            enabled: !backend.busy
            DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
        }
        Button {
            text: qsTr("Sign")
            highlighted: true
            enabled: dialog.canSign
            onClicked: dialog.submit()
        }
    }
}
