pragma Singleton
import QtQuick

// Helpers for NAS clips on the Playback timeline: segments from
// Devices.searchNasRecordings, each with `file` and `fileStart`.
QtObject {
    // The clip covering a moment (seconds into the day). Where two overlap,
    // the later-starting one: the camera saved it for a newer detection.
    function clipAt(segments, sec) {
        var best = null;
        for (var i = 0; i < segments.length; i++) {
            var s = segments[i];
            if (s.file && sec >= s.start && sec <= s.end
                    && (best === null || s.fileStart > best.fileStart))
                best = s;
        }
        return best;
    }
}
