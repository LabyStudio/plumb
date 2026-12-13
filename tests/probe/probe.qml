// Prints every endpoint, its volume and every pair with something flowing, after the
// router has settled. "toggle <src> <dst>" clicks a cell; "volume <key> src|dst
// <percent|mute|unmute>" uses a volume popup.
import QtQuick
import de.labystudio.plumb.private

Item {
    readonly property var args: Qt.application.arguments
    Component.onCompleted: Router.revision // the singleton starts on first use

    function dump() {
        const S = Router.sources, D = Router.sinks, rev = Router.revision
        for (let i = 0; i < S.count; i++) {
            const ix = S.index(i, 0)
            console.warn("SRC\t" + S.keyAt(i) + "\t" + S.data(ix, 258) + "\t" + S.data(ix, 260))
        }
        for (let j = 0; j < D.count; j++) {
            const ix = D.index(j, 0)
            console.warn("DST\t" + D.keyAt(j) + "\t" + D.data(ix, 258) + "\t" + D.data(ix, 260))
        }
        for (let i = 0; i < S.count; i++)
            console.warn("LEVEL\tsrc\t" + S.keyAt(i) + "\t" + Router.volume(S.keyAt(i), true, Router.levels) + "\t" + Router.volumeMuted(S.keyAt(i), true, Router.levels))
        for (let j = 0; j < D.count; j++)
            console.warn("LEVEL\tdst\t" + D.keyAt(j) + "\t" + Router.volume(D.keyAt(j), false, Router.levels) + "\t" + Router.volumeMuted(D.keyAt(j), false, Router.levels))
        for (let i = 0; i < S.count; i++) {
            for (let j = 0; j < D.count; j++) {
                const s = S.keyAt(i), d = D.keyAt(j), st = Router.linkState(s, d, rev)
                if (st === 2 || st === 1)
                    console.warn("FLOW\t" + s + "\t" + d + "\t" + st + "\tmuted=" + Router.isMuted(s, d, rev)
                                 + "\tlocked=" + Router.isLocked(s, d, rev) + "\t" + Router.flowNote(s, d, rev).replace(/\n/g, " / "))
            }
        }
    }
    Timer {
        running: true
        interval: 2500
        onTriggered: {
            if (args[2] === "toggle") {
                Router.toggle(args[3], args[4])
                quitLater.start()
            } else if (args[2] === "volume") { // volume <key> src|dst <percent|mute|unmute>
                const src = args[4] === "src"
                if (args[5] === "mute" || args[5] === "unmute")
                    Router.setVolumeMuted(args[3], src, args[5] === "mute")
                else
                    Router.setVolume(args[3], src, parseInt(args[5]))
                quitLater.start()
            } else {
                dump()
                Qt.quit()
            }
        }
    }
    Timer { id: quitLater; interval: 800; onTriggered: Qt.quit() }
}
