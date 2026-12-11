#include "NasLibrary.h"

#include "core/Log.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QRegularExpression>

#include <algorithm>

extern "C" {
#include <libavformat/avformat.h>
}

namespace rl::nas {

namespace {

const QRegularExpression &clipPattern()
{
    // Name, two-digit channel, 14-digit local start time.
    static const QRegularExpression re(
        QStringLiteral("^(.+)_(\\d{2})_(\\d{14})\\.mp4$"),
        QRegularExpression::CaseInsensitiveOption);
    return re;
}

// The same for the JPEG snapshots, whose time is when the picture was taken.
const QRegularExpression &snapshotPattern()
{
    static const QRegularExpression re(
        QStringLiteral("^(.+)_(\\d{2})_(\\d{14})\\.jpe?g$"),
        QRegularExpression::CaseInsensitiveOption);
    return re;
}

QString dayFolder(const QString &cameraFolder, const QDate &day)
{
    return QDir(cameraFolder).filePath(QStringLiteral("%1/%2/%3")
                                           .arg(day.year(), 4, 10, QLatin1Char('0'))
                                           .arg(day.month(), 2, 10, QLatin1Char('0'))
                                           .arg(day.day(), 2, 10, QLatin1Char('0')));
}

QStringList clipFiles(const QString &folder)
{
    return QDir(folder).entryList({QStringLiteral("*.mp4"), QStringLiteral("*.MP4")},
                                  QDir::Files | QDir::Readable, QDir::Name);
}

struct Snapshot {
    QDateTime taken;
    QString path;
};

// A day folder's snapshots, oldest first.
QVector<Snapshot> snapshotsIn(const QString &folder)
{
    QVector<Snapshot> out;
    const QStringList files = QDir(folder).entryList(
        {QStringLiteral("*.jpg"), QStringLiteral("*.JPG"), QStringLiteral("*.jpeg")},
        QDir::Files | QDir::Readable, QDir::Name);
    for (const QString &f : files) {
        const QRegularExpressionMatch m = snapshotPattern().match(f);
        if (!m.hasMatch())
            continue;
        const QDateTime t = QDateTime::fromString(m.captured(3), QStringLiteral("yyyyMMddHHmmss"));
        if (t.isValid())
            out.append({t, QDir(folder).filePath(f)});
    }
    std::sort(out.begin(), out.end(),
              [](const Snapshot &a, const Snapshot &b) { return a.taken < b.taken; });
    return out;
}

// The snapshot taken for a clip: the first one from just before its start up
// to its end (cameras take it a few seconds in), or within a minute of the
// start when the length isn't known.
QString snapshotFor(const Clip &clip, const QVector<Snapshot> &snaps)
{
    const QDateTime from = clip.start.addSecs(-2);
    const QDateTime to = clip.duration > 0 ? clip.end() : clip.start.addSecs(60);
    for (const Snapshot &s : snaps) {
        if (s.taken > to)
            break;
        if (s.taken >= from)
            return s.path;
    }
    return {};
}

// Folders named by number only (2026, 12, 09), newest first.
QStringList numberedDirs(const QString &folder)
{
    static const QRegularExpression digits(QStringLiteral("^\\d+$"));
    QStringList out = QDir(folder).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)
                          .filter(digits);
    std::reverse(out.begin(), out.end());
    return out;
}

// The camera name on the newest clip in a camera folder, normalized; empty
// when the folder holds no clips in the year/month/day layout. Only walks
// the newest branch that has a clip, so a large archive costs a few listings.
QString newestClipCamera(const QString &folder)
{
    for (const QString &y : numberedDirs(folder)) {
        const QString yp = QDir(folder).filePath(y);
        for (const QString &m : numberedDirs(yp)) {
            const QString mp = QDir(yp).filePath(m);
            for (const QString &d : numberedDirs(mp)) {
                for (const QString &f : clipFiles(QDir(mp).filePath(d))) {
                    QString camera;
                    if (parseClipName(f, &camera))
                        return normalizeName(camera);
                }
            }
        }
    }
    return {};
}

} // namespace

bool parseClipName(const QString &fileName, QString *camera, int *channel, QDateTime *start)
{
    const QRegularExpressionMatch m = clipPattern().match(fileName);
    if (!m.hasMatch())
        return false;
    const QDateTime t = QDateTime::fromString(m.captured(3), QStringLiteral("yyyyMMddHHmmss"));
    if (!t.isValid())
        return false;
    if (camera)
        *camera = m.captured(1);
    if (channel)
        *channel = m.captured(2).toInt();
    if (start)
        *start = t;
    return true;
}

QString normalizeName(const QString &name)
{
    QString out;
    for (const QChar c : name)
        if (c.isLetterOrNumber())
            out.append(c.toLower());
    return out;
}

QString cameraFolder(const QString &root, const QString &cameraName)
{
    const QString want = normalizeName(cameraName);
    if (root.isEmpty() || want.isEmpty() || !QFileInfo(root).isDir())
        return {};
    const QDir dir(root);
    const QStringList subdirs = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &sub : subdirs)
        if (normalizeName(sub) == want)
            return dir.filePath(sub);
    for (const QString &sub : subdirs)
        if (newestClipCamera(dir.filePath(sub)) == want)
            return dir.filePath(sub);
    // The root itself chosen as one camera's folder.
    if (newestClipCamera(root) == want)
        return root;
    return {};
}

double probeDuration(const QString &path)
{
    const QFileInfo info(path);
    const QString key = path + QLatin1Char('|') + QString::number(info.size()) + QLatin1Char('|')
                        + QString::number(info.lastModified().toMSecsSinceEpoch());
    static QMutex mutex;
    static QHash<QString, double> cache;
    {
        QMutexLocker lock(&mutex);
        const auto it = cache.constFind(key);
        if (it != cache.constEnd())
            return *it;
    }
    double seconds = 0;
    AVFormatContext *fmt = nullptr;
    const QByteArray url = QFile::encodeName(path);
    if (avformat_open_input(&fmt, url.constData(), nullptr, nullptr) == 0) {
        // MP4 carries its length in the header; only read further when it doesn't.
        if (fmt->duration <= 0)
            avformat_find_stream_info(fmt, nullptr);
        if (fmt->duration > 0)
            seconds = double(fmt->duration) / AV_TIME_BASE;
        avformat_close_input(&fmt);
    }
    if (seconds <= 0) {
        qCInfo(lcCore).noquote() << "nas: couldn't read the length of" << path;
        return 0; // not cached: the camera may still be writing it
    }
    QMutexLocker lock(&mutex);
    cache.insert(key, seconds);
    return seconds;
}

QVector<Clip> clipsForDay(const QString &cameraFolder, const QDate &day,
                          const DurationProbe &probe)
{
    QVector<Clip> out;
    if (cameraFolder.isEmpty() || !day.isValid())
        return out;
    const QDateTime dayStart(day, QTime(0, 0));
    const QDateTime dayEnd(day.addDays(1), QTime(0, 0));
    for (const QDate &folderDay : {day.addDays(-1), day}) {
        const QString folder = dayFolder(cameraFolder, folderDay);
        const QStringList files = clipFiles(folder);
        if (files.isEmpty())
            continue;
        const QVector<Snapshot> snaps = snapshotsIn(folder);
        for (const QString &f : files) {
            Clip c;
            if (!parseClipName(f, nullptr, nullptr, &c.start))
                continue;
            // The previous day's folder only matters near midnight: skip probing
            // clips that start more than an hour before it.
            if (folderDay != day && c.start < dayStart.addSecs(-3600))
                continue;
            c.path = QDir(folder).filePath(f);
            c.duration = probe ? probe(c.path) : 0;
            if (c.duration <= 0)
                c.duration = kFallbackDuration;
            if (c.end() > dayStart && c.start < dayEnd) {
                c.snapshot = snapshotFor(c, snaps);
                out.append(c);
            }
        }
    }
    std::sort(out.begin(), out.end(),
              [](const Clip &a, const Clip &b) { return a.start < b.start; });
    return out;
}

QVector<Clip> clipsOn(const QString &cameraFolder, const QDate &day)
{
    QVector<Clip> out;
    if (cameraFolder.isEmpty() || !day.isValid())
        return out;
    const QString folder = dayFolder(cameraFolder, day);
    const QStringList files = clipFiles(folder);
    if (files.isEmpty())
        return out;
    const QVector<Snapshot> snaps = snapshotsIn(folder);
    for (const QString &f : files) {
        Clip c;
        if (!parseClipName(f, nullptr, nullptr, &c.start))
            continue;
        c.path = QDir(folder).filePath(f);
        c.snapshot = snapshotFor(c, snaps);
        out.append(c);
    }
    std::sort(out.begin(), out.end(),
              [](const Clip &a, const Clip &b) { return a.start < b.start; });
    return out;
}

QVector<Clip> clipsInMonth(const QString &cameraFolder, int year, int month)
{
    QVector<Clip> out;
    const QDate first(year, month, 1);
    if (cameraFolder.isEmpty() || !first.isValid())
        return out;
    for (int d = 1; d <= first.daysInMonth(); ++d)
        out += clipsOn(cameraFolder, QDate(year, month, d));
    return out;
}

QList<int> daysWithClips(const QString &cameraFolder, int year, int month)
{
    QList<int> out;
    const QDate first(year, month, 1);
    if (cameraFolder.isEmpty() || !first.isValid())
        return out;
    for (int d = 1; d <= first.daysInMonth(); ++d)
        if (!clipFiles(dayFolder(cameraFolder, QDate(year, month, d))).isEmpty())
            out.append(d);
    return out;
}

} // namespace rl::nas
