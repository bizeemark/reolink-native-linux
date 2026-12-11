#pragma once

#include "core/Database.h"
#include "core/Notifier.h"

#include <QAbstractListModel>
#include <QHash>

namespace rl {

class DeviceManager;

// The event inbox: persists detection events (from DeviceManager's poller) and
// exposes them newest-first to QML, with a type filter and an unread counter.
class EventManager : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    Q_PROPERTY(int unread READ unread NOTIFY unreadChanged)
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY filterChanged)
    Q_PROPERTY(QString cameraFilter READ cameraFilter WRITE setCameraFilter NOTIFY cameraFilterChanged)
    // Desktop pop-ups for new events. Off still records every event in the
    // inbox; it only silences the notification. Persisted across runs.
    Q_PROPERTY(bool popupsEnabled READ popupsEnabled WRITE setPopupsEnabled NOTIFY popupsEnabledChanged)
    // Inbox cleanup, all persisted:
    // - repeats of an event on the same camera are folded into the first one
    //   until the camera has been quiet for mergeSeconds (0 = log every one);
    // - motionEvents off drops plain-motion events (AI types are kept);
    // - events older than retentionDays are deleted (0 = keep forever).
    Q_PROPERTY(int mergeSeconds READ mergeSeconds WRITE setMergeSeconds NOTIFY cleanupChanged)
    Q_PROPERTY(bool motionEvents READ motionEvents WRITE setMotionEvents NOTIFY cleanupChanged)
    Q_PROPERTY(int retentionDays READ retentionDays WRITE setRetentionDays NOTIFY cleanupChanged)
    // The folder a NAS share with the cameras' clips is mounted at (Playback's
    // setting). Each clip there shows as a "recording" event with the snapshot
    // the camera saved, so cameras without an SD card still fill the inbox.
    // These are read from the share, not stored: the share is the record.
    Q_PROPERTY(QString nasFolder READ nasFolder WRITE setNasFolder NOTIFY nasFolderChanged)

public:
    enum Role {
        TypeRole = Qt::UserRole + 1,
        CameraRole,
        TimestampRole,
        TimeTextRole,
        ThumbnailRole,
        HostIdRole,
        ChannelRole,
        OnNasRole,   // a NAS clip covers this event: play it from the share
    };

    EventManager(Database *db, DeviceManager *devices, QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int unread() const { return m_unread; }
    QString filter() const { return m_filter; }
    void setFilter(const QString &filter);
    QString cameraFilter() const { return m_cameraFilter; }
    void setCameraFilter(const QString &camera);
    bool popupsEnabled() const { return m_popupsEnabled; }
    void setPopupsEnabled(bool on);
    int mergeSeconds() const { return m_mergeSeconds; }
    void setMergeSeconds(int seconds);
    bool motionEvents() const { return m_motionEvents; }
    void setMotionEvents(bool on);
    int retentionDays() const { return m_retentionDays; }
    void setRetentionDays(int days);
    QString nasFolder() const { return m_nasFolder; }
    void setNasFolder(const QString &folder);
    // Reads the NAS folder again now (it is also re-read every two minutes).
    Q_INVOKABLE void rescanNas();

    Q_INVOKABLE void markAllRead();
    // This camera's inbox detections on the given day (dayStart = local midnight
    // epoch) as timeline markers [{ start, end, kinds }]. Playback's fallback
    // when the device's own event search isn't available.
    Q_INVOKABLE QVariantList eventMarkersFor(qint64 hostId, int channel, qint64 dayStart) const;
    // The inbox event at exactly this camera and time: {type, camera, thumbnail},
    // or an empty map. Lets Playback show an event's snapshot when no recording
    // covers it.
    Q_INVOKABLE QVariantMap eventAt(qint64 hostId, int channel, qint64 timestamp) const;
    // Keep an event's snapshot: copies it next to the app's other snapshots,
    // named after the camera and event time. Returns the new path, or "" on failure.
    Q_INVOKABLE QString saveEventSnapshot(const QString &thumbnail, const QString &camera,
                                          qint64 timestamp) const;
    Q_INVOKABLE void clear();

signals:
    void countChanged();
    void unreadChanged();
    void filterChanged();
    void cameraFilterChanged();
    void popupsEnabledChanged();
    void cleanupChanged();
    void nasFolderChanged();
    // The user clicked a desktop notification — jump to this event's playback.
    void eventActivated(qint64 hostId, int channel, qint64 timestamp);

private slots:
    void onDetection(qint64 hostId, int channel, const QString &type, const QString &camera);
    void onThumbnailReady(qint64 eventId, const QString &path);
    void onConnectivity(qint64 hostId, int channel, const QString &name, bool online);

private:
    void reload();
    // True when this detection continues one already in the inbox (same
    // camera, still active within the merge window). Records it as seen.
    bool isRepeat(qint64 hostId, int channel, const QString &type, qint64 now);
    void purgeExpired();
    // Drops database events beyond the retention cap (NAS events don't count).
    void enforceCap();
    void applyNasScan(const QString &folder, const QVector<EventRecord> &events);
    bool matches(const EventRecord &e) const;

    Database *m_db;
    DeviceManager *m_devices;
    Notifier m_notifier;             // desktop notifications for new detections
    QVector<EventRecord> m_all;      // newest first
    QVector<int> m_view;             // indices into m_all passing the filter
    QString m_filter;                // "" = all, else a type
    QString m_cameraFilter;          // "" = all cameras, else a camera name
    int m_unread = 0;
    bool m_popupsEnabled = true;
    int m_mergeSeconds = 60;
    bool m_motionEvents = true;
    int m_retentionDays = 7;
    QHash<QString, qint64> m_lastSeen; // "host:channel:type" -> last detection (Unix s)
    QString m_nasFolder;
    QVector<EventRecord> m_nas;      // the share's clips, from the last scan
    bool m_nasScanning = false;
    bool m_nasRescan = false;        // another scan was asked for during one
    qint64 m_nasClearedAt = 0;       // "Clear" hides NAS clips up to this time
};

} // namespace rl
