import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami
import org.kde.kcmutils as KCM

KCM.SimpleKCM {
    property string cfg_iconStyle
    property int cfg_iconSize

    Kirigami.FormLayout {
        QQC2.ComboBox {
            Kirigami.FormData.label: "Panel icon:"
            textRole: "text"
            valueRole: "value"
            model: [
                { text: "Plumb icon", value: "plumb" },
                { text: "System volume icon (follows volume and mute)", value: "volume" }
            ]
            currentIndex: indexOfValue(cfg_iconStyle)
            onActivated: cfg_iconStyle = currentValue
        }

        QQC2.SpinBox {
            Kirigami.FormData.label: "Icon size:"
            from: 0
            to: 256
            value: cfg_iconSize
            textFromValue: v => v === 0 ? "Fit panel" : v + " px"
            valueFromText: t => t.startsWith("Fit") ? 0 : parseInt(t)
            onValueModified: cfg_iconSize = value
        }
    }
}
