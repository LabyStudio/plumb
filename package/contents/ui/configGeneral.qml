import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami
import org.kde.kcmutils as KCM

KCM.SimpleKCM {
    property string cfg_iconStyle
    property int cfg_iconSize
    property bool cfg_topSlidersHorizontal
    property bool cfg_leftSlidersVertical

    Kirigami.FormLayout {
        QQC2.ComboBox {
            // Index from a fixed list, not indexOfValue(): that can run before the model is
            // loaded, return -1 (blank) and never re-run.
            readonly property var styles: ["plumb", "volume"]
            Kirigami.FormData.label: "Panel icon:"
            model: ["Plumb icon", "System volume icon (follows volume and mute)"]
            currentIndex: Math.max(0, styles.indexOf(cfg_iconStyle))
            onActivated: index => cfg_iconStyle = styles[index]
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

        QQC2.CheckBox {
            Kirigami.FormData.label: "Volume sliders:"
            text: "Horizontal for top items (outputs)"
            checked: cfg_topSlidersHorizontal
            onToggled: cfg_topSlidersHorizontal = checked
        }
        QQC2.CheckBox {
            text: "Vertical for left items (apps and inputs)"
            checked: cfg_leftSlidersVertical
            onToggled: cfg_leftSlidersVertical = checked
        }
    }
}
