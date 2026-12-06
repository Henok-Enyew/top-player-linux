// Opens the real main window on a file or URL, lets it play, then prints what
// mpv reports (position, decoder, OpenGL, audio output) and can save a
// picture of the window. A check by numbers that playback works, made for
// porting to a new platform. Not one of the tests: it asserts little and
// runs against whatever it is given.
//
//   playcheck <file-or-url>... [--seconds N] [--shot window.png] [--mini]
//             [--fullscreen] [--on-top] [--hold N] [--reveal]
//
// For looking at the skin: --appearance theme,accent,style picks the look
// (ids as in Theme.h; an empty one keeps the default), --drawer playlist,
// queue or library opens the drawer on that page, --extras DIR also saves
// pictures of the menu and the dialogs there, and with no file at all the
// start screen is shown.
//
// --reveal shows the first file in the file manager (Finder) as the report
// is made, and says which app came to the front. --share says what the file
// could be shared with and opens the system's share sheet for it (macOS).
//
// --hold keeps it playing N more seconds after the report (which then comes
// with the process id), for looking at it from outside.
//
// Exits 0 if the position moved forward, 1 if not. Settings go to a folder
// of its own, not the player's.

#include "MainWindow.h"
#include "AboutDialog.h"
#include "AppearanceDialog.h"
#include "AudioControlDialog.h"
#include "FileShare.h"
#include "LyricsController.h"
#include "LyricsView.h"
#ifdef Q_OS_MACOS
#include "MacDesktop.h"
#include "MacNowPlaying.h"
#include "MacWindow.h"
#endif
#include "MpvWidget.h"
#include "PlayerMenu.h"
#include "PlaylistDrawer.h"
#include "PlaylistSession.h"
#include "Theme.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFileInfo>
#include <QSlider>
#include <QLinearGradient>
#include <QOpenGLWidget>
#include <QPainter>
#include <QSurfaceFormat>
#include <QTemporaryDir>
#include <QTimer>

#include <algorithm>
#include <functional>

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
    // Where the player keeps its settings and caches when nothing says
    // otherwise (only asked, nothing is written there).
    const QByteArray cacheHome = qgetenv("XDG_CACHE_HOME");
    qunsetenv("XDG_CONFIG_HOME");
    qunsetenv("XDG_CACHE_HOME");
    const QString defaultConfigDir = PlaylistSession::configDir();
    const QString defaultCacheDir = PlaylistSession::cacheDir();
    QTemporaryDir config;
    qputenv("XDG_CONFIG_HOME", config.path().toLocal8Bit());
    // Caches too, unless the caller has a place for them.
    qputenv("XDG_CACHE_HOME", cacheHome.isEmpty() ? (config.path() + QStringLiteral("/cache")).toLocal8Bit() : cacheHome);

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
    QCommandLineOption fullScreen(QStringLiteral("fullscreen"), QStringLiteral("Go fullscreen first."));
    QCommandLineOption onTop(QStringLiteral("on-top"), QStringLiteral("Turn Always on Top on first."));
    QCommandLineOption hold(QStringLiteral("hold"), QStringLiteral("Keep playing this long after the report."),
                            QStringLiteral("n"), QStringLiteral("0"));
    QCommandLineOption reveal(QStringLiteral("reveal"), QStringLiteral("Show the file in the file manager."));
    QCommandLineOption share(QStringLiteral("share"), QStringLiteral("Open the system's share sheet for the file."));
    QCommandLineOption appearance(QStringLiteral("appearance"), QStringLiteral("The look, as theme,accent,style."),
                                  QStringLiteral("ids"));
    QCommandLineOption drawer(QStringLiteral("drawer"), QStringLiteral("Open the drawer on playlist, queue or library."),
                              QStringLiteral("page"));
    QCommandLineOption extras(QStringLiteral("extras"), QStringLiteral("Save pictures of the menu and dialogs in this folder."),
                              QStringLiteral("dir"));
    QCommandLineOption minimize(QStringLiteral("minimize"), QStringLiteral("Minimize the window while it plays."));
    QCommandLineOption size(QStringLiteral("size"), QStringLiteral("The window's size, as WIDTHxHEIGHT (default 960x540)."),
                            QStringLiteral("size"));
    QCommandLineOption seeThrough(QStringLiteral("see-through"),
                                  QStringLiteral("macOS: with the translucent sidebar turned on (open it with --drawer)."));
    QCommandLineOption mute(QStringLiteral("mute"), QStringLiteral("Play without sound (for streams, which are not silent)."));
    QCommandLineOption props(QStringLiteral("props"), QStringLiteral("Also report these mpv properties, comma-separated."),
                             QStringLiteral("names"));
    QCommandLineOption equalizer(QStringLiteral("eq"), QStringLiteral("Turn the bass up in the Audio Control dialog while it plays."));
    QCommandLineOption lyricsFile(QStringLiteral("lyrics"), QStringLiteral("Load this lyrics file for what plays, and show it."),
                                  QStringLiteral("file"));
    parser.addOptions({seconds, shot, mini, fullScreen, onTop, hold, reveal, share, appearance, drawer, extras, size, minimize,
                       seeThrough, mute, props, equalizer, lyricsFile});
    parser.addPositionalArgument(QStringLiteral("file"), QStringLiteral("The file or URL to play."));
    parser.process(app);
    const bool idle = parser.positionalArguments().isEmpty();
    if (parser.isSet(appearance)) {
        const QStringList ids = parser.value(appearance).split(QLatin1Char(','));
        Theme::Appearance look = Theme::appearance();
        if (!ids.value(0).isEmpty())
            look.theme = ids.value(0);
        if (!ids.value(1).isEmpty())
            look.accent = ids.value(1);
        if (!ids.value(2).isEmpty())
            look.style = ids.value(2);
        Theme::setAppearance(look);
    }

#ifdef Q_OS_MACOS
    // As if it had been turned on the last time the player ran.
    if (parser.isSet(seeThrough))
        Theme::saveSeeThroughSidebar(true);
#endif
    MainWindow window;
    const QStringList wanted = parser.value(size).split(QLatin1Char('x'));
    window.resize(wanted.size() == 2 ? QSize(wanted[0].toInt(), wanted[1].toInt()) : QSize(960, 540));
    window.show();
    window.startSession(false);
    if (parser.isSet(mute)) {
        if (auto *player = window.findChild<MpvWidget *>())
            player->setMpvProperty(QStringLiteral("mute"), QStringLiteral("yes"));
    }
    if (!idle)
        window.openFiles(parser.positionalArguments());
    if (parser.isSet(drawer)) {
        if (auto *panel = window.findChild<PlaylistDrawer *>()) {
            const QString page = parser.value(drawer);
            panel->setCurrentPage(page == QLatin1String("library") ? PlaylistDrawer::LibraryPage
                                  : page == QLatin1String("queue") ? PlaylistDrawer::QueuePage
                                                                    : PlaylistDrawer::PlaylistPage);
            panel->setExpanded(true, false);
        }
    }
    if (parser.isSet(onTop))
        window.setAlwaysOnTop(true);
    if (parser.isSet(mini))
        window.setMiniPlayer(true);
    if (parser.isSet(fullScreen))
        window.toggleFullScreen();
    auto *mpv = window.findChild<MpvWidget *>();

    const int playMs = qMax(1, parser.value(seconds).toInt()) * 1000;
    // Out of sight a quarter of the way in: does it go on playing?
    if (parser.isSet(minimize))
        QTimer::singleShot(playMs / 4, &window, &QWidget::showMinimized);
    double early = -1;
    QTimer::singleShot(playMs / 2, &app, [&] { early = mpv->mpvProperty(QStringLiteral("time-pos")).toDouble(); });
    QTimer::singleShot(playMs, &app, [&] {
        const double late = mpv->mpvProperty(QStringLiteral("time-pos")).toDouble();
        QJsonObject report{
            {QStringLiteral("position-halfway"), early},
            {QStringLiteral("position-at-end"), late},
            {QStringLiteral("advancing"), late > early && early >= 0},
            {QStringLiteral("advanced-by"), late - early},
            {QStringLiteral("minimized"), window.isMinimized()},
            {QStringLiteral("gl-renderer"), mpv->glRenderer()},
            {QStringLiteral("config-dir-default"), defaultConfigDir},
            {QStringLiteral("cache-dir-default"), defaultCacheDir},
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
#ifdef Q_OS_MACOS
        QVariantMap macWindow = MacWindow::describe(window.windowHandle());
        // (A rectangle has no JSON form of its own.)
        if (const QRectF lights = macWindow.value(QStringLiteral("trafficLights")).toRectF(); lights.isValid())
            macWindow.insert(QStringLiteral("trafficLights"),
                             QStringLiteral("%1,%2 %3x%4").arg(lights.x()).arg(lights.y()).arg(lights.width()).arg(lights.height()));
        // Who the system would give a click: the traffic lights are its own,
        // the rest of the title bar has to reach the player.
        const auto clickGoesTo = [&window](const QWidget *widget, const char *name) {
            if (!widget || !widget->isVisible())
                return QStringLiteral("(not shown)");
            return MacWindow::viewClassAt(window.windowHandle(),
                                          QPointF(widget->mapTo(&window, widget->rect().center())))
                   + QStringLiteral(" @ ") + QString::fromLatin1(name);
        };
        macWindow.insert(QStringLiteral("click-on-pin-button"),
                         clickGoesTo(window.findChild<QWidget *>(QStringLiteral("PinButton")), "pin"));
        macWindow.insert(QStringLiteral("click-on-title"),
                         clickGoesTo(window.findChild<QWidget *>(QStringLiteral("TitleLabel")), "title"));
        macWindow.insert(QStringLiteral("click-on-close-light"),
                         MacWindow::viewClassAt(window.windowHandle(), QPointF(16, 16)));
        macWindow.insert(QStringLiteral("window-state"),
                         window.isFullScreen() ? QStringLiteral("fullscreen")
                                               : window.isMaximized() ? QStringLiteral("maximized") : QStringLiteral("normal"));
        macWindow.insert(QStringLiteral("title-bar-shown"), window.findChild<QWidget *>(QStringLiteral("TitleBar"))->isVisible());
        macWindow.insert(QStringLiteral("window-size"),
                         QStringLiteral("%1x%2").arg(window.width()).arg(window.height()));
        report.insert(QStringLiteral("mac-window"), QJsonObject::fromVariantMap(macWindow));
        report.insert(QStringLiteral("menu-bar"), QJsonArray::fromStringList(MacDesktop::menuBar()));
        // Items picked from it act: Pause, which stands in for the player's
        // (its key, Space, stays with the window), and Playlist, which is
        // the player's own item.
        if (!MacDesktop::menuBar().isEmpty()) {
            const auto soon = [](const std::function<bool()> &done) {
                QElapsedTimer waited;
                waited.start();
                while (waited.elapsed() < 1500 && !done())
                    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
                return done();
            };
            const auto paused = [mpv] { return mpv->mpvProperty(QStringLiteral("pause")).toBool(); };
            QJsonObject picked;
            picked.insert(QStringLiteral("pause-found"), MacDesktop::chooseMenuItem(QStringLiteral("Playback"), QStringLiteral("Pause")));
            picked.insert(QStringLiteral("pause-pauses"), soon(paused));
            MacDesktop::chooseMenuItem(QStringLiteral("Playback"), QStringLiteral("Pause"));
            picked.insert(QStringLiteral("pause-again-plays"), soon([paused] { return !paused(); }));
            if (auto *list = window.findChild<PlaylistDrawer *>()) {
                const bool wasOpen = list->isExpanded();
                picked.insert(QStringLiteral("playlist-found"), MacDesktop::chooseMenuItem(QStringLiteral("Window"), QStringLiteral("Playlist")));
                picked.insert(QStringLiteral("playlist-toggles"), soon([list, wasOpen] { return list->isExpanded() != wasOpen; }));
                MacDesktop::chooseMenuItem(QStringLiteral("Window"), QStringLiteral("Playlist"));
                picked.insert(QStringLiteral("playlist-toggles-back"), soon([list, wasOpen] { return list->isExpanded() == wasOpen; }));
            }
            // Settings, in the menu named after the app, is the Appearance dialog.
            picked.insert(QStringLiteral("settings-found"), MacDesktop::chooseMenuItem(QString(), QStringLiteral("Settings…")));
            picked.insert(QStringLiteral("settings-opens-appearance"),
                          soon([&window] { return window.appearanceDialog() && window.appearanceDialog()->isVisible(); }));
            if (QWidget *dialog = window.appearanceDialog())
                dialog->close();
            report.insert(QStringLiteral("menu-bar-picks"), picked);
        }
        // What Control Center was told, and its buttons tried one by one.
        if (auto *nowPlaying = window.findChild<MacNowPlaying *>()) {
            QJsonObject told = QJsonObject::fromVariantMap(nowPlaying->published());
            // (mpv takes a command a moment later: wait for it, up to a second.)
            const auto becomes = [mpv, nowPlaying](bool paused, const char *state) {
                QElapsedTimer waited;
                waited.start();
                while (waited.elapsed() < 1000
                       && (mpv->mpvProperty(QStringLiteral("pause")).toBool() != paused
                           || nowPlaying->published().value(QStringLiteral("state")).toString() != QLatin1String(state)))
                    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
                return waited.elapsed() < 1000;
            };
            nowPlaying->run(MacNowPlaying::Command::Pause);
            told.insert(QStringLiteral("pause-pauses"), becomes(true, "paused"));
            nowPlaying->run(MacNowPlaying::Command::Play);
            told.insert(QStringLiteral("play-plays"), becomes(false, "playing"));
            nowPlaying->run(MacNowPlaying::Command::TogglePlayPause);
            told.insert(QStringLiteral("toggle-pauses"), becomes(true, "paused"));
            nowPlaying->run(MacNowPlaying::Command::TogglePlayPause);
            told.insert(QStringLiteral("toggle-plays"), becomes(false, "playing"));
            const double before = mpv->mpvProperty(QStringLiteral("time-pos")).toDouble();
            nowPlaying->seekTo(before + 5);
            QElapsedTimer waited;
            waited.start();
            while (waited.elapsed() < 1000 && mpv->mpvProperty(QStringLiteral("time-pos")).toDouble() < before + 4.5)
                QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            told.insert(QStringLiteral("scrubber-seeks"), mpv->mpvProperty(QStringLiteral("time-pos")).toDouble() >= before + 4.5);
            if (mpv->mpvProperty(QStringLiteral("playlist-count")).toInt() > 1) {
                nowPlaying->run(MacNowPlaying::Command::Next);
                waited.restart();
                while (waited.elapsed() < 2000 && mpv->mpvProperty(QStringLiteral("playlist-pos")).toInt() != 1)
                    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
                told.insert(QStringLiteral("next-goes-on"), mpv->mpvProperty(QStringLiteral("playlist-pos")).toInt() == 1);
                nowPlaying->run(MacNowPlaying::Command::Previous);
                waited.restart();
                while (waited.elapsed() < 2000 && mpv->mpvProperty(QStringLiteral("playlist-pos")).toInt() != 0)
                    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
                told.insert(QStringLiteral("previous-goes-back"), mpv->mpvProperty(QStringLiteral("playlist-pos")).toInt() == 0);
            }
            report.insert(QStringLiteral("now-playing"), told);
        }
        report.insert(QStringLiteral("pid"), QCoreApplication::applicationPid());
        if (parser.isSet(props)) {
            QJsonObject asked;
            const QStringList names = parser.value(props).split(QLatin1Char(','), Qt::SkipEmptyParts);
            for (const QString &name : names)
                asked.insert(name, QJsonValue::fromVariant(mpv->mpvProperty(name)));
            report.insert(QStringLiteral("props"), asked);
        }
        const auto within = [](int ms, const std::function<bool()> &done) {
            QElapsedTimer waited;
            waited.start();
            while (waited.elapsed() < ms && !done())
                QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            return done();
        };
        if (parser.isSet(equalizer)) {
            // As tst_equalizer's bassBoostDuringVideo, on the real window:
            // the bass slider changes the playing file's filters at once,
            // and it goes on playing.
            QJsonObject eq;
            window.openAudioControlDialog();
            QWidget *dialog = window.audioControlDialog();
            auto *bass = dialog ? dialog->findChild<QSlider *>(QStringLiteral("AudioBass")) : nullptr;
            eq.insert(QStringLiteral("dialog-opened"), dialog != nullptr && bass != nullptr);
            if (bass) {
                const auto filters = [mpv] { return QJsonDocument::fromVariant(mpv->mpvProperty(QStringLiteral("af"))).toJson(QJsonDocument::Compact); };
                bass->setValue(12);
                eq.insert(QStringLiteral("bass-filter-on"), within(2000, [&] { return filters().contains("bass=g=12"); }));
                const double before = mpv->mpvProperty(QStringLiteral("time-pos")).toDouble();
                eq.insert(QStringLiteral("keeps-playing"),
                          within(3000, [&] { return mpv->mpvProperty(QStringLiteral("time-pos")).toDouble() > before + 0.5; }));
                bass->setValue(0);
                eq.insert(QStringLiteral("bass-filter-off"), within(2000, [&] { return !filters().contains("bass=g="); }));
            }
            if (dialog)
                dialog->close();
            report.insert(QStringLiteral("equalizer"), eq);
        }
        if (parser.isSet(lyricsFile)) {
            QJsonObject words;
            if (auto *lyrics = window.findChild<LyricsController *>()) {
                words.insert(QStringLiteral("loaded"), lyrics->loadFile(parser.value(lyricsFile)));
                lyrics->setShown(true);
                words.insert(QStringLiteral("shown"), within(1500, [lyrics] { return lyrics->isShown(); }));
                words.insert(QStringLiteral("file"), QFileInfo(lyrics->lyricsPath()).fileName());
                words.insert(QStringLiteral("view-visible"), lyrics->view() && lyrics->view()->isVisible());
            }
            report.insert(QStringLiteral("lyrics"), words);
        }
        if (parser.isSet(reveal)) {
            report.insert(QStringLiteral("front-app-before-reveal"), MacDesktop::frontmostApp());
            report.insert(QStringLiteral("reveal-action"), FileShare::showInFileManagerText());
            FileShare::showInFileManager({parser.positionalArguments().constFirst()});
            QElapsedTimer waited;
            waited.start();
            while (waited.elapsed() < 3000 && MacDesktop::frontmostApp() != QLatin1String("com.apple.finder"))
                QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
            report.insert(QStringLiteral("front-app-after-reveal"), MacDesktop::frontmostApp());
        }
        if (parser.isSet(share)) {
            const QStringList files{parser.positionalArguments().constFirst()};
            QJsonObject sharing{
                {QStringLiteral("mail-takes-attachment"), MacDesktop::canComposeEmail(files)},
                {QStringLiteral("telegram-desktop"), MacDesktop::telegramDesktop()},
                {QStringLiteral("telegram-for-mac"), MacDesktop::hasTelegramForMac()},
                {QStringLiteral("windows-before"), QJsonArray::fromStringList(MacDesktop::windowClasses())},
                {QStringLiteral("sheet-asked"), MacDesktop::showShareSheet(files)},
            };
            QElapsedTimer waited;
            waited.start();
            while (waited.elapsed() < 2500)
                QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
            sharing.insert(QStringLiteral("windows-after"), QJsonArray::fromStringList(MacDesktop::windowClasses()));
            report.insert(QStringLiteral("sharing"), sharing);
        }
#endif
        if (parser.isSet(extras)) {
            // The menu as it would pop up, and the dialogs, each as its own picture.
            const QDir folder(parser.value(extras));
            folder.mkpath(QStringLiteral("."));
            const auto settle = [] {
                QElapsedTimer waited;
                waited.start();
                while (waited.elapsed() < 400)
                    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            };
            if (auto *menu = window.findChild<PlayerMenu *>()) {
                menu->ensurePolished();
                Q_EMIT menu->aboutToShow();
                menu->resize(menu->sizeHint());
                menu->grab().save(folder.filePath(QStringLiteral("menu.png")));
            }
            window.openAppearanceDialog();
            settle();
            if (QWidget *dialog = window.appearanceDialog()) {
                dialog->grab().save(folder.filePath(QStringLiteral("appearance.png")));
                dialog->close();
            }
            window.openAudioControlDialog();
            settle();
            if (QWidget *dialog = window.audioControlDialog()) {
                dialog->grab().save(folder.filePath(QStringLiteral("equalizer.png")));
                dialog->close();
            }
            window.showAbout();
            settle();
            if (auto *dialog = window.findChild<AboutDialog *>()) {
                dialog->grab().save(folder.filePath(QStringLiteral("about.png")));
                dialog->close();
            }
            settle();
        }
        if (parser.isSet(shot)) {
            QPixmap picture = window.grab();
#ifdef Q_OS_MACOS
            // The traffic lights are the system's: Qt's picture of the
            // window has none, so they are copied in from AppKit's.
            const QVariantMap native = MacWindow::describe(window.windowHandle());
            const QRectF lights = native.value(QStringLiteral("trafficLights")).toRectF().adjusted(-2, -2, 2, 2);
            const QImage frame = MacWindow::grabFrame(window.windowHandle());
            if (lights.isValid() && !frame.isNull()) {
                const qreal scale = frame.devicePixelRatio();
                QPainter painter(&picture);
                painter.drawImage(lights, frame, QRectF(lights.topLeft() * scale, lights.size() * scale));
            }
            if (!frame.isNull())
                frame.save(parser.value(shot) + QStringLiteral(".frame.png"));
#endif
#ifdef Q_OS_MACOS
            if (auto *list = window.findChild<PlaylistDrawer *>(); list && parser.isSet(seeThrough)) {
                // How see-through Qt's picture of the window is, under the
                // drawer and everywhere else (255 is solid), and the same
                // picture over a stand-in for the system's blur: the real
                // one is only on the screen.
                const QImage image = picture.toImage().convertToFormat(QImage::Format_ARGB32);
                const qreal scale = image.devicePixelRatio();
                const QRect drawerRect(list->mapTo(&window, QPoint(0, 0)) * scale, list->size() * scale);
                int drawerMin = 255, drawerMax = 0, restMin = 255;
                qint64 drawerSolid = 0, drawerAll = 0;
                for (int y = 0; y < image.height(); ++y) {
                    const QRgb *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
                    for (int x = 0; x < image.width(); ++x) {
                        const int alpha = qAlpha(line[x]);
                        if (list->isVisible() && drawerRect.contains(x, y)) {
                            drawerMin = std::min(drawerMin, alpha);
                            drawerMax = std::max(drawerMax, alpha);
                            drawerSolid += alpha == 255;
                            ++drawerAll;
                        } else {
                            restMin = std::min(restMin, alpha);
                        }
                    }
                }
                report.insert(QStringLiteral("see-through"),
                              QJsonObject{
                                  {QStringLiteral("window-made-translucent"), window.testAttribute(Qt::WA_TranslucentBackground)},
                                  {QStringLiteral("drawer-see-through"), list->isSeeThrough()},
                                  {QStringLiteral("drawer"), QStringLiteral("%1,%2 %3x%4")
                                                                 .arg(list->mapTo(&window, QPoint(0, 0)).x())
                                                                 .arg(list->mapTo(&window, QPoint(0, 0)).y())
                                                                 .arg(list->width())
                                                                 .arg(list->height())},
                                  {QStringLiteral("drawer-alpha-least"), drawerMin},
                                  {QStringLiteral("drawer-alpha-most"), drawerMax},
                                  {QStringLiteral("drawer-solid-share"), drawerAll ? double(drawerSolid) / double(drawerAll) : 0.0},
                                  {QStringLiteral("elsewhere-alpha-least"), restMin},
                              });
                QImage staged(image.size(), QImage::Format_ARGB32_Premultiplied);
                staged.setDevicePixelRatio(scale);
                QPainter stage(&staged);
                QLinearGradient desktop(0, 0, window.width(), window.height());
                desktop.setColorAt(0.0, QColor(0xF2, 0xB7, 0x5B));
                desktop.setColorAt(0.5, QColor(0xD9, 0x5F, 0x8C));
                desktop.setColorAt(1.0, QColor(0x4E, 0x7B, 0xE0));
                stage.fillRect(window.rect(), desktop);
                // (About what the dark sidebar material leaves of it.)
                stage.fillRect(window.rect(), QColor(0x1E, 0x1E, 0x1E, 0xB8));
                stage.drawPixmap(0, 0, picture);
                stage.end();
                staged.save(parser.value(shot) + QStringLiteral(".staged.png"));
                // Turned off and on again from the menu, in this window.
                const auto backdrop = [&window] {
                    return MacWindow::describe(window.windowHandle()).value(QStringLiteral("backdrop")).toString();
                };
                const QString shown = backdrop();
                QJsonObject live;
                live.insert(QStringLiteral("off-at-once"), window.setSeeThroughSidebar(false));
                live.insert(QStringLiteral("off-drawer-solid"), !list->isSeeThrough());
                live.insert(QStringLiteral("off-backdrop-gone"), backdrop().isEmpty());
                live.insert(QStringLiteral("off-kept"), !Theme::savedSeeThroughSidebar());
                live.insert(QStringLiteral("on-at-once"), window.setSeeThroughSidebar(true));
                live.insert(QStringLiteral("on-drawer-see-through"), list->isSeeThrough());
                live.insert(QStringLiteral("on-backdrop-back"), backdrop() == shown);
                report.insert(QStringLiteral("see-through-switch"), live);
            } else if (!parser.isSet(seeThrough)) {
                // A window made solid is left alone: the switch is only kept.
                QJsonObject later;
                later.insert(QStringLiteral("on-at-once"), window.setSeeThroughSidebar(true));
                later.insert(QStringLiteral("on-kept"), Theme::savedSeeThroughSidebar());
                later.insert(QStringLiteral("window-still-solid"),
                             MacWindow::describe(window.windowHandle()).value(QStringLiteral("opaque")).toBool());
                Theme::saveSeeThroughSidebar(false);
                report.insert(QStringLiteral("see-through-switch"), later);
            }
#endif
            report.insert(QStringLiteral("shot-saved"), picture.save(parser.value(shot)));
        }
        std::printf("%s", QJsonDocument(report).toJson(QJsonDocument::Indented).constData());
        std::fflush(stdout);
        const int status = idle || (late > early && early >= 0) ? 0 : 1;
        const int holdSeconds = qMax(0, parser.value(hold).toInt());
        QTimer::singleShot(holdSeconds * 1000, &app, [status, holdSeconds, mpv] {
            // What became of it meanwhile (a media key pressed, say).
            if (holdSeconds > 0) {
                std::fprintf(stderr, "after-hold pause=%s playlist-pos=%d time-pos=%.1f\n",
                             mpv->mpvProperty(QStringLiteral("pause")).toBool() ? "yes" : "no",
                             mpv->mpvProperty(QStringLiteral("playlist-pos")).toInt(),
                             mpv->mpvProperty(QStringLiteral("time-pos")).toDouble());
            }
            QCoreApplication::exit(status);
        });
    });
    return app.exec();
}
