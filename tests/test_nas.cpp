#include "core/NasLibrary.h"
#include "media/StreamPlayer.h"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QVideoFrame>
#include <QVideoSink>
#include <QtTest>

using namespace rl;

class TestNas : public QObject
{
    Q_OBJECT

    // Creates an empty file (and its folders) under dir.
    static void touch(const QTemporaryDir &dir, const QString &rel)
    {
        const QString path = dir.filePath(rel);
        QDir().mkpath(QFileInfo(path).path());
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
    }

    // Length by file name, so no real video is needed.
    static double fakeProbe(const QString &path)
    {
        if (path.contains(QLatin1String("unreadable")))
            return 0;
        return path.contains(QLatin1String("235958")) ? 20 : 25;
    }

private slots:
    void parsesReolinkNames()
    {
        QString camera;
        int channel = -1;
        QDateTime start;
        QVERIFY(nas::parseClipName(QStringLiteral("Porch_00_20261210161015.mp4"), &camera,
                                   &channel, &start));
        QCOMPARE(camera, QStringLiteral("Porch"));
        QCOMPARE(channel, 0);
        QCOMPARE(start, QDateTime(QDate(2026, 12, 10), QTime(16, 10, 15)));

        // Underscores inside the camera's name stay part of it.
        QVERIFY(nas::parseClipName(QStringLiteral("Front_Door_01_20260102030405.MP4"), &camera,
                                   &channel));
        QCOMPARE(camera, QStringLiteral("Front_Door"));
        QCOMPARE(channel, 1);

        QVERIFY(!nas::parseClipName(QStringLiteral("Porch_00_20261210161019.jpg")));
        QVERIFY(!nas::parseClipName(QStringLiteral("Porch_00_2026121016.mp4")));
        QVERIFY(!nas::parseClipName(QStringLiteral("Porch_00_20261340161015.mp4"))); // month 13
        QVERIFY(!nas::parseClipName(QStringLiteral("notes.mp4")));
    }

    void normalizesNames()
    {
        QCOMPARE(nas::normalizeName(QStringLiteral("Front Door")),
                 nas::normalizeName(QStringLiteral("front_door")));
        QCOMPARE(nas::normalizeName(QStringLiteral("Porch")), QStringLiteral("porch"));
    }

    void findsCameraFolders()
    {
        QTemporaryDir dir;
        touch(dir, "porch/2026/12/10/Porch_00_20261210161015.mp4");
        // Folder named differently from the camera: matched by its clips.
        touch(dir, "cam2/2026/12/09/Driveway_00_20261209070001.mp4");
        touch(dir, "cam2/2025/01/01/Driveway_00_20250101000000.mp4");
        QDir().mkpath(dir.filePath("empty"));

        QCOMPARE(nas::cameraFolder(dir.path(), "Porch"), dir.filePath("porch"));
        QCOMPARE(nas::cameraFolder(dir.path(), "porch"), dir.filePath("porch"));
        QCOMPARE(nas::cameraFolder(dir.path(), "Driveway"), dir.filePath("cam2"));
        QCOMPARE(nas::cameraFolder(dir.path(), "Garage"), QString());
        QCOMPARE(nas::cameraFolder(QString(), "Porch"), QString());

        // A camera's own folder chosen as the root.
        QCOMPARE(nas::cameraFolder(dir.filePath("porch"), "Porch"), dir.filePath("porch"));
        QCOMPARE(nas::cameraFolder(dir.filePath("porch"), "Driveway"), QString());
    }

    void listsADaysClips()
    {
        QTemporaryDir dir;
        touch(dir, "porch/2026/12/10/Porch_00_20261210161015.mp4");
        touch(dir, "porch/2026/12/10/Porch_00_20261210155746.mp4");
        touch(dir, "porch/2026/12/10/Porch_00_20261210161019.jpg");   // snapshot: ignored
        touch(dir, "porch/2026/12/10/Porch_00_20261210203301_unreadable.mp4"); // bad name
        touch(dir, "porch/2026/12/10/Porch_00_20261210220000unreadable.mp4");  // bad name
        touch(dir, "porch/2026/12/09/Porch_00_20261209235958.mp4");   // crosses midnight
        touch(dir, "porch/2026/12/09/Porch_00_20261209120000.mp4");   // the day before only
        touch(dir, "porch/2026/12/11/Porch_00_20261211000500.mp4");   // the next day

        const auto clips = nas::clipsForDay(dir.filePath("porch"), QDate(2026, 12, 10), fakeProbe);
        QCOMPARE(clips.size(), 3);
        QCOMPARE(clips[0].start, QDateTime(QDate(2026, 12, 9), QTime(23, 59, 58)));
        QCOMPARE(clips[0].duration, 20.0);
        QCOMPARE(clips[1].start, QDateTime(QDate(2026, 12, 10), QTime(15, 57, 46)));
        QCOMPARE(clips[2].start, QDateTime(QDate(2026, 12, 10), QTime(16, 10, 15)));
        QCOMPARE(clips[2].end(), QDateTime(QDate(2026, 12, 10), QTime(16, 10, 40)));
        QVERIFY(clips[2].path.endsWith("porch/2026/12/10/Porch_00_20261210161015.mp4"));
        // The snapshot taken 4 s in belongs to that clip; the others have none.
        QVERIFY(clips[2].snapshot.endsWith("porch/2026/12/10/Porch_00_20261210161019.jpg"));
        QVERIFY(clips[1].snapshot.isEmpty());
        QVERIFY(clips[0].snapshot.isEmpty());

        // The day before still has its midnight clip.
        const auto before = nas::clipsForDay(dir.filePath("porch"), QDate(2026, 12, 9), fakeProbe);
        QCOMPARE(before.size(), 2);
    }

    // Each clip gets the first snapshot taken during it, never the next clip's.
    void matchesSnapshotsToClips()
    {
        QTemporaryDir dir;
        touch(dir, "cam/2026/12/10/Porch_00_20261210080000.mp4");
        touch(dir, "cam/2026/12/10/Porch_00_20261210080004.jpg");
        touch(dir, "cam/2026/12/10/Porch_00_20261210080030.mp4");
        touch(dir, "cam/2026/12/10/Porch_00_20261210080034.jpg");
        touch(dir, "cam/2026/12/10/Porch_00_20261210090000.mp4"); // no snapshot
        touch(dir, "cam/2026/12/10/Porch_00_20261210093000.jpg"); // no clip
        const auto clips = nas::clipsForDay(dir.filePath("cam"), QDate(2026, 12, 10), fakeProbe);
        QCOMPARE(clips.size(), 3);
        QVERIFY(clips[0].snapshot.endsWith("080004.jpg"));
        QVERIFY(clips[1].snapshot.endsWith("080034.jpg"));
        QVERIFY(clips[2].snapshot.isEmpty());
    }

    void listsAMonthsClips()
    {
        QTemporaryDir dir;
        touch(dir, "cam/2026/12/10/Porch_00_20261210161015.mp4");
        touch(dir, "cam/2026/12/10/Porch_00_20261210161019.jpg");
        touch(dir, "cam/2026/12/02/Porch_00_20261202070000.mp4");
        touch(dir, "cam/2026/11/30/Porch_00_20261130120000.mp4");
        const auto clips = nas::clipsInMonth(dir.filePath("cam"), 2026, 12);
        QCOMPARE(clips.size(), 2);
        QCOMPARE(clips[0].start, QDateTime(QDate(2026, 12, 2), QTime(7, 0)));
        QVERIFY(clips[0].snapshot.isEmpty());
        QCOMPARE(clips[1].start, QDateTime(QDate(2026, 12, 10), QTime(16, 10, 15)));
        QVERIFY(clips[1].snapshot.endsWith("161019.jpg"));
        QCOMPARE(clips[1].duration, 0.0);
    }

    void unreadableLengthFallsBack()
    {
        QTemporaryDir dir;
        touch(dir, "unreadable/2026/12/10/Porch_00_20261210161015.mp4");
        const auto clips = nas::clipsForDay(dir.filePath("unreadable"), QDate(2026, 12, 10),
                                            fakeProbe);
        QCOMPARE(clips.size(), 1);
        QCOMPARE(clips[0].duration, nas::kFallbackDuration);
    }

    void listsDaysOfAMonth()
    {
        QTemporaryDir dir;
        touch(dir, "porch/2026/12/09/Porch_00_20261209081203.mp4");
        touch(dir, "porch/2026/12/10/Porch_00_20261210161015.mp4");
        touch(dir, "porch/2026/12/11/Porch_00_20261211161019.jpg"); // snapshot only
        touch(dir, "porch/2026/11/30/Porch_00_20261130120000.mp4");
        QCOMPARE(nas::daysWithClips(dir.filePath("porch"), 2026, 12), (QList<int>{9, 10}));
        QCOMPARE(nas::daysWithClips(dir.filePath("porch"), 2026, 11), (QList<int>{30}));
        QCOMPARE(nas::daysWithClips(dir.filePath("porch"), 2026, 10), QList<int>());
    }

    // The real FFmpeg probe, against a real clip when the sample set is around.
    void probesARealClip()
    {
        const QString sample = QStringLiteral(VANTISE_SAMPLES_DIR)
            + "/porch/2026/12/10/Porch_00_20261210161015.mp4";
        if (!QFile::exists(sample))
            QSKIP("sample recordings not present");
        QCOMPARE(qRound(nas::probeDuration(sample)), 25);
        QCOMPARE(nas::probeDuration(QStringLiteral("/nonexistent/clip.mp4")), 0.0);
    }

    // A clip started partway in shows the asked-for moment first, not the
    // keyframe before it. The test clip's brightness is 20 x its time in
    // seconds, with keyframes 5 s apart, so starting at 7 s must show ~140
    // (the keyframe at 5 s would show 100).
    void playerStartsAtTheOffset()
    {
        const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
        if (ffmpeg.isEmpty())
            QSKIP("ffmpeg not installed");
        QTemporaryDir dir;
        const QString clip = dir.filePath("ramp.mp4");
        QProcess p;
        p.start(ffmpeg, {"-hide_banner", "-loglevel", "error", "-f", "lavfi", "-i",
                         "color=c=black:s=64x64:r=10:d=12,geq=lum='20*T':cb=128:cr=128",
                         "-c:v", "libx264", "-g", "50", "-keyint_min", "50", "-sc_threshold", "0",
                         "-qp", "0", "-pix_fmt", "yuv420p", clip});
        QVERIFY(p.waitForFinished(30000));
        QCOMPARE(p.exitCode(), 0);

        QVideoSink sink;
        int firstLuma = -1;
        connect(&sink, &QVideoSink::videoFrameChanged, this, [&](const QVideoFrame &f) {
            if (firstLuma >= 0 || !f.isValid())
                return;
            QVideoFrame frame(f);
            if (frame.map(QVideoFrame::ReadOnly)) {
                firstLuma = frame.bits(0)[32 * frame.bytesPerLine(0) + 32];
                frame.unmap();
            }
        });
        StreamPlayer player;
        player.setVideoSink(&sink);
        player.setStartOffset(7);
        player.setSource(clip);
        player.start();
        QTRY_VERIFY_WITH_TIMEOUT(firstLuma >= 0, 10000);
        // The position reported is the frame on screen's, in the file's time.
        const double pos = player.position();
        player.stop();
        QVERIFY2(qAbs(firstLuma - 140) <= 6, qPrintable(QString::number(firstLuma)));
        QVERIFY2(pos >= 6.9 && pos <= 7.6, qPrintable(QString::number(pos)));
    }
};

QTEST_MAIN(TestNas)
#include "test_nas.moc"
