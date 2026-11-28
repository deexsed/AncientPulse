import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts

ScrollView {
    id: page
    required property var session
    readonly property var status: session.status
    contentWidth: availableWidth
    clip: true

    function applyPreferences() {
        const saved = session.preferences
        ssid.text = saved.ssid ?? ""
        idle.value = saved.idle ?? 120
        hp.value = saved.hp ?? 25
        for (let i = 0; i < notices.count; ++i) {
            const option = notices.itemAt(i) as CheckBox
            option.checked = !!((saved.notices ?? 126) & (1 << (i + 1)))
        }
    }
    Connections {
        target: page.session
        function onPreferencesChanged() { page.applyPreferences() }
    }
    onVisibleChanged: if (visible && !session.preferences.ssid && status.connection.startsWith("USB"))
                          session.loadPreferences("")

    FileDialog {
        id: firmware
        title: qsTr("Выберите образ приложения ESP32-C3")
        nameFilters: [qsTr("Образ приложения (*.bin)")]
        onAccepted: confirmUpload.open()
    }
    Dialog {
        id: confirmUpload
        anchors.centerIn: Overlay.overlay
        title: qsTr("Установить прошивку?")
        standardButtons: Dialog.Ok | Dialog.Cancel
        modal: true
        Label {
            text: qsTr("После проверки образа ESP32 перезапустится.")
            wrapMode: Text.Wrap
            width: 325
        }
        onAccepted: page.session.uploadFirmware(firmware.selectedFile)
    }

    ColumnLayout {
        width: page.availableWidth
        spacing: 14
        Panel {
            Layout.fillWidth: true
            ColumnLayout {
                anchors.fill: parent
                spacing: 8
                Label { text: qsTr("Диагностика"); font.pixelSize: 20; font.weight: Font.DemiBold }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: page.status.listening ? "#a4b4c6" : "#ff949e"
                    text: page.status.listening ? qsTr("Приём GSI на 127.0.0.1:8080")
                                                : qsTr("Порт 8080 занят. Закройте предыдущий мост GSI и перезапустите приложение.")
                }
                Label {
                    Layout.fillWidth: true; wrapMode: Text.Wrap
                    text: page.status.config
                }
                Label {
                    Layout.fillWidth: true; wrapMode: Text.Wrap
                    text: page.status.gsiAge < 0 ? qsTr("Пакеты от Dota 2 пока не поступали")
                          : qsTr("Последний пакет от Dota 2 · %1 с назад").arg(page.status.gsiAge)
                }
                Label {
                    Layout.fillWidth: true; wrapMode: Text.Wrap
                    text: page.status.deliveredAge < 0 ? qsTr("ESP32 пока не подтвердила доставку")
                          : qsTr("ESP32 подтвердила доставку · %1 · %2 с назад").arg(page.status.channel).arg(page.status.deliveredAge)
                }
                Label {
                    visible: !!page.status.address
                    text: qsTr("Адрес ESP32 · %1").arg(page.status.address)
                    color: "#a4b4c6"
                }
                CheckBox {
                    text: qsTr("Запускать с Windows в трее")
                    checked: page.status.autostart
                    onClicked: page.session.setAutostart(checked)
                }
            }
        }
        Panel {
            Layout.fillWidth: true
            ColumnLayout {
                anchors.fill: parent
                spacing: 10
                Label { text: qsTr("Настройки ESP32"); font.pixelSize: 20; font.weight: Font.DemiBold }
                RowLayout {
                    Layout.fillWidth: true
                    TextField { id: ssid; Layout.fillWidth: true; placeholderText: qsTr("Имя сети Wi-Fi 2,4 ГГц"); maximumLength: 32 }
                    TextField {
                        id: password
                        Layout.fillWidth: true
                        placeholderText: qsTr("Новый пароль Wi-Fi")
                        echoMode: TextInput.Password
                        maximumLength: 63
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    Label { text: qsTr("Гашение экрана, с"); Layout.fillWidth: true }
                    SpinBox { id: idle; from: 15; to: 3600; value: 120; editable: true; Accessible.name: qsTr("Гашение экрана, секунды") }
                    Label { text: qsTr("Порог здоровья, %"); Layout.fillWidth: true }
                    SpinBox { id: hp; from: 5; to: 75; value: 25; editable: true; Accessible.name: qsTr("Порог здоровья, проценты") }
                }
                GridLayout {
                    Layout.fillWidth: true
                    columns: 3
                    Repeater {
                        id: notices
                        model: [qsTr("Предметы"), qsTr("Помощь"), qsTr("Уровень"), qsTr("Убийства"), qsTr("Смерти"), qsTr("Мало здоровья")]
                        CheckBox {
                            required property string modelData
                            text: modelData
                            checked: true
                        }
                    }
                }
                CheckBox { id: recover; text: qsTr("Настраиваю через сеть ESP32 с экрана") }
                TextField {
                    id: recovery
                    Layout.fillWidth: true
                    visible: recover.checked
                    placeholderText: qsTr("Подключитесь к сети ESP32 и введите ключ с TFT")
                    echoMode: TextInput.Password
                    maximumLength: 12
                }
                RowLayout {
                    Button { text: qsTr("Считать с ESP32"); onClicked: page.session.loadPreferences(recover.checked ? recovery.text : "") }
                    Button {
                        text: qsTr("Сохранить")
                        enabled: (recover.checked && recovery.text.length === 12) || page.session.preferences.idle !== undefined
                        onClicked: {
                            let mask = 0
                            for (let i = 0; i < notices.count; ++i) {
                                const option = notices.itemAt(i) as CheckBox
                                if (option.checked) mask |= 1 << (i + 1)
                            }
                            page.session.savePreferences({ssid: ssid.text, password: password.text,
                                idle: idle.value, hp: hp.value, notices: mask}, recover.checked ? recovery.text : "")
                            password.clear()
                        }
                    }
                }
            }
        }
        Panel {
            Layout.fillWidth: true
            ColumnLayout {
                anchors.fill: parent
                Label { text: qsTr("Обновление по Wi-Fi"); font.pixelSize: 20; font.weight: Font.DemiBold }
                Button { text: qsTr("Выбрать прошивку"); enabled: page.status.progress < 0; onClicked: firmware.open() }
                ProgressBar {
                    Layout.fillWidth: true
                    visible: page.status.progress >= 0
                    from: 0; to: 100; value: Math.max(0, page.status.progress)
                }
            }
        }
        Label {
            Layout.fillWidth: true
            visible: !!page.status.operation
            wrapMode: Text.Wrap
            text: page.status.operation
            color: page.status.operationOk ? "#aee7d4" : "#ff949e"
        }
    }
}
