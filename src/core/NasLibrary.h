#pragma once

#include <QDateTime>
#include <QList>
#include <QString>
#include <QVector>

#include <functional>

namespace rl::nas {

// Clips a camera saved to a NAS share, read straight from a folder (the share
// mounted by the OS — the app speaks no NFS/SMB). Reolink cameras write them as
//
//   <root>/<camera folder>/<YYYY>/<MM>/<DD>/<Name>_<NN>_<YYYYMMDDHHMMSS>.mp4
//
// where the time is the clip's start in local time, and a JPEG snapshot sits
// beside each clip under its own (slightly later) timestamp.

struct Clip {
    QString path;
    QDateTime start;      // local time, from the file name
    double duration = 0;  // seconds, from the file itself
    QString snapshot;     // the JPEG the camera saved with it; empty if none
    QDateTime end() const { return start.addMSecs(qint64(duration * 1000)); }
};

// Parses "<Name>_<NN>_<YYYYMMDDHHMMSS>.mp4" (the name may contain underscores).
// Fills any of the out-parameters given; false if the name isn't of that form.
bool parseClipName(const QString &fileName, QString *camera = nullptr, int *channel = nullptr,
                   QDateTime *start = nullptr);

// Lower-case letters and digits only, so "Front Door", "front_door" and
// "FrontDoor" all compare equal.
QString normalizeName(const QString &name);

// The folder holding this camera's clips under root: a subfolder named like
// the camera, else one whose clips carry the camera's name, else root itself
// when root is already a camera folder with that camera's clips. Empty if
// none matches.
QString cameraFolder(const QString &root, const QString &cameraName);

// Reads a clip's length in seconds; 0 when it can't be read.
using DurationProbe = std::function<double(const QString &path)>;
// FFmpeg-backed probe, remembered per file (path, size, modification time) so
// a day's folder is only read once.
double probeDuration(const QString &path);

// Every clip that overlaps the given local day, sorted by start: the day's own
// folder plus the previous day's, for a clip that runs past midnight. A clip
// whose length can't be read is given kFallbackDuration so it still shows.
inline constexpr double kFallbackDuration = 30;
QVector<Clip> clipsForDay(const QString &cameraFolder, const QDate &day,
                          const DurationProbe &probe = probeDuration);

// One day folder's clips, oldest first, with snapshots but without lengths.
QVector<Clip> clipsOn(const QString &cameraFolder, const QDate &day);

// Every clip in a month, oldest first, with snapshots but without lengths
// (duration 0): for the thumbnail view, which shouldn't have to open each file.
QVector<Clip> clipsInMonth(const QString &cameraFolder, int year, int month);

// Days of the month that have at least one clip (for the calendar).
QList<int> daysWithClips(const QString &cameraFolder, int year, int month);

} // namespace rl::nas
