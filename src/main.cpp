#include "Icons.h"
#include "MainWindow.h"
#include "MemoryUsage.h"
#include "PlaylistSession.h"
#include "Theme.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>
#ifdef Q_OS_MACOS
#include "HostTools.h"

#include <QFileInfo>
#include <QFileOpenEvent>
#include <QTimer>
#endif
#include <QNetworkProxyFactory>
#include <QSurfaceFormat>

#include "MpvWidget.h"

#include <cstdio>
#include <cstring>

#include <clocale>

namespace {

bool hasArgument(int argc, char *argv[], const char *name)
{
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], name) == 0)
            return true;
    }
    return false;
}

#ifdef Q_OS_MACOS
// Files opened from Finder (a double click, Open With, a drop on the Dock
// icon) do not come on the command line: macOS hands them to the running
// app, one event for each. Those of one go are opened together, like files
// named on a command line.
class FinderFiles : public QObject
{
public:
    explicit FinderFiles(MainWindow *window)
        : QObject(window)
        , m_window(window)
    {
        m_together.setSingleShot(true);
        m_together.setInterval(120);
        QObject::connect(&m_together, &QTimer::timeout, this, [this] {
            const QStringList files = m_files;
            m_files.clear();
            m_window->openFiles(files);
            m_window->raise();
            m_window->activateWindow();
        });
    }

protected:
    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (event->type() != QEvent::FileOpen)
            return QObject::eventFilter(object, event);
        const auto *open = static_cast<QFileOpenEvent *>(event);
        const QString file = open->file().isEmpty() ? open->url().toString() : open->file();
        if (!file.isEmpty()) {
            m_files.append(file);
            m_together.start();
        }
        return true;
    }

private:
    MainWindow *m_window;
    QStringList m_files;
    QTimer m_together;
};
#endif

} // namespace

int main(int argc, char *argv[])
{
    MemoryUsage::tuneAllocator();
    // X11 mode: in a Wayland session, run through XWayland so the mini player
    // can stay above other apps and on every workspace (Wayland allows
    // neither). An explicit $QT_QPA_PLATFORM, or --native-wayland, wins.
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM") && !qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY")
        && !qEnvironmentVariableIsEmpty("DISPLAY") && !hasArgument(argc, argv, "--native-wayland")
        && PlaylistSession::x11Mode()) {
        qputenv("QT_QPA_PLATFORM", "xcb;wayland");
    }

    MpvWidget::prepareGraphics();
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("top-player"));
    QGuiApplication::setDesktopFileName(QStringLiteral("org.github.topplayer"));
    QApplication::setApplicationDisplayName(QStringLiteral("Top Player"));
    QApplication::setApplicationVersion(QStringLiteral(APP_VERSION));
#ifdef Q_OS_MACOS
    HostTools::useBundledTools();
    // The app's own icon (TopPlayer.icns) is the one in the Dock; a program
    // run outside an app has none, and gets the built-in logo.
    const bool hasBundleIcon = QFileInfo::exists(QCoreApplication::applicationDirPath()
                                                 + QStringLiteral("/../Resources/TopPlayer.icns"));
#else
    const bool hasBundleIcon = false;
#endif
    // The installed icon theme wins; the built-in logo covers running from the build tree.
    QIcon icon = QIcon::fromTheme(QStringLiteral("org.github.topplayer"));
    if (icon.isNull()) {
        for (int size : {16, 24, 32, 48, 64, 128, 256})
            icon.addPixmap(appLogo(size, 1.0));
    }
    if (!hasBundleIcon)
        QApplication::setWindowIcon(icon);

    // libmpv requires the C numeric locale; QApplication may have changed it.
    std::setlocale(LC_NUMERIC, "C");
    PlaylistSession::migrateLegacyConfig();
    applyDarkSkin(app);
    // Subtitle downloads go through the desktop's proxy settings ($https_proxy, ...).
    QNetworkProxyFactory::setUseSystemConfiguration(true);

    QCommandLineParser parser;
#ifdef Q_OS_MACOS
    parser.setApplicationDescription(QStringLiteral("Top Player: a high-performance, lightweight media player for macOS"));
#else
    parser.setApplicationDescription(QStringLiteral("Top Player: a high-performance, lightweight media player for Linux"));
#endif
    parser.addHelpOption();
    parser.addVersionOption();
    // Used when the player restarts itself (X11 mode): reopen the queue where
    // it was, playing or not, in the mini player or not.
    QCommandLineOption handoff(QStringLiteral("handoff"), QStringLiteral("Reopen the saved queue and position."));
    QCommandLineOption play(QStringLiteral("play"), QStringLiteral("Start playing the reopened queue."));
    QCommandLineOption mini(QStringLiteral("mini"), QStringLiteral("Start in the mini player."));
    QCommandLineOption nativeWayland(QStringLiteral("native-wayland"),
                                     QStringLiteral("Run as a Wayland app even if X11 mode is on."));
    QCommandLineOption videoOutput(QStringLiteral("video-output"),
                                   QStringLiteral("Draw the video with \"opengl\" (default) or \"software\" "
                                                  "(for systems where the picture stays black), for this run."),
                                   QStringLiteral("output"));
    for (QCommandLineOption *option : {&handoff, &play})
        option->setFlags(QCommandLineOption::HiddenFromHelp);
    parser.addOptions({handoff, play, mini, nativeWayland, videoOutput});
    parser.addPositionalArgument(QStringLiteral("files"), QStringLiteral("Media files or URLs to play; extra files are queued."),
                                 QStringLiteral("[files...]"));
    parser.process(app);
    if (parser.isSet(videoOutput)) {
        const auto output = MpvWidget::parseVideoOutput(parser.value(videoOutput));
        if (!output) {
            std::fprintf(stderr, "top-player: --video-output takes \"opengl\" or \"software\"\n");
            return 2;
        }
        MpvWidget::overrideVideoOutput(*output);
    }

    MainWindow window;
    window.resize(960, 540);
#ifdef Q_OS_MACOS
    app.installEventFilter(new FinderFiles(&window));
#endif
    window.show();

    // Files on the command line replace the queue from the last run.
    const QStringList args = parser.positionalArguments();
    const bool handedOver = parser.isSet(handoff) && args.isEmpty();
    window.startSession(args.isEmpty(), handedOver);
    if (!args.isEmpty())
        window.openFiles(args);
    if (handedOver && parser.isSet(play))
        window.findChild<MpvWidget *>()->setMpvProperty(QStringLiteral("pause"), QStringLiteral("no"));
    if (parser.isSet(mini))
        window.setMiniPlayer(true);

    return app.exec();
}
