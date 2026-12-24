import QtQuick
import QtMultimedia

// The movie so far. It rests on the last frame, which is where the next
// segment picks up, until it is played.
Item {
    id: pane
    property url source
    // preview.mp4 is rewritten under the same address; this says when.
    property int revision
    property url poster
    readonly property bool playing: player.playbackState === MediaPlayer.PlayingState

    function playFromStart() {
        if (player.source.toString() === "")
            return
        // At the end, play() alone seeks to the first frame. Earlier, the
        // position has to move first or the clip continues where it was.
        if (player.playbackState !== MediaPlayer.StoppedState)
            player.position = 0
        player.play()
    }

    function toggle() {
        if (player.playbackState === MediaPlayer.PlayingState)
            player.pause()
        else if (player.playbackState === MediaPlayer.PausedState)
            player.play()
        else
            playFromStart()
    }

    // Setting the same address again does nothing, so let go of it first.
    function reload() {
        player.stop()
        player.source = ""
        player.source = pane.source
    }

    // last.png is there whenever a preview has just been written. It is not
    // read on other changes: the last segment may just have been removed.
    function reloadPoster() {
        posterImage.source = ""
        posterImage.source = pane.poster
    }

    onSourceChanged: reload()
    onRevisionChanged: {
        reload()
        reloadPoster()
    }
    onPosterChanged: reloadPoster()
    Component.onCompleted: {
        reload()
        reloadPoster()
    }

    AudioOutput {
        id: audio
    }

    MediaPlayer {
        id: player
        objectName: "previewPlayer"
        videoOutput: video
        audioOutput: audio
    }

    VideoOutput {
        id: video
        anchors.fill: parent
        visible: player.playbackState !== MediaPlayer.StoppedState
    }

    Image {
        id: posterImage
        objectName: "lastFrame"
        anchors.fill: parent
        // last.png is rewritten under the same address too.
        cache: false
        fillMode: Image.PreserveAspectFit
        visible: player.playbackState === MediaPlayer.StoppedState
    }

    Connections {
        target: backend
        function onReplayPreview() { pane.playFromStart() }
    }
}
