import QtQuick

// Faster mouse-wheel scrolling for a list. A ListView's own wheel handling
// turns a notch into a small flick, so a long list crawls; this moves a fixed
// distance per notch instead (a touchpad scrolls by its own pixel distance).
// Place it over the list (it fills it); acceptedButtons is NoButton, so
// clicks and hovers still reach the rows underneath.
MouseArea {
    id: root
    property Flickable flickable
    property real notchPixels: 160

    anchors.fill: flickable
    acceptedButtons: Qt.NoButton
    onWheel: (w) => {
        var f = root.flickable;
        if (!f)
            return;
        var dy = w.pixelDelta.y !== 0 ? w.pixelDelta.y : w.angleDelta.y / 120 * root.notchPixels;
        var top = f.originY;
        var bottom = Math.max(top, f.originY + f.contentHeight - f.height);
        f.contentY = Math.max(top, Math.min(bottom, f.contentY - dy));
        f.returnToBounds();
    }
}
