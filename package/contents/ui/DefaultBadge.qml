// SPDX-License-Identifier: MIT
// Marks the system's default output / input: a check in an accent-colored dot.
import QtQuick
import QtQuick.Shapes
import org.kde.kirigami as Kirigami

Rectangle {
    width: Kirigami.Units.iconSizes.small
    height: width
    radius: width / 2
    color: Kirigami.Theme.highlightColor
    border.width: 1.5
    border.color: Kirigami.Theme.backgroundColor

    // Drawn, not an icon: icon themes disagree on what a check is called.
    Shape {
        id: check
        anchors.fill: parent
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            strokeColor: Kirigami.Theme.highlightedTextColor
            strokeWidth: 1.8
            fillColor: "transparent"
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            startX: check.width * 0.28; startY: check.height * 0.52
            PathLine { x: check.width * 0.44; y: check.height * 0.68 }
            PathLine { x: check.width * 0.73; y: check.height * 0.34 }
        }
    }
}
