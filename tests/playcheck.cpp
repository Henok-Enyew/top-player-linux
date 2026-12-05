// Opens the real main window on a file or URL, lets it play, then prints what
// mpv reports (position, decoder, OpenGL, audio output) and can save a
// picture of the window. A check by numbers that playback works, made for
// porting to a new platform. Not one of the tests: it asserts little and
// runs against whatever it is given.
//
//   playcheck <file-or-url> [--seconds N] [--shot window.png] [--mini]
//
// Exits 0 if the position moved forward, 1 if not. Settings go to a folder
// of its own, not the player's.

#include "MainWindow.h"
#include "MpvWidget.h"
#include "Theme.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QJsonDocument>
#include <QJsonObject>
#include <QOpenGLWidget>
#include <QSurfaceFormat>
#include <QTemporaryDir>
#include <QTimer>

#include <clocale>
#include <cstdio>

namespace {

QJsonValue property(const MpvWidget *mpv, const char *name)
{
    return QJsonValue::fromVariant(mpv->mpvProperty(QString::fromLatin1(name)));
}

} // namespace

int main(int argc, char *argv[])
{
    QTemporaryDir config;
    qputenv("XDG_CONFIG_HOME", config.path().toLocal8Bit());

    MpvWidget::prepareGraphics();
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("top-player"));
    QApplication::setApplicationDisplayName(QStringLiteral("Top Player"));
    std::setlocale(LC_NUMERIC, "C");
    applyDarkSkin(app);

    QCommandLineParser parser;
    parser.addHelpOption();
    QCommandLineOption seconds(QStringLiteral("seconds"), QStringLiteral("How long to play before reporting (default 4)."),
                               QStringLiteral("n"), QStringLiteral("4"));
    QCommandLineOption shot(QStringLiteral("shot"), QStringLiteral("Save a picture of the window here."), QStringLiteral("png"));
    QCommandLineOption mini(QStringLiteral("mini"), QStringLiteral("Switch to the mini player first."));
    parser.addOptions({seconds, shot, mini});
    parser.addPositionalArgument(QStringLiteral("file"), QStringLiteral("The file or URL to play."));
    parser.process(app);
    if (parser.positionalArguments().size() != 1)
        parser.showHelp(2);

    MainWindow window;
    window.resize(960, 540);
    window.show();
    window.startSession(false);
    window.openFiles(parser.positionalArguments());
    if (parser.isSet(mini))
        window.setMiniPlayer(true);
    auto *mpv = window.findChild<MpvWidget *>();

    const int playMs = qMax(1, parser.value(seconds).toInt()) * 1000;
    double early = -1;
    QTimer::singleShot(playMs / 2, &app, [&] { early = mpv->mpvProperty(QStringLiteral("time-pos")).toDouble(); });
    QTimer::singleShot(playMs, &app, [&] {
        const double late = mpv->mpvProperty(QStringLiteral("time-pos")).toDouble();
        QJsonObject report{
            {QStringLiteral("position-halfway"), early},
            {QStringLiteral("position-at-end"), late},
            {QStringLiteral("advancing"), late > early && early >= 0},
            {QStringLiteral("gl-renderer"), mpv->glRenderer()},
        };
        if (const auto *surface = window.findChild<QOpenGLWidget *>(QStringLiteral("MpvGlSurface"))) {
            const QSurfaceFormat format = surface->format();
            report.insert(QStringLiteral("gl-version"),
                          QStringLiteral("%1.%2 %3").arg(format.majorVersion()).arg(format.minorVersion())
                              .arg(format.profile() == QSurfaceFormat::CoreProfile ? QStringLiteral("core")
                                                                                   : QStringLiteral("compatibility")));
        }
        for (const char *name : {"duration", "pause", "video-codec", "hwdec-current", "video-params/w", "video-params/h",
                                 "estimated-vf-fps", "frame-drop-count", "audio-codec-name", "current-ao",
                                 "audio-device", "volume", "media-title", "mpv-version", "ffmpeg-version"})
            report.insert(QString::fromLatin1(name), property(mpv, name));
        if (parser.isSet(shot))
            report.insert(QStringLiteral("shot-saved"), window.grab().save(parser.value(shot)));
        std::printf("%s", QJsonDocument(report).toJson(QJsonDocument::Indented).constData());
        std::fflush(stdout);
        QCoreApplication::exit(late > early && early >= 0 ? 0 : 1);
    });
    return app.exec();
}
