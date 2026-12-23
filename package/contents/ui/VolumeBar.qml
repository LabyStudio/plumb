import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami

// Volume percentage on a translucent rounded bar that fills with the volume.
// vertical: fills bottom to top; otherwise left to right. Full at 100 %.
Item {
    id: bar

    property int volume
    property bool muted
    property bool vertical

    readonly property real fraction: muted ? 0 : Math.max(0, Math.min(volume, 100)) / 100
    readonly property real radius: Kirigami.Units.cornerRadius

    function tint(c, a) { return Qt.rgba(c.r, c.g, c.b, a) }

    implicitWidth: Math.max(label.implicitWidth, metrics.width) + Kirigami.Units.smallSpacing * 2
    implicitHeight: label.implicitHeight + (vertical ? Kirigami.Units.smallSpacing : 2)

    // Track
    Rectangle {
        anchors.fill: parent
        radius: bar.radius
        color: bar.tint(Kirigami.Theme.textColor, 0.06)
    }

    // Fill
    Rectangle {
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        width: bar.vertical ? bar.width : bar.width * bar.fraction
        height: bar.vertical ? bar.height * bar.fraction : bar.height
        radius: Math.min(bar.radius, Math.min(width, height) / 2)
        visible: bar.fraction > 0
        color: bar.tint(bar.volume > 100 ? Kirigami.Theme.neutralTextColor : Kirigami.Theme.textColor, 0.18)
        Behavior on width { enabled: !bar.vertical; NumberAnimation { duration: Kirigami.Units.shortDuration } }
        Behavior on height { enabled: bar.vertical; NumberAnimation { duration: Kirigami.Units.shortDuration } }
    }

    QQC2.Label {
        id: label
        anchors.centerIn: parent
        text: bar.muted ? "Muted" : bar.volume + "%"
        font.pointSize: Kirigami.Theme.smallFont.pointSize
        font.features: { "tnum": 1 }
        color: bar.muted || bar.volume === 0 ? Kirigami.Theme.negativeTextColor
             : bar.volume > 100 ? Kirigami.Theme.neutralTextColor : Kirigami.Theme.disabledTextColor
    }

    TextMetrics { id: metrics; font: label.font; text: "Muted" }
}
