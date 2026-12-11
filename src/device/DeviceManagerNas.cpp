// DeviceManager's NAS playback: a camera's clips from a mounted share folder.
#include "DeviceManager.h"

#include "core/Log.h"
#include "core/NasLibrary.h"

#include <QFileInfo>
#include <QUrl>
#include <QtConcurrent/QtConcurrent>

namespace rl {

namespace {
// Snapshots go to QML as file URLs, so paths with spaces or '#' load.
QString snapshotUrl(const QString &path)
{
    return path.isEmpty() ? QString() : QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded);
}
} // namespace

void DeviceManager::searchNasRecordings(int row, const QString &root, int year, int month,
                                        int day)
{
    const QDate date(year, month, day);
    const QString camera = nameAt(row);
    if (camera.isEmpty() || !date.isValid()) {
        emit recordingsFailed(row, tr("device not ready"));
        return;
    }
    // Listing a share and reading each clip's length can take a moment over
    // the network: off the GUI thread.
    m_pending.addFuture(QtConcurrent::run([this, row, root, date, camera] {
        const QString folder = nas::cameraFolder(root, camera);
        QVariantList segments;
        QString error;
        if (folder.isEmpty()) {
            error = tr("No folder for %1 in %2").arg(camera, root);
        } else {
            const QDateTime dayStart(date, QTime(0, 0));
            for (const nas::Clip &c : nas::clipsForDay(folder, date)) {
                const qint64 from = dayStart.secsTo(c.start);
                const qint64 to = dayStart.secsTo(c.end());
                segments.append(QVariantMap{
                    {QStringLiteral("start"), qMax<qint64>(0, from)},
                    {QStringLiteral("end"), qMin<qint64>(86399, to)},
                    // Clips are saved on detection, so they draw as events.
                    {QStringLiteral("type"), QStringLiteral("alarm")},
                    {QStringLiteral("name"), QFileInfo(c.path).fileName()},
                    {QStringLiteral("file"), c.path},
                    {QStringLiteral("fileStart"), from},
                    {QStringLiteral("snapshot"), snapshotUrl(c.snapshot)},
                });
            }
            qCInfo(lcCore).noquote() << "nas:" << segments.size() << "clips for" << camera
                                     << "on" << date.toString(Qt::ISODate) << "in" << folder;
        }
        QMetaObject::invokeMethod(
            this,
            [this, row, segments, error] {
                if (error.isEmpty())
                    emit recordingsFound(row, segments);
                else
                    emit recordingsFailed(row, error);
            },
            Qt::QueuedConnection);
    }));
}

void DeviceManager::searchNasRecordingDays(int row, const QString &root, int year, int month)
{
    const QString camera = nameAt(row);
    if (camera.isEmpty())
        return;
    m_pending.addFuture(QtConcurrent::run([this, row, root, year, month, camera] {
        QVariantList days;
        for (int d : nas::daysWithClips(nas::cameraFolder(root, camera), year, month))
            days.append(d);
        QMetaObject::invokeMethod(
            this, [this, row, year, month, days] { emit recordingDaysFound(row, year, month, days); },
            Qt::QueuedConnection);
    }));
}

void DeviceManager::searchNasMonthClips(int row, const QString &root, int year, int month)
{
    const QString camera = nameAt(row);
    if (camera.isEmpty())
        return;
    m_pending.addFuture(QtConcurrent::run([this, row, root, year, month, camera] {
        QVariantList clips;
        for (const nas::Clip &c : nas::clipsInMonth(nas::cameraFolder(root, camera), year, month)) {
            clips.append(QVariantMap{
                {QStringLiteral("file"), c.path},
                {QStringLiteral("snapshot"), snapshotUrl(c.snapshot)},
                {QStringLiteral("day"), c.start.date().day()},
                {QStringLiteral("start"), QTime(0, 0).secsTo(c.start.time())},
            });
        }
        QMetaObject::invokeMethod(
            this,
            [this, row, year, month, clips] { emit nasMonthClipsFound(row, year, month, clips); },
            Qt::QueuedConnection);
    }));
}

} // namespace rl
